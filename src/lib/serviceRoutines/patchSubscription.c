//
// FILE            patchSubscription.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stddef.h>                                  // NULL
#include <stdlib.h>                                  // free
#include <string.h>                                  // strcmp

#include "corRest/CorRestState.h"                      // corRest
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corTree/corTreeBuilder.h"                  // corTreeString, corTreeChildAdd
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckSubscription.h"            // ldCheckSubscription
#include "corNgsild/ldCheckDateTime.h"                // ldIsoToNanoseconds
#include "corNgsild/LdOp.h"                           // LdOpUpdateSubscription
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_*
#include "corNgsild/LdPernotCache.h"                  // LdPernotCache
#include "corNgsild/ldPernotCache.h"                  // ldPernotCacheItemLookup, ldPernotCacheItemReplace
#include "corNgsild/LdSubCache.h"                     // LdSubCache, LdSubCacheItem, LdSubSubordinate
#include "corNgsild/ldSubCache.h"                     // ldSubCacheItemRemove, ldSubCacheItemAdd, ldSubRunStateSave/Apply
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampModify
#include "corNgsild/LdRegCache.h"                     // LdRegCache
#include "corNgsild/ldDistSub.h"                      // ldDistSubReconcile, ldDistSubSubordinatesFragment
#include "corNgsild/ldRegSubMerge.h"                  // ldRegSubMerge
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/CorNgsild.h"                      // ldDistributed
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                               // Tenant, tenantApiName

#include "serviceRoutines/geopropertyAnyRefused.h"   // geopropertyAnyRefused, geoQAnyRefused
#include "serviceRoutines/subscriptionQExpand.h"   // subscriptionQExpand
#include "serviceRoutines/subscriptionPickOmit.h"   // subscriptionPickOmitExpand, subscriptionPickOmitCompact
#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authSubscriptionOwnerKeep
#endif
#if COR_FEATURE_SSE
#include "sse/sse.h"                                 // sseEndpointIs
#endif
#include "serviceRoutines/distSubPersist.h"          // distSubPersist
#include "serviceRoutines/patchSubscription.h"       // Own interface
#if !COR_FEATURE_GEOQ
#include "serviceRoutines/geoNotInThisBuild.h"       // geoQueryRefused, geoQRefused
#endif



// -----------------------------------------------------------------------------
//
// patchSubscription -
//
bool patchSubscription(void)
{
  const char* subId    = corRest.in.wildcard[0];
  CorNode*    fragment = corRest.in.requestTree;
  //
  // PATCH body needs at least one updatable field. § 5.2.6.5.2: id and type
  // are read-only; ldParseHook tolerates a `type:"Subscription"` echo for
  // ETSI 029-style PATCHes that carry it for completeness, but a PATCH
  // body whose ONLY contents are id/type is the ETSI 028_05/06 "tried to
  // modify the read-only field" case — surface a 400 with the precise
  // ProblemDetails the test expects.
  //
  if (fragment != NULL && fragment->type == CorObject)
  {
    bool hasUpdatable = false;
    bool sawType      = false;
    bool sawId        = false;
    for (CorNode* c = fragment->value.head; c != NULL; c = c->next)
    {
      if (c->name == NULL)                 continue;
      if (ldTermId(c) == CorTermType)  { sawType = true; continue; }
      if (ldTermId(c) == CorTermId)  { sawId   = true; continue; }
      hasUpdatable = true;
    }
    //
    // 'id' is immutable: present in a PATCH at all — even alongside updatable
    // fields, even as a urn:ngsi-ld:null delete — is a 400, not a silently
    // ignored member. (Don't early-break the scan above, or an updatable field
    // following 'id' would mask it.)
    //
    if (sawId)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Read-Only Field", "'id' cannot be modified");
      return true;
    }
    if (!hasUpdatable)
    {
      if (sawType)
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Read-Only Field",
                "'type' cannot be modified");
      else
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
                "PATCH body must contain at least one updatable field");
      return true;
    }
  }

  //
  // Validate the subscription fragment
  //
  // Fragment validation only (well-formedness). The format value isn't parsed
  // here — it's validated and captured from the merged result below, so the
  // string is matched once. NULL: nothing to capture from the fragment.
