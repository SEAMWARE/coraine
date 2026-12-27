//
// FILE            mongocEntityTypes.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <mongoc/mongoc.h>                           // mongoc_collection_t, mongoc_collection_find_with_opts

#include "corLog/corLog.h"                               // COR_E
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corRest/CorRestState.h"                      // corRest

#include "db/DbDriver.h"                             // DB_OK, DB_NOT_FOUND, DB_ERR
#include "currentState/mongoc/mongocBsonToTree.h"                 // mongocBsonToTree
#include "currentState/mongoc/mongocEntityTypes.h"                // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



// -----------------------------------------------------------------------------
//
// The client pool - mongocInit
//
extern mongoc_client_pool_t*  poolP;



// -----------------------------------------------------------------------------
//
// mongocEntityTypes - the "type" of the document, nothing else of it decoded
//
// No projection: it costs mongod more than the whole document does (mongocEntityRetrieve.c, entityFind).
//
int mongocEntityTypes(Tenant* tenantP, const char* entityId, CorNode** typePP)
{
  mongoc_client_t*      clientP = mongocClientPop(poolP);
  mongoc_collection_t*  collP   = mongoc_client_get_collection(clientP, tenantP->dbName, "entities");
  bson_t                filter;

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "_id", entityId);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, NULL, NULL);
  const bson_t*    doc;
  int              result;

  *typePP = NULL;

  if (mongoc_cursor_next(cursorP, &doc))
  {
    bson_iter_t iter;

    if (bson_iter_init_find(&iter, doc, "type"))
    {
      bson_t typeOnly;

      bson_init(&typeOnly);
      bson_append_iter(&typeOnly, NULL, -1, &iter);

      CorNode* treeP = mongocBsonToTree(&corRest.kalloc, &typeOnly);

      *typePP = (treeP != NULL) ? corTreeLookup(treeP, "type") : NULL;
      bson_destroy(&typeOnly);
    }

    result = DB_OK;
  }
  else
  {
    bson_error_t error;

    if (mongoc_cursor_error(cursorP, &error))
    {
      COR_E("mongoc: entityTypes failed: %s", error.message);
      result = DB_ERR;
    }
    else
      result = DB_NOT_FOUND;
  }

  bson_destroy(&filter);
  mongoc_cursor_destroy(cursorP);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return result;
}
