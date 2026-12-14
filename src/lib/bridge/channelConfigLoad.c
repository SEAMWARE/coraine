//
// FILE            channelConfigLoad.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdbool.h>                                  // bool
#include <ctype.h>                                    // toupper
#include <string.h>                                   // strcmp
#include <stdio.h>                                    // fopen, fread, fclose
#include <stdlib.h>                                   // malloc, free
#include <unistd.h>                                   // access, R_OK

#include "corAlloc/CorAlloc.h"                        // CorAlloc
#include "corAlloc/corAllocBufferInit.h"              // corAllocBufferInit
#include "corAlloc/corAllocBufferReset.h"             // corAllocBufferReset
#include "corJson/corJsonRenderSize.h"                  // corJsonFastRenderSize
#include "corJson/corJsonRender.h"                      // corJsonFastRender
#include "corJson/CorJson.h"                          // CorJson
#include "corJson/corJsonCreate.h"                    // corJsonCreate
#include "corJson/corJsonParse.h"                     // corJsonParse
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeBuilder.h"                   // corTreeBoolean
#include "corTree/CorNode.h"                          // CorNode
#include "corLog/corLog.h"                            // COR_W, COR_X, COR_T

#include "corJsonld/corLdInit.h"                      // corLdCoreContext
#include "corNgsild/CorNgsild.h"                      // ldDefaultContext
#include "corJsonld/corLdExpand.h"                    // corLdExpand

#include "corBridge/BridgeDriver.h"                   // BridgeDriver, bridges, bridgeCount

#include "bridge/Channel.h"                           // Channel
#include "bridge/channelCache.h"                      // channelCreate, CHANNEL_*
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/RecordMap.h"                         // RecordMap
#include "bridge/recordMap.h"                         // recordMapParse, recordMapFree, recordOtherParse
#include "bridge/dataChannelCache.h"                  // dataChannelCreate, dataChannelLookup, dataChannelDirectionSet
#if COR_FEATURE_CHANNEL_WRITE_BACK && COR_FEATURE_DATA_CHANNELS
#include "bridge/dataChannelWriteBack.h"              // dataChannelWriteBackTemplateOk
#endif
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetMap.h"                          // AssetMap
#include "bridge/assetMap.h"                          // assetMapParse, assetMapFree
#include "bridge/assetChannelCache.h"                 // assetChannelCreate, assetChannelLookup, assetChannelDirectionSet
#endif
#include "bridge/bridgeDefaultEntity.h"               // bridgeDefaultEntitySet
#include "bridge/bridgeGoal.h"                        // bridgeGoalNotifyDefaultSet
#include "bridge/bridgeServiceSync.h"                 // bridgeSyncTimeoutFromConfig
#include "bridge/channelConfigLoad.h"                 // Own interface
#include "coraineTraceLevels.h"                       // CtBridge



// -----------------------------------------------------------------------------
//
// channelConfigDefault - where the file lives when nobody says
//
// bridges.json in the installation's etc directory: /opt/seamware/etc, or the directory the
// environment variable SEAMWARE_ETC_DIR names - as SEAMWARE_PLUGIN_DIR moves /opt/seamware/plugins.
// Read here, outside the option mechanism: CORAINE_BRIDGECONFIG is --bridgeConfig, a file NAMED
// (fatal when missing); this moves the file looked for by default (no file there, no Channels).
//
static const char* channelConfigDefault(void)
{
  static char  path[1024];
  const char*  etcDir = getenv("SEAMWARE_ETC_DIR");

  if ((etcDir == NULL) || (*etcDir == 0))
    etcDir = "/opt/seamware/etc";

  snprintf(path, sizeof(path), "%s/bridges.json", etcDir);
  return path;
}



// -----------------------------------------------------------------------------
//
// stringMember - a string-valued member, or NULL
//
static const char* stringMember(CorNode* objectP, const char* name)
{
  CorNode* nodeP = corTreeLookup(objectP, name);

  if ((nodeP == NULL) || (nodeP->type != CorString) || (nodeP->value.s == NULL) || (nodeP->value.s[0] == 0))
    return NULL;

  return nodeP->value.s;
}



