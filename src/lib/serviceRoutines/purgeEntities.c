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
// (§ 10.2.12.4). Distops: forward the same URL to every matching CSR
// that supports the purgeEntity operation. Partial success → 207 with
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
#include "corNgsild/ldDistOp.h"                       // ldDistOpLoopDetected, ldDistOpSend, ldDistOpBatchErrorAdd

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/DbQueryFilter.h"                        // DbQueryFilter
#include "db/Tenant.h"                               // Tenant

#include "corLog/corLog.h"                           // COR_T
#include "coraineTraceLevels.h"                     // CtDistOpRequest

#include "serviceRoutines/getEntities.h"             // attrsSelection
#include "serviceRoutines/purgeEntities.h"           // Own interface



// -----------------------------------------------------------------------------
//
// rebuildQueryString - regenerate a query string from corRest.in.uriParamV
//
// corRest's URL-params parser mutates the original ?query= buffer
// in-place during parsing, so corRest.in.urlParams is corrupted by the
// time a service routine sees it. We rebuild from the parsed KV array.
//
static char* rebuildQueryString(void)
{
  int total = 1;   // NUL
  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* k = corRest.in.uriParamV[i].key;
    const char* v = corRest.in.uriParamV[i].value;
    if (k == NULL) continue;
    total += strlen(k) + 1;                   // key + '='
    if (v != NULL) total += 3 * strlen(v);    // value — decoded on the way in, re-encoded on the way out
    total += 1;                               // '&'
  }

  char* buf = (char*) corAlloc(&corRest.kalloc, total);
  int   pos = 0;

  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* k = corRest.in.uriParamV[i].key;
    const char* v = corRest.in.uriParamV[i].value;
    if (k == NULL) continue;

    int kLen = strlen(k);

    if (pos > 0) buf[pos++] = '&';
    memcpy(&buf[pos], k, kLen);
    pos += kLen;
    buf[pos++] = '=';

    //
    // Re-encoded: corRest handed us the DECODED value, and a raw '&' in it
    // would start a new parameter at the receiver.
    //
    if (v != NULL)
    {
      const char* enc    = corRestUrlValueEncode(v, &corRest.kalloc);
      int         encLen = strlen(enc);

      memcpy(&buf[pos], enc, encLen);
      pos += encLen;
    }
  }
  buf[pos] = 0;

  return buf;
}



// -----------------------------------------------------------------------------
//
// forwardUrl - "<endpoint>/ngsi-ld/v1/entities?<rebuilt-query>"
//
// Receiver applies § 10.2.12 semantics against its own local scope + CSRs.
//
static char* forwardUrl(const char* endpoint)
{
  const char* path    = "/ngsi-ld/v1/entities";
  int         baseLen = strlen(endpoint);
  int         pathLen = strlen(path);
  char*       query   = rebuildQueryString();
  int         qLen    = strlen(query);
  int         total   = baseLen + pathLen + (qLen > 0 ? 1 + qLen : 0) + 1;

  char* url = (char*) corAlloc(&corRest.kalloc, total);
  strcpy(url, endpoint);
  strcpy(url + baseLen, path);
  if (qLen > 0)
  {
    url[baseLen + pathLen] = '?';
    strcpy(url + baseLen + pathLen + 1, query);
  }
  return url;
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
// to the Entity in error". The entities are the ones the request names (id=); a purge naming none (type, q, ...)
// does not know which of the source's entities it would have reached - then the registration stands in for them.
//
static void forwardErrorAdd(CorNode* errorsArrayP, const char* regId, int status, const char* type, const char* title, const char* detail)
{
  if ((corNgsild.idV == NULL) || (corNgsild.idV[0] == NULL))
  {
    ldDistOpBatchErrorAdd(errorsArrayP, regId, status, type, title, detail, regId);
    return;
  }

  for (int ix = 0; corNgsild.idV[ix] != NULL; ix++)
    ldDistOpBatchErrorAdd(errorsArrayP, corNgsild.idV[ix], status, type, title, detail, regId);
}



// -----------------------------------------------------------------------------
//
// forwardResultAdd - what one registration's source answered, into success[] / errors[]
//
// A BatchOperationResult (its 207) names the entities itself: its success[] and errors[] are taken over, each
// error with the registration. Any other 2xx names none: the ids the request names, if any, were purged there.
//
static void forwardResultAdd(CorNode* successArrayP, CorNode* errorsArrayP, const char* regId, LdDistOpBatchResult* resP)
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
    else if ((upCode != 207) && (corNgsild.idV != NULL))
    {
      for (int ix = 0; corNgsild.idV[ix] != NULL; ix++)
        successAdd(successArrayP, corNgsild.idV[ix]);
    }

    if ((errP != NULL) && (errP->type == CorArray))
    {
      CorNode* nextP;
      for (CorNode* p = errP->value.head; p != NULL; p = nextP)
      {
        nextP = p->next;
        if (p->type != CorObject)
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

  forwardErrorAdd(errorsArrayP, regId, (upCode >= 400) ? upCode : 502, LD_ERROR_INTERNAL_ERROR, "Forward failed",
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

  //
  // DistOps dispatch. Skipped when ?local=true or no regCache. Unlike
  // the write ops, purge forwards the *same URL* to each matching CSR:
  // the receiver applies § 10.2.12 locally within its own registry scope.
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

    int total = exclN + redirN + inclN;
    LdDistOpBatchItem*   items   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchItem));
    memset(items, 0, total * sizeof(LdDistOpBatchItem));
    LdDistOpBatchResult* results = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchResult));
    int                  itemCount = 0;
    memset(results, 0, total * sizeof(LdDistOpBatchResult));

    for (int g = 0; g < 3; g++)
    {
      for (int i = 0; i < counts[g]; i++)
      {
        LdRegCacheItem* csr = groups[g][i];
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
            COR_T(LdTRegMatch, "%s: matched, but NOT purged: the registration does not match csf '%s'",
                  (csr->regId != NULL) ? csr->regId : "<no id>", corNgsild.csf);
            continue;
          }
        }

        if (!ldRegOpSupported(csr, corRest.serviceP->ldOp))
        {
          if (!opConflict[g]) continue;
          char detail[256];
          snprintf(detail, sizeof(detail),
                   "%s registration does not support purgeEntity", modeTag[g]);
          forwardErrorAdd(errorsArrayP, csr->regId, 409, LD_ERROR_CONFLICT, "Operation not supported by the registration", detail);
          continue;
        }

        items[itemCount].csr     = csr;
        items[itemCount].url     = forwardUrl(csr->endpoint);
        items[itemCount].body    = NULL;
        items[itemCount].bodyLen = 0;
        char shown[1024];
        COR_T(CtDistOpRequest, "forward: DELETE %s", corUriPasswordMask(items[itemCount].url, shown, sizeof(shown)));

        itemCount++;
      }
    }

    if (itemCount > 0)
    {
      ldDistOpSendMulti(items, itemCount, CorVerbDelete, ownAlias, results);

      for (int i = 0; i < itemCount; i++)
        forwardResultAdd(successArrayP, errorsArrayP, items[i].csr->regId, &results[i]);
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
