//
// FILE            troeMongocWrite.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The history of the broker's writes: a request's events (troeDispatch), as documents - an entity event
// per created / replaced / deleted entity, an instance per attribute instance - inserted when the request
// is done (after the response, or before it with --troeSync), unordered, a bulk per collection.
//
// The rows are timescale's (timescaleEvent.c), one for one: a created entity's attributes fan out into
// instances of their own, a multi-instance attribute is an instance per datasetId, a deletion keeps the
// attribute's kind and carries no value.
//
#include <stdbool.h>                                      // bool
#include <stdlib.h>                                       // malloc, realloc, free
#include <string.h>                                       // strcmp, memset
#include <mongoc/mongoc.h>                                // mongoc_*

#include "corBase/corMemory.h"                            // corMalloc, corRealloc
#include "corLog/corLog.h"                                // COR_E
#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeLookup.h"                        // corTreeLookup
#include "corAlloc/corAllocStrdup.h"                      // corAllocStrdup

#include "corRest/CorRestState.h"                         // corRest
#include "corNgsild/ldAttrTypeDetect.h"                   // ldAttrTypeDetect
#include "corNgsild/ldTermId.h"                           // ldTermId, CorTerm*

#include "troe/TroeDriver.h"                              // TroeEvent, TroeOp*, TROE_*
#include "troe/troeFromMerge.h"                           // troeScopeSnapshot, troeExpiresAtSnapshot

#include "currentState/mongoc/mongocArrayBegin.h"         // mongocArrayBegin
#include "temporal/mongoc/troeMongocDoc.h"                // TroeMongocInst, troeMongocInst*
#include "temporal/mongoc/troeMongocInit.h"               // troeMongocConnGet, troeMongocConnRelease
#include "temporal/mongoc/troeMongocWriter.h"             // troeMongocUnitNew, troeMongocWriterSubmit, troeMongocHistoryLost
#include "temporal/mongoc/troeMongocWrite.h"              // Own interface



// -----------------------------------------------------------------------------
//
// opName -
//
static const char* opName(TroeOp op)
{
  switch (op)
  {
  case TroeOpEntityCreated:
  case TroeOpAttrCreated:    return "created";
  case TroeOpEntityReplaced:
  case TroeOpAttrReplaced:   return "replaced";
  case TroeOpEntityDeleted:
  case TroeOpAttrDeleted:    return "deleted";
  case TroeOpAttrModified:   return "modified";
  }

  return "modified";
}



// -----------------------------------------------------------------------------
//
// docPush - a document to a vector that grows
//
static void docPush(bson_t*** vP, int* nP, int* maxP, bson_t* docP, bool* oomP)
{
  if (*nP == *maxP)
  {
    int      max  = (*maxP == 0) ? 16 : *maxP * 2;
    bson_t** newV = (bson_t**) corRealloc(*vP, max * sizeof(bson_t*));

    if (newV == NULL)
    {
      bson_destroy(docP);
      free(docP);
      *oomP = true;
      return;
    }

    *vP   = newV;
    *maxP = max;
  }

  (*vP)[(*nP)++] = docP;
}



// -----------------------------------------------------------------------------
//
// troeMongocDocsAttrAdd -
//
void troeMongocDocsAttrAdd(TroeMongocDocs* dP, const TroeMongocInst* iP)
{
  bson_t* docP = (bson_t*) corMalloc(sizeof(bson_t));

  if (docP == NULL)
  {
    dP->oom = true;
    return;
  }

  troeMongocInstToDoc(iP, docP, dP->tObserved);
  docPush(&dP->attrV, &dP->attrN, &dP->attrMax, docP, &dP->oom);
}



