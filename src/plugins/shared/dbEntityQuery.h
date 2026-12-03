#ifndef SHARED_DBENTITYQUERY_H_
#define SHARED_DBENTITYQUERY_H_

//
// FILE            dbEntityQuery.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// An entity query that needs no store: the query's filters matched against entities in the store's model (the
// broker's DB model - an attribute an object of its instances by datasetId, "@none" the default), the matches
// ordered as the query says and paged. corDB's query walks its store and its indexes with it; a TRoE's timepoint
// query runs it over the entities it rebuilt at a point in time.
//
#include <stdbool.h>                                       // bool
#include <regex.h>                                         // regex_t

#include "corTree/CorNode.h"                               // CorNode
#include "corNgsild/LdGeoRel.h"                            // LdGeoRel

#include "db/DbQueryFilter.h"                              // DbQueryFilter



// -----------------------------------------------------------------------------
//
// DbEntityQueryQView - the entity a q is matched against, for a q that names a time the store may leave out (the
// entity's modifiedAt, an attribute's createdAt or modifiedAt - corDB keeps one copy of equal times). NULL: the
// entity as it is.
//
typedef CorNode* (*DbEntityQueryQView)(CorNode* entityP);



// -----------------------------------------------------------------------------
//
// DbEntityQueryMatcher - a query's filters, made ready once per query (dbEntityQueryMatcherInit)
//
typedef struct DbEntityQueryMatcher
{
  DbQueryFilter*      filterP;
  regex_t             idRe;           // idPattern, compiled
  bool                idReOk;         // false with an idPattern: nothing matches (regcomp refused it)
  DbEntityQueryQView  qView;          // NULL unless the q names a time the store may leave out
  DbQueryFilter*      distFilterP;    // a distance order (§ 7.6.2): &distFilter, else NULL
  DbQueryFilter       distFilter;     // the query's, its georel near distRel - the reference geometry's
  LdGeoRel            distRel;
} DbEntityQueryMatcher;



// -----------------------------------------------------------------------------
//
// DbEntityQueryCand - a match and its distance (metres; -1: none - neither a near query nor a distance order)
//
typedef struct DbEntityQueryCand
{
  CorNode*  eP;
  double    dist;
} DbEntityQueryCand;



// -----------------------------------------------------------------------------
//
// dbEntityQueryMatcherInit - *mP ready for filterP (NULL: everything matches); qView: see DbEntityQueryQView.
// *mP is not moved after it (it points into itself), and is released with dbEntityQueryMatcherRelease.
//
extern void dbEntityQueryMatcherInit(DbEntityQueryMatcher* mP, DbQueryFilter* filterP, DbEntityQueryQView qView);



// -----------------------------------------------------------------------------
//
// dbEntityQueryMatcherRelease -
//
extern void dbEntityQueryMatcherRelease(DbEntityQueryMatcher* mP);



// -----------------------------------------------------------------------------
//
// dbEntityQueryMatch - does the entity match the query: id, idPattern, type, scopeQ, q, georel? *distP: its
// distance (-1: none)
//
extern bool dbEntityQueryMatch(DbEntityQueryMatcher* mP, CorNode* eP, double* distP);



// -----------------------------------------------------------------------------
//
// dbEntityQueryNeeded - how many matches the request can use, in the order of the walk; 0: every one
//
// A plain page needs the first offset+limit. Every match is needed when the caller orders them itself (unpaged),
// for a count, for a near query or a distance order (both ordered by distance after the walk), and for limit 0.
//
extern int dbEntityQueryNeeded(DbQueryFilter* filterP);



// -----------------------------------------------------------------------------
//
// dbEntityQueryOrder - the matches in the query's order: by distance for a distance order (those without the
// GeoProperty last) and for a near query, nearest first; else the order they were found in
//
extern void dbEntityQueryOrder(DbQueryFilter* filterP, DbEntityQueryCand* candV, int candN);



// -----------------------------------------------------------------------------
//
// dbEntityQueryList - the query over the caller's entities (an array, in the order of the result): matched,
// counted (filterP->totalCount), ordered, paged (offset, limit, unpaged, maxBytes, idsOnly). *arrayPP: the page,
// the caller's entities themselves - listP is taken apart - each with its geoDistance when it has one.
//
extern int dbEntityQueryList(CorNode* listP, DbQueryFilter* filterP, CorNode** arrayPP);

#endif  // SHARED_DBENTITYQUERY_H_
