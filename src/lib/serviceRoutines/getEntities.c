//
// FILE            getEntities.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <errno.h>                                   // errno
#include <regex.h>                                   // regcomp, regexec
#include <stddef.h>                                  // NULL
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // free, strtoll
#include <string.h>                                  // strcmp, strlen, strcpy, memset

#include "corBase/corUriPasswordMask.h"              // corUriPasswordMask
#include "corBase/corStrAppendf.h"                       // corStrAppendf
#include "corLog/corLog.h"                           // COR_T
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/corJsonParse.h"                    // corJsonParse
#include "corTree/corTreeBuilder.h"                  // corTreeArray, corTreeObject, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeChildReplace.h"             // corTreeChildReplace
#include "corRest/CorRestState.h"                      // corRest
#include "corRest/corRestClient.h"                     // CorRestClientRequest, corRestClientSend
#include "corRest/corRestOutHeader.h"                  // corRestOutHeaderAdd
#include "corRest/corRestUrlValueEncode.h"             // corRestUrlValueEncode
#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdExpandTree.h"                 // corLdExpandTree
#include "corJsonld/corLdCompact.h"                    // corLdCompact
#include "corJsonld/corLdInit.h"                       // corLdCoreContext
#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldParamsValidate.h"               // ldParamsValidate
#include "corNgsild/ldOrderSort.h"                    // ldOrderSort
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsEntityKeyword
#include "corAlloc/corAllocStrdup.h"                // corAllocStrdup
#include "corAlloc/CorAlloc.h"                       // CorAlloc
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/ldExpiresAtPropagate.h"          // ldExpiresAtPropagate
#include "corRest/CorRestIn.h"                 // corAcceptParse, CorMimeType
#include "corNgsild/ldEntityMatch.h"                  // ldEntityMatchType, ldEntityMatchQ, ldEntityMatchScope, ldEntityMatchSelectors
#include "corNgsild/ldDistMerge.h"                    // ldDistMergeSourceInto
#include "corNgsild/ldQAttrs.h"                       // ldQAttrs
#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForQuery
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldTraceLevels.h"                  // LdTRegMatch
#include "corNgsild/ldDistOp.h"                       // ldDistOpCsrWouldLoop, ldDistOpForwardContext
#include "corNgsild/ldQRender.h"                      // ldQRender, ldCompactOrEncode
#include "corNgsild/LdEntityMap.h"                    // LdEntityMap, LdEntityMapStore
#include "corNgsild/ldEntityMap.h"                    // ldEntityMapCreate, ldEntityMapAddEntry, ldEntityMapToTree
#include "corNgsild/ldQParse.h"                       // ldQParse, ldQStripLinked
#include "corNgsild/LdTypeExpr.h"                     // ldTypeExprParse
#include "corNgsild/LdScopeExpr.h"                    // ldScopeExprParse, ldScopeExprParseStored
#include "corNgsild/LdGeoRel.h"                       // ldGeoRelParse
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*
#include "corHash/corHash.h"                          // CorHashTable, corHashTableCreate, corHashItemAdd, corHashItemLookup

#include "db/DbDriver.h"                             // db, DB_OK
#include "serviceRoutines/geopropertyAnyRefused.h"   // geopropertyAnyRefused, ldGeopropertyAny
#include "serviceRoutines/timepoint.h"               // timepointEntityQuery - the store's entities, or the history's at timeAt
#include "db/dbExpiredEntities.h"                 // dbExpiredEntityFilter
#include "db/Tenant.h"                               // Tenant

#include "linkedEntities/ldLinkedEntities.h"         // ldLinkedEntitiesExpandArrayFlat / Inline

#include "serviceRoutines/ldSnapshotRead.h"          // ldSnapshotItemFromHeader, snapshotGetEntities

#include "coraineTraceLevels.h"                     // CtDistOpRequest

#if COR_FEATURE_SERVICE_EXECUTION
#include "serviceExecution/seEntityServices.h"      // seEntityServicesAdd
#endif
#if COR_FEATURE_RESPONSE_BUDGET
#include "serviceRoutines/responseBudget.h"           // responseBudgetBytes, responseBudgetRefused, responseBudgetFetched, responseBudgetLinkHeader
#endif
#include "corNgsild/ldPagination.h"                  // ldPaginationSeekLinkHeader, ldPaginationTrim
#include "corNgsild/ldParams.h"                      // LD_PARAM_OFFSET
#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityArrayFilter, authEntityTreeAllowed, authEntityWanted, authEntityDeny
#endif
#include "serviceRoutines/entityMapBuild.h"          // entityMapHeader, entityMapFill
#include "serviceRoutines/getEntity.h"               // apiAttrToStorageWrap
#include "serviceRoutines/getEntities.h"             // Own interface, GET_ENTITIES_PARAM_PAGE



#if COR_FEATURE_AUTO_ENTITY_MAP
// -----------------------------------------------------------------------------
//
// autoEntityMaps - which queries get an automatic EntityMap (--autoEntityMaps, getEntities.h)
//
AutoEntityMaps autoEntityMaps = AutoEntityMapsDistributed;
#endif



//
// linkedFetcher - LdQEntityFetchFunc wrapper around linkedFetchOne
//
// linkedFetchOne tries local DB first, then walks the reg-cache for any
// CSR covering the entity id and forwards a GET via dist-op. The result
// is in storage shape, ready for the q-evaluator's reads.
//
static int linkedFetcher(const char* entityId, CorNode** entityPP, void* userData)
{
  // q-filter evaluation must follow the relationship to test the predicate,
  // so it uses the legacy fetch-by-id path (typedRemoteOnly=false); the
  // § 7.7.1 fan-out gate applies to ?join retrieval, not filter matching.
  return linkedFetchOne(entityId, NULL, false, entityPP, (Tenant*) userData);
}



//
// qHasLinked - true if a q-expression tree contains any LdQLinkedNode
//
static bool qHasLinked(LdQNode* nodeP)
{
  if (nodeP == NULL)
    return false;
  if (nodeP->type == LdQLinkedNode)
    return true;
  if (nodeP->type == LdQAndNode || nodeP->type == LdQOrNode)
  {
    for (int i = 0; i < nodeP->group.count; i++)
      if (qHasLinked(nodeP->group.childV[i]))
        return true;
  }
  return false;
}



