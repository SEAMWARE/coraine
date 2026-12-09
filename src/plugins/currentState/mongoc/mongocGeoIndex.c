//
// FILE            mongocGeoIndex.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Geo-index management for MongoDB:
//   - At startup, an aggregation pipeline discovers all (attrName, datasetKey) pairs
//     that are GeoProperty in the existing entities, and creates 2dsphere indexes.
//   - On entity creation, the entity tree is scanned and new indexes are created
//     for any GeoProperty instances not yet indexed.
//
// This avoids hardcoding any specific attribute names (like "location") - the indexes
// are driven entirely by the data.
//
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // calloc, free
#include <pthread.h>                                 // pthread_mutex_t
#include <string.h>                                  // strcmp, strdup

#include <mongoc/mongoc.h>                           // mongoc_collection_t, ...

#include "corLog/corLog.h"                               // COR_I, COR_E, COR_V
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_SCOPE, LD_VOCAB_CREATED_AT, LD_VOCAB_MODIFIED_AT
#include "corNgsild/ldTypes.h"                        // ldAttrTypeFromString, LdAttrGeoProperty
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsNotAttributeName

#include "db/Tenant.h"                                             // Tenant
#include "currentState/mongoc/mongocDotEscape.h"                   // mongocEscapeDotsInKey
#include "currentState/mongoc/mongocGeoIndex.h"                    // Own interface



// -----------------------------------------------------------------------------
//
// Per-tenant geo index cache - stored in tenantP->pluginData
//
// Each (attrName, datasetKey) combination has a unique field path:
//   "<escapedAttr>.<escapedDatasetKey>.value"
//
#define GEO_INDEX_CACHE_MAX  512

typedef struct MongocGeoCache
{
  pthread_mutex_t  mutex;                          // every request thread reads and adds
  char*            fieldPaths[GEO_INDEX_CACHE_MAX];
  int              count;
} MongocGeoCache;


//
// The cache is read by every geoquery and added to by every write that brings a new GeoProperty,
// concurrently. It had no lock: two adds could lose an entry - and a lost entry reads as "no
// entity has this GeoProperty", so the geoquery answers EMPTY - and a reader could see count
// moved before the pointer was stored, and strcmp a NULL. Its lazy creation had the same race
// as corDbStoreOf: two first requests each made one, and one was lost. It is freed only with its
// tenant (mongocGeoIndexCacheRelease), when no request can reach it, so a mutex is all it needs.
//
static MongocGeoCache* geoCacheGet(Tenant* tenantP)
{
  MongocGeoCache* cacheP = (MongocGeoCache*) __atomic_load_n(&tenantP->pluginData, __ATOMIC_ACQUIRE);

  if (cacheP != NULL)
    return cacheP;

  cacheP = (MongocGeoCache*) calloc(1, sizeof(MongocGeoCache));
  if (cacheP == NULL)
    return NULL;

  pthread_mutex_init(&cacheP->mutex, NULL);

  void* expected = NULL;

  if (__atomic_compare_exchange_n(&tenantP->pluginData, &expected, cacheP, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) == false)
  {
    pthread_mutex_destroy(&cacheP->mutex);
    free(cacheP);
    return (MongocGeoCache*) expected;        // somebody else's got there first
  }

  return cacheP;
}


static bool geoIndexCacheLookup(Tenant* tenantP, const char* fieldPath)
{
  MongocGeoCache* cacheP = geoCacheGet(tenantP);
  bool            found  = false;

  if (cacheP == NULL)
    return false;

  pthread_mutex_lock(&cacheP->mutex);
  for (int i = 0; i < cacheP->count; i++)
  {
    if (strcmp(cacheP->fieldPaths[i], fieldPath) == 0)
    {
      found = true;
      break;
    }
  }
  pthread_mutex_unlock(&cacheP->mutex);

  return found;
}

static void geoIndexCacheAdd(Tenant* tenantP, const char* fieldPath)
{
  MongocGeoCache* cacheP = geoCacheGet(tenantP);

  if (cacheP == NULL)
    return;

  pthread_mutex_lock(&cacheP->mutex);
  if (cacheP->count < GEO_INDEX_CACHE_MAX)
  {
    char* copyP = strdup(fieldPath);

    if (copyP != NULL)
      cacheP->fieldPaths[cacheP->count++] = copyP;
  }
  else
    COR_E("mongoc: geo index cache full (%d entries) for db '%s', cannot track '%s'", GEO_INDEX_CACHE_MAX, tenantP->dbName, fieldPath);
  pthread_mutex_unlock(&cacheP->mutex);
}



