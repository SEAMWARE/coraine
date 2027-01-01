//
// FILE            postEntityAttrs.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entities/{entityId}/attrs — Append Attributes (§ 10.2.4).
//

#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp, strlen, strcpy, memcpy
#include <stdlib.h>                                   // free
#include <stdio.h>                                    // snprintf
#include <regex.h>                                    // regexec

#include "corBase/corUriPasswordMask.h"                 // corUriPasswordMask
#include "corRest/CorRestState.h"                       // corRest
#include "corRest/CorRestVerb.h"                        // CorVerbPost
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize

#include "corJsonld/corLdCompact.h"                   // corLdCompact
#include "corJsonld/corLdInit.h"                      // corLdCoreContext, CORLD_CORE_CONTEXT_URL

#include "corNgsild/corNgsild.h"                        // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckEntity.h"                   // ldCheckEntity
#include "corNgsild/LdOp.h"                            // LdOpAppendAttrs
#include "corNgsild/ldApiEntityToDbModel.h"            // ldApiEntityToDbModel
#include "corNgsild/ldEntityMerge.h"                   // LdMergeReport
#include "corNgsild/LdVocab.h"                         // LD_VOCAB_*
#include "corNgsild/ldSubCache.h"                      // ldSubCacheEmpty
#include "corNgsild/LdSubCache.h"                      // LdSubCache
#include "corNgsild/ldSubscriptionNotify.h"            // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                   // ldNotifyDefer
#include "bridge/bridgeServiceSync.h"             // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite
#endif

#include "troe/troeFromMerge.h"                       // troeDeferAttrEventsFromMerge
#include "troe/troeDispatch.h"                        // troeEventsOn

#include "corNgsild/LdRegCache.h"                      // LdRegCache, LdRegCacheItem, LdRegMode, LdRegInfo
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                        // ldDistOpLoopDetected, ldDistOpSend, ldDistOpCsrWouldLoop
#include "corNgsild/ldEntityFragment.h"                // ldEntityFragmentForInfo
#include "corNgsild/ldWriteResult.h"                   // LdWriteResult, ldWriteResultMerge, ldWriteResult*Add
#include "corNgsild/ldIsEntityKeyword.h"               // ldIsNotAttributeName
#include "corNgsild/ldTermId.h"                        // ldTermId, CorTerm*

#include "db/DbDriver.h"                              // db, DB_OK, DB_NOT_FOUND
#include "db/dbEntityTypeV.h"                         // dbEntityTypeV
#include "db/Tenant.h"                                // Tenant

#include "corLog/corLog.h"                            // COR_T
#include "coraineTraceLevels.h"                      // CtDistOpRequest

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck
#endif
#include "serviceRoutines/entityTypeSelected.h"      // entityTypeSelected
#include "serviceRoutines/postEntityAttrs.h"          // Own interface