//
// applyLinkedQPostFilter - prune arrayP entries whose q-expression has
// a LinkedNode that doesn't match (BSON layer can't evaluate it).
//
static void applyLinkedQPostFilter(CorNode* arrayP)
{
  if (arrayP == NULL || arrayP->type != CorArray)
    return;
  if (corNgsild.qExpr == NULL || !qHasLinked(corNgsild.qExpr))
    return;

  Tenant* tP = (Tenant*) corNgsild.tenantP;

  CorNode* entityP = arrayP->value.head;
  while (entityP != NULL)
  {
    CorNode* nextP = entityP->next;

    if (!ldEntityMatchQEx(entityP, corNgsild.qExpr, linkedFetcher, tP))
      corTreeChildRemove(arrayP, entityP);

    entityP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// applyResultFilters - apply type/q/scopeQ/geoQ on assembled entities
//
// Used by:
//   * split-mode post-aggregation (§ 10.4.3.4 — filters were stripped before
//     forwarding, must re-evaluate on the merged entity)
//   * entityMap-paginated path (§ 10.4.3.4 — the map fixes which sources hold
//     each entity, but the current request's filters still apply per the
//     conditions list at lines 5586-5599 of the spec)
//
// A POST Query's EntitySelectors (several) are matched here too: a source is asked for
// their types in OR, the set they narrow.
//
// q is evaluated with the linkedFetcher so § 7.2.3 sub-queries (q=rel{...})
// resolve their Relationship target correctly. Entities are in storage
// shape on entry (post-merge / post-apiAttrToStorageWrap).
//
static bool clientIdMatch(const char* id);



// -----------------------------------------------------------------------------
//
// selectorsMatch - does an entity (storage shape) match one of the request's EntitySelectors (a POST Query of
// several - corNgsild.selectorV)?
//
static bool selectorsMatch(CorNode* entityP)
{
  CorNode* idP = corTreeLookup(entityP, "id");

  if ((idP == NULL) || (idP->type != CorString))
    return false;

  return ldEntityMatchSelectors(idP->value.s, corTreeLookup(entityP, "type"), corNgsild.selectorV, corNgsild.selectorCount);
}



// resultFilterMatch - does one assembled entity pass the request's filters (applyResultFilters' test)
//
static bool resultFilterMatch(CorNode* entityP)
{
  bool keep = true;

  //
  // The client's ids and idPattern: a source asked for a part of its registration (an idPattern of
  // its own, see ForwardUnit) answers with what that part covers
  //
  if (((corNgsild.idV != NULL && corNgsild.idV[0] != NULL) || (corNgsild.idPattern != NULL && corNgsild.idPattern[0] != 0)))
  {
    CorNode* idP = corTreeLookup(entityP, "id");
    if ((idP == NULL) || (idP->type != CorString) || (clientIdMatch(idP->value.s) == false))
      keep = false;
  }

  if (keep && corNgsild.typeExpr != NULL)
  {
    CorNode* typeP = corTreeLookup(entityP, "type");
    if (!ldEntityMatchType(typeP, corNgsild.typeExpr))
      keep = false;
  }

  if (keep && (corNgsild.selectorCount > 0) && (selectorsMatch(entityP) == false))
    keep = false;

  if (keep && corNgsild.qExpr != NULL)
  {
    if (!ldEntityMatchQEx(entityP, corNgsild.qExpr, linkedFetcher, (Tenant*) corNgsild.tenantP))
      keep = false;
  }

  if (keep && corNgsild.scopeExpr != NULL)
  {
    CorNode* scopeP = corTreeLookup(entityP, "scope");
    if (!ldEntityMatchScope(scopeP, corNgsild.scopeExpr))
      keep = false;
  }

  if (keep && corNgsild.geoRel != NULL && db.geoMatchFunc != NULL)
  {
    if (!db.geoMatchFunc(entityP, corNgsild.geoRel, corNgsild.geometry,
                         corNgsild.coordinates,
                         corNgsild.geoproperty ? corNgsild.geoproperty : "location"))
      keep = false;
  }

  return keep;
}



// -----------------------------------------------------------------------------
//
// applyResultFilters - the entities of arrayP that do not pass the request's filters, out of it
//
static void applyResultFilters(CorNode* arrayP)
{
  if (arrayP == NULL || arrayP->type != CorArray)
    return;

  CorNode* entityP = arrayP->value.head;
  while (entityP != NULL)
  {
    CorNode* nextP = entityP->next;

    if (resultFilterMatch(entityP) == false)
      corTreeChildRemove(arrayP, entityP);

    entityP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// computeWantedAttrs - the set of attrs the broker needs back from each CSR
//
// Returns NULL when the user has no `pick` (they want every attribute the
// CSR has). Returns a NULL-terminated array of expanded attr IRIs otherwise:
//
//   user.pick                      ∪
//   q-referenced attrs             ∪   (so a local re-eval of q after merge stays sound)
//   geo property (if hasGeoQ)      ∪   (so a local re-eval of geoQ stays sound)
//   geometry property (if Accept   )   (so the geo+json renderer has the geometry)
//      application/geo+json
//   orderBy attrs                  ∪   (sort runs locally on the merged result, § 7.6 /
//                                       line 1651 — without these the merged entity
//                                       lacks the sort key and order is non-deterministic)
//
// Allocated in the request arena. Strings are borrowed where possible
// (pickV and ldQAttrs results are already in the arena), expanded on
// demand for the geo property short-name fallback.
//
static char** computeWantedAttrs(CorAlloc* kaP)
{
  // `attrs` (the deprecated selection+projection alias) narrows the
  // forward exactly like pick does — the per-source projection is safe
  // (selection re-runs post-assembly), and without it the forward asks
  // the source for everything.
  char** projV = (corNgsild.pickV != NULL) ? corNgsild.pickV : corNgsild.attrsV;

  if (projV == NULL)
    return NULL;

  // Worst-case capacity: projV count + q-attr count + 2 (geo + geometry) + orderBy count
  int pickN = 0;
  while (projV[pickN] != NULL)
    pickN++;

  char** qV   = ldQAttrs(corNgsild.qExpr, kaP);
  int    qN   = 0;
  if (qV != NULL)
    while (qV[qN] != NULL)
      qN++;

  bool hasGeoQ        = (corNgsild.georel != NULL);
  bool acceptGeoJson  = (corAcceptParse(corRest.in.accept) == CorMimeGeoJson);

  if ((hasGeoQ == true) && (ldGeopropertyAny(corNgsild.geoproperty) == true))
    return NULL;   // geoproperty=*: the GeoProperties are not known by name - every attribute, for the local re-check

  int cap = pickN + qN + 2 + corNgsild.orderByCount;
  char** wanted = (char**) corAlloc(kaP, (cap + 1) * sizeof(char*));
  int    n      = 0;

  // Helper: append if not already present (linear dedupe; n always small)
  #define WANT_ADD(x) do {                                                   \
    const char* _x = (x);                                                     \
    if (_x == NULL) break;                                                    \
    bool _dup = false;                                                        \
    for (int _i = 0; _i < n; _i++) if (strcmp(wanted[_i], _x) == 0) { _dup = true; break; } \
    if (!_dup) wanted[n++] = (char*) _x;                                      \
  } while (0)

  for (int i = 0; i < pickN; i++)
    WANT_ADD(projV[i]);

  for (int i = 0; i < qN; i++)
    WANT_ADD(qV[i]);

  if (hasGeoQ)
  {
    const char* gp = corNgsild.geoproperty
                     ? corNgsild.geoproperty
                     : corLdExpand(corNgsild.contextP, "location", kaP, NULL, NULL);
    WANT_ADD(gp);
  }

  if (acceptGeoJson)
  {
    // The GeoJSON "geometry" comes from the geometryProperty, defaulting to
    // "location" (§ 5.3.3.2) — same default as the geoQ branch above. Without
    // an explicit param this was previously skipped, so a geo+json query with
    // a `pick` that did not list location forwarded a pick lacking it: the
    // Context Source then omitted location and the rendered geometry was null.
    const char* gmName = (corNgsild.geometryProperty != NULL) ? corNgsild.geometryProperty : "location";
    char* gmp = corLdExpand(corNgsild.contextP, gmName, kaP, NULL, NULL);
    WANT_ADD(gmp);
  }

  // orderBy attrs: ldOrderSort runs locally on the merged result, so every
  // CSR must return the attr values that will be sorted on, otherwise the
  // merged entity has nothing to compare and the sort order silently
  // collapses (or worse, depends on which slice arrived first).
  for (int i = 0; i < corNgsild.orderByCount; i++)
    WANT_ADD(corNgsild.orderByV[i].attrName);

  #undef WANT_ADD

  wanted[n] = NULL;
  return wanted;
}



// -----------------------------------------------------------------------------
//
// buildPickParam - render a pick=A,B,C URL fragment from an IRI vector
//
// vec is NULL-terminated, IRIs preferred (compactable via core context get
// the short form, others stay as IRI). Returns "" if vec is NULL or empty.
// Allocates in kaP.
//
// Always appends id,type,scope so the upstream CSR returns those Entity
// members alongside the requested Attributes — § 7.3.2 pick strips
// non-listed members, including id+type, which would leave us unable to
// aggregate the response by entity id.
//
// compactForUrl - compact an expanded IRI via the given context and make
// the result safe to embed in a URL query-string value. If the alias is
// found in `ctx`, returns the short name as-is (short names are URL-
// safe). If not, it falls back to the expanded IRI and hands it to
// corRestUrlValueEncode - the library's encoder, the counterpart of the
// decoding corRest does on the way in. That fallback is where the '#' of a
// fragment-style core context IRI would otherwise reach the URL raw.
//
// `ctx` MUST NOT be NULL — callers ensure that (e.g. CSR's forwardCtxP
// is initialised to core at registration time).
//
const char* compactForUrl(CorLdContext* ctx, const char* iri, CorAlloc* kaP)
{
  if (iri == NULL || iri[0] == 0)
    return "";
  const char* shorter = corLdCompact(ctx, iri, &corRest.kalloc);
  if (shorter == NULL || shorter == iri)
    return corRestUrlValueEncode(iri, kaP);
  // Compaction returned a new pointer — assume it's a short alias from
  // the context and URL-safe.
  return shorter;
}


static const char* buildPickParam(char** vec, CorAlloc* kaP, CorLdContext* csrCtx)
{
  if (vec == NULL || vec[0] == NULL)
    return "";

  if (csrCtx == NULL) csrCtx = corLdCoreContext();

  int totalLen = 0;
  for (int i = 0; vec[i] != NULL; i++)
  {
    const char* c = compactForUrl(csrCtx, vec[i], kaP);
    totalLen += strlen(c) + 1;
  }
  totalLen += sizeof("id,type,scope,");  // upper bound on the appended suffix

  char* buf = (char*) corAlloc(kaP, 6 + totalLen + 1);
  strcpy(buf, "&pick=");
  int pos = 6;
  for (int i = 0; vec[i] != NULL; i++)
  {
    if (pos > 6) buf[pos++] = ',';
    const char* n = compactForUrl(csrCtx, vec[i], kaP);
    strcpy(buf + pos, n);
    pos += strlen(n);
  }
  if (pos > 6) buf[pos++] = ',';
  memcpy(buf + pos, "id,type,scope", sizeof("id,type,scope"));  // includes NUL
  pos += sizeof("id,type,scope") - 1;
  return buf;
}



// -----------------------------------------------------------------------------
//
// intersectAndPick - intersect `wanted` with reg's exports, render pick param
//
// exportV    : NULL-terminated array of expanded IRIs that the source
//              "exports". NULL means the source exports everything (no
//              restriction).
// wanted     : NULL = user wants every attr the source has, char** = the
//              IRI set the broker needs back
// kaP        : output allocator
// outSkipP   : *outSkipP set to true if user.pick was set AND the
//              intersection is empty (caller must skip this CSR)
//
// Returns the rendered "&pick=A,B,C" fragment, "" when no pick should
// be sent (source exports everything AND user wants everything).
//
static const char* intersectAndPick(char** exportV, char** wanted, CorAlloc* kaP, bool* outSkipP, CorLdContext* csrCtx)
{
  *outSkipP = false;

  bool regRestricts = (exportV != NULL);

  if (wanted == NULL)
  {
    // User wants everything.
    if (!regRestricts)
      return "";  // exports everything → no pick

    // Reg restricts → forward exports as pick (avoids overquery on attrs the reg won't deliver)
    return buildPickParam(exportV, kaP, csrCtx);
  }

  // User has pick: intersect(wanted, exports).
  if (!regRestricts)
    return buildPickParam(wanted, kaP, csrCtx);  // exports all → forward wanted as-is

  int wantedN = 0;
  while (wanted[wantedN] != NULL)
    wantedN++;

  char** narrowed = (char**) corAlloc(kaP, (wantedN + 1) * sizeof(char*));
  int    nN       = 0;

  for (int w = 0; w < wantedN; w++)
  {
    bool found = false;

    for (int a = 0; exportV[a] != NULL; a++)
      if (strcmp(wanted[w], exportV[a]) == 0) { found = true; break; }

    if (found)
      narrowed[nN++] = wanted[w];
  }
  narrowed[nN] = NULL;

  if (nN == 0)
  {
    // Nothing the user wants is exported by this source — skip.
    *outSkipP = true;
    return "";
  }

  return buildPickParam(narrowed, kaP, csrCtx);
}



// -----------------------------------------------------------------------------
//
// srcMapAdd - record that `source` contributes to `entityId`
//
// The srcMap is a CorObject keyed by entityId whose value is a CorArray of
// source strings ("@none" for local, CSR's regId otherwise). Duplicates
// are suppressed — the same source contributing the same entity twice is
// collapsed into one list entry.
//
// Pass srcMap=NULL to skip (tracking is only needed when an EntityMap is
// being built, so the common query path pays zero cost).
//
static void srcMapAdd(CorNode* srcMap, const char* entityId, const char* source)
{
  if (srcMap == NULL || entityId == NULL || source == NULL)
    return;

  CorNode* arrP = corTreeLookup(srcMap, entityId);
  if (arrP == NULL)
  {
    arrP = corTreeArray(corRest.kallocP, entityId);
    corTreeChildAdd(srcMap, arrP);
  }

  for (CorNode* s = arrP->value.head; s != NULL; s = s->next)
  {
    if (s->type == CorString && strcmp(s->value.s, source) == 0)
      return;
  }

  corTreeChildAdd(arrP, corTreeString(corRest.kallocP, NULL, source));
}



// -----------------------------------------------------------------------------
//
// srcMapStampLocalFrom - add "@none" for every entity currently in arrayP
//
// Called after the local DB query (initial or split-mode re-query) so the
// srcMap reflects the current set of locally-held entity IDs.
//
static void srcMapStampLocalFrom(CorNode* srcMap, CorNode* arrayP)
{
  if (srcMap == NULL || arrayP == NULL || arrayP->type != CorArray)
    return;

  for (CorNode* ep = arrayP->value.head; ep != NULL; ep = ep->next)
  {
    CorNode* idP = corTreeLookup(ep, "id");
    if (idP != NULL && idP->type == CorString)
      srcMapAdd(srcMap, idP->value.s, "@none");
  }
}



// -----------------------------------------------------------------------------
//
// retrieveEntityFromCSR - GET /entities/{id} from a specific CSR.
//
// Used by entity-map pagination: the map records the source per entity,
// and the client's paged follow-up retrieves each entity from its
// recorded source (not via reg-cache matching, which could return a
// different set if registrations have changed since the map was built).
//
// Returns the expanded, storage-format entity tree on success, NULL on
// any failure (network error, non-2xx status, parse error).
//
static CorNode* retrieveEntityFromCSR(LdRegCacheItem* csr,
                                      const char*     entityId,
                                      const char*     ownAlias,
                                      const char*     remoteMapId)
{
  if (csr == NULL || csr->endpoint == NULL)
    return NULL;

  const char* base = csr->endpoint;
  const char* path = "/ngsi-ld/v1/entities/";
  const char* qs   = "?sysAttrs=true";
  int baseLen = strlen(base);
  int pathLen = strlen(path);
  int idLen   = strlen(entityId);
  int qsLen   = strlen(qs);
  char* url   = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + qsLen + 1);

  strcpy(url, base);
  strcpy(url + baseLen, path);
  strcpy(url + baseLen + pathLen, entityId);
  strcpy(url + baseLen + pathLen + idLen, qs);

  char*       respBody    = NULL;
  int         respBodyLen = 0;
  const char* errDetail   = NULL;

  // § 14.5.4: when paginating from a local EntityMap that has a
  // linkedMaps entry for this CSR, forward the corresponding remote map
  // URI as NGSILD-EntityMap so the CP serves from its frozen snapshot.
  CorRestKeyValue extraH;
  int            extraN = 0;
  char           mapHdr[160];
  if (remoteMapId != NULL && remoteMapId[0] != 0)
  {
    snprintf(mapHdr, sizeof(mapHdr), "/ngsi-ld/v1/entityMaps/%s", remoteMapId);
    extraH.key   = (char*) "NGSILD-EntityMap";
    extraH.value = mapHdr;
    extraN = 1;
  }

  char shown[1024];
  COR_T(CtDistOpRequest, "forward: GET %s", corUriPasswordMask(url, shown, sizeof(shown)));

  int status = ldDistOpSendReceiveEx(csr, CorVerbGet, url, NULL, 0, ownAlias,
                                      (extraN > 0) ? &extraH : NULL, extraN,
                                      &errDetail, &respBody, &respBodyLen);
  if (status < 200 || status >= 300 || respBody == NULL || respBodyLen == 0)
    return NULL;

  CorNode* treeP = corJsonParse(corRest.corJsonP, respBody);
  if (treeP == NULL)
    return NULL;

  corLdExpandTree(treeP, corNgsild.contextP, &corRest.kalloc);
  ldStripAtContext(treeP);
  apiAttrToStorageWrap(treeP, corRest.kallocP);

  // § 8.5.2 — entity-level expiresAt cascades to each Attribute, with
  // attr-level values further in the future shortened to entity-level.
  ldExpiresAtPropagate(treeP, corRest.kallocP);
  return treeP;
}






// -----------------------------------------------------------------------------
//
// clientIdMatch - does an entity id pass the client's id list and idPattern?
//
static bool clientIdMatch(const char* id)
{
  if (corNgsild.idV != NULL && corNgsild.idV[0] != NULL)
  {
    bool found = false;
    for (int i = 0; corNgsild.idV[i] != NULL; i++)
      if (strcmp(corNgsild.idV[i], id) == 0) { found = true; break; }
    if (found == false)
      return false;
  }

  if (corNgsild.idPattern != NULL && corNgsild.idPattern[0] != 0)
  {
    regex_t re;
    if (regcomp(&re, corNgsild.idPattern, REG_EXTENDED | REG_NOSUB) != 0)
      return false;
    bool match = (regexec(&re, id, 0, NULL, 0) == 0);
    regfree(&re);
    if (match == false)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// queriedType - is the type one of the query's (or does the query name none)?
//
static bool queriedType(const char* type)
{
  if (corNgsild.typeV == NULL || corNgsild.typeV[0] == NULL)
    return true;

  for (int t = 0; corNgsild.typeV[t] != NULL; t++)
    if (strcmp(corNgsild.typeV[t], type) == 0)
      return true;

  return false;
}



// -----------------------------------------------------------------------------
//
// idParamBuild - "&<name>=v1,v2,..." (URL-encoded values) - NULL: out of memory
//
static const char* idParamBuild(const char* name, const char** valueV, int valueN, CorAlloc* kaP)
{
  int          nameLen = strlen(name);
  int          need    = nameLen + 3;
  const char** encV    = (const char**) corAlloc(kaP, valueN * sizeof(char*));

  if (encV == NULL)
    return NULL;

  for (int i = 0; i < valueN; i++)
  {
    encV[i] = corRestUrlValueEncode(valueV[i], kaP);
    if (encV[i] == NULL)
      return NULL;
    need += strlen(encV[i]) + 1;
  }

  char* buf = (char*) corAlloc(kaP, need);
  if (buf == NULL)
    return NULL;

  int pos = 0;
  buf[pos++] = '&';
  strcpy(&buf[pos], name);
  pos += nameLen;
  buf[pos++] = '=';
  buf[pos]   = 0;

  for (int i = 0; i < valueN; i++)
  {
    if (i > 0)
      buf[pos++] = ',';
    strcpy(&buf[pos], encV[i]);
    pos += strlen(encV[i]);
  }

  return buf;
}



// -----------------------------------------------------------------------------
//
// csrForwardUnits - the forwards a registration gets for this query (see ForwardUnit)
//
ForwardUnit* csrForwardUnits(LdRegCacheItem* csr, int* unitNP, CorAlloc* kaP)
{
  int unitCap = 4;
  for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
  {
    unitCap += 1;
    for (LdRegEntityInfo* eiP = riP->entityInfoV; eiP != NULL; eiP = eiP->next)
      unitCap += 1;
  }

  ForwardUnit* unitV = (ForwardUnit*) corAlloc(kaP, unitCap * sizeof(ForwardUnit));
  int          unitN = 0;
  bool         clientIdsGiven = (corNgsild.idV != NULL && corNgsild.idV[0] != NULL);

  for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
  {
    if (riP->entityInfoV == NULL)
    {
      unitV[unitN++] = (ForwardUnit) { corNgsild.typeV, true, "", NULL, 0, riP->attributeNamesV };
      continue;
    }

    int eiN = 0;
    for (LdRegEntityInfo* eiP = riP->entityInfoV; eiP != NULL; eiP = eiP->next)
      eiN++;

    char**       typeOnlyV = (char**) corAlloc(kaP, (eiN + 1) * sizeof(char*));
    int          typeOnlyN = 0;
    const char** pinTypeV  = (const char**) corAlloc(kaP, eiN * sizeof(char*));   // per pinned entry: its type
    const char** pinIdV    = (const char**) corAlloc(kaP, eiN * sizeof(char*));   //                   its id
    int          pinN      = 0;

    for (LdRegEntityInfo* eiP = riP->entityInfoV; eiP != NULL; eiP = eiP->next)
    {
      if ((eiP->type != NULL) && (queriedType(eiP->type) == false))
        continue;

      if (eiP->id != NULL)
      {
        if (clientIdMatch(eiP->id) == false)
          continue;
        pinTypeV[pinN] = eiP->type;
        pinIdV[pinN]   = eiP->id;
        pinN++;
      }
      else if (eiP->idPatternList != NULL)
      {
        char** typeV = NULL;
        if (eiP->type != NULL)
        {
          typeV    = (char**) corAlloc(kaP, 2 * sizeof(char*));
          typeV[0] = eiP->type;
          typeV[1] = NULL;
        }

        for (LdRegIdPattern* patP = eiP->idPatternList; patP != NULL; patP = patP->next)
        {
          const char*  idParam;
          const char** idV = NULL;
          int          idN = 0;
          if (clientIdsGiven)
          {
            idV = (const char**) corAlloc(kaP, 1 * sizeof(char*));
            for (int i = 0; corNgsild.idV[i] != NULL; i++)
            {
              if ((regexec(&patP->regex, corNgsild.idV[i], 0, NULL, 0) == 0) && clientIdMatch(corNgsild.idV[i]))
              {
                const char** nV = (const char**) corAlloc(kaP, (idN + 1) * sizeof(char*));
                if (idN > 0) memcpy(nV, idV, idN * sizeof(char*));
                idV = nV;
                idV[idN++] = corNgsild.idV[i];
              }
            }
            if (idN == 0)
              continue;
            idParam = idParamBuild("id", idV, idN, kaP);
          }
          else
            idParam = idParamBuild("idPattern", &patP->source, 1, kaP);

          if (idParam == NULL)       // out of memory: not forwarded at all, rather than for more than the part covers
          {
            *unitNP = 0;
            return NULL;
          }

          if (unitN >= unitCap)
          {
            ForwardUnit* nV = (ForwardUnit*) corAlloc(kaP, 2 * unitCap * sizeof(ForwardUnit));
            memcpy(nV, unitV, unitN * sizeof(ForwardUnit));
            unitV   = nV;
            unitCap = 2 * unitCap;
          }
          unitV[unitN++] = (ForwardUnit) { typeV, false, idParam, idV, idN, riP->attributeNamesV };
        }
      }
      else if (eiP->type != NULL)
      {
        bool dup = false;
        for (int t = 0; t < typeOnlyN; t++)
          if (strcmp(typeOnlyV[t], eiP->type) == 0) { dup = true; break; }
        if (dup == false)
          typeOnlyV[typeOnlyN++] = eiP->type;
      }
    }

    if (typeOnlyN > 0)
    {
      typeOnlyV[typeOnlyN] = NULL;
      if (unitN >= unitCap)
      {
        ForwardUnit* nV = (ForwardUnit*) corAlloc(kaP, 2 * unitCap * sizeof(ForwardUnit));
        memcpy(nV, unitV, unitN * sizeof(ForwardUnit));
        unitV   = nV;
        unitCap = 2 * unitCap;
      }
      unitV[unitN++] = (ForwardUnit) { typeOnlyV, true, "", NULL, 0, riP->attributeNamesV };
    }

    // the pinned ids, one forward per type
    bool* doneV = (bool*) corAlloc(kaP, (pinN + 1) * sizeof(bool));
    memset(doneV, 0, (pinN + 1) * sizeof(bool));
    for (int p = 0; p < pinN; p++)
    {
      if (doneV[p]) continue;

      const char** idV = (const char**) corAlloc(kaP, pinN * sizeof(char*));
      int          idN = 0;
      for (int q = p; q < pinN; q++)
      {
        bool sameType = ((pinTypeV[p] == NULL) && (pinTypeV[q] == NULL)) ||
                        ((pinTypeV[p] != NULL) && (pinTypeV[q] != NULL) && (strcmp(pinTypeV[p], pinTypeV[q]) == 0));
        if ((doneV[q] == false) && sameType)
        {
          idV[idN++] = pinIdV[q];
          doneV[q]   = true;
        }
      }

      char** typeV = NULL;
      if (pinTypeV[p] != NULL)
      {
        typeV    = (char**) corAlloc(kaP, 2 * sizeof(char*));
        typeV[0] = (char*) pinTypeV[p];
        typeV[1] = NULL;
      }

      if (unitN >= unitCap)
      {
        ForwardUnit* nV = (ForwardUnit*) corAlloc(kaP, 2 * unitCap * sizeof(ForwardUnit));
        memcpy(nV, unitV, unitN * sizeof(ForwardUnit));
        unitV   = nV;
        unitCap = 2 * unitCap;
      }
      const char* idParam = idParamBuild("id", idV, idN, kaP);
      if (idParam == NULL)           // out of memory: not forwarded at all, rather than for more than the part covers
      {
        *unitNP = 0;
        return NULL;
      }
      unitV[unitN++] = (ForwardUnit) { typeV, false, idParam, idV, idN, riP->attributeNamesV };
    }
  }

  *unitNP = unitN;
  return unitV;
}



// -----------------------------------------------------------------------------
//
// buildQueryBodyFromQs - translate a forward query string into a § 5.2.6.5.1
//                        Query body (the queryBatch form of the same ask)
//
// The query string is already CSR-compacted (type/pick values rendered via
// the CSR's @context), so the body inherits correct short names. Handles
// the components the GET form emits: type, id, idPattern, q, pick (minus
// the id/type/scope keywords pick carries for projection-survival — the
// Query.attrs member never strips entity members).
//
static const char* buildQueryBodyFromQs(const char* qs, CorAlloc* kaP)
{
  CorAlloc* allocP = corRest.kallocP;
  CorNode* bodyP = corTreeObject(allocP, NULL);
  corTreeChildAdd(bodyP, corTreeString(allocP, "type", "Query"));

  char* types     = NULL;
  char* ids       = NULL;
  char* idPattern = NULL;
  char* q         = NULL;
  char* pick      = NULL;

  char* dup = corAllocStrdup(kaP, qs);
  char* sp  = NULL;
  for (char* tok = strtok_r(dup, "&", &sp); tok != NULL; tok = strtok_r(NULL, "&", &sp))
  {
    char* eq = strchr(tok, '=');
    if (eq == NULL) continue;
    *eq = 0;
    char* val = eq + 1;

    //
    // DECODED again on the way into the body. `qs` is a URL query string and
    // its values are percent-encoded; a § 5.2.6.5.1 Query is JSON, where they must
    // not be - a `q` of `name=="a%26b"` in the body would be a filter looking
    // for the literal characters '%', '2', '6'.
    //
    // The split on '&' above is why the encoding has to happen first and be
    // undone here rather than never happening at all: with a raw value, an '&'
    // inside q ends the token and the rest of the filter is lost.
    //
    corRestUrlValueDecode(val);

    if      (strcmp(tok, "type")      == 0) types     = val;
    else if (strcmp(tok, "id")        == 0) ids       = val;
    else if (strcmp(tok, "idPattern") == 0) idPattern = val;
    else if (strcmp(tok, "q")         == 0) q         = val;
    else if (strcmp(tok, "pick")      == 0) pick      = val;
  }

  // entities[] — one selector per type (carrying id/idPattern when given).
  // With ids but no type, one selector per id.
  CorNode* entitiesP = corTreeArray(allocP, "entities");
  if (types != NULL)
  {
    char* tsp = NULL;
    for (char* t = strtok_r(types, ",", &tsp); t != NULL; t = strtok_r(NULL, ",", &tsp))
    {
      CorNode* selP = corTreeObject(allocP, NULL);
      corTreeChildAdd(selP, corTreeString(allocP, "type", t));
      if (ids != NULL)       corTreeChildAdd(selP, corTreeString(allocP, "id", ids));  // CSV is legal in the selector? No — id is a single URI; multiple ids → idPattern... keep first
      if (idPattern != NULL) corTreeChildAdd(selP, corTreeString(allocP, "idPattern", idPattern));
      corTreeChildAdd(entitiesP, selP);
    }
  }
  else if (ids != NULL)
  {
    char* isp = NULL;
    for (char* iv = strtok_r(ids, ",", &isp); iv != NULL; iv = strtok_r(NULL, ",", &isp))
    {
      CorNode* selP = corTreeObject(allocP, NULL);
      corTreeChildAdd(selP, corTreeString(allocP, "id", iv));
      corTreeChildAdd(entitiesP, selP);
    }
  }
  if (entitiesP->value.head != NULL)
    corTreeChildAdd(bodyP, entitiesP);

  if (q != NULL)
    corTreeChildAdd(bodyP, corTreeString(allocP, "q", q));

  if (pick != NULL)
  {
    CorNode* attrsP = corTreeArray(allocP, "attrs");
    char*   psp    = NULL;
    for (char* a = strtok_r(pick, ",", &psp); a != NULL; a = strtok_r(NULL, ",", &psp))
    {
      if (strcmp(a, "id") == 0 || strcmp(a, "type") == 0 || strcmp(a, "scope") == 0)
        continue;
      corTreeChildAdd(attrsP, corTreeString(allocP, NULL, a));
    }
    if (attrsP->value.head != NULL)
      corTreeChildAdd(bodyP, attrsP);
  }

  int   sz  = corJsonFastRenderSize(bodyP) + 1;
  char* buf = (char*) corAlloc(kaP, sz);
  corJsonFastRender(bodyP, buf);
  return buf;
}



// -----------------------------------------------------------------------------
//
// buildQueryString - build the forwarded query string for broker-to-broker comm
//
// Reconstructs from raw URL params but strips options (keyValues/concise/
// simplified) and format — broker-to-broker always uses normalized format.
// Also strips local, entityMap, orderBy, collation, pick, omit (local concerns
// or per-CSR computed via intersectAndPick).
//
// JSON-LD alias-bearing params (type, attrs, q, geoproperty,
// geometryProperty) bypass the raw uriParamV passthrough: their raw values
// are CLIENT-context shorts, but the receiver parses with the @context the
// forward carries — so we emit the expanded IRI compacted via the forward
// context (compactForUrl; ldQRender for q's embedded attribute terms), the
// same algorithm buildSplitForwardQueryString uses.
//
static const char* buildQueryString(CorLdContext* csrCtx, char** typeV, bool clientIds)
{
  if (csrCtx == NULL) csrCtx = corLdCoreContext();

  // q — its attribute terms are aliases too; re-render the parsed
  // expression via the forward context (uncompactable IRIs %-encoded).
  //
  // attrs (deprecated) is NEVER forwarded — its projection half already
  // rides the per-CSR pick (computeWantedAttrs); its selection half
  // ("at least one of the listed attributes exists") becomes attr-EXISTS
  // terms OR-ed together and AND-ed onto the initial q:
  //     q=(<initial q>);(a|b|c)     — or just q=a|b|c without a q.
  //
  char* qRendered = (corNgsild.qExpr != NULL) ? ldQRender(corNgsild.qExpr, csrCtx, &corRest.kalloc, false) : NULL;
  if (qRendered != NULL && qRendered[0] == 0) qRendered = NULL;

  char* attrsExists = NULL;
  if (corNgsild.attrsV != NULL && corNgsild.attrsV[0] != NULL)
  {
    int cap = 2;
    for (int i = 0; corNgsild.attrsV[i] != NULL; i++)
      cap += strlen(corNgsild.attrsV[i]) * 3 + 1;
    attrsExists = (char*) corAlloc(&corRest.kalloc, cap);
    int apos = 0;
    for (int i = 0; corNgsild.attrsV[i] != NULL; i++)
    {
      if (i > 0) attrsExists[apos++] = '|';
      const char* v = ldCompactOrEncode(corNgsild.attrsV[i], csrCtx, &corRest.kalloc, false);
      strcpy(attrsExists + apos, v);
      apos += strlen(v);
    }
    attrsExists[apos] = 0;
  }

  //
  // Size the buffer from what actually goes in it, rather than hoping 4096 is
  // enough. A percent-encoded byte becomes three, the re-rendered q can be far
  // longer than the client's (short aliases come back as full IRIs through the
  // forward context), and nothing below bounds-checks as it writes.
  //
  int need = 256;                                    // the fixed literals below

  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* v = corRest.in.uriParamV[i].value;
    need += strlen(corRest.in.uriParamV[i].key) + 2 + ((v != NULL) ? 3 * strlen(v) : 0);
  }

  if (typeV != NULL)
    for (int i = 0; typeV[i] != NULL; i++)
      need += 3 * strlen(typeV[i]) + 1;

  if (qRendered                  != NULL)  need += 3 * strlen(qRendered) + 8;
  if (attrsExists                != NULL)  need += 3 * strlen(attrsExists) + 8;
  if (corNgsild.geoproperty      != NULL)  need += 3 * strlen(corNgsild.geoproperty) + 16;
  if (corNgsild.geometryProperty != NULL)  need += 3 * strlen(corNgsild.geometryProperty) + 20;

  char* qs = (char*) corAlloc(&corRest.kalloc, need);
  int   pos = 0;

  // type — alias-bearing → emit from typeV via CSR ctx
  if (typeV != NULL && typeV[0] != NULL)
  {
    strcpy(qs + pos, "type="); pos += 5;
    for (int i = 0; typeV[i] != NULL; i++)
    {
      if (i > 0) qs[pos++] = ',';
      const char* v = compactForUrl(csrCtx, typeV[i], &corRest.kalloc);
      int vLen = strlen(v);
      strcpy(qs + pos, v); pos += vLen;
    }
  }

  if (qRendered != NULL || attrsExists != NULL)
  {
    if (pos > 0) qs[pos++] = '&';
    strcpy(qs + pos, "q="); pos += 2;
    //
    // Encoded, like every other value — ldQRender emits the q language, and a
    // string operand in it can hold anything: `q=name=="a&b"` truncates the
    // filter at the '&' if it goes out raw. The encoder leaves the language's
    // own '=', '"', ';', '|', '(' and ')' alone, so the forwarded q still reads
    // like the one a client sends.
    //
    const char* qEnc = (qRendered   != NULL) ? corRestUrlValueEncode(qRendered,   &corRest.kalloc) : NULL;
    const char* aEnc = (attrsExists != NULL) ? corRestUrlValueEncode(attrsExists, &corRest.kalloc) : NULL;

    if (qEnc != NULL && aEnc != NULL)
      pos += sprintf(qs + pos, "(%s);(%s)", qEnc, aEnc);
    else if (qEnc != NULL)
      pos += sprintf(qs + pos, "%s", qEnc);
    else
      pos += sprintf(qs + pos, "%s", aEnc);
  }

  // geoproperty — alias-bearing (corNgsild.geoproperty is already expanded)
  if (corNgsild.geoproperty != NULL && corNgsild.geoproperty[0] != 0)
  {
    if (pos > 0) qs[pos++] = '&';
    strcpy(qs + pos, "geoproperty="); pos += 12;
    const char* v = compactForUrl(csrCtx, corNgsild.geoproperty, &corRest.kalloc);
    int vLen = strlen(v);
    strcpy(qs + pos, v); pos += vLen;
  }

  // All other URL params: forward raw (id, idPattern, scope, scopeQ,
  // georel, geometry, coordinates, timerel, timeAt, lang, csf, …).
  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* key = corRest.in.uriParamV[i].key;

    // Skip params that are local-only, output-format, per-CSR computed, or
    // handled above with alias-aware emission.
    if (strcmp(key, "options")          == 0) continue;
    if (strcmp(key, "sysAttrs")         == 0) continue;  // re-emitted below from the parsed flag
    if (strcmp(key, "format")           == 0) continue;
    if (strcmp(key, "local")            == 0) continue;
    if (strcmp(key, "orderBy")          == 0) continue;
    if (strcmp(key, "collation")        == 0) continue;
    if (strcmp(key, "entityMap")        == 0) continue;

    //
    // A source asked for its EntityMap (/entityMaps) is asked for the whole matching set: a map is
    // never a page. Its own limit / offset applied there froze a page of the source's matches.
    //
    if ((corNgsild.entityMapCreate == true) &&
        ((strcmp(key, "limit") == 0) || (strcmp(key, "offset") == 0) || (strcmp(key, "count") == 0)))
      continue;
    if (strcmp(key, "pick")             == 0) continue;
    if (strcmp(key, "omit")             == 0) continue;
    if (strcmp(key, "type")             == 0) continue;  // handled above
    if ((clientIds == false) && ((strcmp(key, "id") == 0) || (strcmp(key, "idPattern") == 0))) continue;  // the registration part's own
    if (strcmp(key, "attrs")            == 0) continue;  // deprecated — replaced by pick + q above
    if (strcmp(key, "q")                == 0) continue;  // handled above (ldQRender)
    if (strcmp(key, "geoproperty")      == 0) continue;  // handled above
    if (strcmp(key, "geometryProperty") == 0) continue;  // handled below

    //
    // The value arrived percent-DECODED (corRest decodes on the way in), so it
    // has to be encoded again on the way out. Emitted raw, a '&' in the value
    // starts a new parameter, a space ends the request line, and a '+' is read
    // as a space by the receiver — that last one answers 200 with the wrong
    // entity rather than failing.
    //
    const char* value = corRestUrlValueEncode(corRest.in.uriParamV[i].value, &corRest.kalloc);

    if (pos > 0) qs[pos++] = '&';
    int kLen = strlen(key);
    int vLen = strlen(value);
    strcpy(qs + pos, key); pos += kLen;
    qs[pos++] = '=';
    strcpy(qs + pos, value); pos += vLen;
  }

  //
  // sysAttrs. This is the NON-split forward, where nothing is assembled from
  // several versions and § 8.5.3 never runs - so the sources are asked for
  // System Attributes only when the CLIENT wants them in the response.
  //
  // Emitted from the parsed flag rather than passed through raw, because the
  // client has two spellings for it (`sysAttrs=true` and `options=sysAttrs`)
  // and `options` is not forwarded - so the raw route honoured one spelling
  // and silently dropped the other.
  //
  if (corNgsild.sysAttrs)
  {
    if (pos > 0) qs[pos++] = '&';
    strcpy(qs + pos, "sysAttrs=true"); pos += 13;
  }

  // geometryProperty — alias-bearing but stored raw (client short). Expand
  // via the request's context, then compact via the CSR's.
  if (corNgsild.geometryProperty != NULL && corNgsild.geometryProperty[0] != 0)
  {
    if (pos > 0) qs[pos++] = '&';
    strcpy(qs + pos, "geometryProperty="); pos += 17;
    char* expanded = corLdExpand(corNgsild.contextP, corNgsild.geometryProperty, &corRest.kalloc, NULL, NULL);
    const char* v  = compactForUrl(csrCtx, expanded, &corRest.kalloc);
    int vLen = strlen(v);
    strcpy(qs + pos, v); pos += vLen;
  }

  qs[pos] = 0;
  return qs;
}



// -----------------------------------------------------------------------------
//
// buildSplitForwardQueryString - URL params for the split-mode forward.
//
// Emits only the filters that are guaranteed safe to forward when the
// receiver may hold partial entities: id, idPattern, type. q/geoQ/scopeQ
// are NOT forwarded — they may reference sharded attributes the receiver
// can't fully evaluate. No local=true: snapshot federation should be
// transitive (loop detection in § 9.7 keeps it bounded).
//
// Last-resort fallback: when the request carries none of id/idPattern/
// type, we have to send local=true to satisfy the receiver's too-wide-
// query check (this disables transitive fanout for that hop only).
//
static const char* buildSplitForwardQueryString(CorLdContext* csrCtx, char** typeV, bool clientIds)
{
  //
  // Sized from the inputs: a percent-encoded byte becomes three, an id is an
  // unbounded URI and an idPattern an unbounded regex, and nothing below
  // bounds-checks as it writes.
  //
  int need = 128;

  if (typeV != NULL)
    for (int i = 0; typeV[i] != NULL; i++)
      need += 3 * strlen(typeV[i]) + 1;

  if (corNgsild.id        != NULL)  need += 3 * strlen(corNgsild.id) + 4;
  if (corNgsild.idPattern != NULL)  need += 3 * strlen(corNgsild.idPattern) + 11;

  char* qs = (char*) corAlloc(&corRest.kalloc, need);
  int   pos = 0;

  if (csrCtx == NULL) csrCtx = corLdCoreContext();

  // First pass: prefer broker state (corNgsild.{typeV,id,idPattern}) which
  // is the parsed, JSON-LD-expanded form. compactForUrl renders each
  // value via the CSR's @context, falling back to a URL-encoded
  // expanded IRI when the CSR has no alias for the term.
  //
  // Why not the raw `corRest.in.uriParamV[]` like buildQueryString does?
  // Because raw URL params are short names from the CLIENT's @context.
  // A short name has no inherent meaning — it's an alias key into a
  // context. The client's `type=Vehicle` is the short for IRI X in the
  // client's context; the CSR's context might alias X as `Auto`, and
  // the *broker's job* on the forward is to emit whatever short the
  // CSR will recognise. Going via the canonical IRI (which broker state
  // already holds expanded) is the only way to produce CSR-correct
  // shorts. POST queryBatch routes its selectors through corNgsild
  // (ldQueryBodyToParams) but never into uriParamV; this path covers
  // both GET and POST uniformly.
  if (typeV != NULL && typeV[0] != NULL)
  {
    strcpy(qs + pos, "type="); pos += 5;
    for (int i = 0; typeV[i] != NULL; i++)
    {
      if (i > 0) qs[pos++] = ',';
      const char* v = compactForUrl(csrCtx, typeV[i], &corRest.kalloc);
      int vLen = strlen(v);
      strcpy(qs + pos, v); pos += vLen;
    }
  }

  if (clientIds && corNgsild.id != NULL && corNgsild.id[0] != 0)
  {
    if (pos > 0) qs[pos++] = '&';
    strcpy(qs + pos, "id="); pos += 3;
    // id is a URI (not a JSON-LD alias) — compaction doesn't apply.
    // URL-encode only the chars that would break the query string.
    const char* v = corRestUrlValueEncode(corNgsild.id, &corRest.kalloc);
    int vLen = strlen(v);
    strcpy(qs + pos, v); pos += vLen;
  }

  if (clientIds && corNgsild.idPattern != NULL && corNgsild.idPattern[0] != 0)
  {
    if (pos > 0) qs[pos++] = '&';
    strcpy(qs + pos, "idPattern="); pos += 10;
    const char* v = corRestUrlValueEncode(corNgsild.idPattern, &corRest.kalloc);
    int vLen = strlen(v);
    strcpy(qs + pos, v); pos += vLen;
  }

  if (pos == 0)
  {
    const char* fallback = "local=true";
    int fLen = strlen(fallback);
    memcpy(qs, fallback, fLen);
    pos = fLen;
  }

  //
  // sysAttrs=true is what makes § 8.5.3 rule 3 work at all.
  //
  // When the same (attrName, datasetId) arrives from several sources and NO
  // candidate carries observedAt, the tiebreaker is the newest modifiedAt.
  // modifiedAt is a System Attribute: a source only emits it when asked. The
  // forward used to omit the flag, so every forwarded instance arrived with
  // modifiedAt absent - read as 0 by ldDistInstanceShouldReplace, which then
  // kept whichever instance happened to be merged first. Rule 3 was silently
  // inoperative on this path, and it is the ONLY rule for the (common) case
  // of attributes without observedAt.
  //
  // The retrieve-one path has always sent it (getEntity.c). The flag does not
  // leak into the response: createdAt/modifiedAt are stripped at render time
  // unless the CLIENT asked for sysAttrs.
  //
  // It is appended AFTER the local=true fallback above, which keys off pos==0
  // - an unconditional param here would suppress that fallback entirely.
  //
  const char* sysAttrs = "&sysAttrs=true";
  int         saLen    = strlen(sysAttrs);
  memcpy(qs + pos, sysAttrs, saLen);
  pos += saLen;

  qs[pos] = 0;
  return qs;
}



// -----------------------------------------------------------------------------
//
// getEntities -
//
// -----------------------------------------------------------------------------
//
// bindEntityMapFilters - § 9 "same parameters" enforcement on EntityMap reuse.
//
// TS 104-175 § 9.6: "Subsequent requests referencing an Entity Map shall use the same parameters as in
// the original request that created the Entity Map". The links of a map's pages repeat that query
// (ldPaginationEntityMapLinkHeader), so a client following them sends the same parameters.
//
// A filter param present at map creation may be re-sent with the SAME value or
// omitted; a DIFFERENT value, or a filter NOT used at creation, is rejected
// with 400 BadRequestData. (Modify / introduce are spec-clear violations of
// "shall use the same parameters"; allowing the OMIT case is the lenient
// direction, pending spec-doubt #96.) An omitted bound filter is re-parsed
// into corNgsild so applyResultFilters re-applies it live — an entity whose
// value has drifted out of the bound `q` since map creation still drops.
//
// Returns true and raises the 400 on a conflict; false otherwise.
//
bool bindEntityMapFilters(LdEntityMap* mapP)
{
  CorAlloc* kaP = &corRest.kalloc;

  struct { const char* name; const char* req; const char* bound; } f[] = {
    { "type",        corNgsild.type,        mapP->boundType        },
    { "q",           corNgsild.q,           mapP->boundQ           },
    { "scopeQ",      corNgsild.scopeQ,      mapP->boundScopeQ      },
    { "georel",      corNgsild.georel,      mapP->boundGeorel      },
    { "geometry",    corNgsild.geometry,    mapP->boundGeometry    },
    { "coordinates", corNgsild.coordinates, mapP->boundCoordinates },
    { "geoproperty", corNgsild.geoproperty, mapP->boundGeoproperty }
  };

  for (int i = 0; i < (int) (sizeof(f) / sizeof(f[0])); i++)
  {
    if (f[i].req == NULL)
      continue;
    if (f[i].bound == NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not the EntityMap's query",
              "URL parameter '%s' was not part of the query that created entity map '%s'",
              f[i].name, corNgsild.entityMapId);
      return true;
    }
    if (strcmp(f[i].req, f[i].bound) != 0)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not the EntityMap's query",
              "URL parameter '%s' differs from the query that created entity map '%s'",
              f[i].name, corNgsild.entityMapId);
      return true;
    }
  }

  //
  // The rest of the parameters that SELECT, compared with the creating request's (LdEntityMap.queryParamV)
  // the same way. Not id / idPattern: § 9.6 excepts "the specification of Entity identifiers".
  //
  static const char* selectingV[] =
  {
    "attrs", "csf", "local", "splitEntities", "orderBy", "orderFrom", "orderGeometry", "collation", NULL
  };

  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* key = corRest.in.uriParamV[i].key;
    bool        sel = false;

    for (int s = 0; selectingV[s] != NULL; s++)
    {
      if (strcmp(key, selectingV[s]) == 0) { sel = true; break; }
    }

    if (sel == false)
      continue;

    const char* bound = ldEntityMapQueryParam(mapP, key);
    const char* value = (corRest.in.uriParamV[i].value != NULL) ? corRest.in.uriParamV[i].value : "";

    if (bound == NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not the EntityMap's query",
              "URL parameter '%s' was not part of the query that created entity map '%s'", key, corNgsild.entityMapId);
      return true;
    }
    if (strcmp(bound, value) != 0)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not the EntityMap's query",
              "URL parameter '%s' differs from the query that created entity map '%s'", key, corNgsild.entityMapId);
      return true;
    }
  }

  // Omitted bound filters → re-apply (parse into corNgsild for applyResultFilters).
  if (corNgsild.type == NULL && mapP->boundType != NULL)
  {
    corNgsild.type     = mapP->boundType;
    corNgsild.typeExpr = ldTypeExprParse(mapP->boundType, kaP);
  }
  if (corNgsild.q == NULL && mapP->boundQ != NULL)
  {
    //
    // The resolved form: the raw string, re-parsed here, would be expanded with THIS page's @context,
    // without the expandValues / jsonKeys / langProperties of the query that created the map.
    //
    corNgsild.q     = mapP->boundQ;
    corNgsild.qExpr = (mapP->boundQStored != NULL) ? ldQParseStored(mapP->boundQStored, kaP) : ldQParse(mapP->boundQ, kaP);
  }
  if (corNgsild.scopeQ == NULL && mapP->boundScopeQ != NULL)
  {
    corNgsild.scopeQ    = mapP->boundScopeQ;
    corNgsild.scopeExpr = ldScopeExprParseStored(mapP->boundScopeQ, kaP);
  }
  if (corNgsild.georel == NULL && mapP->boundGeorel != NULL)
  {
    corNgsild.georel      = mapP->boundGeorel;
    corNgsild.geoRel      = ldGeoRelParse(mapP->boundGeorel, kaP);
    corNgsild.geometry    = mapP->boundGeometry;
    corNgsild.coordinates = mapP->boundCoordinates;
    if (mapP->boundGeoproperty != NULL)
      corNgsild.geoproperty = mapP->boundGeoproperty;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// offsetPastEnd - an offset at or past the end of a result set of 'n' (> 0) entities: the page is the last
// entity (TS 104-176 § 6.4.7.2), and an NGSILD-Warning says so - an answer that looks like a page at
// 'offset' is not one. 199 (Miscellaneous Warning): the spec has no code of its own for this, and its
// warnings (TS 104-176 § 6.3.5) are the distributed operations'. The warn-agent is the broker's pseudonym, coraine.
// corNgsild.offset becomes the last entity's, so the Link header's prev is the page before that one.
//
static void offsetPastEnd(int64_t n)
{
  char* warn = (char*) corAlloc(&corRest.kalloc, 160);

  if (warn != NULL)
  {
    snprintf(warn, 160, "199 coraine \"offset %d is past the result set (%lld entities) - the last entity is returned\"",
             corNgsild.offset, (long long) n);
    corRestOutHeaderAdd("NGSILD-Warning", warn);
  }

  corNgsild.offset = (int) (n - 1);
}



// -----------------------------------------------------------------------------
//
// orderBySkip - drop the first 'offset' entities of an orderBy result
//
// The offset half of what the DB was not allowed to do (see brokerPaginates).
// ldPaginationTrim does the limit half; this is its partner and runs first.
//
// TS 104-176 § 6.4.7.2 (1.9.1: Table 6.3.10-2): "If offset is set to a value larger than the result set,
// the offset should be assumed to be equal to the size of the result set, i.e. only the last element of
// the result set is to be returned if there are any results." The DB-side path reaches that by re-querying
// at offset N-1; here the whole set is already in hand, so it is the last child and no query.
//
// Returns the size of the set when the offset was past its end (offsetPastEnd says so), else 0.
//
static int orderBySkip(CorNode* arrayP, int offset)
{
  if ((arrayP == NULL) || (offset <= 0) || (arrayP->value.head == NULL))
    return 0;

  int count = 0;

  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    ++count;

  if (offset >= count)
  {
    // The overshoot of § 6.4.7.2 - the last element, not an empty page.
    arrayP->value.head = arrayP->value.tail;
    return count;
  }

  CorNode* eP = arrayP->value.head;

  for (int ix = 0; ix < offset; ix++)
    eP = eP->next;

  arrayP->value.head = eP;
  return 0;
}



// -----------------------------------------------------------------------------
//
// PagePosition - ?pageAfter / ?pageBefore: a page that starts at a position in the default order
//
// The links of a local query (no orderBy) name the position of the page's last entity (next,
// pageAfter) and of its first (prev, pageBefore) - "<createdAt>,<id>", the entity's createdAt as the
// store holds it (an integer) and its id - instead of an offset. The next page is then the first
// `limit` matches AFTER that entity, wherever it is by now: an entity deleted, or one that no longer
// matches, moves no other one from its page, as it does with offset. See doc/installation.md#pagination.
//
typedef struct PagePosition
{
  int64_t     createdAt;
  char*       id;
  bool        before;      // pageBefore: the `limit` matches before the position
} PagePosition;

static bool queryEntities(PagePosition* posP);



// -----------------------------------------------------------------------------
//
// pageParam - the value of a URL parameter of this request, or NULL
//
static const char* pageParam(const char* name)
{
  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    if (strcmp(corRest.in.uriParamV[i].key, name) == 0)
      return corRest.in.uriParamV[i].value;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// pagePositionGet - ?pageAfter / ?pageBefore into *posP; false: none given. A malformed one, or one with
// what it cannot go with, is 400 (*errorP true)
//
static bool pagePositionGet(PagePosition* posP, bool* errorP)
{
  *errorP = false;

  if ((corRest.in.uriExtParamMask & GET_ENTITIES_PARAM_PAGE) == 0)
    return false;

  const char* after  = pageParam("pageAfter");
  const char* before = pageParam("pageBefore");
  const char* value  = (after != NULL) ? after : before;
  const char* name   = (after != NULL) ? "pageAfter" : "pageBefore";
  const char* why    = NULL;

  if ((after != NULL) && (before != NULL))                  why = "pageAfter and pageBefore together";
  else if (value == NULL)                                   return false;
  else if (corRest.in.uriParamMask & LD_PARAM_OFFSET)       why = "a position and an offset together - a page starts at one or the other";
  else if (corNgsild.orderByV != NULL)                      why = "a position with orderBy - a position is one in the default order (createdAt); an orderBy query pages by offset";
  else if ((corNgsild.entityMapId != NULL) || corNgsild.entityMapCreate || corNgsild.entityMapOnly)
                                                            why = "a position with an EntityMap - the pages of a map are offsets in it";
  else if ((corNgsild.geoRel != NULL) && (corNgsild.geoRel->rel == LdGeoNear))
                                                            why = "a position with georel=near - near orders by distance; it pages by offset";

  if (why == NULL)
  {
    //
    // "<createdAt>,<id>" - the digits up to the first comma, the id after it (an id may hold commas)
    //
    char* end = NULL;

    errno         = 0;
    posP->createdAt = strtoll(value, &end, 10);
    posP->before  = (before != NULL);

    if ((end == value) || (*end != ',') || (end[1] == 0) || (errno != 0))
      why = "not a position given by this broker's pagination links (<createdAt>,<id>)";
    else
      posP->id = end + 1;
  }

  if (why != NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Page Position", "%s: %s", name, why);
    *errorP = true;
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// pageCursor - an entity's position as a pagination link names it: "<createdAt>,<id>" (NULL: it has none)
//
static const char* pageCursor(CorNode* entityP)
{
  if (entityP == NULL)
    return NULL;

  CorNode* idP = corTreeLookup(entityP, "id");
  CorNode* cP  = corTreeLookup(entityP, "createdAt");

  if ((idP == NULL) || (idP->type != CorString) || (cP == NULL) || (cP->type != CorInt))
    return NULL;

  int   size = strlen(idP->value.s) + 24;
  char* buf  = (char*) corAlloc(&corRest.kalloc, size);

  snprintf(buf, size, "%lld,%s", (long long) cP->value.i, idP->value.s);
  return buf;
}



static CorHashTable* idHashCreate(CorNode* arrayP);



// -----------------------------------------------------------------------------
//
// MapSource - a Context Source of an EntityMap's page, and its entities of the page (mapSourcesFetch)
//
typedef struct MapSource
{
  const char*      regId;      // the registration the map recorded for the entities
  LdRegCacheItem*  csr;        // pinned while the page is built; NULL: the registration is gone
  CorNode*         arrayP;     // the entities it answered with, storage shape
  CorHashTable*    idHashP;    // ... by id
  bool             failed;     // not every request to it was answered (2xx): an entity missing from its answer may still be there
} MapSource;



// -----------------------------------------------------------------------------
//
// mapSourcesFetch - the page's entities of each Context Source, in ONE request per source
//
// A page of a map fetched its remote entities one GET /entities/{id} each - a page of 20 from one
// source was 20 requests, one after the other. Now: the slice's entities grouped by the source the map
// recorded for them, and each source asked for its group at once - GET /entities?type=<the map's
// type>&id=<a,b,c>&sysAttrs=true&limit=<n>, every source in parallel (ldDistOpSendMultiMax). A group
// that would make a long URL goes in more than one request (100 ids, or ~8 KiB of them, a request).
//
// The type is the map's (the selector § 10.4.3.4 asks of a query - ids alone are not one), as the
// query that made the map asked the source; the filters are applied to the assembled entities, as
// before. No NGSILD-EntityMap to the source: the ids ARE the frozen set, and a source asked for a page
// of its own map pages the map. An entity a source does not answer with: not on the page, as a local
// one that is gone.
//
// Returns the sources (NULL: not done - a map without a plain type list; the caller then retrieves
// entity by entity), *nP their number. The caller unpins each csr.
//
static MapSource* mapSourcesFetch(LdEntityMapEntry** sliceV, int sliceN, const char* ownAlias, int* nP)
{
  Tenant*     tP       = (Tenant*) corNgsild.tenantP;
  LdRegCache* rcP      = (tP != NULL) ? (LdRegCache*) tP->regCacheP : NULL;
  int         maxSrc   = 0;

  *nP = 0;

  //
  // The map's types, expanded: the request's own (typeV), or - a page that leaves the type out - the
  // map's, as bindEntityMapFilters put it back (typeExpr). Only a plain list of types (OR): an AND of
  // types, or a map with none, is fetched entity by entity.
  //
  char**    typeV = corNgsild.typeV;
  LdTypeExpr* teP = corNgsild.typeExpr;

  if ((typeV == NULL) && (teP != NULL) && teP->isSimple && (teP->groupCount > 0))
  {
    typeV = (char**) corAlloc(&corRest.kalloc, sizeof(char*) * (teP->groupCount + 1));
    for (int g = 0; g < teP->groupCount; g++)
      typeV[g] = teP->groupV[g].typeV[0];
    typeV[teP->groupCount] = NULL;
  }

  if ((rcP == NULL) || (typeV == NULL) || (typeV[0] == NULL))
    return NULL;

  for (int i = 0; i < sliceN; i++)
    maxSrc += sliceV[i]->sourceCount;

  MapSource* srcV = (MapSource*) corAlloc(&corRest.kalloc, sizeof(MapSource) * (maxSrc + 1));
  int        srcN = 0;

  for (int i = 0; i < sliceN; i++)
  {
    for (int s = 0; s < sliceV[i]->sourceCount; s++)
    {
      const char* regId = sliceV[i]->sourceIdV[s];
      int         ix    = 0;

      if (strcmp(regId, "@none") == 0)
        continue;

      while ((ix < srcN) && (strcmp(srcV[ix].regId, regId) != 0))
        ix++;

      if (ix == srcN)
      {
        memset(&srcV[srcN], 0, sizeof(MapSource));
        srcV[srcN].regId = regId;
        srcN++;
      }
    }
  }

  // The registrations, pinned for the page (a DELETE during the forward frees what is not pinned)
  ldRegCacheRdLock(rcP);
  for (int ix = 0; ix < srcN; ix++)
  {
    srcV[ix].csr = ldRegCacheItemLookup(rcP, srcV[ix].regId);
    if (srcV[ix].csr != NULL)
      ldRegCacheItemPin(srcV[ix].csr);
    else
      srcV[ix].failed = true;    // the registration is gone: nothing is known of its entities
  }
  ldRegCacheUnlock(rcP);

  //
  // The type list of the query string, once
  //
  int typesLen = 1;
  for (int t = 0; typeV[t] != NULL; t++)
    typesLen += 3 * strlen(typeV[t]) + 1;

  char* types = (char*) corAlloc(&corRest.kalloc, typesLen);
  int   tPos  = 0;

  types[0] = 0;
  for (int t = 0; typeV[t] != NULL; t++)
    corStrAppendf(types, typesLen, &tPos, "%s%s", (t > 0) ? "," : "", corRestUrlValueEncode(typeV[t], &corRest.kalloc));

  //
  // The requests: per source, its entities of the slice in map order, 100 ids or ~8 KiB of them each
  //
  LdDistOpBatchItem* itemV = (LdDistOpBatchItem*) corAlloc(&corRest.kalloc, sizeof(LdDistOpBatchItem) * (sliceN + srcN + 1));
  int*               ownerV = (int*) corAlloc(&corRest.kalloc, sizeof(int) * (sliceN + srcN + 1));     // item -> source
  int                itemN = 0;

  for (int ix = 0; ix < srcN; ix++)
  {
    if ((srcV[ix].csr == NULL) || (srcV[ix].csr->endpoint == NULL))
      continue;

    const char* endpoint = srcV[ix].csr->endpoint;
    int         i        = 0;

    while (i < sliceN)
    {
      int   urlSize = strlen(endpoint) + tPos + 8192 + 256;
      char* url     = (char*) corAlloc(&corRest.kalloc, urlSize);
      int   pos     = snprintf(url, urlSize, "%s/ngsi-ld/v1/entities?type=%s&sysAttrs=true&id=", endpoint, types);
      int   ids     = 0;

      for (; i < sliceN; i++)
      {
        bool fromHere = false;

        for (int s = 0; s < sliceV[i]->sourceCount; s++)
        {
          if (strcmp(sliceV[i]->sourceIdV[s], srcV[ix].regId) == 0)
          {
            fromHere = true;
            break;
          }
        }

        if (fromHere == false)
          continue;

        const char* id  = corRestUrlValueEncode(sliceV[i]->entityId, &corRest.kalloc);
        int         len = strlen(id);

        if ((ids > 0) && ((ids == 100) || (pos + len + 32 > urlSize - 64)))
          break;

        if (pos + len + 32 > urlSize - 64)       // one id longer than the whole budget: its own request
        {
          int   bigSize = pos + len + 64;
          char* bigUrl  = (char*) corAlloc(&corRest.kalloc, bigSize);

          memcpy(bigUrl, url, pos + 1);
          url     = bigUrl;
          urlSize = bigSize;
        }

        corStrAppendf(url, urlSize, &pos, "%s%s", (ids > 0) ? "," : "", id);
        ids++;
      }

      if (ids == 0)
        break;

      snprintf(url + pos, urlSize - pos, "&limit=%d", ids);

      memset(&itemV[itemN], 0, sizeof(LdDistOpBatchItem));
      itemV[itemN].csr = srcV[ix].csr;
      itemV[itemN].url = url;
      ownerV[itemN]    = ix;
      itemN++;

      char shown[1024];
      COR_T(CtDistOpRequest, "entity map page: GET %s (%d entities)", corUriPasswordMask(url, shown, sizeof(shown)), ids);
    }
  }

  if (itemN > 0)
  {
    LdDistOpBatchResult* resultV = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, sizeof(LdDistOpBatchResult) * itemN);

    memset(resultV, 0, sizeof(LdDistOpBatchResult) * itemN);
    ldDistOpSendMultiMax(itemV, itemN, CorVerbGet, ownAlias, resultV, 0);

    for (int it = 0; it < itemN; it++)
    {
      CorNode* treeP = resultV[it].responseTree;

      if ((resultV[it].statusCode < 200) || (resultV[it].statusCode >= 300) || (treeP == NULL) || (treeP->type != CorArray))
      {
        srcV[ownerV[it]].failed = true;
        continue;
      }

      // The context that travels with the answer (its json-ld#context Link), else the one it was asked in, else core
      CorLdContext* respCtxP = (resultV[it].responseContextUrl != NULL) ? corLdContextFromUrl(resultV[it].responseContextUrl, &corRest.kalloc) : NULL;

      if (respCtxP == NULL)
        respCtxP = (resultV[it].requestContextP != NULL) ? resultV[it].requestContextP : corLdCoreContext();  // no context of its own: the one it was asked in

      MapSource* msP = &srcV[ownerV[it]];

      if (msP->arrayP == NULL)
        msP->arrayP = corTreeArray(corRest.kallocP, NULL);

      for (CorNode* eP = treeP->value.head; eP != NULL; )
      {
        CorNode* nextP = eP->next;

        eP->next = NULL;
        corLdExpandTree(eP, respCtxP, &corRest.kalloc);
        ldStripAtContext(eP);
        apiAttrToStorageWrap(eP, corRest.kallocP);
        ldExpiresAtPropagate(eP, corRest.kallocP);   // § 8.5.2, as the retrieve of one did
        corTreeChildAdd(msP->arrayP, eP);

        eP = nextP;
      }
    }

    for (int ix = 0; ix < srcN; ix++)
    {
      if (srcV[ix].arrayP != NULL)
        srcV[ix].idHashP = idHashCreate(srcV[ix].arrayP);
    }
  }

  *nP = srcN;
  return srcV;
}



// -----------------------------------------------------------------------------
//
// mapSourcesUnpin - the registrations mapSourcesFetch pinned
//
static void mapSourcesUnpin(MapSource* srcV, int srcN)
{
  for (int ix = 0; (srcV != NULL) && (ix < srcN); ix++)
  {
    if (srcV[ix].csr != NULL)
      ldRegCacheItemUnpin(srcV[ix].csr);
    srcV[ix].csr = NULL;
  }
}



// -----------------------------------------------------------------------------
//
// mapSliceAssemble - the entities of a slice of an EntityMap, each assembled from the places the map records
//
// mergedV[i] is the entity of sliceV[i]: its local part and the parts of its Context Sources merged (§ 8.5.3),
// NULL where no place has it any more. What a page of the map is made of (entityMapServe), and what the
// candidates of a new map are checked with (mapCandidatesMatch).
//
// unsureV (NULL: not wanted): unsureV[i] is true when a place the map records for sliceV[i] did not answer -
// a Context Source that failed, or whose registration is gone. mergedV[i] is then what the others had (or
// NULL), and does not say the entity is gone or no longer matches: a page leaves it out, it stays in the map.
//
// Returns NULL if the local store could not be asked: its entities would all look gone, and leave the map for good.
//
static CorNode** mapSliceAssemble(LdEntityMap* mapP, LdEntityMapEntry** sliceV, int sliceN, const char* ownAlias, bool* unsureV)
{
  Tenant*   tP      = (Tenant*) corNgsild.tenantP;
  CorNode** mergedV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * (sliceN + 1));

  //
  // The slice's local entities, fetched in ONE call to the store (db.entityBulkRetrieve - mongoc: one
  // query, {_id: {$in: [...]}}; corDB: one id-index lookup each, under one read lock) instead of one
  // retrieve per entity: on mongoc a page of 20 from a map was 20 round trips to the database, slower
  // than the same page by offset. localV[i] is the entity of sliceV[i] (NULL: not local, or gone). A
  // store without the bulk retrieve: one retrieve per entity, below.
  //
  // The byte budget still ends the page as it did, entity by entity (below) - the bulk fetch has
  // fetched the slice whole first, at most `limit` entities, as any page of a store query does.
  //
  CorNode** localV = NULL;

  if ((db.entityBulkRetrieve != NULL) && (sliceN > 0))
  {
    CorNode* fragmentsP = corTreeArray(corRest.kallocP, NULL);
    int*     fragIxV    = (int*) corAlloc(&corRest.kalloc, sizeof(int) * sliceN);    // fragment -> slice index
    int      fragN      = 0;

    for (int i = 0; i < sliceN; i++)
    {
      for (int s = 0; s < sliceV[i]->sourceCount; s++)
      {
        if (strcmp(sliceV[i]->sourceIdV[s], "@none") == 0)
        {
          CorNode* fragP = corTreeObject(corRest.kallocP, NULL);

          corTreeChildAdd(fragP, corTreeString(corRest.kallocP, "id", sliceV[i]->entityId));
          corTreeChildAdd(fragmentsP, fragP);
          fragIxV[fragN++] = i;
          break;
        }
      }
    }

    localV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * sliceN);
    memset(localV, 0, sizeof(CorNode*) * sliceN);

    if (fragN > 0)
    {
      CorNode** targetsV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * fragN);
      memset(targetsV, 0, sizeof(CorNode*) * fragN);

      if (db.entityBulkRetrieve(tP, fragmentsP, targetsV) == DB_OK)
      {
        for (int f = 0; f < fragN; f++)
          localV[fragIxV[f]] = targetsV[f];
      }
      else
        return NULL;
    }
  }

  //
  // The slice's entities of each Context Source: one request per source (mapSourcesFetch). NULL: the
  // map has no plain type list to ask with - one retrieve per entity, below.
  //
  int        mapSrcN = 0;
  MapSource* mapSrcV = (sliceN > 0) ? mapSourcesFetch(sliceV, sliceN, ownAlias, &mapSrcN) : NULL;

  for (int sliceIx = 0; sliceIx < sliceN; sliceIx++)
  {
    LdEntityMapEntry* entryP = sliceV[sliceIx];

    CorNode* mergedEntity = NULL;

    for (int s = 0; s < entryP->sourceCount; s++)
    {
      const char* src      = entryP->sourceIdV[s];
      CorNode*    partialP = NULL;

      if (strcmp(src, "@none") == 0)
      {
        if (localV != NULL)
          partialP = localV[sliceIx];
        else
        {
          int r = db.entityRetrieve(tP, entryP->entityId, &partialP);

          if ((r != DB_OK) && (r != DB_NOT_FOUND))
          {
            mapSourcesUnpin(mapSrcV, mapSrcN);
            return NULL;
          }
        }

        // § 5.2.4: an Entity whose expiresAt has passed is gone (and deleted after the response)
        if ((partialP != NULL) && dbExpiredEntityIs(tP, partialP, NULL))
          partialP = NULL;
      }
      else if (mapSrcV != NULL)
      {
        for (int ix = 0; ix < mapSrcN; ix++)
        {
          if (strcmp(mapSrcV[ix].regId, src) == 0)
          {
            if (mapSrcV[ix].idHashP != NULL)
              partialP = (CorNode*) corHashItemLookup(mapSrcV[ix].idHashP, entryP->entityId);

            if ((mapSrcV[ix].failed == true) && (unsureV != NULL))
              unsureV[sliceIx] = true;
            break;
          }
        }
      }
      else if (tP->regCacheP != NULL)
      {
        //
        // Looked up under the rdlock and PINNED for the retrieve - a GET to the source. The
        // lookup had no lock at all, and a registration DELETE during the forward freed the
        // item it was forwarding with.
        //
        LdRegCache*     regCacheP = (LdRegCache*) tP->regCacheP;
        LdRegCacheItem* csr;

        ldRegCacheRdLock(regCacheP);
        csr = ldRegCacheItemLookup(regCacheP, src);
        if (csr != NULL)
          ldRegCacheItemPin(csr);
        ldRegCacheUnlock(regCacheP);

        if (csr != NULL)
        {
          // § 14.5.4: forward the CP's own EntityMap id (from linkedMaps)
          // so the CP serves from its frozen snapshot.
          const char* remoteMapId = ldEntityMapLinkedMapLookup(mapP, src);
          partialP = retrieveEntityFromCSR(csr, entryP->entityId, ownAlias, remoteMapId);
          ldRegCacheItemUnpin(csr);
        }

        // retrieveEntityFromCSR's NULL is a 404 or a failure alike, and a gone registration says nothing
        if ((partialP == NULL) && (unsureV != NULL))
          unsureV[sliceIx] = true;
      }
      else if (unsureV != NULL)
        unsureV[sliceIx] = true;      // no registrations to reach the source with
      // Source not reachable / deleted / reg removed → skip silently;
      // any other source that still resolves still contributes.

      if (partialP == NULL)
        continue;

      if (mergedEntity == NULL)
        mergedEntity = partialP;
      else
      {
        //
        // The same § 8.5.3 merge the unpaginated query does. It used to be a
        // local first-wins graft on the grounds that both versions came out of
        // the map's snapshot anyway - but "which value does this attribute
        // have" must not depend on whether the client paginated, and the
        // retrieve this path uses (retrieveEntityFromCSR) already asks for
        // sysAttrs, so the real rule has everything it needs.
        //
        ldDistMergeSourceInto(mergedEntity, partialP, corRest.requestStartTime, corRest.kallocP, false);
      }
    }

    mergedV[sliceIx] = mergedEntity;
  }

  mapSourcesUnpin(mapSrcV, mapSrcN);

  return mergedV;
}


