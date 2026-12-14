//
// FILE            channelCrudCommon.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                   // NULL
#include <string.h>                                   // strncmp
#include <pthread.h>                                  // pthread_mutex_t, PTHREAD_MUTEX_INITIALIZER

#include "corBridge/BridgeBroker.h"                   // BRIDGE_*
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "bridge/Channel.h"                           // Channel
#include "bridge/channelApi.h"                        // ChannelSpec
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/bridgeInstance.h"                    // bridgeChannelDel, bridgeLookup, channelHandOver, bridgeInstanceLookup
#include "bridge/bridgeRender.h"                      // channelOfTenant, channelIdOf
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/dataChannelCache.h"                  // dataChannelLookupById
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetChannelCache.h"                 // assetChannelLookupById
#endif
#include "serviceRoutines/channelCrudCommon.h"        // Own interface



// -----------------------------------------------------------------------------
//
// channelClashSay - see channelCrudCommon.h
//
void channelClashSay(int r, ChannelSpec* specP, Channel* clashP)
{
  const char* other = (clashP == NULL) ? "a DataChannel or an AssetChannel" : channelIdOf(clashP);

  if (r == CHANNEL_DUP_ENDPOINT)
    ldError(409, LD_ERROR_CONFLICT, "Endpoint already carried",
            "'%s' on bridge '%s' is carried by %s already - one endpoint, one Channel", specP->endpoint, specP->bridgeName, other);
  else if (r == CHANNEL_DUP_TARGET)
    ldError(409, LD_ERROR_CONFLICT, "Attribute already written",
            "the attribute of '%s' is written by %s already - one attribute, one Channel", specP->entityId, other);
  else if (r == CHANNEL_BAD_INPUT)
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Channel", "'%s' cannot be a channelTarget", specP->endpoint);
  else
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the Channel could not be made (%d)", r);
}



// -----------------------------------------------------------------------------
//
// channelRefusedSay - see channelCrudCommon.h
//
void channelRefusedSay(int r, const char* bridgeName, const char* endpoint, const char* reason)
{
  if (reason == NULL)
    reason = (r == BRIDGE_BAD_INPUT)   ? "its address or channelInfo does not fit the transport" :
             (r == BRIDGE_UNSUPPORTED) ? "the transport does not support this kind of channel"   : "refused";

  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not carried", "bridge '%s' would not carry '%s': %s", bridgeName, endpoint, reason);
}



// -----------------------------------------------------------------------------
//
// channelStoredOf - see channelCrudCommon.h
//
Channel* channelStoredOf(Tenant* tenantP, const char* channelId)
{
  Channel* channelP = channelOfTenant(tenantP, channelId);

  if (channelP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Channel not found", "channel '%s' not found", channelId);
    return NULL;
  }

  if (channelP->id == NULL)
  {
    ldError(409, LD_ERROR_CONFLICT, "A Channel of the configuration file",
            "channel '%s' is made from the configuration file at every start - change it there", channelId);
    return NULL;
  }

  return channelP;
}



// -----------------------------------------------------------------------------
//
// channelUncarry - see channelCrudCommon.h
//
// Dormant or not: a plugin may report a Channel dormant (channelStatusIn) and still hold it. One it never took
// answers BRIDGE_NOT_FOUND, and that is all.
//
void channelUncarry(const char* bridgeName, const char* endpoint)
{
  bridgeChannelDel(bridgeName, endpoint);
}



// -----------------------------------------------------------------------------
//
// channelCrudMutex - see channelCrudCommon.h
//
pthread_mutex_t channelCrudMutex = PTHREAD_MUTEX_INITIALIZER;



#if COR_FEATURE_DATA_CHANNELS
// -----------------------------------------------------------------------------
//
// dataChannelStoredOf - see channelCrudCommon.h
//
DataChannel* dataChannelStoredOf(Tenant* tenantP, const char* dataChannelId)
{
  DataChannel* dcP = dataChannelLookupById(dataChannelId, tenantP);

  if (dcP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "DataChannel not found", "DataChannel '%s' not found", dataChannelId);
    return NULL;
  }

  if (dcP->stored == false)
  {
    ldError(409, LD_ERROR_CONFLICT, "A DataChannel of the configuration file",
            "DataChannel '%s' is made from the configuration file at every start - change it there", dataChannelId);
    return NULL;
  }

  return dcP;
}



