#ifndef BRIDGE_ASSETCHANNELRENDER_H_
#define BRIDGE_ASSETCHANNELRENDER_H_

//
// FILE            assetChannelRender.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "corTree/CorNode.h"                          // CorNode
#include "corJsonld/CorLdContext.h"                   // CorLdContext

#include "bridge/AssetChannel.h"                      // AssetChannel



// -----------------------------------------------------------------------------
//
// assetChannelIdOf - urn:ngsi-ld:AssetChannel:<bridge>:<endpoint>, in the request's allocator
//
extern const char* assetChannelIdOf(AssetChannel* acP);



// -----------------------------------------------------------------------------
//
// assetChannelRender - an AssetChannel as GET /ngsi-ld/ex/v1/assetChannels shows it, the entity types of its
// mapping compacted with contextP (a stored one's are expanded)
//
extern CorNode* assetChannelRender(AssetChannel* acP, CorLdContext* contextP);

#endif  // BRIDGE_ASSETCHANNELRENDER_H_
