//
// FILE            patchDataChannel.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/ex/v1/dataChannels/{dataChannelId} - change a stored DataChannel: the members of the body
// replace the DataChannel's (its id, type, bridgeId and channelTarget cannot change - the id is made of them)
//
// The new DataChannel takes the old one's place in one step (dataChannelReplace), its counters going on; its
// bridge stops carrying the endpoint and is handed it again, with the new channelInfo and direction. A bridge
// that refuses it: the old one is back, carried again, and the answer is 400 with the bridge's reason.
//
#include <stddef.h>                                   // NULL
#include <stdlib.h>                                   // free
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldContextResolve
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // Tenant
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/RecordMap.h"                         // RecordMap
#include "bridge/recordMap.h"                         // recordMapFree
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/bridgeInstance.h"                    // bridgeLookup
#include "bridge/dataChannelCache.h"                  // dataChannelReplace, dataChannelRestore
#include "bridge/dataChannelApi.h"                    // DataChannelSpec, dataChannelSpecFrom, dataChannelSpecMake, dataChannelDocOf
#include "serviceRoutines/channelCrudCommon.h"        // dataChannelStoredOf, dataChannelCarry, channelRefusedSay, channelUncarry, channelCrudMutex
#include "serviceRoutines/patchDataChannel.h"         // Own interface



// -----------------------------------------------------------------------------
//
// patchDataChannelLocked -
//
static bool patchDataChannelLocked(void)
{
  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  const char* id      = corRest.in.wildcard[0];
  char        why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  DataChannel* oldP = dataChannelStoredOf(tenantP, id);

  if (oldP == NULL)
    return true;

  if ((db.docRetrieve == NULL) || (db.docReplace == NULL))
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no DataChannels");
    return true;
  }

  CorNode* storedP = NULL;

  if ((db.docRetrieve(tenantP, "dataChannels", id, &storedP) != DB_OK) || (storedP == NULL))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "DataChannel '%s' is not in the database", id);
    return true;
  }

  DataChannelSpec base;
  DataChannelSpec spec;

  if (dataChannelSpecFrom(storedP, NULL, NULL, &base, why, sizeof(why)) == false)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the stored DataChannel '%s' does not read: %s", id, why);
    return true;
  }

  if (dataChannelSpecFrom(corRest.in.requestTree, corNgsild.contextP, &base, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid DataChannel", "%s", why);
    return true;
  }

  if (bridgeLookup(spec.bridgeName) == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such Bridge", "no bridge plugin named '%s' is loaded (--bridges)", spec.bridgeName);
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

  DataChannel* newP = NULL;

  if (dataChannelReplace(oldP, mapP, info, direction, &newP) != CHANNEL_OK)
  {
    recordMapFree(mapP);
    if (info != NULL) free(info);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the DataChannel could not be replaced");
    return true;
  }

  const char* reason    = NULL;
  const char* oldReason = NULL;

  channelUncarry(oldP->bridgeName, oldP->endpoint);

  int r = dataChannelCarry(newP, &reason);

  if (r != BRIDGE_OK)
  {
    dataChannelRestore(oldP, newP);
    dataChannelCarry(oldP, &oldReason);
    channelRefusedSay(r, spec.bridgeName, spec.endpoint, reason);
    return true;
  }

  if (db.docReplace(tenantP, "dataChannels", id, dataChannelDocOf(&spec)) != DB_OK)
  {
    channelUncarry(newP->bridgeName, newP->endpoint);
    dataChannelRestore(oldP, newP);
    dataChannelCarry(oldP, &oldReason);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing DataChannel '%s'", id);
    return true;
  }

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// patchDataChannel - under channelCrudMutex
//
bool patchDataChannel(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = patchDataChannelLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
