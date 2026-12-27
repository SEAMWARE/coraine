//
// FILE            deleteAssetChannel.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/ex/v1/assetChannels/{assetChannelId} - a stored AssetChannel: out of the database, its bridge
// no longer carrying the model root, its Service Registrations deleted. The entities its models made stay.
//
#include <stddef.h>                                   // NULL
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "db/DbDriver.h"                              // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                                // Tenant
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetChannelCache.h"                 // assetChannelRetire
#if COR_FEATURE_ASSET_CHANNEL_SERVICES
#include "bridge/assetChannelServices.h"              // assetChannelServicesDrop
#endif
#include "serviceRoutines/channelCrudCommon.h"        // assetChannelStoredOf, channelUncarry, channelCrudMutex
#include "serviceRoutines/deleteAssetChannel.h"       // Own interface



// -----------------------------------------------------------------------------
//
// deleteAssetChannelLocked -
//
static bool deleteAssetChannelLocked(void)
{
  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  const char* id      = corRest.in.wildcard[0];

  corNgsild.rawResponse = true;

  AssetChannel* acP = assetChannelStoredOf(tenantP, id);

  if (acP == NULL)
    return true;

  if (db.docDelete == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no AssetChannels");
    return true;
  }

  int r = db.docDelete(tenantP, "assetChannels", id);

  if ((r != DB_OK) && (r != DB_NOT_FOUND))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error deleting AssetChannel '%s'", id);
    return true;
  }

  channelUncarry(acP->bridgeName, acP->endpoint);
  assetChannelRetire(acP);

#if COR_FEATURE_ASSET_CHANNEL_SERVICES
  assetChannelServicesDrop(acP);                      // a service whose channel is gone cannot run
#endif

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// deleteAssetChannel - under channelCrudMutex
//
bool deleteAssetChannel(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = deleteAssetChannelLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
