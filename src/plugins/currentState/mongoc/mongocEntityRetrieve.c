//
// FILE            mongocEntityRetrieve.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <string.h>                                  // strcmp

#include <mongoc/mongoc.h>                           // mongoc_collection_t, mongoc_collection_find_with_opts

#include "corLog/corLog.h"                               // COR_E
#include "corTree/CorNode.h"                         // CorNode
#include "corRest/CorRestState.h"                      // corRest

#include "db/DbDriver.h"                             // DB_OK, DB_NOT_FOUND, DB_ERR
#include "currentState/mongoc/mongocBsonToTree.h"                 // mongocEntityBsonToTree
#include "currentState/mongoc/mongocDotEscape.h"                  // mongocEscapeDotsInKey
#include "currentState/mongoc/mongocEntityRetrieve.h"             // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



// -----------------------------------------------------------------------------
//
// Shared state from mongocInit.c
//
extern mongoc_client_pool_t*  poolP;



// -----------------------------------------------------------------------------
//
// oneAttrToTree - the entity's own members and one attribute of its document as a tree: the others are not decoded
//
static CorNode* oneAttrToTree(const bson_t* docP, const char* attrName)
{
  static const char* memberV[] = { "_id", "type", "scope", "createdAt", "modifiedAt", "expiresAt" };
  const char*        attrKey   = mongocEscapeDotsInKey(attrName);
  bson_t             partial;
  bson_iter_t        iter;

  bson_init(&partial);
  bson_iter_init(&iter, docP);

  while (bson_iter_next(&iter))
  {
    const char* key  = bson_iter_key(&iter);
    bool        keep = (strcmp(key, attrKey) == 0);

    for (unsigned int i = 0; (keep == false) && (i < sizeof(memberV) / sizeof(memberV[0])); i++)
      keep = (strcmp(key, memberV[i]) == 0);

    if (keep == true)
      bson_append_iter(&partial, NULL, -1, &iter);
  }

  CorNode* treeP = mongocEntityBsonToTree(&corRest.kalloc, &partial);

  bson_destroy(&partial);
  return treeP;
}



// -----------------------------------------------------------------------------
//
// entityFind - the entity's document as a tree: all of it, or with an attrName the entity's own members and that attribute
//
// No projection for the latter: finding by _id, mongod spends two to three times the CPU on a projection that it spends
// on the whole document, with 5 attributes and with 50 (doc/performance.md, "One attribute read alone").
//
static int entityFind(Tenant* tenantP, const char* entityId, const char* attrName, CorNode** entityPP)
{
  mongoc_client_t*      clientP = mongocClientPop(poolP);
  mongoc_collection_t*  collP   = mongoc_client_get_collection(clientP, tenantP->dbName, "entities");

  //
  // Build filter: { "_id": entityId }
  //
  bson_t filter;
  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "_id", entityId);

  //
  // Query
  //
  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, NULL, NULL);

  const bson_t* doc;
  int           result;

  if (mongoc_cursor_next(cursorP, &doc))
  {
    *entityPP = (attrName == NULL) ? mongocEntityBsonToTree(&corRest.kalloc, doc) : oneAttrToTree(doc, attrName);
    result = DB_OK;
  }
  else
  {
    bson_error_t error;

    if (mongoc_cursor_error(cursorP, &error))
    {
      COR_E("mongoc: entityRetrieve failed: %s", error.message);
      result = DB_ERR;
    }
    else
    {
      result = DB_NOT_FOUND;
    }
  }

  bson_destroy(&filter);
  mongoc_cursor_destroy(cursorP);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return result;
}



// -----------------------------------------------------------------------------
//
// mongocEntityRetrieve -
//
int mongocEntityRetrieve(Tenant* tenantP, const char* entityId, CorNode** entityPP)
{
  return entityFind(tenantP, entityId, NULL, entityPP);
}



// -----------------------------------------------------------------------------
//
// mongocEntityAttrRetrieve - the entity's own members and one attribute (DbDriver.entityAttrRetrieve)
//
int mongocEntityAttrRetrieve(Tenant* tenantP, const char* entityId, const char* attrName, CorNode** entityPP)
{
  return entityFind(tenantP, entityId, attrName, entityPP);
}
