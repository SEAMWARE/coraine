//
// FILE            troeMongocTimepoint.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The entity AS IT WAS at a point in time, from the MongoDB history - TroeDriver.entityAtRetrieve (the
// timepoint retrieve, doc/timepoint.md) - and the entities at a point in time that match a query -
// TroeDriver.entityAtQuery (the timepoint query). corDB's rules (corDbTimepoint.c), on the history's two
// collections:
//   - the entity existed at T: its last event (entities) at or before T is a creation or a replace - system
//     time, whatever the axis
//   - its life at T started with the last creation at or before T: instances older than that belong to an
//     earlier life (an entity delete leaves no deletion on its attributes)
//   - per attribute and datasetId, the instance of that life with the latest time at or before T on the axis
//     (TROE_AT_MODIFIED: modifiedAt; TROE_AT_OBSERVED: observedAt, modifiedAt for one without it); a deletion
//     counts at its time and leaves the attribute out
//   - its types: those of its last event at or before T (an event keeps the entity's types)
//   - its attributes in the order they were created, by name for those created together (the history keeps
//     no order of an entity's members)
//
// The answer is in the store's model (troeMongocInstToDbModel): the broker projects and renders it as a Core
// API answer. The entity's Scope at T is its plain member, as in the store.
//
// The query: the entities of the history that have an event at or before T (only those named, when the query
// names ids; only those with one of the types asked for in such an event, when it names types), in the order they
// came into the history (their first event; by id for those of one instant), each rebuilt at T until the page has
// its matches - then the query of shared/dbEntityQuery.c over them: its matching, ordering, paging and count,
// corDB's. A count, a near query and a distance order rebuild every one.
//
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // int64_t, uint64_t
#include <stdio.h>                                        // snprintf
#include <stdlib.h>                                       // malloc, realloc, free, qsort
#include <string.h>                                       // strcmp, memset, memcpy
#include <math.h>                                         // fabs

#include <mongoc/mongoc.h>                                // mongoc_*

#include "corBase/corMemory.h"                            // corRealloc
#include "corLog/corLog.h"                                // COR_E
#include "corAlloc/corAlloc.h"                            // corAlloc
#include "corAlloc/corAllocStrdup.h"                      // corAllocStrdup
#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeBuilder.h"                       // corTreeObject, corTreeArray, corTreeString, corTreeInteger, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                        // corTreeLookup
#include "corRest/CorRestState.h"                         // corRest
#include "corNgsild/ldTermId.h"                           // ldNodeRename
#include "corNgsild/LdVocab.h"                            // LD_VOCAB_SCOPE, LD_VOCAB_EXPIRES_AT
#include "corNgsild/ldCheckDateTime.h"                    // ldIsoToNanoseconds

#include "db/Tenant.h"                                    // Tenant
#include "troe/TroeDriver.h"                              // TROE_*, TROE_AT_*
#include "db/DbDriver.h"                                  // DB_OK
#include "db/DbQueryFilter.h"                             // DbQueryFilter
#include "shared/dbEntityQuery.h"                         // dbEntityQueryList, dbEntityQueryNeeded, dbEntityQueryMatch*
#include "currentState/mongoc/mongocBsonToTree.h"         // mongocBsonToTree
#include "currentState/mongoc/mongocArrayBegin.h"         // mongocArrayBegin
#include "temporal/mongoc/troeMongocDoc.h"                // TroeMongocInst, troeMongocInstFromDoc, troeMongocInstToDbModel
#include "temporal/mongoc/troeMongocInit.h"               // TroeMongocConn, troeMongocConnGet
#include "temporal/mongoc/troeMongocTimepoint.h"          // Own interface



// -----------------------------------------------------------------------------
//
// Event - an entity event: when, what, the entity's types then
//
typedef struct Event
{
  int64_t      at;
  const char*  op;
  CorNode*     typesP;
} Event;