// -----------------------------------------------------------------------------
//
// channelInfoText - an entry's "channelInfo", checked, as the JSON text the plugin is given
//
// What the transport needs to know ABOUT the endpoint - how to read it, how to carry it - as NGSI-LD's
// receiverInfo is for a notification endpoint: an array of {"key": "...", "value": "..."}, both strings.
// The broker checks the shape and never a key; which keys mean something is the plugin's business.
//
// Returns the malloc'd text, or NULL with *okP false and the reason in why when the shape is wrong.
// No "channelInfo" at all: NULL, *okP true.
//
char* channelInfoText(CorNode* infoP, bool* okP, char* why, int whySize)
{
  *okP = true;

  if (infoP == NULL)
    return NULL;

  if (infoP->type != CorArray)
  {
    snprintf(why, whySize, "'channelInfo' must be an array of {\"key\", \"value\"}");
    *okP = false;
    return NULL;
  }

  for (CorNode* pairP = infoP->value.head; pairP != NULL; pairP = pairP->next)
  {
    CorNode* keyP   = (pairP->type == CorObject) ? corTreeLookup(pairP, "key")   : NULL;
    CorNode* valueP = (pairP->type == CorObject) ? corTreeLookup(pairP, "value") : NULL;

    if ((keyP == NULL) || (keyP->type != CorString) || (valueP == NULL) || (valueP->type != CorString))
    {
      snprintf(why, whySize, "every 'channelInfo' item is {\"key\": string, \"value\": string}");
      *okP = false;
      return NULL;
    }
  }

  //
  // Rendered detached - corJsonFastRender follows the sibling chain and renders a name
  //
  char*    name = infoP->name;
  CorNode* next = infoP->next;

  infoP->name = NULL;
  infoP->next = NULL;

  int   size = corJsonFastRenderSize(infoP);
  char* text = (char*) malloc(size + 1);

  if (text != NULL)
    corJsonFastRender(infoP, text);

  infoP->name = name;
  infoP->next = next;

  return text;
}



// -----------------------------------------------------------------------------
//
// notificationParse - a default goal endpoint: { "endpoint": { "uri": ..., "accept": ... } }
//
// The subscription's own shape, so nothing new to learn and nothing to mint.
// Only http(s) - a goal's events go out as an HTTP notification - and accept
// application/json (the default) or application/ld+json.
//
// A default that cannot be used is WARNED ABOUT AND IGNORED, as an incomplete
// Channel entry is: its goals then fall back to the next default, or are polled,
// and a working deployment is not refused a start over where it notifies.
//
// @return true with *uriP (and *acceptP, NULL for the default) set; false with the reason in why
//
bool notificationParse(CorNode* notificationP, const char** uriP, const char** acceptP, char* why, int whySize)
{
  CorNode*    endpointP = (notificationP->type == CorObject) ? corTreeLookup(notificationP, "endpoint") : NULL;
  const char* uri       = ((endpointP != NULL) && (endpointP->type == CorObject)) ? stringMember(endpointP, "uri")   : NULL;
  const char* accept    = ((endpointP != NULL) && (endpointP->type == CorObject)) ? stringMember(endpointP, "accept") : NULL;

  if ((uri == NULL) || ((strncmp(uri, "http://", 7) != 0) && (strncmp(uri, "https://", 8) != 0)))
  {
    snprintf(why, whySize, "notification.endpoint.uri must be an http(s) URL");
    return false;
  }

  if ((accept != NULL) && (strcmp(accept, "application/json") != 0) && (strcmp(accept, "application/ld+json") != 0))
  {
    snprintf(why, whySize, "notification.endpoint.accept '%s' is neither application/json nor application/ld+json", accept);
    return false;
  }

  *uriP    = uri;
  *acceptP = accept;

  return true;
}



