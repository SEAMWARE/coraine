#ifndef BRIDGE_ASSETMAP_PARSE_H_
#define BRIDGE_ASSETMAP_PARSE_H_

//
// FILE            assetMap.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool

#include "corAlloc/CorAlloc.h"                        // CorAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corJsonld/CorLdContext.h"                   // CorLdContext

#include "bridge/AssetMap.h"                          // AssetMap



// -----------------------------------------------------------------------------
//
// assetMapParse - an "assetChannels" entry as an AssetMap; NULL with *whyP saying why
//
extern AssetMap* assetMapParse(CorNode* entryP, const char** whyP);



// -----------------------------------------------------------------------------
//
// assetMapFree -
//
extern void assetMapFree(AssetMap* mapP);



// -----------------------------------------------------------------------------
//
// assetMapNames - the entity types an "entities" array of rules names (each rule's "type"), expanded with
// contextP (expand: a body, POST/PATCH /assetChannels) or compacted with it (GET); "natural" has none
//
// The new strings are in kaP. Nothing when entitiesP or contextP is NULL.
//
extern void assetMapNames(CorNode* entitiesP, CorLdContext* contextP, bool expand, CorAlloc* kaP);

#endif  // BRIDGE_ASSETMAP_PARSE_H_
