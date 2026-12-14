#ifndef BRIDGE_BRIDGEAPI_H_
#define BRIDGE_BRIDGEAPI_H_

//
// FILE            bridgeApi.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// A Bridge over the API (POST/PATCH /ngsi-ld/ex/v1/bridges, COR_FEATURE_BRIDGE_CRUD) - the body read, the
// document stored, the stored ones brought back at startup
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode
#include "corJsonld/CorLdContext.h"                   // CorLdContext

#include "bridge/bridgeInstance.h"                    // BridgeInstance



// -----------------------------------------------------------------------------
//
// BridgeSpec - a Bridge's body, read: pointers into the request tree
//
typedef struct BridgeSpec
{
  const char*  id;                                    // urn:ngsi-ld:ContextBridge:<alias>
  const char*  alias;                                 // what id ends in
  const char*  plugin;                                // the plugin's name
  CorNode*     optionsP;                              // bridgeOptions - an object; NULL: none given
} BridgeSpec;



// -----------------------------------------------------------------------------
//
// bridgeSpecFrom - a Bridge body read into *specP; false with why set when it is not one
//
// baseP NULL: a POST - id and plugin are mandatory. baseP given: a PATCH of that Bridge - only bridgeOptions is
// changed; id, type and plugin, when given, must be what the Bridge has. contextP: the request's, to say an unknown
// member as the user wrote it; NULL for a stored document.
//
extern bool bridgeSpecFrom(CorNode* bodyP, CorLdContext* contextP, BridgeInstance* baseP, BridgeSpec* specP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// bridgeOptionsText - bridgeOptions as the JSON text the plugin is given (malloc); "{}" for none. NULL: out of memory
//
extern char* bridgeOptionsText(CorNode* optionsP);



// -----------------------------------------------------------------------------
//
// bridgeDocOf - the document stored for a Bridge: { id, type, plugin, bridgeOptions }, in the request's allocator
//
extern CorNode* bridgeDocOf(const char* id, const char* plugin, CorNode* optionsP);



// -----------------------------------------------------------------------------
//
// bridgeStoredLoad - the stored Bridges into the list, at startup, BEFORE any channel is made (a channel's
// Bridge must be known for it to be available) - not up: bridgesInit brings them up after the plugins' init()
//
// Bridges are the broker's, not a tenant's: they are kept in the default tenant's "bridges".
//
extern int bridgeStoredLoad(void);

#endif  // BRIDGE_BRIDGEAPI_H_
