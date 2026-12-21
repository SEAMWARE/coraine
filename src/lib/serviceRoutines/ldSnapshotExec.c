//
// FILE            ldSnapshotExec.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Snapshot query execution — see header.
//
#include <stdbool.h>                                     // bool
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // free
#include <string.h>                                      // strcmp, strlen, strcpy, memcpy

#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/CorAlloc.h"                           // CorAlloc
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corTree/corTreeBuilder.h"                      // corTreeArray, corTreeObject, corTreeString, corTreeChildAdd
#include "corJson/corJsonParse.h"                        // corJsonParse

#include "corRest/CorRestState.h"                          // corRest
#include "corRest/corRestClient.h"                         // CorRestClientRequest, corRestClientSend
#include "corRest/corRestUrlValueEncode.h"                 // corRestUrlValueEncode

#include "corJsonld/corLdExpand.h"                         // corLdExpand, corLdAlreadyExpanded
#include "corJsonld/corLdExpandTree.h"                     // corLdExpandTree
#include "corNgsild/ldCheckDateTime.h"                    // ldIsoToNanoseconds
#include "corNgsild/corNgsild.h"                           // corNgsild
#include "corNgsild/ldInit.h"                             // ldSplitEntities (extern)
#include "corNgsild/ldQParse.h"                           // ldQParse
#include "corNgsild/LdScopeExpr.h"                        // ldScopeExprParseStored
#include "corNgsild/LdRegCache.h"                         // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                         // ldRegCacheMatchForRetrieve
#include "corNgsild/ldDistOp.h"                           // ldDistOpLocalScopeUrl
#include "corNgsild/ldStripAtContext.h"                   // ldStripAtContext
#include "corNgsild/ldApiEntityToDbModel.h"               // ldApiEntityToDbModel
#include "corNgsild/ldExpiresAtPropagate.h"            // ldExpiresAtPropagate
#include "corNgsild/ldDistMerge.h"                        // ldDistMergeSourceInto, ldDistInstanceIsExpired
#include "corNgsild/ldEntityMatch.h"                      // ldEntityMatchType, ldEntityMatchQ, ldEntityMatchScope
#include "corNgsild/LdSnapshotCache.h"                    // LdSnapshotCache*
#include "corNgsild/ldTermId.h"                           // ldTermId, CorTerm*

#include "corTree/corTreeClone.h"                        // corTreeClone
#include "corTree/corTreeFree.h"                         // corTreeFree
#include "corTree/corTreeChildReplace.h"                 // corTreeChildReplace
#include "corJson/corJsonRenderSize.h"                 // corJsonFastRenderSize

#include "db/DbDriver.h"                                 // db, DB_OK, DB_ALREADY_EXISTS
#include "db/DbQueryFilter.h"                            // DbQueryFilter
#include "db/Tenant.h"                                   // Tenant

#include "serviceRoutines/ldSnapshotExec.h"              // Own interface



//
// expandedTypeOrSelf - return entitiesP[i].type expanded against the request context.
//
static const char* expandedTypeOrSelf(const char* shortName)
{
  if (shortName == NULL)
    return NULL;
  if (corLdAlreadyExpanded(shortName))
    return shortName;
  return corLdExpand(corNgsild.contextP, shortName, &corRest.kalloc, NULL, NULL);
}



//
// entitySelectorsToFilter - extract id / idPattern / type from a Query's
// entities[] array into the DbQueryFilter.
//
// Spec § 5.2.6.6.3: id may be a single string OR an array of strings;
// idPattern is a single regex string. type is required on every selector
// (the Query type validates this elsewhere). When multiple selectors are
// provided, the broker unions the (id, idPattern, type) sets — there is
// no real OR-of-AND machinery here, since the DB layer accepts a single
// idV / idPattern / typeV triple.
//
// For Phase 2a we accept multi-selector with the simplification that the
// id and idPattern from each selector are unioned into one flat list,
// and the type values are unioned into typeV. This matches the typical
// snapshot use-case (one selector or several with disjoint types).
//
static void entitySelectorsToFilter(CorNode* entitiesP, DbQueryFilter* filterP)
{
  if (entitiesP == NULL || entitiesP->type != CorArray)
    return;

  // Worst-case capacity for id / type vectors.
  int idCap = 0, typeCap = 0;
  for (CorNode* selP = entitiesP->value.head; selP != NULL; selP = selP->next)
  {
    if (selP->type != CorObject) continue;

    CorNode* idP = corTreeLookup(selP, "id");
    if (idP != NULL)
    {
      if      (idP->type == CorString) idCap++;
      else if (idP->type == CorArray)
        for (CorNode* p = idP->value.head; p != NULL; p = p->next) idCap++;
    }
    if (corTreeLookup(selP, "type") != NULL) typeCap++;
  }

  char** idV   = (idCap   > 0) ? (char**) corAlloc(&corRest.kalloc, (idCap  + 1) * sizeof(char*)) : NULL;
  char** typeV = (typeCap > 0) ? (char**) corAlloc(&corRest.kalloc, (typeCap + 1) * sizeof(char*)) : NULL;
  int    nId = 0, nType = 0;
  const char* idPattern = NULL;

  for (CorNode* selP = entitiesP->value.head; selP != NULL; selP = selP->next)
  {
    if (selP->type != CorObject) continue;

    CorNode* idP = corTreeLookup(selP, "id");
    if (idP != NULL)
    {
      if (idP->type == CorString)
        idV[nId++] = idP->value.s;
      else if (idP->type == CorArray)
        for (CorNode* p = idP->value.head; p != NULL; p = p->next)
          if (p->type == CorString) idV[nId++] = p->value.s;
    }

    CorNode* idPatP = corTreeLookup(selP, "idPattern");
    if (idPatP != NULL && idPatP->type == CorString && idPattern == NULL)
      idPattern = idPatP->value.s;

    CorNode* typeP = corTreeLookup(selP, "type");
    if (typeP != NULL && typeP->type == CorString)
    {
      const char* expanded = expandedTypeOrSelf(typeP->value.s);
      if (expanded != NULL)
        typeV[nType++] = (char*) expanded;
    }
  }

  if (idV   != NULL) idV[nId]     = NULL;
  if (typeV != NULL) typeV[nType] = NULL;

  filterP->idV       = (nId   > 0) ? idV   : NULL;
  filterP->typeV     = (nType > 0) ? typeV : NULL;
  filterP->idPattern = (char*) idPattern;
}



