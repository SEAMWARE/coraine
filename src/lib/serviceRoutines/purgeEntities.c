//
// FILE            purgeEntities.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/v1/entities — Purge Entities (§ 10.2.12 / TS 104-176 § 7.2.3.3).
//
// Query-based deletion:
//   - filters (type / id / idPattern / attrs / q / geoquery / scopeQ)
//     select the target set;
//   - `drop=a,b` deletes only the listed attributes from each matching
//     entity (partial purge);
//   - `keep=a,b` deletes every attribute EXCEPT the listed ones;
//   - neither → whole entity is deleted.
//
// At least one non-trivial filter must be provided unless ?local=true
// (§ 10.2.12.4). Distops: forward the request to every matching CSR
// that supports the purgeEntity operation, narrowed to what each part of
// its registration covers. Partial success → 207 with
// BatchOperationResult (§ 5.2.6.8.1).
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp, strlen, strcpy, memcpy
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corBase/corUriPasswordMask.h"                // corUriPasswordMask
#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbDelete
#include "corRest/corRestUrlValueEncode.h"             // corRestUrlValueEncode

#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corAlloc/corAlloc.h"                       // corAlloc

#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdInit.h"                       // corLdCoreContext

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdProblem.h"                      // LD_ERROR_CONFLICT
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityDelete
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsEntityKeyword
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_NGSILD_NULL

#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldEntityMatch.h"                  // ldEntityMatchQ
#include "corNgsild/ldTraceLevels.h"                  // LdTRegMatch
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                       // ldDistOpLoopDetected, ldDistOpSend, ldDistOpBatchErrorAdd, ldDistOpForwardContext

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/DbQueryFilter.h"                        // DbQueryFilter
#include "db/Tenant.h"                               // Tenant

#include "corLog/corLog.h"                           // COR_T
#include "coraineTraceLevels.h"                     // CtDistOpRequest

#include "serviceRoutines/getEntities.h"             // attrsSelection, ForwardUnit, csrForwardUnits, compactForUrl
#include "serviceRoutines/purgeEntities.h"           // Own interface



// -----------------------------------------------------------------------------
//
// forwardUrl - "<endpoint>/ngsi-ld/v1/entities?<query>" for one part of a registration (ForwardUnit)
//
// The request's own parameters, rebuilt from corRest.in.uriParamV (corRest's URL-params parser mutates the
// original ?query= buffer in-place, so corRest.in.urlParams is corrupted by the time a service routine sees it),
// except what the part narrows: a part with types of its own sends those (compacted with the registration's
// @context), and a part with ids or an idPattern of its own sends those instead of the request's. A forward never
// asks a source for more than its registration covers (TS 104-175 § 9.3.2) - the receiver applies § 10.2.12 to
// what it is asked for.
//
static char* forwardUrl(LdRegCacheItem* csr, ForwardUnit* unitP)
{
  bool          ownTypes = (unitP->typeV != NULL) && (unitP->typeV != corNgsild.typeV);
  CorLdContext* csrCtx   = ldDistOpForwardContext(csr);
  const char*   path     = "/ngsi-ld/v1/entities";
  int           need     = strlen(csr->endpoint) + sizeof("/ngsi-ld/v1/entities?type=") + strlen(unitP->idParam) + 1;

  if (csrCtx == NULL)
    csrCtx = corLdCoreContext();

  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* k = corRest.in.uriParamV[i].key;
    const char* v = corRest.in.uriParamV[i].value;
    if (k == NULL) continue;
    need += strlen(k) + 2 + ((v != NULL) ? 3 * strlen(v) : 0);   // key=value& - the value decoded on the way in, re-encoded on the way out
  }

  const char** typeV = NULL;
  int          typeN = 0;
  if (ownTypes)
  {
    while (unitP->typeV[typeN] != NULL) typeN++;
    typeV = (const char**) corAlloc(&corRest.kalloc, (typeN + 1) * sizeof(char*));
    for (int t = 0; t < typeN; t++)
    {
      typeV[t] = compactForUrl(csrCtx, unitP->typeV[t], &corRest.kalloc);
      need    += strlen(typeV[t]) + 1;
    }
  }

  char* url = (char*) corAlloc(&corRest.kalloc, need);
  int   pos = strlen(csr->endpoint);
  int   qs;

  strcpy(url, csr->endpoint);
  memcpy(&url[pos], path, sizeof("/ngsi-ld/v1/entities") - 1);
  pos += sizeof("/ngsi-ld/v1/entities") - 1;
  url[pos++] = '?';
  qs = pos;

  if (ownTypes)
  {
    memcpy(&url[pos], "type=", sizeof("type=") - 1);
    pos += sizeof("type=") - 1;
    for (int t = 0; t < typeN; t++)
    {
      if (t > 0) url[pos++] = ',';
      strcpy(&url[pos], typeV[t]);
      pos += strlen(typeV[t]);
    }
  }

  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* k = corRest.in.uriParamV[i].key;
    const char* v = corRest.in.uriParamV[i].value;
    if (k == NULL) continue;
    if (ownTypes && (strcmp(k, "type") == 0)) continue;
    if ((unitP->clientIds == false) && ((strcmp(k, "id") == 0) || (strcmp(k, "idPattern") == 0))) continue;

    if (pos > qs) url[pos++] = '&';
    strcpy(&url[pos], k);
    pos += strlen(k);
    url[pos++] = '=';

    //
    // Re-encoded: corRest handed us the DECODED value, and a raw '&' in it
    // would start a new parameter at the receiver.
    //
    if (v != NULL)
    {
      const char* enc = corRestUrlValueEncode(v, &corRest.kalloc);
      strcpy(&url[pos], enc);
      pos += strlen(enc);
    }
  }

  // the part's own "&id=..." / "&idPattern=..."
  const char* idParam = unitP->idParam;
  if ((idParam[0] == '&') && (pos == qs))
    idParam = &idParam[1];
  strcpy(&url[pos], idParam);
  pos += strlen(idParam);

  if (pos == qs)        // no query at all
    --pos;
  url[pos] = 0;

  return url;
}



