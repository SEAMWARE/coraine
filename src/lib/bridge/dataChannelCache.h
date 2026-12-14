#ifndef BRIDGE_DATACHANNELCACHE_H_
#define BRIDGE_DATACHANNELCACHE_H_

//
// FILE            dataChannelCache.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The DataChannels (DataChannel.h) - the configuration file's, added before the bridges start, and the
// stored ones (made over the API, COR_FEATURE_CHANNEL_CRUD). A lookup takes no lock: a DataChannel is added
// at the end, taken out (DELETE) or replaced (PATCH) with one store, and one taken out is never freed while
// the bridges run - a bridge thread may be inside a record of it. What changes - the status, its reason,
// the counters - is read and written atomically.
//
#include "db/Tenant.h"                                // Tenant
#include "bridge/Channel.h"                           // ChannelStatus
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/RecordMap.h"                         // RecordMap



// -----------------------------------------------------------------------------
//
// dataChannelCreate - add a DataChannel; it takes mapP and info over, on CHANNEL_OK only (*dcPP: the new
// DataChannel, when dcPP is not NULL)
//
// CHANNEL_DUP_ENDPOINT: (bridgeName, endpoint) is a Channel's or another DataChannel's.
// CHANNEL_BAD_INPUT:    a name missing, or one with the Channel key separator in it.
// CHANNEL_ERR:          out of memory - or no Bridge of that name is loaded: the DataChannel is then added,
//                       dormant, as a Channel is.
//
extern int dataChannelCreate(const char* bridgeName, const char* endpoint, Tenant* tenantP, RecordMap* mapP, char* info, DataChannel** dcPP);



// -----------------------------------------------------------------------------
//
// dataChannelLookup - the DataChannel of (bridgeName, endpoint), or NULL
//
extern DataChannel* dataChannelLookup(const char* bridgeName, const char* endpoint);



// -----------------------------------------------------------------------------
//
// dataChannelLookupById - urn:ngsi-ld:DataChannel:<bridge>:<endpoint> of tenantP, or NULL
//
extern DataChannel* dataChannelLookupById(const char* id, Tenant* tenantP);



// -----------------------------------------------------------------------------
//
// dataChannelFirst - the list, for a walk (->next)
//
extern DataChannel* dataChannelFirst(void);



#if COR_FEATURE_CHANNEL_CRUD
// -----------------------------------------------------------------------------
//
// dataChannelRetire - a DataChannel out of the list (DELETE): kept, freed when the broker stops
//
extern void dataChannelRetire(DataChannel* dcP);



// -----------------------------------------------------------------------------
//
// dataChannelReplace - a new DataChannel in oldP's place (PATCH), in one step: the same bridge, endpoint and
// tenant, mapP, info and direction new (taken over on CHANNEL_OK only), the counters carried over, the status
// a new DataChannel's. oldP is retired.
//
// CHANNEL_ERR: out of memory, or oldP is no longer in the list.
//
extern int dataChannelReplace(DataChannel* oldP, RecordMap* mapP, char* info, BridgeDirection direction, DataChannel** newPP);



// -----------------------------------------------------------------------------
//
// dataChannelRestore - undo a dataChannelReplace: oldP back in newP's place, newP retired
//
extern void dataChannelRestore(DataChannel* oldP, DataChannel* newP);
#endif



#if COR_FEATURE_CHANNEL_WRITE_BACK
// -----------------------------------------------------------------------------
//
// dataChannelDirectionSet - a new DataChannel's direction: Both counts in dataChannelOutCount
//
extern void dataChannelDirectionSet(DataChannel* dcP, BridgeDirection direction);



// -----------------------------------------------------------------------------
//
// dataChannelOutCount - how many DataChannels write back (channelDirection both)
//
extern int dataChannelOutCount(void);
#endif



// -----------------------------------------------------------------------------
//
// dataChannelStatusSet - a DataChannel's status and statusReason, as its bridge reports them
//
// Any thread. reason is copied; NULL for none. CHANNEL_ERR: no such DataChannel.
//
extern int dataChannelStatusSet(const char* bridgeName, const char* endpoint, ChannelStatus status, const char* reason);



// -----------------------------------------------------------------------------
//
// dataChannelsRelease - every DataChannel freed, when the broker stops (after the bridges)
//
extern void dataChannelsRelease(void);

#endif  // BRIDGE_DATACHANNELCACHE_H_
