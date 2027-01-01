//
// FILE            patchEntityAttrs.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/v1/entities/{entityId}/attrs — Update Attributes (§ 10.2.3).
//
// Close cousin of postEntityAttrs (Append). Differences:
//   - No ?options=noOverwrite (spec defines this for Append only).
//   - "urn:ngsi-ld:null" as attr value → delete the attr (at top level)
//     or delete the dsKey instance (inside a wrapper).
//   - DistOps op name is "updateAttrs".
//
// Everything else — UpdateResult body shape, 204/207/404 matrix,
// chop-and-forward for exclusive/redirect CSRs, ?local bypass,
// proactive loop-skip — is the same.
//

#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp, strlen, memcpy
#include <stdlib.h>                                   // free
#include <stdio.h>                                    // snprintf
#include <regex.h>                                    // regexec

#include "corRest/CorRestState.h"                       // corRest
#include "corRest/CorRestVerb.h"                        // CorVerbPatch
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize

#include "corJsonld/corLdCompact.h"                   // corLdCompact
#include "corJsonld/corLdCompactTree.h"                 // corLdCompactTreeWith
#include "corJsonld/corLdInit.h"                        // corLdCoreContext, CORLD_CORE_CONTEXT_URL

#include "corNgsild/corNgsild.h"                        // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckEntity.h"                   // ldCheckEntity
#include "corNgsild/LdOp.h"                            // LdOpUpdateEntity, LdOpUpdateAttrs
#include "corNgsild/ldApiEntityToDbModel.h"            // ldApiEntityToDbModel
#include "corNgsild/ldEntityMerge.h"                   // LdMergeReport
#include "corNgsild/LdVocab.h"                         // LD_VOCAB_*
#include "corNgsild/ldSubCache.h"                      // ldSubCacheEmpty
#include "corNgsild/LdSubCache.h"                      // LdSubCache
#include "corNgsild/ldSubscriptionNotify.h"            // LdNotifyEntityUpdate, ldSubscriptionUpdateMayMatch
#include "corNgsild/ldNotifyDefer.h"                   // ldNotifyDefer
#include "bridge/bridgeServiceSync.h"                 // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite
#endif

#include "troe/troeFromMerge.h"                       // troeDeferAttrEventsFromMerge
#include "troe/troeDispatch.h"                        // troeEventsOn

#include "corNgsild/LdRegCache.h"                      // LdRegCache, LdRegCacheItem, LdRegMode, LdRegInfo
#include "corNgsild/ldRegCache.h"                      // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                  // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                        // ldDistOpLoopDetected, ldDistOpSend, ldDistOpCsrWouldLoop
#include "corNgsild/ldEntityFragment.h"                // ldEntityFragmentForInfo
#include "corNgsild/ldIsEntityKeyword.h"               // ldIsNotAttributeName

#include "db/DbDriver.h"                              // db, DB_OK, DB_NOT_FOUND
#include "db/dbEntityTypeV.h"                         // dbEntityTypeV
#include "db/Tenant.h"                                // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck
#endif
#include "serviceRoutines/entityTypeSelected.h"      // entityTypeSelected
#include "serviceRoutines/patchEntityAttrs.h"         // Own interface



static void addNotUpdated(CorNode* arrP, const char* attrName,
                          const char* reason, const char* regId)
{
  CorNode* entry = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(entry, corTreeString(corRest.kallocP, "attributeName", attrName));
  corTreeChildAdd(entry, corTreeString(corRest.kallocP, "reason", reason));
  if (regId != NULL)
    corTreeChildAdd(entry, corTreeString(corRest.kallocP, "registrationId", regId));
  corTreeChildAdd(arrP, entry);
}

static void updatedRemove(CorNode* arrP, const char* attrName)
{
  for (CorNode* p = arrP->value.head; p != NULL; p = p->next)
  {
    if ((p->type == CorString) && (strcmp(p->value.s, attrName) == 0))
    {
      corTreeChildRemove(arrP, p);
      return;
    }
  }
}

static void addUpdatedUnique(CorNode* arrP, const char* attrName)
{
  for (CorNode* p = arrP->value.head; p != NULL; p = p->next)
    if (p->type == CorString && strcmp(p->value.s, attrName) == 0)
      return;
  corTreeChildAdd(arrP, corTreeString(corRest.kallocP, NULL, attrName));
}