// -----------------------------------------------------------------------------
//
// unitIds - the entity ids a part of a registration is asked to purge: its own (picked from the request's), else
// the request's - NULL when the request names none
//
static const char** unitIds(ForwardUnit* unitP, int* idNP)
{
  if (unitP->idV != NULL)
  {
    *idNP = unitP->idN;
    return unitP->idV;
  }

  *idNP = 0;
  if ((unitP->clientIds == false) || (corNgsild.idV == NULL))
    return NULL;

  while (corNgsild.idV[*idNP] != NULL)
    *idNP += 1;

  return (const char**) corNgsild.idV;
}



// -----------------------------------------------------------------------------
//
// inStringV - true if `s` is in a NULL-terminated string array
//
static bool inStringV(char** strV, const char* s)
{
  if (strV == NULL) return false;
  for (int i = 0; strV[i] != NULL; i++)
    if (strcmp(strV[i], s) == 0)
      return true;
  return false;
}



// -----------------------------------------------------------------------------
//
// namesValid - the names of 'drop' or 'keep' (NULL: not given) are names; false: the 400 is given
//
// Before anything is purged: with a 'keep' that is no name, nothing would be kept.
//
static bool namesValid(char** nameV)
{
  for (int i = 0; (nameV != NULL) && (nameV[i] != NULL); i++)
  {
    if (corLdExpand(corNgsild.contextP, nameV[i], &corRest.kalloc, NULL, NULL) == NULL)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// partialPurge - delete a subset of an entity's attrs by posting a
// null-marker fragment to db.entityAttrsSet.
//
// For dropV: fragment = { attr1: "urn:ngsi-ld:null", attr2: ... }.
// For keepV: we need the stored entity to know which attrs to null-out.
//
// Returns DB_OK / DB_NOT_FOUND / DB_ERR.
//
static int partialPurge(Tenant* tenantP, const char* entityId, char** dropV, char** keepV)
{
  if (db.entityAttrsSet == NULL)
    return DB_ERR;

  CorNode* fragment = corTreeObject(corRest.kallocP, NULL);

  if (dropV != NULL)
  {
    for (int i = 0; dropV[i] != NULL; i++)
    {
      const char* iri = corLdExpand(corNgsild.contextP, dropV[i], &corRest.kalloc, NULL, NULL);
      if (iri == NULL) iri = dropV[i];
      corTreeChildAdd(fragment, corTreeString(corRest.kallocP, iri, LD_VOCAB_NGSILD_NULL));
    }
  }
  else if (keepV != NULL)
  {
    CorNode* entityP = NULL;
    int r = db.entityRetrieve(tenantP, entityId, &entityP);
    if (r != DB_OK || entityP == NULL)
      return r;

    // Build expanded keep-list once.
    int    keepN = 0;
    while (keepV[keepN] != NULL) keepN++;

    const char** keepIri = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * (keepN + 1));
    for (int i = 0; i < keepN; i++)
    {
      const char* iri = corLdExpand(corNgsild.contextP, keepV[i], &corRest.kalloc, NULL, NULL);
      keepIri[i] = (iri != NULL) ? iri : keepV[i];
    }
    keepIri[keepN] = NULL;

    for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrP->next)
    {
      if (ldIsEntityMember(attrP)) continue;
      if (inStringV((char**) keepIri, attrP->name)) continue;

      corTreeChildAdd(fragment, corTreeString(corRest.kallocP, attrP->name, LD_VOCAB_NGSILD_NULL));
    }
  }

  // Empty fragment → nothing to do
  if (fragment->value.head == NULL)
    return DB_OK;

  LdMergeReport report = { NULL };
  return db.entityAttrsSet(tenantP, entityId, fragment, true,
                           corRest.requestStartTime, &report);
}



