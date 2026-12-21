//
// FILE            patchEntityAttr.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/v1/entities/{entityId}/attrs/{attrId}
//
// § 10.2.5 Partial Attribute Update. The request body is an Attribute
// Fragment (not an Entity Fragment) — only the sub-fields named by the
// fragment change on the target attribute. Sub-attributes may be deleted
// via the "urn:ngsi-ld:null" marker, but the whole attribute itself
// cannot (§ 10.2.5.1).
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp, strlen, memcpy
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbPatch

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corTree/corTreeClone.h"                    // corTreeClone
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize

#include "corJsonld/corLdInit.h"                     // CORLD_CORE_CONTEXT_URL
#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdCompactTree.h"                // corLdCompactTreeWith
#include "corNgsild/LdNormalizeInput.h"               // ldNormalizeInput
#include "corNgsild/ldQRender.h"                      // ldCompactOrEncode

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdOp.h"                           // LdOpMergeEntity
#include "corNgsild/ldCheckEntity.h"                  // ldCheckEntity
#include "corNgsild/ldCheckAttribute.h"               // ldCheckAttribute
#include "corNgsild/ldAttrTypeDetect.h"               // ldAttrTypeDetect
#include "corNgsild/ldApiEntityToDbModel.h"           // ldApiEntityToDbModel
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "bridge/bridgeServiceSync.h"                 // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/distWriteRespond.h"         // attrWriteRespond
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite
#endif

#include "troe/TroeDriver.h"                         // TroeEvent
#include "troe/troeFromMerge.h"                      // troeDeferAttrEventsFromMerge

#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode, LdRegInfo
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                       // ldDistOp*
#include "corNgsild/ldTermId.h"                          // ldNodeRename

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/dbEntityTypeV.h"                         // dbEntityTypeV
#include "db/Tenant.h"                               // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck
#endif
#include "serviceRoutines/entityTypeSelected.h"      // entityTypeSelected
#include "serviceRoutines/patchEntityAttr.h"         // Own interface
#include "serviceRoutines/attrPathEntityMember.h"    // attrPathEntityMember



