//
// FILE            mongocSnapshotQuery.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Enumerate all snapshots persisted in the tenant's "snapshots"
// collection. Used at boot by tenantSnapshotCacheReload.
//
#include <mongoc/mongoc.h>                           // mongoc_collection_t

#include "corLog/corLog.h"                           // COR_E
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeArray, corTreeChildAdd
#include "corRest/CorRestState.h"                      // corRest

#include "db/DbDriver.h"                             // DB_OK, DB_ERR
#include "currentState/mongoc/mongocBsonToTree.h"    // mongocBsonToTree
#include "currentState/mongoc/mongocInjectType.h"    // mongocInjectTypeAfterId
#include "currentState/mongoc/mongocSnapshotQuery.h" // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop


extern mongoc_client_pool_t* poolP;


int mongocSnapshotQuery(Tenant* tenantP, CorNode** arrayPP)
{
  mongoc_client_t*     clientP = mongocClientPop(poolP);
  mongoc_collection_t* collP   = mongoc_client_get_collection(clientP, tenantP->dbName, "snapshots");

  bson_t filter;
  bson_init(&filter);

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, NULL, NULL);

  CorNode* resultArray = corTreeArray(corRest.kallocP, NULL);

  const bson_t* doc;
  while (mongoc_cursor_next(cursorP, &doc))
  {
    CorNode* snapP = mongocBsonToTree(&corRest.kalloc, doc);
    if (snapP != NULL)
    {
      mongocInjectTypeAfterId(snapP, "Snapshot");
      corTreeChildAdd(resultArray, snapP);
    }
  }

  bson_error_t error;
  int result = DB_OK;

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc: snapshotQuery failed: %s", error.message);
    result = DB_ERR;
  }

  *arrayPP = resultArray;

  bson_destroy(&filter);
  mongoc_cursor_destroy(cursorP);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return result;
}
