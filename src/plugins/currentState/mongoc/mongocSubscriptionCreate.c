//
// FILE            mongocSubscriptionCreate.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <mongoc/mongoc.h>                           // mongoc_collection_t, mongoc_collection_insert_one

#include "corLog/corLog.h"                           // COR_E
#include "corTree/CorNode.h"                         // CorNode

#include "db/DbDriver.h"                             // DB_OK, DB_ALREADY_EXISTS, DB_ERR
#include "currentState/mongoc/mongocTreeToBson.h"    // mongocTreeToBson
#include "currentState/mongoc/mongocInjectType.h"    // mongocStripTypeDecouple, mongocStripTypeRestore
#include "currentState/mongoc/mongocSubscriptionCreate.h"  // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



// -----------------------------------------------------------------------------
//
// Shared state from mongocInit.c
//
extern mongoc_client_pool_t*  poolP;



// -----------------------------------------------------------------------------
//
// mongocSubscriptionCreate -
//
int mongocSubscriptionCreate(Tenant* tenantP, const char* subId, CorNode* subP)
{
  mongoc_client_t*      clientP = mongocClientPop(poolP);
  mongoc_collection_t*  collP   = mongoc_client_get_collection(clientP, tenantP->dbName, "subscriptions");
  bson_t                bson;

  // `type` is the fixed JSON-LD constant "Subscription" — redundant in DB.
  // Strip it around BSON emission, preserving the caller's tree.
  CorNode* typeP    = NULL;
  CorNode* typePrevP = NULL;
  mongocStripTypeDecouple(subP, &typeP, &typePrevP);

  mongocTreeToBson(subP, &bson);

  mongocStripTypeRestore(subP, typeP, typePrevP);

  bson_error_t error;
  bool ok = mongoc_collection_insert_one(collP, &bson, NULL, NULL, &error);

  bson_destroy(&bson);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  if (!ok)
  {
    if (error.code == 11000)
      return DB_ALREADY_EXISTS;

    COR_E("mongoc: subscriptionCreate failed: %s", error.message);
    return DB_ERR;
  }

  return DB_OK;
}
