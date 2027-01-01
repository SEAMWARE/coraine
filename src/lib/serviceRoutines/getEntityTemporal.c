//
// FILE            getEntityTemporal.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /ngsi-ld/v1/temporal/entities/{id}
// NGSI-LD § 11.3.2 — Retrieve Temporal Evolution of an Entity (TS 104-176 § 8.3.3.1).
//
// Filtering supported in this slice:
//   ?timerel + ?timeAt (+ ?endTimeAt for between)
//   ?timeproperty
//   ?attrs (comma list, post-expansion)
//   ?lastN (per-attribute instance cap)
//   ?datasetId
//
// Distops (§ 9 / § 9.3): forward to CSRs whose operations[] include
// "retrieveTemporal". Local TRoE result is merged with each CSR response
// — for the temporal API "merge" means concatenating per-attr instance
// arrays (each attr is an array of instances, not a single attribute
// object).
//

#include <stddef.h>                                  // NULL
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // free
#include <string.h>                                  // strcmp, memset, strlen, strcpy

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/corRestOutHeader.h"                  // corRestOutHeaderAdd
#include "corRest/corRestUrlValueEncode.h"             // corRestUrlValueEncode
#include "corNgsild/ldPagination.h"                   // ldTemporalPaginationLinkHeader
#include "corNgsild/ldToAggregatedValues.h"           // ldAggrMethodValid
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeChildAdd, corTreeObject, corTreeString
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/corJsonParse.h"                    // corJsonParse
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corAlloc/CorAlloc.h"                         // CorAlloc

#include "corJsonld/corLdExpandTree.h"                 // corLdExpandTree

#include "corNgsild/LdProj.h"                          // LdProjItem
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_CREATED_AT, LD_VOCAB_MODIFIED_AT, LD_VOCAB_EXPIRES_AT
#include "corNgsild/ldParamsValidate.h"               // ldParamsValidate
#include "corNgsild/ldPickOmit.h"                     // ldPickOmit
#include "corNgsild/ldToTemporalValues.h"             // ldToTemporalValues
#include "corNgsild/ldStripAtContext.h"               // ldStripAtContext
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieve, ldRegOpSupported
#include "corNgsild/ldDistOp.h"                       // ldDistOpSendReceive, ldDistOpLoopDetected, ldDistOpCsrWouldLoop
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "troe/TroeDriver.h"                         // troe, TroeQueryFilter, TroeRangeInfo
#include "troe/troeNotAvailable.h"                   // troeNotAvailable
#include "troe/troeProjectionMembers.h"              // troeProjectionMembers

#include "db/Tenant.h"                               // Tenant
#if COR_FEATURE_RESPONSE_BUDGET
#include "serviceRoutines/responseBudget.h"          // responseBudgetBytes, responseBudgetTooMany, responseBudgetDepth, responseBudgetCut
#endif

#include "serviceRoutines/ldSnapshotRead.h"          // ldSnapshotItemFromHeader
#include "serviceRoutines/temporalFormatRefused.h"   // temporalFormatRefused
#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck, authEntityAttrsFilter
#endif
#include "serviceRoutines/getEntityTemporal.h"       // Own interface