//
// queryToFilter - translate one § 5.2.6.5.1 Query JSON object into a
// DbQueryFilter.
//
// Phase 2a supports: entities[] (id, idPattern, type), q, scopeQ.
// Geo-query and temporalQ are deferred — temporalQ is only valid for
// snapshotTemporalQueries which Phase 2a doesn't execute, and geoQ
// requires JSON-array → string conversion of `coordinates` plus
// alignment with the request-time geoMatchFunc plumbing; it can land
// in 2c without a wire-format break.
//
static void queryToFilter(CorNode* queryP, DbQueryFilter* filterP)
{
  filterP->limit = 0;        // unbounded
  filterP->offset = 0;
  filterP->count = false;

  CorNode* entitiesP = corTreeLookup(queryP, "entities");
  entitySelectorsToFilter(entitiesP, filterP);

  CorNode* qP = corTreeLookup(queryP, "q");
  if (qP != NULL && qP->type == CorString)
    filterP->qExpr = ldQParse(qP->value.s, &corRest.kalloc);

  CorNode* scopeQP = corTreeLookup(queryP, "scopeQ");
  if (scopeQP != NULL && scopeQP->type == CorString)
    filterP->scopeExpr = ldScopeExprParseStored(scopeQP->value.s, &corRest.kalloc);
}