// -----------------------------------------------------------------------------
//
// attrsUrl -
//
static char* attrsUrl(const char* endpoint, const char* entityId)
{
  const char* path    = "/ngsi-ld/v1/entities/";
  const char* suffix  = "/attrs/";   // trailing slash per TS 104-176 § 7.4.2 spec URI template
  int         baseLen = strlen(endpoint);
  int         pathLen = strlen(path);
  int         idLen   = strlen(entityId);
  int         sufLen  = strlen(suffix);
  char*       url     = (char*) corAlloc(&corRest.kalloc,
                                         baseLen + pathLen + idLen + sufLen + 1);
  char*       p       = url;
  memcpy(p, endpoint, baseLen); p += baseLen;
  memcpy(p, path,     pathLen); p += pathLen;
  memcpy(p, entityId, idLen);   p += idLen;
  memcpy(p, suffix,   sufLen);  p += sufLen;
  *p = 0;
  return url;
}



// -----------------------------------------------------------------------------
//
// renderFragmentWithContext -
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



static void recordFragmentAttrsNotUpdated(CorNode* targetP, CorNode* fragP,
                                          const char* reason, const char* regId)
{
  if (fragP == NULL) return;
  for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
  {
    if (ldIsNotAttribute(c)) continue;
    addNotUpdated(targetP, c->name, reason, regId);
  }
}

static void recordFragmentAttrsUpdated(CorNode* targetP, CorNode* fragP)
{
  if (fragP == NULL) return;
  for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
  {
    if (ldIsNotAttribute(c)) continue;
    addUpdatedUnique(targetP, c->name);
  }
}



// -----------------------------------------------------------------------------
//
// patchEntityAttrs - PATCH /ngsi-ld/v1/entities/{entityId}/attrs
//
bool patchEntityAttrs(void)
{
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(corRest.in.wildcard[0]) == false)   // the stored entity's types - before anything is forwarded, bridged or written
    return true;
#endif

  return patchEntityAttrsOn(corRest.in.wildcard[0], corRest.in.requestTree, NULL);
}



