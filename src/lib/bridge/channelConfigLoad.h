#ifndef BRIDGE_CHANNELCONFIGLOAD_H_
#define BRIDGE_CHANNELCONFIGLOAD_H_

//
// FILE            channelConfigLoad.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdbool.h>                                  // bool

#include "corAlloc/CorAlloc.h"                        // CorAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corBridge/BridgeDriver.h"                   // BridgeDirection

#include "db/Tenant.h"                                // Tenant
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/RecordMap.h"                         // RecordMap, RecordOther
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetMap.h"                          // AssetMap
#endif



// -----------------------------------------------------------------------------
//
// channelConfigLoad - create Channels from a bridge configuration file
//
// For every loaded bridge plugin, reads <alias>.ngsild.topics from the file and
// creates one Channel per entry.
//
// The file's shape is fixed by deployments that already use it, so it is read
// as it stands rather than reshaped:
//
//   {
//     "dds": {
//       "ddsmodule": { ...the transport's own settings, not read here... },
//       "ngsild": {
//         "topics": {
//           "rt/pose": { "entityId": "urn:...", "entityType": "Robot", "attribute": "pose" }
//         }
//       }
//     }
//   }
//
// The top-level key is the bridge alias, which is what makes one file able to
// describe several transports without the format changing.
//
// @param path       the file. NULL means the default location, whose absence is
//                   not an error - a bridge may need no configuration at all.
// @param explicitly true when the path came from the command line, which makes
//                   an unreadable file fatal rather than merely absent.
// @param tenantP    the tenant these Channels write into.
//
// @return the number of Channels created, or -1 if the file could not be used.
//
// ⚠ Does not return on a malformed file: a duplicate endpoint or a collision on
// a target attribute ends startup. See the note in the .c on why those two are
// fatal while an incomplete entry is only skipped.
//
extern int channelConfigLoad(const char* path, bool explicitly, Tenant* tenantP);



// -----------------------------------------------------------------------------
//
// channelConfigPath - the bridge configuration file the broker reads: path, or the default location
//                     when path is NULL and a file is there; NULL when there is none
//
// What each bridge's init() is given, so that a plugin reads its own settings from the same file the
// Channels came from.
//
extern const char* channelConfigPath(const char* path);


// -----------------------------------------------------------------------------
//
// channelInfoText - a "channelInfo" (an array of {"key": string, "value": string}), checked, as the JSON
// text a plugin is given: malloc'd; NULL with *okP true when infoP is NULL; NULL with *okP false and the
// reason in why when its shape is wrong
//
extern char* channelInfoText(CorNode* infoP, bool* okP, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// notificationParse - a default goal endpoint, { "endpoint": { "uri": http(s), "accept": ... } }: true with
// *uriP and *acceptP (NULL: application/json) pointing into notificationP; false with the reason in why
//
extern bool notificationParse(CorNode* notificationP, const char** uriP, const char** acceptP, char* why, int whySize);

#if COR_FEATURE_DATA_CHANNELS
// -----------------------------------------------------------------------------
//
// dataChannelEntryParse - a DataChannel's entry, { "entities", "idEncoding", "otherColumns", "channelDirection",
// "channelInfo" }: its mapping (*mapPP, recordMapFree), its direction and its channelInfo as the text a plugin
// is given (*infoP, malloc'd, NULL for none)
//
// The configuration file's entries and the API's (POST/PATCH /ngsi-ld/ex/v1/dataChannels) are read here, the
// same way. An entry without "otherColumns" takes otherColumnsDefault.
//
// false with the reason in why; nothing to free then
//
extern bool dataChannelEntryParse
(
  CorNode*          entryP,
  RecordOther       otherColumnsDefault,
  CorAlloc*         kaP,
  RecordMap**       mapPP,
  BridgeDirection*  directionP,
  char**            infoP,
  char*             why,
  int               whySize
);



// -----------------------------------------------------------------------------
//
// dataChannelOtherDefault - the bridge's "otherColumns" (ngsild of the configuration file), the default of its
// DataChannels; RecordOtherNone when it says none
//
extern RecordOther dataChannelOtherDefault(const char* alias);
#endif



#if COR_FEATURE_ASSET_CHANNELS
// -----------------------------------------------------------------------------
//
// assetChannelEntryParse - an AssetChannel's entry, { "entities", "attributeLayout", "channelDirection",
// "channelInfo" }: its mapping (*mapPP, assetMapFree), its direction and its channelInfo as the text a plugin is
// given (*infoP, malloc'd, NULL for none)
//
// The configuration file's entries and the API's (POST/PATCH /ngsi-ld/ex/v1/assetChannels) are read here, the
// same way. false with the reason in why; nothing to free then
//
extern bool assetChannelEntryParse(CorNode* entryP, AssetMap** mapPP, BridgeDirection* directionP, char** infoP, char* why, int whySize);
#endif

#endif  // BRIDGE_CHANNELCONFIGLOAD_H_
