//
// FILE            postSnapshot.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/snapshots — Create Snapshot (§ 16.2).
//
// Phase 1: bare CRUD store (validation, id assignment, cache add).
// Phase 2a (this revision): synchronous execution of snapshotQueries
// against the local DB, freezing matched entities into the snapshot's
// own store via ldSnapshotExecQueries. Status transitions to one of
// success / partial / empty / failure based on per-query outcomes.
//
// Deferred to later phases:
//   - snapshotTemporalQueries (TRoE integration, Phase 4).
//   - Distributed snapshotQueries (forward to CSRs per § 10.4.3.4).
//   - Background execution (so the create call returns before queries
//     finish; § 16.2.4 says "executed in the background").
//   - SnapshotNotification on the endpoint URI.
//
#include <stdbool.h>                                     // bool
#include <stdint.h>                                      // uint64_t
#include <string.h>                                      // strlen, strcpy, strcat
#include <stdio.h>                                       // snprintf

#include "corRest/CorRestState.h"                          // corRest
#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corTree/corTreeBuilder.h"                      // corTreeString, corTreeInteger, corTreeChildAdd, corTreeObject
#include "corTree/corTreeClone.h"                        // corTreeClone

#include "db/DbDriver.h"                                 // db

#include "corNgsild/corNgsild.h"                           // ldError, corNgsild
#include "corNgsild/LdProblem.h"                          // LD_ERROR_*
#include "corNgsild/LdSnapshotCache.h"                    // LdSnapshotCache, ldSnapshotCacheItemAdd
#include "corNgsild/ldSnapshotNotify.h"                   // ldSnapshotNotify
#include "corNgsild/ldIso8601Duration.h"                  // ldIso8601DurationParseNs
#include "corRest/corRestOutHeader.h"                      // corRestOutHeaderAdd

#include "db/Tenant.h"                                   // Tenant
#include "db/snapshotTenant.h"                           // snapshotTenantCreate
#include "troe/TroeDriver.h"                             // troe

#include "serviceRoutines/ldSnapshotExec.h"              // ldSnapshotExecQueries
#include "serviceRoutines/ldSnapshotExecTemporal.h"      // ldSnapshotExecTemporalQueries
#include "serviceRoutines/ldSnapshotCaptureAsync.h"      // ldSnapshotCaptureAsync
#include "corNgsild/ldIdGenerate.h"                      // ldIdGenerate
#include "corNgsild/ldCheckUri.h"                        // ldUriValid
#include "serviceRoutines/postSnapshot.h"                // Own interface


extern bool asyncSnapshot;  // coraine.c CLI flag


// -----------------------------------------------------------------------------
//
// snapshotIdGenerate -
//
static char* snapshotIdGenerate(void)
{
  return ldIdGenerate(&corRest.kalloc, "Snapshot");   // shared, atomic counter - see corNgsild ldIdGenerate.c
}