static int eventCompare(const void* a, const void* b)
{
  int64_t aAt = ((const Event*) a)->at;
  int64_t bAt = ((const Event*) b)->at;

  return (aAt < bAt) ? -1 : ((aAt > bAt) ? 1 : 0);
}



// -----------------------------------------------------------------------------
//
// Life - the entity's life that T is in: its start (0: it did not exist at T), its last write in it (events
// only), its types then
//
typedef struct Life
{
  int64_t   start;
  int64_t   lastAt;
  CorNode*  typesP;
} Life;



// -----------------------------------------------------------------------------
//
// lifeRead - the entity's events, into *lifeP; false: the read failed
//
static bool lifeRead(TroeMongocConn* cP, const char* entityId, int64_t atNs, Life* lifeP)
{
  bson_t           filter;
  const bson_t*    docP;
  bson_error_t     error;
  Event*           evV  = NULL;
  int              evN  = 0;
  int              evMax = 0;
  bool             ok   = true;

  memset(lifeP, 0, sizeof(*lifeP));

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "e", entityId);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(cP->entitiesP, &filter, NULL, NULL);

  while (mongoc_cursor_next(cursorP, &docP))
  {
    if (evN == evMax)
    {
      int    max = (evMax == 0) ? 16 : evMax * 2;
      Event* v   = (Event*) corRealloc(evV, max * sizeof(Event));

      if (v == NULL)
      {
        ok = false;
        break;
      }
      evV   = v;
      evMax = max;
    }

    CorNode* treeP = mongocBsonToTree(corRest.kallocP, docP);
    Event*   eP    = &evV[evN];

    memset(eP, 0, sizeof(*eP));
    for (CorNode* fP = treeP->value.head; fP != NULL; fP = fP->next)
    {
      if      ((strcmp(fP->name, "at") == 0) && (fP->type == CorInt))       eP->at     = fP->value.i;
      else if ((strcmp(fP->name, "op") == 0) && (fP->type == CorString))    eP->op     = fP->value.s;
      else if (strcmp(fP->name, "types") == 0)                               eP->typesP = fP;
    }

    if (eP->op != NULL)
      ++evN;
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the events of '%s': %s", entityId, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&filter);

  if (ok)
  {
    if (evN > 1)
      qsort(evV, evN, sizeof(Event), eventCompare);

    for (int ix = 0; (ix < evN) && (evV[ix].at <= atNs); ix++)
    {
      Event* eP = &evV[ix];

      if (strcmp(eP->op, "deleted") == 0)
      {
        lifeP->start = 0;
        continue;
      }

      if ((strcmp(eP->op, "created") == 0) || (lifeP->start == 0))   // a replace whose creation is not in the history: its life from there
        lifeP->start = eP->at;

      lifeP->lastAt = eP->at;
      lifeP->typesP = eP->typesP;
    }
  }

  if (evV != NULL)
    free(evV);

  return ok;
}



// -----------------------------------------------------------------------------
//
// instanceTime - an instance's time on the axis; a deletion's is when it was deleted
//
static int64_t instanceTime(TroeMongocInst* iP, int axis)
{
  if ((axis == TROE_AT_OBSERVED) && (troeMongocOpDeleted(iP) == false) && (iP->observedAtNs != 0))
    return iP->observedAtNs;

  return iP->modifiedAtNs;
}



// -----------------------------------------------------------------------------
//
// sameDataset -
//
static bool sameDataset(const char* a, const char* b)
{
  if ((a == NULL) || (b == NULL))
    return (a == b);

  return strcmp(a, b) == 0;
}



// -----------------------------------------------------------------------------
//
// Best - the instance of an attribute and datasetId at T, and when its attribute was created (its earliest
// instance at T - what orders the entity's attributes)
//
typedef struct Best
{
  TroeMongocInst*  iP;
  int64_t          attrCreatedNs;
} Best;