//
// buildQueryStringFromSnapshotQuery - render a § 5.2.6.5.1 Query as the
// URL parameters expected by GET /entities. The current snapshot DB
// filter is reused for typeV / qExpr / scopeExpr; we serialize from
// the JSON Query directly because the captured filter on the receiver
// side runs against the live tenant and should look like a normal
// query, not the broker's internal struct.
//
// Phase 141 first cut: id, idPattern, type, q, scopeQ. geoQ is omitted
// pending JSON-array → URL string serialisation; affects only geo
// snapshots and a follow-up will fold it in.
//
static const char* buildQueryStringFromSnapshotQuery(CorNode* queryP, CorAlloc* kaP)
{
  //
  // Sized from the Query it renders: every value emitted below is a substring
  // of that JSON, and percent-encoding turns a byte into at most three. The
  // fixed 4096 that used to be here was never checked as it wrote - the one
  // `pos < 4095` guarded the '&' and nothing else.
  //
  char* qs = (char*) corAlloc(kaP, 3 * corJsonFastRenderSize(queryP) + 256);
  int   pos = 0;

  //
  // The value is percent-encoded: these come from a stored § 5.2.6.5.1 Query and
  // can hold anything, and a raw '&' in one would start a new parameter at the
  // receiver rather than staying part of the filter.
  //
  #define APPEND_KV(k, v) do {                                                  \
      const char* ev = corRestUrlValueEncode(v, kaP);                           \
      int kl = strlen(k); int vl = strlen(ev);                                  \
      if (pos > 0) qs[pos++] = '&';                                             \
      memcpy(qs + pos, k, kl); pos += kl;                                       \
      qs[pos++] = '=';                                                          \
      memcpy(qs + pos, ev, vl); pos += vl;                                      \
    } while (0)

  // entities[]: id (single string OR array), idPattern, type. URL params
  // accept a single value per key, so a multi-selector Query collapses
  // to "type=A,B" / "id=u1,u2". Phase 141 keeps it minimal — first
  // selector wins for id/idPattern.
  CorNode* entitiesP = corTreeLookup(queryP, "entities");
  if (entitiesP != NULL && entitiesP->type == CorArray)
  {
    char  typeBuf[1024]; int  typeLen = 0;  typeBuf[0] = 0;
    char  idBuf  [4096]; int  idLen   = 0;  idBuf  [0] = 0;
    const char* idPattern = NULL;

    for (CorNode* selP = entitiesP->value.head; selP != NULL; selP = selP->next)
    {
      if (selP->type != CorObject) continue;

      CorNode* tP = corTreeLookup(selP, "type");
      if (tP != NULL && tP->type == CorString)
      {
        int tl = strlen(tP->value.s);
        if (typeLen + tl + 2 < (int) sizeof(typeBuf))
        {
          if (typeLen > 0) typeBuf[typeLen++] = ',';
          memcpy(typeBuf + typeLen, tP->value.s, tl); typeLen += tl;
          typeBuf[typeLen] = 0;
        }
      }

      CorNode* iP = corTreeLookup(selP, "id");
      if (iP != NULL)
      {
        if (iP->type == CorString)
        {
          int il = strlen(iP->value.s);
          if (idLen + il + 2 < (int) sizeof(idBuf))
          {
            if (idLen > 0) idBuf[idLen++] = ',';
            memcpy(idBuf + idLen, iP->value.s, il); idLen += il;
            idBuf[idLen] = 0;
          }
        }
        else if (iP->type == CorArray)
        {
          for (CorNode* p = iP->value.head; p != NULL; p = p->next)
          {
            if (p->type != CorString) continue;
            int il = strlen(p->value.s);
            if (idLen + il + 2 < (int) sizeof(idBuf))
            {
              if (idLen > 0) idBuf[idLen++] = ',';
              memcpy(idBuf + idLen, p->value.s, il); idLen += il;
              idBuf[idLen] = 0;
            }
          }
        }
      }

      CorNode* ipP = corTreeLookup(selP, "idPattern");
      if (ipP != NULL && ipP->type == CorString && idPattern == NULL)
        idPattern = ipP->value.s;
    }

    if (typeLen  > 0) APPEND_KV("type",      typeBuf);
    if (idLen    > 0) APPEND_KV("id",        idBuf);
    if (idPattern) APPEND_KV("idPattern", idPattern);
  }

  CorNode* qP = corTreeLookup(queryP, "q");
  if (qP != NULL && qP->type == CorString)
    APPEND_KV("q", qP->value.s);

  CorNode* scopeQP = corTreeLookup(queryP, "scopeQ");
  if (scopeQP != NULL && scopeQP->type == CorString)
    APPEND_KV("scopeQ", scopeQP->value.s);

  // No local=true here: snapshot capture wants full transitive federation
  // (CB → CP1 → CP1's own CSRs → ...), bounded by § 9.7 loop detection.
  // The snapshotQuery's own type/q/scopeQ already satisfy the receiver's
  // too-wide-query check.

  qs[pos] = 0;
  return qs;

  #undef APPEND_KV
}