// -----------------------------------------------------------------------------
//
// hasRestrictiveFilter - § 10.2.12.4: at least one of a CLOSED list, else BadRequestData (too wide query)
//
//   a. selector of Entity Types                          -> type
//   b. list of Attribute names                           -> attrs, drop, keep
//   c. NGSI-LD Query                                     -> q
//   d. NGSI-LD GeoQuery                                  -> georel + geometry + coordinates
//   e. local scope                                       -> local=true (the caller's test)
//
// id, idPattern and scopeQ narrow the set but are not on the list: "it is not possible to purge a set of
// entities by only specifying desired Entity identifiers" (§ 10.2.12.3) - as for Query Entities (§ 10.4.3.4).
//
static bool hasRestrictiveFilter(void)
{
  if (corNgsild.typeV       != NULL) return true;
  if (corNgsild.typeExpr    != NULL) return true;
  if (corNgsild.attrsV      != NULL) return true;
  if (corNgsild.dropV       != NULL) return true;
  if (corNgsild.keepV       != NULL) return true;
  if (corNgsild.qExpr       != NULL) return true;
  if ((corNgsild.geoRel != NULL) && (corNgsild.geometry != NULL) && (corNgsild.coordinates != NULL)) return true;
  return false;
}



// -----------------------------------------------------------------------------
//
// successAdd - an entity id into success[], once
//
static void successAdd(CorNode* successArrayP, const char* entityId)
{
  for (CorNode* p = successArrayP->value.head; p != NULL; p = p->next)
  {
    if ((p->type == CorString) && (strcmp(p->value.s, entityId) == 0))
      return;
  }

  corTreeChildAdd(successArrayP, corTreeString(corRest.kallocP, NULL, entityId));
}



// -----------------------------------------------------------------------------
//
// forwardErrorAdd - a registration's failure as EntityErrors (§ 5.2.6.8.2): "entityId - Entity ID corresponding
// to the Entity in error". The entities are the ones the part of the registration was asked to purge (unitIds) - never
// an id the registration does not cover. A purge naming none (type, q, ...) does not know which of the source's
// entities it would have reached - then the registration stands in for them.
//
static void forwardErrorAdd(CorNode* errorsArrayP, const char* regId, ForwardUnit* unitP, int status, const char* type, const char* title, const char* detail)
{
  int          idN = 0;
  const char** idV = unitIds(unitP, &idN);

  if (idN == 0)
  {
    ldDistOpBatchErrorAdd(errorsArrayP, regId, status, type, title, detail, regId);
    return;
  }

  for (int ix = 0; ix < idN; ix++)
    ldDistOpBatchErrorAdd(errorsArrayP, idV[ix], status, type, title, detail, regId);
}



// -----------------------------------------------------------------------------
//
// errorStatus - the status of a BatchEntityError (its error's), 0 if it has none
//
static long long errorStatus(CorNode* batchErrorP)
{
  CorNode* errP    = corTreeLookup(batchErrorP, "error");
  CorNode* statusP = ((errP != NULL) && (errP->type == CorObject)) ? corTreeLookup(errP, "status") : NULL;

  return ((statusP != NULL) && (statusP->type == CorInt)) ? statusP->value.i : 0;
}



