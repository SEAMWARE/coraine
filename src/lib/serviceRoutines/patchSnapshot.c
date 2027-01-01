//
// FILE            patchSnapshot.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/v1/snapshots/{id} — Update Snapshot Status (§ 16.5).
//
// Mutable members per § 5.2.6.5.4: snapshotPriority, snapshotLifetime,
// endpoint, receiverInfo. Everything else (id, type, snapshotQueries,
// snapshotTemporalQueries, snapshotStatus, snapshotQueriesDetails,
// timestamps) is immutable in this operation.
//
// snapshotLifetime is parsed as an ISO 8601 duration (§ 5.2.41) and
// expiresAt is recomputed as createdAt + duration so the cleanup
// loop can act on the fresh deadline.
//
#include <stdbool.h>                                     // bool
#include <stdint.h>                                      // uint64_t
#include <stdio.h>                                       // snprintf
#include <string.h>                                      // strrchr, strcmp
#include <time.h>                                        // gmtime_r

#include "corRest/CorRestState.h"                          // corRest

#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corTree/corTreeBuilder.h"                      // corTreeString, corTreeInteger, corTreeChildAdd, corTreeChildReplace
#include "corTree/corTreeChildReplace.h"                 // corTreeChildReplace
#include "corTree/corTreeClone.h"                        // corTreeClone
#include "corTree/corTreeFree.h"                         // corTreeFree

#include "corNgsild/corNgsild.h"                           // ldError, corNgsild
#include "corNgsild/LdProblem.h"                          // LD_ERROR_*
#include "corNgsild/LdSnapshotCache.h"                    // LdSnapshotCache, ldSnapshotCacheItemLookup
#include "corNgsild/ldSnapshotNotify.h"                   // ldSnapshotNotify
#include "corNgsild/ldIso8601Duration.h"                  // ldIso8601DurationParseNs

#include "db/DbDriver.h"                                 // db
#include "db/Tenant.h"                                   // Tenant

#include "serviceRoutines/patchSnapshot.h"               // Own interface


//
// nsToIso - format a ns-epoch timestamp as ISO 8601 UTC (long-lived
// allocation in corRest.kalloc, since we hand it to the cache tree).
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



//
// IMMUTABLE_FIELDS - members the client must not include in a fragment: the id and type (§ 5.2.6.5.4: the id
// "cannot be later modified"), and the queries ("can only be set when creating a snapshot, after that it
// becomes read-only").
//
static const char* IMMUTABLE_FIELDS[] = {
  "id", "type",
  "snapshotQueries", "snapshotTemporalQueries",
  NULL
};



//
// OUTPUT_ONLY_FIELDS - § 5.2.6.5.4, the output only members: "In the event that they are provided (in update
// or create operations), NGSI-LD implementations shall ignore them." Taken out of the fragment before it is
// applied and persisted.
//
static const char* OUTPUT_ONLY_FIELDS[] = {
  "snapshotStatus",
  "snapshotQueriesDetails", "snapshotTemporalQueriesDetails",
  "createdAt", "modifiedAt", "expiresAt", "lastUsedAt",
  NULL
};



