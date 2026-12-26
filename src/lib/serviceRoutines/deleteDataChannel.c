//
// FILE            deleteDataChannel.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/ex/v1/dataChannels/{dataChannelId} - a stored DataChannel: out of the database, its bridge
// stops carrying it (channelDel), and it is taken out of the cache
//
// The entities its records made stay: they are the tenant's, as any other entity.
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
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/dataChannelCache.h"                  // dataChannelRetire
#include "serviceRoutines/channelCrudCommon.h"        // dataChannelStoredOf, channelUncarry, channelCrudMutex
#include "serviceRoutines/deleteDataChannel.h"        // Own interface



// -----------------------------------------------------------------------------
//
// deleteDataChannelLocked -
//
static bool deleteDataChannelLocked(void)
{
  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  const char* id      = corRest.in.wildcard[0];

  corNgsild.rawResponse = true;

  DataChannel* dcP = dataChannelStoredOf(tenantP, id);

  if (dcP == NULL)
    return true;

  if (db.docDelete == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no DataChannels");
    return true;
  }

  int r = db.docDelete(tenantP, "dataChannels", id);

  if ((r != DB_OK) && (r != DB_NOT_FOUND))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error deleting DataChannel '%s'", id);
    return true;
  }

  channelUncarry(dcP->bridgeName, dcP->endpoint);
  dataChannelRetire(dcP);

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// deleteDataChannel - under channelCrudMutex
//
bool deleteDataChannel(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = deleteDataChannelLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