// -----------------------------------------------------------------------------
//
// channelsLoad - one section of one bridge's configuration
//
// The topics, services and actions sections are the same three fields per
// entry - the endpoint's name, and the entity attribute it is bound to - and
// they differ only in what KIND of Channel they make and which way it faces.
// Those are parameters, not a reason for a second copy of this loop.
//
// Returns the number of Channels created. Does not return at all on a
// collision, which is deliberate - see channelConfigLoad below.
//
static int channelsLoad(const char*        alias,
                        CorNode*           sectionP,
                        BridgeChannelKind  kind,
                        BridgeDirection    direction,
                        Tenant*            tenantP,
                        CorAlloc*          kaP)
{
  int created = 0;

  for (CorNode* entryP = sectionP->value.head; entryP != NULL; entryP = entryP->next)
  {
    const char* endpoint = entryP->name;

    if (entryP->type != CorObject)
    {
      COR_W("bridge '%s': entry '%s' is not an object - skipped", alias, endpoint);
      continue;
    }

    const char* entityId   = stringMember(entryP, "entityId");
    const char* entityType = stringMember(entryP, "entityType");
    const char* attribute  = stringMember(entryP, "attribute");

    //
    // An incomplete entry is WARNED ABOUT AND SKIPPED, not fatal.
    //
    // This is the one place the file's existing behaviour is kept as it is. A
    // half-written entry has always been ignored, deployments have files
    // carrying them, and a broker that refused to start over one would break
    // installations that are working today. A duplicate is a different matter
    // (below): it has never worked either, but nothing can be relying on it,
    // because the second entry was never reached.
    //
    if ((entityId == NULL) || (entityType == NULL) || (attribute == NULL))
    {
      COR_W("bridge '%s': endpoint '%s' is incomplete (entityId: %s, entityType: %s, attribute: %s) - skipped",
            alias, endpoint,
            (entityId   != NULL) ? entityId   : "-",
            (entityType != NULL) ? entityType : "-",
            (attribute  != NULL) ? attribute  : "-");
      continue;
    }

    //
    // Expanded ONCE, here, and not on every arriving sample.
    //
    // The file names attributes and types the short way, and everything past
    // this point - the store, subscription matching, the temporal record -
    // works in expanded names. The file carries no @context of its own, so the
    // core context is the whole of it, which for an ordinary name means @vocab.
    //
    // Note the return value is used rather than the CorLdItem: a term's own id
    // is not to be trusted on the core context.
    //
    // ⭐ ldDefaultContext, not corLdCoreContext. The file carries no @context
    // of its own and there is no request behind this - so if the deployment
    // was given a default user context, THAT is the user context here. The
    // mapping tool that writes this file writes that context beside it, and
    // the short names in one are terms of the other; expanding them with core
    // would give every one of them an @vocab IRI instead, and the same short
    // name arriving over HTTP would then land on a different attribute.
    //
    CorLdContext* ctxP           = ldDefaultContext(kaP);
    char*         attrExpanded   = corLdExpand(ctxP, attribute,  kaP, NULL, NULL);
    char*         typeExpanded   = corLdExpand(ctxP, entityType, kaP, NULL, NULL);

    if ((attrExpanded == NULL) || (typeExpanded == NULL))
    {
      COR_W("bridge '%s': endpoint '%s' - cannot expand '%s'/'%s' - skipped", alias, endpoint, entityType, attribute);
      continue;
    }

    bool  infoOk;
    char  infoWhy[160];
    char* info = channelInfoText(corTreeLookup(entryP, "channelInfo"), &infoOk, infoWhy, sizeof(infoWhy));

    if (infoOk == false)
    {
      COR_W("bridge '%s': endpoint '%s' - %s - skipped", alias, endpoint, infoWhy);
      continue;
    }

    Channel* clashP = NULL;

    //
    // Defaults, which are the loader's real work - the file names three things
    // per entry and a Channel has seven.
    //
    //   kind      whichever section this is
    //   direction both for a topic - a value arriving is stored, and a value
    //                  written locally goes back out on the same endpoint.
    //                  OUT for a service: the broker asks, and is never asked.
    //   retention mirror  - the broker holds what crosses. A Channel that held
    //                       nothing would be a relay, which this file has no
    //                       way of asking for.
    //
    int r = channelCreate(NULL,                       // no stored id: this Channel came from a file
                          alias,
                          endpoint,
                          kind,
                          direction,
                          ChannelRetentionMirror,
                          tenantP,
                          entityId,
                          typeExpanded,
                          attrExpanded,
                          &clashP);

    //
    // Only the attribute AS WRITTEN is named. The Channel already holding the
    // endpoint carries its attribute expanded, and printing one of each in the
    // same sentence reads like two unrelated problems to whoever has to fix it.
    //
    if (r == CHANNEL_DUP_ENDPOINT)
      COR_X(1, "bridge '%s': endpoint '%s' appears twice in the configuration - the second entry (%s/%s) could never be reached, the first already claims it",
            alias, endpoint, entityId, attribute);

    if (r == CHANNEL_BAD_INPUT)
      COR_X(1, "bridge '%s': endpoint '%s' is not a usable endpoint name", alias, endpoint);

    if (r == CHANNEL_DUP_TARGET)
      COR_X(1, "bridge '%s': endpoints '%s' and '%s' both write %s/%s - they would race, and the value would depend on which arrived last",
            alias, clashP->endpoint, endpoint, entityId, attribute);

    if (r != CHANNEL_OK)
      COR_X(1, "bridge '%s': endpoint '%s' could not be added (%d)", alias, endpoint, r);

    if (info != NULL)
    {
      Channel* chP = channelLookup(alias, endpoint);

      if (chP != NULL)
        chP->info = info;
      else
        free(info);
    }

    //
    // An action's default goal endpoint - where a goal that names none of its
    // own is notified. Only goals are notified this way: on a topic or a
    // service it would mean nothing, and saying so beats silently dropping it.
    //
    CorNode* notificationP = corTreeLookup(entryP, "notification");

    if ((notificationP != NULL) && (kind != BridgeChannelAction))
      COR_W("bridge '%s': endpoint '%s' - 'notification' is for actions only - ignored", alias, endpoint);
    else if (notificationP != NULL)
    {
      const char* uri    = NULL;
      const char* accept = NULL;
      Channel*    chP    = channelLookup(alias, endpoint);
      char        why[160];

      if (notificationParse(notificationP, &uri, &accept, why, sizeof(why)) == false)
        COR_W("bridge '%s': endpoint '%s' - %s - ignored", alias, endpoint, why);
      else if (chP != NULL)
      {
        chP->notifyUri    = strdup(uri);
        chP->notifyAccept = (accept != NULL) ? strdup(accept) : NULL;
      }
    }

    ++created;
  }

  return created;
}