// -----------------------------------------------------------------------------
//
// troeMongocDocsEntityAdd -
//
// The entity's types: an array of them always (§ 5.2.6.4.2 - one or several), from the "type" member
// when there is one (typeP), else the single entityType.
//
void troeMongocDocsEntityAdd(TroeMongocDocs* dP, const char* entityId, CorNode* typeP, const char* entityType, int64_t atNs, const char* op)
{
  bson_t* docP = (bson_t*) corMalloc(sizeof(bson_t));
  bson_t  types;

  if (docP == NULL)
  {
    dP->oom = true;
    return;
  }

  bson_init(docP);
  BSON_APPEND_UTF8(docP, "e", (entityId != NULL) ? entityId : "");
  mongocArrayBegin(docP, "types", -1, &types);

  int ix = 0;

  if ((typeP != NULL) && (typeP->type == CorArray))
  {
    for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
    {
      if ((tP->type == CorString) && (tP->value.s != NULL) && (tP->value.s[0] != 0))
      {
        char key[16];
        const char* keyP;

        bson_uint32_to_string(ix++, &keyP, key, sizeof(key));
        bson_append_utf8(&types, keyP, -1, tP->value.s, -1);
      }
    }
  }
  else
  {
    const char* single = ((typeP != NULL) && (typeP->type == CorString)) ? typeP->value.s : entityType;

    if ((single != NULL) && (single[0] != 0))
      BSON_APPEND_UTF8(&types, "0", single);
  }

  bson_append_array_end(docP, &types);
  BSON_APPEND_INT64(docP, "at", atNs);
  BSON_APPEND_UTF8(docP, "op", op);

  docPush(&dP->entityV, &dP->entityN, &dP->entityMax, docP, &dP->oom);
}



// -----------------------------------------------------------------------------
//
// troeMongocDocsFree -
//
void troeMongocDocsFree(TroeMongocDocs* dP)
{
  for (int ix = 0; ix < dP->attrN; ix++)
  {
    bson_destroy(dP->attrV[ix]);
    free(dP->attrV[ix]);
  }

  for (int ix = 0; ix < dP->entityN; ix++)
  {
    bson_destroy(dP->entityV[ix]);
    free(dP->entityV[ix]);
  }

  if (dP->attrV != NULL)   free(dP->attrV);
  if (dP->entityV != NULL) free(dP->entityV);

  memset(dP, 0, sizeof(*dP));
}



// -----------------------------------------------------------------------------
//
// insertMany - the documents into a collection, unordered
//
static bool insertMany(mongoc_collection_t* collP, bson_t** docV, int docN)
{
  if (docN == 0)
    return true;

  bson_t       opts;
  bson_error_t error;

  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "ordered", false);

  bool ok = mongoc_collection_insert_many(collP, (const bson_t**) docV, docN, &opts, NULL, &error);

  bson_destroy(&opts);

  if (ok == false)
    COR_E("mongoc TRoE: %d documents into '%s': %s", docN, mongoc_collection_get_name(collP), error.message);

  return ok;
}



// -----------------------------------------------------------------------------
//
// troeMongocDocsWrite -
//
int troeMongocDocsWrite(TroeMongocConn* cP, TroeMongocDocs* dP)
{
  int rc = TROE_OK;

  if (dP->oom == true)
  {
    COR_E("mongoc TRoE: out of memory - %d instances and %d entity events not recorded", dP->attrN, dP->entityN);
    rc = TROE_ERR;
  }
  else
  {
    if (insertMany(cP->entitiesP, dP->entityV, dP->entityN) == false)
      rc = TROE_ERR;
    if (insertMany(cP->attrsP, dP->attrV, dP->attrN) == false)
      rc = TROE_ERR;
  }

  troeMongocDocsFree(dP);
  return rc;
}