// -----------------------------------------------------------------------------
//
// validateSnapshot - § 5.2.6.5.4 cardinality / type checks.
//
// Phase 1: minimal — just ensure type=="Snapshot" and at least one of
// snapshotQueries / snapshotTemporalQueries is present. Full schema
// validation lands when async execution does.
//
static bool validateSnapshot(CorNode* snapP)
{
  if (snapP == NULL || snapP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Object",
            "Snapshot payload must be a JSON object");
    return false;
  }

  CorNode* typeP = corTreeLookup(snapP, "type");
  if (typeP == NULL || typeP->type != CorString || strcmp(typeP->value.s, "Snapshot") != 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
            "Snapshot 'type' must be \"Snapshot\"");
    return false;
  }

  CorNode* qP = corTreeLookup(snapP, "snapshotQueries");
  CorNode* tqP = corTreeLookup(snapP, "snapshotTemporalQueries");
  if (qP == NULL && tqP == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Mandatory Field Missing",
            "at least one of 'snapshotQueries' or 'snapshotTemporalQueries' is required");
    return false;
  }

  if (qP != NULL && qP->type != CorArray)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Array",
            "'snapshotQueries' must be an array");
    return false;
  }
  if (tqP != NULL && tqP->type != CorArray)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Array",
            "'snapshotTemporalQueries' must be an array");
    return false;
  }

  //
  // TS 104 175 § 5.2.6.5.4: no Query of snapshotQueries has a temporalQ, every Query of
  // snapshotTemporalQueries has one
  //
  if (qP != NULL)
  {
    for (CorNode* queryP = qP->value.head; queryP != NULL; queryP = queryP->next)
    {
      if (queryP->type == CorObject && corTreeLookup(queryP, "temporalQ") != NULL)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
                "a Query of 'snapshotQueries' must not have a 'temporalQ' - the temporal queries go in 'snapshotTemporalQueries'");
        return false;
      }
    }
  }

  if (tqP != NULL)
  {
    for (CorNode* queryP = tqP->value.head; queryP != NULL; queryP = queryP->next)
    {
      if (queryP->type != CorObject || corTreeLookup(queryP, "temporalQ") == NULL)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
                "every Query of 'snapshotTemporalQueries' must have a 'temporalQ'");
        return false;
      }
    }
  }

  CorNode* prioP = corTreeLookup(snapP, "snapshotPriority");
  if (prioP != NULL)
  {
    long pn = (prioP->type == CorInt)  ? (long) prioP->value.i
            : (prioP->type == CorFloat) ? (long) prioP->value.f
            : -1L;
    if (pn < 1 || pn > 10)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
              "'snapshotPriority' must be an integer between 1 and 10");
      return false;
    }
  }

  CorNode* lifeP = corTreeLookup(snapP, "snapshotLifetime");
  if (lifeP != NULL)
  {
    if (lifeP->type != CorString || ldIso8601DurationParseNs(lifeP->value.s) < 0)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
              "'snapshotLifetime' must be a positive ISO 8601 duration (e.g. \"PT1H\", \"P1D\")");
      return false;
    }
  }
  return true;
}