// -----------------------------------------------------------------------------
//
// mapEntryLive - entryP, or the first entry after it, that is still in the map (not dropped), NULL: none
//
// An entry dropped while this request walks (ldEntityMapEntriesDrop, another request paging the same map)
// keeps its next: the walk goes on from it.
//
LdEntityMapEntry* mapEntryLive(LdEntityMapEntry* entryP)
{
  while ((entryP != NULL) && (__atomic_load_n(&entryP->dropped, __ATOMIC_ACQUIRE) == true))
    entryP = __atomic_load_n(&entryP->next, __ATOMIC_ACQUIRE);

  return entryP;
}



// -----------------------------------------------------------------------------
//
// attrsSelect - the deprecated `attrs` (§ 7.3.3), selection and projection: the entity projected on the
// listed attributes, false when it has none of them (it does not match the query). Only without pick/omit,
// which replace it.
//
static bool attrsSelect(CorNode* entityP)
{
  if ((corNgsild.attrsV == NULL) || (corNgsild.pickV != NULL) || (corNgsild.omitV != NULL))
    return true;

  ldAttrsFilter(entityP, corNgsild.attrsV);

  for (CorNode* cP = entityP->value.head; cP != NULL; cP = cP->next)
  {
    if ((cP->name != NULL) && !ldIsEntityMember(cP))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// entityMapServe - one page of an EntityMap: `limit` entities of its frozen set, from position `offset`
//
// The map freezes WHICH entities the query has (§ 7.4.2.4), not their values: each entity is fetched now,
// from where the map says it lives - local "@none" from the store, a Context Source via the registration
// the map recorded (§ 9.6; never the registration cache's current matching: the map is a stable snapshot,
// immune to later registration changes) - and the query's filters are applied to it again.
//
// TS 104-175 § 7.4.2.4: "Entities not or no longer fitting the query shall be removed from the Entity map
// during pagination. Pages shall always be filled to the maximum, as long as Entities are available." An
// entity that is gone, or no longer matches, is dropped from the map (ldEntityMapEntriesDrop) and the page
// takes the next entries of the map in its place, until it has `limit` entities or the map ends. The
// positions after it move up by one, so the next page starts at offset + the entities on this one: a page
// gone back to (prev) may hold others than before, as the clause says.
//
// An entity a Context Source could not be asked for (it failed, its registration is gone) is not known to
// be gone: it is left out of the page but stays in the map, and the next page starts after it.
//
// The byte budget (--maxResponseSize) can only shorten the page: it ends before the entity that would pass
// it and the next one starts there - a page of a map is never refused unless its FIRST entity alone does
// not fit.
//
// NGSILD-Results-Count is the size of the map, the entities dropped while serving the page taken out.
//
static bool entityMapServe(LdEntityMap* mapP)
{
  Tenant*           tP     = (Tenant*) corNgsild.tenantP;
  LdEntityMapStore* storeP = (LdEntityMapStore*) tP->entityMapStoreP;

  entityMapHeader(mapP);

  CorNode* arrayP = corTreeArray(corRest.kallocP, NULL);
  int      limit  = corNgsild.limit;                 // 20 unless given; 0 = count-only (TS 104-176 § 6.4.6): the count, no entities
  int      added  = 0;   // entities on the page
  int      passed = 0;   // entries passed over that stay in the map (unsure) - the next page starts after them too

  //
  // An offset at or past the end of the map: its last entry (TS 104-176 § 6.4.7.2), as a query's
  //
  int entryCount = __atomic_load_n(&mapP->entryCount, __ATOMIC_SEQ_CST);

  if ((corNgsild.offset > 0) && (corNgsild.offset >= entryCount) && (entryCount > 0))
    offsetPastEnd(entryCount);

  int offset = corNgsild.offset;

#if COR_FEATURE_RESPONSE_BUDGET
  int64_t budgetBytes = 0;
#endif

  const char* ownAlias = ldCsourceAliasForTenant(tP->name, &corRest.kalloc);

  //
  // The first entry of the page: position `offset` among the entries still in the map
  //
  LdEntityMapEntry* entryP = mapEntryLive(__atomic_load_n(&mapP->head, __ATOMIC_ACQUIRE));

  for (int ix = 0; (entryP != NULL) && (ix < offset); ix++)
    entryP = mapEntryLive(__atomic_load_n(&entryP->next, __ATOMIC_ACQUIRE));

  //
  // Room for a page: never more than the map holds, whatever limit says
  //
  entryCount = __atomic_load_n(&mapP->entryCount, __ATOMIC_SEQ_CST);
  int pageMax = (limit < entryCount) ? limit : entryCount;

  LdEntityMapEntry** sliceV  = (LdEntityMapEntry**) corAlloc(&corRest.kalloc, sizeof(LdEntityMapEntry*) * (pageMax + 1));
  LdEntityMapEntry** dropV   = (LdEntityMapEntry**) corAlloc(&corRest.kalloc, sizeof(LdEntityMapEntry*) * (pageMax + 1));
  bool*              unsureV = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * (pageMax + 1));
  bool               pageEnd = false;

  //
  // A round: the entries the page still lacks, assembled at once (mapSliceAssemble); those that do not
  // make it are dropped from the map and the next round takes as many entries more
  //
  while ((entryP != NULL) && (added < pageMax) && (pageEnd == false))
  {
    int sliceN = 0;
    int dropN  = 0;

    for (; (entryP != NULL) && (sliceN < pageMax - added); entryP = mapEntryLive(__atomic_load_n(&entryP->next, __ATOMIC_ACQUIRE)))
      sliceV[sliceN++] = entryP;

    memset(unsureV, 0, sizeof(bool) * sliceN);

    CorNode** mergedV = mapSliceAssemble(mapP, sliceV, sliceN, ownAlias, unsureV);

    if (mergedV == NULL)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving the entities of the EntityMap");
      return true;
    }

    for (int sliceIx = 0; sliceIx < sliceN; sliceIx++)
    {
      CorNode* entityP = mergedV[sliceIx];

      if ((entityP == NULL) || (resultFilterMatch(entityP) == false) || (attrsSelect(entityP) == false))
      {
        if (unsureV[sliceIx] == true)
          passed++;                                 // not known to be gone - it stays in the map
        else
          dropV[dropN++] = sliceV[sliceIx];         // § 7.4.2.4: no longer fitting the query
        continue;
      }

#if COR_FEATURE_RESPONSE_BUDGET
      //
      // The byte budget: the page ends before the entity that would pass it, the next page starts at it.
      // The first entity of a page not fitting on its own is the one thing that cannot be paged.
      //
      if (responseBudgetBytes > 0)
      {
        int64_t size = corJsonFastRenderSize(entityP);

        if (budgetBytes + size > responseBudgetBytes)
        {
          if (added == 0)
          {
            ldEntityMapEntriesDrop(storeP, mapP, dropV, dropN);
            responseBudgetTooMany("the next entity of the EntityMap");
            return true;
          }

          pageEnd = true;
          break;
        }

        budgetBytes += size;
      }
#endif

      corTreeChildAdd(arrayP, entityP);
      added++;
    }

    ldEntityMapEntriesDrop(storeP, mapP, dropV, dropN);
  }

  entryCount = __atomic_load_n(&mapP->entryCount, __ATOMIC_SEQ_CST);

  if (corNgsild.count)
  {
    char* countStr = (char*) corAlloc(&corRest.kalloc, 32);
    snprintf(countStr, 32, "%d", entryCount);
    corRestOutHeaderAdd("NGSILD-Results-Count", countStr);
  }

  //
  // § 7.4.2.2: prev/first on any page but the first, next/last while the map holds more. Every link
  // names the map - none repeats the query that created it (roadmap § 13.2).
  //
  int nextOffset = offset + added + passed;

  ldPaginationEntityMapLinkHeader(mapP, offset, limit, nextOffset, entryCount, nextOffset < entryCount);

  if (corNgsild.pickV != NULL || corNgsild.omitV != NULL)
  {
    for (CorNode* ep = arrayP->value.head; ep != NULL; ep = ep->next)
      ldPickOmit(ep, corNgsild.pickV, corNgsild.omitV);

    // Drop entities reduced to empty by pick — § 7.3.2 / § 10.4.3 are
    // silent on this case (spec only mandates "reduce to specified
    // members"). ETSI agreed in plenary to filter out empty objects
    // rather than return an array of `{}` placeholders that carry no
    // useful information for the client. ?count= will still include
    // the dropped ones — a count mismatch the spec is yet to address.
    if (corNgsild.pickV != NULL)
    {
      CorNode* ep = arrayP->value.head;
      CorNode* prev = NULL;
      while (ep != NULL)
      {
        CorNode* next = ep->next;
        if (ep->type == CorObject && ep->value.head == NULL)
          corTreeChildRemove(arrayP, ep);
        else
          prev = ep;
        ep = next;
      }
      (void) prev;
    }
  }

  applyLinkedQPostFilter(arrayP);

  if (corNgsild.join != NULL)
  {
    int level = (corNgsild.joinLevel > 0) ? corNgsild.joinLevel : 1;
    if      (strcmp(corNgsild.join, "flat")   == 0) ldLinkedEntitiesExpandArrayFlat(arrayP, level, tP);
    else if (strcmp(corNgsild.join, "inline") == 0) ldLinkedEntitiesExpandArrayInline(arrayP, level, tP);
  }

#if COR_FEATURE_AUTH
  if (authEntityArrayFilter(arrayP) == false)        // the entities the request may not read are left out
    return true;
#endif

#if COR_FEATURE_SERVICE_EXECUTION
  seEntityServicesAdd(arrayP);                        // ?includeServices=true
#endif

  corRest.out.responseTree = arrayP;
  return true;
}



