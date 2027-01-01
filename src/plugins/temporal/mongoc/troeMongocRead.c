//
// FILE            troeMongocRead.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The read path: an entity's temporal representation (§ 11.3.2) and a query of them (§ 11.3.3).
//
// MongoDB selects - an entity's instances, in the window of the query, of the attributes it asks for
// (and of those q and the geo-query look at); the entities of a type, an id, an id pattern; the entities
// with an instance in the window - and the broker does the rest, on what it was given: q and the
// geo-query (ldEntityMatchQ, the current-state stores' geo matcher), the temporal page of every attribute
// (§ 6.4.7.3: lastN, firstN, offsetN, the instance cap), the byte budget, the order. The rules are
// corDB's history (corDbTroe.c) and the answer timescale's (timescaleQuery.c): the same functional tests
// check all three.
//
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // int64_t
#include <stdlib.h>                                       // malloc, realloc, free, qsort, strtod
#include <string.h>                                       // strcmp, memset
#include <stdio.h>                                        // snprintf
#include <time.h>                                         // gmtime_r, time_t, struct tm
#include <math.h>                                         // fabs
#include <mongoc/mongoc.h>                                // mongoc_*

#include "corBase/corMemory.h"                            // corRealloc
#include "corLog/corLog.h"                                // COR_E
#include "corAlloc/corAlloc.h"                            // corAlloc
#include "corAlloc/corAllocStrdup.h"                      // corAllocStrdup
#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeBuilder.h"                       // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeClone.h"                         // corTreeClone
#include "corTree/corTreeLookup.h"                        // corTreeLookup

#include "corRest/CorRestState.h"                         // corRest
#include "corNgsild/ldTemporalValue.h"                    // ldTemporalFormFromStore, ldTemporalKeyName, ldTemporalValueRender
#include "corNgsild/CorNgsild.h"                          // corNgsild (sysAttrs, orderBy)
#include "corNgsild/LdAttrType.h"                         // LdAttr*
#include "corNgsild/LdGeoRel.h"                           // LdGeoRel, LdGeoNone
#include "corNgsild/LdQ.h"                                // LdQNode
#include "corNgsild/ldCheckDateTime.h"                    // ldIsoToNanoseconds
#include "corNgsild/ldEntityMatch.h"                      // ldEntityMatchQ
#include "corNgsild/LdEntitySelector.h"                   // LdEntitySelector
#include "corNgsild/LdTypeExpr.h"                         // LdTypeExpr, LdTypeGroup
#include "corNgsild/ldSysTimestamp.h"                     // ldSysTimestampToIso
#include "corNgsild/ldTermId.h"                           // ldNodeRename

#include "db/DbQueryFilter.h"                             // DbQueryFilter
#include "troe/TroeDriver.h"                              // TroeQueryFilter, TroeRangeInfo, TROE_*
#include "shared/geoMatch.h"                              // geoMatch
#include "currentState/mongoc/mongocBsonToTree.h"         // mongocBsonToTree

#include "currentState/mongoc/mongocArrayBegin.h"         // mongocArrayBegin
#include "temporal/mongoc/troeMongocGlobals.h"            // troeMongocInstanceCap
#include "temporal/mongoc/troeMongocDoc.h"                // TroeMongocInst, troeMongocInstFromDoc
#include "temporal/mongoc/troeMongocInit.h"               // TroeMongocConn, troeMongocConnGet
#include "temporal/mongoc/troeMongocRead.h"               // Own interface



// -----------------------------------------------------------------------------
//
// Axis - the timestamp ?timeproperty filters and orders on (§ 7.2.6, default observedAt)
//
// createdAt: the instances that CREATED their attribute, deletedAt: the deletions - timescale's op
// restriction; modifiedAt and observedAt: every instance.
//
typedef enum { AxisObservedAt, AxisModifiedAt, AxisCreatedAt, AxisDeletedAt } Axis;

static Axis axisOf(TroeQueryFilter* fP)
{
  const char* tp = (fP != NULL) ? fP->timeproperty : NULL;

  if (tp == NULL)                      return AxisObservedAt;
  if (strcmp(tp, "modifiedAt") == 0)   return AxisModifiedAt;
  if (strcmp(tp, "createdAt") == 0)    return AxisCreatedAt;
  if (strcmp(tp, "deletedAt") == 0)    return AxisDeletedAt;
  return AxisObservedAt;
}

static bool onAxis(const TroeMongocInst* iP, Axis axis)
{
  if (axis == AxisCreatedAt)  return (iP->op != NULL) && (strcmp(iP->op, "created") == 0);
  if (axis == AxisDeletedAt)  return troeMongocOpDeleted(iP);
  return true;
}

static int64_t axisNs(const TroeMongocInst* iP, Axis axis)
{
  return (axis == AxisObservedAt) ? iP->observedAtNs : iP->modifiedAtNs;
}



// -----------------------------------------------------------------------------
//
// Window - ?timerel on the axis (§ 7.2.6): before is exclusive, after inclusive, between [timeAt, endTimeAt)
//
// An instance without the axis' timestamp is in no window - and, with no window, after every instance
// that has one, in either direction.
//
typedef struct Window
{
  int       rel;                                       // 0 none, 1 before, 2 after, 3 between
  int64_t   fromNs;
  int64_t   toNs;
} Window;

static int64_t isoNs(const char* iso)
{
  int64_t ns = (iso != NULL) ? ldIsoToNanoseconds(iso) : 0;
  return (ns > 0) ? ns : 0;
}

static void windowOf(TroeQueryFilter* fP, Window* wP)
{
  memset(wP, 0, sizeof(*wP));

  if ((fP == NULL) || (fP->timerel == NULL))
    return;

  wP->fromNs = (fP->timeAtNs != 0) ? (int64_t) fP->timeAtNs : isoNs(fP->timeAtIso);

  if (strcmp(fP->timerel, "before") == 0)        wP->rel = 1;
  else if (strcmp(fP->timerel, "after") == 0)    wP->rel = 2;
  else if (strcmp(fP->timerel, "between") == 0)
  {
    wP->rel  = 3;
    wP->toNs = (fP->endTimeAtNs != 0) ? (int64_t) fP->endTimeAtNs : isoNs(fP->endTimeAtIso);
  }
}

static bool inWindow(Window* wP, int64_t ns)
{
  switch (wP->rel)
  {
  case 0:  return true;
  case 1:  return (ns != 0) && (ns < wP->fromNs);
  case 2:  return (ns != 0) && (ns >= wP->fromNs);
  default: return (ns != 0) && (ns >= wP->fromNs) && (ns < wP->toNs);
  }
}



