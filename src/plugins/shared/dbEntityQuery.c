//
// FILE            dbEntityQuery.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// An entity query that needs no store - see dbEntityQuery.h. corDB's query (corDbEntityQuery.c) is where this
// comes from: the same matching, ordering and paging.
//
#include <stdbool.h>                                       // bool
#include <stdint.h>                                        // int64_t
#include <stdlib.h>                                        // qsort
#include <limits.h>                                     // INT_MAX
#include <string.h>                                        // strcmp
#include <regex.h>                                         // regcomp, regexec, regfree

#include "corAlloc/corAlloc.h"                             // corAlloc
#include "corTree/CorNode.h"                               // CorNode
#include "corTree/corTreeBuilder.h"                        // corTreeArray, corTreeObject, corTreeString, corTreeFloat, corTreeChildAdd
#include "corTree/corTreeLookup.h"                         // corTreeLookup
#include "corJson/corJsonRenderSize.h"                     // corJsonFastRenderSize
#include "corRest/CorRestState.h"                          // corRest
#include "corNgsild/LdQ.h"                                 // LdQNode
#include "corNgsild/LdVocab.h"                             // LD_VOCAB_SCOPE
#include "corNgsild/LdGeoRel.h"                            // LdGeoRel, LdGeoNear
#include "corNgsild/ldEntityMatch.h"                       // ldEntityMatchType, ldEntityMatchScope, ldEntityMatchQ, ldEntityMatchSelectors

#include "db/DbDriver.h"                                   // DB_OK, DB_ERR
#include "db/DbQueryFilter.h"                              // DbQueryFilter
#include "shared/geoMatch.h"                               // geoMatch
#include "shared/dbEntityQuery.h"                          // Own interface