// -----------------------------------------------------------------------------
//
// entityMapPaginate - GET /entities?entityMap=<mapId>, or the NGSILD-EntityMap request header (§ 9.6 / § 7.4.2.4)
//
// A page of an existing map: 200, the map's URI in NGSILD-EntityMap. An automatic map lives on while
// it is paged (ldEntityMapTouch). An expired or unknown map is made anew from the request (201), or is
// 404 when the request has nothing to re-query from.
//
static bool entityMapPaginate(void)
{
  Tenant* tP = (Tenant*) corNgsild.tenantP;
  if (tP == NULL || tP->entityMapStoreP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "EntityMap not found", "entity map not found");
    return true;
  }

  //
  // PINNED for the request: the page is built across local and REMOTE retrieves, and
  // bindEntityMapFilters points the request's query parameters at the map's own strings. A
  // DELETE - or the expiry purge of another request - freed the map under all of that.
  //
  LdEntityMap* mapP = ldEntityMapLookupPinned((LdEntityMapStore*) tP->entityMapStoreP, corNgsild.entityMapId);
  if (mapP == NULL)
  {
    //
    // § 9.6: "If an Entity Map has expired, or cannot be accessed, no inference can be made as to which
    // entities are held within the Context Sources and a new one shall be created." The request is a
    // complete query (its links repeat the creating request's parameters): a new map is made from it
    // and the page served from the new one, at the requested offset - 201, the new map in
    // NGSILD-EntityMap. A request with no selector at all (a link of a map without its query) has
    // nothing to make one from: 404.
    //
    bool hasSelector = (corNgsild.typeV != NULL) || (corNgsild.typeExpr != NULL) || (corNgsild.attrsV != NULL) ||
                       (corNgsild.qExpr != NULL) || (corNgsild.georel != NULL) || (corNgsild.local == true);

    if (hasSelector == false)
    {
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "EntityMap not found", "entity map '%s' not found or expired", corNgsild.entityMapId);
      return true;
    }

    COR_T(CtDistOpRequest, "entity map '%s' not found or expired - a new one, from the request", corNgsild.entityMapId);

    corNgsild.entityMapId     = NULL;
    corNgsild.entityMapCreate = true;
    corNgsild.entityMapAuto   = true;                // made by the broker: its default lifetime, its eviction

    queryEntities(NULL);

    //
    // TS 104-176 table 7.2.3.1-2: "201 Created (in case an EntityMap has been (re)created)" - unless no map
    // was made after all (an automatic map that did not fit in the maps' memory, an error)
    //
    if ((corRest.out.httpStatusCode == 200) && (corNgsild.entityMapAutoOff == false))
      corRest.out.httpStatusCode = 201;

    return true;
  }

  ldEntityMapRequestPin(mapP);     // unpinned post-response

  // § 9.6 same-parameters: reject a modified / newly-introduced filter; default
  // an omitted bound filter so it is re-applied live (see bindEntityMapFilters).
  if (bindEntityMapFilters(mapP))
    return true;

  ldEntityMapTouch(mapP);

  return entityMapServe(mapP);
}



