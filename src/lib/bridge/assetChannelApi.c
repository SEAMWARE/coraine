//
// FILE            assetChannelApi.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <stdlib.h>                                   // free
#include <string.h>                                   // strcmp, strncmp, strlen, strstr, memset

#include "corLog/corLog.h"                            // COR_W
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeString, corTreeChildAdd
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corJsonld/corLdCompact.h"                   // corLdCompact
#include "corRest/CorRestState.h"                     // corRest

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // Tenant, tenant0, tenantList
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/AssetMap.h"                          // AssetMap
#include "bridge/assetMap.h"                          // assetMapNames, assetMapFree
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/channelConfigLoad.h"                 // channelInfoText, assetChannelEntryParse
#include "bridge/assetChannelCache.h"                 // assetChannelCreate, assetChannelDirectionSet
#include "bridge/assetChannelApi.h"                   // Own interface



// -----------------------------------------------------------------------------
//
// The members an AssetChannel shows that are not its to be given - what the broker reports
//
static const char* readOnlyV[] =
{
  "status", "statusReason", "modelsIn", "valuesIn", "valuesRefused", "samplesRefused", "entitiesWritten", "payloadsRefused", "valuesOut", NULL
};



// -----------------------------------------------------------------------------
//
// stringOf - a member that must be a non-empty string: its value, or NULL with why set
//
static const char* stringOf(CorNode* nodeP, const char* what, char* why, int whySize)
{
  if ((nodeP->type != CorString) || (nodeP->value.s[0] == 0))
  {
    snprintf(why, whySize, "'%s' must be a non-empty string", what);
    return NULL;
  }

  return nodeP->value.s;
}



// -----------------------------------------------------------------------------
//
// idMake - urn:ngsi-ld:AssetChannel:<bridge>:<endpoint>, in corRest.kalloc
//
static const char* idMake(const char* bridgeName, const char* endpoint)
{
  int   len = 25 + strlen(bridgeName) + 1 + strlen(endpoint) + 1;    // "urn:ngsi-ld:AssetChannel:" = 25
  char* id  = (char*) corAlloc(&corRest.kalloc, len);

  if (id != NULL)
    snprintf(id, len, "urn:ngsi-ld:AssetChannel:%s:%s", bridgeName, endpoint);

  return id;
}



