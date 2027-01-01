//
// FILE            troeMongocHistoryWrite.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The temporal API's own writes (§ 11.2.2 - § 11.2.7): the client dictates history, the current state is
// not involved. timescale's rules (timescaleHistoryWrite.c), on the two collections.
//
// Modify an instance (§ 11.2.5): a time-series collection refuses an update filtered on a measurement
// field - the instanceId is one - so the instance is written anew, with its instanceId, createdAt and
// sub-attributes, and the old document deleted after it, by its instanceId AND its old modifiedAt. A
// failure between the two leaves the instance twice (the old and the new), never lost.
//
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // int64_t
#include <string.h>                                       // strcmp, memset
#include <mongoc/mongoc.h>                                // mongoc_*

#include "corLog/corLog.h"                                // COR_E
#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeLookup.h"                        // corTreeLookup

#include "corRest/CorRestState.h"                         // corRest
#include "corNgsild/ldCheckDateTime.h"                    // ldIsoToNanoseconds
#include "corNgsild/ldTermId.h"                           // ldTermId, CorTerm*

#include "troe/TroeDriver.h"                              // TroeEvent, TROE_*

#include "currentState/mongoc/mongocArrayBegin.h"         // mongocArrayBegin
#include "temporal/mongoc/troeMongocDoc.h"                // TroeMongocInst, troeMongocInst*
#include "temporal/mongoc/troeMongocInit.h"               // TroeMongocConn, troeMongocConnGet, troeMongocConnRelease
#include "temporal/mongoc/troeMongocWrite.h"              // TroeMongocDocs, troeMongocDocs*, troeMongocEventList
#include "temporal/mongoc/troeMongocHistoryWrite.h"       // Own interface



// -----------------------------------------------------------------------------
//
// exists - a document matches the filter
//
static bool exists(mongoc_collection_t* collP, bson_t* filterP, bool* errP)
{
  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_INT64(&opts, "limit", 1);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, filterP, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  bool             found   = mongoc_cursor_next(cursorP, &docP);

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: %s: %s", mongoc_collection_get_name(collP), error.message);
    *errP = true;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);
  return found;
}



// -----------------------------------------------------------------------------
//
// entityHasEvents - the entity has a history (an event)
//
static bool entityHasEvents(TroeMongocConn* cP, const char* entityId, bool* errP)
{
  bson_t filter;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "e", entityId);

  bool found = exists(cP->entitiesP, &filter, errP);

  bson_destroy(&filter);
  return found;
}