#if COR_FEATURE_DATA_CHANNELS
// -----------------------------------------------------------------------------
//
// OtherDefault - a bridge's "otherColumns", the default of its DataChannels: kept for the ones made over the
// API later (dataChannelOtherDefault)
//
typedef struct OtherDefault
{
  char*                 alias;
  RecordOther           otherColumns;
  struct OtherDefault*  next;
} OtherDefault;

static OtherDefault* otherDefaultList = NULL;         // written at start only



// -----------------------------------------------------------------------------
//
// dataChannelOtherDefault - see channelConfigLoad.h
//
RecordOther dataChannelOtherDefault(const char* alias)
{
  for (OtherDefault* odP = otherDefaultList; odP != NULL; odP = odP->next)
  {
    if (strcmp(odP->alias, alias) == 0)
      return odP->otherColumns;
  }

  return RecordOtherNone;
}



// -----------------------------------------------------------------------------
//
// dataChannelEntryParse - see channelConfigLoad.h
//
bool dataChannelEntryParse
(
  CorNode*          entryP,
  RecordOther       otherColumnsDefault,
  CorAlloc*         kaP,
  RecordMap**       mapPP,
  BridgeDirection*  directionP,
  char**            infoP,
  char*             why,
  int               whySize
)
{
  const char* mapWhy = NULL;
  RecordMap*  mapP   = recordMapParse(entryP, kaP, &mapWhy);

  *mapPP = NULL;
  *infoP = NULL;

  if (mapP == NULL)
  {
    snprintf(why, whySize, "%s", (mapWhy != NULL) ? mapWhy : "?");
    return false;
  }

  if (mapP->otherColumns == RecordOtherUnset)
    mapP->otherColumns = (otherColumnsDefault != RecordOtherUnset) ? otherColumnsDefault : RecordOtherNone;

  //
  // channelDirection - "in" (the default) or "both": a client's write to what it maps goes to the device
  // first. Both needs ids that read back: percent, and no two placeholders side by side
  //
  BridgeDirection direction  = BridgeDirectionIn;
  CorNode*        directionNodeP = corTreeLookup(entryP, "channelDirection");

  if (directionNodeP != NULL)
  {
    const char* bad = NULL;

    if ((directionNodeP->type != CorString) || ((strcmp(directionNodeP->value.s, "in") != 0) && (strcmp(directionNodeP->value.s, "both") != 0)))
      bad = "'channelDirection' is \"in\" or \"both\"";
    else if (strcmp(directionNodeP->value.s, "both") == 0)
    {
#if COR_FEATURE_CHANNEL_WRITE_BACK
      direction = BridgeDirectionBoth;

      if (mapP->idEncoding != RecordIdPercent)
        bad = "'channelDirection' \"both\" needs \"idEncoding\": \"percent\" - a merged id does not read back";

      for (RecordEntity* eP = mapP->entities; (eP != NULL) && (bad == NULL); eP = eP->next)
        bad = dataChannelWriteBackTemplateOk(eP->id);
#else
      bad = "'channelDirection' \"both\" - write-back is not in this build (COR_FEATURE_CHANNEL_WRITE_BACK)";
#endif
    }

    if (bad != NULL)
    {
      snprintf(why, whySize, "%s", bad);
      recordMapFree(mapP);
      return false;
    }
  }

  bool  infoOk;
  char* info = channelInfoText(corTreeLookup(entryP, "channelInfo"), &infoOk, why, whySize);

  if (infoOk == false)
  {
    recordMapFree(mapP);
    return false;
  }

  *mapPP      = mapP;
  *directionP = direction;
  *infoP      = info;

  return true;
}



