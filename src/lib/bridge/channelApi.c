//
// FILE            channelApi.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <stdlib.h>                                   // free
#include <string.h>                                   // strcmp, strncmp, strdup

#include "corBase/corMemory.h"                        // corStrdup
#include "corLog/corLog.h"                            // COR_W, COR_I
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeString, corTreeChildAdd
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corJsonld/corLdExpand.h"                    // corLdExpand
#include "corJsonld/corLdCompact.h"                   // corLdCompact
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/ldCheckUri.h"                     // ldUriValid

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // Tenant, tenant0, tenantList
#include "bridge/Channel.h"                           // Channel
#include "bridge/channelCache.h"                      // channelCreate, channelLookup
#include "bridge/channelConfigLoad.h"                 // channelInfoText, notificationParse
#include "bridge/channelPrePopulate.h"                // channelPrePopulate
#include "bridge/channelApi.h"                        // Own interface



// -----------------------------------------------------------------------------
//
// The members a Channel shows that are not its to be given - what the broker reports
//
static const char* readOnlyV[] =
{
  "status", "statusReason", "endpointDiscovered", "samplesIn", "samplesOut", "goalsSent", "goalCancelsSent",
  "requestsWaiting", "requestsNotWaited", "payloadsRefused", NULL
};



// -----------------------------------------------------------------------------
//
// kindOf, directionOf, retentionOf - a body's word, as the enum; false for a word that is none of them
//
static bool kindOf(const char* word, BridgeChannelKind* kindP)
{
  if      (strcmp(word, "topic")   == 0) *kindP = BridgeChannelTopic;
  else if (strcmp(word, "service") == 0) *kindP = BridgeChannelService;
  else if (strcmp(word, "action")  == 0) *kindP = BridgeChannelAction;
  else return false;

  return true;
}

static bool directionOf(const char* word, BridgeDirection* directionP)
{
  if      (strcmp(word, "in")   == 0) *directionP = BridgeDirectionIn;
  else if (strcmp(word, "out")  == 0) *directionP = BridgeDirectionOut;
  else if (strcmp(word, "both") == 0) *directionP = BridgeDirectionBoth;
  else return false;

  return true;
}

static bool retentionOf(const char* word, ChannelRetention* retentionP)
{
  if      (strcmp(word, "mirror") == 0) *retentionP = ChannelRetentionMirror;
  else if (strcmp(word, "relay")  == 0) *retentionP = ChannelRetentionRelay;
  else return false;

  return true;
}

static const char* kindName(BridgeChannelKind kind)
{
  return (kind == BridgeChannelService) ? "service" : (kind == BridgeChannelAction) ? "action" : "topic";
}

static const char* directionName(BridgeDirection direction)
{
  return (direction == BridgeDirectionIn) ? "in" : (direction == BridgeDirectionOut) ? "out" : "both";
}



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
// expanded - a name of the body, expanded with its @context; a stored document's as it is
//
static const char* expanded(CorLdContext* contextP, const char* name)
{
  if (contextP == NULL)
    return name;

  return corLdExpand(contextP, name, &corRest.kalloc, NULL, NULL);
}