//
// buildSplitForwardQs - URL params to forward in split mode.
//
// Split mode can't safely forward q/scopeQ/geoQ (they may reference
// sharded attributes the receiver doesn't fully hold). It CAN forward
// type/id/idPattern — those are guaranteed on every fragment (§ 4.5.5,
// § 5.2.6.4.1) and serve as the too-wide-query buster at the receiver.
// No local=true → transitive fanout works, bounded by loop detection.
//
// Last-resort fallback: if the snapshotQuery carries none of
// type/id/idPattern, fall back to local=true to satisfy the receiver's
// minimum-filter check (this disables transitive fanout for that hop).
//
static const char* buildSplitForwardQs(CorNode* queryP, CorAlloc* kaP)
{
  //
  // Sized from the Query it renders: every value emitted below is a substring
  // of that JSON, and percent-encoding turns a byte into at most three. The
  // fixed 4096 that used to be here was never checked as it wrote - the one
  // `pos < 4095` guarded the '&' and nothing else.
  //
  char* qs = (char*) corAlloc(kaP, 3 * corJsonFastRenderSize(queryP) + 256);
  int   pos = 0;

  //
  // The value is percent-encoded: these come from a stored § 5.2.6.5.1 Query and
  // can hold anything, and a raw '&' in one would start a new parameter at the
  // receiver rather than staying part of the filter.
  //
  #define APPEND_KV(k, v) do {                                                  \
      const char* ev = corRestUrlValueEncode(v, kaP);                           \
      int kl = strlen(k); int vl = strlen(ev);                                  \
      if (pos > 0) qs[pos++] = '&';                                             \
      memcpy(qs + pos, k, kl); pos += kl;                                       \
      qs[pos++] = '=';                                                          \
      memcpy(qs + pos, ev, vl); pos += vl;                                      \
    } while (0)

  CorNode* entitiesP = corTreeLookup(queryP, "entities");
  if (entitiesP != NULL && entitiesP->type == CorArray)
  {
    char  typeBuf[1024]; int typeLen = 0; typeBuf[0] = 0;
    char  idBuf  [4096]; int idLen   = 0; idBuf  [0] = 0;
    const char* idPattern = NULL;

    for (CorNode* selP = entitiesP->value.head; selP != NULL; selP = selP->next)
    {
      if (selP->type != CorObject) continue;

      CorNode* tP = corTreeLookup(selP, "type");
      if (tP != NULL && tP->type == CorString)
      {
        int tl = strlen(tP->value.s);
        if (typeLen + tl + 2 < (int) sizeof(typeBuf))
        {
          if (typeLen > 0) typeBuf[typeLen++] = ',';
          memcpy(typeBuf + typeLen, tP->value.s, tl); typeLen += tl;
          typeBuf[typeLen] = 0;
        }
      }

      CorNode* iP = corTreeLookup(selP, "id");
      if (iP != NULL)
      {
        if (iP->type == CorString)
        {
          int il = strlen(iP->value.s);
          if (idLen + il + 2 < (int) sizeof(idBuf))
          {
            if (idLen > 0) idBuf[idLen++] = ',';
            memcpy(idBuf + idLen, iP->value.s, il); idLen += il;
            idBuf[idLen] = 0;
          }
        }
        else if (iP->type == CorArray)
        {
          for (CorNode* p = iP->value.head; p != NULL; p = p->next)
          {
            if (p->type != CorString) continue;
            int il = strlen(p->value.s);
            if (idLen + il + 2 < (int) sizeof(idBuf))
            {
              if (idLen > 0) idBuf[idLen++] = ',';
              memcpy(idBuf + idLen, p->value.s, il); idLen += il;
              idBuf[idLen] = 0;
            }
          }
        }
      }

      CorNode* ipP = corTreeLookup(selP, "idPattern");
      if (ipP != NULL && ipP->type == CorString && idPattern == NULL)
        idPattern = ipP->value.s;
    }

    if (typeLen > 0) APPEND_KV("type",      typeBuf);
    if (idLen   > 0) APPEND_KV("id",        idBuf);
    if (idPattern)   APPEND_KV("idPattern", idPattern);
  }

  // Last-resort: nothing to forward → satisfy the too-wide-query check
  // with local=true (suppresses fanout for this hop only).
  if (pos == 0)
    APPEND_KV("local", "true");

  //
  // sysAttrs=true, for the same reason the split-mode entity query sends it
  // (getEntities.c/buildSplitForwardQueryString): a snapshot assembled from
  // several sources resolves (attrName, dsKey) conflicts per § 8.5.3, whose
  // last rule is "newest modifiedAt wins" - and modifiedAt is a System
  // Attribute a source only emits when asked. Appended after the local=true
  // fallback, which keys off pos == 0.
  //
  APPEND_KV("sysAttrs", "true");

  qs[pos] = 0;
  return qs;

  #undef APPEND_KV
}



//
// forwardSnapshotQueryToCSR - GET <csr.endpoint>/ngsi-ld/v1/entities?<qs>.
// Returns the response array (CorArray of entities, API format) or NULL.
//
static CorNode* forwardSnapshotQueryToCSR(LdRegCacheItem* csr, const char* queryString)
{
  if (csr == NULL || csr->endpoint == NULL) return NULL;

  const char* base    = csr->endpoint;
  const char* path    = "/ngsi-ld/v1/entities?";
  int   baseLen = strlen(base);
  int   pathLen = strlen(path);
  int   qsLen   = strlen(queryString);
  char* url     = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + qsLen + 1);

  strcpy(url, base);
  strcpy(url + baseLen, path);
  strcpy(url + baseLen + pathLen, queryString);

  const char* sendUrl = ldDistOpLocalScopeUrl(csr, url);   // the CSR's management.localOnly (§ 8.6)

  CorRestClientRequest  req;
  CorRestClientResponse resp;

  corRestClientRequestInit(&req, CorVerbGet, sendUrl, &corRest.kalloc);
  corRestClientRequestTimeout(&req, 5000, 10000);

  int rc = corRestClientSend(&req, &resp);
  corRestClientResponseCleanup(&resp);   // free the grown response header vector
  if (rc != 0 || resp.statusCode < 200 || resp.statusCode >= 300) return NULL;
  if (resp.body == NULL || resp.bodyLen == 0)                     return NULL;

  char* bodyCopy = (char*) corAlloc(&corRest.kalloc, resp.bodyLen + 1);
  memcpy(bodyCopy, resp.body, resp.bodyLen);
  bodyCopy[resp.bodyLen] = 0;

  CorNode* treeP = corJsonParse(corRest.corJsonP, bodyCopy);
  if (treeP != NULL) ldStripAtContext(treeP);
  return treeP;
}



