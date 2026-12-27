//
// FILE            postDataChannels.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/dataChannels - create a DataChannel: stored, and carried by its bridge from now on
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

#include "db/DbDriver.h"                              // db, DB_OK, DB_ALREADY_EXISTS
#include "db/Tenant.h"                                // Tenant
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/RecordMap.h"                         // RecordMap
#include "bridge/recordMap.h"                         // recordMapFree
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/bridgeInstance.h"                    // bridgeLookup
#include "bridge/dataChannelCache.h"                  // dataChannelCreate, dataChannelLookupById, dataChannelRetire, dataChannelDirectionSet
#include "bridge/dataChannelApi.h"                    // DataChannelSpec, dataChannelSpecFrom, dataChannelSpecMake, dataChannelDocOf
#include "serviceRoutines/channelCrudCommon.h"        // channelRefusedSay, channelUncarry, dataChannelCarry, channelCrudMutex
#include "serviceRoutines/postDataChannels.h"         // Own interface



// -----------------------------------------------------------------------------
//
// postDataChannelsLocked -
//
// In this order, each step undone when a later one fails: the cache (one endpoint, one Channel or DataChannel
// or AssetChannel), the bridge (it may refuse the endpoint: 400, with its reason), the database.
//
static bool postDataChannelsLocked(void)
{
  Tenant*         tenantP = (Tenant*) corNgsild.tenantP;
  DataChannelSpec spec;
  char            why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  if (db.docCreate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no DataChannels");
    return true;
  }

  if (dataChannelSpecFrom(corRest.in.requestTree, corNgsild.contextP, NULL, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid DataChannel", "%s", why);
    return true;
  }

  if (bridgeLookup(spec.bridgeName) == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such Bridge", "no bridge plugin named '%s' is loaded (--bridges)", spec.bridgeName);
    return true;
  }

  if (dataChannelLookupById(spec.id, tenantP) != NULL)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "DataChannel '%s' already exists", spec.id);
    return true;
  }

  RecordMap*      mapP;
  BridgeDirection direction;
  char*           info;

  if (dataChannelSpecMake(&spec, &mapP, &direction, &info, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid DataChannel", "%s", why);
    return true;
  }

  DataChannel* dcP = NULL;
  int          r   = dataChannelCreate(spec.bridgeName, spec.endpoint, tenantP, mapP, info, &dcP);

  if (r != CHANNEL_OK)
  {
    recordMapFree(mapP);
    if (info != NULL) free(info);

    if (r == CHANNEL_DUP_ENDPOINT)
      ldError(409, LD_ERROR_CONFLICT, "Endpoint already carried",
              "'%s' on bridge '%s' is carried by a Channel, a DataChannel or an AssetChannel already - one endpoint, one of them",
              spec.endpoint, spec.bridgeName);
    else if (r == CHANNEL_BAD_INPUT)
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid DataChannel", "'%s' cannot be a channelTarget", spec.endpoint);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the DataChannel could not be made (%d)", r);

    return true;
  }

  dcP->stored = true;
#if COR_FEATURE_CHANNEL_WRITE_BACK
  dataChannelDirectionSet(dcP, direction);
#else
  (void) direction;
#endif

  const char* reason = NULL;

  r = dataChannelCarry(dcP, &reason);

  if (r != BRIDGE_OK)
  {
    dataChannelRetire(dcP);
    channelRefusedSay(r, spec.bridgeName, spec.endpoint, reason);
    return true;
  }

  r = db.docCreate(tenantP, "dataChannels", spec.id, dataChannelDocOf(&spec));

  if (r != DB_OK)
  {
    channelUncarry(dcP->bridgeName, dcP->endpoint);
    dataChannelRetire(dcP);

    if (r == DB_ALREADY_EXISTS)
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "DataChannel '%s' already exists", spec.id);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing DataChannel '%s'", spec.id);

    return true;
  }

  int   size     = 28 + strlen(spec.id) + 1;              // "/ngsi-ld/ex/v1/dataChannels/"
  char* location = (char*) corAlloc(&corRest.kalloc, size);

  snprintf(location, size, "/ngsi-ld/ex/v1/dataChannels/%s", spec.id);
  corRestOutHeaderAdd("Location", location);

  corRest.out.httpStatusCode = 201;
  return true;
}



// -----------------------------------------------------------------------------
//
// postDataChannels - under channelCrudMutex
//
bool postDataChannels(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = postDataChannelsLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