// -----------------------------------------------------------------------------
//
// forwardResultAdd - what one registration's source answered, into success[] / errors[]
//
// A BatchOperationResult (its 207) names the entities itself: its success[] and errors[] are taken over, each
// error with the registration - but a 404 (the entity is not there), which is no error of the purge, as a 404 answer
// is none. Any other 2xx names none: the ids the request names, if any, were purged there.
//
static void forwardResultAdd(CorNode* successArrayP, CorNode* errorsArrayP, const char* regId, ForwardUnit* unitP, LdDistOpBatchResult* resP)
{
  int upCode = resP->statusCode;

  if ((upCode >= 200) && (upCode < 300))
  {
    CorNode* okP  = (resP->responseTree != NULL) ? corTreeLookup(resP->responseTree, "success") : NULL;
    CorNode* errP = (resP->responseTree != NULL) ? corTreeLookup(resP->responseTree, "errors")  : NULL;

    if ((okP != NULL) && (okP->type == CorArray))
    {
      for (CorNode* p = okP->value.head; p != NULL; p = p->next)
      {
        if (p->type == CorString)
          successAdd(successArrayP, p->value.s);
      }
    }
    else if (upCode != 207)
    {
      int          idN = 0;
      const char** idV = unitIds(unitP, &idN);
      for (int ix = 0; ix < idN; ix++)
        successAdd(successArrayP, idV[ix]);
    }

    if ((errP != NULL) && (errP->type == CorArray))
    {
      CorNode* nextP;
      for (CorNode* p = errP->value.head; p != NULL; p = nextP)
      {
        nextP = p->next;
        if ((p->type != CorObject) || (errorStatus(p) == 404))    // not there: no error, as a 404 answer is none
          continue;
        if (corTreeLookup(p, "registrationId") == NULL)
          corTreeChildAdd(p, corTreeString(corRest.kallocP, "registrationId", regId));
        p->next = NULL;
        corTreeChildAdd(errorsArrayP, p);
      }
    }
    return;
  }

  if (upCode == 404)
    return;

  forwardErrorAdd(errorsArrayP, regId, unitP, (upCode >= 400) ? upCode : 502, LD_ERROR_INTERNAL_ERROR, "Forward failed",
                  ldDistOpForwardFailureReason(upCode, resP->errorDetail));
}