//
// snapshotExpiryApply - § 8.5.2 + § 5.2.4 on the way into a Snapshot
//
// A Snapshot is a frozen view that outlives the request, so what goes in has to
// be worth keeping for the snapshot's whole lifetime:
//
//   - the Entity-level expiresAt cascades onto each Attribute instance (an
//     Attribute of a transient Entity expires with it, § 8.5.2), and
//   - an instance already past its expiresAt is dropped — freezing dead data
//     would keep it readable long after it went invalid (§ 5.2.4). An Attribute
//     whose every instance is expired goes with them.
//
// Order matters: the cascade runs first, so an instance that inherits an
// earlier Entity-level expiry is caught by the drop too.
//
// The tree is in DB-model form here, so expiresAt is epoch-nanoseconds;
// ldExpiresAtPropagate handles that shape and ldDistInstanceIsExpired reads
// either. The Entity-level expiresAt itself stays: the snapshot read applies it
// like any other read.
//
static void snapshotExpiryApply(CorNode* entityP, uint64_t nowNs)
{
  if (entityP == NULL || entityP->type != CorObject)
    return;

  ldExpiresAtPropagate(entityP, corRest.kallocP);

  CorNode* attrP = entityP->value.head;
  while (attrP != NULL)
  {
    CorNode* nextAttr = attrP->next;

    if ((attrP->name != NULL) && (attrP->name[0] != '@') && (attrP->type == CorObject) &&
        (ldTermId(attrP) != CorTermId) &&
        (strcmp(attrP->name, "_id")  != 0) &&
        (ldTermId(attrP) != CorTermType))
    {
      CorNode* instP = attrP->value.head;
      while (instP != NULL)
      {
        CorNode* nextInst = instP->next;

        if ((instP->type == CorObject) && ldDistInstanceIsExpired(instP, (int64_t) nowNs))
          corTreeChildRemove(attrP, instP);

        instP = nextInst;
      }

      if (attrP->value.head == NULL)
        corTreeChildRemove(entityP, attrP);
    }

    attrP = nextAttr;
  }
}



//
// mergeFragmentInto - merge `srcDb` (DB-format entity from a CSR) into
// `destDb` (the snap-tenant's existing DB-format entity for the same id).
//
// A thin wrapper over the shared § 8.5.3 merge, kept for the name at the
// call sites and for the one thing that is snapshot-specific: clone=true.
// destDb is frozen into the snap-tenant and outlives srcDb, so instances are
// copied into corRest.kallocP rather than moved out of the response tree.
//
static void mergeFragmentInto(CorNode* destDb, CorNode* srcDb, uint64_t nowNs)
{
  ldDistMergeSourceInto(destDb, srcDb, (int64_t) nowNs, corRest.kallocP, true);
}



// -----------------------------------------------------------------------------
//
// sourceTimesKeep - a split-mode fragment, in the DB model: the source's own createdAt / modifiedAt kept
//
// The fragment was asked for with sysAttrs (buildSplitForwardQs - § 8.5.3 needs each source's
// modifiedAt), so the entity and each of its attribute instances and sub-attributes arrive with their
// times as DateTimes - and ldApiEntityToDbModel then appends a time of its own (the capture's) to each.
// Two createdAt in one object: a store keeps both, and each reader reads one of them. As the local
// capture does (the entities are copied with their times), the source's are kept - as integers - and
// the appended ones dropped. Never inside a value.
//
static bool sourceTimesValue(const char* name)
{
  return (strcmp(name, "value") == 0) || (strcmp(name, "object") == 0) || (strcmp(name, "json") == 0) ||
         (strcmp(name, "languageMap") == 0) || (strcmp(name, "vocab") == 0) || (strcmp(name, "valueList") == 0) ||
         (strcmp(name, "objectList") == 0);
}

static void sourceTimesKeep(CorNode* objP)
{
  CorNode* cP    = NULL;
  CorNode* mP    = NULL;
  CorNode* prevP = NULL;
  CorNode* nP    = objP->value.head;

  while (nP != NULL)
  {
    CorNode* nextP = nP->next;
    bool     isC   = (nP->name != NULL) && (strcmp(nP->name, "createdAt")  == 0);
    bool     isM   = (nP->name != NULL) && (strcmp(nP->name, "modifiedAt") == 0);

    if (isC || isM)
    {
      if ((isC && (cP != NULL)) || (isM && (mP != NULL)))   // a second one: the capture's - dropped
      {
        prevP->next = nextP;
        if (objP->value.tail == nP)
          objP->value.tail = prevP;
        nP = nextP;
        continue;
      }

      if (nP->type == CorString)
      {
        nP->value.i = ldIsoToNanoseconds(nP->value.s);
        nP->type    = CorInt;
      }

      if (isC) cP = nP; else mP = nP;
    }
    else if ((nP->type == CorObject) && (nP->name != NULL) && (sourceTimesValue(nP->name) == false))
      sourceTimesKeep(nP);

    prevP = nP;
    nP    = nextP;
  }
}



//
// streamRemoteEntitiesSplit - split-mode counterpart of
// streamRemoteEntitiesIntoSnapshot. For each remote entity:
//   - retrieve the snap-tenant's current state for that id
//   - if absent → create
//   - if present → merge per § 8.5.3, then replace
//
static int streamRemoteEntitiesSplit(CorNode* arrayP, Tenant* snapTenantP)
{
  if (arrayP == NULL || arrayP->type != CorArray || snapTenantP == NULL)
    return 0;

  uint64_t nowNs = corRest.requestStartTime;
  int      n     = 0;

  for (CorNode* entityP = arrayP->value.head; entityP != NULL; entityP = entityP->next)
  {
    if (entityP->type != CorObject) continue;

    CorNode* idP = corTreeLookup(entityP, "id");
    if (idP == NULL || idP->type != CorString) continue;

    corLdExpandTree(entityP, corNgsild.contextP, &corRest.kalloc);
    ldApiEntityToDbModel(entityP, &corRest.kalloc, 0);
    sourceTimesKeep(entityP);
    snapshotExpiryApply(entityP, nowNs);

    CorNode* existing = NULL;
    int     rc       = db.entityRetrieve(snapTenantP, idP->value.s, &existing);
    if (rc == DB_OK && existing != NULL)
    {
      mergeFragmentInto(existing, entityP, nowNs);
      db.entityReplace(snapTenantP, idP->value.s, existing, NULL);
      n++;
    }
    else
    {
      int wr = db.entityCreate(snapTenantP, idP->value.s, entityP);
      if (wr == DB_OK || wr == DB_ALREADY_EXISTS)
        n++;
    }
  }
  return n;
}