// -----------------------------------------------------------------------------
//
// assetChannelSpecFrom - see assetChannelApi.h
//
// The values of assetEntities, attributeLayout and channelDirection are checked by assetChannelSpecMake - the
// configuration file's reader - not here.
//
bool assetChannelSpecFrom(CorNode* bodyP, CorLdContext* contextP, AssetChannelSpec* baseP, AssetChannelSpec* specP, char* why, int whySize)
{
  const char* givenId = NULL;
  bool        typed   = false;

  if ((bodyP == NULL) || (bodyP->type != CorObject))
  {
    snprintf(why, whySize, "the body must be a JSON object");
    return false;
  }

  if (baseP != NULL)
    *specP = *baseP;
  else
    memset(specP, 0, sizeof(AssetChannelSpec));

  for (CorNode* memberP = bodyP->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if (strcmp(name, "@context") == 0)
      continue;

    if (strcmp(name, "id") == 0)
    {
      if ((givenId = stringOf(memberP, name, why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "type") == 0)
    {
      if ((memberP->type != CorString) || (strcmp(memberP->value.s, "AssetChannel") != 0))
      {
        snprintf(why, whySize, "'type' must be \"AssetChannel\"");
        return false;
      }

      typed = true;
    }
    else if (strcmp(name, "bridgeId") == 0)
    {
      const char* bridgeId = stringOf(memberP, name, why, whySize);

      if (bridgeId == NULL)
        return false;

      if ((strncmp(bridgeId, "urn:ngsi-ld:ContextBridge:", 26) != 0) || (bridgeId[26] == 0))
      {
        snprintf(why, whySize, "'bridgeId' must be a ContextBridge's id, urn:ngsi-ld:ContextBridge:<plugin>: '%s'", bridgeId);
        return false;
      }

      if ((baseP != NULL) && (strcmp(&bridgeId[26], baseP->bridgeName) != 0))
      {
        snprintf(why, whySize, "'bridgeId' cannot be changed - it is in the AssetChannel's id");
        return false;
      }

      specP->bridgeName = &bridgeId[26];
    }
    else if (strcmp(name, "channelTarget") == 0)
    {
      const char* endpoint = stringOf(memberP, name, why, whySize);

      if (endpoint == NULL)
        return false;

      if ((baseP != NULL) && (strcmp(endpoint, baseP->endpoint) != 0))
      {
        snprintf(why, whySize, "'channelTarget' cannot be changed - it is in the AssetChannel's id");
        return false;
      }

      specP->endpoint = endpoint;
    }
    else if (strcmp(name, "assetEntities") == 0)
    {
      if ((contextP != NULL) && (memberP->type == CorArray))   // a body: its rules' types expanded with its @context, on a copy
      {
        CorNode* entitiesP = corTreeClone(&corRest.kalloc, memberP);

        entitiesP->next = NULL;
        assetMapNames(entitiesP, contextP, true, &corRest.kalloc);
        specP->entitiesP = entitiesP;
      }
      else
        specP->entitiesP = memberP;
    }
    else if (strcmp(name, "attributeLayout") == 0)
    {
      if ((specP->layout = stringOf(memberP, name, why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "channelDirection") == 0)
    {
      if ((specP->direction = stringOf(memberP, name, why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "channelInfo") == 0)
      specP->infoP = memberP;
    else
    {
      //
      // A body's names come expanded (what is not a core term, with its @context): said as the user wrote them
      //
      const char* compact = (contextP != NULL) ? corLdCompact(contextP, name, &corRest.kalloc) : NULL;
      const char* said    = (compact != NULL) ? compact : name;

      for (int ix = 0; readOnlyV[ix] != NULL; ix++)
      {
        if (strcmp(said, readOnlyV[ix]) == 0)
        {
          snprintf(why, whySize, "'%s' is the broker's to report, not an AssetChannel's to be given", said);
          return false;
        }
      }

      snprintf(why, whySize, "'%s' is not a member of an AssetChannel", said);
      return false;
    }
  }

  const char* missing = ((baseP == NULL) && (typed == false)) ? "type"          :
                        (specP->bridgeName == NULL)           ? "bridgeId"      :
                        (specP->endpoint   == NULL)           ? "channelTarget" :
                        (specP->entitiesP  == NULL)           ? "assetEntities" : NULL;

  if (missing != NULL)
  {
    snprintf(why, whySize, "'%s' is mandatory", missing);
    return false;
  }

  if (specP->id == NULL)
    specP->id = idMake(specP->bridgeName, specP->endpoint);

  if (specP->id == NULL)
  {
    snprintf(why, whySize, "out of memory");
    return false;
  }

  if ((givenId != NULL) && (strcmp(givenId, specP->id) != 0))
  {
    snprintf(why, whySize, "'id' must be the one bridgeId and channelTarget make: '%s', not '%s'", specP->id, givenId);
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// memberAdd - a clone of nodeP as member 'name' of objectP; nothing when nodeP is NULL
//
static void memberAdd(CorNode* objectP, const char* name, CorNode* nodeP)
{
  if (nodeP == NULL)
    return;

  CorNode* cloneP = corTreeClone(corRest.kallocP, nodeP);

  cloneP->name = (char*) name;
  cloneP->next = NULL;
  corTreeChildAdd(objectP, cloneP);
}



// -----------------------------------------------------------------------------
//
// assetChannelSpecMake - see assetChannelApi.h
//
// The spec as the configuration file's entry - { "entities", "attributeLayout", "channelDirection",
// "channelInfo" } - read as the file's is
//
bool assetChannelSpecMake(AssetChannelSpec* specP, AssetMap** mapPP, BridgeDirection* directionP, char** infoP, char* why, int whySize)
{
  CorAlloc* kaP    = corRest.kallocP;
  CorNode*  entryP = corTreeObject(kaP, NULL);

  memberAdd(entryP, "entities", specP->entitiesP);

  if (specP->layout    != NULL) corTreeChildAdd(entryP, corTreeString(kaP, "attributeLayout",  (char*) specP->layout));
  if (specP->direction != NULL) corTreeChildAdd(entryP, corTreeString(kaP, "channelDirection", (char*) specP->direction));

  memberAdd(entryP, "channelInfo", specP->infoP);

  if (assetChannelEntryParse(entryP, mapPP, directionP, infoP, why, whySize) == true)
    return true;

  //
  // The reason speaks the configuration file's words: its "entities" is the body's "assetEntities"
  //
  char* atP = strstr(why, "'entities'");

  if (atP != NULL)
  {
    char rest[256];

    snprintf(rest, sizeof(rest), "%s", &atP[10]);                               // after "'entities'"
    snprintf(atP, whySize - (atP - why), "'assetEntities'%s", rest);
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// assetChannelDocOf - see assetChannelApi.h
//
CorNode* assetChannelDocOf(AssetChannelSpec* specP)
{
  CorAlloc* kaP      = corRest.kallocP;
  CorNode*  docP     = corTreeObject(kaP, NULL);
  int       len      = 26 + strlen(specP->bridgeName) + 1;
  char*     bridgeId = (char*) corAlloc(kaP, len);

  snprintf(bridgeId, len, "urn:ngsi-ld:ContextBridge:%s", specP->bridgeName);

  corTreeChildAdd(docP, corTreeString(kaP, "id",            (char*) specP->id));
  corTreeChildAdd(docP, corTreeString(kaP, "type",          "AssetChannel"));
  corTreeChildAdd(docP, corTreeString(kaP, "bridgeId",      bridgeId));
  corTreeChildAdd(docP, corTreeString(kaP, "channelTarget", (char*) specP->endpoint));

  memberAdd(docP, "assetEntities", specP->entitiesP);

  corTreeChildAdd(docP, corTreeString(kaP, "attributeLayout",  (specP->layout    != NULL) ? (char*) specP->layout    : "attributes"));
  corTreeChildAdd(docP, corTreeString(kaP, "channelDirection", (specP->direction != NULL) ? (char*) specP->direction : "in"));

  memberAdd(docP, "channelInfo", specP->infoP);

  return docP;
}



// -----------------------------------------------------------------------------
//
// tenantStoredLoad - one tenant's stored AssetChannels into the cache; how many
//
static int tenantStoredLoad(Tenant* tenantP)
{
  CorNode* arrayP = NULL;

  if ((db.docQuery(tenantP, "assetChannels", &arrayP) != DB_OK) || (arrayP == NULL))
    return 0;

  const char* tenantName = (tenantP->name[0] != 0) ? tenantP->name : "the default tenant";
  int         loaded     = 0;

  for (CorNode* docP = arrayP->value.head; docP != NULL; docP = docP->next)
  {
    AssetChannelSpec spec;
    char             why[256];
    CorNode*         idP = corTreeLookup(docP, "id");
    const char*      id  = ((idP != NULL) && (idP->type == CorString)) ? idP->value.s : "?";
    AssetMap*        mapP;
    BridgeDirection  direction;
    char*            info;

    if ((assetChannelSpecFrom(docP, NULL, NULL, &spec, why, sizeof(why)) == false) ||
        (assetChannelSpecMake(&spec, &mapP, &direction, &info, why, sizeof(why)) == false))
    {
      COR_W("stored AssetChannel '%s' (%s) does not read: %s - left out", id, tenantName, why);
      continue;
    }

    AssetChannel* acP = NULL;
    int           r   = assetChannelCreate(spec.bridgeName, spec.endpoint, tenantP, mapP, info, &acP);

    if (r != CHANNEL_OK)
    {
      COR_W("stored AssetChannel '%s' (%s) left out: %s", id, tenantName,
            (r == CHANNEL_DUP_ENDPOINT) ? "its channelTarget is carried by a Channel, DataChannel or AssetChannel of the configuration file" :
                                          "its bridge or its endpoint does not fit");
      assetMapFree(mapP);
      if (info != NULL) free(info);
      continue;
    }

    acP->stored = true;
#if COR_FEATURE_CHANNEL_WRITE_BACK
    assetChannelDirectionSet(acP, direction);
#else
    (void) direction;
#endif

    ++loaded;
  }

  return loaded;
}



// -----------------------------------------------------------------------------
//
// assetChannelStoredLoad - see assetChannelApi.h
//
int assetChannelStoredLoad(void)
{
  if (db.docQuery == NULL)
    return 0;

  int loaded = tenantStoredLoad(&tenant0);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
  {
    if (tP->liveTenantP == NULL)                      // not a Snapshot's own: no request makes an AssetChannel in one
      loaded += tenantStoredLoad(tP);
  }

  return loaded;
}
