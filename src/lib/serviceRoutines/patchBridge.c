//
// FILE            patchBridge.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PATCH /ngsi-ld/ex/v1/bridges/{bridgeId} - a Bridge's bridgeOptions replaced: its plugin rebuilds the transport
// instance with them (bridgeUpdate), and every channel of the Bridge is handed to it again
//
#include <stddef.h>                                   // NULL
#include <stdlib.h>                                   // free
#include <string.h>                                   // strdup
#include <pthread.h>                                  // pthread_mutex_lock, pthread_mutex_unlock

#include "corBase/corMemory.h"                         // corStrdup
#include "corRest/corRestWait.h"                       // corRestMutexLock
#include "corLog/corLog.h"                            // COR_E
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldContextResolve
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*
#include "corBridge/BridgeDriver.h"                   // BRIDGE_*

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // tenant0
#include "bridge/bridgeInstance.h"                    // BridgeInstance, bridgeInstanceUpdate, bridgeChannelsHandOver
#include "bridge/bridgeApi.h"                         // BridgeSpec, bridgeSpecFrom, bridgeOptionsText, bridgeDocOf
#include "serviceRoutines/channelCrudCommon.h"        // bridgeStoredOf, channelCrudMutex
#include "serviceRoutines/patchBridge.h"              // Own interface



// -----------------------------------------------------------------------------
//
// patchBridgeLocked -
//
// The plugin first (it may refuse the options: 400, its reason, and the Bridge is as it was), then the database
// (failing: the plugin is given the old options back, 500).
//
static bool patchBridgeLocked(void)
{
  const char* bridgeId = corRest.in.wildcard[0];
  BridgeSpec  spec;
  char        why[256];

  corNgsild.rawResponse = true;
  ldContextResolve();

  BridgeInstance* biP = bridgeStoredOf(bridgeId);

  if (biP == NULL)
    return true;

  if (db.docReplace == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported", "the database plugin keeps no Bridges");
    return true;
  }

  if (bridgeSpecFrom(corRest.in.requestTree, corNgsild.contextP, biP, &spec, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Bridge", "%s", why);
    return true;
  }

  if (biP->driverP == NULL)
  {
    ldError(409, LD_ERROR_CONFLICT, "Plugin not loaded", "Bridge '%s': its plugin '%s' is not loaded (--bridges) - nothing to give the options to", bridgeId, biP->plugin);
    return true;
  }

  char* options    = bridgeOptionsText(spec.optionsP);
  char* oldOptions = corStrdup(__atomic_load_n(&biP->options, __ATOMIC_ACQUIRE));

  if ((options == NULL) || (oldOptions == NULL))
  {
    if (options    != NULL) free(options);
    if (oldOptions != NULL) free(oldOptions);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "out of memory");
    return true;
  }

  char errBuf[256];
  int  r = bridgeInstanceUpdate(biP, options, errBuf, sizeof(errBuf));   // options taken over

  if (r != BRIDGE_OK)
  {
    free(oldOptions);                                 // a refused rebuild leaves the instance as it was, its channels too (ABI 17)
    ldError((r == BRIDGE_UNSUPPORTED) ? 422 : 400, (r == BRIDGE_UNSUPPORTED) ? LD_ERROR_OP_NOT_SUPPORTED : LD_ERROR_BAD_REQUEST_DATA,
            "Bridge refused", "bridge plugin '%s' would not take the new bridgeOptions of '%s': %s", biP->plugin, biP->alias, errBuf);
    return true;
  }

  r = db.docReplace(&tenant0, "bridges", bridgeId, bridgeDocOf(bridgeId, biP->plugin, spec.optionsP));

  if (r != DB_OK)
  {
    if (bridgeInstanceUpdate(biP, oldOptions, errBuf, sizeof(errBuf)) != BRIDGE_OK)    // oldOptions taken over
      COR_E("Bridge '%s': the old bridgeOptions back failed too: %s", bridgeId, errBuf);

    bridgeChannelsHandOver(biP->alias);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing Bridge '%s'", bridgeId);
    return true;
  }

  free(oldOptions);
  bridgeChannelsHandOver(biP->alias);                 // rebuilt, it carries none

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// patchBridge - under channelCrudMutex
//
bool patchBridge(void)
{
  corRestMutexLock(&channelCrudMutex);
  bool r = patchBridgeLocked();
  pthread_mutex_unlock(&channelCrudMutex);

  return r;
}