// -----------------------------------------------------------------------------
//
// geoJsonGeomProtectSetup - for a geo+json response, mark the selected geometry
// GeoProperty (geometryProperty, default "location", as an expanded IRI) so the
// pick/omit/attrs projection keeps it — ldToGeoJson needs it to build the
// "geometry" field even when the projection would otherwise drop it
// (§ 5.3.3.2: geometry is selected from the stored entity, independent of the
// member projection). geoJsonGeomForced records whether the user's projection
// would have dropped it, so ldToGeoJson prunes it from "properties".
//
static void geoJsonGeomProtectSetup(void)
{
  if (corAcceptParse(corRest.in.accept) != CorMimeGeoJson)
    return;

  CorLdContext* ctxP   = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*  gmName = (corNgsild.geometryProperty != NULL) ? corNgsild.geometryProperty : "location";
  char*        gmIri  = corLdExpand(ctxP, gmName, &corRest.kalloc, NULL, NULL);
  if (gmIri == NULL)
    gmIri = (char*) gmName;

  corNgsild.geometryPropertyExpanded = gmIri;

  bool wanted = true;
  if (corNgsild.pickV != NULL)
  {
    wanted = false;
    for (int i = 0; corNgsild.pickV[i] != NULL; i++)
      if (strcmp(corNgsild.pickV[i], gmIri) == 0) { wanted = true; break; }
  }
  else if (corNgsild.omitV != NULL)
  {
    for (int i = 0; corNgsild.omitV[i] != NULL; i++)
      if (strcmp(corNgsild.omitV[i], gmIri) == 0) { wanted = false; break; }
  }
  else if (corNgsild.attrsV != NULL)
  {
    wanted = false;
    for (int i = 0; corNgsild.attrsV[i] != NULL; i++)
      if (strcmp(corNgsild.attrsV[i], gmIri) == 0) { wanted = true; break; }
  }

  corNgsild.geoJsonGeomForced = !wanted;
}



// -----------------------------------------------------------------------------
//
// arrayLength - the number of members of an array (0 for NULL)
//
static int arrayLength(CorNode* arrayP)
{
  int n = 0;

  if (arrayP != NULL)
  {
    for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
      ++n;
  }

  return n;
}



// -----------------------------------------------------------------------------
//
// idHash / idCompare - a request-arena hash of entities by id (corHash keeps no key: idCompare reads
// the entity's)
//
static unsigned int idHash(const char* name)
{
  unsigned int h = 5381;

  while (*name != 0)
    h = (h * 33) ^ (unsigned char) *name++;

  return h;
}

static int idCompare(const char* name, void* itemP)
{
  CorNode* idP = corTreeLookup((CorNode*) itemP, "id");

  return ((idP != NULL) && (idP->type == CorString)) ? strcmp(name, idP->value.s) : 1;
}



// -----------------------------------------------------------------------------
//
// idHashCreate - the entities of arrayP, hashed by id
//
static CorHashTable* idHashCreate(CorNode* arrayP)
{
  int           n     = arrayLength(arrayP);
  int           slots = 1024;

  while ((slots < n) && (slots < (1 << 20)))
    slots *= 2;

  CorHashTable* hashP = corHashTableCreate(&corRest.kalloc, idHash, idCompare, slots);

  if ((hashP == NULL) || (arrayP == NULL))
    return hashP;

  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
  {
    CorNode* idP = corTreeLookup(eP, "id");

    if ((idP != NULL) && (idP->type == CorString))
      corHashItemAdd(hashP, idP->value.s, eP);
  }

  return hashP;
}



// -----------------------------------------------------------------------------
//
// isEntityMapTree - is this a source's answer with an EntityMap (an object with "entityMap")?
//
static bool isEntityMapTree(CorNode* treeP)
{
  return (treeP != NULL) && (treeP->type == CorObject) && (corTreeLookup(treeP, "entityMap") != NULL);
}



// -----------------------------------------------------------------------------
//
// entityMapSourceFallback - a source that does not answer with an EntityMap is asked for its entities
//
// § 9.6: "Context Sources should indicate that they do not support Entity Maps, through declining to
// return the location of an Entity Map when requested to do so". Such a source - an error status, or
// an answer that is not an EntityMap - is asked the query itself (GET /entities, the same parameters,
// limit=1000): its matches go into the map by id, and the pages retrieve them from it one by one.
//
static void entityMapSourceFallback(LdDistOpBatchItem* items, LdDistOpBatchResult* results, int itemCount, const char* ownAlias)
{
  const char* mapPath = "/ngsi-ld/v1/entityMaps?";
  int         n       = 0;
  int*        ixV     = (int*) corAlloc(&corRest.kalloc, (itemCount + 1) * sizeof(int));

  for (int i = 0; i < itemCount; i++)
  {
    if (results[i].tooLarge)
      continue;

    bool ok = (results[i].statusCode >= 200) && (results[i].statusCode < 300) && isEntityMapTree(results[i].responseTree);

    if ((ok == true) || (items[i].hasVerb == true) || (items[i].url == NULL))
      continue;

    const char* at = strstr(items[i].url, mapPath);

    if (at == NULL)
      continue;

    int   size = strlen(items[i].url) + 32;
    char* url  = (char*) corAlloc(&corRest.kalloc, size);

    snprintf(url, size, "%.*s/ngsi-ld/v1/entities?%s&limit=1000", (int) (at - items[i].url), items[i].url, at + strlen(mapPath));
    COR_T(CtDistOpRequest, "%s: no EntityMap from the source - asked for its entities: GET %s",
          (items[i].csr->regId != NULL) ? items[i].csr->regId : "?", url);

    items[i].url = url;
    ixV[n++]     = i;
  }

  if (n == 0)
    return;

  LdDistOpBatchItem*   againV  = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, n * sizeof(LdDistOpBatchItem));
  LdDistOpBatchResult* resultV = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, n * sizeof(LdDistOpBatchResult));

  memset(resultV, 0, n * sizeof(LdDistOpBatchResult));

  for (int j = 0; j < n; j++)
    againV[j] = items[ixV[j]];

  ldDistOpSendMultiMax(againV, n, CorVerbGet, ownAlias, resultV, ldEntityMapMaxBytes);

  for (int j = 0; j < n; j++)
    results[ixV[j]] = resultV[j];
}



// -----------------------------------------------------------------------------
//
// srcMapAddLocalToRemote - "@none" as one more source of every candidate a Context Source holds that
// the local store holds too
//
// Split mode, an EntityMap being created: the local candidates were asked for by type, and the local
// part of a split entity need not carry the queried type (a multi-type entity's parts). The candidates
// the sources hold are looked up locally by id alone, ids only, a thousand at a time, and those found
// get "@none". Only those: "@none" in a map is an entity held locally (TS 104-175 § 5.2.6.5.5), and it
// is what GET /entityMaps/{id} shows - a remote entity the broker does not hold has its registrations
// alone.
//
// Returns false if the local store could not be asked.
//
static bool srcMapAddLocalToRemote(CorNode* srcMap)
{
  if (srcMap == NULL)
    return true;

  int n = 0;
  for (CorNode* arrP = srcMap->value.head; arrP != NULL; arrP = arrP->next)
    n++;

  if (n == 0)
    return true;

  char** idV = (char**) corAlloc(&corRest.kalloc, sizeof(char*) * (1000 + 1));

  for (CorNode* arrP = srcMap->value.head; arrP != NULL; )
  {
    int idN = 0;

    for (; (arrP != NULL) && (idN < 1000); arrP = arrP->next)
    {
      bool local = false;

      for (CorNode* s = arrP->value.head; s != NULL; s = s->next)
      {
        if ((s->type == CorString) && (strcmp(s->value.s, "@none") == 0))
        {
          local = true;
          break;
        }
      }

      if (local == false)
        idV[idN++] = arrP->name;
    }

    if (idN == 0)
      continue;

    idV[idN] = NULL;

    DbQueryFilter filter = {0};
    CorNode*      heldP  = NULL;

    filter.idV      = idV;
    filter.unpaged  = true;
    filter.idsOnly  = true;

    if (timepointEntityQuery((Tenant*) corNgsild.tenantP, &filter, &heldP) != DB_OK)
      return false;

    srcMapStampLocalFrom(srcMap, heldP);
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// mapCandidatesMatch - the candidates of a new EntityMap of split entities that do not match the query, out
//
// With split entities the sources are asked without the query's filters - a part of an entity cannot be
// checked - so the ids they answer are only candidates (§ 9.6), and a candidate that does not match "shall be
// removed from the Entity map" (§ 7.4.2.4). Done here, once, before the map is frozen: each candidate is
// assembled as a page would assemble it (mapSliceAssemble), a hundred at a time, and the query's filters
// applied (applyResultFilters). Left to the pages, the map held every entity of the type: NGSILD-Results-Count
// was the number of candidates, whatever q said, and a page was cut from the candidates before q took most of
// it away - limit=1 with a match further on was an empty page (#523).
//
// Only under a filter a source was not given - q, scopeQ, a geo-query: the type alone is the candidates'
// own selector, and a map of the type was not assembled entity by entity before a page asked for it.
//
static bool mapCandidatesMatch(LdEntityMap* mapP, CorNode* arrayP, CorNode* srcMap)
{
  if ((corNgsild.qExpr == NULL) && (corNgsild.scopeExpr == NULL) && (corNgsild.geoRel == NULL))
    return true;

  Tenant*      tP       = (Tenant*) corNgsild.tenantP;
  const char*  ownAlias = ldCsourceAliasForTenant(tP->name, &corRest.kalloc);
  const int    chunk    = 100;
  CorNode*     candV[100];
  LdEntityMapEntry  entryV[100];
  LdEntityMapEntry* sliceV[100];
  CorNode*     candP    = arrayP->value.head;

  while (candP != NULL)
  {
    int n = 0;

    //
    // The next hundred candidates as map entries: the id and the places it is in, as entityMapFill records them
    //
    for (; (candP != NULL) && (n < chunk); candP = candP->next)
    {
      CorNode* idP = corTreeLookup(candP, "id");

      if ((idP == NULL) || (idP->type != CorString))
        continue;

      CorNode*     srcArr = (srcMap != NULL) ? corTreeLookup(srcMap, idP->value.s) : NULL;
      int          srcN   = 0;
      const char** srcV;

      if ((srcArr != NULL) && (srcArr->type == CorArray))
        for (CorNode* sP = srcArr->value.head; sP != NULL; sP = sP->next)
          srcN++;

      srcV = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * (srcN + 2));
      if (srcN == 0)
        srcV[srcN++] = "@none";
      else
      {
        srcN = 0;
        for (CorNode* sP = srcArr->value.head; sP != NULL; sP = sP->next)
          if (sP->type == CorString)
            srcV[srcN++] = sP->value.s;
      }
      srcV[srcN] = NULL;

      entryV[n].entityId    = idP->value.s;
      entryV[n].sourceIdV   = (char**) srcV;
      entryV[n].sourceCount = srcN;
      entryV[n].next        = NULL;
      sliceV[n]             = &entryV[n];
      candV[n]              = candP;
      n++;
    }

    if (n == 0)
      break;

    //
    // Assembled and filtered; a candidate whose entity did not survive leaves the candidates
    //
    CorNode** mergedV = mapSliceAssemble(mapP, sliceV, n, ownAlias, NULL);

    if (mergedV == NULL)
      return false;

    CorNode*  matchesP = corTreeArray(corRest.kallocP, NULL);

    for (int i = 0; i < n; i++)
      if (mergedV[i] != NULL)
        corTreeChildAdd(matchesP, mergedV[i]);

    applyResultFilters(matchesP);

    for (int i = 0; i < n; i++)
    {
      bool kept = false;

      for (CorNode* mP = matchesP->value.head; (mP != NULL) && (kept == false); mP = mP->next)
        kept = (mP == mergedV[i]);

      if (kept == false)
        corTreeChildRemove(arrayP, candV[i]);
    }
  }

  return true;
}



#if COR_FEATURE_AUTO_ENTITY_MAP
// -----------------------------------------------------------------------------
//
// autoEntityMapEligible - may this query get an EntityMap the client did not ask for? (roadmap § 13)
//
// EntityMaps exist to make pagination possible: a page is a slice of the frozen set of matching
// entities, each fetched from where the map says it lives - in a distributed query the only way to
// paginate at all (no offset/limit forwarded to the sources), and locally the only way a query on
// changing values (q=speed>20 over moving vehicles) keeps its pages consistent.
//
// So: a GET /entities whose first page (offset 0) is about to be answered - not count-only, not on
// a map already, and not under orderBy: ordering by attribute VALUES needs the values frozen, which
// is a Snapshot, not an EntityMap. Nor when the maps' memory is off (--entityMapMemory 0), or an
// automatic map of this very request did not fit in it (entityMapAutoOff).
//
static bool autoEntityMapEligible(bool brokerPaginates)
{
  Tenant* tP = (Tenant*) corNgsild.tenantP;

  if (autoEntityMaps == AutoEntityMapsNone)                           return false;
  if (ldEntityMapMaxBytes <= 0)                                       return false;
  if (corRest.in.verb != CorVerbGet)                                  return false;
  if ((tP == NULL) || (tP->entityMapStoreP == NULL))                  return false;
  if (corNgsild.entityMapCreate || corNgsild.entityMapOnly)           return false;
  if (corNgsild.entityMapId != NULL)                                  return false;
  if (corNgsild.entityMapAutoOff)                                     return false;
#if COR_FEATURE_TIMEPOINT
  if (corNgsild.timepoint)                                            return false;   // a map's later pages read today's entities
#endif
  if (brokerPaginates)                                                return false;
  if ((corNgsild.limit <= 0) || (corNgsild.offset != 0))              return false;

  return true;
}



// -----------------------------------------------------------------------------
//
// autoEntityMapRound2 - a distributed query found to be more than one page: create its EntityMap
//
// The query runs again as ?entityMap=true would run it - the local ids and each source's own
// EntityMap (GET /entityMaps), the map made of them, the first page served from it - except that it
// answers 200 and the map is the broker's own (LdEntityMap.automatic). What the first round put in
// the response headers (an NGSILD-Warning) is not this answer's: the second round says it again.
//
static bool autoEntityMapRound2(int headerCount)
{
  corRest.out.headerCount   = headerCount;
  corNgsild.entityMapCreate = true;
  corNgsild.entityMapAuto   = true;

  return queryEntities(NULL);
}



// -----------------------------------------------------------------------------
//
// autoEntityMapLocal - a local query whose first page has more after it: freeze its set of matches
//
// The page itself is the one already fetched - the store's order (creation order) is the map's
// order, so it is the map's first slice. The map is only the ids of every match (the same filter,
// DbQueryFilter.idsOnly), all of them "@none". NULL when it was not made - the store failed, or the
// map does not fit in the maps' memory: the query then pages as it would without automatic maps.
//
static LdEntityMap* autoEntityMapLocal(DbQueryFilter* pageFilterP)
{
  Tenant*           tP     = (Tenant*) corNgsild.tenantP;
  LdEntityMapStore* storeP = (LdEntityMapStore*) tP->entityMapStoreP;
  DbQueryFilter     f      = *pageFilterP;
  CorNode*          idsP   = NULL;

  f.idsOnly    = true;
  f.unpaged    = true;
  f.limit      = 0;
  f.offset     = 0;
  f.count      = false;
  f.totalCount = 0;
  f.maxBytes   = 0;
  f.budgetHit  = false;

  if ((timepointEntityQuery(tP, &f, &idsP) != DB_OK) || (idsP == NULL))
  {
    COR_W("automatic EntityMap: the query for the ids of the matching entities failed - the query pages without one");
    return NULL;
  }

  //
  // No purge of the expired maps here - it walks the store under its write lock, and this runs on
  // every query of more than one page. An expired map is not found (ldEntityMapLookup) and its
  // memory goes when the maps' memory is needed (ldEntityMapAdmit purges then).
  //
  LdEntityMap* mapP = ldEntityMapCreate(storeP, 5ULL * 60 * 1000000000ULL, tP);

  if (mapP == NULL)
    return NULL;

  mapP->automatic = true;

  entityMapFill(mapP, idsP, NULL, NULL);

  if (ldEntityMapAdmit(storeP, mapP) == false)
  {
    ldEntityMapUnpin(mapP);         // the caller's pin - the last reference: it is freed
    return NULL;
  }

  ldEntityMapRequestPin(mapP);      // held till the request ends
  return mapP;
}
#endif



// -----------------------------------------------------------------------------
//
// getEntities -
//
bool getEntities(void)
{
  //
  // Cross-parameter validation (limit=0 requires count, etc.) — must run
  // before any per-branch logic so a bad URL param can't get acted on.
  //
  if (ldParamsValidate())
    return true;

  if (geopropertyAnyRefused(corNgsild.geoproperty, false))
    return true;

  // ?pageAfter / ?pageBefore - a page from a position (PagePosition)
  PagePosition pos      = { 0, NULL, false };
  bool         posError = false;
  bool         posGiven = pagePositionGet(&pos, &posError);

  if (posError)
    return true;

  // geo+json: protect the geometry GeoProperty through the member projection.
  geoJsonGeomProtectSetup();

  //
  // TS 104-176 § 6.4.9 / § 7.9.2 — snapshot-aware read. NGSILD-Snapshot header
  // routes the query to the named snapshot's frozen entity store and
  // forces local-only behaviour (no distop forwarding).
  //
  {
    bool seen = false;
    LdSnapshotCacheItem* snapItem = ldSnapshotItemFromHeader(&seen);
    if (seen)
    {
      if (snapItem == NULL) return true;            // 404 raised by helper

      if (posGiven)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Page Position", "%s: a position with NGSILD-Snapshot - a Snapshot pages by offset", pos.before ? "pageBefore" : "pageAfter");
        return true;
      }

      return snapshotGetEntities(snapItem);
    }
  }

  //
  // The NGSILD-EntityMap request header - the alternative to ?entityMap=<id> - is read before the
  // parameters are validated (tenantPreServiceHook, ldEntityMapRequestHeader): corNgsild.entityMapId
  // holds whichever form named the map.
  //
  //
  // EntityMap-based pagination — separate flow, dedicated helper.
  //
  if (corNgsild.entityMapId != NULL)
    return entityMapPaginate();

  //
  // § 10.4.3.4: too-wide-query rejection. At least one of the clause's
  // CLOSED list must be supplied - type / attrs / q / GeoQuery / local.
  // An explicit list of entity ids reads like the narrowest query there
  // is, but the clause says in prose that identifiers alone are not
  // enough, and ETSI 019_03_05 / 021_24 assert the 400. ?entityMap=
  // bypasses (paginating an already-bounded map).
  //
  if (corNgsild.entityMapId == NULL)
  {
    bool hasType   = (corNgsild.typeV != NULL || corNgsild.typeExpr != NULL);
    bool hasAttrs  = (corNgsild.attrsV != NULL);
    bool hasQ      = (corNgsild.qExpr != NULL);
    bool hasGeo    = (corNgsild.georel != NULL);
    bool isLocal   = corNgsild.local;
    if (!hasType && !hasAttrs && !hasQ && !hasGeo && !isLocal)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Query Too Broad",
              "too wide query: at least one of type, attrs, q, georel, or local must be supplied (§ 10.4.3.4)");
      return true;
    }
  }

  //
  // § 7.7 / § 10.4 — a q sub-query over a Relationship (q=rel{...}) FOLLOWS
  // the link, and that follow-depth is bounded by joinLevel (default 1). A q
  // nested deeper than joinLevel cannot be evaluated → BadRequestData. (The
  // spec ties joinLevel to `join`; applying the same limit to a q sub-query is
  // our reading — spec-doubt #104.)
  //
  {
    int qDepth = (corNgsild.qExpr != NULL) ? corNgsild.qExpr->linkedDepth : 0;
    int jLevel = (corNgsild.joinLevel > 0) ? corNgsild.joinLevel : 1;
    if (qDepth > jLevel)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Query",
              "q linked sub-query nests %d level(s) deep, exceeding joinLevel %d", qDepth, jLevel);
      return true;
    }
  }

  return queryEntities(posGiven ? &pos : NULL);
}



