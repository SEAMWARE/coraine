#ifndef DB_DBQUERYFILTER_H_
#define DB_DBQUERYFILTER_H_

//
// FILE            DbQueryFilter.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool
#include <stdint.h>                                      // int64_t

#include "corNgsild/LdGeoRel.h"                           // LdGeoRel
#include "corNgsild/LdQ.h"                               // LdQNode
#include "corNgsild/LdScopeExpr.h"                        // LdScopeExpr
#include "corNgsild/LdTypeExpr.h"                         // LdTypeExpr
#include "corNgsild/LdEntitySelector.h"                   // LdEntitySelector



// -----------------------------------------------------------------------------
//
// DbQueryFilter - filter criteria for entity queries
//
typedef struct DbQueryFilter
{
  char**       idV;        // NULL-terminated array of entity IDs (or NULL = no filter)
  char*        idPattern;  // regex pattern for entity ID matching (or NULL = no filter)
  char**       typeV;      // NULL-terminated array of expanded type URIs (simple OR only)
  LdTypeExpr*  typeExpr;   // parsed type selection expression (OR-of-AND, or NULL)

  LdScopeExpr* scopeExpr;  // parsed scopeQ expression (OR-of-AND, or NULL)
  LdQNode*     qExpr;     // parsed q expression tree (or NULL)

  // Geo-query
  LdGeoRel*  geoRel;       // parsed georel (or NULL = no geo filter)
  char*      geometry;     // reference geometry type ("Point", "Polygon", ...)
  char*      coordinates;  // reference geometry coordinates (JSON array string)
  char*      geoproperty;  // expanded IRI of the geoproperty to query

  // Sort-by-distance (§ 7.6.2.2, orderBy=<geoprop>;dist-asc|dist-desc) — orthogonal
  // to the geoRel filter. When distGeoproperty != NULL the plugin ranks entities by
  // distance from distFrom to that GeoProperty (nearest first, or farthest if
  // distDesc), attaching each entity's `geoDistance`; entities lacking the
  // GeoProperty rank last. The reference geometry is distGeometry (at the end of
  // the struct), Point when NULL.
  char*      distGeoproperty;  // expanded IRI of the GeoProperty to sort by (NULL = no dist-sort)
  char*      distFrom;         // reference geometry coordinates (JSON array string)
  bool       distDesc;         // true → farthest first (dist-desc)

  int     limit;      // max entities to return; 0 = count only, no entities
  int     offset;     // entities to skip
  bool    count;      // whether to compute total count
  int64_t totalCount; // OUTPUT: total count (set by plugin when count==true)

  //
  // unpaged - return EVERY match; limit and offset do not apply
  //
  // Set when the caller cannot let the store paginate because it has to order
  // the result itself first (orderBy, § 7.6: the store's order is
  // createdAt/_id and the broker re-orders, so a store-side page is the wrong
  // page - see getEntities.c::brokerPaginates).
  //
  // Its own field rather than a value of `limit`, because `limit` already
  // carries two meanings - a page size, and 0 for count-only - and "give me
  // everything" is a third concept, not a third value. A large sentinel would
  // have been a cap pretending to be a promise.
  //
  bool    unpaged;

  // OUTPUT: error reporting from plugin → service routine.
  // The plugin fills these in when returning DB_BAD_INPUT or DB_ERR;
  // the service routine maps them onto ldError so the caller sees a
  // useful ProblemDetails body (not the generic 500 placeholder).
  //
  // errType / errTitle MUST point at string-literal lifetime (e.g. one
  // of the LD_ERROR_* macros in corNgsild/LdProblem.h) — ldError stores
  // them as raw pointers without copying.
  int           errStatus;       // HTTP status to surface (400, 500, …)
  const char*   errType;         // ProblemDetails type URI (LD_ERROR_*)
  const char*   errTitle;        // ProblemDetails title (string literal)
  char          errDetail[512];  // human-readable detail from the storage layer
                                 // (sized to fit mongo's bson_error_t.message,
                                 // which is 504 bytes)

  //
  // maxBytes - the byte budget of the fetch (--maxResponseSize; 0 = none)
  //
  // The plugin adds up an estimate of each entity's size AS IT FETCHES IT
  // (mongoc: the BSON document's length, corDB: the bytes its copy takes in the
  // request's allocator) and stops before the entity that would take the sum past maxBytes.
  // It never skips one to take a smaller one after it - the page stays a prefix
  // of the result set, so the next page can start where this one stopped.
  //
  // A second, independent bound beside `limit`, not a value of it: whichever
  // binds first ends the page. totalCount is unaffected - it counts every match.
  //
  int64_t maxBytes;   // input: 0 = no budget
  bool    budgetHit;  // OUTPUT: the fetch stopped because the next entity did not fit
                      //         (the entities returned are the array's length)

  //
  // idsOnly - return each match as { "id": <entity id> } and nothing more
  //
  // For an EntityMap (getEntities.c): it freezes the SET of matching entities - their ids, in the
  // store's order - and the pages fetch the entities. Materialising every match whole, to keep its
  // id, cost a full entity per match for a map that holds a string per match.
  //
  // A plugin that does not know the field returns the entities whole, which is still correct.
  // LAST in the struct (as maxBytes and budgetHit before it): a plugin built against an older
  // header has the same layout up to here.
  //
  bool    idsOnly;

  //
  // seek - a page that starts at a POSITION in the order, not at an offset (seekId != NULL)
  //
  // The order is the default one - (createdAt, id) - and the position one entity's (seekCreatedAt,
  // seekId), as the store gives them back (the entity's integer "createdAt" and its "id"). The page is
  // the first `limit` matches after it (seekBefore false), or the last `limit` before it, NEAREST
  // FIRST (seekBefore true - the caller turns them around). offset is 0, count false (the count of
  // the query is the caller's, without the position), and never with unpaged, orderBy, georel=near
  // or a distance order.
  //
  // MongoDB: an index range from the position on, {type, createdAt, _id} or {createdAt, _id} - no
  // skip. corDB: the store's list is its creation order - the walk starts at the position's entity
  // (the id index), or, when that entity is gone, where its createdAt is.
  //
  // LAST in the struct (as idsOnly before it): a plugin built against an older header has the same
  // layout up to here. One that does not know the fields would answer as if there were no position -
  // the first page again, and a client following `next` forever: a plugin that pages by position says
  // so on every entity query (seekable, an OUTPUT), and the broker makes position links only then.
  //
  int64_t seekCreatedAt;
  char*   seekId;
  bool    seekBefore;
  bool    seekable;     // OUTPUT: the plugin honours seekId (set on every query, with a position or not)

  //
  // distGeometry - the type of the reference geometry of a distance order (?orderGeometry, § 7.6.2)
  //
  // Any GeoJSON geometry but a GeometryCollection; NULL means Point. Its coordinates are distFrom.
  // The distance of an entity is the shortest one between its GeoProperty and the reference.
  //
  // LAST in the struct (as seekable before it): a plugin built against an older header has the same
  // layout up to here, and orders by the distance from a Point - which a reference of another
  // geometry's coordinates does not parse as: every entity then lacks a distance.
  //
  char*   distGeometry;

  //
  // selectorV - a query of several EntitySelectors (TS 104-175 § 5.2.6.6.3, corNgsild/LdEntitySelector.h): an entity
  // matches when ONE of them matches it - its id (or, without ids, its idPattern) and its type selection - beside
  // the filters above. With selectors, idV and idPattern are NULL and typeV / typeExpr are the selectors' types in
  // OR (the set the selectors narrow - which entity lists a store may walk); selectorCount 0: none.
  //
  // The idPatterns come compiled (LdEntitySelector.idRe): ldEntityMatchSelectors matches with them.
  //
  // LAST in the struct, as the fields before it: a plugin built against an older header has the same layout up to
  // here.
  //
  LdEntitySelector* selectorV;
  int               selectorCount;

  //
  // noAttrTimes - the reader shows no createdAt / modifiedAt below the entity: a store that keeps them in a form of
  // its own (corDB: an attribute's times inherited from its entity, left out) need not put them back. A plugin that
  // does not know the field returns them, which is still correct - the render strips them.
  //
  // LAST in the struct, as the fields before it.
  //
  bool              noAttrTimes;
} DbQueryFilter;



// -----------------------------------------------------------------------------
//
// DB_QUERY_FILTER_MAX_BYTES - this header has DbQueryFilter.maxBytes and DbQueryFilter.budgetHit
//
// A plugin built outside this tree (corDB) tests it, so it builds against a coraine
// with and without them.
//
#define DB_QUERY_FILTER_MAX_BYTES

// -----------------------------------------------------------------------------
// DB_QUERY_FILTER_IDS_ONLY - this header has DbQueryFilter.idsOnly
#define DB_QUERY_FILTER_IDS_ONLY

// -----------------------------------------------------------------------------
// DB_QUERY_FILTER_SEEK - this header has DbQueryFilter.seekCreatedAt, seekId and seekBefore
#define DB_QUERY_FILTER_SEEK

// -----------------------------------------------------------------------------
// DB_QUERY_FILTER_NO_ATTR_TIMES - this header has DbQueryFilter.noAttrTimes
#define DB_QUERY_FILTER_NO_ATTR_TIMES

// -----------------------------------------------------------------------------
// DB_QUERY_FILTER_DIST_GEOMETRY - this header has DbQueryFilter.distGeometry
#define DB_QUERY_FILTER_DIST_GEOMETRY

#endif  // DB_DBQUERYFILTER_H_