//
// postFilterSnapshotTenant - walk every entity in the snap-tenant,
// apply the snapshotQuery's filter, db.entityDelete the non-matchers.
// Returns the count of survivors. Used only in split-mode capture
// because that's where forwards are unfiltered and the merged set may
// contain entities the query doesn't want.
//
static int postFilterSnapshotTenant(Tenant* snapTenantP, CorNode* queryP)
{
  DbQueryFilter filter = {0};
  filter.unpaged = true;                               // every match - a zero limit is count-only (DbQueryFilter.h)
  queryToFilter(queryP, &filter);

  // Empty filter → fetch all.
  DbQueryFilter empty = {0};
  empty.unpaged = true;                                // every entity - a zero limit is count-only (DbQueryFilter.h)
  CorNode* allP = NULL;
  int rc = db.entityQuery(snapTenantP, &empty, &allP);
  if (rc != DB_OK || allP == NULL || allP->type != CorArray)
    return 0;

  int kept = 0;
  CorNode* eP = allP->value.head;
  while (eP != NULL)
  {
    CorNode* nextP = eP->next;

    CorNode* idP = corTreeLookup(eP, "id");
    if (idP == NULL) idP = corTreeLookup(eP, "_id");
    if (idP == NULL || idP->type != CorString) { eP = nextP; continue; }

    bool keep = true;

    if (keep && filter.idV != NULL)
    {
      bool found = false;
      for (int i = 0; filter.idV[i] != NULL; i++)
        if (strcmp(filter.idV[i], idP->value.s) == 0) { found = true; break; }
      if (!found) keep = false;
    }
    if (keep && filter.typeV != NULL && filter.typeV[0] != NULL)
    {
      // entitySelectorsToFilter populates typeV (expanded IRIs); entity's
      // "type" in DB-format is also an expanded IRI (string or string-array).
      CorNode* typeP = corTreeLookup(eP, "type");
      bool match = false;
      if (typeP != NULL && typeP->type == CorString)
      {
        for (int i = 0; filter.typeV[i] != NULL; i++)
          if (strcmp(filter.typeV[i], typeP->value.s) == 0) { match = true; break; }
      }
      else if (typeP != NULL && typeP->type == CorArray)
      {
        for (CorNode* tP = typeP->value.head; tP != NULL && !match; tP = tP->next)
        {
          if (tP->type != CorString) continue;
          for (int i = 0; filter.typeV[i] != NULL; i++)
            if (strcmp(filter.typeV[i], tP->value.s) == 0) { match = true; break; }
        }
      }
      if (!match) keep = false;
    }
    if (keep && filter.qExpr != NULL)
    {
      if (!ldEntityMatchQ(eP, filter.qExpr)) keep = false;
    }
    if (keep && filter.scopeExpr != NULL)
    {
      CorNode* scopeP = corTreeLookup(eP, "scope");
      if (!ldEntityMatchScope(scopeP, filter.scopeExpr)) keep = false;
    }
    if (keep && filter.geoRel != NULL && db.geoMatchFunc != NULL)
    {
      if (!db.geoMatchFunc(eP, filter.geoRel, filter.geometry, filter.coordinates,
                           filter.geoproperty ? filter.geoproperty : "location"))
        keep = false;
    }

    if (!keep)
      db.entityDelete(snapTenantP, idP->value.s);
    else
      kept++;

    eP = nextP;
  }
  return kept;
}



