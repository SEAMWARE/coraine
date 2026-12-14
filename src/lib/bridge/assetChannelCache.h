#ifndef BRIDGE_ASSETCHANNELCACHE_H_
#define BRIDGE_ASSETCHANNELCACHE_H_

//
// FILE            assetChannelCache.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The AssetChannels (AssetChannel.h) - the configuration file's, added before the bridges start, and the
// stored ones (made over the API, COR_FEATURE_CHANNEL_CRUD). A lookup takes no lock: an AssetChannel is added
// at the end and taken out (DELETE) with one store, and one taken out is never freed while the bridges run -
// a bridge thread may be inside a sample of it. A PATCH changes one in place: its mapping, channelInfo and
// direction swapped, the old ones kept till the broker stops. What changes - the status, its reason, the
// counters - is read and written atomically.
//
#include <stdbool.h>                                  // bool

#include "db/Tenant.h"                                // Tenant
#include "bridge/Channel.h"                           // ChannelStatus
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/AssetMap.h"                          // AssetMap



// -----------------------------------------------------------------------------
//
// assetChannelCreate - add an AssetChannel; it takes mapP and info over, on CHANNEL_OK only (*acPP: the new
// AssetChannel, when acPP is not NULL)
//
// CHANNEL_DUP_ENDPOINT: (bridgeName, endpoint) is a Channel's or another AssetChannel's.
// CHANNEL_BAD_INPUT:    a name missing, or one with the Channel key separator in it.
// CHANNEL_ERR:          out of memory - or no Bridge of that name is loaded: the AssetChannel is then added,
//                       dormant, as a Channel is.
//
extern int assetChannelCreate(const char* bridgeName, const char* endpoint, Tenant* tenantP, AssetMap* mapP, char* info, AssetChannel** acPP);



// -----------------------------------------------------------------------------
//
// assetChannelLookup - the AssetChannel of (bridgeName, endpoint), or NULL
//
extern AssetChannel* assetChannelLookup(const char* bridgeName, const char* endpoint);



// -----------------------------------------------------------------------------
//
// assetChannelLookupById - urn:ngsi-ld:AssetChannel:<bridge>:<endpoint> of tenantP, or NULL
//
extern AssetChannel* assetChannelLookupById(const char* id, Tenant* tenantP);



// -----------------------------------------------------------------------------
//
// assetChannelFirst - the list, for a walk (->next)
//
extern AssetChannel* assetChannelFirst(void);



// -----------------------------------------------------------------------------
//
// assetChannelStatusSet - a AssetChannel's status and statusReason, as its bridge reports them
//
// Any thread. reason is copied; NULL for none. CHANNEL_ERR: no such AssetChannel.
//
extern int assetChannelStatusSet(const char* bridgeName, const char* endpoint, ChannelStatus status, const char* reason);



// -----------------------------------------------------------------------------
//
// assetChannelsRelease - every AssetChannel freed, when the broker stops (after the bridges)
//
extern void assetChannelsRelease(void);



// -----------------------------------------------------------------------------
//
// assetChannelNodesKeep - the nodes of an AssetChannel's last model that are entities or are in one, and its
// references to other AssetChannels' nodes, with what they became - copied, in place of what it had
//
extern void assetChannelNodesKeep(AssetChannel* acP, AssetNode* nodeV, int nodes, AssetReference* refV, int refs);



// -----------------------------------------------------------------------------
//
// assetChannelNodeLookup - the node of that id in the last model of another AssetChannel of exceptP's tenant:
// the entity it is or is in (copied into the request's arena), and whether it is the entity itself
//
extern bool assetChannelNodeLookup(AssetChannel* exceptP, const char* nodeId, char** entityIdP, bool* isEntityP);



// -----------------------------------------------------------------------------
//
// assetChannelsToRemap - after a new model on changedP: the AssetChannels of its tenant with a reference that
// now becomes something else (a Relationship where it was a Property, another entity, a Property again) - to
// be mapped again. The array is in the request's arena; how many
//
extern int assetChannelsToRemap(AssetChannel* changedP, AssetChannel*** acVP);



#if COR_FEATURE_CHANNEL_CRUD
// -----------------------------------------------------------------------------
//
// assetChannelRetire - an AssetChannel out of the list (DELETE): kept, freed when the broker stops
//
extern void assetChannelRetire(AssetChannel* acP);



// -----------------------------------------------------------------------------
//
// assetChannelInfoSwap - an AssetChannel's channelInfo text replaced (PATCH); the one it had. What is no longer
// any AssetChannel's goes to assetChannelInfoRetire: a GET may be reading it
//
extern char* assetChannelInfoSwap(AssetChannel* acP, char* info);



// -----------------------------------------------------------------------------
//
// assetChannelInfoRetire - a channelInfo text no AssetChannel has now: kept, freed when the broker stops
//
extern void assetChannelInfoRetire(char* info);



// -----------------------------------------------------------------------------
//
// assetChannelMapRetire - a mapping no AssetChannel has now (assetChannelMappingSet): kept, freed when the
// broker stops
//
extern void assetChannelMapRetire(AssetMap* mapP);
#endif



#if COR_FEATURE_CHANNEL_WRITE_BACK
// -----------------------------------------------------------------------------
//
// assetChannelDirectionSet - an AssetChannel's direction: Both counts in assetChannelOutCount
//
extern void assetChannelDirectionSet(AssetChannel* acP, BridgeDirection direction);



// -----------------------------------------------------------------------------
//
// assetChannelOutCount - how many AssetChannels write back (channelDirection both)
//
extern int assetChannelOutCount(void);
#endif


#if COR_FEATURE_CHANNEL_CHECKS || COR_FEATURE_CHANNEL_WRITE_BACK
// -----------------------------------------------------------------------------
//
// assetChannelMappedFree - a list of AssetMapped and their strings
//
extern void assetChannelMappedFree(AssetMapped* mappedV, int mapped);



// -----------------------------------------------------------------------------
//
// assetChannelMappedLookup - the AssetChannel of the tenant whose last model made this attribute of this
// entity (attrName EXPANDED); its node id (NULL: none) and its name, copied into the request's arena
//
extern bool assetChannelMappedLookup(Tenant* tenantP, const char* entityId, const char* attrName, AssetChannel** acPP, const char** nodeIdP, const char** attrNameP);
#endif

#endif  // BRIDGE_ASSETCHANNELCACHE_H_