#if !COR_FEATURE_GEOQ
  if (geoQRefused(fragment))
    return true;
#endif
#if !COR_FEATURE_GEOPROPERTY_ANY
  if (geoQAnyRefused(fragment))
    return true;
#endif

  if (ldCheckSubscription(fragment, LdOpUpdateSubscription, /*merged*/false, NULL, &corRest.kalloc) == false)
    return true;

  //
  // Per spec 5.8.2.4: expiresAt in the past is an error
  //
  CorNode* expiresAtP = corTreeLookup(fragment, LD_VOCAB_EXPIRES_AT);
  if (expiresAtP != NULL && expiresAtP->type == CorString)
  {
    uint64_t expiresNs = ldIsoToNanoseconds(expiresAtP->value.s);
    if (expiresNs > 0 && expiresNs < corRest.requestStartTime)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
              "'expiresAt' must be a DateTime in the future");
      return true;
    }
  }

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  //
  // Block patching of CSR-subs via this endpoint.
  //
  // Under the CSR-sub cache's rdlock (as postCsourceSubscriptions does) - it had none
  LdSubCache* regSubCacheP = (LdSubCache*) tenantP->regSubCacheP;

  ldSubCacheRdLock(regSubCacheP);
  bool isCsrSub = (regSubCacheP != NULL) && (ldSubCacheItemLookup(regSubCacheP, subId) != NULL);
  ldSubCacheUnlock(regSubCacheP);

  if (isCsrSub)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Subscription not found", "subscription '%s' not found", subId);
    return true;
  }

  //
  // Can't switch between periodic (timeInterval) and normal (watchedAttributes)
  //
  CorNode* tiInFragment = corTreeLookup(fragment, "timeInterval");
  CorNode* waInFragment = corTreeLookup(fragment, LD_VOCAB_WATCHED_ATTRS);
  CorNode* thInFragment = corTreeLookup(fragment, LD_VOCAB_THROTTLING);

  LdPernotCache* pernotCacheP = (LdPernotCache*) tenantP->pernotCacheP;

  ldPernotCacheRdLock(pernotCacheP);   // the loop thread and other requests change it
  bool existingIsPernot = (pernotCacheP != NULL) && (ldPernotCacheItemLookup(pernotCacheP, subId) != NULL);
  ldPernotCacheUnlock(pernotCacheP);

  if (tiInFragment != NULL && !existingIsPernot)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
            "cannot add 'timeInterval' to a non-periodic subscription");
    return true;
  }
  if (existingIsPernot && (waInFragment != NULL || thInFragment != NULL))
  {
    const char* field = (waInFragment != NULL) ? "watchedAttributes" : "throttling";
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
            "cannot add '%s' to a periodic (timeInterval) subscription", field);
    return true;
  }

  //
  // Update Subscription (§ 10.5.3) — the broker owns the merge. Load the current
  // subscription, apply the fragment here (JSON Merge Patch; urn:ngsi-ld:null
  // members, already resolved to CorNull by the validator, delete their target),
  // and hand the DB plugin a complete document to store. Keeping the NGSI-LD
  // merge/delete semantics in the broker means every DB plugin is a dumb store.
  //
  // The whole retrieve → merge → store → cache-refresh runs under the sub-cache
  // write lock so concurrent sub writers serialize (the read-modify-write is not
  // atomic at the DB on its own). The reg-touching reconcile runs AFTER we drop
  // the lock (lock order reg-before-sub), with newItemP pinned so a concurrent
  // sub DELETE can't free it during the reconcile's remote calls.
  //
  if (db.subscriptionReplace == NULL || db.subscriptionRetrieve == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database", "subscription CRUD not supported by this DB plugin");
    return true;
  }

  // The subordinate-sub mapping (§ 10.5.2.4) lives only on the cache item; it
  // would be lost on remove. Detach + reattach across the rebuild.
  LdSubSubordinate* savedSubordinateP     = NULL;
  int               savedSubordinateRunNo = 0;
  LdSubCache*       subCacheP = (LdSubCache*) tenantP->subCacheP;
  LdSubCacheItem*   newItemP  = NULL;

  ldSubCacheWrLock(subCacheP);

  CorNode* mergedSubP = NULL;
  int     rr         = db.subscriptionRetrieve(tenantP, subId, &mergedSubP);

  if ((rr == DB_NOT_FOUND) || ((rr == DB_OK) && (mergedSubP == NULL)))
  {
    ldSubCacheUnlock(subCacheP);
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Subscription not found", "subscription '%s' not found", subId);
    return true;
  }

  if (rr != DB_OK)
  {
    ldSubCacheUnlock(subCacheP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving subscription '%s'", subId);
    return true;
  }

#if COR_FEATURE_SSE
  bool wasStream = sseEndpointIs(mergedSubP);
#endif

  ldRegSubMerge(mergedSubP, fragment, corRest.kallocP);

#if COR_FEATURE_SSE
  if (sseEndpointIs(mergedSubP) != wasStream)
  {
    ldSubCacheUnlock(subCacheP);
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
              "a subscription is on an event stream for its life - made on it, deleted with it: its endpoint is not changed to or from urn:ngsi-ld:self");
    return true;
  }