// -----------------------------------------------------------------------------
//
// dataChannelsLoad - a bridge's "dataChannels" section: one DataChannel (DataChannel.h) per endpoint
//
//   "dataChannels": { "<endpoint>": { "entities": [ ... ], "idEncoding": "merge", "channelDirection": "in", "channelInfo": [ ... ] } }
//
// What "entities", "idEncoding" and "otherColumns" say is RecordMap.h's; an entry without "otherColumns"
// takes the bridge's (otherColumnsDefault). An entry that cannot be used is warned about and skipped, as an
// incomplete topic is; an endpoint that is also a Channel's, or named twice, is fatal, as it is for topics.
//
static int dataChannelsLoad(const char* alias, CorNode* sectionP, RecordOther otherColumnsDefault, Tenant* tenantP, CorAlloc* kaP)
{
  if (sectionP->type != CorObject)
  {
    COR_W("bridge '%s': 'dataChannels' is not an object (one member per endpoint) - no DataChannels", alias);
    return 0;
  }

  int created = 0;

  for (CorNode* entryP = sectionP->value.head; entryP != NULL; entryP = entryP->next)
  {
    const char*     endpoint = entryP->name;
    char            why[256];
    RecordMap*      mapP;
    BridgeDirection direction;
    char*           info;

    if (dataChannelEntryParse(entryP, otherColumnsDefault, kaP, &mapP, &direction, &info, why, sizeof(why)) == false)
    {
      COR_W("bridge '%s': DataChannel '%s' - %s - skipped", alias, endpoint, why);
      continue;
    }

    DataChannel* dcP = NULL;
    int          r   = dataChannelCreate(alias, endpoint, tenantP, mapP, info, &dcP);

    if (r == CHANNEL_DUP_ENDPOINT)
      COR_X(1, "bridge '%s': endpoint '%s' appears twice in the configuration - the DataChannel could never be reached, a Channel or DataChannel already claims it",
            alias, endpoint);

    if (r == CHANNEL_BAD_INPUT)
      COR_X(1, "bridge '%s': endpoint '%s' is not a usable endpoint name", alias, endpoint);

    if (r != CHANNEL_OK)
      COR_X(1, "bridge '%s': DataChannel '%s' could not be added (%d)", alias, endpoint, r);

#if COR_FEATURE_CHANNEL_WRITE_BACK
    dataChannelDirectionSet(dcP, direction);
#else
    (void) direction;
#endif

    ++created;
  }

  return created;
}
#endif



#if COR_FEATURE_ASSET_CHANNELS
// -----------------------------------------------------------------------------
//
// assetChannelEntryParse - see channelConfigLoad.h
//
bool assetChannelEntryParse(CorNode* entryP, AssetMap** mapPP, BridgeDirection* directionP, char** infoP, char* why, int whySize)
{
  const char* mapWhy = NULL;
  AssetMap*   mapP   = assetMapParse(entryP, &mapWhy);

  *mapPP      = NULL;
  *infoP      = NULL;
  *directionP = BridgeDirectionIn;

  if (mapP == NULL)
  {
    snprintf(why, whySize, "%s", (mapWhy != NULL) ? mapWhy : "?");
    return false;
  }

  //
  // channelDirection - "in" (the default) or "both": a client's write to an attribute made from a node goes to
  // that node first
  //
  CorNode* directionNodeP = corTreeLookup(entryP, "channelDirection");

  if (directionNodeP != NULL)
  {
    if ((directionNodeP->type != CorString) || ((strcmp(directionNodeP->value.s, "in") != 0) && (strcmp(directionNodeP->value.s, "both") != 0)))
    {
      snprintf(why, whySize, "'channelDirection' is \"in\" or \"both\"");
      assetMapFree(mapP);
      return false;
    }

    if (strcmp(directionNodeP->value.s, "both") == 0)
    {
#if COR_FEATURE_CHANNEL_WRITE_BACK
      *directionP = BridgeDirectionBoth;
#else
      snprintf(why, whySize, "'channelDirection' \"both\" - write-back is not in this build (COR_FEATURE_CHANNEL_WRITE_BACK)");
      assetMapFree(mapP);
      return false;
#endif
    }
  }

  bool  infoOk;
  char* info = channelInfoText(corTreeLookup(entryP, "channelInfo"), &infoOk, why, whySize);

  if (infoOk == false)
  {
    assetMapFree(mapP);
    return false;
  }

  *mapPP = mapP;
  *infoP = info;

  return true;
}