// -----------------------------------------------------------------------------
//
// dataChannelCarry - see channelCrudCommon.h
//
int dataChannelCarry(DataChannel* dcP, const char** reasonPP)
{
  BridgeDriver* driverP = bridgeLookup(dcP->bridgeName);

  *reasonPP = NULL;

  if (driverP == NULL)
    return BRIDGE_OK;

#if COR_FEATURE_CHANNEL_WRITE_BACK
  BridgeDirection direction = dcP->direction;         // Both: the bridge publishes record fragments too
#else
  BridgeDirection direction = BridgeDirectionIn;
#endif
  char* reasonBefore = dcP->statusReason;             // a reason the plugin gives inside the call (channelStatusIn) replaces it
  int   r            = channelHandOver(dcP->bridgeName, dcP->endpoint, BridgeChannelTypeDataChannel, BridgeChannelTopic, direction, dcP->info, "DataChannel ");

  if ((r != BRIDGE_OK) && (dcP->statusReason != reasonBefore))
    *reasonPP = dcP->statusReason;

  return r;
}
#endif



#if COR_FEATURE_ASSET_CHANNELS
// -----------------------------------------------------------------------------
//
// assetChannelStoredOf - see channelCrudCommon.h
//
AssetChannel* assetChannelStoredOf(Tenant* tenantP, const char* assetChannelId)
{
  AssetChannel* acP = assetChannelLookupById(assetChannelId, tenantP);

  if (acP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "AssetChannel not found", "AssetChannel '%s' not found", assetChannelId);
    return NULL;
  }

  if (acP->stored == false)
  {
    ldError(409, LD_ERROR_CONFLICT, "An AssetChannel of the configuration file",
            "AssetChannel '%s' is made from the configuration file at every start - change it there", assetChannelId);
    return NULL;
  }

  return acP;
}



// -----------------------------------------------------------------------------
//
// assetChannelCarry - see channelCrudCommon.h
//
int assetChannelCarry(AssetChannel* acP, const char** reasonPP)
{
  BridgeDriver* driverP = bridgeLookup(acP->bridgeName);

  *reasonPP = NULL;

  if (driverP == NULL)
    return BRIDGE_OK;

#if COR_FEATURE_CHANNEL_WRITE_BACK
  BridgeDirection direction = __atomic_load_n(&acP->direction, __ATOMIC_ACQUIRE);   // Both: the bridge publishes node values too
#else
  BridgeDirection direction = BridgeDirectionIn;
#endif
  char* reasonBefore = acP->statusReason;             // a reason the plugin gives inside the call (channelStatusIn) replaces it
  int   r            = channelHandOver(acP->bridgeName, acP->endpoint, BridgeChannelTypeAssetChannel, BridgeChannelTopic, direction, acP->info, "AssetChannel ");

  if ((r != BRIDGE_OK) && (acP->statusReason != reasonBefore))
    *reasonPP = acP->statusReason;

  return r;
}
#endif



#if COR_FEATURE_BRIDGE_CRUD
// -----------------------------------------------------------------------------
//
// bridgeStoredOf - see channelCrudCommon.h
//
BridgeInstance* bridgeStoredOf(const char* bridgeId)
{
  const char*     alias = (strncmp(bridgeId, "urn:ngsi-ld:ContextBridge:", 26) == 0) ? &bridgeId[26] : NULL;
  BridgeInstance* biP   = (alias != NULL) ? bridgeInstanceLookup(alias) : NULL;

  if (biP != NULL)
    return biP;

  if ((alias != NULL) && (bridgeLookup(alias) != NULL))
    ldError(409, LD_ERROR_CONFLICT, "The Bridge of a plugin on --bridges",
            "Bridge '%s' is its plugin's own, made from the configuration file at every start - change it there", bridgeId);
  else
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Bridge not found", "Bridge '%s' not found", bridgeId);

  return NULL;
}
#endif
