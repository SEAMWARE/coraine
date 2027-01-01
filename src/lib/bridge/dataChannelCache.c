//
// FILE            dataChannelCache.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The DataChannels - see dataChannelCache.h. A list: a deployment has a handful, and a lookup with none
// (every deployment without DataChannels) is one load of a NULL head.
//
#include <stdlib.h>                                   // calloc, free, realloc
#include <string.h>                                   // strcmp, strdup, strncmp, strlen
#include <stdio.h>                                    // snprintf
#include <pthread.h>                                  // pthread_mutex_*

#include "corBase/corMemory.h"                        // corCalloc, corRealloc, corStrdup
#include "corLog/corLog.h"                            // COR_T
#include "corBridge/BridgeDriver.h"                   // BridgeDriver

#include "bridge/channelCache.h"                      // CHANNEL_*, channelLookup
#include "bridge/bridgeInstance.h"                    // bridgeLookup
#include "bridge/recordMap.h"                         // recordMapFree
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/assetChannelCache.h"                 // assetChannelLookup
#endif
#include "bridge/dataChannelCache.h"                  // Own interface
#include "coraineTraceLevels.h"                       // CtBridge



static DataChannel*     dataChannelList = NULL;
static pthread_mutex_t  statusMutex     = PTHREAD_MUTEX_INITIALIZER;   // dataChannelStatusSet's retired reasons
static pthread_mutex_t  listMutex       = PTHREAD_MUTEX_INITIALIZER;   // the writers of the list - a reader takes no lock
#if COR_FEATURE_CHANNEL_CRUD
static DataChannel*     retiredList     = NULL;                        // under listMutex
#endif