// -----------------------------------------------------------------------------
//
// attrInstancesAdd - the instance(s) of an attribute event (timescaleEvent.c's attrRowAdd)
//
// A snapshot is a wrapper keyed by datasetId - { "@none": {...}, "urn:ds:1": {...} } - and an instance
// is ONE of them: a wrapper of several instances with no datasetId in the event (a create or replace of a
// multi-instance attribute, a deleteAll) is an instance per datasetId.
//
static void attrInstancesAdd(TroeMongocDocs* dP, const TroeEvent* evP)
{
  CorNode* wrapperP = evP->attrSnapshot;

  if ((evP->datasetId == NULL) && (wrapperP != NULL) && (wrapperP->type == CorObject) &&
      (wrapperP->value.head != NULL) && (wrapperP->value.head->next != NULL))
  {
    for (CorNode* instP = wrapperP->value.head; instP != NULL; instP = instP->next)
    {
      if (instP->type != CorObject)
        continue;

      CorNode    one   = *wrapperP;
      TroeEvent  oneEv = *evP;

      one.value.head     = instP;
      one.value.tail     = instP;
      oneEv.attrSnapshot = &one;
      oneEv.datasetId    = ((instP->name != NULL) && (strcmp(instP->name, "@none") != 0)) ? instP->name : "";

      attrInstancesAdd(dP, &oneEv);
    }

    return;
  }

  TroeMongocInst inst;
  CorNode*       instP = ((wrapperP != NULL) && (wrapperP->type == CorObject)) ? wrapperP->value.head : NULL;
  const char*    dsId  = NULL;

  memset(&inst, 0, sizeof(inst));

  if ((instP != NULL) && (instP->name != NULL) && (strcmp(instP->name, "@none") != 0))
    dsId = instP->name;

  if (evP->op == TroeOpAttrDeleted)
  {
    //
    // A deletion: no value - but the attribute's kind, the instance it names when it names one (the
    // read side gives it its type and its value member, § 5.3.2.5). A deleted scope's snapshot is
    // troeScopeSnapshot's Property, or a bare string or array (no kind): a Property either way, as
    // § 5.3.2.5 has it for scope.
    //
    if ((evP->datasetId != NULL) && (wrapperP != NULL) && (wrapperP->type == CorObject))
    {
      CorNode* namedP = corTreeLookup(wrapperP, (evP->datasetId[0] != 0) ? evP->datasetId : "@none");
      if (namedP != NULL)
        instP = namedP;
    }

    if ((instP != NULL) && (instP->type == CorObject))
      inst.kind = (int) ldAttrTypeDetect(instP);
  }
  else if ((instP != NULL) && (instP->type == CorObject))
    troeMongocInstFromNode(instP, &inst);

  inst.entityId     = (evP->entityId != NULL) ? evP->entityId : "";
  inst.attrName     = (evP->attrName != NULL) ? evP->attrName : "";
  inst.datasetId    = ((evP->datasetId != NULL) && (evP->datasetId[0] != 0)) ? evP->datasetId : dsId;
  inst.op           = opName(evP->op);
  inst.modifiedAtNs = (int64_t) evP->modifiedAtNs;
  inst.createdAtNs  = (evP->createdAtNs != 0) ? (int64_t) evP->createdAtNs : (int64_t) evP->modifiedAtNs;

  //
  // The instanceId: an imported instance's own (TroeEvent.instanceId), else the one the instance
  // carries, else a new one
  //
  if ((evP->instanceId != NULL) && (evP->instanceId[0] != 0))
    inst.instanceId = evP->instanceId;
  if (inst.instanceId == NULL)
    inst.instanceId = troeMongocInstanceIdNew(&corRest.kalloc, troeMongocTime(&inst, dP->tObserved) / 1000000);

  troeMongocDocsAttrAdd(dP, &inst);
}



