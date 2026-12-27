#ifndef SERVICEROUTINES_CHANNELCRUDCOMMON_H_
#define SERVICEROUTINES_CHANNELCRUDCOMMON_H_

//
// FILE            channelCrudCommon.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <pthread.h>                                  // pthread_mutex_t

#include "bridge/Channel.h"                           // Channel
#include "bridge/channelApi.h"                        // ChannelSpec
#include "bridge/bridgeInstance.h"                    // BridgeInstance
#include "db/Tenant.h"                                // Tenant
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/DataChannel.h"                       // DataChannel
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetChannel.h"                      // AssetChannel
#endif



// -----------------------------------------------------------------------------
//
// channelClashSay - the error for a channelCreate/channelReplace that did not make the Channel: 409 for a
// clash (the endpoint carried, the attribute written, by clashP), 400 for an endpoint that cannot be one
//
extern void channelClashSay(int r, ChannelSpec* specP, Channel* clashP);



// -----------------------------------------------------------------------------
//
// channelRefusedSay - 400: the bridge would not carry the endpoint - its own reason when it gave one
//
extern void channelRefusedSay(int r, const char* bridgeName, const char* endpoint, const char* reason);



// -----------------------------------------------------------------------------
//
// channelStoredOf - the request's Channel ({channelId}) when it is a stored one; NULL with the error set
// otherwise (404 no such Channel, 409 a Channel of the configuration file)
//
extern Channel* channelStoredOf(Tenant* tenantP, const char* channelId);



// -----------------------------------------------------------------------------
//
// channelUncarry - its bridge stops carrying an endpoint (channelDel) - a Channel's, DataChannel's or AssetChannel's, dormant
// or not
//
extern void channelUncarry(const char* bridgeName, const char* endpoint);



// -----------------------------------------------------------------------------
//
// channelCrudMutex - held by every POST, PATCH and DELETE of a Channel, a DataChannel or an AssetChannel, whole: two of them at
// once could each find an endpoint free in the other's cache, and both take it. Taken with corRestMutexLock: it is held
// across the database calls, and a request that waits for its database there is a coroutine that yields
//
extern pthread_mutex_t channelCrudMutex;

#if COR_FEATURE_DATA_CHANNELS
// -----------------------------------------------------------------------------
//
// dataChannelStoredOf - the request's DataChannel ({dataChannelId}) when it is a stored one; NULL with the error
// set otherwise (404 no such DataChannel, 409 a DataChannel of the configuration file)
//
extern DataChannel* dataChannelStoredOf(Tenant* tenantP, const char* dataChannelId);



// -----------------------------------------------------------------------------
//
// dataChannelCarry - hand a DataChannel to its bridge; BRIDGE_OK (also when its bridge is not loaded: it is
// dormant), or the bridge's refusal - and its reason, *reasonPP, when it gave one inside the call
//
extern int dataChannelCarry(DataChannel* dcP, const char** reasonPP);
#endif

#if COR_FEATURE_ASSET_CHANNELS
// -----------------------------------------------------------------------------
//
// assetChannelStoredOf - the request's AssetChannel ({assetChannelId}) when it is a stored one; NULL with the
// error set otherwise (404 no such AssetChannel, 409 an AssetChannel of the configuration file)
//
extern AssetChannel* assetChannelStoredOf(Tenant* tenantP, const char* assetChannelId);



// -----------------------------------------------------------------------------
//
// assetChannelCarry - hand an AssetChannel to its bridge; BRIDGE_OK (also when its bridge is not loaded: it is
// dormant), or the bridge's refusal - and its reason, *reasonPP, when it gave one inside the call
//
extern int assetChannelCarry(AssetChannel* acP, const char** reasonPP);
#endif

#if COR_FEATURE_BRIDGE_CRUD
// -----------------------------------------------------------------------------
//
// bridgeStoredOf - the request's Bridge ({bridgeId}) when it is one created over the API; NULL with the error set:
// 404, or 409 for a --bridges plugin's own Bridge (its settings are the configuration file's)
//
extern BridgeInstance* bridgeStoredOf(const char* bridgeId);
#endif

#endif  // SERVICEROUTINES_CHANNELCRUDCOMMON_H_
