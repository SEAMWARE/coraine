//
// FILE            postChannels.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/channels - create a Channel: stored, and carried by its bridge from now on
//
#include <stddef.h>                                   // NULL
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock
#include <stdio.h>                                    // snprintf
#include <string.h>                                   // strlen

#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corRest/CorRestState.h"                     // corRest
#include "corRest/corRestOutHeader.h"                 // corRestOutHeaderAdd
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldContextResolve
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "db/DbDriver.h"                              // db, DB_OK, DB_ALREADY_EXISTS
#include "db/Tenant.h"                                // Tenant
#include "bridge/Channel.h"                           // Channel
#include "bridge/channelApi.h"                        // ChannelSpec, channelSpecFrom, channelDocOf, channelSpecApply
#include "bridge/channelCache.h"                      // channelCreate, channelLookup, channelRetire
#include "bridge/bridgeInstance.h"                    // bridgeLookup, channelHandOver
#include "bridge/channelPrePopulate.h"                // channelPrePopulate
#include "bridge/bridgeRender.h"                      // channelOfTenant, channelIdOf
#include "serviceRoutines/channelCrudCommon.h"        // channelClashSay, channelRefusedSay, channelUncarry, channelCrudMutex
#include "serviceRoutines/postChannels.h"             // Own interface



// -----------------------------------------------------------------------------
//
// postChannelsLocked -
//
// In this order, each step undone when a later one fails: the cache (the clash checks - one endpoint one
// Channel, one attribute one writer), the bridge (it may refuse the endpoint: 400, with its reason), the
// database. The Channel's entity and attribute are created if they are not there (channelPrePopulate).
//
static bool postChannelsLocked(void)
{
  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  ChannelSpec spec;
  char        why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  if (db.docCreate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no Channels");
    return true;
  }

  if (channelSpecFrom(corRest.in.requestTree, corNgsild.contextP, NULL, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Channel", "%s", why);
    return true;
  }

  BridgeDriver* driverP = bridgeLookup(spec.bridgeName);

  if (driverP == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such Bridge", "no bridge plugin named '%s' is loaded (--bridges)", spec.bridgeName);
    return true;
  }

  if (channelOfTenant(tenantP, spec.id) != NULL)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "Channel '%s' already exists", spec.id);
    return true;
  }

  Channel* clashP = NULL;
  int      r      = channelCreate(spec.id, spec.bridgeName, spec.endpoint, spec.kind, spec.direction, spec.retention,
                                  tenantP, spec.entityId, spec.entityType, spec.attrName, &clashP);

  if (r != CHANNEL_OK)
  {
    channelClashSay(r, &spec, clashP);
    return true;
  }

  Channel* channelP = channelLookup(spec.bridgeName, spec.endpoint);

  if (channelSpecApply(channelP, &spec, why, sizeof(why)) == false)
  {
    channelRetire(channelP);
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Channel", "%s", why);
    return true;
  }

  char* reasonBefore = channelP->statusReason;        // a reason the plugin gives inside the call (channelStatusIn) replaces it

  r = channelHandOver(spec.bridgeName, spec.endpoint, BridgeChannelTypeChannel, spec.kind, spec.direction, channelP->info, "");

  if (r != BRIDGE_OK)
  {
    const char* reason = (channelP->statusReason != reasonBefore) ? channelP->statusReason : NULL;

    channelRetire(channelP);
    channelRefusedSay(r, spec.bridgeName, spec.endpoint, reason);
    return true;
  }

  r = db.docCreate(tenantP, "channels", spec.id, channelDocOf(&spec));

  if (r != DB_OK)
  {
    channelUncarry(channelP->bridgeName, channelP->endpoint);
    channelRetire(channelP);

    if (r == DB_ALREADY_EXISTS)
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "Channel '%s' already exists", spec.id);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing Channel '%s'", spec.id);

    return true;
  }

  channelPrePopulate(tenantP);

  int   size     = 24 + strlen(spec.id) + 1;              // "/ngsi-ld/ex/v1/channels/"
  char* location = (char*) corAlloc(&corRest.kalloc, size);

  snprintf(location, size, "/ngsi-ld/ex/v1/channels/%s", spec.id);
  corRestOutHeaderAdd("Location", location);

  corRest.out.httpStatusCode = 201;
  return true;
}



// -----------------------------------------------------------------------------
//
// postChannels - under channelCrudMutex
//
bool postChannels(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = postChannelsLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