// -----------------------------------------------------------------------------
//
// purgeEntities -
//
bool purgeEntities(void)
{
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  //
  // Spec guard: at least one restrictive param, OR ?local=true.
  //
  if (!corNgsild.local && !hasRestrictiveFilter())
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Query Too Broad",
            "Purge Entities requires at least one of 'type', 'attrs', 'drop', 'keep', 'q', a GeoQuery or 'local=true' - entity ids, an idPattern or a scopeQ alone are not enough (§ 10.2.12.4, too wide query)");
    return true;
  }

  //
  // 'keep' and 'drop' are mutually exclusive: 'drop' reduces each entity to NOT
  // contain the listed members, 'keep' reduces it down to ONLY those members —
  // combining them is a contradictory request.
  //
  if ((corNgsild.dropV != NULL) && (corNgsild.keepV != NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Request",
            "the 'keep' and 'drop' query parameters are mutually exclusive and cannot be combined in a single Purge Entities request");
    return true;
  }

  if ((namesValid(corNgsild.dropV) == false) || (namesValid(corNgsild.keepV) == false))
    return true;

  //
  // DistOps dispatch. Skipped when ?local=true or no regCache. Each matching CSR gets the request's URL,
  // narrowed to each part of its registration (forwardUrl): the receiver applies § 10.2.12 locally
  // within its own registry scope.
  //
  CorNode* errorsArrayP = corTreeArray(corRest.kallocP, "errors");
  CorNode* successArrayP = corTreeArray(corRest.kallocP, "success");

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  if (dispatch && ldDistOpLoopDetected(ownAlias))
    dispatch = false;

  if (dispatch)
  {
    char** typeArr = corNgsild.typeV;

    LdRegCacheItem** exclV  = NULL;
    LdRegCacheItem** redirV = NULL;
    LdRegCacheItem** inclV  = NULL;
    int exclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  NULL, typeArr, NULL,
                                                  LdRegModeExclusive, &exclV);
    int redirN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  NULL, typeArr, NULL,
                                                  LdRegModeRedirect, &redirV);
    int inclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  NULL, typeArr, NULL,
                                                  LdRegModeInclusive, &inclV);

    LdRegCacheItem** groups[]     = { exclV,       redirV,     inclV      };
    int              counts[]     = { exclN,       redirN,     inclN      };
    const char*      modeTag[]    = { "exclusive", "redirect", "inclusive" };
    bool             opConflict[] = { true,        true,       false      };

    int                  itemCap   = exclN + redirN + inclN + 1;
    LdDistOpBatchItem*   items     = (LdDistOpBatchItem*) corAlloc(&corRest.kalloc, itemCap * sizeof(LdDistOpBatchItem));
    ForwardUnit**        itemUnitV = (ForwardUnit**)      corAlloc(&corRest.kalloc, itemCap * sizeof(ForwardUnit*));
    int                  itemCount = 0;

    for (int g = 0; g < 3; g++)
    {
      for (int i = 0; i < counts[g]; i++)
      {
        LdRegCacheItem* csr   = groups[g][i];
        const char*     regId = (csr->regId != NULL) ? csr->regId : "<no id>";

        if (csr->endpoint == NULL)                  continue;
        if (ldDistOpCsrWouldLoop(csr, ownAlias))    continue;

        //
        // § 5.2.6.5.1 csf — the Context Source Filter picks the registrations the
        // purge reaches. It is matched against the registration itself, never
        // against the Entities, so a registration we cannot inspect is out.
        //
        if (corNgsild.csfExpr != NULL)
        {
          if ((csr->regTree == NULL) || !ldEntityMatchQ(csr->regTree, corNgsild.csfExpr))
          {
            COR_T(LdTRegMatch, "%s: matched, but NOT purged: the registration does not match csf '%s'", regId, corNgsild.csf);
            continue;
          }
        }

        //
        // The parts of the registration the purge reaches - each asked for what it covers, and nothing more
        // (TS 104-175 § 9.3.2): its types, and its ids picked from the request's (see ForwardUnit, getEntities.h).
        //
        int          unitN = 0;
        ForwardUnit* unitV = csrForwardUnits(csr, &unitN, &corRest.kalloc);
        if (unitN == 0)
        {
          COR_T(LdTRegMatch, "%s: matched, but NOT purged: no part of the registration covers the request", regId);
          continue;
        }

        for (int u = 0; u < unitN; u++)
        {
          ForwardUnit* unitP = &unitV[u];

          if (!ldRegOpSupported(csr, corRest.serviceP->ldOp))
          {
            if (!opConflict[g]) break;
            char detail[256];
            snprintf(detail, sizeof(detail), "%s registration does not support purgeEntity", modeTag[g]);
            forwardErrorAdd(errorsArrayP, regId, unitP, 409, LD_ERROR_CONFLICT, "Operation not supported by the registration", detail);
            continue;
          }

          //
          // A part with an idPattern of its own, and a request with an idPattern (and no ids): one query string carries
          // one idPattern. The registration's purges entities the request does not ask for, the request's purges
          // entities the registration does not cover - neither is sent.
          //
          if ((unitP->clientIds == false) && (unitP->idV == NULL) && (corNgsild.idPattern != NULL) && (corNgsild.idPattern[0] != 0))
          {
            forwardErrorAdd(errorsArrayP, regId, unitP, 422, LD_ERROR_OP_NOT_SUPPORTED, "Not forwarded",
                            "the request's idPattern and the registration's idPattern cannot both be sent in one Purge Entities forward");
            continue;
          }

          if (itemCount >= itemCap)
          {
            LdDistOpBatchItem* nItems = (LdDistOpBatchItem*) corAlloc(&corRest.kalloc, 2 * itemCap * sizeof(LdDistOpBatchItem));
            ForwardUnit**      nUnitV = (ForwardUnit**)      corAlloc(&corRest.kalloc, 2 * itemCap * sizeof(ForwardUnit*));
            memcpy(nItems, items,     itemCount * sizeof(LdDistOpBatchItem));
            memcpy(nUnitV, itemUnitV, itemCount * sizeof(ForwardUnit*));
            items     = nItems;
            itemUnitV = nUnitV;
            itemCap   = 2 * itemCap;
          }

          memset(&items[itemCount], 0, sizeof(LdDistOpBatchItem));
          items[itemCount].csr     = csr;
          items[itemCount].url     = forwardUrl(csr, unitP);
          items[itemCount].body    = NULL;
          items[itemCount].bodyLen = 0;
          itemUnitV[itemCount]     = unitP;

          char shown[1024];
          COR_T(CtDistOpRequest, "forward: DELETE %s", corUriPasswordMask(items[itemCount].url, shown, sizeof(shown)));

          itemCount++;
        }
      }
    }

    if (itemCount > 0)
    {
      LdDistOpBatchResult* results = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, itemCount * sizeof(LdDistOpBatchResult));
      memset(results, 0, itemCount * sizeof(LdDistOpBatchResult));

      ldDistOpSendMulti(items, itemCount, CorVerbDelete, ownAlias, results);

      for (int i = 0; i < itemCount; i++)
        forwardResultAdd(successArrayP, errorsArrayP, items[i].csr->regId, itemUnitV[i], &results[i]);
    }

    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
  }

  //
  // Local purge. Query matching entities, then delete (or partial-delete
  // via drop/keep null-fragment).
  //
  if (db.entityQuery != NULL)
  {
    DbQueryFilter filter = {0};
    filter.idV         = corNgsild.idV;
    filter.idPattern   = corNgsild.idPattern;
    filter.typeV       = corNgsild.typeV;
    filter.typeExpr    = corNgsild.typeExpr;
    filter.scopeExpr   = corNgsild.scopeExpr;
    filter.qExpr       = (corNgsild.attrsV != NULL) ? attrsSelection(corNgsild.qExpr, corNgsild.attrsV, &corRest.kalloc) : corNgsild.qExpr;
    filter.geoRel      = corNgsild.geoRel;
    filter.geometry    = corNgsild.geometry;
    filter.coordinates = corNgsild.coordinates;
    filter.geoproperty = corNgsild.geoproperty
                         ? corNgsild.geoproperty
                         : corLdExpand(corNgsild.contextP, "location", &corRest.kalloc, NULL, NULL);
    filter.limit       = 1000000;  // effectively unlimited — every matching entity
    filter.offset      = 0;
    filter.count       = false;

    CorNode* arrayP = NULL;
    int     qr     = db.entityQuery(tenantP, &filter, &arrayP);

    if ((qr != DB_OK) && (qr != DB_NOT_FOUND))
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error querying the entities to purge");
      return true;
    }

    if (qr == DB_OK && arrayP != NULL)
    {
      bool partial = (corNgsild.dropV != NULL) || (corNgsild.keepV != NULL);

      for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
      {
        CorNode* idP = corTreeLookup(eP, "id");
        if (idP == NULL || idP->type != CorString) continue;
        const char* entityId = idP->value.s;

        if (partial)
        {
          int pr = partialPurge(tenantP, entityId, corNgsild.dropV, corNgsild.keepV);
          if (pr == DB_OK)
            successAdd(successArrayP, entityId);
          else if (pr != DB_NOT_FOUND)
            ldDistOpBatchErrorAdd(errorsArrayP, entityId, 500,
                                  LD_ERROR_INTERNAL_ERROR, "Internal Error",
                                  "partial-purge db error", NULL);
        }
        else
        {
          // Pre-fetch for subscription notification
          CorNode* preImage = NULL;
          if (tenantP->subCacheP != NULL)
            db.entityRetrieve(tenantP, entityId, &preImage);

          int dr = db.entityDelete(tenantP, entityId);
          if (dr == DB_OK)
          {
            successAdd(successArrayP, entityId);
            if (tenantP->subCacheP != NULL && preImage != NULL)
              ldNotifyDeferDelete((LdSubCache*) tenantP->subCacheP, preImage, corRest.requestStartTime);
          }
          else if (dr != DB_NOT_FOUND)
          {
            ldDistOpBatchErrorAdd(errorsArrayP, entityId, 500,
                                  LD_ERROR_INTERNAL_ERROR, "Internal Error",
                                  "db error on purge", NULL);
          }
        }
      }
    }
  }

  //
  // Response:
  //   - errors[] empty → 204 No Content
  //   - errors[] non-empty → 207 Multi-Status + BatchOperationResult body
  //
  int errorsCount = 0;
  for (CorNode* p = errorsArrayP->value.head; p != NULL; p = p->next) errorsCount++;

  if (errorsCount == 0)
  {
    corRest.out.httpStatusCode = 204;
    return true;
  }

  CorNode* respBodyP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(respBodyP, successArrayP);
  corTreeChildAdd(respBodyP, errorsArrayP);

  corRest.out.responseTree   = respBodyP;
  corRest.out.httpStatusCode = 207;
  return true;
}
