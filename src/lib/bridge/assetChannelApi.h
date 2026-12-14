#ifndef BRIDGE_ASSETCHANNELAPI_H_
#define BRIDGE_ASSETCHANNELAPI_H_

//
// FILE            assetChannelApi.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// AssetChannel CRUD - an AssetChannel created over the API (POST /ngsi-ld/ex/v1/assetChannels), stored in the
// database (the document collection "assetChannels" of its tenant), brought up again at every start
//
// An AssetChannel from the configuration file is not stored: it is made from the file at every start, as
// before, and the API does not change it (409). The two live side by side, as Channels and DataChannels do.
//
// Its id is its bridge's and its endpoint's - urn:ngsi-ld:AssetChannel:<bridge>:<endpoint> - so neither can be
// PATCHed: an AssetChannel on another model root is another AssetChannel.
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode
#include "corJsonld/CorLdContext.h"                   // CorLdContext
#include "corBridge/BridgeDriver.h"                   // BridgeDirection

#include "bridge/AssetMap.h"                          // AssetMap



// -----------------------------------------------------------------------------
//
// AssetChannelSpec - what an AssetChannel is made of, as a body or a stored document says it
//
// Every string and node points into the tree it was read from (or the request's allocator): valid while that
// is. The entity types of entitiesP's rules are EXPANDED.
//
typedef struct AssetChannelSpec
{
  const char*  id;                                    // urn:ngsi-ld:AssetChannel:<bridge>:<endpoint>
  const char*  bridgeName;                            // the plugin's alias - bridgeId "urn:ngsi-ld:ContextBridge:<alias>"
  const char*  endpoint;                              // channelTarget - the model's root
  CorNode*     entitiesP;                             // assetEntities - "natural" or the rules (AssetMap.h's "entities")
  const char*  layout;                                // attributeLayout, NULL: attributes
  const char*  direction;                             // "in" | "both", NULL: in
  CorNode*     infoP;                                 // channelInfo, NULL: none
} AssetChannelSpec;



// -----------------------------------------------------------------------------
//
// assetChannelSpecFrom - an AssetChannel's spec from a body (contextP: its @context, the rules' entity types
// expanded with it) or a stored document (contextP NULL: expanded already)
//
// baseP NULL: a whole AssetChannel (POST, a stored document) - type, bridgeId, channelTarget and assetEntities
// mandatory, id optional (it must be the one bridgeId and channelTarget make). baseP set: a PATCH - the
// members present replace baseP's; id, type, bridgeId and channelTarget may be left out, and must not change.
//
// false with the reason in why (a 400's detail)
//
extern bool assetChannelSpecFrom(CorNode* bodyP, CorLdContext* contextP, AssetChannelSpec* baseP, AssetChannelSpec* specP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// assetChannelSpecMake - what assetChannelCreate and a PATCH take: the mapping, the direction, the channelInfo
// text (both malloc'd: assetMapFree, free)
//
// false with the reason in why: the mapping does not read (AssetMap.h), "both" not in this build, ...
//
extern bool assetChannelSpecMake(AssetChannelSpec* specP, AssetMap** mapPP, BridgeDirection* directionP, char** infoP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// assetChannelDocOf - the document a spec is stored as (the entity types expanded), in corRest.kalloc
//
extern CorNode* assetChannelDocOf(AssetChannelSpec* specP);



// -----------------------------------------------------------------------------
//
// assetChannelStoredLoad - every tenant's stored AssetChannels into the cache, at startup, before the bridges
// start (they hand every AssetChannel of the cache over); the number loaded
//
// A stored AssetChannel that cannot be made - its endpoint a configuration-file Channel's, DataChannel's or
// AssetChannel's, a document that does not read - is left out, and said: a stored object never stops a start.
//
extern int assetChannelStoredLoad(void);

#endif  // BRIDGE_ASSETCHANNELAPI_H_