//
// runOneQuery - execute a single Query against the live tenant and
// stream matched entities into the snapshot's own tenant via
// db.entityCreate. Returns the number of entities captured, or -1 on
// DB error.
//
// db.entityQuery returns entities already in DB-model format, which is
// exactly what db.entityCreate expects, so they pass through without
// transformation. The full snapshot dataset never sits in RAM at once —
// the per-query result array is the only RAM buffer (Phase 4 will
// switch to a cursor-based stream so even that goes away).
//
// Distributed capture (Phase 141 no-split / Phase 142 split):
//   - no-split: the contract "every entity fully held by one source"
//     means each CSR returns already-matching entities; the broker's
//     local hits and remote hits are merged via "first writer wins"
//     by id, no per-attribute merge, no post-filter scan.
//   - split:   forwards are unfiltered (`local=true` only); fragments
//     from multiple sources may share an id and must be merged per
//     § 8.5.3. After the merge the snap-tenant may hold entities
//     that don't satisfy the snapshotQuery filter — a final post-merge
//     scan deletes the non-matchers.
//
//
// streamRemoteEntitiesIntoSnapshot - given a CSR-returned CorArray of
// API-format entities, expand + storage-wrap each and write to the
// snap-tenant. DB_ALREADY_EXISTS is treated as success ("first writer
// wins" — local hits and earlier CSRs already covered this id).
//
static int streamRemoteEntitiesIntoSnapshot(CorNode* arrayP, Tenant* snapTenantP)
{
  if (arrayP == NULL || arrayP->type != CorArray || snapTenantP == NULL)
    return 0;

  int captured = 0;
  for (CorNode* entityP = arrayP->value.head; entityP != NULL; entityP = entityP->next)
  {
    if (entityP->type != CorObject) continue;

    CorNode* idP = corTreeLookup(entityP, "id");
    if (idP == NULL || idP->type != CorString) continue;

    // CSR responses are in API form — expand short names + wrap attrs
    // into the broker's storage format that db.entityCreate expects.
    corLdExpandTree(entityP, corNgsild.contextP, &corRest.kalloc);
    ldApiEntityToDbModel(entityP, &corRest.kalloc, 0);
    snapshotExpiryApply(entityP, corRest.requestStartTime);

    int wr = db.entityCreate(snapTenantP, idP->value.s, entityP);
    if (wr == DB_OK || wr == DB_ALREADY_EXISTS)
      captured++;
  }
  return captured;
}



static int runOneQuery(LdSnapshotCacheItem* itemP,
                       CorNode*             queryP,
                       Tenant*              tenantP)
{
  if (itemP->snapTenantP == NULL) return -1;
  Tenant* snapTenantP = (Tenant*) itemP->snapTenantP;

  bool splitMode = corNgsild.splitEntitiesSet ? corNgsild.splitEntitiesVal : ldSplitEntities;

  // 1) Local capture.
  //    no-split → full filter (each entity is fully held by one source,
  //                so the local DB returns the exact match set).
  //    split    → only id/idPattern (other filters are post-merge in
  //                this regime — every fragment must reach the snap-
  //                tenant before we can decide whether to keep it).
  DbQueryFilter filter = {0};
  filter.unpaged = true;                               // every match - a zero limit is count-only (DbQueryFilter.h)
  queryToFilter(queryP, &filter);

  DbQueryFilter localFilter = filter;
  if (splitMode)
  {
    localFilter.typeV     = NULL;
    localFilter.typeExpr  = NULL;
    localFilter.qExpr     = NULL;
    localFilter.scopeExpr = NULL;
    localFilter.geoRel    = NULL;
    localFilter.geometry    = NULL;
    localFilter.coordinates = NULL;
    localFilter.geoproperty = NULL;
  }

  CorNode* arrayP = NULL;
  int rc = db.entityQuery(tenantP, &localFilter, &arrayP);
  if (rc != DB_OK)
    return -1;

  int n = 0;
  if (arrayP != NULL && arrayP->type == CorArray)
  {
    for (CorNode* entityP = arrayP->value.head; entityP != NULL; entityP = entityP->next)
    {
      CorNode* idP = corTreeLookup(entityP, "id");
      if (idP == NULL) idP = corTreeLookup(entityP, "_id");
      if (idP == NULL || idP->type != CorString) continue;

      int wr = db.entityCreate(snapTenantP, idP->value.s, entityP);
      if (wr == DB_OK || wr == DB_ALREADY_EXISTS)
        n++;
    }
  }

  // 2) Distributed capture — across all four reg modes uniformly.
  //    The forward URL differs by split mode; the merge strategy on
  //    arrival also differs (first-writer-wins vs § 8.5.3 merge).
  if (tenantP == NULL || tenantP->regCacheP == NULL)
  {
    if (splitMode)
      return postFilterSnapshotTenant(snapTenantP, queryP);
    return n;
  }

  const char* qs = splitMode
                     ? buildSplitForwardQs(queryP, &corRest.kalloc)
                     : buildQueryStringFromSnapshotQuery(queryP, &corRest.kalloc);
  LdRegMode   modes[] = { LdRegModeExclusive, LdRegModeRedirect, LdRegModeInclusive, LdRegModeAuxiliary };
  LdRegCache* regC    = (LdRegCache*) tenantP->regCacheP;

  for (int m = 0; m < 4; m++)
  {
    LdRegCacheItem** matchV = NULL;
    int              matchN = ldRegCacheMatchForRetrieve(regC, NULL, NULL, modes[m], &matchV);

    for (int i = 0; i < matchN; i++)
    {
      CorNode* remoteArr = forwardSnapshotQueryToCSR(matchV[i], qs);
      if (remoteArr == NULL || remoteArr->type != CorArray) continue;

      if (splitMode) n += streamRemoteEntitiesSplit(remoteArr, snapTenantP);
      else           n += streamRemoteEntitiesIntoSnapshot(remoteArr, snapTenantP);
    }

    ldRegCacheMatchRelease(matchV, matchN);
  }

  // 3) Split-mode only: post-merge filter scan over the snap-tenant.
  //    Returns the survivor count, which is the value the caller wants
  //    for snapshotQueriesDetails (no-split skipped this and returns
  //    the running tally of streamed entities).
  if (splitMode)
    return postFilterSnapshotTenant(snapTenantP, queryP);

  return n;
}