// -----------------------------------------------------------------------------
//
// stripInfoAttrsFromTemporal - remove from localP every attr covered by one
// RegistrationInfo. Same shape rules as the regular variant in getEntity.c —
// removes top-level non-keyword attrs by name, regardless of whether each
// attr is a CorArray of instances (temporal) or a CorObject (storage-format).
//
static void stripInfoAttrsFromTemporal(CorNode* localP, LdRegInfo* riP)
{
  if (localP == NULL || localP->type != CorObject)
    return;

  bool wildcard = (riP->attributeNamesV == NULL);

  CorNode* curP = localP->value.head;
  while (curP != NULL)
  {
    CorNode* nextP = curP->next;

    if (curP->name != NULL && curP->name[0] != '@' &&
        ldTermId(curP) != CorTermId &&
        ldTermId(curP) != CorTermType)
    {
      bool covered = wildcard;
      if (!covered && riP->attributeNamesV != NULL)
        for (int j = 0; riP->attributeNamesV[j] != NULL; j++)
          if (strcmp(curP->name, riP->attributeNamesV[j]) == 0) { covered = true; break; }

      if (covered)
        corTreeChildRemove(localP, curP);
    }

    curP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// mergeTemporalInto - concatenate upstream's per-attr instance arrays into destP.
//
// EntityTemporal shape: each non-keyword child of the entity is a CorArray of
// instance objects. Merging is "for each attr in upP, append its instances
// to destP's same-named attr (creating it if absent)".
//
// keepOnlyMissing = true → auxiliary mode: only copy attrs that destP doesn't
// already have. Per § 9.3.2 auxiliary registrations fill gaps; they never
// overwrite or augment data already present locally.
//
static void mergeTemporalInto(CorNode* destP, CorNode* upP, bool keepOnlyMissing)
{
  if (destP == NULL || upP == NULL || destP->type != CorObject || upP->type != CorObject)
    return;

  CorNode* upChild = upP->value.head;
  while (upChild != NULL)
  {
    CorNode* upNext = upChild->next;

    if (upChild->name == NULL ||
        upChild->name[0] == '@' ||
        ldTermId(upChild) == CorTermId ||
        ldTermId(upChild) == CorTermType)
    {
      upChild = upNext;
      continue;
    }

    CorNode* destAttr = corTreeLookup(destP, upChild->name);

    if (destAttr == NULL)
    {
      // First time we see this attr — move the whole upstream array across.
      upChild->next = NULL;
      corTreeChildAdd(destP, upChild);
    }
    else if (!keepOnlyMissing && upChild->type == CorArray && destAttr->type == CorArray)
    {
      // Concat upstream instances onto destP's existing array.
      CorNode* inst = upChild->value.head;
      while (inst != NULL)
      {
        CorNode* instNext = inst->next;
        inst->next = NULL;
        corTreeChildAdd(destAttr, inst);
        inst = instNext;
      }
    }
    // else: auxiliary + already present → drop upstream silently.

    upChild = upNext;
  }
}



// -----------------------------------------------------------------------------
//
// buildTemporalForwardQuery - rebuild only the temporal-filter URL params,
// skipping output-shaping params (pick/omit/lang/format/sysAttrs/...) since
// the broker applies those on the merged result. Forwards: timerel, timeAt,
// endTimeAt, timeproperty, attrs, lastN, firstN, offsetN, datasetId - the
// temporal pagination (§ 6.4.7.3) as well: a source asked without offsetN
// answers every intervalafter page with its first instances again.
//
static const char* buildTemporalForwardQuery(CorAlloc* kaP)
{
  static const char* forwardKeys[] = {
    "timerel", "timeAt", "endTimeAt", "timeproperty",
    "attrs", "lastN", "firstN", "offsetN", "datasetId",
    NULL
  };

  // Worst-case length: each (key=value&) plus NULL terminator, plus
  // "&sysAttrs=true".
  int len = 1 + 15;
  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* key = corRest.in.uriParamV[i].key;
    bool wanted = false;
    for (int k = 0; forwardKeys[k] != NULL; k++)
      if (strcmp(key, forwardKeys[k]) == 0) { wanted = true; break; }
    if (!wanted) continue;

    // 3x the value: a percent-encoded byte becomes three
    const char* val = corRest.in.uriParamV[i].value;
    len += strlen(key) + 1 + (val ? 3 * strlen(val) : 0) + 1;  // key=val&
  }

  char* buf = (char*) corAlloc(kaP, len);
  buf[0] = 0;
  int pos = 0;

  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* key = corRest.in.uriParamV[i].key;
    bool wanted = false;
    for (int k = 0; forwardKeys[k] != NULL; k++)
      if (strcmp(key, forwardKeys[k]) == 0) { wanted = true; break; }
    if (!wanted) continue;

    //
    // Encoded, not verbatim: the value arrived percent-DECODED. timeAt is the
    // one that bites here — an ISO 8601 offset is spelled `+01:00`, and a raw
    // '+' reaches the source as a space, which is not a DateTime at all.
    //
    const char* val = corRestUrlValueEncode(corRest.in.uriParamV[i].value, kaP);
    if (pos > 0) buf[pos++] = '&';
    int kl = strlen(key);
    memcpy(buf + pos, key, kl);
    pos += kl;
    buf[pos++] = '=';
    if (val != NULL)
    {
      int vl = strlen(val);
      memcpy(buf + pos, val, vl);
      pos += vl;
    }
  }

  //
  // sysAttrs is not in forwardKeys because it is not a filter - it shapes the
  // response. A temporal retrieve merges per-instance time series rather than
  // resolving § 8.5.3 conflicts, so the sources need it only when the CLIENT
  // asked - but then they do need it, and the parsed flag is the only place
  // that knows: the client can spell it `sysAttrs=true` or `options=sysAttrs`.
  //
  if (corNgsild.sysAttrs)
  {
    if (pos > 0) buf[pos++] = '&';
    memcpy(buf + pos, "sysAttrs=true", 13);
    pos += 13;
  }

  buf[pos] = 0;
  return buf;
}


