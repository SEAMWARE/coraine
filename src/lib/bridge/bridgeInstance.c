//
// FILE            bridgeInstance.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <stdint.h>                                   // uint64_t
#include <stdlib.h>                                   // malloc, calloc, free
#include <string.h>                                   // strcmp, strdup
#include <stdio.h>                                    // snprintf
#include <pthread.h>                                  // pthread_rwlock_*, pthread_mutex_*

#include "corBase/corMemory.h"                        // corMalloc, corCalloc, corStrdup
#include "corLog/corLog.h"                            // COR_W, COR_I

#include "corBridge/BridgeDriver.h"                   // BridgeDriver, bridges, bridgeCount, BRIDGE_*

#include "bridge/Channel.h"                           // Channel, ChannelStatus*
#include "bridge/channelCache.h"                      // channelCacheFirst, channelStatusSet
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/dataChannelCache.h"                  // dataChannelFirst, dataChannelStatusSet
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetChannelCache.h"                 // assetChannelFirst, assetChannelStatusSet
#endif

#include "bridge/bridgeInstance.h"                    // Own interface



// -----------------------------------------------------------------------------
//
// fileBridge - the --bridges plugin of this alias; NULL
//
static BridgeDriver* fileBridge(const char* bridgeName)
{
  for (int ix = 0; ix < bridgeCount; ix++)
  {
    if ((bridges[ix].alias != NULL) && (strcmp(bridges[ix].alias, bridgeName) == 0))
      return &bridges[ix];
  }

  return NULL;
}



#if COR_FEATURE_BRIDGE_CRUD
// -----------------------------------------------------------------------------
//
// The list - appended to and unlinked from under listMutex with one store each; readers walk it without a lock.
// An unlinked instance goes to the retired list and is freed when the broker stops.
//
static BridgeInstance*  instanceList = NULL;
static BridgeInstance*  retiredList  = NULL;
static pthread_mutex_t  listMutex    = PTHREAD_MUTEX_INITIALIZER;



// -----------------------------------------------------------------------------
//
// RetiredText - a replaced options text or statusReason: a reader may hold it, so it lives till the broker stops
//
typedef struct RetiredText
{
  char*                text;
  struct RetiredText*  next;
} RetiredText;

static RetiredText* retiredTexts = NULL;



// -----------------------------------------------------------------------------
//
// textRetire -
//
static void textRetire(char* text)
{
  if (text == NULL)
    return;

  RetiredText* rtP = (RetiredText*) corMalloc(sizeof(RetiredText));

  if (rtP == NULL)
    return;                                           // leaked rather than freed under a reader

  pthread_mutex_lock(&listMutex);
  rtP->text    = text;
  rtP->next    = retiredTexts;
  retiredTexts = rtP;
  pthread_mutex_unlock(&listMutex);
}



