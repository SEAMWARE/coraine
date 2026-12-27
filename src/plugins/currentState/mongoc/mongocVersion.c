//
// FILE            mongocVersion.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <mongoc/mongoc.h>                             // MONGOC_VERSION_S, mongoc_client_*

#include "corAlloc/CorAlloc.h"                             // CorAlloc
#include "corLog/corLog.h"                                 // COR_E
#include "corTree/corTreeBuilder.h"                        // corTreeObject, corTreeString, corTreeChildAdd

#include "shared/mongocServerVersion.h"                // mongocServerVersionRead, mongocServerVersionLog
#include "currentState/mongoc/mongocVersion.h"         // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



// -----------------------------------------------------------------------------
//
// Shared state - pool from mongocInit.c
//
extern mongoc_client_pool_t* poolP;



// -----------------------------------------------------------------------------
//
// mongocServerVersion - filled by mongocServerVersionGet()
//
static char mongocServerVersion[128] = "unknown";



// -----------------------------------------------------------------------------
//
// MONGOC_PLUGIN_VERSION - version of the mongoc plugin itself
//
#ifndef MONGOC_PLUGIN_VERSION
#define MONGOC_PLUGIN_VERSION "post-0.2.0"
#endif



// -----------------------------------------------------------------------------
//
// mongocServerVersionGet - the MongoDB server's version (buildinfo), and its warning when it has one
//
int mongocServerVersionGet(void)
{
  if (poolP == NULL)
    return -1;

  mongoc_client_t* clientP = mongocClientPop(poolP);
  bson_error_t     error;
  bool             ok      = mongocServerVersionRead(clientP, mongocServerVersion, sizeof(mongocServerVersion), &error);

  mongoc_client_pool_push(poolP, clientP);

  if (ok == false)
  {
    COR_E("mongoc: buildinfo command failed: %s", error.message);
    return -1;
  }

  mongocServerVersionLog("mongoc", mongocServerVersion);
  return 0;
}



// -----------------------------------------------------------------------------
//
// mongocVersionInfo - add version entries to the root object
//
void mongocVersionInfo(CorAlloc* allocP, CorNode* root)
{
  corTreeChildAdd(root, corTreeString(allocP, "mongoc plugin",  MONGOC_PLUGIN_VERSION));
  corTreeChildAdd(root, corTreeString(allocP, "mongoc driver",  MONGOC_VERSION_S));
  corTreeChildAdd(root, corTreeString(allocP, "mongodb server", mongocServerVersion));
}
