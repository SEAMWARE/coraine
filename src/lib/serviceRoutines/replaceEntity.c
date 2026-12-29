//
// FILE            replaceEntity.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PUT /ngsi-ld/v1/entities/{entityId} — Replace Entity.
// TS 104-175 § 10.2.10 / § 8.4.3.
//

#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp, strlen, strcpy
#include <stdlib.h>                                   // free
#include <stdio.h>                                    // snprintf

#include "corRest/CorRestState.h"                       // corRest
#include "corRest/CorRestVerb.h"                        // CorVerbPut

#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/CorNode.h"                          // CorNode
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize

#include "corAlloc/corAlloc.h"                        // corAlloc

#include "corJsonld/corLdInit.h"                      // corLdCoreContext, CORLD_CORE_CONTEXT_URL
#include "corJsonld/corLdCompactTree.h"                 // corLdCompactTreeWith

#include "corNgsild/corNgsild.h"                        // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckEntity.h"                   // ldCheckEntity
#include "corNgsild/LdOp.h"                            // LdOpReplaceEntity
#include "corNgsild/ldApiEntityToDbModel.h"            // ldApiEntityToDbModel
#include "corNgsild/LdProblem.h"                       // LD_ERROR_CONFLICT
#include "corNgsild/LdSubCache.h"                      // LdSubCache
#include "corNgsild/ldSubscriptionNotify.h"            // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                   // ldNotifyDefer
#include "bridge/bridgeServiceSync.h"             // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/distWriteRespond.h"         // entityWriteRespond
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite
#endif

#include "troe/TroeDriver.h"                          // TroeEvent, TroeOp*
#include "troe/troeDispatch.h"                        // troeDeferEntityEvent, troeDeferAttrEvent
#include "troe/troeFromMerge.h"                       // troeDeferRemovedByReplace, troeDeferMembersReplaced

#include "corNgsild/LdRegCache.h"                      // LdRegCache, LdRegCacheItem, LdRegMode, LdRegInfo
#include "corNgsild/ldRegCache.h"                      // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                  // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                        // ldDistOpLoopDetected, ldDistOpSend, ldDistOpBatchErrorAdd
#include "corNgsild/ldEntityFragment.h"                // ldEntityFragmentForInfo
#include "corNgsild/ldTermId.h"                        // ldTermId, CorTerm*

#include "db/DbDriver.h"                              // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                                // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck
#endif
#include "serviceRoutines/entityTypeSelected.h"      // entityTypeSelected
#include "serviceRoutines/replaceEntity.h"            // Own interface