// -----------------------------------------------------------------------------
//
// bestCompare - the instances at T in the entity's order: by attribute creation, then name, then datasetId
// (the default instance first)
//
static int bestCompare(const void* a, const void* b)
{
  const Best*           aP = (const Best*) a;
  const Best*           bP = (const Best*) b;
  const TroeMongocInst* aiP = aP->iP;
  const TroeMongocInst* biP = bP->iP;

  if (aP->attrCreatedNs != bP->attrCreatedNs)
    return (aP->attrCreatedNs < bP->attrCreatedNs) ? -1 : 1;

  int c = strcmp(aiP->attrName, biP->attrName);

  if (c != 0)
    return c;

  if ((aiP->datasetId == NULL) != (biP->datasetId == NULL))
    return (aiP->datasetId == NULL) ? -1 : 1;

  return (aiP->datasetId != NULL) ? strcmp(aiP->datasetId, biP->datasetId) : 0;
}



// -----------------------------------------------------------------------------
//
// integerValue - a number without a fraction as an integer, as the store held it (the history keeps every
// number as a double - what timescale's column of numbers gives, and the temporal answers render)
//
static void integerValue(CorNode* instP)
{
  CorNode* vP = corTreeLookup(instP, "value");

  if ((vP != NULL) && (vP->type == CorFloat) && (fabs(vP->value.f) < 9007199254740992.0) && ((double) (long long) vP->value.f == vP->value.f))
  {
    long long i = (long long) vP->value.f;

    vP->type    = CorInt;
    vP->value.i = i;
  }
}