// -----------------------------------------------------------------------------
//
// attrsUrl - compose the POST forward URL for one CSR
//
//   <endpoint>/ngsi-ld/v1/entities/<entityId>/attrs[?options=noOverwrite]
//
static char* attrsUrl(const char* endpoint, const char* entityId, bool noOverwrite)
{
  const char* path    = "/ngsi-ld/v1/entities/";
  const char* suffix  = "/attrs/";   // trailing slash matches the TS 104-176 § 7.4.2 spec
                                     // URI template — and the ETSI HttpCtrl
                                     // stub matcher is strict on URL, so a
                                     // stubbed `…/attrs/` won't match `…/attrs`.
  const char* qs      = noOverwrite ? "?options=noOverwrite" : "";
  int         baseLen = strlen(endpoint);
  int         pathLen = strlen(path);
  int         idLen   = strlen(entityId);
  int         sufLen  = strlen(suffix);
  int         qsLen   = strlen(qs);
  char*       url     = (char*) corAlloc(&corRest.kalloc,
                                         baseLen + pathLen + idLen + sufLen + qsLen + 1);
  char*       p       = url;
  memcpy(p, endpoint, baseLen); p += baseLen;
  memcpy(p, path,     pathLen); p += pathLen;
  memcpy(p, entityId, idLen);   p += idLen;
  memcpy(p, suffix,   sufLen);  p += sufLen;
  memcpy(p, qs,       qsLen);   p += qsLen;
  *p = 0;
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
// updatedRemove - take an Attribute out of updated[] again
//
static void updatedRemove(CorNode* updatedP, const char* attrName)
{
  for (CorNode* p = updatedP->value.head; p != NULL; p = p->next)
  {
    if ((p->type == CorString) && (strcmp(p->value.s, attrName) == 0))
    {
      corTreeChildRemove(updatedP, p);
      return;
    }
  }
}



// -----------------------------------------------------------------------------
//
// classifyAndChopLocal - noOverwrite filter against local existing entity
//
// For the (possibly chopped) fragment remaining after distops, apply
// noOverwrite semantics vs the local entity: strip conflicting
// instances, record them in notUpdatedP, and emit updated[] for what
// survives.
//
static void classifyAndChopLocal(CorNode* fragment, CorNode* existing, bool noOverwrite,
                                 CorNode* updatedP, CorNode* notUpdatedP)
{
  if (fragment == NULL || existing == NULL) return;

  CorNode* fAttrP = fragment->value.head;
  while (fAttrP != NULL)
  {
    CorNode* nextAttr = fAttrP->next;
    if (ldIsNotAttribute(fAttrP) || fAttrP->type != CorObject)
    {
      fAttrP = nextAttr;
      continue;
    }

    CorNode*    tAttrP    = corTreeLookup(existing, fAttrP->name);
    // § 6.2.3: a 207 body carries Fully Qualified Names, so no compaction here.
    const char* attrFqn = fAttrP->name;
    bool        anyConflict = false;
    bool        anyKept     = false;

    if (tAttrP != NULL)
    {
      CorNode* fInstP = fAttrP->value.head;
      while (fInstP != NULL)
      {
        CorNode* nextInst = fInstP->next;
        if (fInstP->type == CorObject)
        {
          CorNode* tInstP = corTreeLookup(tAttrP, fInstP->name);
          if (tInstP != NULL)
          {
            anyConflict = true;
            if (noOverwrite)
            {
              corTreeChildRemove(fAttrP, fInstP);
              fInstP = nextInst;
              continue;
            }
          }
        }
        anyKept = true;
        fInstP = nextInst;
      }
    }
    else
    {
      anyKept = true;
    }

    if (noOverwrite && anyConflict)
      ldWriteResultNotUpdatedAdd(notUpdatedP, attrFqn, "Attribute already exists", NULL, 0);

    if (!anyKept)
      corTreeChildRemove(fragment, fAttrP);
    else
      ldWriteResultUpdatedAdd(updatedP, attrFqn);

    fAttrP = nextAttr;
  }
}



// -----------------------------------------------------------------------------
//
// postEntityAttrs -
//
bool postEntityAttrs(void)
{
  bool ddsAccepted = false;   // a request to the DDS side went out and is not finished: 202, not 204

  const char* entityId = corRest.in.wildcard[0];
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // the stored entity's types - before anything is forwarded, bridged or written
    return true;
#endif
  CorNode*    fragment = corRest.in.requestTree;

  if (ldCheckEntity(fragment, LdOpAppendAttrs, NULL, &corRest.kalloc) == false)
    return true;

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  bool    noOverwrite = corNgsild.noOverwrite;
  //
  // § 9.3.3 guard — a ?local=true write must not produce local data that an
  // exclusive or redirect registration claims.
  //
  if (corNgsild.local == true && tenantP->regCacheP != NULL)
  {
    const char* cRegId = ldRegCacheLocalWriteConflictTree((LdRegCache*) tenantP->regCacheP,
                                                          entityId, fragment, &corRest.kalloc);
    if (cRegId != NULL)
    {
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Inside an exclusive registration",
              "local update overlaps with registration '%s' (§ 9.3.3 — no local data for an exclusive/redirect scope)",
              cRegId);
      return true;
    }
  }


  //
  // DistOps dispatch (§ 10.2.4.4). Skipped on ?local=true, no regCache,
  // or Via loop. exclusive/redirect chop, inclusive clones.
  //
  // Fragment is in API form. ldEntityFragmentForInfo extracts per-CSR
  // slices (whose attrs match the CSR's attributeNames)
  // and, when detach=true, removes them from the original fragment so
  // exclusive-claimed attrs don't leak to the local path. Forward body
  // is the slice rendered with @context; CSR endpoint gets a POST to
  // <endpoint>/ngsi-ld/v1/entities/<id>/attrs (?options=noOverwrite
  // preserved).
  //
  CorNode* updatedP   = corTreeArray(corRest.kallocP, "updated");
  CorNode* notUpdatedP = corTreeArray(corRest.kallocP, "notUpdated");

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  // A loop (§ 9.7) no longer skips dispatch: exclusive/redirect attrs are
  // chopped and recorded as loop-blocked rather than forwarded (TS 104-176 § 6.4.11); an
  // all-external loop flattens the terminal 404 below to 508.
  bool loopSeen    = (dispatch && ldDistOpLoopDetected(ownAlias));
  bool loopBlocked = false;

  bool anyCsrSucceeded = false;

  if (dispatch)
  {
    CorNode* typeP = corTreeLookup(fragment, "type");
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

    //
    // No type in the request: the local copy's, to know which parts of a registration cover the entity -
    // read only when a registration matched at all
    //
    if ((typeArgP == NULL) && ((exclN + redirN + inclN) > 0))
      typeArgP = dbEntityTypeV(tenantP, entityId);

    COR_T(CtDistOpRequest, "postEntityAttrs dispatch: entityId=%s type=%s excl=%d redir=%d incl=%d",
          entityId, typeArgP != NULL ? typeArgP[0] : "(none)", exclN, redirN, inclN);

    LdRegCacheItem** groups[]  = { exclV,       redirV,     inclV      };
    int              counts[]  = { exclN,       redirN,     inclN      };
    const char*      modeTag[] = { "exclusive", "redirect", "inclusive" };
    bool             opConf[]  = { true,        true,       false      };

    int total = 0;
    for (int g = 0; g < 3; g++)
      for (int i = 0; i < counts[g]; i++)
        for (LdRegInfo* riP = groups[g][i]->infoV; riP != NULL; riP = riP->next) total++;

    LdDistOpBatchItem*   items   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchItem));
    memset(items, 0, total * sizeof(LdDistOpBatchItem));
    LdDistOpBatchResult* results = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchResult));
    CorNode**            itemFrag = (CorNode**) corAlloc(&corRest.kalloc, total * sizeof(CorNode*));
    int                  itemCount = 0;
    memset(results, 0, total * sizeof(LdDistOpBatchResult));

    //
    // groups[] is iterated exclusive → redirect → inclusive.
    //   * Exclusive (g==0): each CSR owns its claimed attrs uniquely;
    //     detach as we go.
    //   * Redirect (g==1): multiple redirect CSRs covering the same
    //     entity must ALL receive the same fragment; clone here and
    //     do one detach sweep after the loop.
    //   * Inclusive (g==2): clone — local merge keeps them.
    //
    for (int g = 0; g < 3; g++)
    {
      for (int i = 0; i < counts[g]; i++)
      {
        LdRegCacheItem* csr = groups[g][i];
        if (csr->endpoint == NULL)                    continue;
        bool loop = loopSeen || ldDistOpCsrWouldLoop(csr, ownAlias);

        bool opSupported = ldRegOpSupported(csr, corRest.serviceP->ldOp);

        for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
        {
          if (!ldRegInfoCoversEntity(riP, entityId, typeArgP)) continue;

          CorNode* fragP = ldEntityFragmentForInfo(fragment, riP, corRest.kallocP, /*detach=*/(g == 0));
          if (fragP == NULL) continue;

          if (!opSupported)
          {
            if (!opConf[g]) continue;
            char reason[256];
            snprintf(reason, sizeof(reason),
                     "%s registration does not support appendAttrs", modeTag[g]);
            ldWriteResultFragNotUpdated(notUpdatedP, fragP, reason, csr->regId, 0);
            continue;
          }

          // Loop-blocked forward (TS 104-176 § 6.4.11): fragP's attrs are chopped, so for
          // excl/redirect record them as not-updated (loop) and remember it so
          // an all-external loop flattens to 508; inclusive keeps its clone.
          if (loop)
          {
            if (opConf[g])
            {
              loopBlocked = true;
              ldWriteResultFragNotUpdated(notUpdatedP, fragP,
                                          "loop detected: registration resolves back to this broker", csr->regId, 0);
            }
            continue;
          }

          char* body = renderFragmentWithContext(fragP);
          items[itemCount].csr     = csr;
          items[itemCount].url     = attrsUrl(csr->endpoint, entityId, noOverwrite);
          items[itemCount].body    = body;
          items[itemCount].bodyLen = strlen(body);
          char shown[1024];
          COR_T(CtDistOpRequest, "forward: POST %s", corUriPasswordMask(items[itemCount].url, shown, sizeof(shown)));
          itemFrag[itemCount]      = fragP;
          itemCount++;
        }
      }
    }

    // Post-loop redirect-detach: strip from the source fragment every
    // attribute the redirect group cloned, so the local store below
    // only sees what's left.
    for (int i = 0; i < counts[1]; i++)
    {
      LdRegCacheItem* csr = groups[1][i];
      if (csr->endpoint == NULL)                  continue;
      // Detach redirect attrs whether forwarded or loop-blocked — a
      // redirect-owned attr must not be stored locally either way.
      for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
      {
        if (!ldRegInfoCoversEntity(riP, entityId, typeArgP)) continue;
        CorNode* drop = ldEntityFragmentForInfo(fragment, riP, corRest.kallocP, /*detach=*/true);
        (void) drop;
      }
    }

    if (itemCount > 0)
    {
      ldDistOpSendMulti(items, itemCount, CorVerbPost, ownAlias, results);

      // Merge every CSR response into one UpdateResult. A CSR's 207 carries its
      // own partial result and must be folded in (not swallowed as a clean 2xx);
      // a 404 from an inclusive/redirect leg is benign. tolerate404=true keeps the
      // long-standing idempotent reading.
      LdWriteResult wr;
      ldWriteResultInit(&wr, updatedP, notUpdatedP);

      for (int i = 0; i < itemCount; i++)
      {
        COR_T(CtDistOpRequest,
              "forward result %d/%d: url=%s status=%d errorDetail=%s bodyLen=%d",
              i + 1, itemCount, items[i].url, results[i].statusCode,
              (results[i].errorDetail != NULL ? results[i].errorDetail : "(none)"),
              results[i].responseBodyLen);

        ldWriteResultMerge(&wr, items[i].csr->regId,
                           results[i].statusCode, results[i].errorDetail,
                           results[i].responseTree,
                           itemFrag[i], /* tolerate404 = */ true);
      }

      if (wr.anyOk)
        anyCsrSucceeded = true;
    }

    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
  }

  //
  // Local path — what's left of the fragment (exclusive/redirect chop
  // removed their claims). If the fragment still has attrs, try local;
  // otherwise skip.
  //
  // localHasAttrs is true when the fragment carries anything the local
  // DB layer needs to persist — attributes OR a scope update. type and
  // id are intentionally NOT counted (POST /attrs doesn't add types,
  // § 10.2.4 §  4.5.6, and id is immutable). `scope` flows through
  // ldEntityAttrsSet::applyScope and respects ?options=noOverwrite.
  bool localHasAttrs = false;
  for (CorNode* c = fragment->value.head; c != NULL; c = c->next)
  {
    if (c->name == NULL)               continue;
    if (c->name[0] == '@')             continue;
    if (ldTermId(c) == CorTermId)    continue;
    if (ldTermId(c) == CorTermType)  continue;
    localHasAttrs = true;
    break;
  }

  CorNode* existing = NULL;
  int     rr       = DB_NOT_FOUND;
  if (localHasAttrs || !anyCsrSucceeded)
    rr = db.entityRetrieve(tenantP, entityId, &existing);

  // The store did not answer: whether the entity is there is not known - and nothing of it was written here
  if ((rr != DB_OK) && (rr != DB_NOT_FOUND))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving entity '%s'", entityId);
    return true;
  }

  if ((rr == DB_OK) && (entityTypeSelected(existing) == false))
    rr = DB_NOT_FOUND;

  if (rr != DB_OK && !anyCsrSucceeded)
  {
    // Entity unknown locally AND no CSR landed. If a loop-blocked exclusive/
    // redirect registration consumed the request, the data is held externally
    // and unreachable via the loop → 508 (TS 104-176 § 6.4.11); else 404 per § 10.2.4.4.
    if (loopBlocked)
      ldError(508, LD_ERROR_LOOP_DETECTED, "Loop Detected",
              "loop detected: entity '%s' is held by an exclusive/redirect registration that resolves back to this broker", entityId);
    else
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  //
  // An API plugin's word on its own route's update (corNgsild.attrsAppendHook): on the entity just read - no read of
  // its own - before anything is written
  //
  if ((corNgsild.attrsAppendHook != NULL) && localHasAttrs && (rr == DB_OK) && (existing != NULL))
  {
    if (corNgsild.attrsAppendHook(corNgsild.attrsAppendHookCtx, existing, fragment) == false)
      return true;
  }

  if (localHasAttrs && rr == DB_OK && existing != NULL)
  {
    ldApiEntityToDbModel(fragment, &corRest.kalloc, 0);
    classifyAndChopLocal(fragment, existing, noOverwrite, updatedP, notUpdatedP);

    if (db.entityAttrsSet == NULL)
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Append Attributes not supported by this DB plugin");
      return true;
    }

    BridgeSyncDone syncDone = { { NULL }, 0 };
    AttrsNotWritten notWritten = { 0 };

    //
    // Requests to the DDS side go FIRST, never waited for on this route. One
    // Attribute that cannot be sent fails the request with nothing written; of
    // several, it is left out - not updated - and the rest goes on (207). See
    // bridgeServiceSync.h.
    //
#if COR_FEATURE_CHANNEL_CHECKS
    if (channelChecksBeforeWrite(tenantP, entityId, fragment, 0, &notWritten) == false)
      return true;  // ldError already set - nothing has been written
#endif

    if (bridgeRequestsBeforeWrite(tenantP, entityId, fragment, 0, &syncDone, &notWritten) == false)
      return true;  // ldError already set - nothing has been written

    for (int ix = 0; ix < notWritten.n; ix++)
    {
      updatedRemove(updatedP, notWritten.attrV[ix]);
      ldWriteResultNotUpdatedAdd(notUpdatedP, notWritten.attrV[ix], notWritten.reasonV[ix], NULL, notWritten.statusV[ix]);
    }

    //
    // Nothing to write only when the DDS step TOOK SOMETHING OUT and left no
    // Attribute - an empty write would still stamp modifiedAt and could notify.
    //
    bool nothingLeft = (notWritten.n > 0);

    for (CorNode* c = fragment->value.head; (c != NULL) && (nothingLeft == true); c = c->next)
    {
      if (ldIsNotAttribute(c) == false)
        nothingLeft = false;
    }

    bool          overwriteScope = !noOverwrite;
    LdMergeReport report         = { NULL };
    int           r              = DB_OK;
    bool          written        = false;

    if (nothingLeft == false)
    {
      //
      // The entity read above, for a driver whose own read would be a round trip to merge into (corNgsild.entityReadP)
      //
      corNgsild.entityReadP = existing;
      r                     = db.entityAttrsSet(tenantP, entityId, fragment, overwriteScope, corRest.requestStartTime, &report);
      corNgsild.entityReadP = NULL;
      written               = true;
    }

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
              "GeoProperty rejected by storage geometry validator (likely "
              "self-intersecting or degenerate polygon)");
      return true;
    }

    if (r != DB_OK && r != DB_NOT_FOUND)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "database error appending to entity '%s'", entityId);
      return true;
    }

    if ((r == DB_OK) && (written == true))
    {
      CorNode* mergedEntity = NULL;

      // The entity read back only for a subscription to match it against - none, no read
      if (ldSubCacheEmpty((LdSubCache*) tenantP->subCacheP) == false)
        db.entityRetrieve(tenantP, entityId, &mergedEntity);

      if (tenantP->subCacheP != NULL && mergedEntity != NULL)
        ldNotifyDefer((LdSubCache*) tenantP->subCacheP, mergedEntity, LdNotifyEntityUpdate, &report);

      // TRoE: one attr event per top-level attr in the merge report - for a driver that takes them
      if ((mergedEntity == NULL) && (troeEventsOn() == true))
        db.entityRetrieve(tenantP, entityId, &mergedEntity);
      {
        const char* etype = NULL;
        if (mergedEntity != NULL)
        {
          CorNode* tn = corTreeLookup(mergedEntity, "type");
          if (tn != NULL && tn->type == CorString) etype = tn->value.s;
        }
        troeDeferAttrEventsFromMerge(tenantP, entityId, etype, mergedEntity, &report,
                                     corRest.requestStartTime);
      }
    }
  }

  //
  // Response:
  //   - notUpdated[] empty → 204.
  //   - otherwise → 207 Multi-Status + UpdateResult body (§ 5.2.6.8.5).
  //
  int notUpdatedCount = 0;
  for (CorNode* p = notUpdatedP->value.head; p != NULL; p = p->next) notUpdatedCount++;

  if (notUpdatedCount == 0)
  {
    corRest.out.httpStatusCode = (ddsAccepted == true) ? 202 : 204;
    return true;
  }

  CorNode* respBodyP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(respBodyP, updatedP);
  corTreeChildAdd(respBodyP, notUpdatedP);

  corRest.out.responseTree   = respBodyP;
  corRest.out.httpStatusCode = 207;
  return true;
}