// -----------------------------------------------------------------------------
//
// assetChannelsLoad - a bridge's "assetChannels" section: one AssetChannel (AssetChannel.h) per endpoint
//
//   "assetChannels": { "<model root>": { "entities": "natural" | [ ... ], "attributeLayout": "attributes", "channelDirection": "in", "channelInfo": [ ... ] } }
//
// What "entities" and "attributeLayout" say is AssetMap.h's. An entry that cannot be used is warned about and
// skipped, as an incomplete topic is; an endpoint that is also a Channel's, or named twice, is fatal, as it
// is for topics.
//
static int assetChannelsLoad(const char* alias, CorNode* sectionP, Tenant* tenantP)
{
  if (sectionP->type != CorObject)
  {
    COR_W("bridge '%s': 'assetChannels' is not an object (one member per endpoint) - no AssetChannels", alias);
    return 0;
  }

  int created = 0;

  for (CorNode* entryP = sectionP->value.head; entryP != NULL; entryP = entryP->next)
  {
    const char*     endpoint = entryP->name;
    AssetMap*       mapP;
    BridgeDirection direction;
    char*           info;
    char            why[256];

    if (assetChannelEntryParse(entryP, &mapP, &direction, &info, why, sizeof(why)) == false)
    {
      COR_W("bridge '%s': AssetChannel '%s' - %s - skipped", alias, endpoint, why);
      continue;
    }

    AssetChannel* acP = NULL;
    int           r   = assetChannelCreate(alias, endpoint, tenantP, mapP, info, &acP);

    if (r == CHANNEL_DUP_ENDPOINT)
      COR_X(1, "bridge '%s': endpoint '%s' appears twice in the configuration - the AssetChannel could never be reached, a Channel, DataChannel or AssetChannel already claims it",
            alias, endpoint);

    if (r == CHANNEL_BAD_INPUT)
      COR_X(1, "bridge '%s': endpoint '%s' is not a usable endpoint name", alias, endpoint);

    if (r != CHANNEL_OK)
      COR_X(1, "bridge '%s': AssetChannel '%s' could not be added (%d)", alias, endpoint, r);

#if COR_FEATURE_CHANNEL_WRITE_BACK
    assetChannelDirectionSet(acP, direction);
#else
    (void) direction;
    (void) acP;
#endif

    ++created;
  }

  return created;
}
#endif



// -----------------------------------------------------------------------------
//
// defaultEntityLoad - one bridge's catch-all, if it asked for one
//
// "defaultEntity": true, or an object naming the id and/or the type. Anything
// else in that member is a file saying something this broker does not
// understand, which is warned about rather than guessed at.
//
static void defaultEntityLoad(const char* alias, CorNode* nodeP, Tenant* tenantP, CorAlloc* kaP)
{
  const char* entityId   = NULL;
  const char* entityType = NULL;

  if (nodeP->type == CorBoolean)
  {
    if (nodeP->value.b == false)
      return;
  }
  else if (nodeP->type == CorObject)
  {
    entityId   = stringMember(nodeP, "id");
    entityType = stringMember(nodeP, "type");
  }
  else
  {
    COR_W("bridge '%s': 'defaultEntity' is neither true/false nor an object - ignored", alias);
    return;
  }

  //
  // The alias uppercased, when the file did not say. "dds" becomes DDS, which
  // is the type the catch-all entity already carries elsewhere.
  //
  char derivedType[64];

  if (entityType == NULL)
  {
    size_t i = 0;

    for (; (alias[i] != 0) && (i < sizeof(derivedType) - 1); i++)
      derivedType[i] = toupper((unsigned char) alias[i]);
    derivedType[i] = 0;

    entityType = derivedType;
  }

  char* typeExpanded = corLdExpand(ldDefaultContext(kaP), entityType, kaP, NULL, NULL);

  if (typeExpanded == NULL)
  {
    COR_W("bridge '%s': cannot expand the defaultEntity type '%s' - no catch-all", alias, entityType);
    return;
  }

  if (bridgeDefaultEntitySet(alias, entityId, typeExpanded, tenantP) == false)
    COR_W("bridge '%s': the defaultEntity could not be set up - unclaimed endpoints will be dropped", alias);
}



// -----------------------------------------------------------------------------
//
// channelConfigPath -
//
const char* channelConfigPath(const char* path)
{
  if (path != NULL)
    return path;

  return (access(channelConfigDefault(), R_OK) == 0) ? channelConfigDefault() : NULL;
}