// -----------------------------------------------------------------------------
//
// attrsHad - the entity's requested attributes, each with its last instance (its type), whatever the range - from
// its history: the current state is another database (only its updates are recorded here)
//
static CorNode* attrsHad(Tenant* tenantP, const char* entityId)
{
  TroeQueryFilter filter;
  TroeRangeInfo   rangeInfo;
  CorNode*        treeP = NULL;

  memset(&filter, 0, sizeof(filter));
  memset(&rangeInfo, 0, sizeof(rangeInfo));
  filter.attrV = corNgsild.attrsV;
  filter.lastN = 1;

  if (troe.entityTemporalRetrieve(tenantP, entityId, &filter, &treeP, &rangeInfo) != TROE_OK)
    return NULL;

  return treeP;
}



// -----------------------------------------------------------------------------
//
// emptyAttrsNote - the requested attributes the entity has (hadP: its history's), none with an
// instance in the range: { <name>: "<attribute type>" } in corNgsild.temporalEmptyAttrsP - the render hook adds
// each one without instances, in the format's shape (ldTemporalEmptyAttrsAdd)
//
static void emptyAttrsNote(CorNode* resultP, CorNode* hadP)
{
  if ((hadP == NULL) || (corNgsild.attrsV == NULL))
    return;

  CorAlloc* kaP = &corRest.kalloc;

  for (int i = 0; corNgsild.attrsV[i] != NULL; i++)
  {
    const char* attrName = corNgsild.attrsV[i];
    CorNode*    attrP    = corTreeLookup(hadP, attrName);

    if ((attrP == NULL) || (corTreeLookup(resultP, attrName) != NULL))
      continue;

    //
    // Its type: the instance's (several datasetIds - an array of instances, the first); a stored instance's
    // "type" is the expanded term - looked up by its term id
    //
    CorNode*    instP = (attrP->type == CorArray) ? attrP->value.head : attrP;
    const char* type  = "Property";

    for (CorNode* c = (instP != NULL) ? instP->value.head : NULL; c != NULL; c = c->next)
    {
      if ((ldTermId(c) == CorTermType) && (c->type == CorString))
      {
        type = c->value.s;
        break;
      }
    }

    if (corNgsild.temporalEmptyAttrsP == NULL)
      corNgsild.temporalEmptyAttrsP = corTreeObject(kaP, NULL);

    corTreeChildAdd(corNgsild.temporalEmptyAttrsP, corTreeString(kaP, attrName, type));
  }
}