// -----------------------------------------------------------------------------
//
// attrsSelection - the deprecated `attrs` (§ 7.3.3) as the store's selection: an entity with none of the listed
// attributes does not match - an existence term per attribute, in OR, AND the query's own q. The store selects
// before it cuts the page; selected after the page was cut (the projection below), an entity with one of them past
// the first page was lost: `?attrs=A` answered [] while A was on the 21st entity.
//
LdQNode* attrsSelection(LdQNode* qP, char** attrsV, CorAlloc* kaP)
{
  int n = 0;

  while (attrsV[n] != NULL)
    n++;

  if (n == 0)
    return qP;

  LdQNode* orP = (LdQNode*) corAlloc(kaP, sizeof(LdQNode));

  memset(orP, 0, sizeof(LdQNode));
  orP->type              = LdQOrNode;
  orP->group.childV      = (LdQNode**) corAlloc(kaP, n * sizeof(LdQNode*));
  orP->group.count       = n;
  orP->group.allocated   = n;

  for (int ix = 0; ix < n; ix++)
  {
    LdQNode* termP = (LdQNode*) corAlloc(kaP, sizeof(LdQNode));

    memset(termP, 0, sizeof(LdQNode));
    termP->type           = LdQTermNode;
    termP->term.attr      = attrsV[ix];               // expanded, as a q term's
    termP->term.op        = LdQExists;
    termP->term.valueType = LdQNoValue;
    orP->group.childV[ix] = termP;
  }

  if (qP == NULL)
    return orP;

  LdQNode* andP = (LdQNode*) corAlloc(kaP, sizeof(LdQNode));

  memset(andP, 0, sizeof(LdQNode));
  andP->type            = LdQAndNode;
  andP->group.childV    = (LdQNode**) corAlloc(kaP, 2 * sizeof(LdQNode*));
  andP->group.childV[0] = qP;
  andP->group.childV[1] = orP;
  andP->group.count     = 2;
  andP->group.allocated = 2;
  andP->linkedDepth     = qP->linkedDepth;

  return andP;
}



// -----------------------------------------------------------------------------
//
// queryEntities - the query itself, once the request is known to be one (getEntities)
//
// Runs a second time for an AUTOMATIC EntityMap of a distributed query (autoEntityMapRound2): the
// first run found the answer to be more than one page, the second freezes it.
//
static bool queryEntities(PagePosition* posP)
{
  //
  // Geo-query inter-parameter validation lives in ldParamsValidate now —
  // hoisted so /csourceRegistrations (and every other query route) shares
  // the identical checks and messages.
  //

  //
  // Build query filter from URL params
  //
  DbQueryFilter filter = {0};

  filter.idV           = corNgsild.idV;
  filter.idPattern     = corNgsild.idPattern;
  filter.selectorV     = corNgsild.selectorV;       // a POST Query's EntitySelectors, several: one of them matches
  filter.selectorCount = corNgsild.selectorCount;
  filter.typeV         = corNgsild.typeV;
  filter.typeExpr      = corNgsild.typeExpr;
  filter.scopeExpr     = corNgsild.scopeExpr;
  // The storage layer can only evaluate "layer 0" of the q — a § 7.2.3 linked
  // sub-query (q=rel{...}) needs the broker to follow the link (distops). Hand
  // the DB the linked-stripped tree so it returns an inclusive candidate set;
  // applyLinkedQPostFilter then resolves the linked layers against corNgsild.qExpr.
  filter.qExpr     = (corNgsild.qExpr != NULL && corNgsild.qExpr->linkedDepth > 0)
                     ? ldQStripLinked(corNgsild.qExpr, &corRest.kalloc)
                     : corNgsild.qExpr;

  // the deprecated attrs selects (unless pick / omit project): by the store, before the page is cut
  if ((corNgsild.attrsV != NULL) && (corNgsild.pickV == NULL) && (corNgsild.omitV == NULL))
    filter.qExpr = attrsSelection(filter.qExpr, corNgsild.attrsV, &corRest.kalloc);
  filter.geoRel      = corNgsild.geoRel;
  filter.geometry    = corNgsild.geometry;
  filter.coordinates = corNgsild.coordinates;
  filter.geoproperty = corNgsild.geoproperty ? corNgsild.geoproperty : corLdExpand(corNgsild.contextP, "location", &corRest.kalloc, NULL, NULL);
  //
  // orderBy and DB-side pagination are mutually exclusive (§ 7.6).
  //
  // The DB orders by createdAt/_id - the total order pagination needs - and
  // ldOrderSort re-orders what comes back. Push limit down as well and the DB
  // picks the first N IN CREATION ORDER and the broker then sorts THOSE, which
  // is not the first N by orderBy. `?orderBy=name&limit=5` over 30 entities
  // created in reverse alphabetical order returned the five OLDEST, sorted -
  // the last page's worth of content on the first page, with a 200.
  //
  // So when orderBy is present the broker paginates: the DB returns every
  // match, ldOrderSort orders it, orderBySkip applies the offset and
  // ldPaginationTrim the limit. That costs materialising the whole matching
  // set, which is the price of a correct page - there is no third option.
  // Either the store orders and paginates, or whoever orders sees everything.
  //
  // count goes down as false in that case, and NOT because the count is
  // unwanted: `limit == 0 && count` is how the mongoc plugin is told
  // count-only-no-entities, so asking for both here would return a count and
  // no entities. It is not needed either way - the broker is holding the
  // complete result set and can count it (see brokerTotal below).
  //
  bool brokerPaginates = (corNgsild.orderByV != NULL) && (corNgsild.orderByCount > 0);

  //
  // An EntityMap is being created (?entityMap=true, /entityMaps, or the broker's own - autoEntityMap*):
  // it freezes the whole matching SET, so the store is asked for every match - and for nothing but
  // their ids (DbQueryFilter.idsOnly): the map holds ids, the pages fetch the entities. Except under
  // orderBy, where the broker orders the full entities before it freezes their order.
  //
  bool idsOnly = corNgsild.entityMapCreate && !brokerPaginates;

  filter.unpaged  = brokerPaginates || idsOnly;
  filter.limit    = filter.unpaged ? 0 : ((corNgsild.limit > 0) ? corNgsild.limit + 1 : 0);
  filter.offset   = filter.unpaged ? 0 : corNgsild.offset;
  filter.count    = filter.unpaged ? false : corNgsild.count;
  filter.idsOnly  = idsOnly;

  //
  // A page from a position (?pageAfter / ?pageBefore - PagePosition): the store reads from it, no
  // offset. The count of the query (count=true) is the whole query's, not what follows the position:
  // counted on its own, below.
  //
  if ((posP != NULL) && (corNgsild.limit > 0))
  {
    filter.seekId        = posP->id;
    filter.seekCreatedAt = posP->createdAt;
    filter.seekBefore    = posP->before;
    filter.count         = false;
  }

#if COR_FEATURE_RESPONSE_BUDGET
  //
  // The byte budget (--maxResponseSize): the store stops fetching before the
  // entity that would pass it. A second bound beside limit, not a value of it.
  // Not for the ids of an EntityMap: what bounds those is the maps' memory (--entityMapMemory).
  //
  filter.maxBytes = idsOnly ? 0 : responseBudgetBytes;
#endif

#if COR_FEATURE_AUTO_ENTITY_MAP
  //
  // Whether this query may get an EntityMap the client did not ask for (roadmap § 13) - decided
  // once the first page shows there is more than one (autoEntityMapLocal, autoEntityMapRound2).
  //
  bool autoEligible = (posP == NULL) && autoEntityMapEligible(brokerPaginates);
  int  headerCount  = corRest.out.headerCount;    // what a second round (autoEntityMapRound2) starts over from
#endif

  //
  // § 7.6.2.2 sort-by-distance: an orderBy "<geoprop>;dist-asc|dist-desc" term
  // ranks entities by distance from ?orderFrom to <geoprop>. It needs orderFrom, the
  // coordinates of the reference geometry - of the type ?orderGeometry names, Point
  // when absent (ldParamsValidate has checked the pair). The plugin computes each
  // entity's geoDistance and orders geo-bearing entities first.
  //
  for (int i = 0; i < corNgsild.orderByCount; i++)
  {
    if (!corNgsild.orderByV[i].byDistance)
      continue;

    if (corNgsild.orderFrom == NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid orderBy",
              "orderBy dist-asc/dist-desc requires the orderFrom parameter (in a Query: ordering.coordinates)");
      return true;
    }

    filter.distGeoproperty = (corNgsild.orderByV[i].pathSegN > 0) ? corNgsild.orderByV[i].pathSegV[0] : NULL;
    filter.distFrom        = corNgsild.orderFrom;
    filter.distGeometry    = corNgsild.orderGeometry;
    filter.distDesc        = (corNgsild.orderByV[i].dir == LdOrderDesc);
    break;  // a single dist term drives the ranking
  }

  //
  // Determine split-entities mode: per-request param overrides global setting.
  // Split mode only activates when registrations actually match (checked below).
  //
  bool splitModeSetting = corNgsild.splitEntitiesSet ? corNgsild.splitEntitiesVal : ldSplitEntities;

  //
  // Whether the response can show a createdAt / modifiedAt below the entity, or anything here reads one: if
  // neither, the store need not put back the times it keeps in a form of its own (DbQueryFilter.noAttrTimes) - the
  // render strips them (ldStripSysAttrs). Not with ?sysAttrs, an order the broker sorts by, a linked q or a join
  // (evaluated here, after the store), and not with Context Sources to merge (ldDistMerge compares the instances'
  // modifiedAt): the tenant has no registration NOW - and the query is then answered as one that came before any
  // registration, the distributed part skipped below, so a registration created meanwhile cannot meet a copy
  // without its times.
  //
  Tenant* qTenantP   = (Tenant*) corNgsild.tenantP;
  bool    noRegs     = (qTenantP == NULL) || (qTenantP->regCacheP == NULL) || (((LdRegCache*) qTenantP->regCacheP)->itemList == NULL);
  bool    noDistPart = (corNgsild.local == true) || noRegs;

  filter.noAttrTimes = (corNgsild.sysAttrs == false)                                                           &&
                       (corNgsild.format != LdFormatTemporalValues) && (corNgsild.format != LdFormatAggregatedValues) &&
                       (brokerPaginates == false)                                                              &&
                       ((corNgsild.qExpr == NULL) || (corNgsild.qExpr->linkedDepth == 0))                     &&
                       (corNgsild.join == NULL)                                                                &&
                       (noDistPart == true);

  //
  // Query the local database (full filters for now — re-queried without
  // filters if split mode activates below)
  //
  CorNode* arrayP = NULL;
  int     r      = timepointEntityQuery((Tenant*) corNgsild.tenantP, &filter, &arrayP);

  if (r != DB_OK)
  {
    // Plugin filled in filter.err* on the way out. Surface to the
    // client as a ProblemDetails with the storage-layer wording.
    if (filter.errStatus != 0)
      ldError(filter.errStatus, filter.errType, filter.errTitle, "%s", filter.errDetail);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error querying entities");
    return true;
  }

#if COR_FEATURE_RESPONSE_BUDGET
  //
  // The budget spent: a shorter page (the Link header below says where it
  // stopped) - unless not even the first entity fitted, or this query needs the
  // whole matching set (orderBy orders it before paginating, an EntityMap
  // freezes it), where a part of it would be a wrong answer.
  //
  if (responseBudgetRefused(&filter, arrayP, brokerPaginates))
    return true;

  // Where the store stopped, before anything is filtered out of the page (only read when the budget ended it)
  int budgetFetched = filter.budgetHit ? responseBudgetFetched(arrayP) : 0;
#endif

  //
  // Position links (?pageAfter / ?pageBefore, PagePosition) - for a query in the default order that
  // the store can page by position and that the client does not page by offset itself. Whether they
  // are used is decided at the links (a local query only); what they need is taken here, from the
  // entities AS FETCHED - before anything is filtered out of the page, or a position would point at
  // an entity that is not where the next page starts:
  //
  //   pageFirstP / pageLastP   the first and the last entity of the page
  //   pageExtraP               the one fetched past `limit` (the store is asked for limit + 1): it
  //                            says there is more, and is not on the page
  //   pageMore                 more after the page (pageAfter, or a first page) / before it (pageBefore)
  //
  // pageBefore: the store gives the `limit` + 1 nearest the position first - turned around here.
  //
  bool     seekable   = filter.seekable && !brokerPaginates && !idsOnly && (corNgsild.limit > 0) &&
                        ((corRest.in.uriParamMask & LD_PARAM_OFFSET) == 0) && (filter.distGeoproperty == NULL) &&
                        ((filter.geoRel == NULL) || (filter.geoRel->rel != LdGeoNear));
  CorNode* pageFirstP = NULL;
  CorNode* pageLastP  = NULL;
  CorNode* pageExtraP = NULL;
  bool     pageMore   = false;

  if ((posP != NULL) && (filter.seekable == false))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Page Position", "%s: the database plugin does not page by position",
            posP->before ? "pageBefore" : "pageAfter");
    return true;
  }

  if (seekable && (arrayP != NULL))
  {
    int n = arrayLength(arrayP);

    if ((posP != NULL) && posP->before)
    {
      CorNode* prevP = NULL;
      CorNode* eP    = arrayP->value.head;

      arrayP->value.tail = eP;                     // a singly linked list, turned around in place

      while (eP != NULL)
      {
        CorNode* nextP = eP->next;

        eP->next = prevP;
        prevP    = eP;
        eP       = nextP;
      }

      arrayP->value.head = prevP;

      if (n > corNgsild.limit)
        pageExtraP = arrayP->value.head;           // the farthest from the position
    }
    else if (n > corNgsild.limit)
    {
      int ix = 0;
      for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next, ix++)
      {
        if (ix == corNgsild.limit)
          pageExtraP = eP;
      }
    }

    pageMore = (pageExtraP != NULL) || filter.budgetHit;

    for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    {
      if (eP == pageExtraP)
        continue;

#if COR_FEATURE_AUTH
      //
      // A position names an entity in the Link header: never one the request may not read (it is left out
      // of the page further down) - the visible ones bound the page, and paging on from them is the same
      //
      if (authEntityWanted() == true)
      {
        CorNode* idP = corTreeLookup(eP, "id");

        if ((idP == NULL) || (idP->type != CorString) || (authEntityTreeAllowed(idP->value.s, corTreeLookup(eP, "type"), true, NULL) == false))
          continue;
      }
#endif

      if (pageFirstP == NULL)
        pageFirstP = eP;
      pageLastP = eP;
    }

    //
    // count=true: the count of the whole query, not of what follows the position
    //
    if ((posP != NULL) && corNgsild.count)
    {
      DbQueryFilter countFilter = filter;
      CorNode*      dummyP      = NULL;

      countFilter.seekId = NULL;
      countFilter.count  = true;
      countFilter.limit  = 0;
      countFilter.offset = 0;

      if (timepointEntityQuery((Tenant*) corNgsild.tenantP, &countFilter, &dummyP) != DB_OK)
      {
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error counting entities");
        return true;
      }

      filter.totalCount = countFilter.totalCount;
    }
  }

  //
  // § 5.2.4 transient Entities: drop any whose entity-level expiresAt has
  // passed and queue them for deletion once the response is out. Done here,
  // before localQueryEmpty / pagination / the distributed merge, so an expired
  // Entity is invisible to every one of them. The DB query deliberately does
  // not filter on expiresAt — the rows have to reach RAM to be noticed.
  //
#if COR_FEATURE_AUTO_ENTITY_MAP
  // Whether the store had more than a page of local matches (it was asked for limit + 1) - before anything leaves the page
  bool localMore = (autoEligible == true) && ((arrayLength(arrayP) > corNgsild.limit) || (filter.budgetHit == true));
#endif

  //
  // An id is all the store returned for an EntityMap (idsOnly) - nothing an expiresAt could be read
  // from. The pages fetch the entities, and drop an expired one (entityMapServe).
  //
  if (idsOnly == false)
    dbExpiredEntityFilter((Tenant*) corNgsild.tenantP, arrayP, filter.qExpr);

  // § 6.4.7.2: whether the LOCAL query came back empty (before any
  // distributed merge / post-filter touches arrayP). An empty local page
  // with a positive offset is the offset-past-the-end case handled below.
  bool localQueryEmpty = (arrayP == NULL || arrayP->value.head == NULL);
  bool distForwarded   = false;

  //
  // count=true on a distributed query (NGSILD-Results-Count): the matches of the Context Sources count
  // too. Split entities: the matches are the entities assembled here and filtered after assembly -
  // their number. Otherwise the sources are asked the query as it is, count=true included: each
  // source's NGSILD-Results-Count (the entities it answered, when it sends none) is added to the local
  // count, less every entity the answers showed in more than one place.
  //
  bool    splitQuery  = false;       // the query was forwarded in split mode
  int64_t localTotal  = filter.totalCount;
  int64_t sourceTotal = 0;           // Σ of the sources' counts (non-split forward)
  int64_t seenTwice   = 0;           // a source's entity already in the result: counted once

  if (brokerPaginates)
    localTotal = arrayLength(arrayP);   // orderBy: the store did not count - it returned every local match
#if COR_FEATURE_AUTO_ENTITY_MAP
  int  forwardedN      = 0;        // the Context Sources the query was forwarded to
  bool sourceMore      = false;    // one of them may have more than the page it answered