// -----------------------------------------------------------------------------
//
// reasonSet - the instance's statusReason; NULL clears it
//
static void reasonSet(BridgeInstance* biP, const char* reason)
{
  char* newP = (reason != NULL) ? corStrdup(reason) : NULL;
  char* oldP = __atomic_exchange_n(&biP->statusReason, newP, __ATOMIC_ACQ_REL);

  textRetire(oldP);
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceFirst - see bridgeInstance.h
//
BridgeInstance* bridgeInstanceFirst(void)
{
  return __atomic_load_n(&instanceList, __ATOMIC_ACQUIRE);
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceLookup - see bridgeInstance.h
//
BridgeInstance* bridgeInstanceLookup(const char* alias)
{
  for (BridgeInstance* biP = bridgeInstanceFirst(); biP != NULL; biP = biP->next)
  {
    if (strcmp(biP->alias, alias) == 0)
      return biP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceCreate - see bridgeInstance.h
//
BridgeInstance* bridgeInstanceCreate(const char* alias, const char* plugin, char* options)
{
  BridgeInstance* biP = (BridgeInstance*) corCalloc(1, sizeof(BridgeInstance));

  if (biP == NULL)
    return NULL;

  biP->alias   = corStrdup(alias);
  biP->plugin  = corStrdup(plugin);
  biP->options = options;
  biP->driverP = fileBridge(plugin);

  if ((biP->alias == NULL) || (biP->plugin == NULL))
  {
    if (biP->alias  != NULL) free(biP->alias);
    if (biP->plugin != NULL) free(biP->plugin);
    free(biP);
    return NULL;
  }

  pthread_rwlock_init(&biP->callLock, NULL);

  if (biP->driverP == NULL)
  {
    char reason[256];
    snprintf(reason, sizeof(reason), "plugin '%s' not loaded - not named on --bridges", plugin);
    reasonSet(biP, reason);
  }
  else if ((biP->driverP->abiVersion < 17) || (biP->driverP->bridgeAdd == NULL))
  {
    char reason[256];
    snprintf(reason, sizeof(reason), "plugin '%s' carries one Bridge only - it has no bridgeAdd (bridge ABI 17)", plugin);
    reasonSet(biP, reason);
  }
  else
    reasonSet(biP, "not up yet");

  //
  // At the END, so a walk sees the instances in the order they were made - GET /bridges lists them so
  //
  pthread_mutex_lock(&listMutex);

  BridgeInstance** lastPP = &instanceList;

  while (*lastPP != NULL)
    lastPP = &(*lastPP)->next;

  __atomic_store_n(lastPP, biP, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&listMutex);

  return biP;
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceUp - see bridgeInstance.h
//
int bridgeInstanceUp(BridgeInstance* biP, char* errBuf, int errBufLen)
{
  errBuf[0] = 0;

  if ((biP->driverP == NULL) || (biP->driverP->abiVersion < 17) || (biP->driverP->bridgeAdd == NULL))
  {
    snprintf(errBuf, errBufLen, "%s", (biP->statusReason != NULL) ? biP->statusReason : "the plugin has no bridgeAdd");
    return BRIDGE_UNSUPPORTED;
  }

  void* handleP = NULL;
  int   r       = biP->driverP->bridgeAdd(biP->alias, biP->options, &handleP, errBuf, errBufLen);

  if ((r == BRIDGE_OK) && (handleP == NULL))
  {
    snprintf(errBuf, errBufLen, "plugin '%s' answered bridgeAdd with no instance", biP->plugin);
    r = BRIDGE_ERR;
  }

  if (r != BRIDGE_OK)
  {
    if (errBuf[0] == 0)
      snprintf(errBuf, errBufLen, "plugin '%s' would not bring the Bridge up (%d)", biP->plugin, r);

    reasonSet(biP, errBuf);
    return r;
  }

  __atomic_store_n(&biP->handleP, handleP, __ATOMIC_RELEASE);
  reasonSet(biP, NULL);
  COR_I("bridge '%s' up (plugin '%s')", biP->alias, biP->plugin);

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// handleTake - the instance's handle out, once no call is inside it
//
// The handle is stored NULL first - a call from here on finds it so and answers BRIDGE_ERR - and the write lock,
// taken and given back, waits out the calls that found it set (they hold the lock shared while they are inside).
// The plugin's own call (bridgeDel, bridgeUpdate) is made with NO lock held: the instance may be joining a thread
// of its own that is inside an upcall, and that upcall may call into the instance again.
//
static void* handleTake(BridgeInstance* biP)
{
  void* handleP = __atomic_exchange_n(&biP->handleP, NULL, __ATOMIC_ACQ_REL);

  pthread_rwlock_wrlock(&biP->callLock);
  pthread_rwlock_unlock(&biP->callLock);

  return handleP;
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceUpdate - see bridgeInstance.h
//
int bridgeInstanceUpdate(BridgeInstance* biP, char* options, char* errBuf, int errBufLen)
{
  errBuf[0] = 0;

  if ((biP->driverP == NULL) || (biP->driverP->bridgeUpdate == NULL))
  {
    snprintf(errBuf, errBufLen, "plugin '%s' cannot change a Bridge's bridgeOptions - it has no bridgeUpdate", biP->plugin);
    textRetire(options);
    return BRIDGE_UNSUPPORTED;
  }

  char* oldOptions = __atomic_exchange_n(&biP->options, options, __ATOMIC_ACQ_REL);
  int   r;

  if (__atomic_load_n(&biP->handleP, __ATOMIC_ACQUIRE) == NULL)
    r = bridgeInstanceUp(biP, errBuf, errBufLen);     // not up: the new options are what bridgeAdd gets
  else
  {
    void* handleP = handleTake(biP);

    r = biP->driverP->bridgeUpdate(handleP, options, errBuf, errBufLen);
    __atomic_store_n(&biP->handleP, handleP, __ATOMIC_RELEASE);   // as it was, on a failure too (the plugin's word)

    if ((r != BRIDGE_OK) && (errBuf[0] == 0))
      snprintf(errBuf, errBufLen, "plugin '%s' would not take the new bridgeOptions (%d)", biP->plugin, r);
  }

  if (r == BRIDGE_OK)
    textRetire(oldOptions);
  else
  {
    __atomic_store_n(&biP->options, oldOptions, __ATOMIC_RELEASE);
    textRetire(options);                              // a GET may be rendering it
  }

  return r;
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceDown - see bridgeInstance.h
//
void bridgeInstanceDown(BridgeInstance* biP)
{
  void* handleP = handleTake(biP);

  if (handleP == NULL)
    return;

  biP->driverP->bridgeDel(handleP);
  reasonSet(biP, "down");
  COR_I("bridge '%s' down", biP->alias);
}



// -----------------------------------------------------------------------------
//
// bridgeInstanceRetire - see bridgeInstance.h
//
void bridgeInstanceRetire(BridgeInstance* biP)
{
  pthread_mutex_lock(&listMutex);

  for (BridgeInstance** prevPP = &instanceList; *prevPP != NULL; prevPP = &(*prevPP)->next)
  {
    if (*prevPP == biP)
    {
      __atomic_store_n(prevPP, biP->next, __ATOMIC_RELEASE);   // a reader on it still walks on from its next
      break;
    }
  }

  biP->retiredNext = retiredList;
  retiredList      = biP;

  pthread_mutex_unlock(&listMutex);
}



// -----------------------------------------------------------------------------
//
// instanceFree -
//
static void instanceFree(BridgeInstance* biP)
{
  pthread_rwlock_destroy(&biP->callLock);

  if (biP->alias        != NULL) free(biP->alias);
  if (biP->plugin       != NULL) free(biP->plugin);
  if (biP->options      != NULL) free(biP->options);
  if (biP->statusReason != NULL) free(biP->statusReason);

  free(biP);
}



// -----------------------------------------------------------------------------
//
// bridgeInstancesRelease - see bridgeInstance.h
//
void bridgeInstancesRelease(void)
{
  BridgeInstance* biP = instanceList;

  instanceList = NULL;

  while (biP != NULL)
  {
    BridgeInstance* nextP = biP->next;
    instanceFree(biP);
    biP = nextP;
  }

  while (retiredList != NULL)
  {
    BridgeInstance* nextP = retiredList->retiredNext;
    instanceFree(retiredList);
    retiredList = nextP;
  }

  while (retiredTexts != NULL)
  {
    RetiredText* nextP = retiredTexts->next;
    free(retiredTexts->text);
    free(retiredTexts);
    retiredTexts = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// INSTANCE_CALL - a call into an instance: its handle read under the shared lock, the slot called with it
//
// slot NULL: BRIDGE_UNSUPPORTED. Not up (or going down, or being rebuilt): BRIDGE_ERR.
//
#define INSTANCE_CALL(biP, slot, ...)                                                    \
  do {                                                                                   \
    if (biP->driverP->slot == NULL)                                                      \
      return BRIDGE_UNSUPPORTED;                                                         \
                                                                                         \
    pthread_rwlock_rdlock(&biP->callLock);                                               \
    void* handleP = __atomic_load_n(&biP->handleP, __ATOMIC_ACQUIRE);                    \
    int   r       = (handleP != NULL) ? biP->driverP->slot(handleP, __VA_ARGS__) : BRIDGE_ERR; \
    pthread_rwlock_unlock(&biP->callLock);                                               \
                                                                                         \
    return r;                                                                            \
  } while (0)



// -----------------------------------------------------------------------------
//
// instanceOf - the instance of this name, when it is one of a loaded plugin; NULL
//
static BridgeInstance* instanceOf(const char* bridgeName)
{
  BridgeInstance* biP = bridgeInstanceLookup(bridgeName);

  return ((biP != NULL) && (biP->driverP != NULL)) ? biP : NULL;
}
#endif



// -----------------------------------------------------------------------------
//
// bridgeLookup - see bridgeInstance.h
//
BridgeDriver* bridgeLookup(const char* bridgeName)
{
  BridgeDriver* driverP = fileBridge(bridgeName);

#if COR_FEATURE_BRIDGE_CRUD
  if (driverP == NULL)
  {
    BridgeInstance* biP = instanceOf(bridgeName);

    if (biP != NULL)
      driverP = biP->driverP;
  }
#endif

  return driverP;
}



// -----------------------------------------------------------------------------
//
// channelHandOver - see bridgeInstance.h
//
int channelHandOver(const char* bridgeName, const char* endpoint, BridgeChannelType type, BridgeChannelKind kind, BridgeDirection direction, const char* info, const char* what)
{
  BridgeDriver* driverP = fileBridge(bridgeName);

  if (driverP == NULL)
  {
#if COR_FEATURE_BRIDGE_CRUD
    BridgeInstance* biP = instanceOf(bridgeName);

    if (biP != NULL)
      INSTANCE_CALL(biP, instChannelAdd, endpoint, type, kind, direction, info);
#endif
    return BRIDGE_NOT_FOUND;
  }

  if ((driverP->abiVersion >= 15) && (driverP->channelTypedAdd != NULL))
    return driverP->channelTypedAdd(endpoint, type, kind, direction, info);

  if ((driverP->abiVersion >= 9) && (driverP->channelAddInfo != NULL))
    return driverP->channelAddInfo(endpoint, kind, direction, info);

  if (driverP->channelAdd == NULL)
    return BRIDGE_UNSUPPORTED;

  if (info != NULL)
    COR_W("bridge '%s' takes no channelInfo (ABI %d) - ignored for %s'%s'", driverP->alias, driverP->abiVersion, what, endpoint);

  return driverP->channelAdd(endpoint, kind, direction);
}



// -----------------------------------------------------------------------------
//
// FILE_OR_INSTANCE - the file Bridge's slot, or the instance's (INSTANCE_OR_NOT_FOUND)
//
#if COR_FEATURE_BRIDGE_CRUD
#define INSTANCE_OR_NOT_FOUND(bridgeName, instSlot, ...)                                 \
  do {                                                                                   \
    BridgeInstance* biP = instanceOf(bridgeName);                                        \
    if (biP != NULL)                                                                     \
      INSTANCE_CALL(biP, instSlot, __VA_ARGS__);                                         \
    return BRIDGE_NOT_FOUND;                                                             \
  } while (0)
#else
#define INSTANCE_OR_NOT_FOUND(bridgeName, instSlot, ...)  return BRIDGE_NOT_FOUND
#endif

#define FILE_OR_INSTANCE(bridgeName, fileSlot, instSlot, ...)                            \
  do {                                                                                   \
    BridgeDriver* driverP = fileBridge(bridgeName);                                      \
    if (driverP == NULL)                                                                 \
      INSTANCE_OR_NOT_FOUND(bridgeName, instSlot, __VA_ARGS__);                          \
    return (driverP->fileSlot != NULL) ? driverP->fileSlot(__VA_ARGS__) : BRIDGE_UNSUPPORTED; \
  } while (0)



int bridgeChannelDel(const char* bridgeName, const char* endpoint)
{
  FILE_OR_INSTANCE(bridgeName, channelDel, instChannelDel, endpoint);
}

int bridgePublish(const char* bridgeName, const char* endpoint, const char* json)
{
  FILE_OR_INSTANCE(bridgeName, publish, instPublish, endpoint, json);
}

int bridgeServiceInvoke(const char* bridgeName, const char* endpoint, const char* json, uint64_t token)
{
  FILE_OR_INSTANCE(bridgeName, serviceInvokeTracked, instServiceInvoke, endpoint, json, token);
}

int bridgeServiceInvokeUntracked(const char* bridgeName, const char* endpoint, const char* json)
{
  BridgeDriver* driverP = fileBridge(bridgeName);   // an instance has no untracked slot: a plugin with instances tracks

  return ((driverP == NULL) || (driverP->serviceInvoke == NULL)) ? BRIDGE_UNSUPPORTED : driverP->serviceInvoke(endpoint, json);
}

int bridgeActionGoalSend(const char* bridgeName, const char* endpoint, const char* json, uint64_t token)
{
  FILE_OR_INSTANCE(bridgeName, actionGoalSend, instGoalSend, endpoint, json, token);
}

int bridgeActionGoalCancel(const char* bridgeName, const char* endpoint, uint64_t token)
{
  FILE_OR_INSTANCE(bridgeName, actionGoalCancel, instGoalCancel, endpoint, token);
}

int bridgePayloadCheck(const char* bridgeName, const char* endpoint, const char* attribute, const char* json, char* reasonBuf, int reasonBufLen)
{
  FILE_OR_INSTANCE(bridgeName, payloadCheck, instPayloadCheck, endpoint, attribute, json, reasonBuf, reasonBufLen);
}

int bridgeInventory(const char* bridgeName, const char* from, int depth, int timeoutMs, char** jsonP, char* errBuf, int errBufLen)
{
  BridgeDriver* driverP = fileBridge(bridgeName);

  if ((driverP != NULL) && (driverP->abiVersion < 14))
    return BRIDGE_UNSUPPORTED;

  FILE_OR_INSTANCE(bridgeName, inventory, instInventory, from, depth, timeoutMs, jsonP, errBuf, errBufLen);
}



// -----------------------------------------------------------------------------
//
// bridgeHas - see bridgeInstance.h
//
bool bridgeHas(const char* bridgeName, BridgeSlot slot)
{
  BridgeDriver* driverP = fileBridge(bridgeName);

  if (driverP != NULL)
  {
    switch (slot)
    {
    case BridgeSlotPublish:        return driverP->publish              != NULL;
    case BridgeSlotServiceInvoke:  return driverP->serviceInvokeTracked != NULL;
    case BridgeSlotGoal:           return driverP->actionGoalSend       != NULL;
    case BridgeSlotPayloadCheck:   return driverP->payloadCheck         != NULL;
    case BridgeSlotInventory:      return (driverP->abiVersion >= 14) && (driverP->inventory != NULL);
    }

    return false;
  }

#if COR_FEATURE_BRIDGE_CRUD
  BridgeInstance* biP = instanceOf(bridgeName);

  if (biP != NULL)
  {
    switch (slot)
    {
    case BridgeSlotPublish:        return biP->driverP->instPublish       != NULL;
    case BridgeSlotServiceInvoke:  return biP->driverP->instServiceInvoke != NULL;
    case BridgeSlotGoal:           return biP->driverP->instGoalSend      != NULL;
    case BridgeSlotPayloadCheck:   return biP->driverP->instPayloadCheck  != NULL;
    case BridgeSlotInventory:      return biP->driverP->instInventory     != NULL;
    }
  }
#endif

  return false;
}



// -----------------------------------------------------------------------------
//
// carriesChannels - can the Bridge be handed a channel at all? A plugin that carries none (a notifier only) is
// handed none, and nothing of it goes dormant for that
//
static bool carriesChannels(const char* bridgeName)
{
  BridgeDriver* driverP = fileBridge(bridgeName);

  if (driverP != NULL)
    return (driverP->channelAdd != NULL) || (driverP->channelAddInfo != NULL) || ((driverP->abiVersion >= 15) && (driverP->channelTypedAdd != NULL));

#if COR_FEATURE_BRIDGE_CRUD
  BridgeInstance* biP = instanceOf(bridgeName);

  if (biP != NULL)
    return biP->driverP->instChannelAdd != NULL;
#endif

  return false;
}



// -----------------------------------------------------------------------------
//
// refusalReason - what a refusal with no reason of the plugin's says
//
static void refusalReason(const char* bridgeName, int r, char* reason, int reasonSize)
{
#if COR_FEATURE_BRIDGE_CRUD
  BridgeInstance* biP = instanceOf(bridgeName);

  if ((r == BRIDGE_ERR) && (biP != NULL) && (__atomic_load_n(&biP->handleP, __ATOMIC_ACQUIRE) == NULL))
  {
    const char* why = __atomic_load_n(&biP->statusReason, __ATOMIC_ACQUIRE);

    snprintf(reason, reasonSize, "its Bridge '%s' is not up: %s", bridgeName, (why != NULL) ? why : "?");
    return;
  }
#else
  (void) bridgeName;
#endif

  snprintf(reason, reasonSize, "the bridge would not carry it: %s",
           (r == BRIDGE_BAD_INPUT)   ? "its address or channelInfo does not fit the transport" :
           (r == BRIDGE_UNSUPPORTED) ? "the transport does not support this kind of channel"   : "refused");
}



// -----------------------------------------------------------------------------
//
// handOverOne - one channel of any type to its Bridge; the status set from the answer
//
// statusP/reasonPP: the channel's status and statusReason (read before and after the call - a reason the plugin
// gives inside it, channelStatusIn, replaces the one before). statusSet: the type's xxxStatusSet.
//
typedef int (*StatusSetFunc)(const char* bridgeName, const char* endpoint, ChannelStatus status, const char* reason);

static void handOverOne
(
  const char*        bridgeName,
  const char*        endpoint,
  BridgeChannelType  type,
  BridgeChannelKind  kind,
  BridgeDirection    direction,
  const char*        info,
  const char*        what,
  ChannelStatus*     statusP,
  char**             reasonPP,
  StatusSetFunc      statusSet,
  bool               dormantToo
)
{
  ChannelStatus status = __atomic_load_n(statusP, __ATOMIC_ACQUIRE);

  if ((dormantToo == false) && (status != ChannelStatusAvailable))
  {
    char* why = __atomic_load_n(reasonPP, __ATOMIC_ACQUIRE);
    COR_I("%s'%s' is dormant: %s", (what[0] != 0) ? what : "channel ", endpoint, (why != NULL) ? why : "?");
    return;
  }

  if (carriesChannels(bridgeName) == false)
    return;

  char* reasonBefore = __atomic_load_n(reasonPP, __ATOMIC_ACQUIRE);
  int   r            = channelHandOver(bridgeName, endpoint, type, kind, direction, info, what);
  char* reasonAfter  = __atomic_load_n(reasonPP, __ATOMIC_ACQUIRE);

  if (r == BRIDGE_OK)
  {
    if ((status != ChannelStatusAvailable) && (reasonAfter == reasonBefore))   // dormant before, and the plugin said nothing
      statusSet(bridgeName, endpoint, ChannelStatusAvailable, NULL);
    return;
  }

  COR_W("bridge '%s' would not carry %s'%s' (%d)", bridgeName, what, endpoint, r);

  if (reasonAfter != reasonBefore)                    // the plugin said why, in its own words
  {
    statusSet(bridgeName, endpoint, ChannelStatusDormant, reasonAfter);
    return;
  }

  char reason[512];
  refusalReason(bridgeName, r, reason, sizeof(reason));
  statusSet(bridgeName, endpoint, ChannelStatusDormant, reason);
}



// -----------------------------------------------------------------------------
//
// bridgeChannelsHandOver - see bridgeInstance.h
//
void bridgeChannelsHandOver(const char* bridgeName)
{
  bool dormantToo = (bridgeName != NULL);

  for (Channel* channelP = channelCacheFirst(); channelP != NULL; channelP = channelP->next)
  {
    if ((bridgeName != NULL) && (strcmp(channelP->bridgeName, bridgeName) != 0))
      continue;

    handOverOne(channelP->bridgeName, channelP->endpoint, BridgeChannelTypeChannel, channelP->kind, channelP->direction, channelP->info, "",
                &channelP->status, &channelP->statusReason, channelStatusSet, dormantToo);
  }

#if COR_FEATURE_DATA_CHANNELS
  //
  // A DataChannel's endpoint is a topic its bridge carries inbound - what the broker makes of a sample there is
  // the broker's
  //
  for (DataChannel* dcP = dataChannelFirst(); dcP != NULL; dcP = dcP->next)
  {
    if ((bridgeName != NULL) && (strcmp(dcP->bridgeName, bridgeName) != 0))
      continue;

#if COR_FEATURE_CHANNEL_WRITE_BACK
    BridgeDirection direction = dcP->direction;       // Both: the bridge publishes record fragments too
#else
    BridgeDirection direction = BridgeDirectionIn;
#endif
    handOverOne(dcP->bridgeName, dcP->endpoint, BridgeChannelTypeDataChannel, BridgeChannelTopic, direction, dcP->info, "DataChannel ",
                &dcP->status, &dcP->statusReason, dataChannelStatusSet, dormantToo);
  }
#endif

#if COR_FEATURE_ASSET_CHANNELS
  //
  // An AssetChannel's endpoint (the model's root) is a topic too - the model and its values arrive there as samples
  //
  for (AssetChannel* acP = assetChannelFirst(); acP != NULL; acP = acP->next)
  {
    if ((bridgeName != NULL) && (strcmp(acP->bridgeName, bridgeName) != 0))
      continue;

#if COR_FEATURE_CHANNEL_WRITE_BACK
    BridgeDirection direction = __atomic_load_n(&acP->direction, __ATOMIC_ACQUIRE);   // Both: the bridge publishes node values too
#else
    BridgeDirection direction = BridgeDirectionIn;
#endif
    handOverOne(acP->bridgeName, acP->endpoint, BridgeChannelTypeAssetChannel, BridgeChannelTopic, direction, __atomic_load_n(&acP->info, __ATOMIC_ACQUIRE), "AssetChannel ",
                &acP->status, &acP->statusReason, assetChannelStatusSet, dormantToo);
  }
#endif
}