// -----------------------------------------------------------------------------
//
// entityAt - the entity as it was at atNs, in the store's model; *entityPP NULL: it did not exist then
//
static bool entityAt(TroeMongocConn* cP, const char* entityId, int64_t atNs, int axis, CorNode** entityPP)
{
  CorAlloc* kaP = corRest.kallocP;
  Life      life;

  *entityPP = NULL;

  if (lifeRead(cP, entityId, atNs, &life) == false)
    return false;

  if (life.start == 0)
    return true;

  //
  // The instances of this life - of the modifiedAt axis, those written up to T
  //
  bson_t filter;
  bson_t range;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "meta.e", entityId);
  BSON_APPEND_DOCUMENT_BEGIN(&filter, "m", &range);
  BSON_APPEND_INT64(&range, "$gte", life.start);
  if (axis == TROE_AT_MODIFIED)
    BSON_APPEND_INT64(&range, "$lte", atNs);
  bson_append_document_end(&filter, &range);
  //
  // The index bounds the read where t holds the axis' time: layout 2's t is the instanceTime of the observedAt
  // axis - up to T (not from the life's start: an observedAt may be before the entity was created); layout 1's
  // is the modifiedAt - from the life's start, up to T on that axis
  //
  if (cP->tObserved == true)
  {
    if (axis == TROE_AT_OBSERVED)
      troeMongocTimeRangeAppend(&filter, 0, (int64_t) atNs);
  }
  else
    troeMongocTimeRangeAppend(&filter, life.start, (axis == TROE_AT_MODIFIED) ? (int64_t) atNs : 0);

  mongoc_cursor_t*  cursorP = mongoc_collection_find_with_opts(cP->attrsP, &filter, NULL, NULL);
  const bson_t*     docP;
  bson_error_t      error;
  Best*             bestV   = NULL;
  int               bestN   = 0;
  int               bestMax = 0;
  bool              ok      = true;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    TroeMongocInst* iP = (TroeMongocInst*) corAlloc(&corRest.kalloc, sizeof(TroeMongocInst));

    if ((iP == NULL) || (troeMongocInstFromDoc(kaP, docP, iP) == false))
      continue;

    int64_t t = instanceTime(iP, axis);

    if ((t == 0) || (t > atNs))
      continue;

    int b;
    for (b = 0; b < bestN; b++)
    {
      if ((strcmp(bestV[b].iP->attrName, iP->attrName) == 0) && sameDataset(bestV[b].iP->datasetId, iP->datasetId))
        break;
    }

    if (b < bestN)
    {
      int64_t bt = instanceTime(bestV[b].iP, axis);

      if ((t > bt) || ((t == bt) && (iP->modifiedAtNs > bestV[b].iP->modifiedAtNs)))
        bestV[b].iP = iP;
      continue;
    }

    if (bestN == bestMax)
    {
      int               max = (bestMax == 0) ? 16 : bestMax * 2;
      Best*             v   = (Best*) corRealloc(bestV, max * sizeof(Best));

      if (v == NULL)
      {
        ok = false;
        break;
      }
      bestV   = v;
      bestMax = max;
    }

    bestV[bestN++] = (Best) { iP, 0 };
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the instances of '%s': %s", entityId, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&filter);

  if (ok == false)
  {
    if (bestV != NULL) free(bestV);
    return false;
  }

  for (int b = 0; b < bestN; b++)
  {
    bestV[b].attrCreatedNs = bestV[b].iP->createdAtNs;

    for (int o = 0; o < bestN; o++)
    {
      if ((bestV[o].iP->createdAtNs < bestV[b].attrCreatedNs) && (strcmp(bestV[o].iP->attrName, bestV[b].iP->attrName) == 0))
        bestV[b].attrCreatedNs = bestV[o].iP->createdAtNs;
    }
  }

  if (bestN > 1)
    qsort(bestV, bestN, sizeof(Best), bestCompare);

  //
  // The entity: id, type, createdAt (its life's start), modifiedAt (its last write in this life, at or
  // before T), its attributes - the deleted ones left out
  //
  CorNode* entityP    = corTreeObject(kaP, NULL);
  CorNode* typeP      = NULL;
  int64_t  modifiedNs = (life.lastAt > life.start) ? life.lastAt : life.start;

  corTreeChildAdd(entityP, corTreeString(kaP, "id", entityId));

  if ((life.typesP != NULL) && (life.typesP->type == CorArray) && (life.typesP->value.head != NULL))
  {
    if (life.typesP->value.head->next == NULL)
      typeP = corTreeString(kaP, "type", life.typesP->value.head->value.s);
    else                                                   // several: an array, in the order given (§ 5.2.6.4.2)
    {
      typeP = life.typesP;
      ldNodeRename(typeP, "type");
    }
    corTreeChildAdd(entityP, typeP);
  }

  CorNode* createdAtP  = corTreeInteger(kaP, "createdAt",  (long long) life.start);
  CorNode* modifiedAtP = corTreeInteger(kaP, "modifiedAt", 0);

  corTreeChildAdd(entityP, createdAtP);
  corTreeChildAdd(entityP, modifiedAtP);

  CorNode* attrP = NULL;

  for (int b = 0; b < bestN; b++)
  {
    TroeMongocInst* iP = bestV[b].iP;

    if (troeMongocOpDeleted(iP))
      continue;

    if (iP->modifiedAtNs > modifiedNs)
      modifiedNs = iP->modifiedAtNs;

    //
    // The Scope: in the history a Property's instances (§ 5.3.2.5), in an entity a plain member - its value
    //
    if (strcmp(iP->attrName, LD_VOCAB_SCOPE) == 0)
    {
      CorNode* instP  = troeMongocInstToDbModel(iP, kaP);
      CorNode* valueP = (instP != NULL) ? corTreeLookup(instP, "value") : NULL;

      if (valueP != NULL)
      {
        corTreeChildRemove(instP, valueP);
        ldNodeRename(valueP, LD_VOCAB_SCOPE);
        corTreeChildAdd(entityP, valueP);
      }
      continue;
    }

    //
    // expiresAt: in the history its own member, expiresAtHistory, a Property whose value is the DateTime - in an
    // entity a plain member, the DB model's epoch nanoseconds
    //
    if (strcmp(iP->attrName, "expiresAtHistory") == 0)
    {
      CorNode* instP  = troeMongocInstToDbModel(iP, kaP);
      CorNode* valueP = (instP != NULL) ? corTreeLookup(instP, "value") : NULL;
      int64_t  ns     = ((valueP != NULL) && (valueP->type == CorString)) ? ldIsoToNanoseconds(valueP->value.s) : 0;

      if (ns > 0)
        corTreeChildAdd(entityP, corTreeInteger(kaP, LD_VOCAB_EXPIRES_AT, (long long) ns));
      continue;
    }

    if ((attrP == NULL) || (strcmp(attrP->name, iP->attrName) != 0))
    {
      attrP = corTreeObject(kaP, iP->attrName);
      corTreeChildAdd(entityP, attrP);
    }

    CorNode* instP = troeMongocInstToDbModel(iP, kaP);

    integerValue(instP);
    corTreeChildAdd(attrP, instP);
  }

  if (bestV != NULL)
    free(bestV);

  modifiedAtP->value.i = modifiedNs;
  *entityPP            = entityP;

  return true;
}



