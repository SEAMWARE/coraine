//
// FILE            patchCsourceRegistration.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/v1/csourceRegistrations/{registrationId}  (NGSI-LD § 12.2.3)
//
#include <stddef.h>                                  // NULL

#include "corRest/CorRestState.h"                      // corRest
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckRegistration.h"            // ldCheckRegistration
#include "corNgsild/LdOp.h"                           // LdOpUpdateRegistration
#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem
#include "corNgsild/ldRegCache.h"                     // ldRegCacheItemLookup, ldRegCacheItemRemove, ldRegCacheItemAdd, ldRegRunStateCarry, ldRegCountersStrip
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldCsrSubNotify.h"                 // ldCsrSubMatchingSubIds, ldCsrSubOnRegUpdate
#include "corNgsild/ldDistSub.h"                      // ldDistSubOnRegUpdate
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldRegSubMerge.h"                  // ldRegSubMerge
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampModify

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                               // Tenant

#include "serviceRoutines/regConflictCheck.h"        // regConflictCheck, regModeOf
#include "serviceRoutines/distSubPersist.h"          // distSubPersist
#include "serviceRoutines/patchCsourceRegistration.h" // Own interface



// -----------------------------------------------------------------------------
//
// patchCsourceRegistration -
//
bool patchCsourceRegistration(void)
{
  const char* regId    = corRest.in.wildcard[0];
  CorNode*    fragment = corRest.in.requestTree;

  if ((fragment != NULL) && (fragment->type == CorObject))   // § 5.2.6.5.3's read-only members: ignored, the stored ones kept
    ldRegCountersStrip(fragment);

  if (ldCheckRegistration(fragment, LdOpUpdateRegistration, /*merged*/false, &corRest.kalloc) == false)
    return true;

  if (db.registrationUpdate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database", "registration CRUD not supported by this DB plugin");
    return true;
  }

  //
  // § 12.4.7 — snapshot which CSR-subs match the CSR PRE-update. The
  // old cache item's pre-parsed fields are freed by ldRegCacheItemRemove
  // below, so the "was matching" set has to be captured now. Borrowed
  // subId pointers are stable for the sub cache's lifetime.
  //
  // The whole snapshot → DB update → cache refresh is one atomic unit under
  // the reg-cache WRITE lock: it serializes concurrent CSR CRUD (which would
  // otherwise corrupt the shared list / free an item a reader holds) and
  // excludes the match-path readers. Held across the DB round-trips so the
  // cache always reflects the DB write that this PATCH performed.
  //
  Tenant*     tenantP   = (Tenant*) corNgsild.tenantP;
  LdRegCache* regCacheP = (LdRegCache*) tenantP->regCacheP;
  char**      wasMatchingIds = NULL;

  ldRegCacheSubordinatesWrLock(regCacheP);
  ldRegCacheWrLock(regCacheP);

  if (regCacheP != NULL && tenantP->regSubCacheP != NULL)
  {
    LdRegCacheItem* oldItemP = ldRegCacheItemLookup(regCacheP, regId);
    if (oldItemP != NULL)
      wasMatchingIds = ldCsrSubMatchingSubIds((LdSubCache*) tenantP->regSubCacheP, oldItemP, &corRest.kalloc);
  }

  //
  // The broker owns the merge (§ 12.2.3.4 / TS 104-175 clause-8). Load the current
  // registration, apply the update fragment here — JSON Merge Patch, with
  // urn:ngsi-ld:null members (already resolved to CorNull by the validator)
  // deleting their target — and hand the DB plugin a complete document to store.
  // Keeping the NGSI-LD merge/delete semantics in the broker means every DB
  // plugin is a dumb store and none of them re-implement (and drift on) it.
  //
  CorNode* mergedRegP = NULL;
  int     rr         = (db.registrationRetrieve != NULL) ? db.registrationRetrieve(tenantP, regId, &mergedRegP) : DB_NOT_FOUND;

  if ((rr == DB_NOT_FOUND) || ((rr == DB_OK) && (mergedRegP == NULL)))
  {
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Registration not found", "registration '%s' not found", regId);
    return true;
  }

  if (rr != DB_OK)
  {
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving registration '%s'", regId);
    return true;
  }

  ldRegSubMerge(mergedRegP, fragment, corRest.kallocP);

  //
  // § 12.2.3.4 — re-validate the COMPLETE merged result before persisting. The
  // fragment validator only sees the members the PATCH carried; cross-member
  // invariants — auxiliary mode vs write operations, exclusive mode vs the
  // information[] structure (§ 9.3.3), a TimeInterval whose startAt/endAt
  // straddle the deep-merge — only become visible in the merged document.
  // Running the Create-grade validator in 'merged' mode enforces the full
  // mandatory/consistency shape while tolerating a stored-and-elapsed expiresAt
  // and the server-owned fields the stored registration carries.
  //
  if (ldCheckRegistration(mergedRegP, LdOpCreateRegistration, /*merged*/true, &corRest.kalloc) == false)
  {
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    return true;  // ldCheckRegistration already raised the 400
  }

  //
  // § 12.2.3.4 — the merge may have turned the registration exclusive/redirect
  // or widened its entity/attribute coverage. Re-run the same mode-conflict
  // check the create path enforces, skipping this registration's own (still
  // cached, pre-update) entry: a PATCH must not install a registration that a
  // direct create would have rejected with 409.
  //
  if (regConflictCheck(mergedRegP, regModeOf(mergedRegP), regId, &corRest.kalloc))
  {
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    return true;  // regConflictCheck already raised the 409 ldError
  }

  // § 6.4.5 — bump modifiedAt to now; createdAt (from the retrieved tree) stays
  ldSysTimestampModify(mergedRegP);

  int r = db.registrationUpdate(tenantP, regId, mergedRegP);

  if (r != DB_OK)
  {
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error updating registration '%s'", regId);
    return true;
  }

  // Refresh the cache from the merged document we just stored — no second
  // retrieve. Safe under the wrlock: no reader can be walking the list and no
  // other writer can be mid-mutation, so the transient add→remove is exclusive.
  //
  // § 10.5.2.4 — the new item is added BEFORE the old one is removed: the
  // entity-subs' subordinates on this CSR compare the two (one no longer
  // matching, or whose CSR moved, is DELETEd where the old item points; one
  // newly matching is POSTed where the new one does). ldRegCacheItemAdd
  // appends and ldRegCacheItemRemove takes the FIRST item with the id - the
  // old one.
  //
  // Both pinned, and the cache's lock let go: what is left waits for others (the Context Sources, the receivers
  // of the notifications).
  //
  LdRegCacheItem* oldItemP = NULL;
  LdRegCacheItem* newItemP = NULL;
  if (regCacheP != NULL)
  {
    oldItemP = ldRegCacheItemLookup(regCacheP, regId);
    newItemP = ldRegCacheItemAdd(regCacheP, mergedRegP, &corRest.kalloc);

    // The counters kept, with what of them is not written yet (ldRegStatsFlush). The cooldown ends - modifiedAt is now (ldDistOpCsrInCooldown)
    if ((oldItemP != NULL) && (newItemP != NULL))
      ldRegRunStateCarry(oldItemP, newItemP);

    ldRegCacheItemPin(oldItemP);
    ldRegCacheItemPin(newItemP);

    if (oldItemP != NULL)
      ldRegCacheItemRemove(regCacheP, regId);
  }
  ldRegCacheUnlock(regCacheP);

  if (oldItemP != NULL && newItemP != NULL && tenantP->subCacheP != NULL)
  {
    const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);
    ldDistSubOnRegUpdate((LdSubCache*) tenantP->subCacheP, oldItemP, newItemP, ownAlias, distSubPersist, tenantP);
  }

  //
  // Fan out updated / newlyMatching / noLongerMatching notifications.
  //
  if (newItemP != NULL && tenantP->regSubCacheP != NULL)
    ldCsrSubOnRegUpdate((LdSubCache*) tenantP->regSubCacheP, newItemP, wasMatchingIds);

  ldRegCacheSubordinatesUnlock(regCacheP);
  ldRegCacheItemUnpin(oldItemP);
  ldRegCacheItemUnpin(newItemP);

  corRest.out.httpStatusCode = 204;
  return true;
}