// -----------------------------------------------------------------------------
//
// matchStringV - is value in the NULL-terminated strV?
//
static bool matchStringV(const char* value, char** strV)
{
  for (int ix = 0; strV[ix] != NULL; ix++)
  {
    if (strcmp(value, strV[ix]) == 0)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// qSubTimesUsed - does the q name a time the store may leave out: the entity's modifiedAt, an attribute's (or
// sub-attribute's) createdAt or modifiedAt?
//
static bool qSubTimesUsed(LdQNode* nodeP)
{
  if (nodeP == NULL)
    return false;

  if (nodeP->type == LdQTermNode)
  {
    if ((nodeP->term.subPathN == 0) && (strcmp(nodeP->term.attr, "modifiedAt") == 0))
      return true;

    for (int ix = 0; ix < nodeP->term.subPathN; ix++)
    {
      if ((strcmp(nodeP->term.subPathV[ix], "createdAt") == 0) || (strcmp(nodeP->term.subPathV[ix], "modifiedAt") == 0))
        return true;
    }

    return false;
  }

  if ((nodeP->type == LdQAndNode) || (nodeP->type == LdQOrNode))
  {
    for (int ix = 0; ix < nodeP->group.count; ix++)
    {
      if (qSubTimesUsed(nodeP->group.childV[ix]))
        return true;
    }
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// dbEntityQueryMatcherInit - see dbEntityQuery.h
//
void dbEntityQueryMatcherInit(DbEntityQueryMatcher* mP, DbQueryFilter* filterP, DbEntityQueryQView qView)
{
  mP->filterP     = filterP;
  mP->idReOk      = false;
  mP->qView       = NULL;
  mP->distFilterP = NULL;

  if (filterP == NULL)
    return;

  if (filterP->idPattern != NULL)
    mP->idReOk = (regcomp(&mP->idRe, filterP->idPattern, REG_EXTENDED | REG_NOSUB) == 0);

  if ((qView != NULL) && (qSubTimesUsed(filterP->qExpr) == true))
    mP->qView = qView;

  //
  // § 7.6.2 sort-by-distance - a near filter of its own, the distance from the reference geometry (distFrom, of
  // the type distGeometry names - Point when NULL) to the named GeoProperty. Beside a georel too: the georel
  // filters, this orders.
  //
  if (filterP->distGeoproperty != NULL)
  {
    mP->distRel                = (LdGeoRel) { LdGeoNear, -1, -1 };
    mP->distFilter             = *filterP;
    mP->distFilter.geoRel      = &mP->distRel;
    mP->distFilter.geometry    = (filterP->distGeometry != NULL) ? filterP->distGeometry : (char*) "Point";
    mP->distFilter.coordinates = filterP->distFrom;
    mP->distFilter.geoproperty = filterP->distGeoproperty;
    mP->distFilterP            = &mP->distFilter;
  }
}



// -----------------------------------------------------------------------------
//
// dbEntityQueryMatcherRelease - see dbEntityQuery.h
//
void dbEntityQueryMatcherRelease(DbEntityQueryMatcher* mP)
{
  if (mP->idReOk == true)
    regfree(&mP->idRe);

  mP->idReOk = false;
}



// -----------------------------------------------------------------------------
//
// dbEntityQueryMatch - see dbEntityQuery.h
//
bool dbEntityQueryMatch(DbEntityQueryMatcher* mP, CorNode* eP, double* distP)
{
  DbQueryFilter* filterP  = mP->filterP;
  double         dist     = -1;

  *distP = -1;

  if (filterP == NULL)
    return true;

  CorNode*    idP      = corTreeLookup(eP, "id");
  const char* entityId = ((idP != NULL) && (idP->type == CorString)) ? idP->value.s : NULL;

  if (filterP->idV != NULL)
  {
    if ((entityId == NULL) || (matchStringV(entityId, filterP->idV) == false))
      return false;
  }

  if (filterP->idPattern != NULL)
  {
    if ((entityId == NULL) || (mP->idReOk == false) || (regexec(&mP->idRe, entityId, 0, NULL, 0) != 0))
      return false;
  }

  //
  // Several EntitySelectors (a POST Query): one of them matches - their idPatterns come compiled
  //
  if ((filterP->selectorCount > 0) && (ldEntityMatchSelectors(entityId, corTreeLookup(eP, "type"), filterP->selectorV, filterP->selectorCount) == false))
    return false;

  if (filterP->typeExpr != NULL)
  {
    if (ldEntityMatchType(corTreeLookup(eP, "type"), filterP->typeExpr) == false)
      return false;
  }
  else if (filterP->typeV != NULL)
  {
    CorNode* typeP = corTreeLookup(eP, "type");
    bool     found = false;

    if (typeP == NULL)
      return false;

    if (typeP->type == CorString)
      found = matchStringV(typeP->value.s, filterP->typeV);
    else if (typeP->type == CorArray)
    {
      for (CorNode* elemP = typeP->value.head; (elemP != NULL) && (found == false); elemP = elemP->next)
      {
        if (elemP->type == CorString)
          found = matchStringV(elemP->value.s, filterP->typeV);
      }
    }

    if (found == false)
      return false;
  }

  if (filterP->scopeExpr != NULL)
  {
    if (ldEntityMatchScope(corTreeLookup(eP, LD_VOCAB_SCOPE), filterP->scopeExpr) == false)
      return false;
  }

  if (filterP->qExpr != NULL)
  {
    CorNode* matchP = (mP->qView != NULL) ? mP->qView(eP) : eP;

    if (ldEntityMatchQ(matchP, filterP->qExpr) == false)
      return false;
  }

  if (filterP->geoRel != NULL)
  {
    if (geoMatch(eP, filterP, &dist) == false)
      return false;
  }

  if (mP->distFilterP != NULL)
  {
    //
    // The distance from the order's reference geometry - replacing a georel=near's, which is from the georel's
    // reference. An entity without the GeoProperty keeps -1: it is kept, and ranks last.
    //
    dist = -1;
    geoMatch(eP, mP->distFilterP, &dist);
  }

  *distP = dist;
  return true;
}



// -----------------------------------------------------------------------------
//
// dbEntityQueryNeeded - see dbEntityQuery.h
//
int dbEntityQueryNeeded(DbQueryFilter* filterP)
{
  if ((filterP == NULL) || (filterP->limit <= 0) || (filterP->unpaged == true) || (filterP->count == true))
    return 0;

  if ((filterP->distGeoproperty != NULL) || ((filterP->geoRel != NULL) && (filterP->geoRel->rel == LdGeoNear)))
    return 0;

  return (filterP->offset > INT_MAX - filterP->limit)? INT_MAX : filterP->offset + filterP->limit;
}



// -----------------------------------------------------------------------------
//
// nearCompare - ascending by distance, nearest first
//
static int nearCompare(const void* a, const void* b)
{
  double da = ((const DbEntityQueryCand*) a)->dist;
  double db = ((const DbEntityQueryCand*) b)->dist;

  return (da < db) ? -1 : ((da > db) ? 1 : 0);
}



// -----------------------------------------------------------------------------
//
// distCompare - § 7.6.2.2: the entities that convey the GeoProperty (dist >= 0) first, by distance - ascending,
// or descending when distDesc (a thread-local: qsort has no context argument); the others last
//
static __thread bool distDesc;

static int distCompare(const void* a, const void* b)
{
  double da = ((const DbEntityQueryCand*) a)->dist;
  double db = ((const DbEntityQueryCand*) b)->dist;
  bool   ga = (da >= 0);
  bool   gb = (db >= 0);

  if (ga != gb)
    return ga ? -1 : 1;

  if (ga == false)
    return 0;

  int c = (da < db) ? -1 : ((da > db) ? 1 : 0);

  return (distDesc == true) ? -c : c;
}



// -----------------------------------------------------------------------------
//
// dbEntityQueryOrder - see dbEntityQuery.h
//
void dbEntityQueryOrder(DbQueryFilter* filterP, DbEntityQueryCand* candV, int candN)
{
  if (filterP == NULL)
    return;

  if (filterP->distGeoproperty != NULL)
  {
    distDesc = filterP->distDesc;
    qsort(candV, candN, sizeof(DbEntityQueryCand), distCompare);
  }
  else if ((filterP->geoRel != NULL) && (filterP->geoRel->rel == LdGeoNear))
    qsort(candV, candN, sizeof(DbEntityQueryCand), nearCompare);
}



// -----------------------------------------------------------------------------
//
// dbEntityQueryList - see dbEntityQuery.h
//
int dbEntityQueryList(CorNode* listP, DbQueryFilter* filterP, CorNode** arrayPP)
{
  CorAlloc*            kaP    = corRest.kallocP;
  CorNode*             arrayP = corTreeArray(kaP, NULL);
  int                  needed = dbEntityQueryNeeded(filterP);
  int                  total  = 0;
  DbEntityQueryMatcher matcher;

  *arrayPP = NULL;

  if (arrayP == NULL)
    return DB_ERR;

  for (CorNode* eP = listP->value.head; eP != NULL; eP = eP->next)
    total++;

  if ((needed > 0) && (needed < total))
    total = needed;

  DbEntityQueryCand* candV = (DbEntityQueryCand*) corAlloc(kaP, sizeof(DbEntityQueryCand) * ((total > 0) ? total : 1));
  int                candN = 0;

  if (candV == NULL)
    return DB_ERR;

  dbEntityQueryMatcherInit(&matcher, filterP, NULL);

  for (CorNode* eP = listP->value.head; (eP != NULL) && ((needed == 0) || (candN < needed)); eP = eP->next)
  {
    double dist;

    if (dbEntityQueryMatch(&matcher, eP, &dist) == true)
      candV[candN++] = (DbEntityQueryCand) { eP, dist };
  }

  dbEntityQueryMatcherRelease(&matcher);

  if ((filterP != NULL) && (filterP->count == true))
    filterP->totalCount = candN;

  dbEntityQueryOrder(filterP, candV, candN);

  //
  // The page: limit 0 is count-only, unpaged every match (the caller orders and pages them). The byte budget
  // ends the page before the entity that does not fit, so it stays a prefix of the result.
  //
  int  limit   = (filterP != NULL) ? filterP->limit   : 0;
  bool unpaged = (filterP != NULL) ? filterP->unpaged : false;

  if ((filterP == NULL) || (limit > 0) || (unpaged == true))
  {
    int     from     = ((filterP == NULL) || unpaged) ? 0 : filterP->offset;
    int     n        = (from < candN) ? candN - from : 0;
    int64_t maxBytes = (filterP != NULL) ? filterP->maxBytes : 0;
    int64_t bytes    = 0;

    if ((filterP != NULL) && (unpaged == false) && (n > limit))
      n = limit;

    for (int ix = from; ix < from + n; ix++)
    {
      CorNode* eP = candV[ix].eP;

      if (maxBytes > 0)
      {
        int64_t size = corJsonFastRenderSize(eP);

        if (bytes + size > maxBytes)
        {
          filterP->budgetHit = true;
          break;
        }

        bytes += size;
      }

      if ((filterP != NULL) && (filterP->idsOnly == true))
      {
        CorNode* idP = corTreeLookup(eP, "id");

        if ((idP != NULL) && (idP->type == CorString))
        {
          CorNode* stubP = corTreeObject(kaP, NULL);

          corTreeChildAdd(stubP, corTreeString(kaP, "id", idP->value.s));
          corTreeChildAdd(arrayP, stubP);
        }
        continue;
      }

      if (candV[ix].dist >= 0)
        corTreeChildAdd(eP, corTreeFloat(kaP, "geoDistance", candV[ix].dist));

      corTreeChildAdd(arrayP, eP);                           // its next reset: listP is taken apart
    }
  }

  *arrayPP = arrayP;
  return DB_OK;
}