// -----------------------------------------------------------------------------
//
// channelSpecFrom - see channelApi.h
//
bool channelSpecFrom(CorNode* bodyP, CorLdContext* contextP, ChannelSpec* baseP, ChannelSpec* specP, char* why, int whySize)
{
  bool kindGiven      = false;
  bool directionGiven = false;

  if ((bodyP == NULL) || (bodyP->type != CorObject))
  {
    snprintf(why, whySize, "the body must be a JSON object");
    return false;
  }

  if (baseP != NULL)
    *specP = *baseP;
  else
  {
    memset(specP, 0, sizeof(ChannelSpec));
    specP->kind      = BridgeChannelTopic;
    specP->direction = BridgeDirectionBoth;
    specP->retention = ChannelRetentionMirror;
  }

  for (CorNode* memberP = bodyP->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if (strcmp(name, "@context") == 0)
      continue;

    if (strcmp(name, "id") == 0)
    {
      const char* id = stringOf(memberP, name, why, whySize);

      if (id == NULL)
        return false;

      if (ldUriValid(id) == false)
      {
        snprintf(why, whySize, "'id' must be a URI: '%s'", id);
        return false;
      }

      if ((baseP != NULL) && (strcmp(id, baseP->id) != 0))
      {
        snprintf(why, whySize, "'id' cannot be changed ('%s', not '%s')", baseP->id, id);
        return false;
      }

      specP->id = id;
    }
    else if (strcmp(name, "type") == 0)
    {
      if ((memberP->type != CorString) || (strcmp(memberP->value.s, "Channel") != 0))
      {
        snprintf(why, whySize, "'type' must be \"Channel\"");
        return false;
      }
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

      specP->bridgeName = &bridgeId[26];
    }
    else if (strcmp(name, "channelTarget") == 0)
    {
      if ((specP->endpoint = stringOf(memberP, name, why, whySize)) == NULL)
        return false;
    }
    else if (strcmp(name, "channelKind") == 0)
    {
      if ((memberP->type != CorString) || (kindOf(memberP->value.s, &specP->kind) == false))
      {
        snprintf(why, whySize, "'channelKind' must be \"topic\", \"service\" or \"action\"");
        return false;
      }
      kindGiven = true;
    }
    else if (strcmp(name, "channelDirection") == 0)
    {
      if ((memberP->type != CorString) || (directionOf(memberP->value.s, &specP->direction) == false))
      {
        snprintf(why, whySize, "'channelDirection' must be \"in\", \"out\" or \"both\"");
        return false;
      }
      directionGiven = true;
    }
    else if (strcmp(name, "retention") == 0)
    {
      if ((memberP->type != CorString) || (retentionOf(memberP->value.s, &specP->retention) == false))
      {
        snprintf(why, whySize, "'retention' must be \"mirror\" or \"relay\"");
        return false;
      }
    }
    else if (strcmp(name, "entity") == 0)
    {
      CorNode* idP   = (memberP->type == CorObject) ? corTreeLookup(memberP, "id")   : NULL;
      CorNode* typeP = (memberP->type == CorObject) ? corTreeLookup(memberP, "type") : NULL;

      if ((idP == NULL) || (typeP == NULL) || (idP->type != CorString) || (typeP->type != CorString) || (typeP->value.s[0] == 0))
      {
        snprintf(why, whySize, "'entity' must be { \"id\": a URI, \"type\": a type name }");
        return false;
      }

      if (ldUriValid(idP->value.s) == false)
      {
        snprintf(why, whySize, "'entity.id' must be a URI: '%s'", idP->value.s);
        return false;
      }

      specP->entityId   = idP->value.s;
      specP->entityType = expanded(contextP, typeP->value.s);
    }
    else if (strcmp(name, "entityAttribute") == 0)
    {
      const char* attribute = stringOf(memberP, name, why, whySize);

      if (attribute == NULL)
        return false;

      if ((strcmp(attribute, "id") == 0) || (strcmp(attribute, "type") == 0) || (strcmp(attribute, "@context") == 0))
      {
        snprintf(why, whySize, "'entityAttribute' must be an attribute name, not '%s'", attribute);
        return false;
      }

      specP->attrName = expanded(contextP, attribute);
    }
    else if (strcmp(name, "channelInfo") == 0)
    {
      bool  ok;
      char* text = channelInfoText(memberP, &ok, why, whySize);

      if (ok == false)
        return false;

      free(text);
      specP->infoP = memberP;
    }
    else if (strcmp(name, "notification") == 0)
    {
      const char* uri;
      const char* accept;

      if (notificationParse(memberP, &uri, &accept, why, whySize) == false)
        return false;

      specP->notificationP = memberP;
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
          snprintf(why, whySize, "'%s' is the broker's to report, not a Channel's to be given", said);
          return false;
        }
      }

      snprintf(why, whySize, "'%s' is not a member of a Channel", said);
      return false;
    }
  }

  //
  // The direction a kind faces when it is not said - as the configuration file's sections: a topic both ways,
  // a service and an action out (the broker asks, and is never asked). A PATCH that changes the kind and not
  // the direction gets the new kind's
  //
  if ((kindGiven == true) && (directionGiven == false) && ((baseP == NULL) || (baseP->kind != specP->kind)))
    specP->direction = (specP->kind == BridgeChannelTopic) ? BridgeDirectionBoth : BridgeDirectionOut;

  const char* missing = (specP->id         == NULL) ? "id"              :
                        (specP->bridgeName == NULL) ? "bridgeId"        :
                        (specP->endpoint   == NULL) ? "channelTarget"   :
                        (specP->entityId   == NULL) ? "entity"          :
                        (specP->attrName   == NULL) ? "entityAttribute" : NULL;

  if (missing != NULL)
  {
    snprintf(why, whySize, "'%s' is mandatory", missing);
    return false;
  }

  if ((baseP == NULL) && (corTreeLookup(bodyP, "type") == NULL))
  {
    snprintf(why, whySize, "'type' is mandatory");
    return false;
  }

  if ((specP->entityType == NULL) || (specP->attrName == NULL))
  {
    snprintf(why, whySize, "the entity type or the attribute name could not be expanded");
    return false;
  }

  if ((specP->notificationP != NULL) && (specP->kind != BridgeChannelAction))
  {
    snprintf(why, whySize, "'notification' is for an action Channel only (channelKind \"action\")");
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// channelDocOf - see channelApi.h
//
CorNode* channelDocOf(ChannelSpec* specP)
{
  CorAlloc* kaP     = corRest.kallocP;
  CorNode*  docP    = corTreeObject(kaP, NULL);
  CorNode*  entityP = corTreeObject(kaP, "entity");
  int       len     = 26 + strlen(specP->bridgeName) + 1;
  char*     bridgeId = (char*) corAlloc(kaP, len);

  snprintf(bridgeId, len, "urn:ngsi-ld:ContextBridge:%s", specP->bridgeName);

  corTreeChildAdd(docP, corTreeString(kaP, "id",               (char*) specP->id));
  corTreeChildAdd(docP, corTreeString(kaP, "type",             "Channel"));
  corTreeChildAdd(docP, corTreeString(kaP, "bridgeId",         bridgeId));
  corTreeChildAdd(docP, corTreeString(kaP, "channelTarget",    (char*) specP->endpoint));
  corTreeChildAdd(docP, corTreeString(kaP, "channelKind",      (char*) kindName(specP->kind)));
  corTreeChildAdd(docP, corTreeString(kaP, "channelDirection", (char*) directionName(specP->direction)));
  corTreeChildAdd(docP, corTreeString(kaP, "retention",        (specP->retention == ChannelRetentionRelay) ? "relay" : "mirror"));

  corTreeChildAdd(entityP, corTreeString(kaP, "id",   (char*) specP->entityId));
  corTreeChildAdd(entityP, corTreeString(kaP, "type", (char*) specP->entityType));
  corTreeChildAdd(docP, entityP);

  corTreeChildAdd(docP, corTreeString(kaP, "entityAttribute", (char*) specP->attrName));

  if (specP->infoP != NULL)
  {
    CorNode* infoP = corTreeClone(kaP, specP->infoP);
    infoP->name    = (char*) "channelInfo";
    corTreeChildAdd(docP, infoP);
  }

  if (specP->notificationP != NULL)
  {
    CorNode* notificationP = corTreeClone(kaP, specP->notificationP);
    notificationP->name    = (char*) "notification";
    corTreeChildAdd(docP, notificationP);
  }

  return docP;
}



// -----------------------------------------------------------------------------
//
// channelSpecApply - see channelApi.h
//
// Set before the Channel is handed to its bridge, each with one store: a GET rendering it meanwhile sees it
// without, or with it whole.
//
bool channelSpecApply(Channel* channelP, ChannelSpec* specP, char* why, int whySize)
{
  if (specP->infoP != NULL)
  {
    bool  ok;
    char* info = channelInfoText(specP->infoP, &ok, why, whySize);

    if (ok == false)
      return false;

    __atomic_store_n(&channelP->info, info, __ATOMIC_RELEASE);
  }

  if (specP->notificationP != NULL)
  {
    const char* uri;
    const char* accept;

    if (notificationParse(specP->notificationP, &uri, &accept, why, whySize) == false)
      return false;

    channelP->notifyAccept = (accept != NULL) ? corStrdup(accept) : NULL;
    __atomic_store_n(&channelP->notifyUri, corStrdup(uri), __ATOMIC_RELEASE);
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// tenantStoredLoad - one tenant's stored Channels into the cache; how many
//
static int tenantStoredLoad(Tenant* tenantP)
{
  CorNode* arrayP = NULL;

  if ((db.docQuery(tenantP, "channels", &arrayP) != DB_OK) || (arrayP == NULL))
    return 0;

  const char* tenantName = (tenantP->name[0] != 0) ? tenantP->name : "the default tenant";
  int         loaded     = 0;

  for (CorNode* docP = arrayP->value.head; docP != NULL; docP = docP->next)
  {
    ChannelSpec spec;
    char        why[256];
    CorNode*    idP = corTreeLookup(docP, "id");
    const char* id  = ((idP != NULL) && (idP->type == CorString)) ? idP->value.s : "?";

    if (channelSpecFrom(docP, NULL, NULL, &spec, why, sizeof(why)) == false)
    {
      COR_W("stored Channel '%s' (%s) does not read: %s - left out", id, tenantName, why);
      continue;
    }

    Channel* clashP = NULL;
    int      r      = channelCreate(spec.id, spec.bridgeName, spec.endpoint, spec.kind, spec.direction, spec.retention,
                                    tenantP, spec.entityId, spec.entityType, spec.attrName, &clashP);

    if (r != CHANNEL_OK)
    {
      const char* clashId = ((clashP != NULL) && (clashP->id == NULL)) ? "a Channel of the configuration file" : "another Channel";

      COR_W("stored Channel '%s' (%s) left out: %s %s", id, tenantName,
            (r == CHANNEL_DUP_ENDPOINT) ? "its channelTarget is carried by" :
            (r == CHANNEL_DUP_TARGET)   ? "its entity attribute is written by" : "it could not be made -",
            (r == CHANNEL_DUP_ENDPOINT) || (r == CHANNEL_DUP_TARGET) ? clashId : "its bridge or its endpoint does not fit");
      continue;
    }

    Channel* channelP = channelLookup(spec.bridgeName, spec.endpoint);

    if ((channelP != NULL) && (channelSpecApply(channelP, &spec, why, sizeof(why)) == false))
      COR_W("stored Channel '%s' (%s): %s - left out of it", id, tenantName, why);

    ++loaded;
  }

  if (loaded > 0)
    channelPrePopulate(tenantP);

  return loaded;
}



// -----------------------------------------------------------------------------
//
// channelStoredLoad - see channelApi.h
//
int channelStoredLoad(void)
{
  if (db.docQuery == NULL)
    return 0;

  int loaded = tenantStoredLoad(&tenant0);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
  {
    if (tP->liveTenantP == NULL)                      // not a Snapshot's own: no request makes a Channel in one
      loaded += tenantStoredLoad(tP);
  }

  return loaded;
}