// -----------------------------------------------------------------------------
//
// attrsOfCreatedEntity - a created entity's attributes, an instance each (timescaleEvent.c's
// fanOutAttrsFromEntity): the create routines defer ONE entity event, the history has its attributes
//
static void attrsOfCreatedEntity(TroeMongocDocs* dP, const TroeEvent* evP)
{
  if (evP->entitySnapshot == NULL)
    return;

  for (CorNode* attrP = evP->entitySnapshot->value.head; attrP != NULL; attrP = attrP->next)
  {
    if ((attrP->name == NULL) || (attrP->name[0] == '@') || (strcmp(attrP->name, "_id") == 0))
      continue;

    CorNode*    snapshotP = attrP;
    const char* attrName  = attrP->name;

    switch (ldTermId(attrP))
    {
    case CorTermId:
    case CorTermType:
    case CorTermCreatedAt:
    case CorTermModifiedAt:
      continue;
    case CorTermScope:                                     // the Scope's first instance, a Property's (§ 5.3.2.5)
      snapshotP = troeScopeSnapshot(attrP, evP->modifiedAtNs);
      if (snapshotP == NULL)
        continue;
      break;
    case CorTermExpiresAt:                                 // the entity's, no Attribute: expiresAtHistory's first instance
      snapshotP = troeExpiresAtSnapshot(attrP, evP->modifiedAtNs);
      attrName  = "expiresAtHistory";
      if (snapshotP == NULL)
        continue;
      break;
    default:
      break;
    }

    TroeEvent attrEv;

    memset(&attrEv, 0, sizeof(attrEv));
    attrEv.op             = TroeOpAttrCreated;
    attrEv.tenantP        = evP->tenantP;
    attrEv.entityId       = evP->entityId;
    attrEv.entityType     = evP->entityType;
    attrEv.attrName       = attrName;
    attrEv.modifiedAtNs   = evP->modifiedAtNs;
    attrEv.attrSnapshot   = snapshotP;
    attrEv.entitySnapshot = evP->entitySnapshot;

    attrInstancesAdd(dP, &attrEv);
  }
}



// -----------------------------------------------------------------------------
//
// eventDocs - the documents of an event list
//
static void eventDocs(const TroeEvent* listHead, TroeMongocDocs* dP, bool tObserved)
{
  memset(dP, 0, sizeof(*dP));
  dP->tObserved = tObserved;

  for (const TroeEvent* evP = listHead; evP != NULL; evP = evP->next)
  {
    if (evP->op >= TroeOpAttrCreated)
      attrInstancesAdd(dP, evP);
    else
    {
      CorNode* typeP = (evP->entitySnapshot != NULL) ? corTreeLookup(evP->entitySnapshot, "type") : NULL;

      troeMongocDocsEntityAdd(dP, evP->entityId, typeP, evP->entityType, (int64_t) evP->modifiedAtNs, opName(evP->op));

      //
      // A created entity's attributes, as instances. Not a replaced one's: a replace defers an event
      // of its own per attribute of its body (and a deletion per instance it removed)
      //
      if (evP->op == TroeOpEntityCreated)
        attrsOfCreatedEntity(dP, evP);
    }
  }
}



// -----------------------------------------------------------------------------
//
// troeMongocEventList -
//
// Every event of a list is of one request, so of one tenant.
//
int troeMongocEventList(const TroeEvent* listHead, int count)
{
  (void) count;

  if (listHead == NULL)
    return TROE_ERR;

  TroeMongocTenant* mtP = troeMongocTenantGet(listHead->tenantP);
  TroeMongocDocs    docs;

  eventDocs(listHead, &docs, (mtP != NULL) ? mtP->tObserved : false);

  int docN = docs.attrN + docs.entityN;

  if (mtP == NULL)
  {
    troeMongocDocsFree(&docs);
    troeMongocHistoryLost("?", docN, "the tenant's history database cannot be set up");
    return TROE_ERR;
  }

  //
  // To the tenant's writers - after the response, or before it with --troeSync: either way not waited for
  //
  if (mtP->writerP != NULL)
  {
    TroeMongocUnit* uP = troeMongocUnitNew(&docs);

    if (uP == NULL)
    {
      troeMongocHistoryLost(mtP->dbName, docN, "out of memory");
      return TROE_ERR;
    }

    if (troeMongocWriterSubmit(mtP, uP) == true)
      return TROE_OK;

    docs = uP->docs;                                  // stopping - written here
    free(uP);
  }

  TroeMongocConn conn;

  troeMongocConnOpen(mtP, &conn);

  int rc = troeMongocDocsWrite(&conn, &docs);

  troeMongocConnRelease(&conn);

  if (rc != TROE_OK)
    troeMongocHistoryLost(mtP->dbName, docN, "the write failed (--troeWriters 0: nothing is held)");

  return rc;
}