// -----------------------------------------------------------------------------
//
// attrUrl - <endpoint>/ngsi-ld/v1/entities/<entityId>/attrs/<attrWild>
//
static char* attrUrl(const char* endpoint, const char* entityId, const char* attrWild)
{
  const char* p1 = "/ngsi-ld/v1/entities/";
  const char* p2 = "/attrs/";

  int  lenE = strlen(endpoint);
  int  lenP1 = strlen(p1);
  int  lenId = strlen(entityId);
  int  lenP2 = strlen(p2);
  int  lenA  = strlen(attrWild);

  char* buf = (char*) corAlloc(&corRest.kalloc, lenE + lenP1 + lenId + lenP2 + lenA + 1);
  char* p = buf;
  memcpy(p, endpoint, lenE); p += lenE;
  memcpy(p, p1, lenP1);      p += lenP1;
  memcpy(p, entityId, lenId); p += lenId;
  memcpy(p, p2, lenP2);      p += lenP2;
  memcpy(p, attrWild, lenA); p += lenA;
  *p = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// renderBodyWithContext -
//
static char* renderBodyWithContext(CorNode* bodyP)
{
  // Strip body @context: forward goes out as application/json + Link.
  CorNode* atCtx = corTreeLookup(bodyP, "@context");
  if (atCtx != NULL)
    corTreeChildRemove(bodyP, atCtx);

  int   bufSize = corJsonFastRenderSize(bodyP) + 1;
  char* buf     = (char*) corAlloc(&corRest.kalloc, bufSize);
  corJsonFastRender(bodyP, buf);
  return buf;
}



// -----------------------------------------------------------------------------
//
// patchEntityAttr -
//
bool patchEntityAttr(void)
{
  bool ddsAccepted = false;   // a request to the DDS side went out and is not finished: 202, not 204

  const char* entityId = corRest.in.wildcard[0];
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // the stored entity's types - before anything is forwarded, bridged or written
    return true;
#endif
  const char* attrWild = corRest.in.wildcard[1];
  CorNode*    bodyP    = corRest.in.requestTree;

  if (bodyP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Object",
            "attribute fragment must be a JSON object");
    return true;
  }

  CorLdContext* ctxP    = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*  attrIri = corLdExpand(ctxP, attrWild, &corRest.kalloc, NULL, NULL);
  if (attrIri == NULL) attrIri = attrWild;

  if (attrPathEntityMember(attrWild, attrIri, "modified") == true)
    return true;



  //
  // @context (if in body, as for application/ld+json) was used by the
  // parseHook to expand the tree; remove before re-using the body as an
  // attribute fragment (it is not an attribute sub-field).
  //
  CorNode* ctxNodeP = corTreeLookup(bodyP, "@context");
  if (ctxNodeP != NULL) corTreeChildRemove(bodyP, ctxNodeP);

  //
  // Wrapped-fragment form — {"<attrName>": {...}}: the ETSI suite (and
  // forwards built from such requests) sends the name-keyed form rather
  // than the bare Attribute Fragment of § 5.4.2. Accept it: unwrap for
  // local processing. Forwards mirror the incoming shape (fwdSrcP).
  //
  CorNode* fwdSrcP = bodyP;
  CorNode* soleP  = bodyP->value.head;
  if (soleP != NULL && soleP->next == NULL && soleP->type == CorObject &&
      soleP->name != NULL && strcmp(soleP->name, attrIri) == 0)
    bodyP = soleP;

  //
  // Wrap the attribute fragment into a fake entity fragment so we can
  // reuse the entity-level merge path.
  //
  CorNode* entityFrag = corTreeObject(corRest.kallocP, NULL);
  CorNode* attrCopy  = bodyP;
  ldNodeRename(attrCopy, (char*) attrIri);
  corTreeChildAdd(entityFrag, attrCopy);

  //
  // § 5.4.2 - the fragment may be concise: a sub-attribute "note": "x" is a Property. The request hook skips
  // ldNormalizeInput for every /attrs/{attrId} route (the top level is an Attribute there, not an Entity) -
  // wrapped, it is the tree ldNormalizeInput expects, as in Replace Attribute. Without it a concise
  // sub-attribute was stored raw ("note": "x") and came back so in a normalized GET, where Merge Entity and
  // Update Attributes stored { "type": "Property", "value": "x" }. mergeMode, as for Merge Entity: an object
  // with no type and no value key is a partial fragment of the existing instance, not a new Property.
  //
  if (ldNormalizeInput(entityFrag, &corRest.kalloc, true, false) == false)
    return true;

  //
  // Validate as a Merge Entity fragment (permits partial, allows null-markers).
  //
  if (ldCheckEntity(entityFrag, LdOpMergeEntity, NULL, &corRest.kalloc) == false)
    return true;
  //
  // § 9.3.3 guard — a ?local=true write must not produce local data that an
  // exclusive or redirect registration claims.
  //
  if (corNgsild.local == true && ((Tenant*) corNgsild.tenantP)->regCacheP != NULL)
  {
    const char* cRegId = ldRegCacheLocalWriteConflictTree((LdRegCache*) ((Tenant*) corNgsild.tenantP)->regCacheP,
                                                          entityId, entityFrag, &corRest.kalloc);
    if (cRegId != NULL)
    {
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Inside an exclusive registration",
              "local update overlaps with registration '%s' (§ 9.3.3 — no local data for an exclusive/redirect scope)",
              cRegId);
      return true;
    }
  }


  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  CorNode* errorsArrayP = corTreeArray(corRest.kallocP, "errors");
  bool    anySucceeded = false;
  bool    singleAuthoritative = false;   // exactly one exclusive/redirect source, no inclusive
  int     forwardFailCount    = 0;       // forwarded entries that failed (non-2xx, non-404)
  bool    forwardTimedOut     = false;   // that failed forward was a broker per-CSR timeout

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  // Loops handled in the dispatch block (builder marks, ldDistOpLoopReap emits 508).

  //
  // DistOps — forward the raw attribute fragment to each matching CSR.
  // Op name: "updateAttrs". exclusive/redirect detach the attribute
  // from local processing (entityFrag -> empty); inclusive keeps it.
  //
  bool localApply = true;

  if (dispatch)
  {
    LdRegCacheItem** exclV  = NULL;
    LdRegCacheItem** redirV = NULL;
    LdRegCacheItem** inclV  = NULL;
    int exclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, NULL, NULL,
                                                  LdRegModeExclusive, &exclV);
    int redirN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, NULL, NULL,
                                                  LdRegModeRedirect, &redirV);
    int inclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, NULL, NULL,
                                                  LdRegModeInclusive, &inclV);

    singleAuthoritative = ((exclN + redirN) == 1) && (inclN == 0);

    LdDistOpGroup groups[] = {
      { exclV,  exclN,  "exclusive", true  },
      { redirV, redirN, "redirect",  true  },
      { inclV,  inclN,  "inclusive", false },
    };
    static const bool detach[] = { true, true, false };

    //
    // The request does not say the entity's type: the local copy's, to know which parts of a registration
    // cover the entity - read only when a registration matched at all
    //
    char** localTypeV = ((exclN + redirN + inclN) > 0) ? dbEntityTypeV(tenantP, entityId) : NULL;

    LdDistOpEntry* items;
    int n = ldDistOpEntriesBuild(groups, 3, ownAlias,
                                  corRest.serviceP->ldOp, "updateAttrs",
                                  entityId, /*perRi=*/true, entityId, localTypeV, attrIri,
                                  errorsArrayP, &items);

    for (int i = 0; i < n; i++)
    {
      // Clone per item — compaction renames nodes in place, and CSRs may
      // compact with different contexts (csi.jsonldContext). Clone from
      // fwdSrcP so the forward mirrors the incoming shape (wrapped or
      // bare) and the local-apply tree stays pristine.
      CorNode*     fwdBody = corTreeClone(corRest.kallocP, fwdSrcP);
      CorLdContext* fwdCtx  = ldDistOpForwardContext(items[i].csr);

      corLdCompactTreeWith(fwdBody, fwdCtx, &corRest.kalloc);

      char* bodyStr = renderBodyWithContext(fwdBody);

      // The {attrId} path component is an alias too — emit the short the
      // receiver's @context (the one this forward carries) understands;
      // %-encode the IRI when it has no short form there.
      const char* fwdAttr = ldCompactOrEncode(attrIri, fwdCtx, &corRest.kalloc, false);
      items[i].url     = attrUrl(items[i].csr->endpoint, entityId, fwdAttr);
      items[i].body    = bodyStr;
      items[i].bodyLen = strlen(bodyStr);
    }

    n = ldDistOpLoopReap(items, n);

    ldDistOpEntriesPerform(items, n, CorVerbPatch, ownAlias);

    for (int i = 0; i < n; i++)
    {
      int sc = items[i].statusCode;
      if (sc >= 200 && sc < 300)
      {
        anySucceeded = true;
        if (detach[items[i].modeIdx]) localApply = false;
      }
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
  // Local apply — Partial Attribute Update: broker-side ldEntityFragmentApply
  // (replace/append, not RFC 7396 deep merge) + db.entityChangesApply to persist.
  //
  if (localApply)
  {
    CorNode* targetEntity = NULL;
    int     rr           = db.entityRetrieve(tenantP, entityId, &targetEntity);

    if ((rr == DB_OK) && (entityTypeSelected(targetEntity) == false))
      rr = DB_NOT_FOUND;

    if (rr == DB_NOT_FOUND)
    {
      if ((anySucceeded == false) && (errorsArrayP->value.head == NULL))   // a failed forward is the answer, not the local copy's 404
      {
        ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                "entity '%s' not found", entityId);
        return true;
      }
    }
    else if (rr != DB_OK)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "database error retrieving entity '%s'", entityId);
      return true;
    }
    else
    {
      CorNode* existingAttr = corTreeLookup(targetEntity, attrIri);
      if (existingAttr == NULL)
      {
        if ((anySucceeded == false) && (errorsArrayP->value.head == NULL))   // a failed forward is the answer, not the local copy's 404
        {
          ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute not found",
                  "attribute '%s' not found in entity '%s'", attrWild, entityId);
          return true;
        }
      }
      else
      {
        // § 10.2.5.4: "If present in the provided NGSI-LD Entity Fragment,
        // the type of the Attribute has to be the same as the type of
        // the targeted Attribute fragment". Storage form puts the type
        // on each instance object — check the first instance we find.
        CorNode* fragTypeP = corTreeLookup(bodyP, "type");
        if (fragTypeP != NULL && fragTypeP->type == CorString && existingAttr->type == CorObject)
        {
          CorNode* anyInstP = existingAttr->value.head;
          CorNode* existingTypeP = (anyInstP != NULL) ? corTreeLookup(anyInstP, "type") : NULL;
          if (existingTypeP != NULL && existingTypeP->type == CorString &&
              strcmp(fragTypeP->value.s, existingTypeP->value.s) != 0)
          {
            ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Attribute Type Change",
                    "attribute type mismatch: cannot change '%s' from '%s' to '%s'",
                    attrWild, existingTypeP->value.s, fragTypeP->value.s);
            return true;
          }
        }

        // § 10.2.5.4: the target instance must already exist. Default
        // instance (no datasetId in the fragment) requires "@none" in
        // storage; a fragment with datasetId X requires X as a key.
        // Applying the fragment anyway would create the instance - a 404
        // (012_03_02 / 012_03_03) when nothing else took the update, and
        // nothing to do locally when a registration did: the instance the
        // update targets is not held here.
        bool instanceHeld = true;
        if (existingAttr->type == CorObject)
        {
          CorNode* dsP = corTreeLookup(bodyP, "datasetId");
          const char* key = (dsP != NULL && dsP->type == CorString)
                              ? dsP->value.s : "@none";
          if (corTreeLookup(existingAttr, key) == NULL)
          {
            if ((anySucceeded == false) && (errorsArrayP->value.head == NULL))   // a failed forward is the answer, not the local copy's 404
            {
              if (dsP != NULL && dsP->type == CorString)
                ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
                        "no instance of attribute '%s' with datasetId '%s' on entity '%s'",
                        attrWild, dsP->value.s, entityId);
              else
                ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
                        "no default instance of attribute '%s' on entity '%s'",
                        attrWild, entityId);
              return true;
            }
            instanceHeld = false;
          }
        }

        if (instanceHeld)
        {
          // The attribute already exists, so its type is fixed by the stored
          // entity (a Partial Attribute Update must not change it, § 10.2.5.4). A
          // bare value-only fragment carries no type, so the earlier ldCheckEntity
          // validated it as a plain Property and skipped the type-specific value
          // check (e.g. ldCheckGeo for a GeoProperty). Resolve the type from the
          // DB and validate the value against it here — so a malformed geometry is
          // a 400 in the broker, before it ever reaches the storage layer.
          {
            // Only when the fragment actually carries a value (ldAttrTypeDetect
            // != None) — a sub-attribute-only update (e.g. just observedAt) has
            // no value to validate and must not be forced through the type's
            // value checks.
            CorNode* dbInstP = (existingAttr->type == CorObject) ? existingAttr->value.head : NULL;
            CorNode* dbTypeP = (dbInstP != NULL) ? corTreeLookup(dbInstP, "type") : NULL;
            if (dbTypeP != NULL && dbTypeP->type == CorString &&
                corTreeLookup(bodyP, "type") == NULL && ldAttrTypeDetect(bodyP) != LdAttrNone)
            {
              corTreeChildAdd(bodyP, corTreeString(corRest.kallocP, "type", dbTypeP->value.s));
              if (ldCheckAttribute(bodyP, LdOpMergeEntity, LdAttrNone, &corRest.kalloc) == false)
                return true;
            }
          }

          ldApiEntityToDbModel(entityFrag, &corRest.kalloc, 0);

          BridgeSyncDone syncDone = { { NULL }, 0 };
          AttrsNotWritten notWritten = { 0 };

          //
          // Requests to the DDS side go FIRST: a service or an action this fragment
          // writes is sent NOW, before anything is stored, and one that cannot be sent
          // fails the request with nothing written. A service may be waited for, and
          // its reply is then written with the value. See bridgeServiceSync.h.
          //
#if COR_FEATURE_CHANNEL_CHECKS
          if (channelChecksBeforeWrite(tenantP, entityId, entityFrag, BRIDGE_REQ_MAY_WAIT, &notWritten) == false)
            return true;  // ldError already set - nothing has been written
#endif

          if (bridgeRequestsBeforeWrite(tenantP, entityId, entityFrag, BRIDGE_REQ_MAY_WAIT, &syncDone, &notWritten) == false)
            return true;  // ldError already set - nothing has been written

          //
          // Partial Attribute Update (§ 10.2.5) — replace/append semantics, the
          // value is replaced wholesale, not deep-merged. Apply the fragment to
          // the already-retrieved targetEntity here in the broker, then persist
          // the resulting change report via the driver.
          //
          LdMergeReport report = { NULL };
          if (ldEntityFragmentApply(targetEntity, entityFrag, &report,
                                    corRest.requestStartTime, corRest.kallocP) == false)
            return true;  // ldError already set

          int car = db.entityChangesApply(tenantP, entityId, targetEntity, &report);

          bridgeRequestsWritten(&syncDone);   // late replies and goals: released after the notifications
          ddsAccepted = syncDone.accepted;
          if (car == DB_GEO_TYPE_CONFLICT)
          {
            ldGeoTypeConflict();
            return true;
          }

          if (car == DB_INVALID_GEOMETRY)
          {
            ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid GeoProperty",
                    "the updated attribute '%s' carries an invalid GeoProperty geometry", attrWild);
            return true;
          }
          if (car != DB_OK)
          {
            ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
                    "database error updating attribute '%s' on entity '%s'",
                    attrWild, entityId);
            return true;
          }

          anySucceeded = true;

          // targetEntity is the post-merge tree — feed notifications + TRoE directly.
          if (tenantP->subCacheP != NULL)
            ldNotifyDefer((LdSubCache*) tenantP->subCacheP, targetEntity,
                          LdNotifyEntityUpdate, &report);

          // TRoE: defer one attr event per top-level attr in the merge report.
          {
            const char* etype = NULL;
            CorNode* tn = corTreeLookup(targetEntity, "type");
            if (tn != NULL && tn->type == CorString) etype = tn->value.s;
            troeDeferAttrEventsFromMerge(tenantP, entityId, etype, targetEntity, &report,
                                         corRest.requestStartTime);
          }
        }
      }
    }
  }

  int errorsCount = 0;
  for (CorNode* p = errorsArrayP->value.head; p != NULL; p = p->next) errorsCount++;

  if (!anySucceeded && errorsCount == 0)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
            "entity '%s' not found", entityId);
    return true;
  }

  if (errorsCount == 0)
  {
    corRest.out.httpStatusCode = (ddsAccepted == true) ? 202 : 204;
    return true;
  }

  attrWriteRespond(attrIri, anySucceeded, errorsArrayP, singleAuthoritative, forwardFailCount, forwardTimedOut);
  return true;
}
