//
// FILE            cloneSnapshot.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/snapshots/{id}/clone — Clone Snapshot (§ 16.3).
//
// The frozen entity store of the source snapshot is duplicated into a
// new cache item. createdAt/modifiedAt/lastUsedAt are reset to now,
// expiresAt resets to the default 1h horizon. Optional body fields
// (snapshotPriority, snapshotLifetime, endpoint, receiverInfo) are
// honoured; snapshotQueriesDetails / snapshotTemporalQueriesDetails
// must NOT be supplied (§ 16.3.3).
//
#include <stdbool.h>                                     // bool
#include <stdint.h>                                      // uint64_t
#include <string.h>                                      // strlen, strcpy, strcat, strrchr, strcmp
#include <stdio.h>                                       // snprintf
#include <time.h>                                        // gmtime_r

#include "corRest/CorRestState.h"                          // corRest
#include "corRest/corRestOutHeader.h"                      // corRestOutHeaderAdd

#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corTree/corTreeBuilder.h"                      // corTreeString, corTreeInteger, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeChildReplace.h"                 // corTreeChildReplace
#include "corTree/corTreeClone.h"                        // corTreeClone

#include "corNgsild/corNgsild.h"                           // ldError, corNgsild
#include "corNgsild/LdProblem.h"                          // LD_ERROR_*
#include "corNgsild/LdSnapshotCache.h"                    // LdSnapshotCache, ldSnapshotCacheItemAdd
#include "corNgsild/ldSnapshotNotify.h"                   // ldSnapshotNotify

#include "db/DbDriver.h"                                 // db, DB_OK
#include "db/DbQueryFilter.h"                            // DbQueryFilter
#include "db/Tenant.h"                                   // Tenant
#include "db/snapshotTenant.h"                           // snapshotTenantCreate, snapshotTenantDestroy
#include "troe/TroeDriver.h"                             // troe

#include "corNgsild/ldIdGenerate.h"                      // ldIdGenerate
#include "corNgsild/ldCheckUri.h"                        // ldUriValid
#include "serviceRoutines/ldSnapshotExecTemporal.h"      // ldSnapshotInstanceIdsRemove
#include "serviceRoutines/cloneSnapshot.h"               // Own interface


//
// nsToIso - format ns timestamp as ISO 8601 UTC. Local copy because
// the postSnapshot helper is static.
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



static void replaceString(CorNode* parent, const char* name, const char* value)
{
  CorNode* p = corTreeLookup(parent, name);
  if (p != NULL && p->type == CorString)
    p->value.s = (char*) value;
  else
    corTreeChildAdd(parent, corTreeString(corRest.kallocP, name, (char*) value));
}



static bool cloneFromSource(Tenant* tenantP, LdSnapshotCache* cacheP, LdSnapshotCacheItem* sourceP);

bool cloneSnapshot(void)
{
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  // The route pattern is /ngsi-ld/v1/snapshots/<id>/clone — wildcard[0]
  // is the source snapshot id.
  const char* sourceId = corRest.in.wildcard[0];
  if (sourceId == NULL || sourceId[0] == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Component",
            "Source snapshot id missing in URL");
    return true;
  }

  if (tenantP->snapshotCacheP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Snapshot not found",
            "Snapshot '%s' not found", sourceId);
    return true;
  }

  //
  // The source is PINNED for the whole clone - its tree is copied, and its tenant's entities
  // and temporal rows are read across many DB calls; a DELETE of the source meanwhile destroyed
  // that tenant under the copy. The clone itself is in cloneFromSource.
  //
  LdSnapshotCache*     cacheP   = (LdSnapshotCache*) tenantP->snapshotCacheP;
  LdSnapshotCacheItem* sourceP  = ldSnapshotCacheItemLookupPinned(cacheP, sourceId);
  if (sourceP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Snapshot not found",
            "Snapshot '%s' not found", sourceId);
    return true;
  }

  bool r = cloneFromSource(tenantP, cacheP, sourceP);

  ldSnapshotCacheItemUnpin(sourceP);
  return r;
}



