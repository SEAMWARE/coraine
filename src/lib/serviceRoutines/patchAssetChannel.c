//
// FILE            patchAssetChannel.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/ex/v1/assetChannels/{assetChannelId} - change a stored AssetChannel: the members of the body
// replace the AssetChannel's (its id, type, bridgeId and channelTarget cannot change - the id is made of them)
//
// Changed in place - its kept model, its counters, its status go on. Its bridge stops carrying the model root
// and is handed it again, with the new channelInfo and direction; a bridge that refuses it: the old ones are
// back, carried again, and the answer is 400 with the bridge's reason. Then stored, and then the new mapping
// taken and the kept model mapped with it, before the answer: its entities written, its Service Registrations
// synced. What only the old mapping made is left alone.
//
#include <stddef.h>                                   // NULL
#include <stdlib.h>                                   // free
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldContextResolve
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*
#include "corBridge/BridgeBroker.h"                   // BRIDGE_OK

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // Tenant
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetMap.h"                          // assetMapFree
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/bridgeInstance.h"                    // bridgeLookup
#include "bridge/assetChannelCache.h"                 // assetChannelInfoSwap, assetChannelInfoRetire, assetChannelDirectionSet
#include "bridge/assetChannelSampleIn.h"              // assetChannelMappingSet
#include "bridge/assetChannelApi.h"                   // AssetChannelSpec, assetChannelSpecFrom, assetChannelSpecMake, assetChannelDocOf
#include "serviceRoutines/channelCrudCommon.h"        // assetChannelStoredOf, assetChannelCarry, channelUncarry, channelRefusedSay, channelCrudMutex
#include "serviceRoutines/patchAssetChannel.h"        // Own interface



// -----------------------------------------------------------------------------
//
// handOverAgain - its bridge stops carrying the AssetChannel and is handed it with this channelInfo and
// direction; the channelInfo it had (the caller's to retire or restore)
//
static char* handOverAgain(AssetChannel* acP, char* info, BridgeDirection direction, int* rP, const char** reasonPP)
{
  channelUncarry(acP->bridgeName, acP->endpoint);

  char* oldInfo = assetChannelInfoSwap(acP, info);

#if COR_FEATURE_CHANNEL_WRITE_BACK
  assetChannelDirectionSet(acP, direction);
#else
  (void) direction;
#endif

  *rP = assetChannelCarry(acP, reasonPP);

  return oldInfo;
}



// -----------------------------------------------------------------------------
//
// patchAssetChannelLocked -
//
static bool patchAssetChannelLocked(void)
{
  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  const char* id      = corRest.in.wildcard[0];
  char        why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  AssetChannel* acP = assetChannelStoredOf(tenantP, id);

  if (acP == NULL)
    return true;

  if ((db.docRetrieve == NULL) || (db.docReplace == NULL))
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no AssetChannels");
    return true;
  }

  CorNode* storedP = NULL;

  if ((db.docRetrieve(tenantP, "assetChannels", id, &storedP) != DB_OK) || (storedP == NULL))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "AssetChannel '%s' is not in the database", id);
    return true;
  }

  AssetChannelSpec base;
  AssetChannelSpec spec;

  if (assetChannelSpecFrom(storedP, NULL, NULL, &base, why, sizeof(why)) == false)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the stored AssetChannel '%s' does not read: %s", id, why);
    return true;
  }

  if (assetChannelSpecFrom(corRest.in.requestTree, corNgsild.contextP, &base, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid AssetChannel", "%s", why);
    return true;
  }

  if (bridgeLookup(spec.bridgeName) == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such Bridge", "no bridge plugin named '%s' is loaded (--bridges)", spec.bridgeName);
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

#if COR_FEATURE_CHANNEL_WRITE_BACK
  BridgeDirection oldDirection = __atomic_load_n(&acP->direction, __ATOMIC_ACQUIRE);
#else
  BridgeDirection oldDirection = BridgeDirectionIn;
#endif
  const char*     reason       = NULL;
  const char*     oldReason    = NULL;
  int             r;
  int             oldR;
  char*           oldInfo      = handOverAgain(acP, info, direction, &r, &reason);

  if (r != BRIDGE_OK)
  {
    assetChannelInfoRetire(handOverAgain(acP, oldInfo, oldDirection, &oldR, &oldReason));   // the new channelInfo: a GET may have it
    assetMapFree(mapP);
    channelRefusedSay(r, spec.bridgeName, spec.endpoint, reason);
    return true;
  }

  if (db.docReplace(tenantP, "assetChannels", id, assetChannelDocOf(&spec)) != DB_OK)
  {
    assetChannelInfoRetire(handOverAgain(acP, oldInfo, oldDirection, &oldR, &oldReason));
    assetMapFree(mapP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing AssetChannel '%s'", id);
    return true;
  }

  assetChannelInfoRetire(oldInfo);
  assetChannelMappingSet(acP, mapP);

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// patchAssetChannel - under channelCrudMutex
//
bool patchAssetChannel(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = patchAssetChannelLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
