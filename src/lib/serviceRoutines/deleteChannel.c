//
// FILE            deleteChannel.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/ex/v1/channels/{channelId} - a stored Channel: out of the database, its bridge stops
// carrying it (channelDel), and it is taken out of the cache
//
// The entity attribute it wrote stays: it is the entity's, as any other attribute.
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
#include "bridge/Channel.h"                           // Channel
#include "bridge/channelCache.h"                      // channelRetire
#include "serviceRoutines/channelCrudCommon.h"        // channelStoredOf, channelUncarry, channelCrudMutex
#include "serviceRoutines/deleteChannel.h"            // Own interface



// -----------------------------------------------------------------------------
//
// deleteChannelLocked -
//
static bool deleteChannelLocked(void)
{
  Tenant*     tenantP   = (Tenant*) corNgsild.tenantP;
  const char* channelId = corRest.in.wildcard[0];

  corNgsild.rawResponse = true;

  Channel* channelP = channelStoredOf(tenantP, channelId);

  if (channelP == NULL)
    return true;

  if (db.docDelete == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no Channels");
    return true;
  }

  int r = db.docDelete(tenantP, "channels", channelId);

  if ((r != DB_OK) && (r != DB_NOT_FOUND))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error deleting Channel '%s'", channelId);
    return true;
  }

  channelUncarry(channelP->bridgeName, channelP->endpoint);
  channelRetire(channelP);

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// deleteChannel - under channelCrudMutex
//
bool deleteChannel(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = deleteChannelLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