//
// pickStatus - aggregate per-query outcomes into the snapshot status.
//
// § 16.2.4:
//   - success: all queries successful AND at least one yielded a result
//   - partial: at least one query yielded a result, others failed/empty
//   - empty:   at least one ran successfully, but ALL yielded nothing
//   - failure: nothing else applies (no successful runs at all, or no queries)
//
static const char* pickStatus(int nSuccess, int nEmpty, int nFailure)
{
  if (nSuccess + nEmpty + nFailure == 0) return "failure";

  if (nSuccess > 0 && nFailure == 0 && nEmpty == 0) return "success";
  if (nSuccess > 0)                                  return "partial";
  if (nFailure == 0 && nEmpty > 0)                   return "empty";
  return "failure";
}



//
// statusFromString - mirror the string back onto the cache item enum.
//
static LdSnapshotStatus statusFromString(const char* s)
{
  if (strcmp(s, "success") == 0) return LdSnapshotSuccess;
  if (strcmp(s, "partial") == 0) return LdSnapshotPartial;
  if (strcmp(s, "empty")   == 0) return LdSnapshotEmpty;
  return LdSnapshotFailure;
}



static bool execQueries(LdSnapshotCache* cacheP, LdSnapshotCacheItem* itemP, Tenant* tenantP);

bool ldSnapshotExecQueries(LdSnapshotCache*     cacheP,
                           LdSnapshotCacheItem* itemP,
                           Tenant*              tenantP)
{
  //
  // The capture COPIES entities into the snapshot: no history of its own (--troe corDB records one on
  // every write) - the history comes with snapshotTemporalQueries, or not at all
  //
  bool skip = corNgsild.troeSkip;

  corNgsild.troeSkip = true;
  bool ok = execQueries(cacheP, itemP, tenantP);
  corNgsild.troeSkip = skip;

  return ok;
}



static bool execQueries(LdSnapshotCache* cacheP, LdSnapshotCacheItem* itemP, Tenant* tenantP)
{
  if (itemP == NULL || itemP->tree == NULL) return false;

  //
  // The item is pinned by the caller. Its tree's member list is changed by PATCH (under the
  // cache's wrlock) while this runs, so: the lookup under the rdlock - snapshotQueries itself is
  // immutable (PATCH refuses it), so iterating it below needs no lock - and the grafting of the
  // details and the status update at the end under the wrlock.
  //
  ldSnapshotCacheRdLock(cacheP);
  CorNode* qListP  = corTreeLookup(itemP->tree, "snapshotQueries");
  ldSnapshotCacheUnlock(cacheP);
  // Build the details array directly in the cache's persistent allocator
  // (NULL = malloc) so the data outlives the request / worker thread.
  CorNode* detailsP = corTreeArray(NULL, "snapshotQueriesDetails");
  int nSuccess = 0, nEmpty = 0, nFailure = 0;

  if (qListP != NULL && qListP->type == CorArray)
  {
    for (CorNode* queryP = qListP->value.head; queryP != NULL; queryP = queryP->next)
    {
      CorNode* detail = corTreeObject(NULL, NULL);

      const char* result;
      int matched = runOneQuery(itemP, queryP, tenantP);
      if      (matched > 0)  { result = "success"; nSuccess++; }
      else if (matched == 0) { result = "empty";   nEmpty++;   }
      else                    { result = "failure"; nFailure++; }

      corTreeChildAdd(detail, corTreeString(NULL, "resultStatus", (char*) result));
      corTreeChildAdd(detailsP, detail);
    }
  }

  ldSnapshotCacheWrLock(cacheP);

  // Append snapshotQueriesDetails to itemP->tree if any queries ran.
  if (detailsP->value.head != NULL)
  {
    CorNode* existing = corTreeLookup(itemP->tree, "snapshotQueriesDetails");
    if (existing != NULL)
    {
      // itemP->tree is an all-malloc clone — corTreeChildRemove only unlinks, so
      // free the previous details to avoid orphaning it on a re-run.
      corTreeChildRemove(itemP->tree, existing);
      corTreeFree(existing);
    }
    corTreeChildAdd(itemP->tree, detailsP);
  }
  else
    corTreeFree(detailsP); // empty (no queries ran) — never grafted, so free it

  const char* status = pickStatus(nSuccess, nEmpty, nFailure);

  // Update snapshotStatus on the cached tree.
  CorNode* sCachedP = corTreeLookup(itemP->tree, "snapshotStatus");
  if (sCachedP != NULL && sCachedP->type == CorString)
    sCachedP->value.s = (char*) status;

  itemP->status = statusFromString(status);

  ldSnapshotCacheUnlock(cacheP);

  return true;
}