// -----------------------------------------------------------------------------
//
// channelConfigLoad -
//
int channelConfigLoad(const char* path, bool explicitly, Tenant* tenantP)
{
  if (path == NULL)
    path = channelConfigDefault();

  if (access(path, R_OK) != 0)
  {
    //
    // Asked for by name and not there: that is a mistake being made now, and
    // the person making it is at the keyboard. Found by default and not there
    // is not a mistake at all - a bridge may need no configuration.
    //
    if (explicitly == true)
      COR_X(1, "--bridgeConfig: cannot read '%s'", path);

    COR_T(CtBridge, "no bridge configuration at '%s' - no Channels from file", path);
    return 0;
  }

  //
  // fopen and not corFileRead: corFileRead takes a base and a relative path, and
  // given an empty base it does not resolve a plain relative path - so
  // --bridgeConfig etc/dds.json failed with "cannot read", one line after
  // access() had just said it was readable. Two answers about one file is worse
  // than either answer alone.
  //
  FILE* fP = fopen(path, "r");

  if (fP == NULL)
    COR_X(1, "cannot read the bridge configuration '%s'", path);

  fseek(fP, 0, SEEK_END);
  long fileSize = ftell(fP);
  fseek(fP, 0, SEEK_SET);

  if ((fileSize <= 0) || (fileSize > 4 * 1024 * 1024))
  {
    fclose(fP);
    COR_X(1, "the bridge configuration '%s' is empty or improbably large", path);
  }

  char* buf = (char*) malloc(fileSize + 1);

  if (buf == NULL)
  {
    fclose(fP);
    COR_X(1, "out of memory reading '%s'", path);
  }

  if (fread(buf, 1, (size_t) fileSize, fP) != (size_t) fileSize)
  {
    fclose(fP);
    free(buf);
    COR_X(1, "short read on the bridge configuration '%s'", path);
  }
  fclose(fP);
  buf[fileSize] = 0;

  //
  // A buffer of its own. Everything the cache keeps is copied into the
  // Channel, so nothing parsed here outlives this function, and the parse
  // does not have to share - or wait for - the broker's startup allocator.
  //
  char      kallocBuffer[8192];
  CorAlloc  kalloc;
  CorJson   corJson;

  corAllocBufferInit(&kalloc, kallocBuffer, sizeof(kallocBuffer), 8 * 1024, NULL, "bridge config");

  CorJson* corJsonP = corJsonCreate(&corJson, &kalloc);
  CorNode* treeP = corJsonParse(corJsonP, buf);

  //
  // A file that is there but unusable is always fatal. It was put there on
  // purpose, and carrying on without it means running a configuration nobody
  // wrote.
  //
  if (treeP == NULL)
  {
    corAllocBufferReset(&kalloc, true);
    free(buf);
    COR_X(1, "the bridge configuration '%s' is not valid JSON", path);
  }

  int total = 0;

  //
  // The top-level key is the bridge alias, so one file describes every
  // transport a deployment runs, and a bridge that is not loaded is simply not
  // looked for.
  //
  for (int i = 0; i < bridgeCount; i++)
  {
    const char* alias = bridges[i].alias;

    if (alias == NULL)
      continue;

    CorNode* bridgeP = corTreeLookup(treeP, alias);
    if (bridgeP == NULL)
      continue;

    CorNode* ngsildP = corTreeLookup(bridgeP, "ngsild");
    if (ngsildP == NULL)
    {
      COR_W("bridge '%s' is named in '%s' but has no 'ngsild' section - no Channels from it", alias, path);
      continue;
    }

    //
    // The Bridge's default goal endpoint - for a goal whose request and Channel
    // name none. One address for every action Channel of this Bridge.
    //
    CorNode* bridgeNotificationP = corTreeLookup(ngsildP, "notification");

    if (bridgeNotificationP != NULL)
    {
      const char* uri    = NULL;
      const char* accept = NULL;
      char        why[160];

      if (notificationParse(bridgeNotificationP, &uri, &accept, why, sizeof(why)) == true)
        bridgeGoalNotifyDefaultSet(alias, uri, accept);
      else
        COR_W("bridge '%s': its ngsild section - %s - ignored", alias, why);
    }

    //
    // syncTimeoutMs - Orion-LD's dds.ngsild.syncTimeoutMs, the one global of the
    // section besides typesDirectory (the plugin's). A positive integer.
    //
    CorNode* syncTimeoutP = corTreeLookup(ngsildP, "syncTimeoutMs");

    if (syncTimeoutP != NULL)
    {
      if ((syncTimeoutP->type == CorInt) && (syncTimeoutP->value.i > 0) && (syncTimeoutP->value.i <= 600000))
        bridgeSyncTimeoutFromConfig(alias, (int) syncTimeoutP->value.i);
      else
        COR_W("bridge '%s': 'syncTimeoutMs' must be an integer from 1 to 600000 - ignored", alias);
    }

    CorNode* topicsP = corTreeLookup(ngsildP, "topics");
    if (topicsP != NULL)
      total += channelsLoad(alias, topicsP, BridgeChannelTopic, BridgeDirectionBoth, tenantP, &kalloc);

    //
    // ⭐ A service Channel faces OUT, and that is the client-only boundary
    // written down in the one place a deployment could otherwise contradict it.
    // The broker invokes a service; nothing on the domain invokes the broker,
    // because a context broker has no way to compute an answer. A file that
    // asked for the opposite would be asking for something that cannot exist.
    //
    CorNode* servicesP = corTreeLookup(ngsildP, "services");
    if (servicesP != NULL)
      total += channelsLoad(alias, servicesP, BridgeChannelService, BridgeDirectionOut, tenantP, &kalloc);

    //
    // An action Channel faces OUT for the same reason: the broker sends goals,
    // it cannot run one. Whatever comes back - feedback, status, a result - is
    // the other half of a goal the broker sent, not a sample.
    //
    CorNode* actionsP = corTreeLookup(ngsildP, "actions");
    if (actionsP != NULL)
      total += channelsLoad(alias, actionsP, BridgeChannelAction, BridgeDirectionOut, tenantP, &kalloc);

    //
    // DataChannels - an endpoint whose samples are records, each made into entities. Not Channels: not
    // counted with them
    //
    CorNode* dataChannelsP = corTreeLookup(ngsildP, "dataChannels");
#if COR_FEATURE_DATA_CHANNELS
    //
    // The bridge's "otherColumns" - the default for its DataChannels: an IoT Agent's file says "property"
    // once, as iotagent-json keeps every key a device sends. Kept for the DataChannels made over the API
    //
    CorNode*    otherColumnsP = corTreeLookup(ngsildP, "otherColumns");
    const char* otherWhy      = NULL;
    RecordOther otherColumns  = recordOtherParse(otherColumnsP, &otherWhy);

    if (otherWhy != NULL)
      COR_W("bridge '%s': %s - ignored", alias, otherWhy);

    if (otherColumns != RecordOtherUnset)
    {
      OtherDefault* odP = (OtherDefault*) calloc(1, sizeof(OtherDefault));

      if ((odP != NULL) && ((odP->alias = strdup(alias)) != NULL))
      {
        odP->otherColumns = otherColumns;
        odP->next         = otherDefaultList;
        otherDefaultList  = odP;
      }
      else if (odP != NULL)
        free(odP);
    }

    if (dataChannelsP != NULL)
    {
      int dataChannels = dataChannelsLoad(alias, dataChannelsP, otherColumns, tenantP, &kalloc);

      if (dataChannels > 0)
        COR_I("bridge '%s': %d DataChannel%s configured", alias, dataChannels, (dataChannels == 1) ? "" : "s");
    }
#else
    if (dataChannelsP != NULL)
      COR_W("bridge '%s': 'dataChannels' - DataChannels are not in this build (COR_FEATURE_DATA_CHANNELS) - ignored", alias);
#endif

    //
    // AssetChannels - an endpoint whose samples are a model, made into a graph of entities. Not Channels: not
    // counted with them
    //
    CorNode* assetChannelsP = corTreeLookup(ngsildP, "assetChannels");
#if COR_FEATURE_ASSET_CHANNELS
    if (assetChannelsP != NULL)
    {
      int assetChannels = assetChannelsLoad(alias, assetChannelsP, tenantP);

      if (assetChannels > 0)
        COR_I("bridge '%s': %d AssetChannel%s configured", alias, assetChannels, (assetChannels == 1) ? "" : "s");
    }
#else
    if (assetChannelsP != NULL)
      COR_W("bridge '%s': 'assetChannels' - AssetChannels are not in this build (COR_FEATURE_ASSET_CHANNELS) - ignored", alias);
#endif

    //
    // And the catch-all.
    //
    //
    // ON unless the file says "defaultEntity": false - as Orion-LD does, whose
    // DDS clients find every unmapped topic on urn:ngsi-ld:dds:default without
    // asking (KZ 2026-09-25: until ARISE ends, what they see stays).
    //
    CorNode* defaultEntityP = corTreeLookup(ngsildP, "defaultEntity");

    if (defaultEntityP == NULL)
      defaultEntityP = corTreeBoolean(&kalloc, "defaultEntity", true);

    defaultEntityLoad(alias, defaultEntityP, tenantP, &kalloc);
  }

  corAllocBufferReset(&kalloc, true);
  free(buf);

  COR_T(CtBridge, "%d channel%s from '%s'", total, (total == 1) ? "" : "s", path);

  return total;
}