// -----------------------------------------------------------------------------
//
// getEntityTemporal - GET /temporal/entities/{entityId}
//
bool getEntityTemporal(void)
{
  if (temporalFormatRefused())                        // an Entity representation (normalized, concise, simplified): 400
    return true;

  // § 7.3.2 / § 6.4.3 — cross-parameter projection validation
  // (pick ∩ omit, pick + attrs, omit + attrs, etc).
  if (ldParamsValidate())
    return true;

  //
  // § 11.3.2.4: "If projection attributes are present and indicate the use of
  // Linked Entity retrieval, an error of type BadRequestData shall be raised."
  //
  // A projection term carries a linked-entity sub-projection when it has a
  // `{...}` part — `pick=owner{object}` — which ldProjectionParse records as a
  // child. Temporal retrieval does not follow relationships, so such a request
  // used to be answered 200 with the sub-projection silently ignored and the
  // whole attribute returned: the client asked for one thing and got another,
  // with nothing to say so.
  //
  for (LdProjItem* pP = corNgsild.pickTree; pP != NULL; pP = pP->next)
  {
    if (pP->child != NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Projection",
              "'pick' uses a linked-entity projection ('%s'), which a temporal retrieval does not support",
              (corNgsild.pick != NULL) ? corNgsild.pick : "");
      return true;
    }
  }

  for (LdProjItem* pP = corNgsild.omitTree; pP != NULL; pP = pP->next)
  {
    if (pP->child != NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Projection",
              "'omit' uses a linked-entity projection ('%s'), which a temporal retrieval does not support",
              (corNgsild.omit != NULL) ? corNgsild.omit : "");
      return true;
    }
  }

  const char* entityId = corRest.in.wildcard[0];
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // the stored entity's types - before anything is forwarded or written
    return true;
#endif

  if (entityId == NULL || entityId[0] == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Component", "missing entity id in URL");
    return true;
  }

  // timerel — optional for the single-entity GET (mandatory only for the
  // multi-entity GET /temporal/entities, per TS 104-176 § 8.2.3.1). When present,
  // timeAt is mandatory; when timerel=between, endTimeAt is too.
  if (corNgsild.timerel != NULL)
  {
    if (corNgsild.timeAt == NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Parameter",
              "missing required URL parameter 'timeAt' (timerel='%s')", corNgsild.timerel);
      return true;
    }
    if (strcmp(corNgsild.timerel, "between") == 0 && corNgsild.endTimeAt == NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Parameter",
              "missing required URL parameter 'endTimeAt' for timerel='between'");
      return true;
    }
  }

  // § 5.2.6.7.4: aggrMethods cardinality is 1 when aggregatedValues is the
  // requested representation — i.e. it is mandatory. Without it there is
  // nothing to aggregate, so the request is malformed.
  if (corNgsild.format == LdFormatAggregatedValues && corNgsild.aggrMethodsV == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Parameter",
            "'aggrMethods' is required when the requested format is 'aggregatedValues'");
    return true;
  }

  // § 5.3.2.7: aggrMethods is a closed enum. An unrecognised method would be
  // silently dropped (empty aggregation), so reject it with 400 BadRequestData.
  if (corNgsild.format == LdFormatAggregatedValues)
  {
    for (int i = 0; corNgsild.aggrMethodsV[i] != NULL; i++)
    {
      if (!ldAggrMethodValid(corNgsild.aggrMethodsV[i]))
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid URL Parameter",
                "'%s' is not a valid aggregation method (§ 5.3.2.7)", corNgsild.aggrMethodsV[i]);
        return true;
      }
    }
  }

  if (troe.entityTemporalRetrieve == NULL)
  {
    troeNotAvailable("temporal-entity retrieve");
    return true;
  }

  // TS 104-176 § 6.4.9 / § 7.9.2 — NGSILD-Snapshot routes the temporal retrieve
  // to the snap-tenant's frozen TRoE store. Distop dispatch is bypassed
  // entirely (the snap-tenant already holds the captured federated view).
  bool                 snapSeen = false;
  LdSnapshotCacheItem* snapItem = ldSnapshotItemFromHeader(&snapSeen);
  if (snapSeen && snapItem == NULL)
    return true;  // 404 already raised by helper

  TroeQueryFilter filter;
  memset(&filter, 0, sizeof(filter));
  filter.timerel      = corNgsild.timerel;
  filter.timeAtIso    = corNgsild.timeAt;
  filter.endTimeAtIso = corNgsild.endTimeAt;
  filter.timeproperty = corNgsild.timeproperty;
  filter.attrV        = corNgsild.attrsV;
  filter.lastN        = corNgsild.lastN;
  filter.firstN       = corNgsild.firstN;
  filter.offsetN      = corNgsild.offsetN;
  filter.datasetIdV   = corNgsild.datasetIdV;