// -----------------------------------------------------------------------------
//
// attrWanted - is the attribute in ?attrs (none given: all are)
//
static bool attrWanted(TroeQueryFilter* fP, const char* attrName)
{
  if ((fP == NULL) || (fP->attrV == NULL) || (fP->attrV[0] == NULL))
    return true;

  for (char** aP = fP->attrV; *aP != NULL; aP++)
  {
    if (strcmp(*aP, attrName) == 0)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// datasetWanted - is the instance's datasetId in ?datasetId ("@none": the default instance)
//
static bool datasetWanted(TroeQueryFilter* fP, const char* datasetId)
{
  if ((fP == NULL) || (fP->datasetIdV == NULL) || (fP->datasetIdV[0] == NULL))
    return true;

  for (char** dP = fP->datasetIdV; *dP != NULL; dP++)
  {
    if (strcmp(*dP, "@none") == 0)
    {
      if (datasetId == NULL)
        return true;
    }
    else if ((datasetId != NULL) && (strcmp(*dP, datasetId) == 0))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// InstVec - instances read, a vector that grows (malloc - freed by its reader)
//
typedef struct InstVec
{
  TroeMongocInst*  v;
  int              n;
  int              max;
} InstVec;

static bool instVecPush(InstVec* vP, TroeMongocInst* iP)
{
  if (vP->n == vP->max)
  {
    int              max  = (vP->max == 0) ? 64 : vP->max * 2;
    TroeMongocInst*  newV = (TroeMongocInst*) corRealloc(vP->v, max * sizeof(TroeMongocInst));

    if (newV == NULL)
      return false;

    vP->v   = newV;
    vP->max = max;
  }

  iP->ix        = vP->n;
  vP->v[vP->n++] = *iP;
  return true;
}

static void instVecFree(InstVec* vP)
{
  if (vP->v != NULL)
    free(vP->v);
  memset(vP, 0, sizeof(*vP));
}



// -----------------------------------------------------------------------------
//
// lastNCursor - with ?lastN, the instances the page can take, selected by MongoDB: per (entity, attribute,
// datasetId) the offsetN + lastN + 1 last on the axis, in entityDoc's order (pickCompare: the axis time, then
// modifiedAt, descending - an instance without the axis time last). entityDoc then pages them as it pages the
// whole window - the + 1 tells it there are more (§ 6.4.7.3). Without it the whole window came to the broker:
// a series' every instance for its last ten.
//
// NULL - read the window whole - when the page is not lastN's, or q or a geo-query must see every instance
// first (§ 11.3.3: the instances that meet q, then the last N of those).
//
static bool geoOn(TroeQueryFilter* fP);
static int  vectorLength(char** v);

static mongoc_cursor_t* lastNCursor(mongoc_collection_t* collP, const bson_t* filterP, TroeQueryFilter* fP)
{
  if ((fP == NULL) || (fP->lastN <= 0) || (fP->qTree != NULL) || geoOn(fP))
    return NULL;

  int64_t k = (int64_t) fP->offsetN + fP->lastN + 1;
  bson_t  sortBy;

  bson_init(&sortBy);
  if (axisOf(fP) == AxisObservedAt)
    BSON_APPEND_INT32(&sortBy, "o", -1);
  BSON_APPEND_INT32(&sortBy, "m", -1);

  bson_t* pipelineP = BCON_NEW("pipeline", "[",
                                 "{", "$match", BCON_DOCUMENT(filterP), "}",
                                 "{", "$group", "{",
                                   "_id", "{", "e", BCON_UTF8("$meta.e"), "a", BCON_UTF8("$meta.a"), "d", BCON_UTF8("$d"), "}",
                                   "top", "{", "$topN", "{",
                                     "n",      BCON_INT64(k),
                                     "sortBy", BCON_DOCUMENT(&sortBy),
                                     "output", BCON_UTF8("$$ROOT"),
                                   "}", "}",
                                 "}", "}",
                                 "{", "$unwind", BCON_UTF8("$top"), "}",
                                 "{", "$replaceRoot", "{", "newRoot", BCON_UTF8("$top"), "}", "}",
                               "]");

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);

  bson_destroy(pipelineP);
  bson_destroy(&sortBy);
  return cursorP;
}



// -----------------------------------------------------------------------------
//
// cursorRead - the instances a cursor gives, decoded into the request's arena; the cursor destroyed. *nP (when
// not NULL): how many; *lastTP (when not NULL): the t of the last, as stored (-1: none), and *lastTNP how many of
// the last ones in a row have it
//
static bool cursorRead(mongoc_cursor_t* cursorP, InstVec* vP, int* nP, int64_t* lastTP, int* lastTNP)
{
  const bson_t* docP;
  bson_error_t  error;
  bool          ok = true;
  int           n  = 0;

  if (lastTP != NULL)
  {
    *lastTP  = -1;
    *lastTNP = 0;
  }

  while (mongoc_cursor_next(cursorP, &docP))
  {
    TroeMongocInst inst;

    if (troeMongocInstFromDoc(corRest.kallocP, docP, &inst) == false)
      continue;

    if (instVecPush(vP, &inst) == false)
    {
      COR_E("mongoc TRoE: out of memory reading the history");
      ok = false;
      break;
    }

    ++n;

    bson_iter_t it;

    if ((lastTP != NULL) && bson_iter_init_find(&it, docP, "t") && BSON_ITER_HOLDS_DATE_TIME(&it))
    {
      int64_t t = bson_iter_date_time(&it);

      *lastTNP = (t == *lastTP) ? *lastTNP + 1 : 1;
      *lastTP  = t;
    }
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the history: %s", error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);

  if (nP != NULL)
    *nP = n;

  return ok;
}



// -----------------------------------------------------------------------------
//
// seriesFind - the instances of one series (entity, attribute) in the read's window, newest first on t
//
// oExists: 1 those with an observedAt, 0 those without, -1 both. tMs >= 0: only those whose t is tMs. limit 0: no
// limit. The series' equality and the read's filter are an $and - the read's own may name the entity or the
// attribute already ($in).
//
static mongoc_cursor_t* seriesFind(mongoc_collection_t* collP, const bson_t* filterP, const char* e, const char* a, int oExists, int64_t tMs, int64_t limit)
{
  bson_t f;
  bson_t and;
  bson_t series;
  bson_t exists;

  bson_init(&f);
  mongocArrayBegin(&f, "$and", -1, &and);
  BSON_APPEND_DOCUMENT(&and, "0", filterP);
  BSON_APPEND_DOCUMENT_BEGIN(&and, "1", &series);
  BSON_APPEND_UTF8(&series, "meta.e", e);
  BSON_APPEND_UTF8(&series, "meta.a", a);

  if (oExists >= 0)
  {
    BSON_APPEND_DOCUMENT_BEGIN(&series, "o", &exists);
    BSON_APPEND_BOOL(&exists, "$exists", oExists == 1);
    bson_append_document_end(&series, &exists);
  }

  if (tMs >= 0)
    BSON_APPEND_DATE_TIME(&series, "t", tMs);

  bson_append_document_end(&and, &series);
  bson_append_array_end(&f, &and);

  bson_t* optsP = (limit > 0) ? BCON_NEW("sort", "{", "t", BCON_INT32(-1), "}", "limit", BCON_INT64(limit)) : NULL;

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &f, optsP, NULL);

  if (optsP != NULL)
    bson_destroy(optsP);
  bson_destroy(&f);

  return cursorP;
}



// -----------------------------------------------------------------------------
//
// seriesLastRead - the last `limit` instances of one series on t (seriesFind), into vP; *nP: how many
//
// t is in milliseconds, the instances' times in nanoseconds: those that share the last one's t may order either
// way, so they are all read (a second find, t equal to the last one's as stored) - the page orders them
// (pickCompare). Those read first with that t are dropped before: the second find reads them again.
//
static bool seriesLastRead(mongoc_collection_t* collP, const bson_t* filterP, const char* e, const char* a, int oExists, int64_t limit, InstVec* vP, int* nP)
{
  int64_t lastMs;
  int     lastN;
  int     tieN;

  if (cursorRead(seriesFind(collP, filterP, e, a, oExists, -1, limit), vP, nP, &lastMs, &lastN) == false)
    return false;

  if ((*nP < limit) || (lastMs < 0))
    return true;

  vP->n -= lastN;                                        // read again by the tie read, with every other of that t

  if (cursorRead(seriesFind(collP, filterP, e, a, oExists, lastMs, 0), vP, &tieN, NULL, NULL) == false)
    return false;

  *nP = *nP - lastN + tieN;
  return true;
}



// -----------------------------------------------------------------------------
//
// seriesNewestRead - lastNIndexRead's read of one series: its k newest on t - those with an observedAt first on
// the observedAt axis, then, when they are not enough and unobserved, those without
//
static bool seriesNewestRead(mongoc_collection_t* collP, const bson_t* filterP, const char* e, const char* a, bool observed, bool unobserved, int64_t k, InstVec* vP)
{
  int n;

  if (seriesLastRead(collP, filterP, e, a, observed ? 1 : -1, k, vP, &n) == false)
    return false;

  if ((unobserved == true) && (n < k))
  {
    int rest;
    return seriesLastRead(collP, filterP, e, a, 0, k - n, vP, &rest);
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// lastNIndexRead - with ?lastN, the instances the page can take, read through the index: per series (entity,
// attribute) the offsetN + lastN + 1 last on t, newest first - MongoDB reads the newest buckets of the series and
// stops (its bounded sort), where lastNCursor's $topN reads the whole window. *doneP false: not for this read -
// lastNCursor, or the whole window, reads it.
//
// For a read on the axis t holds (the observedAt in layout 2, the modifiedAt in layout 1 - troeMongocTime), without
// q or a geo-query (§ 11.3.3: they see every instance first), of series without a datasetId - those are paged per
// datasetId, and d is no part of a series' meta: a history with datasetIds is read by $topN. On the observedAt axis,
// an instance without one sorts last (pickCompare): those are read after the others, when they are not enough.
//
static bool lastNIndexRead(mongoc_collection_t* collP, const bson_t* filterP, const char* entityId, TroeQueryFilter* fP, bool tObserved, InstVec* vP, bool* doneP)
{
  *doneP = false;

  if ((fP == NULL) || (fP->lastN <= 0) || (fP->qTree != NULL) || geoOn(fP))
    return true;

  Axis axis     = axisOf(fP);
  bool observed = (axis == AxisObservedAt);

  if (observed != tObserved)
    return true;

  //
  // A datasetId in the read's window: MongoDB answers from the buckets' bounds, without opening one
  //
  bson_t           dFilter;
  bson_t           and;
  bson_t*          dOptsP   = BCON_NEW("limit", BCON_INT64(1), "projection", "{", "_id", BCON_INT32(1), "}");
  const bson_t*    docP;
  bool             datasets;

  bson_init(&dFilter);
  mongocArrayBegin(&dFilter, "$and", -1, &and);
  BSON_APPEND_DOCUMENT(&and, "0", filterP);
  bson_t* existsP = BCON_NEW("d", "{", "$exists", BCON_BOOL(true), "}");
  BSON_APPEND_DOCUMENT(&and, "1", existsP);
  bson_append_array_end(&dFilter, &and);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &dFilter, dOptsP, NULL);
  bson_error_t     error;

  datasets = mongoc_cursor_next(cursorP, &docP);

  bool failed = mongoc_cursor_error(cursorP, &error);

  mongoc_cursor_destroy(cursorP);
  bson_destroy(existsP);
  bson_destroy(dOptsP);
  bson_destroy(&dFilter);

  if (failed == true)
  {
    COR_E("mongoc TRoE: reading the history: %s", error.message);
    return false;
  }

  if (datasets == true)
    return true;

  //
  // Those without an observedAt: none in a window on the observedAt - not looked for (a find of them would open
  // every bucket of the series to find none)
  //
  Window window;

  windowOf(fP, &window);

  bool    unobserved = (observed == true) && (window.rel == 0);
  int64_t k          = (int64_t) fP->offsetN + fP->lastN + 1;
  bool    ok         = true;
  int     attrN      = vectorLength(fP->attrV);

  //
  // One entity, its attributes named: those are the series
  //
  if ((entityId != NULL) && (attrN > 0))
  {
    for (int ix = 0; (ix < attrN) && (ok == true); ix++)
    {
      bool again = false;                                // attrs=A,A: one series, read once

      for (int jx = 0; (jx < ix) && (again == false); jx++)
        again = (strcmp(fP->attrV[jx], fP->attrV[ix]) == 0);

      if (again == false)
        ok = seriesNewestRead(collP, filterP, entityId, fP->attrV[ix], observed, unobserved, k, vP);
    }

    *doneP = ok;
    return ok;
  }

  //
  // Else the series of the read - from the buckets' meta: MongoDB groups them without opening one
  //
  bson_t* pipelineP = BCON_NEW("pipeline", "[",
                                 "{", "$match", BCON_DOCUMENT(filterP), "}",
                                 "{", "$group", "{", "_id", "{", "e", BCON_UTF8("$meta.e"), "a", BCON_UTF8("$meta.a"), "}", "}", "}",
                               "]");

  cursorP = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);
  bson_destroy(pipelineP);

  while ((ok == true) && mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t it;
    const char* e = NULL;
    const char* a = NULL;

    if (bson_iter_init(&it, docP) && bson_iter_find_descendant(&it, "_id.e", &it))
      e = BSON_ITER_HOLDS_UTF8(&it) ? bson_iter_utf8(&it, NULL) : NULL;
    if (bson_iter_init(&it, docP) && bson_iter_find_descendant(&it, "_id.a", &it))
      a = BSON_ITER_HOLDS_UTF8(&it) ? bson_iter_utf8(&it, NULL) : NULL;

    if ((e == NULL) || (a == NULL))
      continue;

    //
    // The cursor's documents live till its next: the names copied into the request's arena
    //
    e  = corAllocStrdup(corRest.kallocP, e);
    a  = corAllocStrdup(corRest.kallocP, a);
    ok = seriesNewestRead(collP, filterP, e, a, observed, unobserved, k, vP);
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the history: %s", error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);

  *doneP = ok;
  return ok;
}



// -----------------------------------------------------------------------------
//
// instancesRead - the instances a find gives, decoded into the request's arena; entityId: the one entity of the
// filter (NULL: not one); tObserved: the history's layout (t holds the observedAt)
//
static bool instancesRead(mongoc_collection_t* collP, const bson_t* filterP, const char* entityId, TroeQueryFilter* fP, bool tObserved, InstVec* vP)
{
  bool done;

  if (lastNIndexRead(collP, filterP, entityId, fP, tObserved, vP, &done) == false)
    return false;

  if (done == true)
    return true;

  mongoc_cursor_t* cursorP = lastNCursor(collP, filterP, fP);

  if (cursorP == NULL)
    cursorP = mongoc_collection_find_with_opts(collP, filterP, NULL, NULL);

  return cursorRead(cursorP, vP, NULL, NULL, NULL);
}



// -----------------------------------------------------------------------------
//
// qAttrsCollect - the attributes the terms of q name, appended to vP (no duplicates)
//
static void qAttrsCollect(LdQNode* nodeP, const char** vP, int* nP, int max)
{
  if (nodeP == NULL)
    return;

  if (nodeP->type == LdQTermNode)
  {
    for (int ix = 0; ix < *nP; ix++)
    {
      if (strcmp(vP[ix], nodeP->term.attr) == 0)
        return;
    }

    if (*nP < max)
      vP[(*nP)++] = nodeP->term.attr;
    return;
  }

  if ((nodeP->type == LdQAndNode) || (nodeP->type == LdQOrNode))
  {
    for (int ix = 0; ix < nodeP->group.count; ix++)
      qAttrsCollect(nodeP->group.childV[ix], vP, nP, max);
  }
}



// -----------------------------------------------------------------------------
//
// geoOn - the query has a geo-query; geoProperty: its GeoProperty
//
static bool geoOn(TroeQueryFilter* fP)
{
  return (fP != NULL) && (fP->geoRelType != LdGeoNone) && (fP->geoGeometry != NULL) && (fP->geoCoordinates != NULL);
}

static const char* geoProperty(TroeQueryFilter* fP)
{
  return (fP->geoProperty != NULL) ? fP->geoProperty : "location";
}



// -----------------------------------------------------------------------------
//
// windowFilterAppend - the window of the query on its axis, and the createdAt / deletedAt op restriction
//
// The window on the axis is bounded on t too when t holds that axis' time (troeMongocTime): the observedAt in
// layout 2, the modifiedAt (and createdAt, deletedAt: instances' modifiedAt) in layout 1 - the index then reads
// the window, not the whole series.
//
static void windowFilterAppend(bson_t* filterP, TroeQueryFilter* fP, bool tObserved)
{
  Axis   axis = axisOf(fP);
  Window window;

  windowOf(fP, &window);

  if (window.rel != 0)
  {
    bson_t range;

    BSON_APPEND_DOCUMENT_BEGIN(filterP, (axis == AxisObservedAt) ? "o" : "m", &range);

    if (window.rel == 1)
      BSON_APPEND_INT64(&range, "$lt", window.fromNs);
    else
      BSON_APPEND_INT64(&range, "$gte", window.fromNs);

    if (window.rel == 3)
      BSON_APPEND_INT64(&range, "$lt", window.toNs);

    bson_append_document_end(filterP, &range);

    if ((axis == AxisObservedAt) == tObserved)
    {
      if (window.rel == 1)       troeMongocTimeRangeAppend(filterP, 0,             window.fromNs - 1);
      else if (window.rel == 2)  troeMongocTimeRangeAppend(filterP, window.fromNs, 0);
      else                       troeMongocTimeRangeAppend(filterP, window.fromNs, window.toNs - 1);
    }
  }

  if (axis == AxisCreatedAt)
    BSON_APPEND_UTF8(filterP, "op", "created");
  else if (axis == AxisDeletedAt)
    BSON_APPEND_UTF8(filterP, "op", "deleted");
}



// -----------------------------------------------------------------------------
//
// stringsInAppend - { key: { $in: [ ... ] } }
//
static void stringsInAppend(bson_t* filterP, const char* key, const char** vP, int n)
{
  bson_t in;
  bson_t arr;

  BSON_APPEND_DOCUMENT_BEGIN(filterP, key, &in);
  mongocArrayBegin(&in, "$in", -1, &arr);

  for (int ix = 0; ix < n; ix++)
  {
    char        keyBuf[16];
    const char* keyP;

    bson_uint32_to_string(ix, &keyP, keyBuf, sizeof(keyBuf));
    bson_append_utf8(&arr, keyP, -1, vP[ix], -1);
  }

  bson_append_array_end(&in, &arr);
  bson_append_document_end(filterP, &in);
}



// -----------------------------------------------------------------------------
//
// vectorLength - of a NULL-terminated vector
//
static int vectorLength(char** v)
{
  int n = 0;

  while ((v != NULL) && (v[n] != NULL))
    ++n;

  return n;
}



// -----------------------------------------------------------------------------
//
// readAttrsFilterAppend - the attributes a read needs: ?attrs, and those q and the geo-query look at
// (nothing appended: every attribute)
//
static void readAttrsFilterAppend(bson_t* filterP, TroeQueryFilter* fP)
{
  int attrN = vectorLength((fP != NULL) ? fP->attrV : NULL);

  if (attrN == 0)
    return;

  const char** vP = (const char**) corAlloc(&corRest.kalloc, (attrN + 66) * sizeof(char*));
  int          n  = 0;

  for (int ix = 0; ix < attrN; ix++)
    vP[n++] = fP->attrV[ix];

  qAttrsCollect((LdQNode*) fP->qTree, vP, &n, attrN + 64);

  if (geoOn(fP))
    vP[n++] = geoProperty(fP);

  stringsInAppend(filterP, "meta.a", vP, n);
}



// -----------------------------------------------------------------------------
//
// HistEntity - an entity's history, as read for one answer
//
typedef struct HistEntity
{
  const char*      id;
  CorNode*         typeP;          // the "type" member of the answer; NULL: none
  bool             known;          // it has entity events
  int64_t          createdAtNs;
  int64_t          modifiedAtNs;
  int64_t          deletedAtNs;    // its last event is its deletion
  TroeMongocInst*  instV;          // sorted by attribute
  int              instN;
} HistEntity;



// -----------------------------------------------------------------------------
//
// typeNode - the answer's "type": one type a string, several an array (§ 5.2.6.4.2), none nothing
//
static CorNode* typeNode(CorNode* typesP)
{
  if ((typesP == NULL) || (typesP->type != CorArray) || (typesP->value.head == NULL))
    return NULL;

  if (typesP->value.head->next == NULL)
  {
    CorNode* firstP = typesP->value.head;

    if ((firstP->type != CorString) || (firstP->value.s[0] == 0))
      return NULL;

    return corTreeString(corRest.kallocP, "type", firstP->value.s);
  }

  ldNodeRename(typesP, "type");
  return typesP;
}



// -----------------------------------------------------------------------------
//
// EventsAcc - an entity's events as they are read: the last event's time and op
//
typedef struct EventsAcc
{
  int64_t      lastAt;
  const char*  lastOp;
} EventsAcc;



// -----------------------------------------------------------------------------
//
// eventApply - one event of the entity (its document as a tree) into *heP: known, the first creation, the last
// event's types
//
static void eventApply(HistEntity* heP, EventsAcc* accP, CorNode* treeP)
{
  int64_t     at     = 0;
  const char* op     = NULL;
  CorNode*    typesP = NULL;

  for (CorNode* fP = treeP->value.head; fP != NULL; fP = fP->next)
  {
    if      ((strcmp(fP->name, "at") == 0) && (fP->type == CorInt))       at     = fP->value.i;
    else if ((strcmp(fP->name, "op") == 0) && (fP->type == CorString))    op     = fP->value.s;
    else if (strcmp(fP->name, "types") == 0)                               typesP = fP;
  }

  heP->known = true;

  if ((op != NULL) && (strcmp(op, "created") == 0) && ((heP->createdAtNs == 0) || (at < heP->createdAtNs)))
    heP->createdAtNs = at;

  if (at >= accP->lastAt)
  {
    accP->lastAt = at;
    accP->lastOp = op;
    heP->typeP   = typesP;
  }
}



// -----------------------------------------------------------------------------
//
// eventsFinish - all of the entity's events applied: its modifiedAt, deletedAt (the last event its deletion),
// its "type"
//
static void eventsFinish(HistEntity* heP, EventsAcc* accP)
{
  if (accP->lastAt > heP->modifiedAtNs)
    heP->modifiedAtNs = accP->lastAt;

  if ((accP->lastOp != NULL) && (strcmp(accP->lastOp, "deleted") == 0))
    heP->deletedAtNs = accP->lastAt;

  heP->typeP = typeNode(heP->typeP);
}



// -----------------------------------------------------------------------------
//
// entityEventsRead - the entity's events: its types (the last event's), createdAt (its first creation),
// its last event's time, and deletedAt when the last event is its deletion
//
static bool entityEventsRead(TroeMongocConn* cP, HistEntity* heP)
{
  bson_t filter;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "e", heP->id);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(cP->entitiesP, &filter, NULL, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  EventsAcc        acc     = { -1, NULL };
  bool             ok      = true;

  while (mongoc_cursor_next(cursorP, &docP))
    eventApply(heP, &acc, mongocBsonToTree(corRest.kallocP, docP));

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the events of '%s': %s", heP->id, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&filter);

  eventsFinish(heP, &acc);
  return ok;
}



// -----------------------------------------------------------------------------
//
// lastWriteNeeded - whether the answer can show the entity's last write: its modifiedAt is a system attribute,
// stripped by the broker without sysAttrs, and orderBy may name it. Finding it reads every bucket of the
// entity's history - MongoDB has no cheap "last instance of a series" on a time-series collection (its
// last-point optimisation does not apply to the meta {e, a} index) - so it is read only then.
//
static bool lastWriteNeeded(void)
{
  return (corNgsild.sysAttrs == true) || (corNgsild.orderBy != NULL);
}



// -----------------------------------------------------------------------------
//
// lastModifiedRead - the entity's last write to any of its attributes (its modifiedAt, with its events)
//
static bool lastModifiedRead(TroeMongocConn* cP, HistEntity* heP)
{
  if (lastWriteNeeded() == false)
    return true;

  bson_t* pipelineP = BCON_NEW("pipeline", "[",
                                 "{", "$match", "{", "meta.e", BCON_UTF8(heP->id), "}", "}",
                                 "{", "$group", "{", "_id", BCON_NULL, "m", "{", "$max", BCON_UTF8("$m"), "}", "}", "}",
                               "]");

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(cP->attrsP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  bool             ok      = true;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t iter;

    if (bson_iter_init_find(&iter, docP, "m") && BSON_ITER_HOLDS_INT64(&iter))
    {
      int64_t m = bson_iter_int64(&iter);

      if (m > heP->modifiedAtNs)
        heP->modifiedAtNs = m;
    }
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: the last write of '%s': %s", heP->id, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(pipelineP);
  return ok;
}



// -----------------------------------------------------------------------------
//
// instAttrCompare - by attribute name, then the order read
//
static int instAttrCompare(const void* a, const void* b)
{
  const TroeMongocInst* aP = (const TroeMongocInst*) a;
  const TroeMongocInst* bP = (const TroeMongocInst*) b;
  int                   c  = strcmp(aP->attrName, bP->attrName);

  return (c != 0) ? c : (aP->ix - bP->ix);
}



// -----------------------------------------------------------------------------
//
// miniEntity - one instance as the current-state store holds an attribute: { attr: { datasetId: instance } }
// - the form ldEntityMatchQ and the geo matcher read: the value under "value", observedAt in ns. Cloned:
// the instance's own nodes are the answer's. A deletion has no value for q (KZ 2026-12-02; the spec is
// silent): an existence term matches it, no comparison does - "urn:ngsi-ld:null" is only how it is rendered.
//
static CorNode* miniEntity(TroeMongocInst* iP, CorAlloc* kaP)
{
  CorNode* entityP = corTreeObject(kaP, NULL);
  CorNode* attrP   = corTreeObject(kaP, iP->attrName);
  CorNode* instP   = troeMongocInstToDbModel(iP, kaP);

  corTreeChildAdd(attrP, instP);
  corTreeChildAdd(entityP, attrP);

  return entityP;
}



// -----------------------------------------------------------------------------
//
// attrRun - the instances of one attribute in heP->instV (sorted by attribute): [*fromP, *toP)
//
static bool attrRun(HistEntity* heP, const char* attrName, int* fromP, int* toP)
{
  int lo = 0;
  int hi = heP->instN;

  while (lo < hi)                                      // the first instance with a name >= attrName
  {
    int mid = (lo + hi) / 2;

    if (strcmp(heP->instV[mid].attrName, attrName) < 0)
      lo = mid + 1;
    else
      hi = mid;
  }

  int to = lo;

  while ((to < heP->instN) && (strcmp(heP->instV[to].attrName, attrName) == 0))
    ++to;

  *fromP = lo;
  *toP   = to;

  return to > lo;
}



// -----------------------------------------------------------------------------
//
// qTermHolds - does an instance of the term's attribute, in the window, satisfy it
//
// § 11.3.3: the query is checked against the instances the temporal query lets through (timeproperty,
// timerel) - timescale's EXISTS with the window in it; "!attr" holds when no instance in the window has it.
//
static bool qTermHolds(HistEntity* heP, LdQNode* nodeP, TroeQueryFilter* fP)
{
  LdQTerm* tP = &nodeP->term;

  if ((tP->op == LdQNotExists) && (tP->valueType == LdQNoValue))
  {
    LdQNode positive = *nodeP;

    positive.term.op = LdQExists;
    return !qTermHolds(heP, &positive, fP);
  }

  int from;
  int to;

  if (attrRun(heP, tP->attr, &from, &to) == false)
    return false;

  Axis   axis = axisOf(fP);
  Window window;

  windowOf(fP, &window);

  for (int ix = from; ix < to; ix++)
  {
    TroeMongocInst* iP = &heP->instV[ix];

    if ((onAxis(iP, axis) == false) || (inWindow(&window, axisNs(iP, axis)) == false))
      continue;

    if (ldEntityMatchQ(miniEntity(iP, corRest.kallocP), nodeP))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// qHolds - the q tree over the entity's history: AND and OR of its terms (a linked one never gets here -
// the broker refuses what it cannot compile for a temporal store)
//
static bool qHolds(HistEntity* heP, LdQNode* nodeP, TroeQueryFilter* fP)
{
  switch (nodeP->type)
  {
  case LdQTermNode:
    return qTermHolds(heP, nodeP, fP);

  case LdQAndNode:
    for (int ix = 0; ix < nodeP->group.count; ix++)
    {
      if (qHolds(heP, nodeP->group.childV[ix], fP) == false)
        return false;
    }
    return true;

  case LdQOrNode:
    for (int ix = 0; ix < nodeP->group.count; ix++)
    {
      if (qHolds(heP, nodeP->group.childV[ix], fP) == true)
        return true;
    }
    return false;

  default:
    return false;
  }
}



// -----------------------------------------------------------------------------
//
// qNamesAttr - does a term of the q tree name the attribute
//
static bool qNamesAttr(LdQNode* nodeP, const char* attrName)
{
  if (nodeP->type == LdQTermNode)
    return (strcmp(nodeP->term.attr, attrName) == 0);

  if ((nodeP->type == LdQAndNode) || (nodeP->type == LdQOrNode))
  {
    for (int ix = 0; ix < nodeP->group.count; ix++)
    {
      if (qNamesAttr(nodeP->group.childV[ix], attrName))
        return true;
    }
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// qInstanceHolds - does one instance of an attribute meet the q tree (§ 11.3.3, the last step: an entity's
// temporal representation holds only the instances that meet the query restrictions)
//
// A term on the instance's attribute is evaluated on the instance; a term on another attribute does not
// restrict it, and holds.
//
static bool qInstanceHolds(LdQNode* nodeP, const char* attrName, CorNode* miniEntityP)
{
  switch (nodeP->type)
  {
  case LdQTermNode:
    if (strcmp(nodeP->term.attr, attrName) != 0)
      return true;
    return ldEntityMatchQ(miniEntityP, nodeP);

  case LdQAndNode:
    for (int ix = 0; ix < nodeP->group.count; ix++)
    {
      if (qInstanceHolds(nodeP->group.childV[ix], attrName, miniEntityP) == false)
        return false;
    }
    return true;

  case LdQOrNode:
    for (int ix = 0; ix < nodeP->group.count; ix++)
    {
      if (qInstanceHolds(nodeP->group.childV[ix], attrName, miniEntityP) == true)
        return true;
    }
    return false;

  default:
    return true;
  }
}



// -----------------------------------------------------------------------------
//
// geoHolds - does an instance of the GeoProperty, in the window, satisfy the georel (§ 11.3.3: any
// in-window instance keeps the entity) - the current-state stores' GEOS matcher
//
static bool geoHolds(HistEntity* heP, TroeQueryFilter* fP)
{
  int from;
  int to;

  if (attrRun(heP, geoProperty(fP), &from, &to) == false)
    return false;

  LdGeoRel      rel = { (LdGeoRelType) fP->geoRelType, fP->geoMaxDistance, fP->geoMinDistance };
  DbQueryFilter filter;

  memset(&filter, 0, sizeof(filter));
  filter.geoRel      = &rel;
  filter.geometry    = (char*) fP->geoGeometry;
  filter.coordinates = (char*) fP->geoCoordinates;
  filter.geoproperty = (char*) heP->instV[from].attrName;

  Axis   axis = axisOf(fP);
  Window window;

  windowOf(fP, &window);

  for (int ix = from; ix < to; ix++)
  {
    TroeMongocInst* iP = &heP->instV[ix];

    if (troeMongocOpDeleted(iP) || (onAxis(iP, axis) == false) || (inWindow(&window, axisNs(iP, axis)) == false))
      continue;

    if (geoMatch(miniEntity(iP, corRest.kallocP), &filter, NULL))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// isoString - ns as the API's ISO text, as the core API renders it (ldSysTimestampToIso)
//
static const char* isoString(int64_t ns)
{
  char* buf = (char*) corAlloc(&corRest.kalloc, 32);

  if (buf != NULL)
    ldSysTimestampToIso((long long) ns, buf, 32);

  return buf;
}



// -----------------------------------------------------------------------------
//
// kindToTypeString / kindValueFieldName - an instance's type, and the member its value is in
//
static const char* kindToTypeString(int kind)
{
  switch (kind)
  {
  case LdAttrRelationship:     return "Relationship";
  case LdAttrGeoProperty:      return "GeoProperty";
  case LdAttrLanguageProperty: return "LanguageProperty";
  case LdAttrVocabProperty:    return "VocabProperty";
  case LdAttrListProperty:     return "ListProperty";
  case LdAttrListRelationship: return "ListRelationship";
  case LdAttrJsonProperty:     return "JsonProperty";
  case LdAttrTemporalProperty: return "TemporalProperty";
  default:                     return "Property";
  }
}

static const char* kindValueFieldName(int kind)
{
  switch (kind)
  {
  case LdAttrRelationship:     return "object";
  case LdAttrLanguageProperty: return "languageMap";
  case LdAttrVocabProperty:    return "vocab";
  case LdAttrListProperty:     return "valueList";
  case LdAttrListRelationship: return "objectList";
  case LdAttrJsonProperty:     return "json";
  default:                     return "value";
  }
}



// -----------------------------------------------------------------------------
//
// instanceRender - an instance as the temporal API gives it (timescaleQuery.c's member order): type, its
// value (a deletion's the NGSI-LD Null, § 5.3.2.5), createdAt, modifiedAt, deletedAt, observedAt,
// datasetId, instanceId, the sub-attributes
//
// A number without a fraction is an integer, as timescale's column of numbers gives it. The instance's
// own nodes go into the answer: it is rendered once.
//
static CorNode* instanceRender(TroeMongocInst* iP)
{
  CorAlloc*   kaP  = corRest.kallocP;
  CorNode*    outP = corTreeObject(kaP, NULL);
  const char* vfn  = kindValueFieldName(iP->kind);
  bool        del  = troeMongocOpDeleted(iP);
  CorNode*    formP = NULL;

  //
  // A user-defined TemporalProperty: its time an int64, its form ("@form", kept with the sub-attributes) the key
  // and the text it is rendered as
  //
  if ((iP->kind == LdAttrTemporalProperty) && (iP->subAttrsP != NULL))
    formP = corTreeLookup(iP->subAttrsP, "@form");

  LdTemporalForm form = ldTemporalFormFromStore(formP);

  if (iP->kind == LdAttrTemporalProperty)
    vfn = ldTemporalKeyName(form);

  corTreeChildAdd(outP, corTreeString(kaP, "type", kindToTypeString(iP->kind)));

  if (del)
  {
    if (iP->kind == LdAttrLanguageProperty)
    {
      CorNode* lmP = corTreeObject(kaP, vfn);
      corTreeChildAdd(lmP, corTreeString(kaP, "@none", "urn:ngsi-ld:null"));
      corTreeChildAdd(outP, lmP);
    }
    else
      corTreeChildAdd(outP, corTreeString(kaP, vfn, "urn:ngsi-ld:null"));
  }
  else if (iP->valueP != NULL)
  {
    CorNode* vP = iP->valueP;

    if ((vP->type == CorFloat) && (fabs(vP->value.f) < 9007199254740992.0) && ((double) (long long) vP->value.f == vP->value.f))
    {
      long long i = (long long) vP->value.f;
      vP->type    = CorInt;
      vP->value.i = i;
    }

    if ((iP->kind == LdAttrTemporalProperty) && (vP->type == CorInt))
    {
      char* text = (char*) corAlloc(kaP, 40);

      if (text != NULL)
      {
        ldTemporalValueRender(form, vP->value.i, text);
        vP->type    = CorString;
        vP->value.s = text;
      }
    }

    ldNodeRename(vP, (char*) vfn);
    corTreeChildAdd(outP, vP);
  }

  corTreeChildAdd(outP, corTreeString(kaP, "createdAt",  isoString(iP->createdAtNs)));
  corTreeChildAdd(outP, corTreeString(kaP, "modifiedAt", isoString(iP->modifiedAtNs)));
  if (del)
    corTreeChildAdd(outP, corTreeString(kaP, "deletedAt", isoString(iP->modifiedAtNs)));
  if (iP->observedAtNs != 0)
    corTreeChildAdd(outP, corTreeString(kaP, "observedAt", isoString(iP->observedAtNs)));
  if (iP->datasetId != NULL)
    corTreeChildAdd(outP, corTreeString(kaP, "datasetId", iP->datasetId));
  corTreeChildAdd(outP, corTreeString(kaP, "instanceId", iP->instanceId));

  if (iP->subAttrsP != NULL)
  {
    CorNode* sP = iP->subAttrsP->value.head;

    while (sP != NULL)                                 // corTreeChildAdd sets ->next: the next one taken first
    {
      CorNode* nextP = sP->next;
      if (sP != formP)                                 // the store's, not the attribute's
        corTreeChildAdd(outP, sP);
      sP = nextP;
    }
  }

  return outP;
}



// -----------------------------------------------------------------------------
//
// Pick - an instance that passed the filters, with what orders it
//
// Order: the default instance first, then by datasetId; within one, by the axis - ascending, or
// descending for ?lastN - an instance without the timestamp last either way; equal times in the order
// they were written (modifiedAt), descending: the reverse.
//
typedef struct Pick
{
  TroeMongocInst*  iP;
  int64_t          ns;
  bool             backward;
} Pick;

static int pickCompare(const void* a, const void* b)
{
  const Pick* pA = (const Pick*) a;
  const Pick* pB = (const Pick*) b;
  const char* dA = pA->iP->datasetId;
  const char* dB = pB->iP->datasetId;

  if ((dA == NULL) != (dB == NULL))
    return (dA == NULL) ? -1 : 1;

  if (dA != NULL)
  {
    int c = strcmp(dA, dB);
    if (c != 0)
      return c;
  }

  if ((pA->ns == 0) != (pB->ns == 0))
    return (pA->ns == 0) ? 1 : -1;

  if (pA->ns != pB->ns)
    return ((pA->ns < pB->ns) != pA->backward) ? -1 : 1;

  int64_t mA = pA->iP->modifiedAtNs;
  int64_t mB = pB->iP->modifiedAtNs;

  if (mA != mB)
    return ((mA < mB) != pA->backward) ? -1 : 1;

  return ((pA->iP->ix < pB->iP->ix) != pA->backward) ? -1 : 1;
}



// -----------------------------------------------------------------------------
//
// groupEnd - the end of the datasetId group that starts at p0 (the picks are sorted by datasetId first)
//
static int groupEnd(Pick* pickV, int picks, int p0)
{
  const char* d0 = pickV[p0].iP->datasetId;
  int         p1 = p0 + 1;

  while (p1 < picks)
  {
    const char* d1 = pickV[p1].iP->datasetId;

    if ((d0 == NULL) != (d1 == NULL))
      break;
    if ((d0 != NULL) && (strcmp(d0, d1) != 0))
      break;
    ++p1;
  }

  return p1;
}



// -----------------------------------------------------------------------------
//
// AttrPicks - one attribute's instances that passed the filters, in the page's order
//
typedef struct AttrPicks
{
  const char*  attrName;
  Pick*        pickV;
  int          picks;
} AttrPicks;



// -----------------------------------------------------------------------------
//
// entityDoc outcomes - the entity whole, its instances cut to the byte budget, or not built (it does not fit)
//
#define DOC_FITS    0
#define DOC_CUT     1
#define DOC_NO_FIT  2



// -----------------------------------------------------------------------------
//
// entityDoc - the entity's temporal representation
//
// budget (bytes, 0 = none; TroeQueryFilter.maxBytes): the entity whole when it fits (*bytesP its size,
// its instances' documents); else, with cutAllowed, its instances cut to the K per attribute that fit
// (DOC_CUT); else - or when not even K = 1 fits - NULL (DOC_NO_FIT).
//
static CorNode* entityDoc(HistEntity* heP, TroeQueryFilter* fP, TroeRangeInfo* rangeP, int64_t budget, bool cutAllowed, int* outcomeP, int64_t* bytesP)
{
  CorAlloc* kaP = corRest.kallocP;

  *outcomeP = DOC_FITS;
  if (bytesP != NULL)
    *bytesP = 0;

  int      lastN    = (fP != NULL) ? fP->lastN   : 0;
  int      firstN   = (fP != NULL) ? fP->firstN  : 0;
  int64_t  offsetN  = (fP != NULL) ? fP->offsetN : 0;      // 64 bits: any int is a valid offsetN, and it is added to
  int      cap      = ((fP != NULL) && (fP->instanceCap > 0)) ? fP->instanceCap : troeMongocInstanceCap;
  int      page     = (lastN > 0) ? lastN : ((firstN > 0) ? firstN : cap);
  bool     backward = (lastN > 0);
  Axis     axis     = axisOf(fP);
  LdQNode* qTreeP   = (fP != NULL) ? (LdQNode*) fP->qTree : NULL;
  Window   window;

  windowOf(fP, &window);

  //
  // Pass 1 - per attribute, the instances that pass the filters, in the page's order
  //
  AttrPicks* apV     = (AttrPicks*) corAlloc(&corRest.kalloc, (heP->instN + 1) * sizeof(AttrPicks));
  int        apN     = 0;
  int        deepest = 0;                              // the most instances any (attribute, datasetId) has on the page
  bool       more    = false;                          // instances after the page (§ 6.4.7.3)

  for (int from = 0; (from < heP->instN) && (apV != NULL); )
  {
    const char* attrName = heP->instV[from].attrName;
    int         to       = from + 1;

    while ((to < heP->instN) && (strcmp(heP->instV[to].attrName, attrName) == 0))
      ++to;

    if (attrWanted(fP, attrName) == false)
    {
      from = to;
      continue;
    }

    Pick*    pickV = (Pick*) corAlloc(&corRest.kalloc, (to - from) * sizeof(Pick));
    int      picks = 0;
    LdQNode* qP    = ((qTreeP != NULL) && qNamesAttr(qTreeP, attrName)) ? qTreeP : NULL;

    for (int ix = from; (ix < to) && (pickV != NULL); ix++)
    {
      TroeMongocInst* iP = &heP->instV[ix];

      if ((datasetWanted(fP, iP->datasetId) == false) || (onAxis(iP, axis) == false))
        continue;

      int64_t ns = axisNs(iP, axis);

      if (inWindow(&window, ns) == false)
        continue;

      if ((qP != NULL) && (qInstanceHolds(qP, attrName, miniEntity(iP, kaP)) == false))   // the instances that meet q (§ 11.3.3)
        continue;

      pickV[picks++] = (Pick) { iP, ns, backward };
    }

    from = to;

    if (picks == 0)
      continue;

    qsort(pickV, picks, sizeof(Pick), pickCompare);
    apV[apN++] = (AttrPicks) { attrName, pickV, picks };

    //
    // The page is per datasetId (§ 6.4.7.3): offsetN skipped, then at most `page`, in each
    //
    for (int p0 = 0; p0 < picks; )
    {
      int p1 = groupEnd(pickV, picks, p0);

      if (p1 - p0 > offsetN + page)
        more = true;

      int64_t on = p1 - (p0 + offsetN);
      if (on > page)
        on = page;
      if (on > deepest)
        deepest = (int) on;

      p0 = p1;
    }
  }

  //
  // The byte budget: each instance counted as its document, summed per rank - the k-th instance of the
  // page of every (attribute, datasetId). The largest K whose ranks 1..K fit is the cut: the same K for
  // every attribute, a smaller instance limit, so offsetN + K is where the next temporal page starts
  // (§ 6.4.7.3).
  //
  if ((budget > 0) && (deepest > 0))
  {
    int64_t* rankV = (int64_t*) corAlloc(&corRest.kalloc, deepest * sizeof(int64_t));
    int64_t  total = (int64_t) strlen(heP->id) + 64;   // + id, type, timestamps

    if (rankV != NULL)
    {
      memset(rankV, 0, deepest * sizeof(int64_t));

      for (int a = 0; a < apN; a++)
      {
        for (int p0 = 0; p0 < apV[a].picks; )
        {
          int p1   = groupEnd(apV[a].pickV, apV[a].picks, p0);
          int64_t from = p0 + offsetN;

          for (int r = 0; (r < deepest) && (from + r < p1); r++)
            rankV[r] += apV[a].pickV[from + r].iP->bytes;

          p0 = p1;
        }
      }

      int     k    = 0;
      int64_t sum  = total;
      bool    full = false;

      for (int r = 0; r < deepest; r++)
      {
        total += rankV[r];

        if ((full == false) && (sum + rankV[r] <= budget))
        {
          sum += rankV[r];
          k    = r + 1;
        }
        else
          full = true;
      }

      if (total > budget)
      {
        if ((cutAllowed == false) || (k == 0))
        {
          *outcomeP = DOC_NO_FIT;
          return NULL;
        }

        page      = k;
        *outcomeP = DOC_CUT;
        more      = true;
        if (bytesP != NULL)
          *bytesP = budget;
      }
      else if (bytesP != NULL)
        *bytesP = total;
    }
  }

  //
  // Pass 2 - the answer: id, type, the entity's createdAt and modifiedAt (sysAttrs - the broker strips them
  // unless asked), its deletedAt when its last event is its deletion (not stripped: it says the entity is
  // gone), then the page's instances of each attribute
  //
  CorNode* entityP = corTreeObject(kaP, NULL);

  corTreeChildAdd(entityP, corTreeString(kaP, "id", heP->id));
  if (heP->typeP != NULL)
    corTreeChildAdd(entityP, heP->typeP);
  if (heP->createdAtNs != 0)
    corTreeChildAdd(entityP, corTreeString(kaP, "createdAt", isoString(heP->createdAtNs)));
  if (heP->modifiedAtNs != 0)
    corTreeChildAdd(entityP, corTreeString(kaP, "modifiedAt", isoString(heP->modifiedAtNs)));
  if (heP->deletedAtNs != 0)
    corTreeChildAdd(entityP, corTreeString(kaP, "deletedAt", isoString(heP->deletedAtNs)));

  int64_t minNs = 0;
  int64_t maxNs = 0;

  for (int a = 0; a < apN; a++)
  {
    Pick*    pickV  = apV[a].pickV;
    int      picks  = apV[a].picks;
    CorNode* arrayP = corTreeArray(kaP, apV[a].attrName);

    for (int p0 = 0; p0 < picks; )
    {
      int p1   = groupEnd(pickV, picks, p0);
      int64_t from = p0 + offsetN;
      int64_t to   = (from + page < p1) ? from + page : p1;

      for (int64_t p = from; p < to; p++)
      {
        corTreeChildAdd(arrayP, instanceRender(pickV[p].iP));

        if (pickV[p].ns != 0)
        {
          if ((minNs == 0) || (pickV[p].ns < minNs))  minNs = pickV[p].ns;
          if (pickV[p].ns > maxNs)                    maxNs = pickV[p].ns;
        }
      }

      p0 = p1;
    }

    if (arrayP->value.head != NULL)
      corTreeChildAdd(entityP, arrayP);
  }

  if (rangeP != NULL)
  {
    if (more)
      rangeP->hasMore = true;

    if (minNs != 0)
    {
      const char* minIso = isoString(minNs);
      if ((rangeP->rangeStartIso == NULL) || (strcmp(minIso, rangeP->rangeStartIso) < 0))
        rangeP->rangeStartIso = minIso;
    }
    if (maxNs != 0)
    {
      const char* maxIso = isoString(maxNs);
      if ((rangeP->rangeEndIso == NULL) || (strcmp(maxIso, rangeP->rangeEndIso) > 0))
        rangeP->rangeEndIso = maxIso;
    }
    if ((rangeP->size == 0) || (*outcomeP == DOC_CUT))
      rangeP->size = page;
  }

  return entityP;
}



// -----------------------------------------------------------------------------
//
// entityRead - an entity's history, for its answer: its events, its last write, and its instances in the
// window of the query (of the attributes it asks for, and those q and the geo-query look at)
//
// typesP: the entity's types as the query found them (NULL: read with its events). *instVP holds the
// instances (the caller frees it).
//
static bool entityRead(TroeMongocConn* cP, const char* entityId, TroeQueryFilter* fP, HistEntity* heP, InstVec* instVP)
{
  memset(heP, 0, sizeof(*heP));
  heP->id = entityId;

  if (entityEventsRead(cP, heP) == false)
    return false;

  if (lastModifiedRead(cP, heP) == false)
    return false;

  bson_t filter;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "meta.e", entityId);
  readAttrsFilterAppend(&filter, fP);
  windowFilterAppend(&filter, fP, cP->tObserved);

  bool ok = instancesRead(cP->attrsP, &filter, entityId, fP, cP->tObserved, instVP);

  bson_destroy(&filter);

  if (ok == false)
    return false;

  if (instVP->n > 1)                                 // no instance: no array, and qsort(NULL, 0) is undefined
    qsort(instVP->v, instVP->n, sizeof(TroeMongocInst), instAttrCompare);
  heP->instV = instVP->v;
  heP->instN = instVP->n;

  return true;
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalRetrieve -
//
// TROE_NOT_FOUND: no history of the entity - no event and no instance in the window - or q does not hold.
// The byte budget: the entity's instances cut to what fits (fewer per attribute, the temporal pagination
// Link to the rest), or - not even one per attribute fits - nothing and budgetHit.
//
int troeMongocEntityTemporalRetrieve(Tenant* tenantP, const char* entityId, TroeQueryFilter* fP, CorNode** resultPP, TroeRangeInfo* rangeOut)
{
  if ((entityId == NULL) || (resultPP == NULL))
    return TROE_ERR;

  *resultPP = NULL;

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  HistEntity he;
  InstVec    instV;
  int        rc = TROE_OK;

  memset(&instV, 0, sizeof(instV));

  if (entityRead(&conn, entityId, fP, &he, &instV) == false)
    rc = TROE_ERR;
  else if ((he.known == false) && (he.instN == 0))
    rc = TROE_NOT_FOUND;
  else if ((fP != NULL) && (fP->qTree != NULL) && (qHolds(&he, (LdQNode*) fP->qTree, fP) == false))
    rc = TROE_NOT_FOUND;
  else if ((fP != NULL) && geoOn(fP) && (geoHolds(&he, fP) == false))
    rc = TROE_NOT_FOUND;
  else
  {
    int     outcome = DOC_FITS;
    int64_t budget  = (fP != NULL) ? fP->maxBytes : 0;

    *resultPP = entityDoc(&he, fP, rangeOut, budget, true, &outcome, NULL);

    if (outcome != DOC_FITS)
      fP->budgetHit = true;                            // NO_FIT: *resultPP NULL - the caller refuses it
  }

  instVecFree(&instV);
  troeMongocConnRelease(&conn);
  return rc;
}



// -----------------------------------------------------------------------------
//
// Candidate - an entity a query selects by its last event (id, type, id pattern)
//
typedef struct Candidate
{
  const char*  id;
  CorNode*     typesP;
  bool         life;       // selected by a life event in the window (lifeInWindowRead): answered with no instance too
} Candidate;



// -----------------------------------------------------------------------------
//
// selectorsMatchAppend - a $match stage over the entities (_id their id, types their types): ONE of the query's
// EntitySelectors (a POST Query, § 5.2.6.6.3) matches - its ids or, without ids, its idPattern, and its type
// selection: one of its groups, every type of the group among the entity's ($all)
//
static void selectorsMatchAppend(bson_t* stagesP, int* stageNoP, TroeQueryFilter* fP)
{
  bson_t      stage;
  bson_t      body;
  bson_t      orArr;
  char        key[16];
  const char* keyP;

  bson_uint32_to_string((*stageNoP)++, &keyP, key, sizeof(key));
  BSON_APPEND_DOCUMENT_BEGIN(stagesP, keyP, &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$match", &body);
  mongocArrayBegin(&body, "$or", -1, &orArr);

  for (int six = 0; six < fP->selectorCount; six++)
  {
    LdEntitySelector* selP = &fP->selectorV[six];
    bson_t            selDoc;

    bson_uint32_to_string(six, &keyP, key, sizeof(key));
    BSON_APPEND_DOCUMENT_BEGIN(&orArr, keyP, &selDoc);

    if (selP->idV != NULL)
      stringsInAppend(&selDoc, "_id", (const char**) selP->idV, vectorLength(selP->idV));
    else if (selP->idPattern != NULL)
      BSON_APPEND_REGEX(&selDoc, "_id", selP->idPattern, "");

    if (selP->typeExpr != NULL)
    {
      bson_t groupArr;

      mongocArrayBegin(&selDoc, "$or", -1, &groupArr);

      for (int gix = 0; gix < selP->typeExpr->groupCount; gix++)
      {
        LdTypeGroup* groupP = &selP->typeExpr->groupV[gix];
        bson_t       groupDoc;
        bson_t       allDoc;
        bson_t       allArr;
        char         gKey[16];
        const char*  gKeyP;

        bson_uint32_to_string(gix, &gKeyP, gKey, sizeof(gKey));
        BSON_APPEND_DOCUMENT_BEGIN(&groupArr, gKeyP, &groupDoc);
        BSON_APPEND_DOCUMENT_BEGIN(&groupDoc, "types", &allDoc);
        mongocArrayBegin(&allDoc, "$all", -1, &allArr);

        for (int tix = 0; tix < groupP->count; tix++)
        {
          char        tKey[16];
          const char* tKeyP;

          bson_uint32_to_string(tix, &tKeyP, tKey, sizeof(tKey));
          BSON_APPEND_UTF8(&allArr, tKeyP, groupP->typeV[tix]);
        }

        bson_append_array_end(&allDoc, &allArr);
        bson_append_document_end(&groupDoc, &allDoc);
        bson_append_document_end(&groupArr, &groupDoc);
      }

      bson_append_array_end(&selDoc, &groupArr);
    }

    bson_append_document_end(&orArr, &selDoc);
  }

  bson_append_array_end(&body, &orArr);
  bson_append_document_end(&stage, &body);
  bson_append_document_end(stagesP, &stage);
}



// -----------------------------------------------------------------------------
//
// candidatesRead - the entities by their last event: ?id, ?idPattern, ?type (any of the entity's types
// among them), in the order of their ids
//
static Candidate* candidatesRead(TroeMongocConn* cP, TroeQueryFilter* fP, int* nP)
{
  bson_t pipeline;
  bson_t stages;
  bson_t stage;
  bson_t body;
  int    stageNo = 0;
  char   key[16];
  const char* keyP;

  bson_init(&pipeline);
  mongocArrayBegin(&pipeline, "pipeline", -1, &stages);

  int idN = vectorLength(fP->idV);

  if ((idN > 0) || ((fP->idPattern != NULL) && (fP->idPattern[0] != 0)))
  {
    bson_uint32_to_string(stageNo++, &keyP, key, sizeof(key));
    BSON_APPEND_DOCUMENT_BEGIN(&stages, keyP, &stage);
    BSON_APPEND_DOCUMENT_BEGIN(&stage, "$match", &body);

    if ((idN > 0) && (fP->idPattern != NULL) && (fP->idPattern[0] != 0))
    {
      bson_t andArr;
      bson_t one;

      mongocArrayBegin(&body, "$and", -1, &andArr);
      BSON_APPEND_DOCUMENT_BEGIN(&andArr, "0", &one);
      stringsInAppend(&one, "e", (const char**) fP->idV, idN);
      bson_append_document_end(&andArr, &one);
      BSON_APPEND_DOCUMENT_BEGIN(&andArr, "1", &one);
      BSON_APPEND_REGEX(&one, "e", fP->idPattern, "");
      bson_append_document_end(&andArr, &one);
      bson_append_array_end(&body, &andArr);
    }
    else if (idN > 0)
      stringsInAppend(&body, "e", (const char**) fP->idV, idN);
    else
      BSON_APPEND_REGEX(&body, "e", fP->idPattern, "");

    bson_append_document_end(&stage, &body);
    bson_append_document_end(&stages, &stage);
  }

  // The last event of each entity: its types
  bson_uint32_to_string(stageNo++, &keyP, key, sizeof(key));
  BSON_APPEND_DOCUMENT_BEGIN(&stages, keyP, &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$sort", &body);
  BSON_APPEND_INT32(&body, "e",  1);
  BSON_APPEND_INT32(&body, "at", -1);
  bson_append_document_end(&stage, &body);
  bson_append_document_end(&stages, &stage);

  bson_uint32_to_string(stageNo++, &keyP, key, sizeof(key));
  BSON_APPEND_DOCUMENT_BEGIN(&stages, keyP, &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$group", &body);
  BSON_APPEND_UTF8(&body, "_id", "$e");
  {
    bson_t first;
    BSON_APPEND_DOCUMENT_BEGIN(&body, "types", &first);
    BSON_APPEND_UTF8(&first, "$first", "$types");
    bson_append_document_end(&body, &first);
  }
  bson_append_document_end(&stage, &body);
  bson_append_document_end(&stages, &stage);

  int typeN = vectorLength(fP->typeV);

  if (typeN > 0)
  {
    bson_uint32_to_string(stageNo++, &keyP, key, sizeof(key));
    BSON_APPEND_DOCUMENT_BEGIN(&stages, keyP, &stage);
    BSON_APPEND_DOCUMENT_BEGIN(&stage, "$match", &body);
    stringsInAppend(&body, "types", (const char**) fP->typeV, typeN);
    bson_append_document_end(&stage, &body);
    bson_append_document_end(&stages, &stage);
  }

  if (fP->selectorCount > 0)
    selectorsMatchAppend(&stages, &stageNo, fP);

  bson_uint32_to_string(stageNo++, &keyP, key, sizeof(key));
  BSON_APPEND_DOCUMENT_BEGIN(&stages, keyP, &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$sort", &body);
  BSON_APPEND_INT32(&body, "_id", 1);
  bson_append_document_end(&stage, &body);
  bson_append_document_end(&stages, &stage);

  bson_append_array_end(&pipeline, &stages);

  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "allowDiskUse", true);

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(cP->entitiesP, MONGOC_QUERY_NONE, &pipeline, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  Candidate*       candV   = NULL;
  int              candN   = 0;
  int              candMax = 0;
  bool             ok      = true;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    CorNode* treeP  = mongocBsonToTree(corRest.kallocP, docP);
    CorNode* idP    = NULL;
    CorNode* typesP = NULL;

    for (CorNode* nP = treeP->value.head; nP != NULL; nP = nP->next)
    {
      if      ((strcmp(nP->name, "id") == 0) && (nP->type == CorString))  idP    = nP;
      else if (strcmp(nP->name, "types") == 0)                            typesP = nP;
    }

    if (idP == NULL)
      continue;

    if (candN == candMax)
    {
      int        max  = (candMax == 0) ? 64 : candMax * 2;
      Candidate* newV = (Candidate*) corRealloc(candV, max * sizeof(Candidate));

      if (newV == NULL)
      {
        COR_E("mongoc TRoE: out of memory selecting the entities");
        ok = false;
        break;
      }

      candV   = newV;
      candMax = max;
    }

    candV[candN++] = (Candidate) { idP->value.s, typesP };
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: selecting the entities: %s", error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);
  bson_destroy(&pipeline);

  if (ok == false)
  {
    if (candV != NULL)
      free(candV);
    *nP = -1;
    return NULL;
  }

  *nP = candN;
  return candV;
}



// -----------------------------------------------------------------------------
//
// stringCompare - for qsort / bsearch of a vector of strings
//
static int stringCompare(const void* a, const void* b)
{
  return strcmp(*(const char* const*) a, *(const char* const*) b);
}



// -----------------------------------------------------------------------------
//
// withInstanceRead - the ids of the entities with an instance the query lets through (?attrs, ?datasetId,
// the window on its axis), sorted - timescale's EXISTS
//
static const char** withInstanceRead(TroeMongocConn* cP, TroeQueryFilter* fP, int* nP)
{
  bson_t match;

  bson_init(&match);

  int idN = vectorLength(fP->idV);
  if (idN > 0)
    stringsInAppend(&match, "meta.e", (const char**) fP->idV, idN);

  int attrN = vectorLength(fP->attrV);
  if (attrN > 0)
    stringsInAppend(&match, "meta.a", (const char**) fP->attrV, attrN);

  windowFilterAppend(&match, fP, cP->tObserved);

  int dsN = vectorLength(fP->datasetIdV);
  if (dsN > 0)
  {
    //
    // "@none": the default instance - no "d"
    //
    const char** dsV  = (const char**) corAlloc(&corRest.kalloc, (dsN + 1) * sizeof(char*));
    int          n    = 0;
    bool         none = false;

    for (int ix = 0; ix < dsN; ix++)
    {
      if (strcmp(fP->datasetIdV[ix], "@none") == 0)
        none = true;
      else
        dsV[n++] = fP->datasetIdV[ix];
    }

    bson_t orArr;
    bson_t one;

    mongocArrayBegin(&match, "$or", -1, &orArr);
    BSON_APPEND_DOCUMENT_BEGIN(&orArr, "0", &one);
    stringsInAppend(&one, "d", dsV, n);
    bson_append_document_end(&orArr, &one);
    if (none)
    {
      bson_t exists;

      BSON_APPEND_DOCUMENT_BEGIN(&orArr, "1", &one);
      BSON_APPEND_DOCUMENT_BEGIN(&one, "d", &exists);
      BSON_APPEND_BOOL(&exists, "$exists", false);
      bson_append_document_end(&one, &exists);
      bson_append_document_end(&orArr, &one);
    }
    bson_append_array_end(&match, &orArr);
  }

  bson_t* pipelineP = BCON_NEW("pipeline", "[",
                                 "{", "$match", BCON_DOCUMENT(&match), "}",
                                 "{", "$group", "{", "_id", BCON_UTF8("$meta.e"), "}", "}",
                               "]");
  bson_t  opts;

  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "allowDiskUse", true);

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(cP->attrsP, MONGOC_QUERY_NONE, pipelineP, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  const char**     idV     = NULL;
  int              idCount = 0;
  int              idMax   = 0;
  bool             ok      = true;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t iter;

    if ((bson_iter_init_find(&iter, docP, "_id") == false) || (BSON_ITER_HOLDS_UTF8(&iter) == false))
      continue;

    if (idCount == idMax)
    {
      int          max  = (idMax == 0) ? 64 : idMax * 2;
      const char** newV = (const char**) corRealloc(idV, max * sizeof(char*));

      if (newV == NULL)
      {
        COR_E("mongoc TRoE: out of memory selecting the entities");
        ok = false;
        break;
      }

      idV   = newV;
      idMax = max;
    }

    idV[idCount++] = corAllocStrdup(&corRest.kalloc, bson_iter_utf8(&iter, NULL));
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: the entities with an instance in the window: %s", error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);
  bson_destroy(pipelineP);
  bson_destroy(&match);

  if (ok == false)
  {
    if (idV != NULL)
      free(idV);
    *nP = -1;
    return NULL;
  }

  if (idCount > 1)
    qsort(idV, idCount, sizeof(char*), stringCompare);

  *nP = idCount;
  return idV;
}



// -----------------------------------------------------------------------------
//
// lifeInWindowRead - the ids of the entities with a life event on the query's axis in its window, sorted: an
// Entity's own createdAt, modifiedAt and deletedAt are Temporal Properties a temporal query tests (§ 7.2.6), so
// an entity whose only change in the window is its creation, replacement or deletion is in the answer.
// createdAt: its creations, deletedAt: its deletions, modifiedAt: every life event. observedAt: none - an
// Entity has no observedAt (§ 7.2.6: an Entity without the Temporal Property does not match): *nP 0, no read.
//
static const char** lifeInWindowRead(TroeMongocConn* cP, TroeQueryFilter* fP, int* nP)
{
  Axis   axis = axisOf(fP);
  Window window;

  *nP = 0;

  if (axis == AxisObservedAt)
    return NULL;

  windowOf(fP, &window);

  bson_t match;

  bson_init(&match);

  int idN = vectorLength(fP->idV);
  if (idN > 0)
    stringsInAppend(&match, "e", (const char**) fP->idV, idN);

  if (window.rel != 0)
  {
    bson_t range;

    BSON_APPEND_DOCUMENT_BEGIN(&match, "at", &range);
    if (window.rel == 1)
      BSON_APPEND_INT64(&range, "$lt", window.fromNs);
    else
      BSON_APPEND_INT64(&range, "$gte", window.fromNs);
    if (window.rel == 3)
      BSON_APPEND_INT64(&range, "$lt", window.toNs);
    bson_append_document_end(&match, &range);
  }

  if (axis == AxisCreatedAt)
    BSON_APPEND_UTF8(&match, "op", "created");
  else if (axis == AxisDeletedAt)
    BSON_APPEND_UTF8(&match, "op", "deleted");

  bson_t* pipelineP = BCON_NEW("pipeline", "[",
                                 "{", "$match", BCON_DOCUMENT(&match), "}",
                                 "{", "$group", "{", "_id", BCON_UTF8("$e"), "}", "}",
                               "]");

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(cP->entitiesP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  const char**     idV     = NULL;
  int              idCount = 0;
  int              idMax   = 0;
  bool             ok      = true;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t iter;

    if ((bson_iter_init_find(&iter, docP, "_id") == false) || (BSON_ITER_HOLDS_UTF8(&iter) == false))
      continue;

    if (idCount == idMax)
    {
      int          max  = (idMax == 0) ? 64 : idMax * 2;
      const char** newV = (const char**) corRealloc(idV, max * sizeof(char*));

      if (newV == NULL)
      {
        COR_E("mongoc TRoE: out of memory selecting the entities by their life events");
        ok = false;
        break;
      }

      idV   = newV;
      idMax = max;
    }

    idV[idCount++] = corAllocStrdup(&corRest.kalloc, bson_iter_utf8(&iter, NULL));
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: the entities with a life event in the window: %s", error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(pipelineP);
  bson_destroy(&match);

  if (ok == false)
  {
    if (idV != NULL)
      free(idV);
    *nP = -1;
    return NULL;
  }

  if (idCount > 1)
    qsort(idV, idCount, sizeof(char*), stringCompare);

  *nP = idCount;
  return idV;
}



// -----------------------------------------------------------------------------
//
// instEntityCompare - by entity, then attribute, then the order read
//
static int instEntityCompare(const void* a, const void* b)
{
  const TroeMongocInst* aP = (const TroeMongocInst*) a;
  const TroeMongocInst* bP = (const TroeMongocInst*) b;
  int                   c  = strcmp(aP->entityId, bP->entityId);

  return (c != 0) ? c : instAttrCompare(a, b);
}



// -----------------------------------------------------------------------------
//
// termValueAppend - the value of a term (or a list item) as BSON: a number, a string, a boolean
//
static bool termValueAppend(bson_t* docP, const char* key, LdQValueType type, LdQValue* vP, const char* listItem)
{
  switch (type)
  {
  case LdQNumber:  BSON_APPEND_DOUBLE(docP, key, (listItem != NULL) ? strtod(listItem, NULL) : vP->n);        return true;
  case LdQString:  BSON_APPEND_UTF8(docP,   key, (listItem != NULL) ? listItem : vP->s);                      return true;
  case LdQBool:    BSON_APPEND_BOOL(docP,   key, (listItem != NULL) ? (strcmp(listItem, "true") == 0) : vP->b); return true;
  default:         return false;
  }
}



// -----------------------------------------------------------------------------
//
// altNew - one more alternative of a term's condition: an empty document in altV, NULL past altMax
//
static bson_t* altNew(bson_t* altV, int* altNP, int altMax)
{
  if (*altNP >= altMax)
    return NULL;

  bson_t* aP = &altV[(*altNP)++];

  bson_init(aP);
  return aP;
}



// -----------------------------------------------------------------------------
//
// altCmp - { <field>: { <op>: <value> } } appended to a new alternative; false past altMax
//
static bool altCmp(bson_t* altV, int* altNP, int altMax, const char* field, const char* op, LdQValueType type, LdQValue* vP, const char* item, bool array)
{
  bson_t* aP = altNew(altV, altNP, altMax);
  bson_t  cmp;

  if (aP == NULL)
    return false;

  if (array == true)
    BSON_APPEND_BOOL(aP, "va", true);

  BSON_APPEND_DOCUMENT_BEGIN(aP, field, &cmp);
  termValueAppend(&cmp, op, type, vP, item);
  bson_append_document_end(aP, &cmp);
  return true;
}



// -----------------------------------------------------------------------------
//
// termPrefilter - what MongoDB can keep of a term's attribute: the alternatives of its condition, each a
// document of the value fields (troeMongocInstToDoc: a number in vn, a string in vs, anything else in v,
// an array also va: true) - written to altV, their number returned; 0: not pushed, every instance read.
//
// Only what the broker's matcher (ldEntityMatchQ, § 7.2.3.3) can accept passes, so the instances dropped
// cannot satisfy the term; the broker still evaluates the term exactly on what is read. A comparison
// matches a value of its own type only - a number is in vn, a string in vs; an array by an element (==,
// a range, a list: the arrays with such an element - { va: true, v: <cond> }, MongoDB's own comparison
// takes an array by any element; an ordering never). Pushed: ==, <, <=, >, >= of a number or a string,
// == of a boolean, == of a number range, == of a list, ~= as "a string or an array". Not pushed: the
// negative operators and the existence ones, a DateTime, a quoted Date or DateTime, a Time - quoted or not - and a
// list with one (they match a TemporalProperty's time, an integer), a path into the attribute or its value.
//
// Each alternative is a branch of its own beside the attribute ({ meta.a, <alternative> } in a top-level
// $or): so MongoDB serves each by its index - vn, vs, va (troeMongocValueIndexes.c) - an $or nested
// under meta.a it does not.
//
static int termPrefilter(LdQTerm* tP, bson_t* altV, int altMax)
{
  int altN = 0;

  if ((tP->subPathN > 0) || (tP->valuePathN > 0) || (tP->memberLeaf == true) || (tP->quotedTime == true) || (tP->timeOfDay == true))
    return 0;

  //
  // A list with a time in it - a quoted Date or DateTime, a Time: it matches a TemporalProperty's time too, an
  // integer in vn the string items would not let through
  //
  if (tP->valueType == LdQValueList)
  {
    int64_t dayNs;

    for (int ix = 0; ix < tP->value.list.count; ix++)
    {
      if ((tP->value.list.quotedTimeV != NULL) && tP->value.list.quotedTimeV[ix])
        return 0;
      if ((tP->value.list.itemTypeV[ix] == LdQString) && ldTemporalValueParse(LdTemporalTime, tP->value.list.values[ix], &dayNs))
        return 0;
    }
  }

  if ((tP->op == LdQPattern) && (tP->valueType == LdQString))
  {
    bson_t* sP = altNew(altV, &altN, altMax);
    bson_t* aP = altNew(altV, &altN, altMax);
    bson_t  cmp;

    if (aP == NULL)
      goto refused;

    BSON_APPEND_DOCUMENT_BEGIN(sP, "vs", &cmp);
    BSON_APPEND_BOOL(&cmp, "$exists", true);
    bson_append_document_end(sP, &cmp);
    BSON_APPEND_BOOL(aP, "va", true);
    return altN;
  }

  if (tP->valueType == LdQRange)
  {
    if (tP->op != LdQEqual)
      return 0;

    for (int ix = 0; ix < 2; ix++)
    {
      bson_t* aP = altNew(altV, &altN, altMax);
      bson_t  cmp;

      if (aP == NULL)
        goto refused;
      if (ix == 1)
        BSON_APPEND_BOOL(aP, "va", true);
      BSON_APPEND_DOCUMENT_BEGIN(aP, (ix == 0) ? "vn" : "v", &cmp);
      BSON_APPEND_DOUBLE(&cmp, "$gte", tP->value.numRange.lo);
      BSON_APPEND_DOUBLE(&cmp, "$lte", tP->value.numRange.hi);
      bson_append_document_end(aP, &cmp);
    }
    return altN;
  }

  if (tP->valueType == LdQValueList)
  {
    if ((tP->op != LdQEqual) || (tP->value.list.count <= 0))
      return 0;

    for (int ix = 0; ix < tP->value.list.count; ix++)
    {
      LdQValueType t = tP->value.list.itemTypeV[ix];

      if ((t != LdQNumber) && (t != LdQString) && (t != LdQBool))
        return 0;
    }

    //
    // The items by the field of their kind (vn, vs, v for a boolean), then the arrays holding any of them
    //
    static const LdQValueType typeV[3]  = { LdQNumber, LdQString, LdQBool };
    static const char*        fieldV[4] = { "vn", "vs", "v", "v" };

    for (int fx = 0; fx < 4; fx++)
    {
      bson_t* aP = NULL;
      bson_t  cmp;
      bson_t  in;
      int     inN = 0;

      for (int ix = 0; ix < tP->value.list.count; ix++)
      {
        if ((fx < 3) && (tP->value.list.itemTypeV[ix] != typeV[fx]))
          continue;

        if (aP == NULL)
        {
          if ((aP = altNew(altV, &altN, altMax)) == NULL)
            goto refused;
          if (fx == 3)
            BSON_APPEND_BOOL(aP, "va", true);
          BSON_APPEND_DOCUMENT_BEGIN(aP, fieldV[fx], &cmp);
          mongocArrayBegin(&cmp, "$in", -1, &in);
        }

        char        key[16];
        const char* keyP;

        bson_uint32_to_string(inN++, &keyP, key, sizeof(key));
        termValueAppend(&in, keyP, tP->value.list.itemTypeV[ix], NULL, tP->value.list.values[ix]);
      }

      if (aP != NULL)
      {
        bson_append_array_end(&cmp, &in);
        bson_append_document_end(aP, &cmp);
      }
    }
    return altN;
  }

  const char* opName = NULL;

  switch (tP->op)
  {
  case LdQEqual:     opName = "$eq";  break;
  case LdQGreater:   opName = "$gt";  break;
  case LdQLess:      opName = "$lt";  break;
  case LdQGreaterEq: opName = "$gte"; break;
  case LdQLessEq:    opName = "$lte"; break;
  default:           return 0;
  }

  const char* field;

  if      (tP->valueType == LdQNumber)                              field = "vn";
  else if (tP->valueType == LdQString)                              field = "vs";
  else if ((tP->valueType == LdQBool) && (tP->op == LdQEqual))      field = "v";
  else                                                              return 0;

  if (altCmp(altV, &altN, altMax, field, opName, tP->valueType, &tP->value, NULL, false) == false)
    goto refused;

  if ((tP->op == LdQEqual) && (altCmp(altV, &altN, altMax, "v", opName, tP->valueType, &tP->value, NULL, true) == false))
    goto refused;

  return altN;

 refused:                                           // past altMax: not pushed
  for (int ix = 0; ix < altN; ix++)
    bson_destroy(&altV[ix]);
  return 0;
}



// -----------------------------------------------------------------------------
//
// termsCollect - the terms of the q tree, in a vector
//
static void termsCollect(LdQNode* nodeP, LdQTerm** vP, int* nP, int max)
{
  if (nodeP == NULL)
    return;

  if (nodeP->type == LdQTermNode)
  {
    if (*nP < max)
      vP[(*nP)++] = &nodeP->term;
    return;
  }

  if ((nodeP->type == LdQAndNode) || (nodeP->type == LdQOrNode))
  {
    for (int ix = 0; ix < nodeP->group.count; ix++)
      termsCollect(nodeP->group.childV[ix], vP, nP, max);
  }
}



// -----------------------------------------------------------------------------
//
// selectorAttrsAppend - the instances a selector reads: of each attribute q and the geo-query look at, those
// that may satisfy a term naming it - { $or: [ { meta.a: <a>, <alternative> }, ... ] } (a deletion has no value
// for q, miniEntity). An attribute with a term not pushed (termPrefilter), or the GeoProperty, has every
// instance read. Returns the pushed terms.
//
static int selectorAttrsAppend(bson_t* filterP, TroeQueryFilter* fP, const char** attrV, int attrN)
{
  LdQTerm* termV[64];
  int      termN  = 0;
  int      pushed = 0;
  bson_t   orArr;
  int      branchN = 0;

  termsCollect((LdQNode*) fP->qTree, termV, &termN, 64);

  mongocArrayBegin(filterP, "$or", -1, &orArr);

  for (int ax = 0; ax < attrN; ax++)
  {
    const char* attr = attrV[ax];
    bool        all  = (geoOn(fP) && (strcmp(attr, geoProperty(fP)) == 0)) || (termN >= 64);   // a tree past 64 terms: as before
    bson_t      condV[128];
    int         condN = 0;

    for (int tx = 0; (tx < termN) && (all == false); tx++)
    {
      if (strcmp(termV[tx]->attr, attr) != 0)
        continue;

      int n = termPrefilter(termV[tx], &condV[condN], 128 - condN);

      if (n > 0)
        condN += n;
      else
        all = true;
    }

    char        key[16];
    const char* keyP;
    bson_t      branch;

    if (all == true)
    {
      bson_uint32_to_string(branchN++, &keyP, key, sizeof(key));
      BSON_APPEND_DOCUMENT_BEGIN(&orArr, keyP, &branch);
      BSON_APPEND_UTF8(&branch, "meta.a", attr);
      bson_append_document_end(&orArr, &branch);
    }
    else
    {
      for (int cx = 0; cx < condN; cx++)
      {
        bson_uint32_to_string(branchN++, &keyP, key, sizeof(key));
        BSON_APPEND_DOCUMENT_BEGIN(&orArr, keyP, &branch);
        BSON_APPEND_UTF8(&branch, "meta.a", attr);
        bson_concat(&branch, &condV[cx]);                     // { vn: <cond> }, { va: true, v: <cond> }, ...
        bson_append_document_end(&orArr, &branch);
        ++pushed;
      }
    }

    for (int cx = 0; cx < condN; cx++)
      bson_destroy(&condV[cx]);
  }

  bson_append_array_end(filterP, &orArr);
  return pushed;
}



// -----------------------------------------------------------------------------
//
// selectorRead - the instances q and the geo-query look at, in the window, of every entity (?id narrows
// it) - those that may satisfy a term (selectorAttrsAppend) - sorted by entity then attribute
//
static bool selectorRead(TroeMongocConn* cP, TroeQueryFilter* fP, InstVec* vP)
{
  const char* attrV[66];
  int         attrN = 0;

  qAttrsCollect((LdQNode*) fP->qTree, attrV, &attrN, 64);
  if (geoOn(fP))
    attrV[attrN++] = geoProperty(fP);

  bson_t filter;

  bson_init(&filter);

  int idN = vectorLength(fP->idV);
  if (idN > 0)
    stringsInAppend(&filter, "meta.e", (const char**) fP->idV, idN);

  if (attrN > 0)
    selectorAttrsAppend(&filter, fP, attrV, attrN);
  else
    stringsInAppend(&filter, "meta.a", attrV, attrN);
  windowFilterAppend(&filter, fP, cP->tObserved);

  bool ok = instancesRead(cP->attrsP, &filter, NULL, NULL, cP->tObserved, vP);

  bson_destroy(&filter);

  if (ok && (vP->n > 1))
    qsort(vP->v, vP->n, sizeof(TroeMongocInst), instEntityCompare);

  return ok;
}



// -----------------------------------------------------------------------------
//
// entityInstances - the run of an entity's instances in a vector sorted by entity
//
static void entityInstances(InstVec* vP, const char* entityId, HistEntity* heP)
{
  int lo = 0;
  int hi = vP->n;

  while (lo < hi)
  {
    int mid = (lo + hi) / 2;

    if (strcmp(vP->v[mid].entityId, entityId) < 0)
      lo = mid + 1;
    else
      hi = mid;
  }

  int to = lo;
  while ((to < vP->n) && (strcmp(vP->v[to].entityId, entityId) == 0))
    ++to;

  heP->instV = &vP->v[lo];
  heP->instN = to - lo;
}



// -----------------------------------------------------------------------------
//
// hasAttributes - an answer with an attribute in it (a large offsetN can page out every instance)
//
static bool hasAttributes(CorNode* docP)
{
  for (CorNode* cP = docP->value.head; cP != NULL; cP = cP->next)
  {
    if (cP->type == CorArray)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// AGGR_DECLINED - aggregatedDocs cannot give the answer the broker's own aggregation gives: the caller
// answers with the instances, and the broker aggregates them
//
#define AGGR_DECLINED  2



// -----------------------------------------------------------------------------
//
// aggrPushdownOk - can MongoDB aggregate this query, with the answer ldToAggregatedValues gives?
//
// The broker buckets each instance by its rendered timestamp; a bucket boundary on a whole millisecond puts an
// instance in the same bucket whatever precision its timestamp is rendered with - hence timeAt and the period
// on whole milliseconds. A calendar period (months, years) has no constant width, the createdAt / deletedAt
// axes are not the one the broker buckets by, and the temporal pagination aggregates one page of instances,
// not the window - those stay with the broker (as on timescale). And q: the answer carries only the instances
// of a q attribute that meet q (§ 11.3.3), an instance filter MongoDB is not given - a query whose q names an
// attribute the answer holds stays with the broker too.
//
static bool aggrPushdownOk(TroeQueryFilter* fP)
{
  if (!fP->aggrPushdown || (fP->aggrMethodsV == NULL) || fP->idsOnly)       return false;
  if ((fP->timerel == NULL) || (strcmp(fP->timerel, "between") != 0))       return false;
  if ((fP->timeAtNs == 0) || (fP->endTimeAtNs <= fP->timeAtNs))             return false;
  if ((fP->timeAtNs % 1000000) != 0)                                        return false;
  if ((fP->aggrPeriodMonths != 0) || ((fP->aggrPeriodNs % 1000000) != 0))   return false;
  if ((fP->lastN != 0) || (fP->firstN != 0) || (fP->offsetN != 0))          return false;

  Axis axis = axisOf(fP);
  if ((axis != AxisObservedAt) && (axis != AxisModifiedAt))
    return false;

  if (fP->qTree != NULL)
  {
    const char* qAttrV[64];
    int         qAttrN = 0;

    qAttrsCollect((LdQNode*) fP->qTree, qAttrV, &qAttrN, 64);

    if (qAttrN >= 64)                                  // more than it can tell: as if one of them is in the answer
      return false;

    for (int ix = 0; ix < qAttrN; ix++)
    {
      if (attrWanted(fP, qAttrV[ix]))
        return false;
    }
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// aggrNsToIso - ns as ldToAggregatedValues renders a bucket's start and end: the milliseconds only when they
// are not zero (the two paths answer the same query - they must render it alike)
//
static char* aggrNsToIso(uint64_t ns)
{
  char*     buf = (char*) corAlloc(&corRest.kalloc, 64);
  time_t    t   = (time_t) (ns / 1000000000ULL);
  long      ms  = (long) ((ns % 1000000000ULL) / 1000000);
  struct tm tmv;

  gmtime_r(&t, &tmv);

  if (ms == 0)
    snprintf(buf, 64, "%04d-%02d-%02dT%02d:%02d:%02dZ",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  else
    snprintf(buf, 64, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms);

  return buf;
}



// -----------------------------------------------------------------------------
//
// AggrRow - one bucket of one attribute of one entity, as MongoDB aggregated it
//
typedef struct AggrRow
{
  const char*  entityId;
  const char*  attrName;
  const char*  datasetId;     // "": the default instance
  int64_t      startNs;
  double       n;
  double       distinct;
  double       sum;
  double       sumsq;
  double       min;
  double       max;
  double       stddev;
  bool         ok;            // every instance of the bucket a Number or Boolean Property value
} AggrRow;



// -----------------------------------------------------------------------------
//
// datasetFilterAppend - ?datasetId as a condition on d ("@none": the default instance - no d)
//
static void datasetFilterAppend(bson_t* filterP, TroeQueryFilter* fP)
{
  int dsN = vectorLength(fP->datasetIdV);

  if (dsN == 0)
    return;

  const char** idV   = (const char**) corAlloc(&corRest.kalloc, dsN * sizeof(char*));
  int          idN   = 0;
  bool         none  = false;

  for (int ix = 0; ix < dsN; ix++)
  {
    if (strcmp(fP->datasetIdV[ix], "@none") == 0)
      none = true;
    else
      idV[idN++] = fP->datasetIdV[ix];
  }

  bson_t      orArr;
  bson_t      one;
  bson_t      exists;
  const char* altKey = "0";

  mongocArrayBegin(filterP, "$or", -1, &orArr);

  if (idN > 0)
  {
    BSON_APPEND_DOCUMENT_BEGIN(&orArr, altKey, &one);
    stringsInAppend(&one, "d", idV, idN);
    bson_append_document_end(&orArr, &one);
    altKey = "1";
  }

  if (none)
  {
    BSON_APPEND_DOCUMENT_BEGIN(&orArr, altKey, &one);
    BSON_APPEND_DOCUMENT_BEGIN(&one, "d", &exists);
    BSON_APPEND_BOOL(&exists, "$exists", false);
    bson_append_document_end(&one, &exists);
    bson_append_document_end(&orArr, &one);
  }

  bson_append_array_end(filterP, &orArr);
}



// -----------------------------------------------------------------------------
//
// aggrRowsRead - the page's buckets: one $group per (entity, attribute, dataset, bucket), in that order
//
// The bucket as its start: timeAt + (t - timeAt) - (t - timeAt) mod period, all of it int64 nanoseconds (a
// double holds 2^53, a timestamp in ns needs 61 bits); no period: timeAt, one bucket. num: the value as the
// broker's numeric accumulator takes it - a Boolean as 1 / 0 (§ 5.3.2.7). ok: the instance is one of those.
// $stdDevPop: from the sums, the difference of two large numbers loses the digits of a small deviation.
// The distinct values only when distinctCount is asked for (else $$REMOVE: an empty set).
//
// *rowNP = -1: the read failed (the log says why).
//
static AggrRow* aggrRowsRead(TroeMongocConn* cP, const char** idV, int idN, TroeQueryFilter* fP, bool distinct, int* rowNP)
{
  const char* tField = (axisOf(fP) == AxisObservedAt) ? "$o" : "$m";
  int64_t     timeAt = (int64_t) fP->timeAtNs;
  int64_t     period = (int64_t) fP->aggrPeriodNs;
  bson_t      match;
  bson_t*     bucketP;
  bson_t*     pipelineP;

  bson_init(&match);
  stringsInAppend(&match, "meta.e", idV, idN);
  if (vectorLength(fP->attrV) > 0)
    stringsInAppend(&match, "meta.a", (const char**) fP->attrV, vectorLength(fP->attrV));
  windowFilterAppend(&match, fP, cP->tObserved);
  datasetFilterAppend(&match, fP);

  if (period == 0)
    bucketP = BCON_NEW("$literal", BCON_INT64(timeAt));
  else
    bucketP = BCON_NEW("$add", "[", BCON_INT64(timeAt),
                         "{", "$subtract", "[",
                           "{", "$subtract", "[", BCON_UTF8(tField), BCON_INT64(timeAt), "]", "}",
                           "{", "$mod", "[", "{", "$subtract", "[", BCON_UTF8(tField), BCON_INT64(timeAt), "]", "}", BCON_INT64(period), "]", "}",
                         "]", "}",
                       "]");

  pipelineP = BCON_NEW("pipeline", "[",
    "{", "$match", BCON_DOCUMENT(&match), "}",
    "{", "$project", "{",
      "_id", BCON_INT32(0),
      "e",   BCON_UTF8("$meta.e"),
      "a",   BCON_UTF8("$meta.a"),
      "d",   "{", "$ifNull", "[", BCON_UTF8("$d"), BCON_UTF8(""), "]", "}",
      "b",   BCON_DOCUMENT(bucketP),
      "num", "{", "$cond", "[",
               "{", "$ne", "[", "{", "$type", BCON_UTF8("$vn"), "}", BCON_UTF8("missing"), "]", "}",
               BCON_UTF8("$vn"),
               "{", "$cond", "[",
                 "{", "$eq", "[", "{", "$type", BCON_UTF8("$v"), "}", BCON_UTF8("bool"), "]", "}",
                 "{", "$cond", "[", BCON_UTF8("$v"), BCON_DOUBLE(1.0), BCON_DOUBLE(0.0), "]", "}",
                 BCON_NULL,
               "]", "}",
             "]", "}",
      "ok",  "{", "$and", "[",
               "{", "$eq", "[", BCON_UTF8("$k"), BCON_INT32(LdAttrProperty), "]", "}",
               "{", "$ne", "[", BCON_UTF8("$op"), BCON_UTF8("deleted"), "]", "}",
               "{", "$or", "[",
                 "{", "$ne", "[", "{", "$type", BCON_UTF8("$vn"), "}", BCON_UTF8("missing"), "]", "}",
                 "{", "$eq", "[", "{", "$type", BCON_UTF8("$v"), "}", BCON_UTF8("bool"), "]", "}",
               "]", "}",
             "]", "}",
    "}", "}",
    "{", "$group", "{",
      "_id",   "{", "e", BCON_UTF8("$e"), "a", BCON_UTF8("$a"), "d", BCON_UTF8("$d"), "b", BCON_UTF8("$b"), "}",
      "n",     "{", "$sum", BCON_INT32(1), "}",
      "sum",   "{", "$sum", BCON_UTF8("$num"), "}",
      "sumsq", "{", "$sum", "{", "$multiply", "[", BCON_UTF8("$num"), BCON_UTF8("$num"), "]", "}", "}",
      "min",   "{", "$min", BCON_UTF8("$num"), "}",
      "max",   "{", "$max", BCON_UTF8("$num"), "}",
      "dev",   "{", "$stdDevPop", BCON_UTF8("$num"), "}",
      "ok",    "{", "$min", BCON_UTF8("$ok"), "}",
      "ds",    "{", "$addToSet", BCON_UTF8(distinct ? "$num" : "$$REMOVE"), "}",   // $$REMOVE: nothing added
    "}", "}",
    "{", "$sort", "{", "_id.e", BCON_INT32(1), "_id.a", BCON_INT32(1), "_id.d", BCON_INT32(1), "_id.b", BCON_INT32(1), "}", "}",
  "]");

  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "allowDiskUse", true);

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(cP->attrsP, MONGOC_QUERY_NONE, pipelineP, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  AggrRow*         rowV   = NULL;
  int              rowN   = 0;
  int              rowMax = 0;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    if (rowN == rowMax)
    {
      int      newMax = (rowMax == 0) ? 256 : rowMax * 2;
      AggrRow* newV   = (AggrRow*) corRealloc(rowV, newMax * sizeof(AggrRow));

      if (newV == NULL)
      {
        rowN = -1;
        break;
      }

      rowV   = newV;
      rowMax = newMax;
    }

    AggrRow*    rP = &rowV[rowN++];
    bson_iter_t it;
    bson_iter_t sub;

    memset(rP, 0, sizeof(*rP));

    if (bson_iter_init(&it, docP) == false)
      continue;

    while (bson_iter_next(&it))
    {
      const char* key = bson_iter_key(&it);

      if ((strcmp(key, "_id") == 0) && BSON_ITER_HOLDS_DOCUMENT(&it) && bson_iter_recurse(&it, &sub))
      {
        while (bson_iter_next(&sub))
        {
          const char* k = bson_iter_key(&sub);

          if      (strcmp(k, "e") == 0)  rP->entityId = corAllocStrdup(&corRest.kalloc, bson_iter_utf8(&sub, NULL));
          else if (strcmp(k, "a") == 0)  rP->attrName = corAllocStrdup(&corRest.kalloc, bson_iter_utf8(&sub, NULL));
          else if (strcmp(k, "d") == 0)  rP->datasetId = corAllocStrdup(&corRest.kalloc, bson_iter_utf8(&sub, NULL));
          else if (strcmp(k, "b") == 0)  rP->startNs  = bson_iter_as_int64(&sub);
        }
      }
      else if (strcmp(key, "n") == 0)      rP->n     = bson_iter_as_double(&it);
      else if (strcmp(key, "sum") == 0)    rP->sum   = bson_iter_as_double(&it);
      else if (strcmp(key, "sumsq") == 0)  rP->sumsq = bson_iter_as_double(&it);
      else if (strcmp(key, "min") == 0)    rP->min   = bson_iter_as_double(&it);
      else if (strcmp(key, "max") == 0)    rP->max   = bson_iter_as_double(&it);
      else if (strcmp(key, "dev") == 0)    rP->stddev = bson_iter_as_double(&it);
      else if (strcmp(key, "ok") == 0)     rP->ok    = BSON_ITER_HOLDS_BOOL(&it) && bson_iter_bool(&it);
      else if ((strcmp(key, "ds") == 0) && BSON_ITER_HOLDS_ARRAY(&it) && bson_iter_recurse(&it, &sub))
      {
        int n = 0;

        while (bson_iter_next(&sub))
        {
          if (BSON_ITER_HOLDS_NULL(&sub) == false)
            ++n;
        }

        rP->distinct = n;
      }
    }

    if ((rP->entityId == NULL) || (rP->attrName == NULL) || (rP->datasetId == NULL))
      --rowN;
  }

  if ((rowN >= 0) && mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc-troe: the aggregation of a temporal query failed: %s", error.message);
    rowN = -1;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);
  bson_destroy(pipelineP);
  bson_destroy(bucketP);
  bson_destroy(&match);

  if (rowN < 0)
  {
    if (rowV != NULL) free(rowV);
    *rowNP = -1;
    return NULL;
  }

  *rowNP = rowN;
  return rowV;
}



// -----------------------------------------------------------------------------
//
// aggrAttribute - one dataset of an aggregated attribute, from its buckets [r0, r1), into wrapperP: the methods
// computed from the accumulators as ldToAggregatedValues computes them, the same empty-bucket rules. The wrapper
// is keyed by datasetId ({ "@none": { ... }, "urn:ds:1": { ... } }), the shape the broker unwraps into a plain
// attribute, or into an array of them - "separated by datasetId" (§ 5.3.2.7), as timescale's.
//
static void aggrAttribute(CorNode* wrapperP, AggrRow* rowV, int r0, int r1, TroeQueryFilter* fP)
{
  CorAlloc* kaP        = corRest.kallocP;
  CorNode*  attrP      = corTreeObject(kaP, (rowV[r0].datasetId[0] == 0) ? "@none" : rowV[r0].datasetId);
  bool      zeroPeriod = (fP->aggrPeriodNs == 0);
  uint64_t  endNs      = fP->endTimeAtNs;

  corTreeChildAdd(attrP, corTreeString(kaP, "type", "Property"));

  for (int m = 0; fP->aggrMethodsV[m] != NULL; m++)
  {
    const char* method = fP->aggrMethodsV[m];
    CorNode*    arrP   = corTreeArray(kaP, method);

    for (int r = r0; r < r1; r++)
    {
      AggrRow*  rP     = &rowV[r];
      uint64_t  bStart = (uint64_t) rP->startNs;
      uint64_t  bEnd   = zeroPeriod ? endNs : bStart + fP->aggrPeriodNs;
      double    n      = rP->n;
      double    v;

      if (bEnd > endNs)                                // clipped to the explicit endTimeAt
        bEnd = endNs;

      if      ((strcmp(method, "totalCount") == 0) || (strcmp(method, "count") == 0))  v = n;
      else if (strcmp(method, "distinctCount") == 0)                                  v = rP->distinct;
      else if (strcmp(method, "sum")           == 0)                                  v = rP->sum;
      else if (strcmp(method, "sumsq")         == 0)                                  v = rP->sumsq;
      else if (strcmp(method, "avg")           == 0)                                  v = rP->sum / n;
      else if (strcmp(method, "min")           == 0)                                  v = rP->min;
      else if (strcmp(method, "max")           == 0)                                  v = rP->max;
      else if (strcmp(method, "stddev")        == 0)
      {
        if (n < 2)
          continue;

        v = rP->stddev;
      }
      else
        continue;

      CorNode* tupleP = corTreeArray(kaP, NULL);

      corTreeChildAdd(tupleP, corTreeFloat(kaP, NULL, v));
      corTreeChildAdd(tupleP, corTreeString(kaP, NULL, aggrNsToIso(bStart)));
      corTreeChildAdd(tupleP, corTreeString(kaP, NULL, aggrNsToIso(bEnd)));
      corTreeChildAdd(arrP, tupleP);
    }

    corTreeChildAdd(attrP, arrP);
  }

  corTreeChildAdd(wrapperP, attrP);
}



// -----------------------------------------------------------------------------
//
// HistIx - an entity of a page by its id, for bsearch
//
typedef struct HistIx
{
  const char*  id;
  int          ix;
} HistIx;

static int histIxCompare(const void* a, const void* b)
{
  return strcmp(((const HistIx*) a)->id, ((const HistIx*) b)->id);
}



// -----------------------------------------------------------------------------
//
// pageHistRead - entityEventsRead and lastModifiedRead for the entities of a page at once: one find of their
// events, one $group of their last writes (only when lastWriteNeeded) - instead of two round trips per entity.
// heV[ix] for idV[ix].
//
static bool pageHistRead(TroeMongocConn* cP, const char** idV, int idN, HistEntity* heV)
{
  HistIx*    sortV = (HistIx*)    corAlloc(&corRest.kalloc, idN * sizeof(HistIx));
  EventsAcc* accV  = (EventsAcc*) corAlloc(&corRest.kalloc, idN * sizeof(EventsAcc));
  bool       ok    = true;

  for (int ix = 0; ix < idN; ix++)
  {
    memset(&heV[ix], 0, sizeof(HistEntity));
    heV[ix].id = idV[ix];
    sortV[ix]  = (HistIx) { idV[ix], ix };
    accV[ix]   = (EventsAcc) { -1, NULL };
  }

  qsort(sortV, idN, sizeof(HistIx), histIxCompare);

  //
  // The events
  //
  bson_t           filter;
  const bson_t*    docP;
  bson_error_t     error;
  mongoc_cursor_t* cursorP;

  bson_init(&filter);
  stringsInAppend(&filter, "e", idV, idN);
  cursorP = mongoc_collection_find_with_opts(cP->entitiesP, &filter, NULL, NULL);

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t iter;

    if (!bson_iter_init_find(&iter, docP, "e") || !BSON_ITER_HOLDS_UTF8(&iter))
      continue;

    HistIx  key = { bson_iter_utf8(&iter, NULL), 0 };
    HistIx* hP  = (HistIx*) bsearch(&key, sortV, idN, sizeof(HistIx), histIxCompare);

    if (hP != NULL)
      eventApply(&heV[hP->ix], &accV[hP->ix], mongocBsonToTree(corRest.kallocP, docP));
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the events of a page of %d entities: %s", idN, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&filter);

  for (int ix = 0; ix < idN; ix++)
    eventsFinish(&heV[ix], &accV[ix]);

  if ((ok == false) || (lastWriteNeeded() == false))
    return ok;

  //
  // The last writes
  //
  bson_t match;

  bson_init(&match);
  stringsInAppend(&match, "meta.e", idV, idN);

  bson_t* pipelineP = BCON_NEW("pipeline", "[",
                                 "{", "$match", BCON_DOCUMENT(&match), "}",
                                 "{", "$group", "{", "_id", BCON_UTF8("$meta.e"), "m", "{", "$max", BCON_UTF8("$m"), "}", "}", "}",
                               "]");

  cursorP = mongoc_collection_aggregate(cP->attrsP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t idIter;
    bson_iter_t mIter;

    if (!bson_iter_init_find(&idIter, docP, "_id") || !BSON_ITER_HOLDS_UTF8(&idIter))
      continue;
    if (!bson_iter_init_find(&mIter, docP, "m") || !BSON_ITER_HOLDS_INT64(&mIter))
      continue;

    HistIx  key = { bson_iter_utf8(&idIter, NULL), 0 };
    HistIx* hP  = (HistIx*) bsearch(&key, sortV, idN, sizeof(HistIx), histIxCompare);
    int64_t m   = bson_iter_int64(&mIter);

    if ((hP != NULL) && (m > heV[hP->ix].modifiedAtNs))
      heV[hP->ix].modifiedAtNs = m;
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: the last writes of a page of %d entities: %s", idN, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(pipelineP);
  bson_destroy(&match);

  return ok;
}



// -----------------------------------------------------------------------------
//
// chunkRead - the history of the entities candV[from, to) of a query's page, for their answers: their events
// and last writes (pageHistRead) and their instances in the window - one find for all of them (of the
// attributes the query asks for, and those q and the geo-query look at), sorted by entity, then attribute.
// heV[k] is candV[from + k]'s; an entity's instances: entityInstances(vP, id, &heV[k]). *vP is the caller's
// to free.
//
static bool chunkRead(TroeMongocConn* cP, Candidate* candV, int from, int to, TroeQueryFilter* fP, HistEntity* heV, InstVec* vP)
{
  int          idN = to - from;
  const char** idV = (const char**) corAlloc(&corRest.kalloc, idN * sizeof(char*));

  for (int k = 0; k < idN; k++)
    idV[k] = candV[from + k].id;

  if (pageHistRead(cP, idV, idN, heV) == false)
    return false;

  bson_t filter;

  bson_init(&filter);
  stringsInAppend(&filter, "meta.e", idV, idN);
  readAttrsFilterAppend(&filter, fP);
  windowFilterAppend(&filter, fP, cP->tObserved);

  bool ok = instancesRead(cP->attrsP, &filter, NULL, fP, cP->tObserved, vP);

  bson_destroy(&filter);

  if (ok && (vP->n > 1))
    qsort(vP->v, vP->n, sizeof(TroeMongocInst), instEntityCompare);

  return ok;
}



// -----------------------------------------------------------------------------
//
// aggregatedDocs - the page's entities, aggregated by MongoDB (§ 5.3.2.7)
//
// One aggregation for the whole page, where the instances' answer reads every instance of every entity and
// the broker then aggregates them: only the accumulators of each bucket - count, sum, sum of squares, min,
// max, the distinct values - come back. Each entity's events and last write are read as for its instances'
// answer (its id, type, createdAt, modifiedAt, deletedAt).
//
// AGGR_DECLINED when an instance in the window is anything but a Number or Boolean Property value (a string,
// a compound, a Relationship, a deletion, ...) or an attribute has more instances than the instance cap
// (the broker would aggregate only the capped page) - the caller then answers with the instances.
//
static int aggregatedDocs(TroeMongocConn* cP, Candidate* candV, int from, int to, TroeQueryFilter* fP, CorNode* arrP, TroeRangeInfo* rangeOut)
{
  int idN = to - from;

  if (idN <= 0)
    return TROE_OK;

  const char** idV      = (const char**) corAlloc(&corRest.kalloc, idN * sizeof(char*));
  bool         distinct = false;
  int          cap      = (fP->instanceCap > 0) ? fP->instanceCap : troeMongocInstanceCap;

  for (int ix = 0; ix < idN; ix++)
    idV[ix] = candV[from + ix].id;

  for (int m = 0; fP->aggrMethodsV[m] != NULL; m++)
  {
    if (strcmp(fP->aggrMethodsV[m], "distinctCount") == 0)
      distinct = true;
  }

  int      rowN = 0;
  AggrRow* rowV = aggrRowsRead(cP, idV, idN, fP, distinct, &rowN);

  if (rowN < 0)
    return TROE_ERR;

  //
  // Anything the broker would aggregate differently: declined, before a document is built
  //
  double total = 0;

  for (int r = 0; r < rowN; r++)
  {
    if (rowV[r].ok == false)
    {
      if (rowV != NULL) free(rowV);
      return AGGR_DECLINED;
    }

    if ((r == 0) || (strcmp(rowV[r].entityId, rowV[r - 1].entityId) != 0) || (strcmp(rowV[r].attrName, rowV[r - 1].attrName) != 0))
      total = 0;

    total += rowV[r].n;
    if (total > cap)
    {
      free(rowV);
      return AGGR_DECLINED;
    }
  }

  //
  // The events and last writes of the entities with a bucket - those without an attribute in the window are
  // left out, as from the instances' answer
  //
  const char** withV = (const char**) corAlloc(&corRest.kalloc, idN * sizeof(char*));
  int          withN = 0;

  for (int r = 0; r < rowN; r++)
  {
    if ((r == 0) || (strcmp(rowV[r].entityId, rowV[r - 1].entityId) != 0))
      withV[withN++] = rowV[r].entityId;
  }

  HistEntity* heV = (HistEntity*) corAlloc(&corRest.kalloc, (withN + 1) * sizeof(HistEntity));

  if ((withN > 0) && (pageHistRead(cP, withV, withN, heV) == false))
  {
    free(rowV);
    return TROE_ERR;
  }

  //
  // The page's entities in their order (the ids')
  //
  int r  = 0;
  int w  = 0;

  for (int ix = 0; ix < idN; ix++)
  {
    const char* id = idV[ix];

    while ((r < rowN) && (strcmp(rowV[r].entityId, id) < 0))
      ++r;

    if ((r >= rowN) || (strcmp(rowV[r].entityId, id) != 0))
      continue;

    while ((w < withN) && (strcmp(withV[w], id) != 0))
      ++w;

    if (w >= withN)
      continue;

    HistEntity he = heV[w];

    CorAlloc* kaP     = corRest.kallocP;
    CorNode*  entityP = corTreeObject(kaP, NULL);

    corTreeChildAdd(entityP, corTreeString(kaP, "id", id));
    if (he.typeP != NULL)
      corTreeChildAdd(entityP, he.typeP);
    if (he.createdAtNs != 0)
      corTreeChildAdd(entityP, corTreeString(kaP, "createdAt", isoString(he.createdAtNs)));
    if (he.modifiedAtNs != 0)
      corTreeChildAdd(entityP, corTreeString(kaP, "modifiedAt", isoString(he.modifiedAtNs)));
    if (he.deletedAtNs != 0)
      corTreeChildAdd(entityP, corTreeString(kaP, "deletedAt", isoString(he.deletedAtNs)));

    while ((r < rowN) && (strcmp(rowV[r].entityId, id) == 0))
    {
      int r1 = r + 1;

      while ((r1 < rowN) && (strcmp(rowV[r1].entityId, id) == 0) && (strcmp(rowV[r1].attrName, rowV[r].attrName) == 0))
        ++r1;

      CorNode* wrapperP = corTreeObject(kaP, rowV[r].attrName);

      for (int d1; r < r1; r = d1)
      {
        for (d1 = r + 1; (d1 < r1) && (strcmp(rowV[d1].datasetId, rowV[r].datasetId) == 0); d1++)
          ;
        aggrAttribute(wrapperP, rowV, r, d1, fP);
      }

      corTreeChildAdd(entityP, wrapperP);
    }

    corTreeChildAdd(arrP, entityP);
  }

  free(rowV);

  if (rangeOut->size == 0)
    rangeOut->size = cap;

  rangeOut->aggregated = true;
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalQuery -
//
// The entities: those the selector picks by their last event (id, type, id pattern), with an instance in
// the window (?attrs, ?datasetId, the time property) - then q and the geo-query, over their instances in
// the window. In the order of their ids, paginated (offset, limit - an explicit limit=0 builds nothing);
// ?count counts them all. The page's entities' temporal representation, as a retrieve's; the byte budget:
// each entity whole or not at all, the first of the page cut if it alone does not fit.
//
// The aggregation (TroeQueryFilter.aggrPushdown): by MongoDB when it gives the broker's answer
// (aggrPushdownOk, aggregatedDocs) - else the instances, and the broker aggregates them.
//
int troeMongocEntityTemporalQuery(Tenant* tenantP, TroeQueryFilter* fP, CorNode** resultPP, TroeRangeInfo* rangeOut)
{
  if ((fP == NULL) || (resultPP == NULL))
    return TROE_ERR;

  *resultPP             = NULL;
  rangeOut->entityCount = -1;

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  int          candN = 0;
  int          withN = 0;
  int          lifeN = 0;
  Candidate*   candV = candidatesRead(&conn, fP, &candN);
  const char** withV = (candN > 0) ? withInstanceRead(&conn, fP, &withN) : NULL;
  const char** lifeV = ((candN > 0) && (withN >= 0)) ? lifeInWindowRead(&conn, fP, &lifeN) : NULL;

  if ((candN < 0) || (withN < 0) || (lifeN < 0))
  {
    if (candV != NULL) free(candV);
    if (withV != NULL) free(withV);
    if (lifeV != NULL) free(lifeV);
    troeMongocConnRelease(&conn);
    return TROE_ERR;
  }

  InstVec selV;
  bool    selector = (fP->qTree != NULL) || geoOn(fP);

  memset(&selV, 0, sizeof(selV));

  if (selector && ((withN > 0) || (lifeN > 0)) && (selectorRead(&conn, fP, &selV) == false))
  {
    if (candV != NULL) free(candV);
    if (withV != NULL) free(withV);
    if (lifeV != NULL) free(lifeV);
    troeMongocConnRelease(&conn);
    return TROE_ERR;
  }

  //
  // The entities that match, in the order of their ids (the candidates' order)
  //
  int matchN = 0;

  for (int ix = 0; ix < candN; ix++)
  {
    const char* id   = candV[ix].id;
    bool        with = (withN > 0) && (bsearch(&id, withV, withN, sizeof(char*), stringCompare) != NULL);

    candV[ix].life = (lifeN > 0) && (bsearch(&id, lifeV, lifeN, sizeof(char*), stringCompare) != NULL);

    if ((with == false) && (candV[ix].life == false))
      continue;

    if (selector)
    {
      HistEntity he;

      memset(&he, 0, sizeof(he));
      he.id = id;
      entityInstances(&selV, id, &he);

      if ((fP->qTree != NULL) && (qHolds(&he, (LdQNode*) fP->qTree, fP) == false))
        continue;
      if (geoOn(fP) && (geoHolds(&he, fP) == false))
        continue;
    }

    candV[matchN++] = candV[ix];
  }

  instVecFree(&selV);
  if (withV != NULL)
    free(withV);
  if (lifeV != NULL)
    free(lifeV);

  if (fP->count)
    rangeOut->entityCount = matchN;

  int limit  = fP->limitGiven ? fP->limit : 1000;
  int offset = (fP->offset > 0) ? fP->offset : 0;
  int end    = (limit < matchN - offset) ? offset + limit : matchN;

  rangeOut->moreEntities = (limit < matchN - offset);

  CorNode* arrP      = corTreeArray(corRest.kallocP, NULL);
  int64_t  budget    = fP->maxBytes;
  int64_t  budgetSum = 0;
  int      rc        = TROE_OK;
  int      aggrRc    = AGGR_DECLINED;

  if (aggrPushdownOk(fP))
  {
    aggrRc = aggregatedDocs(&conn, candV, offset, end, fP, arrP, rangeOut);
    if (aggrRc == TROE_ERR)
      rc = TROE_ERR;
  }

  //
  // The page's history read 100 entities at a time (chunkRead: three reads per chunk, not three per entity) -
  // a page the byte budget ends early has read at most the rest of its chunk for nothing
  //
  HistEntity* heV    = (HistEntity*) corAlloc(&corRest.kalloc, 100 * sizeof(HistEntity));
  InstVec     chunkV;
  int         c0     = offset;
  int         c1     = offset;

  memset(&chunkV, 0, sizeof(chunkV));

  for (int ix = offset; (ix < end) && (aggrRc == AGGR_DECLINED); ix++)
  {
    if (fP->idsOnly)                                   // an EntityMap's ids - the selector chose the entity, its history is not read
    {
      CorNode* docP = corTreeObject(corRest.kallocP, NULL);
      corTreeChildAdd(docP, corTreeString(corRest.kallocP, "id", candV[ix].id));
      corTreeChildAdd(arrP, docP);
      continue;
    }

    if (ix >= c1)
    {
      instVecFree(&chunkV);
      memset(&chunkV, 0, sizeof(chunkV));

      c0 = ix;
      c1 = (ix + 100 < end) ? ix + 100 : end;

      if (chunkRead(&conn, candV, c0, c1, fP, heV, &chunkV) == false)
      {
        rc = TROE_ERR;
        break;
      }
    }

    HistEntity he = heV[ix - c0];

    entityInstances(&chunkV, he.id, &he);

    int      outcome   = DOC_FITS;
    int64_t  docBytes  = 0;
    bool     first     = (arrP->value.head == NULL);
    int64_t  remaining = (budget > 0) ? ((budget > budgetSum) ? budget - budgetSum : 1) : 0;
    CorNode* docP      = entityDoc(&he, fP, rangeOut, remaining, first, &outcome, &docBytes);

    if (outcome == DOC_NO_FIT)                         // the page ends before this entity
    {
      fP->budgetHit          = true;
      fP->budgetFetched      = ix - offset;
      rangeOut->moreEntities = true;
      break;
    }

    if (outcome == DOC_CUT)                            // the first entity, cut - and the page ends with it
    {
      fP->budgetHit     = true;
      fP->budgetFetched = ix - offset + 1;
      if (ix + 1 < matchN)
        rangeOut->moreEntities = true;
      corTreeChildAdd(arrP, docP);
      break;
    }

    budgetSum += docBytes;

    if ((docP != NULL) && ((candV[ix].life == true) || hasAttributes(docP)))
      corTreeChildAdd(arrP, docP);
  }

  instVecFree(&chunkV);

  if (candV != NULL)
    free(candV);

  troeMongocConnRelease(&conn);

  if (rc == TROE_OK)
    *resultPP = arrP;

  return rc;
}