// -----------------------------------------------------------------------------
//
// deleteMany -
//
static bool deleteMany(mongoc_collection_t* collP, bson_t* filterP)
{
  bson_error_t error;

  if (mongoc_collection_delete_many(collP, filterP, NULL, NULL, &error) == false)
  {
    COR_E("mongoc TRoE: delete in %s: %s", mongoc_collection_get_name(collP), error.message);
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalDelete - § 11.2.7 Delete Temporal Evolution of an Entity
//
int troeMongocEntityTemporalDelete(Tenant* tenantP, const char* entityId)
{
  if ((entityId == NULL) || (entityId[0] == 0))
    return TROE_ERR;

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool err = false;
  int  rc  = TROE_OK;

  if (entityHasEvents(&conn, entityId, &err) == false)
    rc = (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  else
  {
    bson_t filter;

    bson_init(&filter);
    BSON_APPEND_UTF8(&filter, "meta.e", entityId);
    if (deleteMany(conn.attrsP, &filter) == false)
      rc = TROE_ERR;
    bson_destroy(&filter);

    bson_init(&filter);
    BSON_APPEND_UTF8(&filter, "e", entityId);
    if (deleteMany(conn.entitiesP, &filter) == false)
      rc = TROE_ERR;
    bson_destroy(&filter);
  }

  troeMongocConnRelease(&conn);
  return rc;
}



// -----------------------------------------------------------------------------
//
// datasetFilterAppend - the default instance (no "d") or the instance of a datasetId
//
static void datasetFilterAppend(bson_t* filterP, const char* datasetId)
{
  if ((datasetId != NULL) && (datasetId[0] != 0) && (strcmp(datasetId, "@none") != 0))
    BSON_APPEND_UTF8(filterP, "d", datasetId);
  else
  {
    bson_t exists;

    BSON_APPEND_DOCUMENT_BEGIN(filterP, "d", &exists);
    BSON_APPEND_BOOL(&exists, "$exists", false);
    bson_append_document_end(filterP, &exists);
  }
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalAttrDelete - § 11.2.4 Delete Attribute from Temporal Evolution of an Entity
//
// deleteAll: every instance of the attribute; else the default instance's history, or datasetId's.
//
int troeMongocEntityTemporalAttrDelete(Tenant* tenantP, const char* entityId, const char* attrName, const char* datasetId, bool deleteAll)
{
  if ((entityId == NULL) || (attrName == NULL))
    return TROE_ERR;

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool   err = false;
  int    rc  = TROE_OK;
  bson_t filter;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "meta.e", entityId);
  BSON_APPEND_UTF8(&filter, "meta.a", attrName);

  if (entityHasEvents(&conn, entityId, &err) == false)
    rc = (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  else if (exists(conn.attrsP, &filter, &err) == false)
    rc = (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  else
  {
    if (deleteAll == false)
      datasetFilterAppend(&filter, datasetId);

    if (deleteMany(conn.attrsP, &filter) == false)
      rc = TROE_ERR;
  }

  bson_destroy(&filter);
  troeMongocConnRelease(&conn);
  return rc;
}



// -----------------------------------------------------------------------------
//
// instanceDocsAdd - an instance of the temporal API's body, as a document
//
static void instanceDocsAdd(TroeMongocDocs* dP, const char* entityId, const char* attrName, CorNode* instP, int64_t atNs)
{
  TroeMongocInst inst;

  memset(&inst, 0, sizeof(inst));
  troeMongocInstFromNode(instP, &inst);

  CorNode* dsP = corTreeLookup(instP, "datasetId");

  inst.entityId     = entityId;
  inst.attrName     = attrName;
  inst.datasetId    = ((dsP != NULL) && (dsP->type == CorString) && (strcmp(dsP->value.s, "@none") != 0)) ? dsP->value.s : NULL;
  inst.op           = "created";
  inst.createdAtNs  = atNs;
  inst.modifiedAtNs = atNs;

  if (inst.instanceId == NULL)
    inst.instanceId = troeMongocInstanceIdNew(&corRest.kalloc, troeMongocTime(&inst, dP->tObserved) / 1000000);

  troeMongocDocsAttrAdd(dP, &inst);
}



// -----------------------------------------------------------------------------
//
// bodyInstancesAdd - every instance of an EntityTemporal body: an attribute is an array of instances (a
// single object taken as one). Each instance is the request's time plus 1 ms more than the one before:
// timescale's, whose key once had the time in it.
//
static void bodyInstancesAdd(TroeMongocDocs* dP, const char* entityId, CorNode* rootP)
{
  int64_t atNs = (int64_t) corRest.requestStartTime;

  for (CorNode* attrP = rootP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if ((attrP->name == NULL) || (attrP->name[0] == '@'))
      continue;

    switch (ldTermId(attrP))
    {
    case CorTermId:
    case CorTermType:
    case CorTermScope:
    case CorTermCreatedAt:
    case CorTermModifiedAt:
      continue;
    default:
      break;
    }

    if (attrP->type == CorArray)
    {
      for (CorNode* instP = attrP->value.head; instP != NULL; instP = instP->next)
      {
        if (instP->type != CorObject)
          continue;

        instanceDocsAdd(dP, entityId, attrP->name, instP, atNs);
        atNs += 1000000;
      }
    }
    else if (attrP->type == CorObject)
    {
      instanceDocsAdd(dP, entityId, attrP->name, attrP, atNs);
      atNs += 1000000;
    }
  }
}



// -----------------------------------------------------------------------------
//
// typesMerge - § 11.2.2.4, § 11.2.3.4: the types of an EntityTemporal Fragment not yet the entity's are added to its
// list - its last event's (what the reads take the types from), in order, none twice ($addToSet)
//
static bool typesMerge(TroeMongocConn* cP, const char* entityId, CorNode* typeP)
{
  if (typeP == NULL)
    return true;

  bson_t each;
  bson_t arr;
  int    n = 0;

  bson_init(&each);
  mongocArrayBegin(&each, "$each", -1, &arr);

  if (typeP->type == CorArray)
  {
    for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
    {
      if ((tP->type == CorString) && (tP->value.s[0] != 0))
      {
        char        key[16];
        const char* keyP;

        bson_uint32_to_string(n++, &keyP, key, sizeof(key));
        bson_append_utf8(&arr, keyP, -1, tP->value.s, -1);
      }
    }
  }
  else if ((typeP->type == CorString) && (typeP->value.s[0] != 0))
  {
    BSON_APPEND_UTF8(&arr, "0", typeP->value.s);
    n = 1;
  }

  bson_append_array_end(&each, &arr);

  if (n == 0)
  {
    bson_destroy(&each);
    return true;
  }

  //
  // The last event: its _id
  //
  bson_t filter;
  bson_t opts;
  bson_t sort;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "e", entityId);
  bson_init(&opts);
  BSON_APPEND_DOCUMENT_BEGIN(&opts, "sort", &sort);
  BSON_APPEND_INT32(&sort, "at", -1);
  bson_append_document_end(&opts, &sort);
  BSON_APPEND_INT64(&opts, "limit", 1);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(cP->entitiesP, &filter, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  bool             ok      = true;
  bson_oid_t       oid;
  bool             found   = false;

  if (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t iter;

    if (bson_iter_init_find(&iter, docP, "_id") && BSON_ITER_HOLDS_OID(&iter))
    {
      bson_oid_copy(bson_iter_oid(&iter), &oid);
      found = true;
    }
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: the last event of '%s': %s", entityId, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);
  bson_destroy(&filter);

  if ((ok == true) && (found == true))
  {
    bson_t update;
    bson_t addToSet;

    bson_init(&filter);
    BSON_APPEND_OID(&filter, "_id", &oid);

    bson_init(&update);
    BSON_APPEND_DOCUMENT_BEGIN(&update, "$addToSet", &addToSet);
    BSON_APPEND_DOCUMENT(&addToSet, "types", &each);
    bson_append_document_end(&update, &addToSet);

    if (mongoc_collection_update_one(cP->entitiesP, &filter, &update, NULL, NULL, &error) == false)
    {
      COR_E("mongoc TRoE: the types of '%s': %s", entityId, error.message);
      ok = false;
    }

    bson_destroy(&update);
    bson_destroy(&filter);
  }

  bson_destroy(&each);
  return ok;
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalCreate - § 11.2.2 Create or Update Temporal Evolution of an Entity
//
// An entity with a history already is updated: its instances appended, no new creation event
// (TROE_UPDATED - 204 rather than 201, TS 104-176 § 8.2.3.2).
//
int troeMongocEntityTemporalCreate(Tenant* tenantP, CorNode* rootP)
{
  if ((rootP == NULL) || (rootP->type != CorObject))
    return TROE_ERR;

  CorNode* idP   = corTreeLookup(rootP, "id");
  CorNode* typeP = corTreeLookup(rootP, "type");

  if ((idP == NULL) || (idP->type != CorString) || (idP->value.s[0] == 0))
    return TROE_ERR;
  if (typeP == NULL)                                                            // § 5.2.6.4.2 - one type name or an array of them
    return TROE_ERR;
  if ((typeP->type == CorArray) && (typeP->value.head == NULL))
    return TROE_ERR;
  if ((typeP->type != CorArray) && ((typeP->type != CorString) || (typeP->value.s[0] == 0)))
    return TROE_ERR;

  const char*    entityId = idP->value.s;
  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool err     = false;
  bool existed = entityHasEvents(&conn, entityId, &err);

  if (err == true)
  {
    troeMongocConnRelease(&conn);
    return TROE_ERR;
  }

  if ((existed == true) && (typesMerge(&conn, entityId, typeP) == false))
  {
    troeMongocConnRelease(&conn);
    return TROE_ERR;
  }

  TroeMongocDocs docs;
  memset(&docs, 0, sizeof(docs));
  docs.tObserved = conn.tObserved;

  if (existed == false)
    troeMongocDocsEntityAdd(&docs, entityId, typeP, NULL, (int64_t) corRest.requestStartTime, "created");

  bodyInstancesAdd(&docs, entityId, rootP);

  int rc = troeMongocDocsWrite(&conn, &docs);

  troeMongocConnRelease(&conn);

  if (rc != TROE_OK)
    return rc;

  return (existed == true) ? TROE_UPDATED : TROE_OK;
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalAttrsAdd - § 11.2.3 Add Attributes to Temporal Evolution of an Entity
//
// The entity must have a history (TROE_NOT_FOUND); only instances are written, and the fragment's types.
//
int troeMongocEntityTemporalAttrsAdd(Tenant* tenantP, const char* entityId, CorNode* rootP)
{
  if ((entityId == NULL) || (rootP == NULL) || (rootP->type != CorObject))
    return TROE_ERR;

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool err = false;
  int  rc  = TROE_OK;

  if (entityHasEvents(&conn, entityId, &err) == false)
    rc = (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  else if (typesMerge(&conn, entityId, corTreeLookup(rootP, "type")) == false)
    rc = TROE_ERR;
  else
  {
    TroeMongocDocs docs;

    memset(&docs, 0, sizeof(docs));
    docs.tObserved = conn.tObserved;
    bodyInstancesAdd(&docs, entityId, rootP);
    rc = troeMongocDocsWrite(&conn, &docs);
  }

  troeMongocConnRelease(&conn);
  return rc;
}



// -----------------------------------------------------------------------------
//
// extractInstanceFromBody - the single instance of a PATCH /attrs/{attr}/{instance} (§ 11.2.5.3): the body
// itself, or the first instance of its first attribute
//
static CorNode* extractInstanceFromBody(CorNode* bodyP)
{
  if ((bodyP == NULL) || (bodyP->type != CorObject))
    return NULL;

  CorNode* tP = corTreeLookup(bodyP, "type");
  if ((tP != NULL) && (tP->type == CorString))
  {
    const char* t = tP->value.s;
    if ((strcmp(t, "Property") == 0) || (strcmp(t, "Relationship") == 0) || (strcmp(t, "GeoProperty") == 0) ||
        (strcmp(t, "LanguageProperty") == 0) || (strcmp(t, "VocabProperty") == 0) || (strcmp(t, "ListProperty") == 0) ||
        (strcmp(t, "ListRelationship") == 0) || (strcmp(t, "JsonProperty") == 0))
      return bodyP;
  }

  for (CorNode* fP = bodyP->value.head; fP != NULL; fP = fP->next)
  {
    if ((fP->name == NULL) || (fP->name[0] == '@'))
      continue;

    switch (ldTermId(fP))
    {
    case CorTermId:
    case CorTermType:
    case CorTermScope:
    case CorTermCreatedAt:
    case CorTermModifiedAt:
      continue;
    default:
      break;
    }

    if ((fP->type == CorArray) && (fP->value.head != NULL))
      return fP->value.head;
    if (fP->type == CorObject)
      return fP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// instanceFilter - { meta.e, meta.a, i }
//
static void instanceFilter(bson_t* filterP, const char* entityId, const char* attrName, const char* instanceId)
{
  bson_init(filterP);
  BSON_APPEND_UTF8(filterP, "meta.e", entityId);
  BSON_APPEND_UTF8(filterP, "meta.a", attrName);
  BSON_APPEND_UTF8(filterP, "i",      instanceId);
}



// -----------------------------------------------------------------------------
//
// instanceLocate - the filter of the instance (bson_init'ed here); false when it is not there (*errP: or the
// database failed)
//
// An id troeMongocInstanceIdNew made carries the instance's t: the filter bounds t to it, and the index finds
// the instance in its one bucket. Without it - an imported id, one of a history written before, an instance
// whose t a modify changed (its observedAt in layout 2, its modifiedAt in layout 1) - the whole series is read.
//
static bool instanceLocate(mongoc_collection_t* collP, bson_t* filterP, const char* entityId, const char* attrName, const char* instanceId, bool* errP)
{
  int64_t tMs = troeMongocInstanceIdTime(instanceId);

  if (tMs > 0)
  {
    instanceFilter(filterP, entityId, attrName, instanceId);
    troeMongocTimeRangeAppend(filterP, tMs * 1000000, tMs * 1000000);

    if (exists(collP, filterP, errP) == true)
      return true;

    bson_destroy(filterP);

    if (*errP == true)
    {
      bson_init(filterP);
      return false;
    }
  }

  instanceFilter(filterP, entityId, attrName, instanceId);
  return exists(collP, filterP, errP);
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalInstanceModify - § 11.2.5 Modify Attribute instance
//
// The instance's value replaced by the body's "value" (none: no value), its observedAt by the body's when
// it has one, its modifiedAt the request's time (§ 11.2.5.4); its instanceId, createdAt, kind, datasetId
// and sub-attributes kept.
//
int troeMongocEntityTemporalInstanceModify(Tenant* tenantP, const char* entityId, const char* attrName, const char* instanceId, CorNode* rootP)
{
  if ((entityId == NULL) || (attrName == NULL) || (instanceId == NULL) || (rootP == NULL))
    return TROE_ERR;

  CorNode* instP = extractInstanceFromBody(rootP);

  if (instP == NULL)
    return TROE_ERR;                                   // the caller says 400

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool   err = false;
  int    rc  = TROE_OK;
  bson_t filter;

  if (entityHasEvents(&conn, entityId, &err) == false)
  {
    troeMongocConnRelease(&conn);
    return (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  }

  if (instanceLocate(conn.attrsP, &filter, entityId, attrName, instanceId, &err) == false)
  {
    bson_destroy(&filter);
    troeMongocConnRelease(&conn);
    return (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  }

  //
  // The instance as it is - found through the filter instanceLocate made
  //
  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_INT64(&opts, "limit", 1);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(conn.attrsP, &filter, &opts, NULL);
  const bson_t*    docP;
  bson_error_t     error;
  TroeMongocInst   inst;
  bool             found   = false;

  if (mongoc_cursor_next(cursorP, &docP))
    found = troeMongocInstFromDoc(corRest.kallocP, docP, &inst);

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: instance '%s': %s", instanceId, error.message);
    rc = TROE_ERR;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&opts);

  if ((rc == TROE_OK) && (found == false))
    rc = TROE_NOT_FOUND;

  if (rc != TROE_OK)
  {
    bson_destroy(&filter);
    troeMongocConnRelease(&conn);
    return rc;
  }

  int64_t  oldModifiedAtNs = inst.modifiedAtNs;
  int64_t  oldTimeNs       = troeMongocTime(&inst, conn.tObserved);
  CorNode* valueP          = corTreeLookup(instP, "value");
  CorNode* observedAtP     = corTreeLookup(instP, "observedAt");

  inst.valueP       = ((valueP != NULL) && (valueP->type != CorNull)) ? valueP : NULL;
  inst.modifiedAtNs = (int64_t) corRest.requestStartTime;

  if ((observedAtP != NULL) && (observedAtP->type == CorString))
  {
    int64_t ns = ldIsoToNanoseconds(observedAtP->value.s);
    if (ns > 0)
      inst.observedAtNs = ns;
  }
  else if ((observedAtP != NULL) && (observedAtP->type == CorInt))
    inst.observedAtNs = observedAtP->value.i;

  //
  // The new one written, then the old one deleted - by its old modifiedAt too, so never the new one
  //
  TroeMongocDocs docs;

  memset(&docs, 0, sizeof(docs));
  docs.tObserved = conn.tObserved;
  troeMongocDocsAttrAdd(&docs, &inst);

  rc = troeMongocDocsWrite(&conn, &docs);

  if (rc == TROE_OK)
  {
    bson_destroy(&filter);
    instanceFilter(&filter, entityId, attrName, instanceId);
    BSON_APPEND_INT64(&filter, "m", oldModifiedAtNs);
    troeMongocTimeRangeAppend(&filter, oldTimeNs, oldTimeNs);

    if (deleteMany(conn.attrsP, &filter) == false)
    {
      COR_E("mongoc TRoE: instance '%s' modified - its old version is still there too", instanceId);
      rc = TROE_ERR;
    }
  }

  bson_destroy(&filter);
  troeMongocConnRelease(&conn);
  return rc;
}



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalInstanceDelete - § 11.2.6 Delete Attribute instance
//
int troeMongocEntityTemporalInstanceDelete(Tenant* tenantP, const char* entityId, const char* attrName, const char* instanceId)
{
  if ((entityId == NULL) || (attrName == NULL) || (instanceId == NULL))
    return TROE_ERR;

  TroeMongocConn conn;

  if (troeMongocConnGet(tenantP, &conn) == false)
    return TROE_ERR;

  bool   err = false;
  int    rc  = TROE_OK;
  bson_t filter;

  bson_init(&filter);

  if (entityHasEvents(&conn, entityId, &err) == false)
    rc = (err == true) ? TROE_ERR : TROE_NOT_FOUND;
  else
  {
    bson_destroy(&filter);

    if (instanceLocate(conn.attrsP, &filter, entityId, attrName, instanceId, &err) == false)
      rc = (err == true) ? TROE_ERR : TROE_NOT_FOUND;
    else if (deleteMany(conn.attrsP, &filter) == false)
      rc = TROE_ERR;
  }

  bson_destroy(&filter);
  troeMongocConnRelease(&conn);
  return rc;
}

