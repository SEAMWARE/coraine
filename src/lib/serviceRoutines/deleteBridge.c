//
// FILE            deleteBridge.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/ex/v1/bridges/{bridgeId} - a Bridge created over the API deleted: its transport instance down
// (bridgeDel), and its stored Channels, DataChannels and AssetChannels - of every tenant - deleted with it. A
// Channel of the configuration file that names it stays, dormant.
//
#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <stdlib.h>                                   // malloc, free
#include <string.h>                                   // strcmp
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corBase/corMemory.h"                         // corMalloc
#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corLog/corLog.h"                            // COR_W, COR_I
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "db/DbDriver.h"                              // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                                // tenant0
#include "bridge/Channel.h"                           // Channel, ChannelStatusDormant
#include "bridge/channelCache.h"                      // channelCacheFirst, channelRetire, channelStatusSet
#include "bridge/bridgeRender.h"                      // channelIdOf
#include "bridge/bridgeInstance.h"                    // BridgeInstance, bridgeInstanceDown, bridgeInstanceRetire
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
#include "bridge/bridgeHttpListen.h"                  // bridgeHttpListenStop
#endif
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/dataChannelCache.h"                  // dataChannelFirst, dataChannelRetire, dataChannelStatusSet
#include "bridge/dataChannelRender.h"                 // dataChannelIdOf
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetChannelCache.h"                 // assetChannelFirst, assetChannelRetire, assetChannelStatusSet
#include "bridge/assetChannelRender.h"                // assetChannelIdOf
#if COR_FEATURE_ASSET_CHANNEL_SERVICES
#include "bridge/assetChannelServices.h"              // assetChannelServicesDrop
#endif
#endif
#include "serviceRoutines/channelCrudCommon.h"        // bridgeStoredOf, channelCrudMutex
#include "serviceRoutines/deleteBridge.h"             // Own interface



// -----------------------------------------------------------------------------
//
// docDrop - a stored channel's document deleted; a failure is said, not fatal - it comes back at the next start,
// dormant, naming a Bridge that is gone
//
static void docDrop(Tenant* tenantP, const char* collection, const char* id)
{
  int r = db.docDelete(tenantP, collection, id);

  if ((r != DB_OK) && (r != DB_NOT_FOUND))
    COR_W("deleting a Bridge: its %s '%s' could not be deleted from the database (%d)", collection, id, r);
}



// -----------------------------------------------------------------------------
//
// channelsDrop - the Bridge's channels: a stored one deleted, one of the configuration file dormant
//
// Each list is walked first and acted on after: a retired one leaves the list under the walk.
//
static void channelsDrop(const char* alias)
{
  char reason[256];

  snprintf(reason, sizeof(reason), "its Bridge '%s' was deleted", alias);

  int n = 0;
  for (Channel* channelP = channelCacheFirst(); channelP != NULL; channelP = channelP->next)
    n += (strcmp(channelP->bridgeName, alias) == 0) ? 1 : 0;

  Channel** channelV = (n > 0) ? (Channel**) corMalloc(n * sizeof(Channel*)) : NULL;
  int       ix       = 0;

  for (Channel* channelP = channelCacheFirst(); (channelP != NULL) && (ix < n) && (channelV != NULL); channelP = channelP->next)
  {
    if (strcmp(channelP->bridgeName, alias) == 0)
      channelV[ix++] = channelP;
  }

  for (int cIx = 0; cIx < ix; cIx++)
  {
    Channel* channelP = channelV[cIx];

    if (channelP->id == NULL)                         // the configuration file's
    {
      channelStatusSet(channelP->bridgeName, channelP->endpoint, ChannelStatusDormant, reason);
      continue;
    }

    docDrop(channelP->tenantP, "channels", channelP->id);
    channelRetire(channelP);
  }

  if (channelV != NULL) free(channelV);

#if COR_FEATURE_DATA_CHANNELS
  n = 0;
  for (DataChannel* dcP = dataChannelFirst(); dcP != NULL; dcP = dcP->next)
    n += (strcmp(dcP->bridgeName, alias) == 0) ? 1 : 0;

  DataChannel** dcV = (n > 0) ? (DataChannel**) corMalloc(n * sizeof(DataChannel*)) : NULL;

  ix = 0;
  for (DataChannel* dcP = dataChannelFirst(); (dcP != NULL) && (ix < n) && (dcV != NULL); dcP = dcP->next)
  {
    if (strcmp(dcP->bridgeName, alias) == 0)
      dcV[ix++] = dcP;
  }

  for (int dIx = 0; dIx < ix; dIx++)
  {
    DataChannel* dcP = dcV[dIx];

    if (dcP->stored == false)
    {
      dataChannelStatusSet(dcP->bridgeName, dcP->endpoint, ChannelStatusDormant, reason);
      continue;
    }

    docDrop(dcP->tenantP, "dataChannels", dataChannelIdOf(dcP));
    dataChannelRetire(dcP);
  }

  if (dcV != NULL) free(dcV);
#endif

#if COR_FEATURE_ASSET_CHANNELS
  n = 0;
  for (AssetChannel* acP = assetChannelFirst(); acP != NULL; acP = acP->next)
    n += (strcmp(acP->bridgeName, alias) == 0) ? 1 : 0;

  AssetChannel** acV = (n > 0) ? (AssetChannel**) corMalloc(n * sizeof(AssetChannel*)) : NULL;

  ix = 0;
  for (AssetChannel* acP = assetChannelFirst(); (acP != NULL) && (ix < n) && (acV != NULL); acP = acP->next)
  {
    if (strcmp(acP->bridgeName, alias) == 0)
      acV[ix++] = acP;
  }

  for (int aIx = 0; aIx < ix; aIx++)
  {
    AssetChannel* acP = acV[aIx];

    if (acP->stored == false)
    {
      assetChannelStatusSet(acP->bridgeName, acP->endpoint, ChannelStatusDormant, reason);
      continue;
    }

    docDrop(acP->tenantP, "assetChannels", assetChannelIdOf(acP));
    assetChannelRetire(acP);

#if COR_FEATURE_ASSET_CHANNEL_SERVICES
    assetChannelServicesDrop(acP);                    // a service whose channel is gone cannot run
#endif
  }

  if (acV != NULL) free(acV);
#endif
}



// -----------------------------------------------------------------------------
//
// deleteBridgeLocked -
//
// The document first - failing, nothing has changed (500). Then the instance down: no sample of it arrives once
// bridgeDel returns, and its channels go with it.
//
static bool deleteBridgeLocked(void)
{
  const char* bridgeId = corRest.in.wildcard[0];

  corNgsild.rawResponse = true;

  BridgeInstance* biP = bridgeStoredOf(bridgeId);

  if (biP == NULL)
    return true;

  if (db.docDelete == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no Bridges");
    return true;
  }

  int r = db.docDelete(&tenant0, "bridges", bridgeId);

  if ((r != DB_OK) && (r != DB_NOT_FOUND))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error deleting Bridge '%s'", bridgeId);
    return true;
  }

#if COR_FEATURE_BRIDGE_HTTP_LISTEN
  bridgeHttpListenStop(biP->alias);                   // no handler of it runs once bridgeDel begins
#endif
  bridgeInstanceDown(biP);
  bridgeInstanceRetire(biP);                          // its name is free from here: the channels below find no Bridge
  channelsDrop(biP->alias);

  COR_I("Bridge '%s' deleted", bridgeId);

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// deleteBridge - under channelCrudMutex
//
bool deleteBridge(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = deleteBridgeLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