#endif

  //
  // Source-provenance map (§ 5.2.6.5.5) — built only when an EntityMap is
  // being created. Each entityId maps to the list of sources that
  // contributed to it: "@none" for local, a CSR regId otherwise. Without
  // this, paged follow-up via ?entityMap=<id> cannot route to the right
  // source for a given entity.
  //
  CorNode* srcMap = corNgsild.entityMapCreate ? corTreeObject(corRest.kallocP, NULL) : NULL;

  //
  // The local entities of an id-only fetch are NOT stamped: an entity absent from srcMap is "@none"
  // (entityMapFill), and stamping every local id - each a linear srcMap lookup - was quadratic in
  // the size of the set, which for a map is the whole matching set.
  //
  if (idsOnly == false)
    srcMapStampLocalFrom(srcMap, arrayP);

  //
  // The same reason for the dedup of the sources' candidates against the local ones: by id, hashed
  // (idHashGet), not a walk of the array per candidate.
  //
  CorHashTable* idHashP = NULL;

  // Linked-maps tracker (§ 14.5.4) — CorObject keyed by CSR regId, value =
  // remote EntityMap id. Populated as each per-CSR forward returns its
  // own EntityMap; flushed into mapP after the local map is created.
  CorNode* linkedMapsTracker = corNgsild.entityMapCreate ? corTreeObject(corRest.kallocP, NULL) : NULL;

  //
  // Distributed query: if registrations match and ?local=true is not set,
  // forward to matching CSRs and merge results.
  //
  // No-split mode: forward full query, merge + dedup
  // Split mode:    forward without filters, merge all attrs per entity,
  //                then apply filters post-assembly
  //
  if ((corNgsild.local == false) && (filter.noAttrTimes == false))   // noAttrTimes: no registration when the store was asked
  {
    Tenant*           tP    = (Tenant*) corNgsild.tenantP;
    LdRegCacheItem**  matchV = NULL;
    int               matchN = 0;
    bool              splitMode = false;  // only true if splitModeSetting AND regs match

    // Match all four CSR modes with per-RegistrationInfo dispatch.
    // Each info entry is a separate (type, attr-set) coverage unit.
    // Processing order per § 9.3.4: exclusive → redirect → inclusive → auxiliary.
    //
    if (tP != NULL && tP->regCacheP != NULL)
    {
      LdRegMode modes[] = { LdRegModeExclusive, LdRegModeRedirect, LdRegModeInclusive, LdRegModeAuxiliary };
      const char* ownAlias = ldCsourceAliasForTenant(tP->name, &corRest.kalloc);
      char**      pickWanted = computeWantedAttrs(&corRest.kalloc);

      //
      // Phase 1 — match all 4 modes up front. First match triggers split-mode
      // activation (one-shot local re-query without filters). Then build per-CSR
      // forwarded URLs; phase 2 fires them all concurrently via ldDistOpSendMulti;
      // phase 3 walks results in mode order so dedup + split-mode merge match the
      // pre-existing sequential semantics.
      //
      LdRegCacheItem** modeMatchV[4] = { NULL, NULL, NULL, NULL };
      int              modeMatchN[4] = { 0, 0, 0, 0 };
      int              totalMatch     = 0;
      for (int m = 0; m < 4; m++)
      {
        // Prune the fan-out by the query's selectors: id/idPattern (never split
        // across sources) AND the entity type — for every mode except auxiliary
        // (gap-filler, queried broadly). Same as the temporal query path. This
        // is the spec-compliant behavior: a query must carry type/q/etc
        // (§ 10.4.3.4), so we honour the type and forward only to type-matching
        // sources. Pinned-id registrations that cannot provide any queried id
        // are excluded; regs constrained only by idPattern always match a query
        // ?idPattern= (regex-vs-regex is not computable — ETSI agreement).
        //
        // ACCEPTED LIMITATION (pending an ETSI clarification KZ is driving): a
        // MULTI-TYPE entity whose attributes are split across sources that each
        // register only a SUBSET of its types loses the other-typed source's
        // attributes (a {type:A} source holding an attr of an A+B entity is not
        // reached by a ?type=B query). The only spec-clean completion is a
        // second id-list query to the type-complement sources — deferred until
        // the spec direction is settled (it may instead become type-scoped
        // views, making completion unnecessary). Earlier this skipped the type
        // prune entirely in split mode to avoid the loss, but that over-forwarded
        // every typed query to all tenant registrations (waste + leaking the
        // query/filters to sources that don't serve the type).
        modeMatchN[m] = ldRegCacheMatchForQuery((LdRegCache*) tP->regCacheP,
                                                corNgsild.idV, corNgsild.idPattern,
                                                (modes[m] == LdRegModeAuxiliary) ? NULL : corNgsild.typeV,
                                                modes[m], &modeMatchV[m]);
        totalMatch += modeMatchN[m];
      }

      // Registrations contribute → the result is no longer purely local,
      // so the offset-past-end clamp below does not apply (it has no single
      // result-set size N to clamp against).
      distForwarded = (totalMatch > 0);

      //
      // A position (?pageAfter / ?pageBefore) is one in THIS broker's store: the links of a query that
      // Context Sources answer too do not give one. A query that got registrations since its first page:
      // its pages start over.
      //
      if (distForwarded && (posP != NULL))
      {
        for (int m = 0; m < 4; m++)
          if (modeMatchV[m] != NULL) free(modeMatchV[m]);
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Page Position",
                "%s: a position pages a local query, and this one is distributed (registrations match) - start over from its first page",
                posP->before ? "pageBefore" : "pageAfter");
        return true;
      }

      if (totalMatch > 0 && splitModeSetting)
      {
        splitMode  = true;
        splitQuery = true;
        DbQueryFilter splitFilter = {0};
        splitFilter.idV           = filter.idV;
        splitFilter.idPattern     = filter.idPattern;
        splitFilter.selectorV     = filter.selectorV;
        splitFilter.selectorCount = filter.selectorCount;
        splitFilter.limit         = 1000000;

        if (idsOnly)
        {
          //
          // The candidates of an EntityMap (§ 9.6: "in the case of split Entities, Entity Maps initially
          // only store candidate Entities"): the local entities of the queried type - as the split
          // forward asks the sources for theirs - their ids only, every one of them. A local part of an
          // entity of another type is not lost: every candidate a source holds is looked for here too
          // (srcMapAddLocalToRemote, after the forwards).
          //
          splitFilter.typeV    = filter.typeV;
          splitFilter.typeExpr = filter.typeExpr;
          splitFilter.limit    = 0;
          splitFilter.unpaged  = true;
          splitFilter.idsOnly  = true;
        }
#if COR_FEATURE_RESPONSE_BUDGET
        else
          splitFilter.maxBytes = responseBudgetBytes;
#endif
        arrayP = NULL;

        if (timepointEntityQuery((Tenant*) corNgsild.tenantP, &splitFilter, &arrayP) != DB_OK)
        {
          for (int m = 0; m < 4; m++)
            if (modeMatchV[m] != NULL) free(modeMatchV[m]);
          ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error querying entities");
          return true;
        }
#if COR_FEATURE_RESPONSE_BUDGET
#if COR_FEATURE_AUTO_ENTITY_MAP
        //
        // More local entities than the budget holds at once: not a refusal when the query can have an
        // EntityMap - the pages then fetch them a slice at a time.
        //
        if ((autoEligible == true) && (splitFilter.budgetHit == true))
        {
          for (int m = 0; m < 4; m++)
            if (modeMatchV[m] != NULL) free(modeMatchV[m]);
          return autoEntityMapRound2(headerCount);
        }
#endif
        // Every local entity with these ids, assembled with the sources' parts - a part of it is a wrong answer
        if (responseBudgetRefused(&splitFilter, arrayP, true))
        {
          for (int m = 0; m < 4; m++)
            if (modeMatchV[m] != NULL) free(modeMatchV[m]);
          return true;
        }
        filter.budgetHit = false;   // the page is cut from all of them now, by limit alone
#endif
        if (idsOnly == false)
          srcMapStampLocalFrom(srcMap, arrayP);
      }

      // baseQs is per-CSR (alias-bearing params are compacted via ldDistOpForwardContext)
      // so it gets computed inside the loop now.

      int                  itemCap = totalMatch;
      LdDistOpBatchItem*   items   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, totalMatch * sizeof(LdDistOpBatchItem));
      memset(items, 0, totalMatch * sizeof(LdDistOpBatchItem));

      // § 9.2 operations: a CSR may support queryEntity (GET /entities),
      // queryBatch (POST /entityOperations/query), both, or neither.
      // Prefer mirroring the incoming form; fall back to the other; skip
      // CSRs that support neither query op.
      bool incomingBatch = (corRest.in.verb == CorVerbPost);
      LdDistOpBatchResult* results = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, totalMatch * sizeof(LdDistOpBatchResult));
      int                  itemCount = 0;
      memset(results, 0, totalMatch * sizeof(LdDistOpBatchResult));

      for (int m = 0; m < 4; m++)
      {
        for (int i = 0; i < modeMatchN[m]; i++)
        {
          LdRegCacheItem* csr   = modeMatchV[m][i];
          const char*     regId = (csr->regId != NULL) ? csr->regId : "<no id>";

          if (csr->endpoint == NULL)
          {
            COR_T(LdTRegMatch, "%s: matched, but NOT forwarded to: the registration has no endpoint", regId);
            continue;
          }
          if (ldDistOpCsrWouldLoop(csr, ownAlias)) continue;   // traces its own reason

          bool csrQE = ldRegOpSupported(csr, LdOpQueryEntities);
          bool csrQB = ldRegOpSupported(csr, LdOpBatchQuery);
          if (!csrQE && !csrQB)
          {
            COR_T(LdTRegMatch, "%s: matched, but NOT forwarded to: 'operations' covers neither queryEntity nor batch query", regId);
            continue;
          }
          bool postForward = incomingBatch ? csrQB : !csrQE;

          //
          // § 5.2.6.5.1 csf — the Context Source Filter selects which Context
          // Source Registrations may serve the query. It is matched against
          // the registration itself (its user-Properties), never against the
          // Entities; a registration we cannot inspect cannot satisfy it.
          //
          if (corNgsild.csfExpr != NULL)
          {
            if ((csr->regTree == NULL) || !ldEntityMatchQ(csr->regTree, corNgsild.csfExpr))
            {
              COR_T(LdTRegMatch, "%s: matched, but NOT forwarded to: the registration does not match csf '%s'", regId, corNgsild.csf);
              continue;
            }
          }

          //
          // geoproperty=* (any GeoProperty): no CSR is dropped by its geometry - the entities behind it may have
          // GeoProperties its location, observationSpace and operationSpace say nothing about; the source filters
          //
          if (corNgsild.geoRel != NULL && ((LdRegCache*) tP->regCacheP)->csrGeoMatchFunc != NULL && ldGeopropertyAny(corNgsild.geoproperty) == false)
          {
            const char* prop = corNgsild.geoproperty;
            CorNode* csrGeoP = csr->locationP;
            if (prop != NULL)
            {
              if (strcmp(prop, "observationSpace") == 0 ||
                  strcmp(prop, "https://uri.etsi.org/ngsi-ld/observationSpace") == 0)
                csrGeoP = csr->observationSpaceP;
              else if (strcmp(prop, "operationSpace") == 0 ||
                       strcmp(prop, "https://uri.etsi.org/ngsi-ld/operationSpace") == 0)
                csrGeoP = csr->operationSpaceP;
            }
            if (!((LdRegCache*) tP->regCacheP)->csrGeoMatchFunc(csrGeoP, corNgsild.geoRel,
                                                                 corNgsild.geometry, corNgsild.coordinates))
              continue;
          }

          int          unitN = 0;
          ForwardUnit* unitV = csrForwardUnits(csr, &unitN, &corRest.kalloc);
          if (unitN == 0)
          {
            COR_T(LdTRegMatch, "%s: matched, but NOT forwarded to: no part of the registration covers the query", regId);
            continue;
          }

          for (int u = 0; u < unitN; u++)
          {
          ForwardUnit* unitP     = &unitV[u];
          bool         skip      = false;
          const char*  pickParam = intersectAndPick(unitP->attrsV, pickWanted, &corRest.kalloc, &skip, ldDistOpForwardContext(csr));
          if (skip) continue;

          const char* baseQs = splitMode ? buildSplitForwardQueryString(ldDistOpForwardContext(csr), unitP->typeV, unitP->clientIds)
                                         : buildQueryString(ldDistOpForwardContext(csr), unitP->typeV, unitP->clientIds);
          int   bLen = strlen(baseQs), iLen = strlen(unitP->idParam), pLen = strlen(pickParam);
          char* fullQs = (char*) corAlloc(&corRest.kalloc, bLen + iLen + pLen + 1);
          strcpy(fullQs, baseQs);
          strcpy(fullQs + bLen, unitP->idParam);
          strcpy(fullQs + bLen + iLen, pickParam);

          if (itemCount >= itemCap)
          {
            LdDistOpBatchItem*   nItems   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, 2 * itemCap * sizeof(LdDistOpBatchItem));
            LdDistOpBatchResult* nResults = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, 2 * itemCap * sizeof(LdDistOpBatchResult));
            memset(nItems,   0, 2 * itemCap * sizeof(LdDistOpBatchItem));
            memset(nResults, 0, 2 * itemCap * sizeof(LdDistOpBatchResult));
            memcpy(nItems, items, itemCount * sizeof(LdDistOpBatchItem));
            items   = nItems;
            results = nResults;
            itemCap = 2 * itemCap;
          }

          if (postForward && !corNgsild.entityMapCreate)
          {
            // queryBatch form: POST /entityOperations/query with a § 5.2.6.5.1
            // Query body carrying the same selectors + projection as the
            // GET form's query string.
            // sysAttrs=true for the same reason the GET form carries it (see
            // buildSplitForwardQueryString): without modifiedAt on the
            // forwarded instances, § 8.5.3 rule 3 has nothing to compare.
            // It rides the URL, not the Query body - buildQueryBodyFromQs
            // maps only the § 5.2.6.5.1 body members and drops everything else.
            //
            // The page and the count ride the URL, as on the GET form - count and pagination are URL
            // parameters of the POST form too (TS 104-176 § 6.4.6, § 6.4.7.2) - except in split mode,
            // where every match is assembled here.
            //
            const char* path    = (splitMode || corNgsild.sysAttrs)
                                    ? "/ngsi-ld/v1/entityOperations/query?sysAttrs=true"
                                    : "/ngsi-ld/v1/entityOperations/query";
            int   baseLen = strlen(csr->endpoint);
            int   urlSize = baseLen + strlen(path) + 64;
            char* url     = (char*) corAlloc(&corRest.kalloc, urlSize);
            int   urlLen  = snprintf(url, urlSize, "%s%s", csr->endpoint, path);

            if (splitMode == false)
            {
              uint64_t given = corRest.in.uriParamMask;
              char     sep   = (strchr(path, '?') != NULL) ? '&' : '?';

              if (given & LD_PARAM_LIMIT)
              {
                corStrAppendf(url, urlSize, &urlLen, "%climit=%d", sep, corNgsild.limit);
                sep     = '&';
              }

              if (given & LD_PARAM_OFFSET)
              {
                corStrAppendf(url, urlSize, &urlLen, "%coffset=%d", sep, corNgsild.offset);
                sep     = '&';
              }

              if (corNgsild.count)
                snprintf(url + urlLen, urlSize - urlLen, "%ccount=true", sep);
            }

            const char* body = buildQueryBodyFromQs(fullQs, &corRest.kalloc);

            char shown[1024];
            COR_T(CtDistOpRequest, "forward: POST %s body=%s", corUriPasswordMask(url, shown, sizeof(shown)), body);
            items[itemCount].csr     = csr;
            items[itemCount].url     = url;
            items[itemCount].body    = body;
            items[itemCount].bodyLen = strlen(body);
            items[itemCount].hasVerb = true;
            items[itemCount].verb    = CorVerbPost;
            itemCount++;
            continue;
          }

          const char* path    = corNgsild.entityMapCreate ? "/ngsi-ld/v1/entityMaps?"
                                                         : "/ngsi-ld/v1/entities?";
          int   baseLen = strlen(csr->endpoint);
          int   pathLen = strlen(path);
          int   qsLen   = strlen(fullQs);
          char* url     = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + qsLen + 1);
          strcpy(url, csr->endpoint);
          strcpy(url + baseLen, path);
          strcpy(url + baseLen + pathLen, fullQs);

          char shown[1024];
          COR_T(CtDistOpRequest, "forward: GET %s", corUriPasswordMask(url, shown, sizeof(shown)));
          items[itemCount].csr     = csr;
          items[itemCount].url     = url;
          items[itemCount].body    = NULL;
          items[itemCount].bodyLen = 0;
          itemCount++;
          }
        }
      }

#if COR_FEATURE_AUTO_ENTITY_MAP
      forwardedN = itemCount;
#endif

      if ((itemCount > 0) && (idsOnly == true))
      {
        //
        // The sources answer with their EntityMaps - ids, not entities. What bounds them is the maps'
        // memory, not the byte budget of a response: a source's map that would not fit in it is not
        // read, and the map cannot be made.
        //
        ldDistOpSendMultiMax(items, itemCount, CorVerbGet, ownAlias, results, ldEntityMapMaxBytes);

        entityMapSourceFallback(items, results, itemCount, ownAlias);

        for (int i = 0; i < itemCount; i++)
        {
          if (results[i].tooLarge)
          {
            for (int m = 0; m < 4; m++)
              if (modeMatchV[m] != NULL) free(modeMatchV[m]);
            ldError(403, LD_ERROR_TOO_MANY_RESULTS, "Too Many Results",
                    "the EntityMap of Context Source '%s' does not fit in the memory of the EntityMaps (--entityMapMemory %lld MiB) - narrow the query",
                    (items[i].csr->regId != NULL) ? items[i].csr->regId : "?", (long long) (ldEntityMapMaxBytes >> 20));
            return true;
          }
        }
      }
      else if (itemCount > 0)
      {
#if COR_FEATURE_RESPONSE_BUDGET
        ldDistOpSendMultiMax(items, itemCount, CorVerbGet, ownAlias, results, responseBudgetBytes);   // read up to the budget, no further

        //
        // The byte budget over what the Context Sources answer (responseBudget.h). A source whose answer
        // passed the budget was not read: nothing of it can be placed on a page - refused. Then:
        //   - a query that needs every match at once (orderBy, an EntityMap, split entities): the local
        //     matches and every source's together, or refused;
        //   - a paged one: the local page and every source's page cut at the same depth - the most
        //     entities of each that fit in the budget together and in limit - so offset + that depth
        //     is where this page stops for every one of them (the sources were asked for the same
        //     offset and limit), and the next link says so.
        //
        if (responseBudgetBytes > 0)
        {
          bool      wholeSet = brokerPaginates || splitMode;     // an EntityMap being created never gets here: its sources answer ids (idsOnly, above)
          CorNode** partV    = (CorNode**) corAlloc(&corRest.kalloc, (itemCount + 1) * sizeof(CorNode*));
          int       parts    = 0;
          int64_t   mapBytes = 0;

          partV[parts++] = arrayP;

          for (int i = 0; i < itemCount; i++)
          {
            if (results[i].tooLarge)
            {
#if COR_FEATURE_AUTO_ENTITY_MAP
              if (autoEligible == true)     // more than a response holds: with a map, a slice at a time
              {
                for (int m = 0; m < 4; m++)
                  if (modeMatchV[m] != NULL) free(modeMatchV[m]);
                return autoEntityMapRound2(headerCount);
              }
#endif
              char what[512];
              snprintf(what, sizeof(what), "the answer of Context Source '%s' (lower 'limit')",
                       (items[i].csr->regId != NULL) ? items[i].csr->regId : "?");
              for (int m = 0; m < 4; m++)
                if (modeMatchV[m] != NULL) free(modeMatchV[m]);
              responseBudgetTooMany(what);
              return true;
            }

            CorNode* treeP = results[i].responseTree;

            if ((results[i].statusCode < 200) || (results[i].statusCode >= 300) || (treeP == NULL))
              continue;

            if ((treeP->type == CorObject) && (corNgsild.entityMapCreate == false))   // one entity, unwrapped (§ 6.3.16) - wrapped as the merge below does
            {
              CorNode* wrapP = corTreeArray(corRest.kallocP, NULL);
              corTreeChildAdd(wrapP, treeP);
              results[i].responseTree = wrapP;
              treeP                   = wrapP;
            }

            if (treeP->type == CorArray)
              partV[parts++] = treeP;
            else
              mapBytes += corJsonFastRenderSize(treeP);     // a source's EntityMap: counted whole
          }

          int depth = (mapBytes >= responseBudgetBytes) ? 0 :
                      responseBudgetDepth(partV, parts, responseBudgetBytes - mapBytes,
                                          wholeSet ? 0 : corNgsild.limit,
                                          (wholeSet || (filter.budgetHit == false)) ? -1 : budgetFetched);

#if COR_FEATURE_AUTO_ENTITY_MAP
          //
          // Split entities: every match assembled at once, more than the budget holds. Not a refusal
          // when the query can have an EntityMap - its pages assemble a slice at a time.
          //
          if ((depth >= 0) && wholeSet && (autoEligible == true))
          {
            for (int m = 0; m < 4; m++)
              if (modeMatchV[m] != NULL) free(modeMatchV[m]);
            return autoEntityMapRound2(headerCount);
          }
#endif

          if ((depth >= 0) && wholeSet)
          {
            for (int m = 0; m < 4; m++)
              if (modeMatchV[m] != NULL) free(modeMatchV[m]);
            responseBudgetTooMany("the set of matches of this broker and its Context Sources, which this query needs all at once (orderBy, or split entities without an EntityMap),");
            return true;
          }

          if (depth == 0)
          {
            for (int m = 0; m < 4; m++)
              if (modeMatchV[m] != NULL) free(modeMatchV[m]);
            responseBudgetTooMany("the next entity of this broker together with the next one of each Context Source");
            return true;
          }

          if (depth > 0)
          {
            responseBudgetCut(partV, parts, depth);
            filter.budgetHit = true;
            budgetFetched    = depth;                       // the next page: offset + depth, for every part
          }
        }
#else
        ldDistOpSendMulti(items, itemCount, CorVerbGet, ownAlias, results);
#endif
      }

      if (itemCount > 0)
      {
        for (int i = 0; i < itemCount; i++)
        {
          LdRegCacheItem* csr    = items[i].csr;
          int             code   = results[i].statusCode;

          // responseBody is tokenized in place by the reception-time parse, so
          // the raw buffer is no longer printable — render the parsed tree back
          // to a string for the trace instead.
          const char* renderedBody = "(none)";
          if (results[i].responseTree != NULL)
          {
            int   rsz  = corJsonFastRenderSize(results[i].responseTree) + 1;
            char* rbuf = (char*) corAlloc(&corRest.kalloc, rsz);
            corJsonFastRender(results[i].responseTree, rbuf);
            renderedBody = rbuf;
          }
          COR_T(CtDistOpRequest, "forward response: status=%d, bodyLen=%d, error=%s, body=%s",
                code, results[i].responseBodyLen,
                results[i].errorDetail != NULL ? results[i].errorDetail : "(none)",
                renderedBody);

          if (code < 200 || code >= 300) continue;

          bool sourceCounted = false;

          if ((splitMode == false) && (results[i].resultsCountGiven == true))
          {
            sourceTotal  += results[i].resultsCount;
            sourceCounted = true;
          }

          // The answer is its tree: parsed at reception (HTTP), or as it came (cor://, no text at all)
          if (results[i].responseTree == NULL) continue;

          CorNode* remoteArray;

          if (corNgsild.entityMapCreate && isEntityMapTree(results[i].responseTree))
          {
            // § 14.5.4: response is a single EntityMap object. Pull out
            // remote map id + synthesise an array of { "id": <entityId> }
            // entries so the dedup loop below stays format-agnostic.
            CorNode* mapTreeP = results[i].responseTree;
            if (mapTreeP == NULL || mapTreeP->type != CorObject) continue;

            CorNode* idP = corTreeLookup(mapTreeP, "id");
            if (linkedMapsTracker != NULL && idP != NULL && idP->type == CorString && csr->regId != NULL)
              corTreeChildAdd(linkedMapsTracker, corTreeString(corRest.kallocP, csr->regId, idP->value.s));

            CorNode* emObj = corTreeLookup(mapTreeP, "entityMap");
            if (emObj == NULL || emObj->type != CorObject) continue;

            remoteArray = corTreeArray(corRest.kallocP, NULL);
            for (CorNode* entryP = emObj->value.head; entryP != NULL; entryP = entryP->next)
            {
              if (entryP->name == NULL) continue;
              CorNode* synth = corTreeObject(corRest.kallocP, NULL);
              corTreeChildAdd(synth, corTreeString(corRest.kallocP, "id", entryP->name));
              corTreeChildAdd(remoteArray, synth);
            }
          }
          else
          {
            remoteArray = results[i].responseTree;
            // @context is stripped per-entity AFTER expansion below (a json
            // response carries it in the Link header, an ld+json response
            // embeds it per element — both feed the per-entity expand).

            // § 6.3.16 / JSON-LD compaction: a one-element array may be
            // unwrapped to its member alone. Accept a bare entity object
            // and re-wrap it so the rest of the merge loop stays array-
            // typed.
            if (remoteArray != NULL && remoteArray->type == CorObject)
            {
              CorNode* wrap = corTreeArray(corRest.kallocP, NULL);
              corTreeChildAdd(wrap, remoteArray);
              remoteArray = wrap;
            }
          }

          if (remoteArray == NULL || remoteArray->type != CorArray) continue;

          // A source that sent no NGSILD-Results-Count: what it answered is what is known of it
          if ((splitMode == false) && (sourceCounted == false))
            sourceTotal += arrayLength(remoteArray);

#if COR_FEATURE_AUTO_ENTITY_MAP
          //
          // A source that answered a whole page may have more after it: the answer is more than one
          // page. Its page is the limit forwarded to it. Split mode forwards no limit: an answer of
          // exactly 20 - the default page of a source asked without one (ours, and Orion-LD's) - may
          // be a cut one when the client's page is bigger.
          //
          int remoteN = arrayLength(remoteArray);

          if ((autoEligible == true) &&
              ((remoteN >= corNgsild.limit) || (splitMode && (remoteN == 20) && (corNgsild.limit > 20))))
            sourceMore = true;
#endif

          // Expand each forwarded entity via the context that travels WITH the
          // response — the URL in its json-ld#context Link header, else the context
          // the forward was sent in (a source with no context of its own answers in
          // the terms it was asked in), else core.
          // corLdExpandTree additionally applies any embedded @context (ld+json)
          // on top. NOT corNgsild.contextP: the CP speaks its own vocabulary.
          CorLdContext* respCtxP = (results[i].responseContextUrl != NULL)
                                    ? corLdContextFromUrl(results[i].responseContextUrl, &corRest.kalloc)
                                    : NULL;
          if (respCtxP == NULL)
            respCtxP = (results[i].requestContextP != NULL) ? results[i].requestContextP : corLdCoreContext();  // no context of its own: the one it was asked in

          for (CorNode* remoteEntity = remoteArray->value.head; remoteEntity != NULL; )
          {
            CorNode* nextRemote = remoteEntity->next;

            CorNode* remoteIdP = corTreeLookup(remoteEntity, "id");
            if (remoteIdP == NULL || remoteIdP->type != CorString)
            {
              remoteEntity = nextRemote;
              continue;
            }

            CorNode* existingP = NULL;
            if (idsOnly == true)
            {
              if (idHashP == NULL)
                idHashP = idHashCreate(arrayP);
              existingP = (CorNode*) corHashItemLookup(idHashP, remoteIdP->value.s);
            }
            else
            {
              for (CorNode* ep = arrayP->value.head; ep != NULL; ep = ep->next)
              {
                CorNode* eidP = corTreeLookup(ep, "id");
                if (eidP != NULL && eidP->type == CorString && strcmp(eidP->value.s, remoteIdP->value.s) == 0)
                {
                  existingP = ep;
                  break;
                }
              }
            }

            remoteEntity->next = NULL;
            corLdExpandTree(remoteEntity, respCtxP, &corRest.kalloc);
            ldStripAtContext(remoteEntity);
            apiAttrToStorageWrap(remoteEntity, corRest.kallocP);

            //
            // A POST Query of several EntitySelectors: the source was asked for their types in OR (a URL has no
            // selectors) - what none of them matches is not the query's, and not in its count
            //
            if ((corNgsild.selectorCount > 0) && (selectorsMatch(remoteEntity) == false))
            {
              if ((splitMode == false) && (sourceTotal > 0))
                --sourceTotal;

              remoteEntity = nextRemote;
              continue;
            }

            // § 8.5.2 — this version's entity-level expiresAt cascades onto
            // each of its Attributes (shortening any attr-level value further
            // in the future) BEFORE the entity-level values are reconciled
            // across versions below. Same as the retrieve-one path.
            ldExpiresAtPropagate(remoteEntity, corRest.kallocP);

            // Runtime exclusive-priority: an attribute exclusively claimed by another
            // registration is authoritative from that (exclusive) source alone. Discard any
            // colliding copy arriving from THIS non-exclusive source — otherwise the timestamp
            // tiebreaker in the merge below could let a newer inclusive value overwrite the
            // exclusive one (§ 8.5 / mode semantics). Sources are fanned out exclusive-first,
            // so the exclusive copy is already in place by the time inclusive results merge.
            if (csr->mode != LdRegModeExclusive)
            {
              LdRegCache* excRc  = (LdRegCache*) ((Tenant*) corNgsild.tenantP)->regCacheP;
              CorNode*    etP    = corTreeLookup(remoteEntity, "type");
              char*       etV[2] = { (etP != NULL && etP->type == CorString) ? etP->value.s : NULL, NULL };
              for (CorNode* aP = remoteEntity->value.head; aP != NULL; )
              {
                CorNode* nextAP = aP->next;
                if (aP->name != NULL && aP->name[0] != '@' &&
                    ldTermId(aP) != CorTermId && ldTermId(aP) != CorTermType &&
                    ldRegCacheAttrExclusivelyClaimed(excRc, remoteIdP->value.s, etV[0] != NULL ? etV : NULL, aP->name, corRest.requestStartTime))
                  corTreeChildRemove(remoteEntity, aP);
                aP = nextAP;
              }
            }

            if (existingP == NULL)
            {
              corTreeChildAdd(arrayP, remoteEntity);
              srcMapAdd(srcMap, remoteIdP->value.s, csr->regId);
              if (idHashP != NULL)
                corHashItemAdd(idHashP, remoteIdP->value.s, remoteEntity);
            }
            else if (splitMode)
            {
              srcMapAdd(srcMap, remoteIdP->value.s, csr->regId);

              //
              // § 8.5.3 - one more version of this Entity. Everything the
              // merge consists of (entity-level expiresAt, § 5.2.7 Scopes,
              // per-(attr, dsKey) conflict resolution) lives in one shared
              // function, so the query path and the retrieve-one path cannot
              // drift apart again. clone=false: remoteEntity is a per-request
              // tree, its instances move rather than being copied.
              //
              ldDistMergeSourceInto(existingP, remoteEntity, corRest.requestStartTime, corRest.kallocP, false);
            }
            else
              ++seenTwice;     // the same entity from another place: in the count once

            remoteEntity = nextRemote;
          }
        }
      }

      for (int m = 0; m < 4; m++)
        if (modeMatchV[m] != NULL) free(modeMatchV[m]);
      (void) matchV;
      (void) matchN;

      // § 6.3.5 — a forwarded source that behaved abnormally (an HTTP error
      // status such as 403, a timeout/no-response, or an invalid payload) is
      // tolerated (its data is simply absent from the merge), but the abnormal
      // behaviour must be signalled with an NGSILD-Warning (299/199/111).
      char* warn = ldDistOpWarnings(items, results, itemCount);
      if (warn != NULL)
        corRestOutHeaderAdd("NGSILD-Warning", warn);
    }

    //
    // Split mode post-assembly filters (§ 10.4.3.4). Not on the candidates of an EntityMap: they are
    // ids - assembled and filtered when the map is created (mapCandidatesMatch), and again on each page,
    // on the entities assembled for it (entityMapServe).
    //
    if (splitMode && (idsOnly == false))
      applyResultFilters(arrayP);

    //
    // A split entity's local part need not carry the queried type: every candidate a source holds
    // is looked for locally too, on each page (a local part that is not there is simply not found).
    //
    if (splitMode && idsOnly && (srcMapAddLocalToRemote(srcMap) == false))
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error looking up the entities of the Context Sources");
      return true;
    }
  }