bool patchSnapshot(void)
{
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  CorNode* fragP  = corRest.in.requestTree;

  const char* slash = strrchr(corRest.in.urlPath, '/');
  const char* id    = (slash != NULL) ? slash + 1 : corRest.in.urlPath;

  if (id == NULL || id[0] == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Component",
            "Snapshot id missing in URL");
    return true;
  }

  if (fragP == NULL || fragP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Object",
            "Snapshot fragment must be a JSON object");
    return true;
  }

  if (tenantP->snapshotCacheP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Snapshot not found",
            "Snapshot '%s' not found", id);
    return true;
  }

  LdSnapshotCache*     cacheP = (LdSnapshotCache*) tenantP->snapshotCacheP;
  LdSnapshotCacheItem* itemP  = ldSnapshotCacheItemLookupPinned(cacheP, id);   // unpinned on every return below
  if (itemP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Snapshot not found",
            "Snapshot '%s' not found", id);
    return true;
  }

  // Reject immutable fields.
  for (int i = 0; IMMUTABLE_FIELDS[i] != NULL; i++)
  {
    if (corTreeLookup(fragP, IMMUTABLE_FIELDS[i]) != NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Immutable Field",
              "field '%s' cannot be modified via PATCH", IMMUTABLE_FIELDS[i]);
      ldSnapshotCacheItemUnpin(itemP);
      return true;
    }
  }

  // Ignore the output only members.
  for (int i = 0; OUTPUT_ONLY_FIELDS[i] != NULL; i++)
  {
    CorNode* outputOnlyP = corTreeLookup(fragP, OUTPUT_ONLY_FIELDS[i]);

    if (outputOnlyP != NULL)
      corTreeChildRemove(fragP, outputOnlyP);
  }

  // Validate snapshotPriority if present.
  CorNode* prioP = corTreeLookup(fragP, "snapshotPriority");
  if (prioP != NULL)
  {
    long pn = (prioP->type == CorInt)  ? (long) prioP->value.i
            : (prioP->type == CorFloat) ? (long) prioP->value.f
            : -1L;
    if (pn < 1 || pn > 10)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
              "'snapshotPriority' must be an integer between 1 and 10");
      ldSnapshotCacheItemUnpin(itemP);
      return true;
    }
  }

  // Validate snapshotLifetime (ISO 8601 duration) if present.
  CorNode* lifeP = corTreeLookup(fragP, "snapshotLifetime");
  int64_t lifeNs = -1;
  if (lifeP != NULL)
  {
    if (lifeP->type != CorString || (lifeNs = ldIso8601DurationParseNs(lifeP->value.s)) < 0)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
              "'snapshotLifetime' must be a positive ISO 8601 duration (e.g. \"PT1H\", \"P1D\")");
      ldSnapshotCacheItemUnpin(itemP);
      return true;
    }
  }

  //
  // The database first: what it did not store is not answered as done. It applies JSON Merge Patch (null → unset;
  // otherwise set/replace), to a copy of the fragment - a plugin may convert it in place. expiresAt = createdAt + the
  // new lifetime is stored too, although clients can't set it directly.
  //
  char* expIso = (lifeNs > 0) ? nsToIso(itemP->createdAt + (uint64_t) lifeNs) : NULL;

  if (db.snapshotUpdate != NULL)
  {
    CorNode* storeP = corTreeClone(corRest.kallocP, fragP);

    if (expIso != NULL)
      corTreeChildAdd(storeP, corTreeString(corRest.kallocP, "expiresAt", expIso));

    if (db.snapshotUpdate(tenantP, id, storeP) != DB_OK)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error updating Snapshot '%s'", id);
      ldSnapshotCacheItemUnpin(itemP);
      return true;
    }
  }

  //
  // The item is pinned; its tree is shared with GET (clones, under the rdlock) and the capture
  // worker (grafts, under the wrlock), so the whole mutation is under the wrlock.
  //
  ldSnapshotCacheWrLock(cacheP);

  // Apply each fragment field to the cached tree (cache allocator is
  // long-lived; we re-stamp by replacing the node when present, adding
  // it otherwise).
  for (CorNode* fP = fragP->value.head; fP != NULL; fP = fP->next)
  {
    if (fP->name == NULL) continue;

    CorNode* dest = corTreeLookup(itemP->tree, fP->name);
    CorNode* clone = corTreeClone(NULL, fP);            // long-lived clone
    if (dest != NULL)
    {
      // itemP->tree is an all-malloc clone — corTreeChildReplace only swaps the
      // pointer, so free the replaced node to avoid orphaning it.
      corTreeChildReplace(itemP->tree, dest, clone);
      corTreeFree(dest);
    }
    else
      corTreeChildAdd(itemP->tree, clone);
  }

  // Refresh modifiedAt on the cached tree (live tree mutation only).
  itemP->modifiedAt = corRest.requestStartTime;
  if (prioP != NULL)
  {
    long pn = (prioP->type == CorInt) ? (long) prioP->value.i : (long) prioP->value.f;
    itemP->priority = (int) pn;
  }

  // expiresAt = createdAt + new lifetime, mirrored to the cache tree.
  // The cache tree must hold long-lived strings (corTreeString with NULL
  // allocator → a copy in the tree heap).
  if (lifeNs > 0)
  {
    itemP->expiresAt = itemP->createdAt + (uint64_t) lifeNs;
    CorNode* dest  = corTreeLookup(itemP->tree, "expiresAt");
    if (dest != NULL)
    {
      // all-malloc clone — corTreeChildRemove only unlinks, so free the old node.
      corTreeChildRemove(itemP->tree, dest);
      corTreeFree(dest);
    }
    corTreeChildAdd(itemP->tree, corTreeString(NULL, "expiresAt", expIso));
  }

  ldSnapshotCacheUnlock(cacheP);

  // § 16.8 — fire SnapshotNotification on any status update.
  ldSnapshotNotify(itemP, false);

  //
  // § 16.5.5 output data is "A JSON-LD object representing the Snapshot status",
  // and the HTTP binding (TS 104-176 § 13.3.3.2) lists 200 OK carrying "the
  // JSON-LD representation of the updated Snapshot status" as the only success
  // response — there is no 204 for this operation.
  //
  // Rendered exactly as Retrieve Snapshot Status renders it: a clone into the
  // per-request kalloc, with the hidden "_snapSeq" boot-reload field stripped.
  //
  ldSnapshotCacheRdLock(cacheP);
  CorNode* clone = corTreeClone(corRest.kallocP, itemP->tree);
  ldSnapshotCacheUnlock(cacheP);
  CorNode* seqP = (clone != NULL) ? corTreeLookup(clone, "_snapSeq") : NULL;
  if (seqP != NULL)
    corTreeChildRemove(clone, seqP);

  ldSnapshotCacheItemUnpin(itemP);

  corRest.out.responseTree   = clone;
  corRest.out.httpStatusCode = 200;
  return true;
}