// -----------------------------------------------------------------------------
//
// typeEqual - compare two NGSI-LD entity "type" nodes for equality.
//
// Both must be the same shape (string vs. array) and carry the same set of
// values. String comparison is exact (the values are expanded IRIs).
//
static bool typeEqual(CorNode* a, CorNode* b)
{
  if ((a == NULL) || (b == NULL))
    return false;

  if ((a->type == CorString) && (b->type == CorString))
    return strcmp(a->value.s, b->value.s) == 0;

  if ((a->type != CorArray) || (b->type != CorArray))
    return false;

  for (CorNode* aI = a->value.head; aI != NULL; aI = aI->next)
  {
    if (aI->type != CorString)
      return false;

    bool found = false;
    for (CorNode* bI = b->value.head; bI != NULL; bI = bI->next)
    {
      if ((bI->type == CorString) && (strcmp(aI->value.s, bI->value.s) == 0))
      {
        found = true;
        break;
      }
    }
    if (!found)
      return false;
  }

  for (CorNode* bI = b->value.head; bI != NULL; bI = bI->next)
  {
    if (bI->type != CorString)
      return false;

    bool found = false;
    for (CorNode* aI = a->value.head; aI != NULL; aI = aI->next)
    {
      if ((aI->type == CorString) && (strcmp(bI->value.s, aI->value.s) == 0))
      {
        found = true;
        break;
      }
    }
    if (!found)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// replaceUrl - compose the PUT forward URL for one CSR
//
// <endpoint>/ngsi-ld/v1/entities/<entityId>
//
static char* replaceUrl(const char* endpoint, const char* entityId)
{
  const char* path    = "/ngsi-ld/v1/entities/";
  int         baseLen = strlen(endpoint);
  int         pathLen = strlen(path);
  int         idLen   = strlen(entityId);
  char*       url     = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + 1);
  strcpy(url, endpoint);
  strcpy(url + baseLen, path);
  strcpy(url + baseLen + pathLen, entityId);
  return url;
}



// -----------------------------------------------------------------------------
//
// renderFragmentWithContext - serialize fragment with @context for remote
//
static char* renderFragmentWithContext(CorNode* fragP)
{
  // Strip body @context: forward goes out as application/json + Link.
  CorNode* atCtx = corTreeLookup(fragP, "@context");
  if (atCtx != NULL)
    corTreeChildRemove(fragP, atCtx);

  int   bufSize = corJsonFastRenderSize(fragP) + 1;
  char* buf     = (char*) corAlloc(&corRest.kalloc, bufSize);

  corJsonFastRender(fragP, buf);
  return buf;
}



// -----------------------------------------------------------------------------
//
// replaceEntity -
//
bool replaceEntity(void)
{
  bool ddsAccepted = false;   // a request to the DDS side went out and is not finished: 202, not 204

  const char* entityId = corRest.in.wildcard[0];
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // the stored entity's types - before anything is forwarded, bridged or written
    return true;
#endif
  CorNode*    entityP  = corRest.in.requestTree;

  //
  // Validate payload as a full entity (id + type mandatory, no null-marker).
  //
  if (ldCheckEntity(entityP, LdOpReplaceEntity, NULL, &corRest.kalloc) == false)
    return true;

  //
  // Id consistency: body id (if present) must match URL id
  //
  CorNode* bodyIdP = corTreeLookup(entityP, "id");
  if (bodyIdP != NULL && bodyIdP->type == CorString && strcmp(bodyIdP->value.s, entityId) != 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Entity Id Mismatch",
            "entity id in payload ('%s') does not match URL ('%s')",
            bodyIdP->value.s, entityId);
    return true;
  }

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  //
  // § 9.3.3 guard — a ?local=true write must not produce local data that an
  // exclusive or redirect registration claims.
  //
  if (corNgsild.local == true && tenantP->regCacheP != NULL)
  {
    const char* cRegId = ldRegCacheLocalWriteConflictTree((LdRegCache*) tenantP->regCacheP,
                                                          entityId, entityP, &corRest.kalloc);
    if (cRegId != NULL)
    {
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Inside an exclusive registration",
              "local update overlaps with registration '%s' (§ 9.3.3 — no local data for an exclusive/redirect scope)",
              cRegId);
      return true;
    }
  }


  //
  // Pre-retrieve local entity — used both to enforce the "type shall not
  // change" guard (§ 10.2.10 local procedure) and to detect whether the
  // local path will run at all (if local entity doesn't exist, we skip
  // the local replace and rely on forwards succeeding).
  //
  CorNode* oldStored  = NULL;
  int     rr          = db.entityRetrieve(tenantP, entityId, &oldStored);

  if ((rr == DB_OK) && (entityTypeSelected(oldStored) == false))  // ?type names none of its types (§ 10.2.10.4)
    rr = DB_NOT_FOUND;

  bool    localExists = (rr == DB_OK && oldStored != NULL);

  if (rr != DB_OK && rr != DB_NOT_FOUND)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "database error retrieving entity '%s'", entityId);
    return true;
  }

  //
  // Type-change guard: if a local entity exists, its stored type must match
  // the body's type (Replace Entity must not alter type — coraine policy,
  // stricter than spec's local "completely replace"). Decide this BEFORE
  // any forward: a partial success where local refuses for type reasons
  // would be hard to express in a BatchOperationResult.
  //
  if (localExists)
  {
    CorNode* newTypeP = corTreeLookup(entityP, "type");
    CorNode* oldTypeP = corTreeLookup(oldStored, "type");

    if (!typeEqual(newTypeP, oldTypeP))
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Immutable Field",
              "entity type cannot be changed on Replace");
      return true;
    }
  }

  //
  // Dispatch — § 10.2.10.4 Replace Entity. Skipped when:
  //   - ?local=true;
  //   - no registration cache on tenant;
  //   - incoming Via already carries our own alias (loop — skip forwards,
  //     still run local replace).
  //
  // Per § 10.2.10.4: "Attributes from matching input data are forwarded"
  // for each CSR. ldEntityFragmentForInfo extracts only the attrs from
  // entityP that the CSR's RegistrationInfo claims — id/type/@context
  // are cloned along so the forwarded body is a valid Replace Entity
  // input. Exclusive/redirect DETACH (chop); inclusive CLONE (keep
  // local copy for the post-dispatch remains).
  //
  CorNode* errorsArrayP = corTreeArray(corRest.kallocP, "errors");
  bool    anySucceeded = false;

  // § 6.3.5 single-source error contract — see patchEntity for the full rationale.
  bool    singleAuthoritative = false;   // exactly one exclusive/redirect source, no inclusive
  int     forwardFailCount    = 0;       // forwarded entries that failed (non-2xx, non-404)
  bool    forwardTimedOut     = false;   // that failed forward was a broker per-CSR timeout

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  // Loops handled in the dispatch block (builder marks loop-blocked CSRs; the
  // chop loop turns excl/redirect ones into 508 per TS 104-176 § 6.4.11).

  if (dispatch)
  {
    CorNode* typeP = corTreeLookup(entityP, "type");
    char*   typeArr[2] = { NULL, NULL };
    char**  typeArgP   = NULL;
    if (typeP != NULL && typeP->type == CorString)
    {
      typeArr[0] = typeP->value.s;
      typeArgP   = typeArr;
    }

    LdRegCacheItem** exclV  = NULL;
    LdRegCacheItem** redirV = NULL;
    LdRegCacheItem** inclV  = NULL;
    int exclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, typeArgP, NULL,
                                                  LdRegModeExclusive, &exclV);
    int redirN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, typeArgP, NULL,
                                                  LdRegModeRedirect, &redirV);
    int inclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, typeArgP, NULL,
                                                  LdRegModeInclusive, &inclV);

    singleAuthoritative = ((exclN + redirN) == 1) && (inclN == 0);

    //
    // Attribute chopping per mode (§ 9.3.3 / § 10.2.10.4):
    //   * Exclusive: each CSR owns its claimed attrs uniquely, so detach as we
    //     go — no two exclusives claim the same attribute.
    //   * Redirect: multiple redirect CSRs covering the same entity are meant
    //     to ALL receive the replace (§ 9.3.3 "multiple distinct redirect
    //     registrations can apply at the same time") — clone for each forward
    //     and do a single detach sweep after the last redirect. (D007_01_red
    //     regressed when redirect chopped in-loop: the second CSR saw an empty
    //     fragment and only one of two PUTs was sent.)
    //   * Inclusive: clone — the local replace below still applies these attrs.
    //
    LdDistOpGroup groups[] = {
      { exclV,  exclN,  "exclusive", true  },
      { redirV, redirN, "redirect",  true  },
      { inclV,  inclN,  "inclusive", false },
    };

    LdDistOpEntry* items;
    int n = ldDistOpEntriesBuild(groups, 3, ownAlias,
                                  corRest.serviceP->ldOp, "replaceEntity",
                                  entityId, /*perRi=*/true, entityId, typeArgP, NULL,
                                  errorsArrayP, &items);

    int kept = 0;
    for (int i = 0; i < n; i++)
    {
      bool isExclusive = (items[i].modeIdx == 0);

      CorNode* fragP = ldEntityFragmentForInfo(entityP, items[i].riP, corRest.kallocP,
                                              /*detach=*/isExclusive);
      if (fragP == NULL) continue;

      // Loop-blocked forward (TS 104-176 § 6.4.11): the claimed attrs are chopped from
      // entityP (exclusive in-loop, redirect post-loop) so they won't be
      // replaced locally — for excl/redirect that's 508; inclusive keeps its
      // clone and the local replace serves it, so just drop the forward.
      if (items[i].wouldLoop)
      {
        // Excl/redirect attrs are chopped (won't be replaced locally); flag so
        // a fully-loop-blocked replace flattens its terminal 404 to 508 (TS 104-176 § 6.4.11).
        if (items[i].errorMode)
          corNgsild.loopBlocked508 = true;
        continue;
      }

      // fragP is private (detached or cloned) — compact in place with the
      // per-CSR forward context before rendering the wire body.
      corLdCompactTreeWith(fragP, ldDistOpForwardContext(items[i].csr), &corRest.kalloc);

      char* body = renderFragmentWithContext(fragP);
      items[kept] = items[i];
      items[kept].url     = replaceUrl(items[i].csr->endpoint, entityId);
      items[kept].body    = body;
      items[kept].bodyLen = strlen(body);
      kept++;
    }

    // Post-loop redirect-detach: now that every redirect leg has its clone,
    // strip from the original entity every attribute the redirect legs picked
    // up so the local replace below won't re-store them (redirect data lives
    // on the CSR, not locally).
    for (int i = 0; i < n; i++)
    {
      if (items[i].modeIdx != 1) continue;  // redirect only
      CorNode* drop = ldEntityFragmentForInfo(entityP, items[i].riP, corRest.kallocP,
                                              /*detach=*/true);
      (void) drop;  // freed with the arena
    }

    ldDistOpEntriesPerform(items, kept, CorVerbPut, ownAlias);

    for (int i = 0; i < kept; i++)
    {
      int sc = items[i].statusCode;
      if (sc >= 200 && sc < 300)
        anySucceeded = true;
      else if (sc != 404)
      {
        bool to = items[i].timedOut;   // § 6.3.5: honest per-source 504 on timeout
        ldDistOpBatchErrorAdd(errorsArrayP, entityId, to ? 504 : ((sc >= 400) ? sc : 502),
                              LD_ERROR_INTERNAL_ERROR, to ? "Forward timed out" : "Forward failed",
                              ldDistOpForwardFailureReason(sc, items[i].errorDetail),
                              items[i].csr->regId);
        forwardFailCount++;
        if (to) forwardTimedOut = true;
      }
    }

    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
  }

  //
  // Local replace — § 10.2.10.4: "If the target Entity exists locally,
  // completely replace the existing Entity with the same Entity ID with
  // the new Entity content provided." "New Entity content" here means
  // the body AFTER exclusive/redirect chopping — so the local entity
  // ends up with only the unclaimed attrs.
  //
  // When local doesn't exist but forwards succeeded, we silently skip —
  // the entity is served by the CSRs, not locally. The response
  // decision below still reports 204/207 based on anySucceeded.
  //
  if (localExists && db.entityReplace == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
            "Replace Entity not supported by this DB plugin");
    return true;
  }

  if (localExists)
  {
    // TS 104-176 § 7.3.3.3 — a Replace MUST preserve the entity's createdAt (set when the
    // entity first entered the system); only modifiedAt is bumped. Hand the
    // stored createdAt to ldApiEntityToDbModel so it stamps that instead of
    // 'now'. oldStored is non-NULL here (localExists implies it).
    CorNode* oldCreatedAt  = corTreeLookup(oldStored, "createdAt");
    int64_t  keepCreatedAt = (oldCreatedAt != NULL && oldCreatedAt->type == CorInt) ? oldCreatedAt->value.i : 0;
    ldApiEntityToDbModel(entityP, &corRest.kalloc, keepCreatedAt);

    //
    // Requests to the DDS side go FIRST, never waited for on this route. One
    // Attribute that cannot be sent fails the request with nothing replaced; of
    // several, it is not written - and in a REPLACE, leaving it out would delete
    // it, so it keeps the value it has: not written means unchanged. An error of
    // its own, and the rest goes on (207). See bridgeServiceSync.h.
    //
    BridgeSyncDone syncDone = { { NULL }, 0 };
    AttrsNotWritten notWritten = { 0 };

#if COR_FEATURE_CHANNEL_CHECKS
    if (channelChecksBeforeWrite(tenantP, entityId, entityP, 0, &notWritten) == false)
      return true;  // ldError already set - nothing has been replaced
#endif

    if (bridgeRequestsBeforeWrite(tenantP, entityId, entityP, 0, &syncDone, &notWritten) == false)
      return true;  // ldError already set - nothing has been replaced

    for (int ix = 0; ix < notWritten.n; ix++)
    {
      int     st    = notWritten.statusV[ix];
      CorNode* keptP = corTreeLookup(oldStored, notWritten.attrV[ix]);

      if (keptP != NULL)
        corTreeChildAdd(entityP, corTreeClone(corRest.kallocP, keptP));

      ldDistOpBatchErrorAdd(errorsArrayP, entityId, st,
                            notWritten.typeV[ix],
                            notWritten.titleV[ix],
                            notWritten.reasonV[ix], NULL);
    }

    CorNode* replacedOld = NULL;
    int     r           = db.entityReplace(tenantP, entityId, entityP, &replacedOld);

    bridgeRequestsWritten(&syncDone);   // late replies and goals: released after the notifications
    ddsAccepted = syncDone.accepted;

    if (r == DB_GEO_TYPE_CONFLICT)
    {
      ldGeoTypeConflict();
      return true;
    }

    if (r == DB_INVALID_GEOMETRY)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid GeoProperty",
              "GeoProperty rejected by storage geometry validator (likely self-intersecting or degenerate polygon)");
      return true;
    }

    if (r == DB_OK)
    {
      anySucceeded = true;

      // mongoc's entityReplace renames "id" to "_id" in-place. Restore.
      if (bodyIdP != NULL && bodyIdP->name[0] == '_')
        ldNodeRename(bodyIdP, "id");

      if (tenantP->subCacheP != NULL)
      {
        // A Replace creates/updates/deletes attributes relative to the stored
        // entity. Build the per-attribute change-report (oldStored vs entityP,
        // both DB-model form) so attribute-level and default notificationTrigger
        // subscriptions fire — not just entityUpdated. § 5.2.6.5.2 notificationTrigger.
        LdMergeReport replaceReport;
        replaceReport.changes = NULL;
        ldEntityReplaceReport(oldStored, entityP, &replaceReport);
        ldNotifyDefer((LdSubCache*) tenantP->subCacheP, entityP, LdNotifyEntityUpdate, &replaceReport);
      }

      // TRoE: defer 1 entity-level "replaced" marker + N "attrReplaced"
      // events, one per attr in the new body - and a deletion for every
      // instance the replace removed, whole Attributes and single instances
      // alike: nothing on the read side closes them, the history said they
      // still lived.
      {
        CorNode* typeNode = corTreeLookup(entityP, "type");
        const char* etype = (typeNode != NULL && typeNode->type == CorString) ? typeNode->value.s : NULL;

        TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
        memset(tevP, 0, sizeof(*tevP));
        tevP->op             = TroeOpEntityReplaced;
        tevP->tenantP        = tenantP;
        tevP->entityId       = entityId;
        tevP->entityType     = etype;
        tevP->modifiedAtNs   = corRest.requestStartTime;
        tevP->entitySnapshot = entityP;
        troeDeferEntityEvent(tevP);

        for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrP->next)
        {
          if (attrP->name == NULL)                       continue;
          if (attrP->name[0] == '@')                     continue;
          if (ldTermId(attrP) == CorTermId)  continue;
          if (strcmp(attrP->name, "_id")        == 0)    continue;
          if (ldTermId(attrP) == CorTermType)        continue;
          if (ldTermId(attrP) == CorTermScope)       continue;   // troeDeferMembersReplaced, below
          if (ldTermId(attrP) == CorTermCreatedAt)   continue;
          if (ldTermId(attrP) == CorTermModifiedAt)  continue;
          if (ldTermId(attrP) == CorTermExpiresAt)   continue;   // the entity's, no Attribute: troeDeferMembersReplaced

          TroeEvent* aevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
          memset(aevP, 0, sizeof(*aevP));
          aevP->op             = TroeOpAttrReplaced;
          aevP->tenantP        = tenantP;
          aevP->entityId       = entityId;
          aevP->entityType     = etype;
          aevP->attrName       = attrP->name;
          aevP->modifiedAtNs   = corRest.requestStartTime;
          aevP->attrSnapshot   = attrP;
          aevP->entitySnapshot = entityP;
          troeDeferAttrEvent(aevP);
        }

        troeDeferRemovedByReplace(tenantP, entityId, etype, oldStored, entityP, corRest.requestStartTime);
        troeDeferMembersReplaced(tenantP, entityId, etype, oldStored, entityP, corRest.requestStartTime);
      }
    }
    else if (r != DB_NOT_FOUND)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "database error replacing entity '%s'", entityId);
      return true;
    }
    // DB_NOT_FOUND (race with concurrent delete) tolerated when forwards landed.
  }

  //
  // Response decision matrix:
  //   - nothing succeeded AND no errors → 404 Not Found
  //   - nothing succeeded AND errors[] non-empty → 409 Conflict + body
  //   - something succeeded AND errors[] empty → 204 No Content
  //   - something succeeded AND errors[] non-empty → 207 Multi-Status + body
  //
  int errorsCount = 0;
  for (CorNode* p = errorsArrayP->value.head; p != NULL; p = p->next) errorsCount++;

  if (!anySucceeded && errorsCount == 0)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  if (errorsCount == 0)
  {
    corRest.out.httpStatusCode = (ddsAccepted == true) ? 202 : 204;
    return true;
  }

  // TS 104 176 clause 6.3.5: one source holding it all failed - its error; otherwise 207, a BatchOperationResult
  entityWriteRespond(entityId, anySucceeded, errorsArrayP, singleAuthoritative, forwardFailCount, forwardTimedOut);
  return true;
}