// -----------------------------------------------------------------------------
//
// mongocGeoIndexCacheRelease - the tenant's cache freed (the broker's tenantRelease: nobody reaches the
// tenant any more)
//
void mongocGeoIndexCacheRelease(Tenant* tenantP)
{
  MongocGeoCache* cacheP = (MongocGeoCache*) __atomic_exchange_n(&tenantP->pluginData, NULL, __ATOMIC_ACQ_REL);

  if (cacheP == NULL)
    return;

  for (int ix = 0; ix < cacheP->count; ix++)
    free(cacheP->fieldPaths[ix]);

  pthread_mutex_destroy(&cacheP->mutex);
  free(cacheP);
}



// -----------------------------------------------------------------------------
//
// mongocGeoIndexExists - is there a 2dsphere index for this GeoProperty?
//
// The indexes are driven entirely by the data (see the file header), so "no index" means
// no Entity in this database has ever had that GeoProperty - and an Entity that does not
// have it cannot match a geoquery on it.
//
bool mongocGeoIndexExists(Tenant* tenantP, const char* geoproperty)
{
  char fieldPath[1024];

  snprintf(fieldPath, sizeof(fieldPath), "%s.@none.value", mongocEscapeDotsInKey(geoproperty));

  return geoIndexCacheLookup(tenantP, fieldPath);
}



#if COR_FEATURE_GEOPROPERTY_ANY
// -----------------------------------------------------------------------------
//
// mongocGeoIndexDefaultPaths - see header
//
int mongocGeoIndexDefaultPaths(Tenant* tenantP, const char** pathV, int pathMax)
{
  MongocGeoCache* cacheP = geoCacheGet(tenantP);
  int             n      = 0;

  if (cacheP == NULL)
    return 0;

  pthread_mutex_lock(&cacheP->mutex);
  for (int ix = 0; (ix < cacheP->count) && (n < pathMax); ix++)
  {
    const char* path = cacheP->fieldPaths[ix];
    int         len  = strlen(path);

    if ((len > (int) sizeof(".@none.value") - 1) && (strcmp(&path[len - (sizeof(".@none.value") - 1)], ".@none.value") == 0))
      pathV[n++] = path;
  }
  pthread_mutex_unlock(&cacheP->mutex);

  return n;
}
#endif



// -----------------------------------------------------------------------------
//
// geoIndexCreate - create a 2dsphere index on a specific field path and cache it
//
static bool geoIndexCreate(Tenant* tenantP, mongoc_collection_t* collP, const char* fieldPath)
{
  bson_t geoKeys;
  bson_init(&geoKeys);
  bson_append_utf8(&geoKeys, fieldPath, -1, "2dsphere", 8);

  bson_error_t           error;
  mongoc_index_model_t*  indexP = mongoc_index_model_new(&geoKeys, NULL);
  bool                   ok     = mongoc_collection_create_indexes_with_opts(collP, &indexP, 1, NULL, NULL, &error);

  if (ok)
    COR_I("mongoc: ensured 2dsphere index on '%s' for db '%s'", fieldPath, tenantP->dbName);
  else
    COR_E("mongoc: failed to create 2dsphere index on '%s' for db '%s': %s", fieldPath, tenantP->dbName, error.message);

  mongoc_index_model_destroy(indexP);
  bson_destroy(&geoKeys);

  //
  // Cache ONLY on success. Caching a failed build is what made the reverse
  // conflict silent: the index was absent but the cache claimed it was there, so
  // nothing ever retried and the first georel=near on that attribute answered
  // 500 "unable to find index for $geoNear query" — long after the write that
  // caused it, and with nothing pointing back at it.
  //
  if (ok)
    geoIndexCacheAdd(tenantP, fieldPath);

  return ok;
}



