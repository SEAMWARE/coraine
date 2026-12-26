//
// FILE            patchChannel.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/ex/v1/channels/{channelId} - change a stored Channel: the members of the body replace the
// Channel's (id and type cannot change)
//
// The new Channel takes the old one's place in one step (channelReplace), its counters going on; its bridge
// stops carrying the old endpoint and is handed the new one. A bridge that refuses the new one: the old one
// is back, carried again, and the answer is 400 with the bridge's reason.
//
#include <stddef.h>                                   // NULL
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldContextResolve
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // Tenant
#include "bridge/Channel.h"                           // Channel
#include "bridge/channelApi.h"                        // ChannelSpec, channelSpecFrom, channelDocOf, channelSpecApply
#include "bridge/channelCache.h"                      // channelReplace, channelRestore
#include "bridge/bridgeInstance.h"                    // bridgeLookup, channelHandOver
#include "bridge/channelPrePopulate.h"                // channelPrePopulate
#include "serviceRoutines/channelCrudCommon.h"        // channelStoredOf, channelClashSay, channelRefusedSay, channelUncarry, channelCrudMutex
#include "serviceRoutines/patchChannel.h"             // Own interface



// -----------------------------------------------------------------------------
//
// carry - hand a Channel to its bridge; BRIDGE_OK, or the bridge's refusal (and its reason, *reasonPP, when it
// gave one inside the call)
//
static int carry(Channel* channelP, const char** reasonPP)
{
  BridgeDriver* driverP = bridgeLookup(channelP->bridgeName);

  *reasonPP = NULL;

  if (driverP == NULL)
    return BRIDGE_OK;

  char* reasonBefore = channelP->statusReason;
  int   r            = channelHandOver(channelP->bridgeName, channelP->endpoint, BridgeChannelTypeChannel, channelP->kind, channelP->direction, channelP->info, "");

  if ((r != BRIDGE_OK) && (channelP->statusReason != reasonBefore))
    *reasonPP = channelP->statusReason;

  return r;
}



// -----------------------------------------------------------------------------
//
// patchChannelLocked -
//
static bool patchChannelLocked(void)
{
  Tenant*     tenantP   = (Tenant*) corNgsild.tenantP;
  const char* channelId = corRest.in.wildcard[0];
  char        why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  Channel* oldP = channelStoredOf(tenantP, channelId);

  if (oldP == NULL)
    return true;

  if ((db.docRetrieve == NULL) || (db.docReplace == NULL))
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no Channels");
    return true;
  }

  CorNode* storedP = NULL;

  if ((db.docRetrieve(tenantP, "channels", channelId, &storedP) != DB_OK) || (storedP == NULL))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "Channel '%s' is not in the database", channelId);
    return true;
  }

  ChannelSpec base;
  ChannelSpec spec;

  if (channelSpecFrom(storedP, NULL, NULL, &base, why, sizeof(why)) == false)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the stored Channel '%s' does not read: %s", channelId, why);
    return true;
  }

  if (channelSpecFrom(corRest.in.requestTree, corNgsild.contextP, &base, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Channel", "%s", why);
    return true;
  }

  if (bridgeLookup(spec.bridgeName) == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such Bridge", "no bridge plugin named '%s' is loaded (--bridges)", spec.bridgeName);
    return true;
  }

  Channel* clashP = NULL;
  Channel* newP   = NULL;
  int      r      = channelReplace(oldP, spec.id, spec.bridgeName, spec.endpoint, spec.kind, spec.direction, spec.retention,
                                   tenantP, spec.entityId, spec.entityType, spec.attrName, &clashP, &newP);

  if (r != CHANNEL_OK)
  {
    channelClashSay(r, &spec, clashP);
    return true;
  }

  if (channelSpecApply(newP, &spec, why, sizeof(why)) == false)
  {
    channelRestore(oldP, newP);
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Channel", "%s", why);
    return true;
  }

  const char* reason = NULL;

  channelUncarry(oldP->bridgeName, oldP->endpoint);
  r = carry(newP, &reason);

  if (r != BRIDGE_OK)
  {
    const char* oldReason = NULL;

    channelRestore(oldP, newP);
    carry(oldP, &oldReason);
    channelRefusedSay(r, spec.bridgeName, spec.endpoint, reason);
    return true;
  }

  if (db.docReplace(tenantP, "channels", channelId, channelDocOf(&spec)) != DB_OK)
  {
    const char* oldReason = NULL;

    channelUncarry(newP->bridgeName, newP->endpoint);
    channelRestore(oldP, newP);
    carry(oldP, &oldReason);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing Channel '%s'", channelId);
    return true;
  }

  channelPrePopulate(tenantP);

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// patchChannel - under channelCrudMutex
//
bool patchChannel(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = patchChannelLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