// -----------------------------------------------------------------------------
//
// nsToIso - format ns timestamp as ISO 8601 UTC.
//
static char* nsToIso(uint64_t ns)
{
  time_t  s   = (time_t) (ns / 1000000000ULL);
  long    ms  = (long)   ((ns % 1000000000ULL) / 1000000ULL);
  struct tm tm;
  gmtime_r(&s, &tm);

  char* buf = (char*) corAlloc(&corRest.kalloc, 80);
  snprintf(buf, 80, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
           tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
  return buf;
}



// -----------------------------------------------------------------------------
//
// addStringIfAbsent / replaceString - small builders.
//
static void replaceString(CorNode* parent, const char* name, const char* value)
{
  CorNode* p = corTreeLookup(parent, name);
  if (p != NULL && p->type == CorString)
    p->value.s = (char*) value;
  else
    corTreeChildAdd(parent, corTreeString(corRest.kallocP, name, (char*) value));
}



// -----------------------------------------------------------------------------
//
// postSnapshot -
//
bool postSnapshot(void)
{
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  CorNode* snapP  = corRest.in.requestTree;

  if (!validateSnapshot(snapP))
    return true;

  // Auto-generate id if absent.
  CorNode* idP = corTreeLookup(snapP, "id");
  if (idP == NULL)
  {
    char* gid = snapshotIdGenerate();
    corTreeChildAdd(snapP, corTreeString(corRest.kallocP, "id", gid));
    idP = corTreeLookup(snapP, "id");
  }
  else if (idP->type != CorString)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value", "Snapshot 'id' must be a string");
    return true;
  }
  else if (ldUriValid(idP->value.s) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid URI", "Snapshot 'id' '%s' is not a valid URI", idP->value.s);
    return true;
  }

  if (tenantP->snapshotCacheP == NULL)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "Snapshot cache not initialised");
    return true;
  }

  LdSnapshotCache* cacheP = (LdSnapshotCache*) tenantP->snapshotCacheP;

  ldSnapshotCacheRdLock(cacheP);      // a walk of the list - others add and unlink
  bool exists = (ldSnapshotCacheItemLookup(cacheP, idP->value.s) != NULL);
  ldSnapshotCacheUnlock(cacheP);

  if (exists)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists",
            "Snapshot '%s' already exists", idP->value.s);
    return true;
  }

  // System-generated members. Status starts as "preparing" per
  // § 16.2.4; ldSnapshotExecQueries below transitions it to one of
  // success / partial / empty / failure once queries have run.
  uint64_t  now = corRest.requestStartTime;
  uint64_t  exp = now + 3600ULL * 1000000000ULL;  // default 1h

  // § 5.2.6.5.4 snapshotLifetime → expiresAt. Already validated above.
  CorNode* lifeP = corTreeLookup(snapP, "snapshotLifetime");
  if (lifeP != NULL && lifeP->type == CorString)
  {
    int64_t durNs = ldIso8601DurationParseNs(lifeP->value.s);
    if (durNs > 0)
      exp = now + (uint64_t) durNs;
  }

  //
  // § 5.2.6.5.4: the output only members a client provides are ignored - the timestamps and the status are
  // set here, the query details are the broker's when the queries have run
  //
  CorNode* detailsP;

  if ((detailsP = corTreeLookup(snapP, "snapshotQueriesDetails")) != NULL)
    corTreeChildRemove(snapP, detailsP);
  if ((detailsP = corTreeLookup(snapP, "snapshotTemporalQueriesDetails")) != NULL)
    corTreeChildRemove(snapP, detailsP);

  replaceString(snapP, "createdAt",      nsToIso(now));
  replaceString(snapP, "modifiedAt",     nsToIso(now));
  replaceString(snapP, "expiresAt",      nsToIso(exp));
  replaceString(snapP, "lastUsedAt",     nsToIso(now));
  replaceString(snapP, "snapshotStatus", "preparing");

  // Default priority.
  if (corTreeLookup(snapP, "snapshotPriority") == NULL)
    corTreeChildAdd(snapP, corTreeInteger(corRest.kallocP, "snapshotPriority", 5));

  //
  // Returned PINNED (unpinned at the end of this function). The id check above answers the
  // ordinary 409; Add repeats it under the wrlock, so a POST racing this one with the same id
  // gets NULL here - still a 409, not a 500.
  //
  LdSnapshotCacheItem* itemP = ldSnapshotCacheItemAdd(cacheP, snapP);
  if (itemP == NULL)
  {
    LdSnapshotCacheItem* otherP = ldSnapshotCacheItemLookupPinned(cacheP, idP->value.s);

    if (otherP != NULL)
    {
      ldSnapshotCacheItemUnpin(otherP);
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists",
              "Snapshot '%s' already exists", idP->value.s);
    }
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "snapshot cache add failed");
    return true;
  }

  // The snap-tenant holds the frozen entity bodies — see snapshotTenant.h.
  // Captured entities stream into it via db.entityCreate; reads route
  // through it via the standard entity stack.
  //
  // Published with a RELEASE store: the item is already in the cache, and the loops that serve
  // subscriptions on a snapshot (snapshotTenantsVisit) read it under the cache's rdlock only.
  //
  Tenant* snapTenantP = snapshotTenantCreate(tenantP, itemP);
  __atomic_store_n(&itemP->snapTenantP, snapTenantP, __ATOMIC_RELEASE);
  if (snapTenantP == NULL)
  {
    ldSnapshotCacheItemDelete(cacheP, idP->value.s);
    ldSnapshotCacheItemUnpin(itemP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "snapshot tenant setup failed");
    return true;
  }

  // § 16 — temporal capture lives on the snap-tenant's TRoE store.
  // Plugins that need per-tenant setup (timescale schemas, ...) hook
  // here; current plugins set tenantSetup=NULL and the call is a no-op.
  if (troe.tenantSetup != NULL)
    troe.tenantSetup((Tenant*) itemP->snapTenantP);

  // Persist the snapshot metadata BEFORE running the queries. The
  // initial status is "preparing" — async mode returns 202 right
  // afterwards and the worker thread updates the status when capture
  // completes; sync mode runs the capture inline and overwrites the
  // status before persistence (we still write twice — once here as
  // "preparing", once at the end with the final status — to keep the
  // crash-recovery contract identical for sync and async paths).
  if (db.snapshotCreate != NULL)
  {
    ldSnapshotCacheWrLock(cacheP);      // the item is visible - GET may be cloning its tree
    if (corTreeLookup(itemP->tree, "_snapSeq") == NULL)
      corTreeChildAdd(itemP->tree, corTreeInteger(NULL, "_snapSeq", itemP->snapSeq));
    ldSnapshotCacheUnlock(cacheP);

    // A clone, taken under the rdlock: the DB write runs unlocked, and a plugin that converts
    // the tree in place (mongoc renames id to _id) must not do it to the cached one
    ldSnapshotCacheRdLock(cacheP);
    CorNode* persistP = corTreeClone(corRest.kallocP, itemP->tree);
    ldSnapshotCacheUnlock(cacheP);

    if ((persistP == NULL) || (db.snapshotCreate(tenantP, itemP->id, persistP) != DB_OK))
    {
      ldSnapshotCacheItemDelete(cacheP, idP->value.s);
      ldSnapshotCacheItemUnpin(itemP);
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error creating Snapshot '%s'", idP->value.s);
      return true;
    }
  }

  if (asyncSnapshot)
  {
    // § 16.2.4 — "the following is executed in the background".
    // Worker spawns, mutates itemP->tree + itemP->status, calls
    // db.snapshotUpdate, fires the notification. POST returns 202
    // immediately with snapshotStatus="preparing".
    ldSnapshotCaptureAsync(cacheP, itemP, tenantP,
                            corNgsild.splitEntitiesSet,
                            corNgsild.splitEntitiesVal);
  }
  else
  {
    // Inline (sync) capture path.
    ldSnapshotExecQueries(cacheP, itemP, tenantP);
    ldSnapshotExecTemporalQueries(cacheP, itemP, tenantP);

    // Re-persist with the final status + both detail arrays.
    if (db.snapshotUpdate != NULL && itemP->tree != NULL)
    {
      ldSnapshotCacheRdLock(cacheP);    // the fragment is cloned from the tree
      CorNode* fragment = corTreeObject(corRest.kallocP, NULL);
      CorNode* sP      = corTreeLookup(itemP->tree, "snapshotStatus");
      if (sP != NULL && sP->type == CorString)
        corTreeChildAdd(fragment, corTreeString(corRest.kallocP, "snapshotStatus", sP->value.s));
      CorNode* dP = corTreeLookup(itemP->tree, "snapshotQueriesDetails");
      if (dP != NULL)
        corTreeChildAdd(fragment, corTreeClone(corRest.kallocP, dP));
      CorNode* tdP = corTreeLookup(itemP->tree, "snapshotTemporalQueriesDetails");
      if (tdP != NULL)
        corTreeChildAdd(fragment, corTreeClone(corRest.kallocP, tdP));
      ldSnapshotCacheUnlock(cacheP);
      if (fragment->value.head != NULL)
        db.snapshotUpdate(tenantP, itemP->id, fragment);
    }

    // § 16.8 — fire SnapshotNotification after capture is fully done.
    ldSnapshotNotify(itemP, false);
  }

  // 202 Accepted + Location: /ngsi-ld/v1/snapshots/{id} (TS 104 176 § 13.2.3.1)
  corRest.out.httpStatusCode = 202;
  const char* prefix = "/ngsi-ld/v1/snapshots/";
  int locLen = strlen(prefix) + strlen(idP->value.s) + 1;
  char* locBuf = (char*) corAlloc(&corRest.kalloc, locLen);
  strcpy(locBuf, prefix);
  strcat(locBuf, idP->value.s);
  corRestOutHeaderAdd("Location", locBuf);

  ldSnapshotCacheItemUnpin(itemP);     // Add's pin - the async worker holds its own
  return true;
}