// -----------------------------------------------------------------------------
//
// mongocGeoIndexInit - discover GeoProperty attributes in existing entities via aggregation
//
void mongocGeoIndexInit(Tenant* tenantP, mongoc_collection_t* collP)
{
  //
  // Build pipeline as a JSON string
  //
  const char* pipelineJson =
    "{ \"pipeline\": ["
    "  { \"$project\": { \"_id\": 0, \"attrs\": { \"$objectToArray\": \"$$ROOT\" } } },"
    "  { \"$unwind\": \"$attrs\" },"
    "  { \"$match\": { \"attrs.v\": { \"$type\": \"object\" } } },"
    "  { \"$project\": { \"attr\": \"$attrs.k\", \"ds\": { \"$objectToArray\": \"$attrs.v\" } } },"
    "  { \"$unwind\": \"$ds\" },"
    "  { \"$match\": { \"ds.v.type\": { \"$in\": [ \"GeoProperty\", \"https://uri.etsi.org/ngsi-ld/GeoProperty\" ] } } },"
    "  { \"$group\": { \"_id\": { \"attr\": \"$attr\", \"ds\": \"$ds.k\" } } }"
    "] }";

  bson_error_t  error;
  bson_t*       pipelineP = bson_new_from_json((const uint8_t*) pipelineJson, -1, &error);

  if (pipelineP == NULL)
  {
    COR_E("mongoc: failed to parse geo index pipeline: %s", error.message);
    return;
  }

  mongoc_cursor_t* cursorP = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);

  //
  // Each result document: { "_id": { "attr": "<expandedAttrName>", "ds": "<datasetKey>" } }
  //
  const bson_t* doc;
  int           indexCount = 0;

  while (mongoc_cursor_next(cursorP, &doc))
  {
    bson_iter_t iter;
    bson_iter_t idIter;

    if (!bson_iter_init_find(&iter, doc, "_id") || !BSON_ITER_HOLDS_DOCUMENT(&iter))
      continue;

    const uint8_t*  idData;
    uint32_t        idLen;
    bson_t          idDoc;

    bson_iter_document(&iter, &idLen, &idData);
    bson_init_static(&idDoc, idData, idLen);

    const char* attrName   = NULL;
    const char* datasetKey = NULL;

    if (bson_iter_init_find(&idIter, &idDoc, "attr") && BSON_ITER_HOLDS_UTF8(&idIter))
      attrName = bson_iter_utf8(&idIter, NULL);

    if (bson_iter_init_find(&idIter, &idDoc, "ds") && BSON_ITER_HOLDS_UTF8(&idIter))
      datasetKey = bson_iter_utf8(&idIter, NULL);

    if (attrName == NULL || datasetKey == NULL)
      continue;

    // Build field path - mongocEscapeDotsInKey uses a thread-local buffer, so copy first result
    char escapedAttrBuf[512];
    snprintf(escapedAttrBuf, sizeof(escapedAttrBuf), "%s", mongocEscapeDotsInKey(attrName));

    const char* escapedDsKey = mongocEscapeDotsInKey(datasetKey);

    char fieldPath[1024];
    snprintf(fieldPath, sizeof(fieldPath), "%s.%s.value", escapedAttrBuf, escapedDsKey);

    if (!geoIndexCacheLookup(tenantP, fieldPath))
    {
      geoIndexCreate(tenantP, collP, fieldPath);
      indexCount++;
    }
  }

  if (mongoc_cursor_error(cursorP, &error))
    COR_E("mongoc: geo index scan cursor error: %s", error.message);

  mongoc_cursor_destroy(cursorP);
  bson_destroy(pipelineP);

  if (indexCount > 0)
    COR_I("mongoc: created %d 2dsphere geo-indexes from existing data", indexCount);
}



// -----------------------------------------------------------------------------
//
// notAnAttribute - Entity members and the mongo document key, none of them Attributes
//
// The NGSI-LD part of the answer comes from ldIsNotAttributeName - one list, shared - and
// "_id" is added on top: that one is mongo's, not NGSI-LD's, and only this layer sees it.
//
static bool notAnAttribute(const char* name)
{
  if (strcmp(name, "_id") == 0)
    return true;

  return ldIsNotAttributeName(name);
}