// -----------------------------------------------------------------------------
//
// troeMongocTimepointRetrieve - see troeMongocTimepoint.h
//
int troeMongocTimepointRetrieve(Tenant* tenantP, const char* entityId, uint64_t atNs, int axis, CorNode** entityPP)
{
  TroeMongocConn conn;

  *entityPP = NULL;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool ok = entityAt(&conn, entityId, (int64_t) atNs, axis, entityPP);

  troeMongocConnRelease(&conn);

  if (ok == false)
    return TROE_ERR;

  return (*entityPP != NULL) ? TROE_OK : TROE_NOT_FOUND;
}



// -----------------------------------------------------------------------------
//
// troeMongocTimepointQuery - see troeMongocTimepoint.h
//
int troeMongocTimepointQuery(Tenant* tenantP, DbQueryFilter* filterP, uint64_t atNs, int axis, CorNode** arrayPP)
{
  TroeMongocConn conn;
  CorNode*       listP = corTreeArray(corRest.kallocP, NULL);

  *arrayPP = NULL;

  if (listP == NULL)
    return TROE_ERR;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  //
  // The entities with an event at or before T, by their first one: [ { $match }, { $group }, { $sort } ]
  //
  bson_t pipeline;
  bson_t stages;
  bson_t stage;
  bson_t match;
  bson_t cond;
  bson_t group;
  bson_t sort;

  bson_init(&pipeline);
  mongocArrayBegin(&pipeline, "pipeline", -1, &stages);

  BSON_APPEND_DOCUMENT_BEGIN(&stages, "0", &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$match", &match);
  BSON_APPEND_DOCUMENT_BEGIN(&match, "at", &cond);
  BSON_APPEND_INT64(&cond, "$lte", (int64_t) atNs);
  bson_append_document_end(&match, &cond);
  if ((filterP != NULL) && (filterP->idV != NULL) && (filterP->idV[0] != NULL))
  {
    bson_t in;
    bson_t ids;
    char   key[16];

    BSON_APPEND_DOCUMENT_BEGIN(&match, "e", &in);
    mongocArrayBegin(&in, "$in", -1, &ids);
    for (int ix = 0; filterP->idV[ix] != NULL; ix++)
    {
      snprintf(key, sizeof(key), "%d", ix);
      BSON_APPEND_UTF8(&ids, key, filterP->idV[ix]);
    }
    bson_append_array_end(&in, &ids);
    bson_append_document_end(&match, &in);
  }

  //
  // The types asked for (type=A,B): only an entity with one of them in an event at or before T can have it at T -
  // a superset, the matcher decides on the entity as it was. An entity of another type is not rebuilt.
  //
  if ((filterP != NULL) && (filterP->typeV != NULL) && (filterP->typeV[0] != NULL))
  {
    bson_t in;
    bson_t types;
    char   key[16];

    BSON_APPEND_DOCUMENT_BEGIN(&match, "types", &in);
    mongocArrayBegin(&in, "$in", -1, &types);
    for (int ix = 0; filterP->typeV[ix] != NULL; ix++)
    {
      snprintf(key, sizeof(key), "%d", ix);
      BSON_APPEND_UTF8(&types, key, filterP->typeV[ix]);
    }
    bson_append_array_end(&in, &types);
    bson_append_document_end(&match, &in);
  }
  bson_append_document_end(&stage, &match);
  bson_append_document_end(&stages, &stage);

  BSON_APPEND_DOCUMENT_BEGIN(&stages, "1", &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$group", &group);
  BSON_APPEND_UTF8(&group, "_id", "$e");
  BSON_APPEND_DOCUMENT_BEGIN(&group, "first", &cond);
  BSON_APPEND_UTF8(&cond, "$min", "$at");
  bson_append_document_end(&group, &cond);
  bson_append_document_end(&stage, &group);
  bson_append_document_end(&stages, &stage);

  BSON_APPEND_DOCUMENT_BEGIN(&stages, "2", &stage);
  BSON_APPEND_DOCUMENT_BEGIN(&stage, "$sort", &sort);
  BSON_APPEND_INT32(&sort, "first", 1);
  BSON_APPEND_INT32(&sort, "_id",   1);
  bson_append_document_end(&stage, &sort);
  bson_append_document_end(&stages, &stage);

  bson_append_array_end(&pipeline, &stages);

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(conn.entitiesP, MONGOC_QUERY_NONE, &pipeline, NULL, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  bool             ok      = true;
  int              idN     = 0;
  int              idMax   = 0;
  char**           idV     = NULL;

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t it;

    if ((bson_iter_init_find(&it, docP, "_id") == false) || (BSON_ITER_HOLDS_UTF8(&it) == false))
      continue;

    if (idN == idMax)
    {
      int    max = (idMax == 0) ? 64 : idMax * 2;
      char** v   = (char**) corAlloc(corRest.kallocP, max * sizeof(char*));

      if (v == NULL)
      {
        ok = false;
        break;
      }

      if (idN > 0)
        memcpy(v, idV, idN * sizeof(char*));
      idV   = v;
      idMax = max;
    }

    idV[idN++] = corAllocStrdup(corRest.kallocP, bson_iter_utf8(&it, NULL));
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: the entities of the history at a point in time: %s", error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&pipeline);

  //
  // Each rebuilt at T, in the order of the result - one that did not exist then (deleted before T) is left out.
  // A plain page needs only its first offset+limit matches (dbEntityQueryNeeded): the walk stops there, and the
  // entities after them are not rebuilt - the next page rebuilds its own. A count, a near query and a distance
  // order need every match.
  //
  int                  needed   = dbEntityQueryNeeded(filterP);
  int                  matchedN = 0;
  DbEntityQueryMatcher matcher;

  if (needed > 0)
    dbEntityQueryMatcherInit(&matcher, filterP, NULL);

  for (int ix = 0; (ok == true) && (ix < idN) && ((needed == 0) || (matchedN < needed)); ix++)
  {
    CorNode* entityP = NULL;
    double   dist;

    if (idV[ix] == NULL)
      ok = false;
    else if (entityAt(&conn, idV[ix], (int64_t) atNs, axis, &entityP) == false)
      ok = false;
    else if (entityP == NULL)
      continue;
    else if (needed == 0)
      corTreeChildAdd(listP, entityP);
    else if (dbEntityQueryMatch(&matcher, entityP, &dist) == true)
    {
      corTreeChildAdd(listP, entityP);
      matchedN++;
    }
  }

  if (needed > 0)
    dbEntityQueryMatcherRelease(&matcher);

  troeMongocConnRelease(&conn);

  if (ok == false)
    return TROE_ERR;

  return (dbEntityQueryList(listP, filterP, arrayPP) == DB_OK) ? TROE_OK : TROE_ERR;
}