// -----------------------------------------------------------------------------
//
// dataChannelLookup -
//
DataChannel* dataChannelLookup(const char* bridgeName, const char* endpoint)
{
  if ((bridgeName == NULL) || (endpoint == NULL))
    return NULL;

  for (DataChannel* dcP = __atomic_load_n(&dataChannelList, __ATOMIC_ACQUIRE); dcP != NULL; dcP = dcP->next)
  {
    if ((strcmp(dcP->endpoint, endpoint) == 0) && (strcmp(dcP->bridgeName, bridgeName) == 0))
      return dcP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// dataChannelLookupById - urn:ngsi-ld:DataChannel:<bridge>:<endpoint>
//
DataChannel* dataChannelLookupById(const char* id, Tenant* tenantP)
{
  static const char prefix[] = "urn:ngsi-ld:DataChannel:";

  if ((id == NULL) || (strncmp(id, prefix, sizeof(prefix) - 1) != 0))
    return NULL;

  const char* rest = &id[sizeof(prefix) - 1];

  for (DataChannel* dcP = __atomic_load_n(&dataChannelList, __ATOMIC_ACQUIRE); dcP != NULL; dcP = dcP->next)
  {
    size_t bridgeLen = strlen(dcP->bridgeName);

    if ((dcP->tenantP == tenantP) && (strncmp(rest, dcP->bridgeName, bridgeLen) == 0) &&
        (rest[bridgeLen] == ':') && (strcmp(&rest[bridgeLen + 1], dcP->endpoint) == 0))
      return dcP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// dataChannelFirst -
//
DataChannel* dataChannelFirst(void)
{
  return __atomic_load_n(&dataChannelList, __ATOMIC_ACQUIRE);
}



#if COR_FEATURE_CHANNEL_WRITE_BACK
static int outCounter = 0;                            // DataChannels with channelDirection both - atomic (a DataChannel's POST, PATCH, DELETE)



// -----------------------------------------------------------------------------
//
// dataChannelDirectionSet -
//
void dataChannelDirectionSet(DataChannel* dcP, BridgeDirection direction)
{
  if ((dcP->direction != BridgeDirectionBoth) && (direction == BridgeDirectionBoth))
    __atomic_add_fetch(&outCounter, 1, __ATOMIC_RELAXED);
  else if ((dcP->direction == BridgeDirectionBoth) && (direction != BridgeDirectionBoth))
    __atomic_sub_fetch(&outCounter, 1, __ATOMIC_RELAXED);

  dcP->direction = direction;
}



// -----------------------------------------------------------------------------
//
// dataChannelOutCount -
//
int dataChannelOutCount(void)
{
  return __atomic_load_n(&outCounter, __ATOMIC_RELAXED);
}
#endif



// -----------------------------------------------------------------------------
//
// statusInit - a new DataChannel's status: available, or - a Bridge that is not loaded - dormant, which says
// so. Such a DataChannel is still added: valid configuration for a transport this broker was not started with
//
static void statusInit(DataChannel* dcP)
{
  if (bridgeLookup(dcP->bridgeName) == NULL)
  {
    char reason[256];

    snprintf(reason, sizeof(reason), "no bridge plugin named '%s' is loaded", dcP->bridgeName);
    dcP->status       = ChannelStatusDormant;
    dcP->statusReason = corStrdup(reason);
  }
  else
    dcP->status = ChannelStatusAvailable;
}



// -----------------------------------------------------------------------------
//
// dataChannelCreate -
//
int dataChannelCreate(const char* bridgeName, const char* endpoint, Tenant* tenantP, RecordMap* mapP, char* info, DataChannel** dcPP)
{
  if (dcPP != NULL)
    *dcPP = NULL;

  if ((bridgeName == NULL) || (endpoint == NULL) || (*endpoint == 0) || (mapP == NULL))
    return CHANNEL_BAD_INPUT;

  if ((strchr(endpoint, '\t') != NULL) || (strchr(bridgeName, '\t') != NULL))   // the Channel key's separator (channelCache.c)
    return CHANNEL_BAD_INPUT;

  pthread_mutex_lock(&listMutex);

  if ((dataChannelLookup(bridgeName, endpoint) != NULL) || (channelLookup(bridgeName, endpoint) != NULL))
  {
    pthread_mutex_unlock(&listMutex);
    return CHANNEL_DUP_ENDPOINT;
  }

#if COR_FEATURE_ASSET_CHANNELS
  if (assetChannelLookup(bridgeName, endpoint) != NULL)
  {
    pthread_mutex_unlock(&listMutex);
    return CHANNEL_DUP_ENDPOINT;
  }
#endif

  DataChannel* dcP = (DataChannel*) corCalloc(1, sizeof(DataChannel));

  if (dcP == NULL)
  {
    pthread_mutex_unlock(&listMutex);
    return CHANNEL_ERR;
  }

  dcP->bridgeName = corStrdup(bridgeName);
  dcP->endpoint   = corStrdup(endpoint);
  dcP->tenantP    = tenantP;

  if ((dcP->bridgeName == NULL) || (dcP->endpoint == NULL))
  {
    pthread_mutex_unlock(&listMutex);

    if (dcP->bridgeName != NULL) free(dcP->bridgeName);
    if (dcP->endpoint   != NULL) free(dcP->endpoint);
    free(dcP);
    return CHANNEL_ERR;
  }

  dcP->mapP = mapP;
  dcP->info = info;

  statusInit(dcP);

  //
  // At the end of the list: GET /dataChannels in the order of the file
  //
  DataChannel** lastPP = &dataChannelList;

  while (*lastPP != NULL)
    lastPP = &(*lastPP)->next;

  __atomic_store_n(lastPP, dcP, __ATOMIC_RELEASE);

  pthread_mutex_unlock(&listMutex);

  if (dcPP != NULL)
    *dcPP = dcP;

  COR_T(CtBridge, "DataChannel '%s' on bridge '%s' (%s)", endpoint, bridgeName,
        (dcP->status == ChannelStatusAvailable) ? "available" : "dormant");

  return CHANNEL_OK;
}



// -----------------------------------------------------------------------------
//
// dataChannelStatusSet -
//
// A GET /dataChannels may be rendering the reason being replaced, so the old one is not freed here: it is
// kept and freed with the DataChannel. A status changes a handful of times, not per record.
//
int dataChannelStatusSet(const char* bridgeName, const char* endpoint, ChannelStatus status, const char* reason)
{
  DataChannel* dcP = dataChannelLookup(bridgeName, endpoint);

  if (dcP == NULL)
    return CHANNEL_ERR;

  char* newReason = (reason != NULL) ? corStrdup(reason) : NULL;

  pthread_mutex_lock(&statusMutex);

  char*  oldReason = dcP->statusReason;
  char** retiredV  = (oldReason != NULL) ? (char**) corRealloc(dcP->retiredReasonV, (dcP->retiredReasons + 1) * sizeof(char*)) : NULL;

  if (retiredV != NULL)
  {
    retiredV[dcP->retiredReasons++] = oldReason;
    dcP->retiredReasonV             = retiredV;
  }

  if ((oldReason == NULL) || (retiredV != NULL))
    __atomic_store_n(&dcP->statusReason, newReason, __ATOMIC_RELEASE);
  else
    free(newReason);                                  // out of memory: the old reason stays rather than be freed under a reader

  __atomic_store_n(&dcP->status, status, __ATOMIC_RELEASE);

  pthread_mutex_unlock(&statusMutex);

  return CHANNEL_OK;
}



#if COR_FEATURE_CHANNEL_CRUD
// -----------------------------------------------------------------------------
//
// prevOf - the link that points at dcP: the list's head or its predecessor's next; NULL when not in the list
//
// Under listMutex.
//
static DataChannel** prevOf(DataChannel* dcP)
{
  for (DataChannel** prevPP = &dataChannelList; *prevPP != NULL; prevPP = &(*prevPP)->next)
  {
    if (*prevPP == dcP)
      return prevPP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// retire - dcP onto the retired list; under listMutex
//
static void retire(DataChannel* dcP)
{
#if COR_FEATURE_CHANNEL_WRITE_BACK
  if (dcP->direction == BridgeDirectionBoth)          // a retired DataChannel writes nothing back; its direction is kept (dataChannelRestore)
    __atomic_sub_fetch(&outCounter, 1, __ATOMIC_RELAXED);
#endif

  dcP->retiredNext = retiredList;
  retiredList      = dcP;
}



// -----------------------------------------------------------------------------
//
// unretire - dcP off the retired list; under listMutex
//
static void unretire(DataChannel* dcP)
{
  for (DataChannel** prevPP = &retiredList; *prevPP != NULL; prevPP = &(*prevPP)->retiredNext)
  {
    if (*prevPP == dcP)
    {
      *prevPP = dcP->retiredNext;
      break;
    }
  }

  dcP->retiredNext = NULL;
}



// -----------------------------------------------------------------------------
//
// dataChannelRetire -
//
// Unlinked with one store: a reader on dcP goes on to its next, which is not touched. dcP itself is kept - a
// bridge thread may be inside a record of it - and freed when the broker stops.
//
void dataChannelRetire(DataChannel* dcP)
{
  pthread_mutex_lock(&listMutex);

  DataChannel** prevPP = prevOf(dcP);

  if (prevPP != NULL)
  {
    __atomic_store_n(prevPP, dcP->next, __ATOMIC_RELEASE);
    retire(dcP);
  }

  pthread_mutex_unlock(&listMutex);
}



// -----------------------------------------------------------------------------
//
// dataChannelReplace -
//
int dataChannelReplace(DataChannel* oldP, RecordMap* mapP, char* info, BridgeDirection direction, DataChannel** newPP)
{
  *newPP = NULL;

  DataChannel* newP = (DataChannel*) corCalloc(1, sizeof(DataChannel));

  if (newP == NULL)
    return CHANNEL_ERR;

  newP->bridgeName = corStrdup(oldP->bridgeName);
  newP->endpoint   = corStrdup(oldP->endpoint);

  if ((newP->bridgeName == NULL) || (newP->endpoint == NULL))
  {
    if (newP->bridgeName != NULL) free(newP->bridgeName);
    if (newP->endpoint   != NULL) free(newP->endpoint);
    free(newP);
    return CHANNEL_ERR;
  }

  newP->tenantP = oldP->tenantP;
  newP->mapP    = mapP;
  newP->info    = info;
  newP->stored  = oldP->stored;

  pthread_mutex_lock(&listMutex);

  DataChannel** prevPP = prevOf(oldP);

  if (prevPP == NULL)                                 // DELETEd meanwhile
  {
    pthread_mutex_unlock(&listMutex);
    free(newP->bridgeName);
    free(newP->endpoint);
    free(newP);
    return CHANNEL_ERR;
  }

  //
  // What crossed is the DataChannel's, not its mapping's: the counters go on. Its status is a new one's - what
  // the bridge says of the new channelInfo is said when it is handed over
  //
  statusInit(newP);

  newP->recordsIn       = __atomic_load_n(&oldP->recordsIn,       __ATOMIC_RELAXED);
  newP->recordsRefused  = __atomic_load_n(&oldP->recordsRefused,  __ATOMIC_RELAXED);
  newP->entitiesWritten = __atomic_load_n(&oldP->entitiesWritten, __ATOMIC_RELAXED);
#if COR_FEATURE_CHANNEL_CHECKS
  newP->payloadsRefused = __atomic_load_n(&oldP->payloadsRefused, __ATOMIC_RELAXED);
#endif
#if COR_FEATURE_CHANNEL_WRITE_BACK
  newP->recordsOut      = __atomic_load_n(&oldP->recordsOut,      __ATOMIC_RELAXED);
  dataChannelDirectionSet(newP, direction);
#else
  (void) direction;
#endif

  newP->next = oldP->next;
  __atomic_store_n(prevPP, newP, __ATOMIC_RELEASE);
  retire(oldP);

  pthread_mutex_unlock(&listMutex);

  *newPP = newP;
  return CHANNEL_OK;
}



// -----------------------------------------------------------------------------
//
// dataChannelRestore -
//
void dataChannelRestore(DataChannel* oldP, DataChannel* newP)
{
  pthread_mutex_lock(&listMutex);

  DataChannel** prevPP = prevOf(newP);

  if (prevPP != NULL)
  {
    unretire(oldP);
#if COR_FEATURE_CHANNEL_WRITE_BACK
    if (oldP->direction == BridgeDirectionBoth)
      __atomic_add_fetch(&outCounter, 1, __ATOMIC_RELAXED);
#endif
    oldP->next = newP->next;
    __atomic_store_n(prevPP, oldP, __ATOMIC_RELEASE);
    retire(newP);
  }

  pthread_mutex_unlock(&listMutex);
}
#endif



// -----------------------------------------------------------------------------
//
// dataChannelFree - one DataChannel and what it owns
//
static void dataChannelFree(DataChannel* dcP)
{
  if (dcP->bridgeName   != NULL) free(dcP->bridgeName);
  if (dcP->endpoint     != NULL) free(dcP->endpoint);
  if (dcP->info         != NULL) free(dcP->info);
  if (dcP->statusReason != NULL) free(dcP->statusReason);

  for (int ix = 0; ix < dcP->retiredReasons; ix++)
    free(dcP->retiredReasonV[ix]);

  if (dcP->retiredReasonV != NULL) free(dcP->retiredReasonV);

  recordMapFree(dcP->mapP);
  free(dcP);
}



// -----------------------------------------------------------------------------
//
// dataChannelsRelease -
//
void dataChannelsRelease(void)
{
  DataChannel* dcP = __atomic_exchange_n(&dataChannelList, NULL, __ATOMIC_ACQ_REL);

  while (dcP != NULL)
  {
    DataChannel* nextP = dcP->next;
    dataChannelFree(dcP);
    dcP = nextP;
  }

#if COR_FEATURE_CHANNEL_CRUD
  pthread_mutex_lock(&listMutex);
  dcP         = retiredList;
  retiredList = NULL;
  pthread_mutex_unlock(&listMutex);

  while (dcP != NULL)
  {
    DataChannel* nextP = dcP->retiredNext;
    dataChannelFree(dcP);
    dcP = nextP;
  }
#endif
}