// -----------------------------------------------------------------------------
//
// instanceAlreadyThere - the first instance of the batch whose instanceId the history has already, NULL
// if none (an import's instances carry theirs). *errP: the history could not be read.
//
// An instanceId is one instance (§ 5.3.2.5): an import run twice must not write its history twice. A
// time-series collection takes no unique index, so the batch is checked before it is written.
//
static char* instanceAlreadyThere(TroeMongocConn* cP, TroeMongocDocs* dP, bool* errP)
{
  bson_t filter;
  bson_t in;
  bson_t eIn;
  int    n = 0;

  bson_init(&filter);
  BSON_APPEND_DOCUMENT_BEGIN(&filter, "meta.e", &eIn);
  {
    bson_t arr;
    mongocArrayBegin(&eIn, "$in", -1, &arr);
    for (int ix = 0; ix < dP->attrN; ix++)
    {
      bson_iter_t it;
      bson_iter_t eIt;
      char        key[16];
      const char* keyP;

      if ((bson_iter_init(&it, dP->attrV[ix]) == false) || (bson_iter_find_descendant(&it, "meta.e", &eIt) == false) || (BSON_ITER_HOLDS_UTF8(&eIt) == false))
        continue;

      bson_uint32_to_string(n++, &keyP, key, sizeof(key));
      bson_append_utf8(&arr, keyP, -1, bson_iter_utf8(&eIt, NULL), -1);
    }
    bson_append_array_end(&eIn, &arr);
  }
  bson_append_document_end(&filter, &eIn);

  BSON_APPEND_DOCUMENT_BEGIN(&filter, "i", &in);
  {
    bson_t arr;
    int    k = 0;
    mongocArrayBegin(&in, "$in", -1, &arr);
    for (int ix = 0; ix < dP->attrN; ix++)
    {
      bson_iter_t it;
      char        key[16];
      const char* keyP;

      if ((bson_iter_init_find(&it, dP->attrV[ix], "i") == false) || (BSON_ITER_HOLDS_UTF8(&it) == false))
        continue;

      bson_uint32_to_string(k++, &keyP, key, sizeof(key));
      bson_append_utf8(&arr, keyP, -1, bson_iter_utf8(&it, NULL), -1);
    }
    bson_append_array_end(&in, &arr);
  }
  bson_append_document_end(&filter, &in);

  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_INT64(&opts, "limit", 1);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(cP->attrsP, &filter, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  char*            idP     = NULL;

  if (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t it;

    if (bson_iter_init_find(&it, docP, "i") && BSON_ITER_HOLDS_UTF8(&it))
      idP = corAllocStrdup(&corRest.kalloc, bson_iter_utf8(&it, NULL));
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: looking for the import's instances in the history: %s", error.message);
    *errP = true;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);
  bson_destroy(&filter);
  return idP;
}



// -----------------------------------------------------------------------------
//
// troeMongocHistoryImport -
//
// A batch with an instance the history has already is refused whole - nothing of it written - as
// timescale's transaction is: the import reports the batch, and its events, as refused.
//
int troeMongocHistoryImport(const TroeEvent* listHead, int count)
{
  (void) count;

  if (listHead == NULL)
    return TROE_ERR;

  TroeMongocConn conn;

  if (troeMongocConnGet(listHead->tenantP, &conn) == false)
  {
    COR_E("mongoc TRoE: the history database cannot be reached - the import's batch not written");
    return TROE_ERR;
  }

  TroeMongocDocs docs;
  eventDocs(listHead, &docs, conn.tObserved);

  bool  err = false;
  char* idP = (docs.attrN > 0) ? instanceAlreadyThere(&conn, &docs, &err) : NULL;
  int   rc;

  if ((err == true) || (idP != NULL))
  {
    if (idP != NULL)
      COR_E("mongoc TRoE: the import's batch has instance '%s', which the history has already - the batch is not written", idP);
    troeMongocDocsFree(&docs);
    rc = TROE_ERR;
  }
  else
    rc = troeMongocDocsWrite(&conn, &docs);

  troeMongocConnRelease(&conn);
  return rc;
}
