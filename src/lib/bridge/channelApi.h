#ifndef BRIDGE_CHANNELAPI_H_
#define BRIDGE_CHANNELAPI_H_

//
// FILE            channelApi.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Channel CRUD - a Channel created over the API (POST /ngsi-ld/ex/v1/channels), stored in the database
// (the document collection "channels" of its tenant), brought up again at every start
//
// A Channel from the configuration file is not stored: it is made from the file at every start, as
// before, and the API does not change it (409). The two live side by side (doc/bridge-channels.md).
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode
#include "corJsonld/CorLdContext.h"                   // CorLdContext
#include "corBridge/BridgeDriver.h"                   // BridgeChannelKind, BridgeDirection

#include "bridge/Channel.h"                           // Channel, ChannelRetention
#include "db/Tenant.h"                                // Tenant



// -----------------------------------------------------------------------------
//
// ChannelSpec - what a Channel is made of, as a body or a stored document says it
//
// Every string points into the tree it was read from (or the request's allocator): valid while that is.
// entityType and attrName are EXPANDED.
//
typedef struct ChannelSpec
{
  const char*        id;
  const char*        bridgeName;                      // the plugin's alias - bridgeId "urn:ngsi-ld:ContextBridge:<alias>"
  const char*        endpoint;                        // channelTarget
  BridgeChannelKind  kind;
  BridgeDirection    direction;
  ChannelRetention   retention;
  const char*        entityId;
  const char*        entityType;
  const char*        attrName;
  CorNode*           infoP;                           // channelInfo, NULL: none
  CorNode*           notificationP;                   // notification (actions only), NULL: none
} ChannelSpec;



// -----------------------------------------------------------------------------
//
// channelSpecFrom - a Channel's spec from a body (contextP: its @context, the names expanded with it) or a
// stored document (contextP NULL: the names are expanded already)
//
// baseP NULL: a whole Channel (POST, a stored document) - id, type, bridgeId, channelTarget, entity and
// entityAttribute mandatory. baseP set: a PATCH - the members present replace baseP's, id and type may be
// left out (and must not change).
//
// false with the reason in why (a 400's detail)
//
extern bool channelSpecFrom(CorNode* bodyP, CorLdContext* contextP, ChannelSpec* baseP, ChannelSpec* specP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// channelDocOf - the document a spec is stored as (the names expanded), in corRest.kalloc
//
extern CorNode* channelDocOf(ChannelSpec* specP);



// -----------------------------------------------------------------------------
//
// channelSpecApply - a new Channel's channelInfo and notification (made by channelCreate/channelReplace)
//
// false with the reason in why: the shape of either is wrong - checked by channelSpecFrom already
//
extern bool channelSpecApply(Channel* channelP, ChannelSpec* specP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// channelStoredLoad - every tenant's stored Channels into the cache, at startup, before the bridges start
// (they hand every Channel of the cache over); the number loaded
//
// A stored Channel that cannot be made - its endpoint or its attribute a configuration-file Channel's,
// a document that does not read - is left out, and said: a stored object never stops a start.
//
extern int channelStoredLoad(void);

#endif  // BRIDGE_CHANNELAPI_H_
