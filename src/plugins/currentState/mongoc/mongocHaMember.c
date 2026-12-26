//
// FILE            mongocHaMember.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The members of an HA group (--high-availability peers) - reserved global DB (mongocGlobalDb), collection
// "haMembers", one document per broker:
//     {
//       "_id":        "<the broker's --csourceAlias>",
//       "url":        "cor://<host>:<corPort>",
//       "bootId":     <int64, drawn at every start>,
//       "leaseUntil": <date - the entry counts until then>
//     }
// A TTL index on leaseUntil has MongoDB remove the entry of a broker that stopped renewing it (it died) - within
// about a minute, MongoDB's TTL pass; the list filters on leaseUntil itself, so an expired entry is never listed.
//

#include <stdbool.h>                                   // bool
#include <stdint.h>                                    // uint64_t, int64_t
#include <string.h>                                    // strcmp
#include <sys/time.h>                                  // gettimeofday

#include <mongoc/mongoc.h>                             // mongoc_*
#include "corAlloc/corAlloc.h"                         // corAlloc
#include "corAlloc/corAllocStrdup.h"                   // corAllocStrdup
#include "corLog/corLog.h"                             // COR_E

#include "db/DbDriver.h"                               // DbHaMember, DB_OK, DB_ERR

#include "currentState/mongoc/mongocGlobals.h"         // mongocGlobalDb
#include "currentState/mongoc/mongocHaMember.h"        // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



// -----------------------------------------------------------------------------
//
// Shared from mongocInit.c
//
extern mongoc_client_pool_t* poolP;



// -----------------------------------------------------------------------------
//
// ttlIndexed - the TTL index is made by the first put of this process (createIndexes of an existing index is a no-op)
//
static bool ttlIndexed = false;



// -----------------------------------------------------------------------------
//
// ttlIndexEnsure -
//
static void ttlIndexEnsure(mongoc_collection_t* collP)
{
  if (ttlIndexed == true)
    return;

  bson_t keys;
  bson_init(&keys);
  BSON_APPEND_INT32(&keys, "leaseUntil", 1);

  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_INT32(&opts, "expireAfterSeconds", 0);

  bson_error_t          error;
  mongoc_index_model_t* indexP = mongoc_index_model_new(&keys, &opts);
  bool                  ok     = mongoc_collection_create_indexes_with_opts(collP, &indexP, 1, NULL, NULL, &error);

  if (ok == false)
    COR_W("mongoc: the TTL index of the HA members could not be made (%s) - a dead broker's entry is then only ignored, not removed",
          error.message);

  ttlIndexed = true;

  mongoc_index_model_destroy(indexP);
  bson_destroy(&opts);
  bson_destroy(&keys);
}



// -----------------------------------------------------------------------------
//
// mongocHaMemberPut - upsert by _id (the alias)
//
int mongocHaMemberPut(const char* alias, const char* url, uint64_t bootId, int64_t leaseUntilMs)
{
  if ((alias == NULL) || (url == NULL) || (poolP == NULL))
    return DB_ERR;

  mongoc_client_t*     clientP = mongocClientPop(poolP);
  mongoc_collection_t* collP   = mongoc_client_get_collection(clientP, mongocGlobalDb, "haMembers");

  ttlIndexEnsure(collP);

  bson_t filter;
  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "_id", alias);

  bson_t doc;
  bson_init(&doc);

  bson_t setDoc;
  BSON_APPEND_DOCUMENT_BEGIN(&doc, "$set", &setDoc);
  BSON_APPEND_UTF8(&setDoc, "url", url);
  BSON_APPEND_INT64(&setDoc, "bootId", (int64_t) bootId);
  BSON_APPEND_DATE_TIME(&setDoc, "leaseUntil", leaseUntilMs);
  bson_append_document_end(&doc, &setDoc);

  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "upsert", true);

  bson_error_t error;
  bool         ok = mongoc_collection_update_one(collP, &filter, &doc, &opts, NULL, &error);

  if (ok == false)
    COR_E("mongoc: the HA member '%s' could not be stored: %s", alias, error.message);

  bson_destroy(&opts);
  bson_destroy(&doc);
  bson_destroy(&filter);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return (ok == true)? DB_OK : DB_ERR;
}