// -----------------------------------------------------------------------------
//
// cloneFromSource - the clone, from a PINNED source
//
static bool cloneFromSource(Tenant* tenantP, LdSnapshotCache* cacheP, LdSnapshotCacheItem* sourceP)
{

  CorNode* bodyP = corRest.in.requestTree;
  if (bodyP != NULL && bodyP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Object",
            "Snapshot fragment must be a JSON object");
    return true;
  }

  // § 16.3.3 — request body must NOT carry the *Details arrays.
  if (bodyP != NULL)
  {
    if (corTreeLookup(bodyP, "snapshotQueriesDetails") != NULL ||
        corTreeLookup(bodyP, "snapshotTemporalQueriesDetails") != NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Immutable Field",
              "snapshotQueriesDetails / snapshotTemporalQueriesDetails must not be supplied on clone");
      return true;
    }
  }

  // Determine new id: body's id, or auto-generate.
  const char* newId = NULL;
  if (bodyP != NULL)
  {
    CorNode* idP = corTreeLookup(bodyP, "id");
    if (idP != NULL && idP->type == CorString)
      newId = idP->value.s;

    if ((idP != NULL) && ((idP->type != CorString) || (ldUriValid(idP->value.s) == false)))
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid URI", "the id of the clone must be a valid URI");
      return true;
    }
  }
  if (newId == NULL)
    newId = ldIdGenerate(&corRest.kalloc, "Snapshot");

  ldSnapshotCacheRdLock(cacheP);      // a walk of the list - others add and unlink
  bool exists = (ldSnapshotCacheItemLookup(cacheP, newId) != NULL);
  ldSnapshotCacheUnlock(cacheP);

  if (exists)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists",
            "Snapshot '%s' already exists", newId);
    return true;
  }

  //
  // Build the new snapshot tree as a deep clone of the source's tree,
  // then re-stamp identity and timestamps. snapshotQueries are inherited
  // from the source; the spec is silent on whether they are copied but
  // it makes the clone self-describing without introducing a "blank"
  // tree we'd then have to re-fetch from somewhere.
  //
  ldSnapshotCacheRdLock(cacheP);      // PATCH / the capture worker change the source's tree
  CorNode* newTree = corTreeClone(corRest.kallocP, sourceP->tree);
  ldSnapshotCacheUnlock(cacheP);

  // Body overrides for mutable fields.
  if (bodyP != NULL)
  {
    CorNode* prioP = corTreeLookup(bodyP, "snapshotPriority");
    if (prioP != NULL)
    {
      long pn = (prioP->type == CorInt)  ? (long) prioP->value.i
              : (prioP->type == CorFloat) ? (long) prioP->value.f
              : -1L;
      if (pn < 1 || pn > 10)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
                "'snapshotPriority' must be an integer between 1 and 10");
        return true;
      }
      CorNode* dest = corTreeLookup(newTree, "snapshotPriority");
      if (dest != NULL) dest->value.i = pn;
      else              corTreeChildAdd(newTree, corTreeInteger(corRest.kallocP, "snapshotPriority", pn));
    }

    const char* COPY_OVER[] = { "snapshotLifetime", "endpoint", "receiverInfo", NULL };
    for (int i = 0; COPY_OVER[i] != NULL; i++)
    {
      CorNode* fP = corTreeLookup(bodyP, COPY_OVER[i]);
      if (fP == NULL) continue;
      CorNode* clone = corTreeClone(corRest.kallocP, fP);
      CorNode* dest = corTreeLookup(newTree, COPY_OVER[i]);
      if (dest != NULL) corTreeChildReplace(newTree, dest, clone);
      else              corTreeChildAdd(newTree, clone);
    }
  }

  uint64_t now = corRest.requestStartTime;
  uint64_t exp = now + 3600ULL * 1000000000ULL;
  replaceString(newTree, "id",             (char*) newId);
  replaceString(newTree, "createdAt",      nsToIso(now));
  replaceString(newTree, "modifiedAt",     nsToIso(now));
  replaceString(newTree, "expiresAt",      nsToIso(exp));
  replaceString(newTree, "lastUsedAt",     nsToIso(now));
  // § 16.3.4 — clone enters as "preparing"; entity copy is
  // synchronous below so we transition to the source's status (or
  // failure if no entities to copy) before returning.
  replaceString(newTree, "snapshotStatus", "preparing");

  // Strip *Details from cloned tree — they belong to the source's
  // execution and would mislead readers of the clone.
  CorNode* d1 = corTreeLookup(newTree, "snapshotQueriesDetails");
  if (d1 != NULL) corTreeChildRemove(newTree, d1);
  CorNode* d2 = corTreeLookup(newTree, "snapshotTemporalQueriesDetails");
  if (d2 != NULL) corTreeChildRemove(newTree, d2);

  // Returned PINNED (unpinned on every return below); NULL also when a concurrent request took
  // the id after the check above - still a 409
  LdSnapshotCacheItem* newItemP = ldSnapshotCacheItemAdd(cacheP, newTree);
  if (newItemP == NULL)
  {
    LdSnapshotCacheItem* otherP = ldSnapshotCacheItemLookupPinned(cacheP, newId);

    if (otherP != NULL)
    {
      ldSnapshotCacheItemUnpin(otherP);
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists",
              "Snapshot '%s' already exists", newId);
    }
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "snapshot cache add failed");
    return true;
  }

  // Published with a RELEASE store - as postSnapshot does, for snapshotTenantsVisit
  Tenant* snapTenantP = snapshotTenantCreate(tenantP, newItemP);
  __atomic_store_n(&newItemP->snapTenantP, snapTenantP, __ATOMIC_RELEASE);
  if (snapTenantP == NULL)
  {
    ldSnapshotCacheItemDelete(cacheP, newId);
    ldSnapshotCacheItemUnpin(newItemP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "snapshot tenant setup failed");
    return true;
  }

  if (troe.tenantSetup != NULL)
    troe.tenantSetup((Tenant*) newItemP->snapTenantP);

  // Copy frozen entities from source's snap-tenant to the clone's
  // snap-tenant. Streamed via db.entityQuery(source) → db.entityCreate(clone).
  // Phase #140 will swap the read for a cursor-based iterator so the
  // intermediate CorArray vanishes; for now the per-snapshot entity set
  // is bounded by what the source captured.
  int copied = 0;
  Tenant* sourceSnapP = (Tenant*) sourceP->snapTenantP;
  Tenant* cloneSnapP  = (Tenant*) newItemP->snapTenantP;
  if (sourceSnapP != NULL && cloneSnapP != NULL)
  {
    DbQueryFilter all = {0};
    all.unpaged = true;                                // every entity - a zero limit is count-only (DbQueryFilter.h)
    CorNode* arrayP = NULL;
    if (db.entityQuery(sourceSnapP, &all, &arrayP) == DB_OK &&
        arrayP != NULL && arrayP->type == CorArray)
    {
      bool skip = corNgsild.troeSkip;

      corNgsild.troeSkip = true;                       // a copy - the history is copied below (ldSnapshotExec.c)
      for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
      {
        CorNode* idP = corTreeLookup(eP, "id");
        if (idP == NULL) idP = corTreeLookup(eP, "_id");
        if (idP == NULL || idP->type != CorString) continue;

        if (db.entityCreate(cloneSnapP, idP->value.s, eP) == DB_OK)
          copied++;
      }
      corNgsild.troeSkip = skip;
    }

    // Temporal-row copy. No time filter ⇒ all rows. Best-effort:
    // a TRoE plugin without entityTemporalQuery / Create just leaves
    // the clone's temporal store empty (matches the no-capture case).
    if (troe.entityTemporalQuery != NULL && troe.entityTemporalCreate != NULL)
    {
      TroeQueryFilter tqf;
      memset(&tqf, 0, sizeof(tqf));
      TroeRangeInfo   tRange;
      memset(&tRange, 0, sizeof(tRange));

      CorNode* tArr = NULL;
      if (troe.entityTemporalQuery(sourceSnapP, &tqf, &tArr, &tRange) == TROE_OK &&
          tArr != NULL && tArr->type == CorArray)
      {
        for (CorNode* eP = tArr->value.head; eP != NULL; eP = eP->next)
        {
          if (eP->type != CorObject) continue;
          ldSnapshotInstanceIdsRemove(eP);
          troe.entityTemporalCreate(cloneSnapP, eP);
        }
      }
    }
  }

  // Final status. Mirror source's outcome family: if source had
  // entities, clone is "success"; if source was empty, clone is
  // "empty"; if source failed, clone fails.
  const char* finalStatus =
      (sourceP->status == LdSnapshotFailure) ? "failure" :
      (copied > 0)                            ? "success" :
      "empty";

  // The clone is visible in the cache already - its tree changes under the wrlock
  ldSnapshotCacheWrLock(cacheP);
  CorNode* sP = corTreeLookup(newItemP->tree, "snapshotStatus");
  if (sP != NULL && sP->type == CorString)
    sP->value.s = (char*) finalStatus;
  if ((db.snapshotCreate != NULL) && (corTreeLookup(newItemP->tree, "_snapSeq") == NULL))
    corTreeChildAdd(newItemP->tree, corTreeInteger(NULL, "_snapSeq", newItemP->snapSeq));
  CorNode* persistP = (db.snapshotCreate != NULL) ? corTreeClone(corRest.kallocP, newItemP->tree) : NULL;
  ldSnapshotCacheUnlock(cacheP);

  // Persist the clone's metadata so it survives restart. _snapSeq lets
  // the boot reload reconstruct the snap-tenant DB name. A clone of the tree, written unlocked
  // (and a plugin converting in place does not touch the cached one).
  if ((persistP != NULL) && (db.snapshotCreate(tenantP, newItemP->id, persistP) != DB_OK))
  {
    ldSnapshotCacheItemDelete(cacheP, newId);
    ldSnapshotCacheItemUnpin(newItemP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error creating Snapshot '%s'", newId);
    return true;
  }

  ldSnapshotNotify(newItemP, false);

  // 202 Accepted + Location (TS 104 176 § 13.4.3.1)
  corRest.out.httpStatusCode = 202;
  const char* prefix = "/ngsi-ld/v1/snapshots/";
  int locLen = strlen(prefix) + strlen(newId) + 1;
  char* locBuf = (char*) corAlloc(&corRest.kalloc, locLen);
  strcpy(locBuf, prefix);
  strcat(locBuf, newId);
  corRestOutHeaderAdd("Location", locBuf);

  ldSnapshotCacheItemUnpin(newItemP);
  return true;
}
