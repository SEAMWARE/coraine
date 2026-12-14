#ifndef BRIDGE_DATACHANNELAPI_H_
#define BRIDGE_DATACHANNELAPI_H_

//
// FILE            dataChannelApi.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DataChannel CRUD - a DataChannel created over the API (POST /ngsi-ld/ex/v1/dataChannels), stored in the
// database (the document collection "dataChannels" of its tenant), brought up again at every start
//
// A DataChannel from the configuration file is not stored: it is made from the file at every start, as
// before, and the API does not change it (409). The two live side by side, as Channels do.
//
// Its id is its bridge's and its endpoint's - urn:ngsi-ld:DataChannel:<bridge>:<endpoint> - so neither can be
// PATCHed: a DataChannel on another endpoint is another DataChannel.
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode
#include "corJsonld/CorLdContext.h"                   // CorLdContext

#include "bridge/DataChannel.h"                       // DataChannel
#include "corBridge/BridgeDriver.h"                   // BridgeDirection



// -----------------------------------------------------------------------------
//
// DataChannelSpec - what a DataChannel is made of, as a body or a stored document says it
//
// Every string and node points into the tree it was read from (or the request's allocator): valid while that
// is. The names in entitiesP (entity types, attribute names) are EXPANDED.
//
typedef struct DataChannelSpec
{
  const char*  id;                                    // urn:ngsi-ld:DataChannel:<bridge>:<endpoint>
  const char*  bridgeName;                            // the plugin's alias - bridgeId "urn:ngsi-ld:ContextBridge:<alias>"
  const char*  endpoint;                              // channelTarget
  CorNode*     entitiesP;                             // recordEntities - the mapping (RecordMap.h's "entities")
  const char*  idEncoding;                            // "merge" | "percent", NULL: merge
  const char*  otherColumns;                          // "none" | "property", NULL: the bridge's default
  const char*  direction;                             // "in" | "both", NULL: in
  CorNode*     infoP;                                 // channelInfo, NULL: none
} DataChannelSpec;



// -----------------------------------------------------------------------------
//
// dataChannelSpecFrom - a DataChannel's spec from a body (contextP: its @context, the mapping's names expanded
// with it) or a stored document (contextP NULL: expanded already)
//
// baseP NULL: a whole DataChannel (POST, a stored document) - type, bridgeId, channelTarget and recordEntities
// mandatory, id optional (it must be the one bridgeId and channelTarget make). baseP set: a PATCH - the
// members present replace baseP's; id, type, bridgeId and channelTarget may be left out, and must not change.
//
// false with the reason in why (a 400's detail)
//
extern bool dataChannelSpecFrom(CorNode* bodyP, CorLdContext* contextP, DataChannelSpec* baseP, DataChannelSpec* specP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// dataChannelSpecMake - what dataChannelCreate/dataChannelReplace take: the mapping, the direction, the
// channelInfo text (both malloc'd: recordMapFree, free)
//
// false with the reason in why: the mapping does not read (RecordMap.h), "both" without ids that read back, ...
//
extern bool dataChannelSpecMake(DataChannelSpec* specP, RecordMap** mapPP, BridgeDirection* directionP, char** infoP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// dataChannelDocOf - the document a spec is stored as (the names expanded, otherColumns said), in corRest.kalloc
//
extern CorNode* dataChannelDocOf(DataChannelSpec* specP);



// -----------------------------------------------------------------------------
//
// dataChannelStoredLoad - every tenant's stored DataChannels into the cache, at startup, before the bridges
// start (they hand every DataChannel of the cache over); the number loaded
//
// A stored DataChannel that cannot be made - its endpoint a configuration-file Channel's or DataChannel's, a
// document that does not read - is left out, and said: a stored object never stops a start.
//
extern int dataChannelStoredLoad(void);

#endif  // BRIDGE_DATACHANNELAPI_H_