#if COR_FEATURE_RESPONSE_BUDGET
  //
  // The byte budget (--maxResponseSize, TroeDriver.h): an entity whose instances do not fit comes
  // with the K per attribute that do - a smaller instance limit, the rest behind the temporal
  // pagination Link (offsetN + K), as the instance cap does
  //
  filter.maxBytes     = responseBudgetBytes;
#endif

  Tenant* tenantP = (snapItem != NULL)
                      ? (Tenant*) snapItem->snapTenantP
                      : (Tenant*) corNgsild.tenantP;

  TroeRangeInfo rangeInfo;
  memset(&rangeInfo, 0, sizeof(rangeInfo));

  // Distop dispatch: match CSRs that advertise retrieveTemporal. Default
  // operationsMask (federationOps) does NOT include retrieveTemporal per
  // § 9.2 Table 9.2-2 — CSRs must opt in explicitly.
  LdRegCacheItem** exclV  = NULL;
  LdRegCacheItem** redirV = NULL;
  LdRegCacheItem** inclV  = NULL;
  LdRegCacheItem** auxV   = NULL;
  int              exclN  = 0;
  int              redirN = 0;
  int              inclN  = 0;
  int              auxN   = 0;

  if (snapItem == NULL && !corNgsild.local && tenantP != NULL && tenantP->regCacheP != NULL)
  {
    exclN  = ldRegCacheMatchForRetrieve((LdRegCache*) tenantP->regCacheP,
                                        entityId, corNgsild.typeV,
                                        LdRegModeExclusive, &exclV);
    redirN = ldRegCacheMatchForRetrieve((LdRegCache*) tenantP->regCacheP,
                                        entityId, corNgsild.typeV,
                                        LdRegModeRedirect, &redirV);
    inclN  = ldRegCacheMatchForRetrieve((LdRegCache*) tenantP->regCacheP,
                                        entityId, corNgsild.typeV,
                                        LdRegModeInclusive, &inclV);
    auxN   = ldRegCacheMatchForRetrieve((LdRegCache*) tenantP->regCacheP,
                                        entityId, NULL,
                                        LdRegModeAuxiliary, &auxV);
  }

  const char* ownAlias = ldCsourceAliasForTenant(tenantP != NULL ? tenantP->name : NULL,
                                                  &corRest.kalloc);
  if (ldDistOpLoopDetected(ownAlias))
  {
    // An exclusive or redirect registration here, on a request that already went through this broker: the loop
    // of TS 104-176 § 6.3 - what the local store does not have is a 508, not a 404 (as getEntity)
    if ((exclN > 0) || (redirN > 0))
      corNgsild.loopBlocked508 = true;

    ldRegCacheMatchRelease(exclV,  exclN);  exclV  = NULL; exclN  = 0;
    ldRegCacheMatchRelease(redirV, redirN); redirV = NULL; redirN = 0;
    ldRegCacheMatchRelease(inclV,  inclN);  inclV  = NULL; inclN  = 0;
    ldRegCacheMatchRelease(auxV,   auxN);   auxV   = NULL; auxN   = 0;
  }

  // Local TRoE retrieve. result==NULL is "no temporal data here yet";
  // distops may still produce a response, so we keep going.
  CorNode* result = NULL;
  int     r      = troe.entityTemporalRetrieve(tenantP, entityId, &filter, &result, &rangeInfo);

  if (r != TROE_OK && r != TROE_NOT_FOUND)
  {
    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
    ldRegCacheMatchRelease(auxV,   auxN);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "temporal retrieve failed for entity '%s'", entityId);
    return true;
  }