#endif

  //
  // § 10.5.3.4 — re-validate the COMPLETE merged result before persisting. The
  // fragment validator only sees the members the PATCH carried; invariants that
  // span the whole document (a deleted endpoint.uri, a deleted entity/attribute
  // selector, a deleted notification) only become visible post-merge. Running
  // the Create-grade validator in 'merged' mode enforces the full mandatory /
  // consistency shape while tolerating the server-owned fields (status, …) the
  // stored document legitimately carries.
  //
  LdFormat notifFormat = LdFormatNone;
  if (ldCheckSubscription(mergedSubP, LdOpCreateSubscription, /*merged*/true, &notifFormat, &corRest.kalloc) == false)
  {
    ldSubCacheUnlock(subCacheP);
    return true;  // ldCheckSubscription already raised the 400
  }

  //
  // A periodic subscription must keep its 'timeInterval'. The Create-grade
  // validator doesn't require one (a normal subscription has none), so a PATCH
  // that deletes timeInterval from a periodic sub would otherwise slip through
  // and leave it neither periodic nor watch-driven — guard it explicitly.
  //
  if (existingIsPernot && corTreeLookup(mergedSubP, "timeInterval") == NULL)
  {
    ldSubCacheUnlock(subCacheP);
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
            "'timeInterval' cannot be deleted from a periodic subscription");
    return true;
  }

  //
  // Recompute status (§ 10.5.3.4) from the merged isActive + expiresAt, into the
  // merged document, so the single store below persists it (no extra $set).
  //
  {
    CorNode* isActiveP = corTreeLookup(mergedSubP, LD_VOCAB_IS_ACTIVE);
    CorNode* expiresP = corTreeLookup(mergedSubP, LD_VOCAB_EXPIRES_AT);
    CorNode* statusP  = corTreeLookup(mergedSubP, LD_VOCAB_STATUS);
    bool    isActive  = (isActiveP == NULL || isActiveP->type != CorBoolean || isActiveP->value.b == true);
    bool    isExpired = false;

    if (expiresP != NULL && expiresP->type == CorString)
    {
      uint64_t expiresNs = ldIsoToNanoseconds(expiresP->value.s);
      if (expiresNs > 0 && expiresNs < corRest.requestStartTime)
        isExpired = true;
    }

    const char* newStatus = isExpired ? "expired" : (isActive ? "active" : "paused");

    //
    // Stopped by x-ngsiv2-maxFailsLimit (stored by subStatusStore): stays stopped until this PATCH sets isActive true
    //
    if ((newStatus[0] == 'p') && (statusP != NULL) && (statusP->type == CorString) && (strcmp(statusP->value.s, "stopped") == 0))
      newStatus = "stopped";

    if (statusP != NULL && statusP->type == CorString)
      statusP->value.s = (char*) newStatus;
    else
      corTreeChildAdd(mergedSubP, corTreeString(corRest.kallocP, LD_VOCAB_STATUS, newStatus));
  }

  // A new q is stored with its attribute names EXPANDED, with this request's @context - as on create
  if (corTreeLookup(fragment, "q") != NULL)
    subscriptionQExpand(mergedSubP);

  // A new notification: its pick/omit stored with their attribute names expanded, as on create (an expanded name stays)
  if (corTreeLookup(fragment, "notification") != NULL)
    subscriptionPickOmitExpand(mergedSubP);

  // § 6.4.5 — bump modifiedAt to now; createdAt (from the retrieved tree) stays
  ldSysTimestampModify(mergedSubP);

  int r = db.subscriptionReplace(tenantP, subId, mergedSubP);

  if (r != DB_OK)
  {
    ldSubCacheUnlock(subCacheP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error updating subscription '%s'", subId);
    return true;
  }

#if COR_FEATURE_AUTH
  //
  // Whoever may update it is its owner from now on - how an owner whose credential ran out, or who is not
  // known (an older broker made it), takes it back
  //
  authSubscriptionOwnerKeep(subId);
#endif

  //
  // A periodic subscription lives in the periodic cache, and is replaced THERE. This went on to
  // rebuild it into the change-driven cache, as any other subscription - leaving the periodic one
  // untouched (old interval, endpoint, filters) and adding a copy that fired on entity changes.
  //
  if (existingIsPernot)
  {
    ldSubCacheUnlock(subCacheP);
    ldPernotCacheItemReplace(pernotCacheP, mergedSubP, tenantP, tenantApiName(tenantP));
    corRest.out.httpStatusCode = 204;
    return true;
  }

  // Refresh the cache from the merged document we just stored — no second retrieve.
  if (subCacheP != NULL)
  {
    LdSubCacheItem* oldItemP = ldSubCacheItemLookup(subCacheP, subId);
    LdSubRunState   runState;     // the notifications since the last flush, the last times - not in mergedSubP

    if (oldItemP != NULL)
    {
      ldSubRunStateSave(oldItemP, &runState);
      savedSubordinateP     = oldItemP->subordinateP;
      savedSubordinateRunNo = oldItemP->subordinateRunNo;
      oldItemP->subordinateP = NULL;   // detach so cache-free won't release
    }

    ldSubCacheItemRemove(subCacheP, subId);

    newItemP = ldSubCacheItemAdd(subCacheP, mergedSubP, NULL, notifFormat);

    if ((newItemP != NULL) && (oldItemP != NULL))
      ldSubRunStateApply(newItemP, &runState);

    // Reattach the subordinate mapping that survived the cache rebuild.
    if (newItemP != NULL && savedSubordinateP != NULL)
    {
      // ldSubCacheItemAdd may have parsed a subordinate list from the persisted
      // mergedSubP; the live (saved) mapping is authoritative, so free the
      // freshly-parsed one before overwriting — else it is orphaned (leak).
      ldSubCacheSubordinatesFree(newItemP->subordinateP);
      newItemP->subordinateP     = savedSubordinateP;
      newItemP->subordinateRunNo = savedSubordinateRunNo;
      savedSubordinateP          = NULL;   // ownership transferred
    }

    if (newItemP != NULL)
      ldSubCacheItemPin(newItemP);
  }
  ldSubCacheUnlock(subCacheP);

  // § 10.5.3.4 — reconcile the subordinate set against the patched entity filter
  // (PATCH still-matching derivatives, DELETE no-longer-overlapping ones, fan
  // out new matches). Touches the reg cache + remote I/O — lock-free, pinned.
  // Best-effort — remote failures don't roll back local state.
  if (newItemP != NULL && tenantP->regCacheP != NULL && ldDistributed)
  {
    const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);
    ldDistSubReconcile(newItemP, fragment, (LdRegCache*) tenantP->regCacheP, ownAlias,
                       distSubPersist, tenantP);
  }
  if (newItemP != NULL)
    ldSubCacheItemUnpin(newItemP);

  // If the cache rebuild bailed before re-adding (DB retrieve failure),
  // the saved subordinate list still needs freeing — its ownership was
  // detached from the now-removed cache item.
  if (savedSubordinateP != NULL)
  {
    LdSubSubordinate* sub = savedSubordinateP;
    while (sub != NULL)
    {
      LdSubSubordinate* next = sub->next;
      free(sub->remoteSubId);
      free(sub->regId);
      free(sub);
      sub = next;
    }
  }

  corRest.out.httpStatusCode = 204;
  return true;
}