// -----------------------------------------------------------------------------
//
// patchEntityAttrsOn -
//
bool patchEntityAttrsOn(const char* entityId, CorNode* fragment, char** goalIdP)
{
  bool ddsAccepted = false;   // a request to the DDS side went out and is not finished: 202, not 204

  //
  // Validate — LdOpUpdateEntity allows null-markers (unlike Create/Append).
  //
  if (ldCheckEntity(fragment, LdOpUpdateEntity, NULL, &corRest.kalloc) == false)
    return true;

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  CorNode* updatedP   = corTreeArray(corRest.kallocP, "updated");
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

  CorNode* notUpdatedP = corTreeArray(corRest.kallocP, "notUpdated");

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  // A loop (own alias already in the Via — § 9.7) no longer skips dispatch:
  // exclusive/redirect attrs are still chopped, but recorded as loop-blocked
  // rather than forwarded (TS 104-176 § 6.4.11). If that leaves nothing to update locally
  // or remotely, the terminal 404 below becomes 508.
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

        bool opSupported = ldRegOpSupported(csr, LdOpUpdateAttrs);   // not the route's: a goal POSTed to a Channel runs this too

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
                     "%s registration does not support updateAttrs", modeTag[g]);
            recordFragmentAttrsNotUpdated(notUpdatedP, fragP, reason, csr->regId);
            continue;
          }

          // Loop-blocked forward (TS 104-176 § 6.4.11). fragP's attrs are chopped from the
          // source (exclusive in-loop, redirect post-loop) so they won't be
          // merged locally. For excl/redirect record them as not-updated (loop)
          // and remember it, so an all-external loop flattens to 508 below;
          // inclusive keeps its clone and the local merge still serves it.
          if (loop)
          {
            if (opConf[g])
            {
              loopBlocked = true;
              recordFragmentAttrsNotUpdated(notUpdatedP, fragP,
                                            "loop detected: registration resolves back to this broker", csr->regId);
            }
            continue;
          }

          // Compact a clone for the wire — fragP stays expanded for the
          // updated[]/notUpdated[] bookkeeping below, and CSRs may compact
          // with different contexts (csi.jsonldContext).
          CorNode* wireP = corTreeClone(corRest.kallocP, fragP);
          corLdCompactTreeWith(wireP, ldDistOpForwardContext(csr), &corRest.kalloc);

          char* body = renderFragmentWithContext(wireP);
          items[itemCount].csr     = csr;
          items[itemCount].url     = attrsUrl(csr->endpoint, entityId);
          items[itemCount].body    = body;
          items[itemCount].bodyLen = strlen(body);
          itemFrag[itemCount]      = fragP;
          itemCount++;
        }
      }
    }

    // Post-loop redirect-detach: strip from the source fragment every
    // attribute the redirect group cloned, so the local merge below
    // only sees what's left.
    for (int i = 0; i < counts[1]; i++)
    {
      LdRegCacheItem* csr = groups[1][i];
      if (csr->endpoint == NULL)                  continue;
      // Detach redirect attrs whether forwarded or loop-blocked — a
      // redirect-owned attr must not be merged locally either way.
      for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
      {
        if (!ldRegInfoCoversEntity(riP, entityId, typeArgP)) continue;
        CorNode* drop = ldEntityFragmentForInfo(fragment, riP, corRest.kallocP, /*detach=*/true);
        (void) drop;
      }
    }

    if (itemCount > 0)
    {
      ldDistOpSendMulti(items, itemCount, CorVerbPatch, ownAlias, results);

      for (int i = 0; i < itemCount; i++)
      {
        int upCode = results[i].statusCode;
        if (upCode >= 200 && upCode < 300)
        {
          anyCsrSucceeded = true;
          recordFragmentAttrsUpdated(updatedP, itemFrag[i]);
        }
        else if (upCode != 404)
        {
          char reason[256];
          snprintf(reason, sizeof(reason), "%s",
                   ldDistOpForwardFailureReason(upCode, results[i].errorDetail));
          recordFragmentAttrsNotUpdated(notUpdatedP, itemFrag[i], reason, items[i].csr->regId);
        }
      }
    }

    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
  }

  //
  // Local path. The merge runs when the fragment has anything to merge —
  // user attributes, OR a type/scope mutation (§ 10.2.3.4 + § 5.2.3: type
  // append-union, scope replace) which are still "attrs" for the purposes
  // of this op even though they aren't user attributes. Without the
  // type/scope branch a type-only or scope-only PATCH would short-circuit
  // and silently drop the change (ETSI 011_06_*).
  //
  bool localHasAttrs = false;
  for (CorNode* c = fragment->value.head; c != NULL; c = c->next)
    if (!ldIsNotAttribute(c)) { localHasAttrs = true; break; }

  //
  // The Entity members ldEntityAttrsSet acts on - keep this in step with its first pass.
  // "Is it an Attribute?" alone silently dropped a type-only or scope-only PATCH once
  // (ETSI 011_06_*), and an expiresAt-only one the moment expiresAt stopped being
  // mistaken for an Attribute.
  //
  bool hasEntityMember = (corTreeLookup(fragment, "type") != NULL ||
                          corTreeLookup(fragment, LD_VOCAB_SCOPE) != NULL ||
                          corTreeLookup(fragment, LD_VOCAB_EXPIRES_AT) != NULL);
  bool needLocalMerge = localHasAttrs || hasEntityMember;

  CorNode* existing = NULL;
  int     rr       = DB_NOT_FOUND;
  if (needLocalMerge || !anyCsrSucceeded)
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
    // Nothing local and nothing forwarded. If the request was consumed by a
    // loop-blocked exclusive/redirect registration, the data is held externally
    // and unreachable via the loop → 508 (TS 104-176 § 6.4.11); otherwise it's a plain 404.
    if (loopBlocked)
      ldError(508, LD_ERROR_LOOP_DETECTED, "Loop Detected",
              "loop detected: entity '%s' is held by an exclusive/redirect registration that resolves back to this broker", entityId);
    else
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  if (needLocalMerge && rr == DB_OK && existing != NULL)
  {
    //
    // § 10.2.3.4: if the fragment carries scope but the target entity has
    // no scope, the fragment's scope must be ignored (unlike Append where
    // it replaces). Strip it here so the downstream merge never sees it,
    // and report it in notUpdated[] so the response is 207 (not 204) —
    // ETSI 011_05_02.
    //
    CorNode* fragScope = corTreeLookup(fragment, LD_VOCAB_SCOPE);
    if (fragScope != NULL && corTreeLookup(existing, LD_VOCAB_SCOPE) == NULL)
    {
      corTreeChildRemove(fragment, fragScope);
      addNotUpdated(notUpdatedP, "scope",
                    "scope cannot be added to an entity that has no scope", NULL);
    }

    //
    // Record every non-keyword attr in the fragment into updated[] — spec
    // output says "List of Attributes actually updated". Null-markers
    // count as updates too (delete is a kind of update).
    //
    for (CorNode* c = fragment->value.head; c != NULL; c = c->next)
    {
      if (ldIsNotAttribute(c)) continue;
      addUpdatedUnique(updatedP, c->name);
    }

    ldApiEntityToDbModel(fragment, &corRest.kalloc, 0);

    BridgeSyncDone syncDone = { { NULL }, 0 };
    AttrsNotWritten notWritten = { 0 };

    //
    // Requests to the DDS side go FIRST: a service or an action this fragment
    // writes is sent NOW, before anything is stored, and one that cannot be sent
    // fails the request with nothing written. A service may be waited for, and
    // its reply is then written with the value. See bridgeServiceSync.h.
    //
#if COR_FEATURE_CHANNEL_CHECKS
    if (channelChecksBeforeWrite(tenantP, entityId, fragment, BRIDGE_REQ_MAY_WAIT, &notWritten) == false)
      return true;  // ldError already set - nothing has been written
#endif

    if (bridgeRequestsBeforeWrite(tenantP, entityId, fragment, BRIDGE_REQ_MAY_WAIT, &syncDone, &notWritten) == false)
      return true;  // ldError already set - nothing has been written

    //
    // Several attributes: one whose request to the DDS side could not be sent
    // was taken out of the fragment - not updated, and the rest goes on (207).
    //
    for (int ix = 0; ix < notWritten.n; ix++)
    {
      updatedRemove(updatedP, notWritten.attrV[ix]);
      addNotUpdated(notUpdatedP, notWritten.attrV[ix], notWritten.reasonV[ix], NULL);
    }

    //
    // ⚠ Only when the DDS step TOOK SOMETHING OUT. A fragment with no Attributes
    // at all (scope alone) is an ordinary update and is written as always.
    //
    bool nothingLeft = (notWritten.n > 0);

    for (CorNode* c = fragment->value.head; (c != NULL) && (nothingLeft == true); c = c->next)
    {
      if (ldIsNotAttribute(c) == false)
        nothingLeft = false;
    }

    if (db.entityAttrsSet == NULL)
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Update Attributes not supported by this DB plugin");
      return true;
    }

    // Update Attributes: scope semantics per § 10.2.3.4 are "replace"
    // (matching the default "overwrite allowed" since there's no
    // noOverwrite flag for this op).
    LdMergeReport report  = { NULL };
    int           r       = DB_OK;
    bool          written = false;

    //
    // Nothing left to write when every attribute was one whose request could
    // not be sent - and writing an empty fragment would still stamp modifiedAt
    // and could notify.
    //
    if (nothingLeft == false)
    {
      r       = db.entityAttrsSet(tenantP, entityId, fragment, true, corRest.requestStartTime, &report);
      written = true;
    }

    bridgeRequestsWritten(&syncDone);   // late replies and goals: released after the notifications
    ddsAccepted = syncDone.accepted;

    //
    // The transport's id of the goal this write sent - accepted, or the write
    // would not have happened - for POST /channels/{id}/goals and its Location.
    //
    if (goalIdP != NULL)
    {
      for (int ix = 0; ix < syncDone.count; ix++)
      {
        if (syncDone.goalIdV[ix] != NULL)
        {
          *goalIdP = syncDone.goalIdV[ix];
          break;
        }
      }
    }

    if (r == DB_GEO_TYPE_CONFLICT)
    {
      ldGeoTypeConflict();
      return true;
    }

    if (r == DB_INVALID_GEOMETRY)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid GeoProperty",
              "an updated attribute carries an invalid GeoProperty geometry");
      return true;
    }
    if (r != DB_OK && r != DB_NOT_FOUND)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "database error updating entity '%s'", entityId);
      return true;
    }

    if ((r == DB_OK) && (written == true))
    {
      CorNode* mergedEntity = NULL;

      //
      // The entity read back only for a subscription to match it against - and only when one may match
      // it: the subscriptions are matched first on what the update itself tells - the entity's id, its
      // type, the attributes it changed - and the entity is read for q, scopeQ, geoQ and the
      // notification only when a subscription passes that. With a type in the update the type that
      // matters is the new one, so then it is read back as it is.
      //
      LdSubCache* subCacheP = (LdSubCache*) tenantP->subCacheP;

      if (ldSubCacheEmpty(subCacheP) == false)
      {
        CorNode* typeP    = ((existing != NULL) && (corTreeLookup(fragment, "type") == NULL)) ? corTreeLookup(existing, "type") : NULL;
        bool     mayMatch = (typeP == NULL) || ldSubscriptionUpdateMayMatch(subCacheP, entityId, typeP, &report);

        if (mayMatch == true)
          db.entityRetrieve(tenantP, entityId, &mergedEntity);
      }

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
