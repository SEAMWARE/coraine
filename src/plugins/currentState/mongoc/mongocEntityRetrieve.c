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
// entityFind - the entity's document as a tree: all of it, or what the projection in optsP leaves (NULL: all)
//
static int entityFind(Tenant* tenantP, const char* entityId, const bson_t* optsP, CorNode** entityPP)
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
  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, optsP, NULL);

  const bson_t* doc;
  int           result;

  if (mongoc_cursor_next(cursorP, &doc))
  {
    *entityPP = mongocEntityBsonToTree(&corRest.kalloc, doc);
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
// mongocEntityAttrRetrieve - the document projected to the entity's own members and one attribute: mongod sends no other
//
int mongocEntityAttrRetrieve(Tenant* tenantP, const char* entityId, const char* attrName, CorNode** entityPP)
{
  static const char* memberV[] = { "type", "scope", "createdAt", "modifiedAt", "expiresAt" };   // "_id" comes along
  bson_t             opts;
  bson_t             projection;
  bool               isMember  = false;

  bson_init(&opts);
  BSON_APPEND_DOCUMENT_BEGIN(&opts, "projection", &projection);

  for (unsigned int i = 0; i < sizeof(memberV) / sizeof(memberV[0]); i++)
  {
    BSON_APPEND_INT32(&projection, memberV[i], 1);

    if (strcmp(attrName, memberV[i]) == 0)
      isMember = true;                               // not an attribute - and a field is named once in a projection
  }

  if ((isMember == false) && (attrName[0] != 0))
    BSON_APPEND_INT32(&projection, mongocEscapeDotsInKey(attrName), 1);

  bson_append_document_end(&opts, &projection);

  int r = entityFind(tenantP, entityId, &opts, entityPP);

  bson_destroy(&opts);
  return r;
}
