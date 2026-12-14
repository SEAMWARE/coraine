//
// FILE            dataChannelApi.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <stdlib.h>                                   // free
#include <string.h>                                   // strcmp, strncmp, strlen, strstr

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
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/RecordMap.h"                         // RecordMap, RecordOther
#include "bridge/recordMap.h"                         // recordMapNames, recordMapFree
#include "bridge/channelCache.h"                      // CHANNEL_*
#include "bridge/channelConfigLoad.h"                 // channelInfoText, dataChannelEntryParse, dataChannelOtherDefault
#include "bridge/dataChannelCache.h"                  // dataChannelCreate
#include "bridge/dataChannelApi.h"                    // Own interface



// -----------------------------------------------------------------------------
//
// The members a DataChannel shows that are not its to be given - what the broker reports
//
static const char* readOnlyV[] =
{
  "status", "statusReason", "recordsIn", "recordsRefused", "entitiesWritten", "payloadsRefused", "recordsOut", NULL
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
// oneOf - a member that must be one of two words: its value, or NULL with why set
//
static const char* oneOf(CorNode* nodeP, const char* what, const char* word1, const char* word2, char* why, int whySize)
{
  if ((nodeP->type != CorString) || ((strcmp(nodeP->value.s, word1) != 0) && (strcmp(nodeP->value.s, word2) != 0)))
  {
    snprintf(why, whySize, "'%s' must be \"%s\" or \"%s\"", what, word1, word2);
    return NULL;
  }

  return nodeP->value.s;
}



// -----------------------------------------------------------------------------
//
// idMake - urn:ngsi-ld:DataChannel:<bridge>:<endpoint>, in corRest.kalloc
//
static const char* idMake(const char* bridgeName, const char* endpoint)
{
  int   len = 24 + strlen(bridgeName) + 1 + strlen(endpoint) + 1;    // "urn:ngsi-ld:DataChannel:" = 24
  char* id  = (char*) corAlloc(&corRest.kalloc, len);

  if (id != NULL)
    snprintf(id, len, "urn:ngsi-ld:DataChannel:%s:%s", bridgeName, endpoint);

  return id;
}



// -----------------------------------------------------------------------------
//
// dataChannelSpecFrom - see dataChannelApi.h
//
bool dataChannelSpecFrom(CorNode* bodyP, CorLdContext* contextP, DataChannelSpec* baseP, DataChannelSpec* specP, char* why, int whySize)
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
    memset(specP, 0, sizeof(DataChannelSpec));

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
      if ((memberP->type != CorString) || (strcmp(memberP->value.s, "DataChannel") != 0))
      {
        snprintf(why, whySize, "'type' must be \"DataChannel\"");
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
        snprintf(why, whySize, "'bridgeId' cannot be changed - it is in the DataChannel's id");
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
        snprintf(why, whySize, "'channelTarget' cannot be changed - it is in the DataChannel's id");
        return false;
      }

      specP->endpoint = endpoint;
    }
    else if (strcmp(name, "recordEntities") == 0)
    {
      if ((memberP->type != CorArray) || (memberP->value.head == NULL))
      {
        snprintf(why, whySize, "'recordEntities' must be a non-empty array - the entities each record makes");
        return false;
      }

      if (contextP != NULL)                           // a body: its names expanded with its @context, on a copy
      {
        CorNode* entitiesP = corTreeClone(&corRest.kalloc, memberP);

        entitiesP->next = NULL;
        recordMapNames(entitiesP, contextP, true, &corRest.kalloc);
        specP->entitiesP = entitiesP;
      }
      else
        specP->entitiesP = memberP;
    }
    else if (strcmp(name, "idEncoding") == 0)
    {
      if ((specP->idEncoding = oneOf(memberP, name, "merge", "percent", why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "otherColumns") == 0)
    {
      if ((specP->otherColumns = oneOf(memberP, name, "none", "property", why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "channelDirection") == 0)
    {
      if ((specP->direction = oneOf(memberP, name, "in", "both", why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "channelInfo") == 0)
    {
      bool  ok;
      char* text = channelInfoText(memberP, &ok, why, whySize);

      if (ok == false)
        return false;

      if (text != NULL) free(text);
      specP->infoP = memberP;
    }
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
          snprintf(why, whySize, "'%s' is the broker's to report, not a DataChannel's to be given", said);
          return false;
        }
      }

      snprintf(why, whySize, "'%s' is not a member of a DataChannel", said);
      return false;
    }
  }

  const char* missing = ((baseP == NULL) && (typed == false)) ? "type"           :
                        (specP->bridgeName == NULL)           ? "bridgeId"       :
                        (specP->endpoint   == NULL)           ? "channelTarget"  :
                        (specP->entitiesP  == NULL)           ? "recordEntities" : NULL;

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

  //
  // Said in the stored document, so that what the DataChannel does stays what it was made with: the bridge's
  // default when the body does not say
  //
  if (specP->otherColumns == NULL)
    specP->otherColumns = (dataChannelOtherDefault(specP->bridgeName) == RecordOtherProperty) ? "property" : "none";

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
// dataChannelSpecMake - see dataChannelApi.h
//
// The spec as the configuration file's entry - { "entities", "idEncoding", "otherColumns", "channelDirection",
// "channelInfo" } - read as the file's is
//
bool dataChannelSpecMake(DataChannelSpec* specP, RecordMap** mapPP, BridgeDirection* directionP, char** infoP, char* why, int whySize)
{
  CorAlloc* kaP    = corRest.kallocP;
  CorNode*  entryP = corTreeObject(kaP, NULL);

  memberAdd(entryP, "entities", specP->entitiesP);

  if (specP->idEncoding   != NULL) corTreeChildAdd(entryP, corTreeString(kaP, "idEncoding",       (char*) specP->idEncoding));
  if (specP->otherColumns != NULL) corTreeChildAdd(entryP, corTreeString(kaP, "otherColumns",     (char*) specP->otherColumns));
  if (specP->direction    != NULL) corTreeChildAdd(entryP, corTreeString(kaP, "channelDirection", (char*) specP->direction));

  memberAdd(entryP, "channelInfo", specP->infoP);

  if (dataChannelEntryParse(entryP, RecordOtherNone, kaP, mapPP, directionP, infoP, why, whySize) == true)
    return true;

  //
  // The reason speaks the configuration file's words: its "entities" is the body's "recordEntities"
  //
  char* atP = strstr(why, "'entities'");

  if (atP != NULL)
  {
    char rest[256];

    snprintf(rest, sizeof(rest), "%s", &atP[10]);                               // after "'entities'"
    snprintf(atP, whySize - (atP - why), "'recordEntities'%s", rest);
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// dataChannelDocOf - see dataChannelApi.h
//
CorNode* dataChannelDocOf(DataChannelSpec* specP)
{
  CorAlloc* kaP      = corRest.kallocP;
  CorNode*  docP     = corTreeObject(kaP, NULL);
  int       len      = 26 + strlen(specP->bridgeName) + 1;
  char*     bridgeId = (char*) corAlloc(kaP, len);

  snprintf(bridgeId, len, "urn:ngsi-ld:ContextBridge:%s", specP->bridgeName);

  corTreeChildAdd(docP, corTreeString(kaP, "id",            (char*) specP->id));
  corTreeChildAdd(docP, corTreeString(kaP, "type",          "DataChannel"));
  corTreeChildAdd(docP, corTreeString(kaP, "bridgeId",      bridgeId));
  corTreeChildAdd(docP, corTreeString(kaP, "channelTarget", (char*) specP->endpoint));

  memberAdd(docP, "recordEntities", specP->entitiesP);

  corTreeChildAdd(docP, corTreeString(kaP, "idEncoding",       (specP->idEncoding != NULL) ? (char*) specP->idEncoding : "merge"));
  corTreeChildAdd(docP, corTreeString(kaP, "otherColumns",     (char*) specP->otherColumns));
  corTreeChildAdd(docP, corTreeString(kaP, "channelDirection", (specP->direction  != NULL) ? (char*) specP->direction  : "in"));

  memberAdd(docP, "channelInfo", specP->infoP);

  return docP;
}



// -----------------------------------------------------------------------------
//
// tenantStoredLoad - one tenant's stored DataChannels into the cache; how many
//
static int tenantStoredLoad(Tenant* tenantP)
{
  CorNode* arrayP = NULL;

  if ((db.docQuery(tenantP, "dataChannels", &arrayP) != DB_OK) || (arrayP == NULL))
    return 0;

  const char* tenantName = (tenantP->name[0] != 0) ? tenantP->name : "the default tenant";
  int         loaded     = 0;

  for (CorNode* docP = arrayP->value.head; docP != NULL; docP = docP->next)
  {
    DataChannelSpec spec;
    char            why[256];
    CorNode*        idP = corTreeLookup(docP, "id");
    const char*     id  = ((idP != NULL) && (idP->type == CorString)) ? idP->value.s : "?";
    RecordMap*      mapP;
    BridgeDirection direction;
    char*           info;

    if ((dataChannelSpecFrom(docP, NULL, NULL, &spec, why, sizeof(why)) == false) ||
        (dataChannelSpecMake(&spec, &mapP, &direction, &info, why, sizeof(why)) == false))
    {
      COR_W("stored DataChannel '%s' (%s) does not read: %s - left out", id, tenantName, why);
      continue;
    }

    DataChannel* dcP = NULL;
    int          r   = dataChannelCreate(spec.bridgeName, spec.endpoint, tenantP, mapP, info, &dcP);

    if (r != CHANNEL_OK)
    {
      COR_W("stored DataChannel '%s' (%s) left out: %s", id, tenantName,
            (r == CHANNEL_DUP_ENDPOINT) ? "its channelTarget is carried by a Channel, DataChannel or AssetChannel of the configuration file" :
                                          "its bridge or its endpoint does not fit");
      recordMapFree(mapP);
      if (info != NULL) free(info);
      continue;
    }

    dcP->stored = true;
#if COR_FEATURE_CHANNEL_WRITE_BACK
    dataChannelDirectionSet(dcP, direction);
#else
    (void) direction;
#endif

    ++loaded;
  }

  return loaded;
}



// -----------------------------------------------------------------------------
//
// dataChannelStoredLoad - see dataChannelApi.h
//
int dataChannelStoredLoad(void)
{
  if (db.docQuery == NULL)
    return 0;

  int loaded = tenantStoredLoad(&tenant0);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
  {
    if (tP->liveTenantP == NULL)                      // not a Snapshot's own: no request makes a DataChannel in one
      loaded += tenantStoredLoad(tP);
  }

  return loaded;
}
