//
// FILE            postAssetChannels.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/assetChannels - create an AssetChannel: stored, and carried by its bridge from now on
//
#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <stdlib.h>                                   // free
#include <string.h>                                   // strlen
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corRest/CorRestState.h"                     // corRest
#include "corRest/corRestOutHeader.h"                 // corRestOutHeaderAdd
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldContextResolve
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*
#include "corBridge/BridgeBroker.h"                   // BRIDGE_OK

#include "db/DbDriver.h"                              // db, DB_OK, DB_ALREADY_EXISTS
#include "db/Tenant.h"                                // Tenant
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetMap.h"                          // assetMapFree
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/bridgeInstance.h"                    // bridgeLookup
#include "bridge/assetChannelCache.h"                 // assetChannelCreate, assetChannelLookupById, assetChannelRetire
#include "bridge/assetChannelApi.h"                   // AssetChannelSpec, assetChannelSpecFrom, assetChannelSpecMake, assetChannelDocOf
#include "serviceRoutines/channelCrudCommon.h"        // assetChannelCarry, channelUncarry, channelRefusedSay, channelCrudMutex
#include "serviceRoutines/postAssetChannels.h"        // Own interface



// -----------------------------------------------------------------------------
//
// postAssetChannelsLocked -
//
// In this order, each step undone when a later one fails: the cache (one endpoint, one Channel or DataChannel
// or AssetChannel), the bridge (it may refuse the endpoint: 400, with its reason), the database. The entities
// come with the bridge's first model.
//
static bool postAssetChannelsLocked(void)
{
  Tenant*          tenantP = (Tenant*) corNgsild.tenantP;
  AssetChannelSpec spec;
  char             why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  if (db.docCreate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no AssetChannels");
    return true;
  }

  if (assetChannelSpecFrom(corRest.in.requestTree, corNgsild.contextP, NULL, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid AssetChannel", "%s", why);
    return true;
  }

  if (bridgeLookup(spec.bridgeName) == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such Bridge", "no bridge plugin named '%s' is loaded (--bridges)", spec.bridgeName);
    return true;
  }

  if (assetChannelLookupById(spec.id, tenantP) != NULL)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "AssetChannel '%s' already exists", spec.id);
    return true;
  }

  AssetMap*       mapP;
  BridgeDirection direction;
  char*           info;

  if (assetChannelSpecMake(&spec, &mapP, &direction, &info, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid AssetChannel", "%s", why);
    return true;
  }

  AssetChannel* acP = NULL;
  int           r   = assetChannelCreate(spec.bridgeName, spec.endpoint, tenantP, mapP, info, &acP);

  if (r != CHANNEL_OK)
  {
    assetMapFree(mapP);
    if (info != NULL) free(info);

    if (r == CHANNEL_DUP_ENDPOINT)
      ldError(409, LD_ERROR_CONFLICT, "Endpoint already carried",
              "'%s' on bridge '%s' is carried by a Channel, a DataChannel or an AssetChannel already - one endpoint, one of them",
              spec.endpoint, spec.bridgeName);
    else if (r == CHANNEL_BAD_INPUT)
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid AssetChannel", "'%s' cannot be a channelTarget", spec.endpoint);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the AssetChannel could not be made (%d)", r);

    return true;
  }

  acP->stored = true;
#if COR_FEATURE_CHANNEL_WRITE_BACK
  assetChannelDirectionSet(acP, direction);
#else
  (void) direction;
#endif

  const char* reason = NULL;

  r = assetChannelCarry(acP, &reason);

  if (r != BRIDGE_OK)
  {
    assetChannelRetire(acP);
    channelRefusedSay(r, spec.bridgeName, spec.endpoint, reason);
    return true;
  }

  r = db.docCreate(tenantP, "assetChannels", spec.id, assetChannelDocOf(&spec));

  if (r != DB_OK)
  {
    channelUncarry(acP->bridgeName, acP->endpoint);
    assetChannelRetire(acP);

    if (r == DB_ALREADY_EXISTS)
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "AssetChannel '%s' already exists", spec.id);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing AssetChannel '%s'", spec.id);

    return true;
  }

  int   size     = 29 + strlen(spec.id) + 1;              // "/ngsi-ld/ex/v1/assetChannels/"
  char* location = (char*) corAlloc(&corRest.kalloc, size);

  snprintf(location, size, "/ngsi-ld/ex/v1/assetChannels/%s", spec.id);
  corRestOutHeaderAdd("Location", location);

  corRest.out.httpStatusCode = 201;
  return true;
}



// -----------------------------------------------------------------------------
//
// postAssetChannels - under channelCrudMutex
//
bool postAssetChannels(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = postAssetChannelsLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