// -----------------------------------------------------------------------------
//
// isGeoPropertyInstance - check if a dataset instance has type "GeoProperty"
//
static bool isGeoPropertyInstance(CorNode* instP)
{
  if (instP == NULL || instP->type != CorObject)
    return false;

  CorNode* typeP = corTreeLookup(instP, "type");

  if (typeP != NULL && typeP->type == CorString && ldAttrTypeFromString(typeP->value.s) == LdAttrGeoProperty)
    return true;

  return false;
}



// -----------------------------------------------------------------------------
//
// mongocGeoIndexEnsure - scan a newly created entity for GeoProperty attributes
//
// Called after entity insertion. Creates 2dsphere indexes for any (attr, datasetKey)
// combinations not yet in the cache.
//
const char* mongocGeoIndexEnsure(Tenant* tenantP, CorNode* entityP, mongoc_collection_t* collP)
{
  for (CorNode* childP = entityP->value.head; childP != NULL; childP = childP->next)
  {
    if (childP->type != CorObject || childP->name == NULL || notAnAttribute(childP->name))
      continue;

    for (CorNode* instP = childP->value.head; instP != NULL; instP = instP->next)
    {
      if (!isGeoPropertyInstance(instP))
        continue;

      char escapedAttrBuf[512];
      snprintf(escapedAttrBuf, sizeof(escapedAttrBuf), "%s", mongocEscapeDotsInKey(childP->name));

      const char* escapedDsKey = mongocEscapeDotsInKey(instP->name);

      char fieldPath[1024];
      snprintf(fieldPath, sizeof(fieldPath), "%s.%s.value", escapedAttrBuf, escapedDsKey);

      //
      // The cached case is the steady state and costs one string compare: this
      // attribute is already a GeoProperty here, nothing to decide. Only the
      // FIRST appearance of a name as a GeoProperty in a tenant reaches
      // geoIndexCreate — which is exactly what happened before, one step later.
      //
      if (geoIndexCacheLookup(tenantP, fieldPath))
        continue;

      //
      // Building the index is how we learn, at no cost to any other request,
      // that some existing Entity already holds a NON-geo value under this name:
      // mongo cannot extract geo keys from it and refuses to build. The caller
      // runs this before its write, so the Entity is not stored and there is
      // nothing to roll back.
      //
      if (geoIndexCreate(tenantP, collP, fieldPath) == false)
        return childP->name;
    }
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// mongocGeoIndexMixedName - which Attribute of this payload is geo-indexed but
//                           not written as a GeoProperty?
//
// The AFTER-THE-FACT half. Mongo has already refused the write with "Can't (9.0: Could not)
// extract geo keys", which has two quite different causes:
//
//   - a GeoProperty whose geometry S2 will not accept (self-intersecting or
//     degenerate polygon) — the client's geometry is at fault, 400
//   - a perfectly ordinary Property landing on a name that some other Entity
//     already uses as a GeoProperty, so the collection-wide 2dsphere index at
//     that path cannot key it — a type conflict, 409
//
// Only the failing request pays for telling them apart, and it is told apart
// from OUR OWN payload plus the geo-index cache rather than by reading mongo's
// message: an attribute that is geo-indexed here and is not a GeoProperty in
// this payload is the conflict, and its name is what the error should name.
//
// Returns the (long) Attribute name, or NULL when no attribute fits — in which
// case the rejection really was about the geometry.
//
const char* mongocGeoIndexMixedName(Tenant* tenantP, CorNode* entityP)
{
  if (entityP == NULL || entityP->type != CorObject)
    return NULL;

  for (CorNode* childP = entityP->value.head; childP != NULL; childP = childP->next)
  {
    if (childP->type != CorObject || childP->name == NULL || notAnAttribute(childP->name))
      continue;

    for (CorNode* instP = childP->value.head; instP != NULL; instP = instP->next)
    {
      if (instP->type != CorObject || isGeoPropertyInstance(instP))
        continue;

      char escapedAttrBuf[512];
      snprintf(escapedAttrBuf, sizeof(escapedAttrBuf), "%s", mongocEscapeDotsInKey(childP->name));

      const char* escapedDsKey = mongocEscapeDotsInKey(instP->name);

      char fieldPath[1024];
      snprintf(fieldPath, sizeof(fieldPath), "%s.%s.value", escapedAttrBuf, escapedDsKey);

      if (geoIndexCacheLookup(tenantP, fieldPath))
        return childP->name;
    }
  }

  return NULL;
}