#if COR_FEATURE_RESPONSE_BUDGET
  if (filter.budgetHit && (result == NULL))
  {
    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
    ldRegCacheMatchRelease(auxV,   auxN);
    responseBudgetTooMany("one instance of every attribute of this entity, together,");
    return true;
  }
#endif

  bool haveDistop = (exclN > 0 || redirN > 0 || inclN > 0 || auxN > 0);

  if (haveDistop)
  {
    const char* fwdQuery = buildTemporalForwardQuery(&corRest.kalloc);

    // Pre-strip excl/redir locally-registered attrs (§ 9.3.3) regardless
    // of forward outcome — claim invariant wins.
    LdRegCacheItem** stripV[2] = { exclV, redirV };
    int              stripN[2] = { exclN, redirN };
    for (int g = 0; g < 2; g++)
    {
      for (int i = 0; i < stripN[g]; i++)
      {
        LdRegCacheItem* csr = stripV[g][i];
        if (csr->endpoint == NULL || !ldRegOpSupported(csr, LdOpRetrieveTemporal)) continue;
        if (ldDistOpCsrWouldLoop(csr, ownAlias)) continue;
        if (result == NULL) continue;
        for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
          stripInfoAttrsFromTemporal(result, riP);
      }
    }

    LdRegCacheItem** groups[]  = { exclV, redirV, inclV, auxV };
    int              counts[]  = { exclN, redirN, inclN, auxN };
    // exclusive/redirect: per-riP forward (riP loop body); inclusive/aux:
    // one forward per CSR (break after first matching riP).
    bool             oncePerCsr[] = { false, false, true, true };

    int total = 0;
    for (int g = 0; g < 4; g++)
      for (int i = 0; i < counts[g]; i++)
      {
        if (oncePerCsr[g]) { total++; continue; }
        for (LdRegInfo* riP = groups[g][i]->infoV; riP != NULL; riP = riP->next) total++;
      }

    LdDistOpBatchItem*   items     = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchItem));
    memset(items, 0, total * sizeof(LdDistOpBatchItem));
    LdDistOpBatchResult* results   = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchResult));
    int*                 itemGroup = (int*)                 corAlloc(&corRest.kalloc, total * sizeof(int));
    int                  itemCount = 0;
    memset(results, 0, total * sizeof(LdDistOpBatchResult));

    const char* tpath = "/ngsi-ld/v1/temporal/entities/";
    int qsLen = (fwdQuery != NULL && fwdQuery[0] != 0) ? (int) strlen(fwdQuery) : 0;

    for (int g = 0; g < 4; g++)
    {
      for (int i = 0; i < counts[g]; i++)
      {
        LdRegCacheItem* csr = groups[g][i];
        if (csr->endpoint == NULL || !ldRegOpSupported(csr, LdOpRetrieveTemporal)) continue;
        if (ldDistOpCsrWouldLoop(csr, ownAlias))
        {
          if (g < 2)                                // exclusive / redirect: out of reach through a loop (TS 104-176 § 6.3.5)
            corNgsild.loopBlocked508 = true;
          continue;
        }

        for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
        {
          (void) riP;
          int baseLen = strlen(csr->endpoint);
          int pathLen = strlen(tpath);
          int idLen   = strlen(entityId);
          char* url = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + 1 + qsLen + 1);
          strcpy(url, csr->endpoint);
          strcpy(url + baseLen, tpath);
          strcpy(url + baseLen + pathLen, entityId);
          if (qsLen > 0)
          {
            url[baseLen + pathLen + idLen] = '?';
            strcpy(url + baseLen + pathLen + idLen + 1, fwdQuery);
          }

          items[itemCount].csr     = csr;
          items[itemCount].url     = url;
          items[itemCount].body    = NULL;
          items[itemCount].bodyLen = 0;
          itemGroup[itemCount]     = g;
          itemCount++;

          if (oncePerCsr[g]) break;
        }
      }
    }

    if (itemCount > 0)
    {
#if COR_FEATURE_RESPONSE_BUDGET
      //
      // The byte budget over the sources' answers: each read up to the budget and no further; then the
      // instance arrays of every attribute - this broker's and each source's - cut at the same depth,
      // the most instances of each that fit together, so offsetN + that depth is where all of them go
      // on (responseBudget.h). A source whose answer could not be read leaves nothing to cut: refused.
      //
      ldDistOpSendMultiMax(items, itemCount, CorVerbGet, ownAlias, results, responseBudgetBytes);

      if (responseBudgetBytes > 0)
      {
        int partSize = 0;
        for (int i = 0; i <= itemCount; i++)
        {
          CorNode* eP = (i == itemCount) ? result : results[i].responseTree;
          if ((eP != NULL) && (eP->type == CorObject))
            for (CorNode* aP = eP->value.head; aP != NULL; aP = aP->next)
              ++partSize;
        }

        CorNode** partV = (CorNode**) corAlloc(&corRest.kalloc, (partSize + 1) * sizeof(CorNode*));
        int       parts = 0;

        for (int i = 0; i <= itemCount; i++)
        {
          if ((i < itemCount) && results[i].tooLarge)
          {
            char what[512];
            snprintf(what, sizeof(what), "the answer of Context Source '%s' (lower 'lastN' or 'firstN')",
                     (items[i].csr->regId != NULL) ? items[i].csr->regId : "?");
            ldRegCacheMatchRelease(exclV,  exclN);
            ldRegCacheMatchRelease(redirV, redirN);
            ldRegCacheMatchRelease(inclV,  inclN);
            ldRegCacheMatchRelease(auxV,   auxN);
            responseBudgetTooMany(what);
            return true;
          }

          if ((i < itemCount) && ((results[i].statusCode < 200) || (results[i].statusCode >= 300)))
            continue;

          CorNode* eP = (i == itemCount) ? result : results[i].responseTree;
          if ((eP == NULL) || (eP->type != CorObject))
            continue;

          for (CorNode* aP = eP->value.head; aP != NULL; aP = aP->next)
          {
            if (aP->type == CorArray)                    // an attribute: its instances
              partV[parts++] = aP;
          }
        }

        int depth = responseBudgetDepth(partV, parts, responseBudgetBytes, 0, filter.budgetHit ? rangeInfo.size : -1);

        if (depth == 0)
        {
          ldRegCacheMatchRelease(exclV,  exclN);
          ldRegCacheMatchRelease(redirV, redirN);
          ldRegCacheMatchRelease(inclV,  inclN);
          ldRegCacheMatchRelease(auxV,   auxN);
          responseBudgetTooMany("one instance of every attribute of this entity, here and at its Context Sources together,");
          return true;
        }

        if (depth > 0)
        {
          responseBudgetCut(partV, parts, depth);
          rangeInfo.size    = depth;
          rangeInfo.hasMore = true;
        }
      }
#else
      ldDistOpSendMulti(items, itemCount, CorVerbGet, ownAlias, results);
#endif

      for (int i = 0; i < itemCount; i++)
      {
        int code = results[i].statusCode;

        if ((code == 508) && (itemGroup[i] < 2))    // an exclusive / redirect source found the loop: so did this request
          corNgsild.loopBlocked508 = true;

        if (code < 200 || code >= 300) continue;

        CorNode* upP = results[i].responseTree;
        if ((upP == NULL) || (upP->type != CorObject)) continue;   // no Entity: the source brought nothing
        corLdExpandTree(upP, corNgsild.contextP, &corRest.kalloc);
        ldStripAtContext(upP);

        bool keepOnlyMissing = (itemGroup[i] == 3);
        if (result == NULL) result = upP;
        else                mergeTemporalInto(result, upP, keepOnlyMissing);
      }
    }
  }

  ldRegCacheMatchRelease(exclV,  exclN);
  ldRegCacheMatchRelease(redirV, redirN);
  ldRegCacheMatchRelease(inclV,  inclN);
  ldRegCacheMatchRelease(auxV,   auxN);

  if (result == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Temporal data not found",
            "no temporal data for entity '%s'", entityId);
    return true;
  }

  //
  // The entity ID selects the entity; attrs, datasetId and the temporal range only decide what comes back
  // (KZ 2026-11-27; ts-104-175!42: 10.4.2, 11.3.2 - "S1 holds the Entity without Attribute instances; this is not
  // an error"). 404 only for an entity the temporal database does not have (above) - the current state is another
  // database. An existing entity none of whose requested attributes has an instance in the range: { id, type } and
  // each requested attribute it has, without instances
  //
  if (corNgsild.attrsV != NULL)
  {
    bool hasUserAttr = false;
    for (CorNode* c = result->value.head; c != NULL; c = c->next)
    {
      if (c->name == NULL)                    continue;
      if (c->name[0] == '@')                  continue;
      if (ldTermId(c) == CorTermId)           continue;
      if (ldTermId(c) == CorTermType)         continue;
      if (ldTermId(c) == CorTermScope)        continue;
      if (ldTermId(c) == CorTermCreatedAt)    continue;   // system temporal properties - not user attributes
      if (ldTermId(c) == CorTermModifiedAt)   continue;
      hasUserAttr = true;
      break;
    }

    if (hasUserAttr == false)
      emptyAttrsNote(result, attrsHad(tenantP, entityId));
  }

  // § 7.3.2 / § 7.3.2: pick/omit attribute projection (lang reduction
  // and ?format=temporalValues run in renderHook, see ldHooks.c).
  //
  // § 7.3.2: "If the resulting Entity contains no members, the operation
  // shall return ResourceNotFound." Members are id / type / optional
  // scope / expiresAt / user attributes; @context is JSON-LD aux. createdAt /
  // modifiedAt are SystemAttributes and only present with ?sysAttrs=true.
  troeProjectionMembers();                           // pick/omit of expiresAtHistory, a member with no @context term

  if (corNgsild.pickV != NULL || corNgsild.omitV != NULL)
  {
    ldPickOmit(result, corNgsild.pickV, corNgsild.omitV);

    bool hasMembers = false;
    for (CorNode* c = result->value.head; c != NULL; c = c->next)
    {
      if (c->name == NULL)                          continue;
      if (strcmp(c->name, "@context")        == 0)  continue;
      if (!corNgsild.sysAttrs &&
          (ldTermId(c) == CorTermCreatedAt ||
           ldTermId(c) == CorTermModifiedAt))
        continue;
      hasMembers = true;
      break;
    }
    if (!hasMembers)
    {
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Nothing left to return",
              "entity '%s' has no members after pick/omit projection", entityId);
      return true;
    }
  }

#if COR_FEATURE_AUTH
  authEntityAttrsFilter(result);                      // the attributes no policy allows, left out (the entity itself was asked about at the start)
#endif
  corRest.out.responseTree = result;

  // § 6.4.7.3: when instances remain beyond the returned page, emit
  // Link rel="intervalafter"/"intervalbefore" page pointers. Distop
  // results don't currently carry range info; this only fires when the
  // local TRoE result was paginated.
  ldTemporalPaginationLinkHeader(rangeInfo.hasMore, rangeInfo.size);
  corRest.out.httpStatusCode = 200;

  return true;
}
