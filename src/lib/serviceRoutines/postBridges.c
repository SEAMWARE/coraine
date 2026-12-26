//
// FILE            postBridges.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/bridges - create a Bridge: another transport instance of a loaded plugin (bridge ABI 17
// bridgeAdd), stored, and up at every start from now on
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
#include "corBridge/BridgeDriver.h"                   // BridgeDriver, BRIDGE_*

#include "db/DbDriver.h"                              // db, DB_OK, DB_ALREADY_EXISTS
#include "db/Tenant.h"                                // tenant0
#include "bridge/bridgeInstance.h"                    // bridgeLookup, bridgeInstanceLookup, bridgeInstanceCreate, bridgeInstanceUp, ...
#include "bridge/bridgeApi.h"                         // BridgeSpec, bridgeSpecFrom, bridgeOptionsText, bridgeDocOf
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
#include "bridge/bridgeHttpListen.h"                  // bridgeHttpListenStop
#endif
#include "serviceRoutines/channelCrudCommon.h"        // channelCrudMutex
#include "serviceRoutines/postBridges.h"              // Own interface



// -----------------------------------------------------------------------------
//
// postBridgesLocked -
//
// In this order, each step undone when a later one fails: the list (one name, one Bridge), the plugin (it may
// refuse the options: 400, with its reason), the database.
//
static bool postBridgesLocked(void)
{
  BridgeSpec spec;
  char       why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  if (db.docCreate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no Bridges");
    return true;
  }

  if (bridgeSpecFrom(corRest.in.requestTree, corNgsild.contextP, NULL, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Bridge", "%s", why);
    return true;
  }

  BridgeDriver* driverP = bridgeLookup(spec.plugin);

  if ((driverP == NULL) || (bridgeInstanceLookup(spec.plugin) != NULL))   // a plugin's name, not another Bridge's
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "No such plugin", "no bridge plugin named '%s' is loaded (--bridges)", spec.plugin);
    return true;
  }

  if ((driverP->abiVersion < 17) || (driverP->bridgeAdd == NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "One Bridge per plugin",
            "bridge plugin '%s' carries its own Bridge only - it has no bridgeAdd (bridge ABI 17)", spec.plugin);
    return true;
  }

  if (bridgeLookup(spec.alias) != NULL)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "Bridge '%s' already exists", spec.id);
    return true;
  }

  char* options = bridgeOptionsText(spec.optionsP);

  if (options == NULL)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "out of memory");
    return true;
  }

  BridgeInstance* biP = bridgeInstanceCreate(spec.alias, spec.plugin, options);

  if (biP == NULL)
  {
    free(options);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "out of memory");
    return true;
  }

  char errBuf[256];
  int  r = bridgeInstanceUp(biP, errBuf, sizeof(errBuf));

  if (r != BRIDGE_OK)
  {
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
    bridgeHttpListenStop(biP->alias);                 // a port it asked for before it gave up
#endif
    bridgeInstanceRetire(biP);
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bridge refused", "bridge plugin '%s' would not bring '%s' up: %s", spec.plugin, spec.alias, errBuf);
    return true;
  }

  r = db.docCreate(&tenant0, "bridges", spec.id, bridgeDocOf(spec.id, spec.plugin, spec.optionsP));

  if (r != DB_OK)
  {
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
    bridgeHttpListenStop(biP->alias);                 // a port it may have asked for already
#endif
    bridgeInstanceDown(biP);
    bridgeInstanceRetire(biP);

    if (r == DB_ALREADY_EXISTS)
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "Bridge '%s' already exists", spec.id);
    else
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing Bridge '%s'", spec.id);

    return true;
  }

  int   size     = 23 + strlen(spec.id) + 1;              // "/ngsi-ld/ex/v1/bridges/"
  char* location = (char*) corAlloc(&corRest.kalloc, size);

  snprintf(location, size, "/ngsi-ld/ex/v1/bridges/%s", spec.id);
  corRestOutHeaderAdd("Location", location);

  corRest.out.httpStatusCode = 201;
  return true;
}



// -----------------------------------------------------------------------------
//
// postBridges - under channelCrudMutex: a Bridge's channels are made and deleted under it too
//
bool postBridges(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = postBridgesLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