// -----------------------------------------------------------------------------
//
// mongocHaMemberList - the members whose lease has not run out; the array is allocated in allocP
//
int mongocHaMemberList(CorAlloc* allocP, DbHaMember** membersPP, int* countP)
{
  *membersPP = NULL;
  *countP    = 0;

  if (poolP == NULL)
    return DB_ERR;

  struct timeval now;
  gettimeofday(&now, NULL);
  int64_t nowMs = (int64_t) now.tv_sec * 1000 + now.tv_usec / 1000;

  mongoc_client_t*     clientP = mongocClientPop(poolP);
  mongoc_collection_t* collP   = mongoc_client_get_collection(clientP, mongocGlobalDb, "haMembers");

  bson_t filter;
  bson_t gtDoc;
  bson_init(&filter);
  BSON_APPEND_DOCUMENT_BEGIN(&filter, "leaseUntil", &gtDoc);
  BSON_APPEND_DATE_TIME(&gtDoc, "$gt", nowMs);
  bson_append_document_end(&filter, &gtDoc);

  //
  // Counted first, then read into an array of that size - a group is a handful of brokers
  //
  bson_error_t error;
  int64_t      count = mongoc_collection_count_documents(collP, &filter, NULL, NULL, NULL, &error);
  int          result = DB_OK;

  if (count < 0)
  {
    COR_E("mongoc: the HA members could not be counted: %s", error.message);
    result = DB_ERR;
  }
  else if (count > 0)
  {
    DbHaMember*      memberV = (DbHaMember*) corAlloc(allocP, (int) count * sizeof(DbHaMember));
    mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, NULL, NULL);
    const bson_t*    docP    = NULL;
    int              ix      = 0;

    while ((ix < count) && (mongoc_cursor_next(cursorP, &docP) == true))
    {
      DbHaMember* mP = &memberV[ix];
      bson_iter_t it;

      memset(mP, 0, sizeof(DbHaMember));

      if (bson_iter_init(&it, docP) == false)
        continue;

      while (bson_iter_next(&it) == true)
      {
        const char* key = bson_iter_key(&it);

        if      ((strcmp(key, "_id")        == 0) && BSON_ITER_HOLDS_UTF8(&it))      mP->alias        = corAllocStrdup(allocP, bson_iter_utf8(&it, NULL));
        else if ((strcmp(key, "url")        == 0) && BSON_ITER_HOLDS_UTF8(&it))      mP->url          = corAllocStrdup(allocP, bson_iter_utf8(&it, NULL));
        else if ((strcmp(key, "bootId")     == 0) && BSON_ITER_HOLDS_INT64(&it))     mP->bootId       = (uint64_t) bson_iter_int64(&it);
        else if ((strcmp(key, "leaseUntil") == 0) && BSON_ITER_HOLDS_DATE_TIME(&it)) mP->leaseUntilMs = bson_iter_date_time(&it);
      }

      if ((mP->alias != NULL) && (mP->url != NULL))
        ++ix;
    }

    if (mongoc_cursor_error(cursorP, &error) == true)
    {
      COR_E("mongoc: the HA members could not be read: %s", error.message);
      result = DB_ERR;
    }

    mongoc_cursor_destroy(cursorP);

    *membersPP = memberV;
    *countP    = ix;
  }

  bson_destroy(&filter);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return result;
}



// -----------------------------------------------------------------------------
//
// mongocHaMemberDelete - a broker leaving the group (a graceful stop)
//
int mongocHaMemberDelete(const char* alias)
{
  if ((alias == NULL) || (poolP == NULL))
    return DB_ERR;

  mongoc_client_t*     clientP = mongocClientPop(poolP);
  mongoc_collection_t* collP   = mongoc_client_get_collection(clientP, mongocGlobalDb, "haMembers");

  bson_t filter;
  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "_id", alias);

  bson_error_t error;
  bool         ok = mongoc_collection_delete_one(collP, &filter, NULL, NULL, &error);

  if (ok == false)
    COR_E("mongoc: the HA member '%s' could not be removed: %s", alias, error.message);

  bson_destroy(&filter);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return (ok == true)? DB_OK : DB_ERR;
}