#if COR_FEATURE_AUTO_ENTITY_MAP
  //
  // A distributed answer of more than one page: the broker creates an EntityMap - a second round,
  // the sources asked for their maps (autoEntityMapRound2) - and serves the first page from it.
  // An answer of one page is final as it is: nothing to paginate, so no map (and the sources were
  // asked exactly what a query without automatic maps asks them).
  //
  if ((autoEligible == true) && (forwardedN > 0) &&
      ((localMore == true) || (sourceMore == true) || (filter.budgetHit == true) || (arrayLength(arrayP) > corNgsild.limit)))
    return autoEntityMapRound2(headerCount);
#endif

  //
  // Sort by orderBy before pagination (§ 7.6)
  //
  if (corNgsild.orderByV != NULL && corNgsild.orderByCount > 0)
    ldOrderSort(arrayP, corNgsild.orderByV, corNgsild.orderByCount, corNgsild.collation);

  //
  // count=true, where the store's count is not the answer - before the offset and the trim take
  // anything away:
  //   - split entities: the entities assembled from every place and filtered here - the whole set;
  //   - a forward of the query as it is: the local count plus the sources' counts, an entity seen in
  //     more than one place counted once;
  //   - orderBy, local only: the store was not asked to count (see brokerPaginates above) - it
  //     returned the whole matching set, so the answer is exact rather than an estimate.
  //
  if (corNgsild.count)
  {
    if (splitQuery)
      filter.totalCount = arrayLength(arrayP);
    else if (distForwarded)
      filter.totalCount = localTotal + sourceTotal - seenTwice;
    else if (brokerPaginates)
      filter.totalCount = arrayLength(arrayP);
  }

  //
  // EntityMap creation: ?entityMap=true, GET|POST /entityMaps, or the broker's own (a distributed
  // query of more than one page - autoEntityMapRound2). The matching set - its ids, sorted under
  // orderBy - is frozen into a map for consistent pagination, the first page is served from it
  // (entityMapServe) and its location goes back in NGSILD-EntityMap.
  //
  if (corNgsild.entityMapCreate)
  {
    Tenant* tP = (Tenant*) corNgsild.tenantP;

    if (tP != NULL && tP->entityMapStoreP != NULL)
    {
      LdEntityMapStore* storeP = (LdEntityMapStore*) tP->entityMapStoreP;

      // Purge expired maps first
      ldEntityMapPurgeExpired(storeP);

      //
      // The lifetime: ?entityMapLifetime= for a map the client asked for (TS 104-176 table 7.2.3.1-1: "Only
      // applicable if entityMap is set to true"), 0 - the default, 5 minutes - for the broker's own
      //
      LdEntityMap* mapP = ldEntityMapCreate(storeP, corNgsild.entityMapAuto ? 0 : corNgsild.entityMapLifetimeNs, tP);

      if (mapP == NULL)
      {
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "out of memory creating an EntityMap");
        return true;
      }

      mapP->automatic = corNgsild.entityMapAuto;

      ldEntityMapRequestPin(mapP);   // created pinned; held (and filled, rendered) till the request ends

      if (splitQuery && idsOnly && (mapCandidatesMatch(mapP, arrayP, srcMap) == false))   // split entities: only the candidates that match the query (§ 7.4.2.4)
      {
        ldEntityMapRemove(storeP, mapP->mapId);
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving the entities of a new EntityMap");
        return true;
      }

      entityMapFill(mapP, arrayP, srcMap, linkedMapsTracker);

      //
      // The maps' memory (--entityMapMemory): a map that does not fit, once the expired and the
      // least recently used automatic maps have gone, is not kept. The broker's own map is then
      // given up - the query pages as it would without automatic maps (a third round, the last);
      // one the client asked for is refused.
      //
      if (ldEntityMapAdmit(storeP, mapP) == false)
      {
#if COR_FEATURE_AUTO_ENTITY_MAP
        if (corNgsild.entityMapAuto == true)
        {
          corRest.out.headerCount     = headerCount;
          corNgsild.entityMapCreate   = false;
          corNgsild.entityMapAuto     = false;
          corNgsild.entityMapAutoOff  = true;
          return queryEntities(NULL);
        }
#endif
        ldError(403, LD_ERROR_TOO_MANY_RESULTS, "Too Many Results",
                "the %d matching entities do not fit in the memory of the EntityMaps (--entityMapMemory %lld MiB) - narrow the query",
                mapP->entryCount, (long long) (ldEntityMapMaxBytes >> 20));
        return true;
      }

      //
      // GET / POST /entityMaps (TS 104-176 § 11.2.3): return the EntityMap itself
      // (201 Created) instead of the matching entities array. rawResponse
      // lets ldEntityMapToTree's JSON flow unchanged through renderHook.
      //
      if (corNgsild.entityMapOnly)
      {
#if COR_FEATURE_AUTH
        //
        // The map is the ids of every matching entity - not decided entity by entity: refused
        //
        if (authEntityWanted() == true)
        {
          authEntityDeny("an EntityMap names entities without asking about each - query the entities instead");
          return true;
        }
#endif
        entityMapHeader(mapP);
        corRest.out.responseTree   = ldEntityMapToTree(mapP);
        corRest.out.httpStatusCode = 201;
        corNgsild.rawResponse      = true;
        return true;
      }

      //
      // TS 104-176 clause 7: "201 Created (in case an EntityMap has been (re)created)" - for the map
      // the client asked for. The broker's own map answers 200: the answer is the result of a query,
      // the map a by-product of paginating it - a plain query does not change its success code
      // because its result is more than one page (KZ, 2026-10-08).
      //
      if (corNgsild.entityMapAuto == false)
        corRest.out.httpStatusCode = 201;

      return entityMapServe(mapP);
    }
  }

  //
  // TS 104-176 § 6.4.7.2 (1.9.1: Table 6.3.10-2): "If offset is set to a value larger than the result
  // set, the offset should be assumed to be equal to the size of the result set, i.e. only the last
  // element of the result set is to be returned if there are any results." So an offset past the end
  // returns the LAST entity, not an empty page, with an NGSILD-Warning (offsetPastEnd). Only the local
  // (non-distributed, non-EntityMap) path has a single well-defined result-set size N to clamp against;
  // the distributed merge has no single N (the EntityMap-follow path clamps separately, by entryCount).
  // Cost is paid only in this rare overshoot case: one count query (skipped if
  // ?count already computed N), then a one-element fetch at offset N-1.
  //
  if (localQueryEmpty && !distForwarded && !corNgsild.entityMapCreate && corNgsild.offset > 0)
  {
    int64_t n;

    if (corNgsild.count)
      n = filter.totalCount;   // the query above already counted the result set
    else
    {
      DbQueryFilter countFilter = filter;
      countFilter.count = true;
      countFilter.limit = 0;   // count-only, no entities materialized
      CorNode* dummyP   = NULL;

      if (timepointEntityQuery((Tenant*) corNgsild.tenantP, &countFilter, &dummyP) != DB_OK)
      {
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error counting entities");
        return true;
      }

      n = countFilter.totalCount;
    }

    if (n > 0)
    {
      DbQueryFilter lastFilter = filter;
      lastFilter.offset = (int) (n - 1);
      lastFilter.limit  = 1;   // exactly the last element
      lastFilter.count  = false;
      arrayP = NULL;

      if (timepointEntityQuery((Tenant*) corNgsild.tenantP, &lastFilter, &arrayP) != DB_OK)
      {
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error querying entities");
        return true;
      }
#if COR_FEATURE_RESPONSE_BUDGET
      // The last entity alone does not fit
      if (responseBudgetRefused(&lastFilter, arrayP, false))
        return true;
#endif
      if ((arrayP != NULL) && (arrayP->value.head != NULL))
        offsetPastEnd(n);
    }
  }

  //
  // Add NGSILD-Results-Count header if count was requested
  //
#if COR_FEATURE_AUTO_ENTITY_MAP
  //
  // A local query whose first page has more after it: the broker freezes its set of matches in an
  // EntityMap of its own (roadmap § 13) - the next page, and every one after it, is a slice of that
  // set, not of whatever matches by then. This page is the one already fetched: its first slice.
  //
  LdEntityMap* autoMapP = NULL;

  if ((autoEligible == true) && (autoEntityMaps == AutoEntityMapsAll) && (forwardedN == 0) && (localMore == true))
  {
    autoMapP = autoEntityMapLocal(&filter);

    if ((autoMapP != NULL) && corNgsild.count)
      filter.totalCount = autoMapP->entryCount;     // the frozen set, as every page of the map says
  }
#endif

  if (corNgsild.count)
  {
    char* countStr = (char*) corAlloc(&corRest.kalloc, 32);
    snprintf(countStr, 32, "%ld", (long) filter.totalCount);

    corRestOutHeaderAdd("NGSILD-Results-Count", countStr);
  }

  //
  // Pagination: trim to limit and add Link header with next/prev.
  // § 7.4.2.2: the prev/next pointers describe iterating the pages of a result
  // set. A page that is EMPTY *and* has nothing more pending is no pagination
  // iteration, so emit neither (the prev pointer is mandated only "for all
  // pagination iterations excepting the first one"). When more pages remain
  // (hasMore) the next pointer is kept even on an empty page so the client can
  // still advance. Without this guard a query past the end of an empty result
  // set emitted a spurious rel="prev" to offset=0.
  //
  //
  // The offset the DB was not allowed to apply. After the EntityMap freeze
  // above, which must see the whole sorted set, and before the trim below,
  // which turns what is left into one page.
  // Split entities: neither the local store nor the sources were given the offset - every match is
  // assembled here, and the page is cut from them.
  //
  if (brokerPaginates || splitQuery)
  {
    int n = orderBySkip(arrayP, corNgsild.offset);

    if (n > 0)
      offsetPastEnd(n);
  }

  //
  // limit=0 is count-only (TS 104-176 § 6.4.6, § 6.4.7): the count above, no entities - whatever a source answered
  //
  if ((corNgsild.limit == 0) && (arrayP != NULL))
  {
    arrayP->value.head = NULL;
    arrayP->value.tail = NULL;
  }

  //
  // Position links for a LOCAL query (PagePosition): the page without the entity fetched past it
  //
  bool seekLinks = seekable && (distForwarded == false);
#if COR_FEATURE_AUTO_ENTITY_MAP
  if (autoMapP != NULL)
    seekLinks = false;
#endif

  if (seekLinks && (pageExtraP != NULL))
  {
    for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    {
      if (eP == pageExtraP)
      {
        corTreeChildRemove(arrayP, eP);
        break;
      }
    }
  }

  bool hasMore = ldPaginationTrim(arrayP, corNgsild.limit);
  bool linked  = false;

  if (seekLinks)
  {
    //
    // next: after the page's last entity, when there is more after it (pageBefore: the page came from
    //       before a position, so something follows - the page is never the last);
    // prev: before the page's first entity, unless this is the first page (no position), or a
    //       pageBefore page with nothing before it.
    // An empty page (every entity after a position gone): no links - nothing to name a position by.
    //
    const char* nextCursor = NULL;
    const char* prevCursor = NULL;

    if (pageLastP != NULL)
    {
      bool before = (posP != NULL) && posP->before;

      if (before || pageMore)
        nextCursor = pageCursor(pageLastP);

      if ((posP != NULL) && ((before == false) || pageMore))
        prevCursor = pageCursor(pageFirstP);
    }

    ldPaginationSeekLinkHeader(GET_ENTITIES_PARAM_PAGE, "pageAfter", nextCursor, "pageBefore", prevCursor);
    linked = true;
  }

#if COR_FEATURE_AUTO_ENTITY_MAP
  if (autoMapP != NULL)
  {
    //
    // The links name the map. The next page starts after this one - where the store stopped, when
    // the byte budget ended this page before limit did.
    //
    int nextOffset = corNgsild.limit;
#if COR_FEATURE_RESPONSE_BUDGET
    if (filter.budgetHit)
      nextOffset = budgetFetched;
#endif
    entityMapHeader(autoMapP);
    ldPaginationEntityMapLinkHeader(autoMapP, 0, corNgsild.limit, nextOffset, autoMapP->entryCount, nextOffset < autoMapP->entryCount);
    linked = true;
  }
#endif

  if (linked == false)
  {
#if COR_FEATURE_RESPONSE_BUDGET
    responseBudgetLinkHeader(&filter, arrayP, hasMore, budgetFetched);   // a page the budget ended: next where it stopped
#else
    if ((arrayP != NULL && arrayP->value.head != NULL) || hasMore)
      ldPaginationLinkHeader(hasMore);
#endif
  }

  //
  // Apply pick/omit attribute projection (or the legacy attrs alias)
  //
  if (corNgsild.pickV != NULL || corNgsild.omitV != NULL)
  {
    for (CorNode* entityP = arrayP->value.head; entityP != NULL; entityP = entityP->next)
      ldPickOmit(entityP, corNgsild.pickV, corNgsild.omitV);

    // Drop entities reduced to empty by pick — see the earlier
    // identical block; spec is silent, ETSI plenary chose to drop.
    if (corNgsild.pickV != NULL)
    {
      CorNode* ep = arrayP->value.head;
      while (ep != NULL)
      {
        CorNode* next = ep->next;
        if (ep->type == CorObject && ep->value.head == NULL)
          corTreeChildRemove(arrayP, ep);
        ep = next;
      }
    }
  }
  else if (corNgsild.attrsV != NULL)
  {
    // attrs = selection + projection: drop entities with none of the
    // listed attributes (see the identical block in the local path).
    CorNode* ep = arrayP->value.head;
    while (ep != NULL)
    {
      CorNode* next = ep->next;
      ldAttrsFilter(ep, corNgsild.attrsV);

      bool hasAttr = false;
      for (CorNode* cP = ep->value.head; cP != NULL; cP = cP->next)
      {
        if (cP->name != NULL && !ldIsEntityMember(cP)) { hasAttr = true; break; }
      }
      if (!hasAttr)
        corTreeChildRemove(arrayP, ep);
      ep = next;
    }
  }

  // § 7.2.3 LinkedEntityRelation — post-filter when q contains a sub-q.
  applyLinkedQPostFilter(arrayP);

  // § 7.7 — linked-entity expansion of each result.
  if (corNgsild.join != NULL)
  {
    int level = (corNgsild.joinLevel > 0) ? corNgsild.joinLevel : 1;
    Tenant* tP = (Tenant*) corNgsild.tenantP;
    if      (strcmp(corNgsild.join, "flat")   == 0) ldLinkedEntitiesExpandArrayFlat(arrayP, level, tP);
    else if (strcmp(corNgsild.join, "inline") == 0) ldLinkedEntitiesExpandArrayInline(arrayP, level, tP);
  }

#if COR_FEATURE_AUTH
  if (authEntityArrayFilter(arrayP) == false)        // the entities the request may not read are left out
    return true;
#endif

#if COR_FEATURE_SERVICE_EXECUTION
  seEntityServicesAdd(arrayP);                        // ?includeServices=true
#endif

  corRest.out.responseTree = arrayP;
  return true;
}
