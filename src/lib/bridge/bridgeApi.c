//
// FILE            bridgeApi.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <stdlib.h>                                   // malloc, free
#include <string.h>                                   // strcmp, strncmp, strlen, strdup, memset

#include "corBase/corMemory.h"                        // corMalloc, corStrdup
#include "corLog/corLog.h"                            // COR_W
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeString, corTreeChildAdd
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJsonld/corLdCompact.h"                   // corLdCompact
#include "corRest/CorRestState.h"                     // corRest

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // tenant0
#include "bridge/bridgeInstance.h"                    // BridgeInstance, bridgeInstanceCreate, bridgeInstanceLookup, bridgeLookup
#include "bridge/bridgeApi.h"                         // Own interface



// -----------------------------------------------------------------------------
//
// The members a Bridge shows that are not its to be given - what the broker reports (GET /bridges)
//
static const char* readOnlyV[] =
{
  "status", "statusReason", "samplesDropped", "channels", "dataChannels", "assetChannels", NULL
};



// -----------------------------------------------------------------------------
//
// aliasValid - letters, digits, '_' and '-': it is in URLs, in log lines, and a plugin may make a client id of it
//
static bool aliasValid(const char* alias)
{
  if (alias[0] == 0)
    return false;

  for (const char* cP = alias; *cP != 0; cP++)
  {
    char c = *cP;

    if (((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_') || (c == '-'))
      continue;

    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// bridgeSpecFrom - see bridgeApi.h
//
bool bridgeSpecFrom(CorNode* bodyP, CorLdContext* contextP, BridgeInstance* baseP, BridgeSpec* specP, char* why, int whySize)
{
  memset(specP, 0, sizeof(BridgeSpec));

  if ((bodyP == NULL) || (bodyP->type != CorObject))
  {
    snprintf(why, whySize, "a Bridge is a JSON object");
    return false;
  }

  for (CorNode* memberP = bodyP->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if (strcmp(name, "@context") == 0)
      continue;

    if ((strcmp(name, "id") == 0) || (strcmp(name, "plugin") == 0))
    {
      if ((memberP->type != CorString) || (memberP->value.s[0] == 0))
      {
        snprintf(why, whySize, "'%s' must be a non-empty string", name);
        return false;
      }

      if (name[0] == 'i')
        specP->id = memberP->value.s;
      else
        specP->plugin = memberP->value.s;
    }
    else if (strcmp(name, "type") == 0)
    {
      if ((memberP->type != CorString) || (strcmp(memberP->value.s, "ContextBridge") != 0))
      {
        snprintf(why, whySize, "'type' must be \"ContextBridge\"");
        return false;
      }
    }
    else if (strcmp(name, "bridgeOptions") == 0)
    {
      if (memberP->type != CorObject)
      {
        snprintf(why, whySize, "'bridgeOptions' must be a JSON object - the plugin's own settings");
        return false;
      }

      //
      // A Bridge's channels are the API's (POST /ngsi-ld/ex/v1/channels, ...): the configuration file's channel
      // section has no place in it
      //
      if (corTreeLookup(memberP, "ngsild") != NULL)
      {
        snprintf(why, whySize, "'bridgeOptions' has no 'ngsild' - a Bridge's channels are created over the API");
        return false;
      }

      specP->optionsP = memberP;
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
          snprintf(why, whySize, "'%s' is the broker's to report, not a Bridge's to be given", said);
          return false;
        }
      }

      snprintf(why, whySize, "'%s' is not a member of a Bridge", said);
      return false;
    }
  }

  if (specP->id != NULL)
  {
    if ((strncmp(specP->id, "urn:ngsi-ld:ContextBridge:", 26) != 0) || (aliasValid(&specP->id[26]) == false))
    {
      snprintf(why, whySize, "'id' must be urn:ngsi-ld:ContextBridge:<name>, the name of letters, digits, '_' and '-': '%s'", specP->id);
      return false;
    }

    specP->alias = &specP->id[26];
  }

  if (baseP == NULL)
  {
    const char* missing = (specP->id == NULL) ? "id" : (specP->plugin == NULL) ? "plugin" : NULL;

    if (missing != NULL)
    {
      snprintf(why, whySize, "'%s' is mandatory", missing);
      return false;
    }

    return true;
  }

  if ((specP->alias != NULL) && (strcmp(specP->alias, baseP->alias) != 0))
  {
    snprintf(why, whySize, "'id' cannot be changed");
    return false;
  }

  if ((specP->plugin != NULL) && (strcmp(specP->plugin, baseP->plugin) != 0))
  {
    snprintf(why, whySize, "'plugin' cannot be changed - delete the Bridge and create it again");
    return false;
  }

  if (specP->optionsP == NULL)
  {
    snprintf(why, whySize, "'bridgeOptions' is what a Bridge's PATCH changes - it is missing");
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// bridgeOptionsText - see bridgeApi.h
//
char* bridgeOptionsText(CorNode* optionsP)
{
  if (optionsP == NULL)
    return corStrdup("{}");

  //
  // Rendered detached - corJsonFastRender follows the sibling chain and renders a name
  //
  char*    name = optionsP->name;
  CorNode* next = optionsP->next;

  optionsP->name = NULL;
  optionsP->next = NULL;

  int   size = corJsonFastRenderSize(optionsP);
  char* text = (char*) corMalloc(size + 1);

  if (text != NULL)
    corJsonFastRender(optionsP, text);

  optionsP->name = name;
  optionsP->next = next;

  return text;
}



// -----------------------------------------------------------------------------
//
// bridgeDocOf - see bridgeApi.h
//
CorNode* bridgeDocOf(const char* id, const char* plugin, CorNode* optionsP)
{
  CorAlloc* kaP  = corRest.kallocP;
  CorNode*  docP = corTreeObject(kaP, NULL);

  corTreeChildAdd(docP, corTreeString(kaP, "id",     (char*) id));
  corTreeChildAdd(docP, corTreeString(kaP, "type",   "ContextBridge"));
  corTreeChildAdd(docP, corTreeString(kaP, "plugin", (char*) plugin));

  CorNode* cloneP = (optionsP != NULL) ? corTreeClone(kaP, optionsP) : corTreeObject(kaP, NULL);

  cloneP->name = (char*) "bridgeOptions";
  cloneP->next = NULL;
  corTreeChildAdd(docP, cloneP);

  return docP;
}



// -----------------------------------------------------------------------------
//
// bridgeStoredLoad - see bridgeApi.h
//
int bridgeStoredLoad(void)
{
  CorNode* arrayP = NULL;

  if ((db.docQuery == NULL) || (db.docQuery(&tenant0, "bridges", &arrayP) != DB_OK) || (arrayP == NULL))
    return 0;

  int loaded = 0;

  for (CorNode* docP = arrayP->value.head; docP != NULL; docP = docP->next)
  {
    BridgeSpec  spec;
    char        why[256];
    CorNode*    idP = corTreeLookup(docP, "id");
    const char* id  = ((idP != NULL) && (idP->type == CorString)) ? idP->value.s : "?";

    if (bridgeSpecFrom(docP, NULL, NULL, &spec, why, sizeof(why)) == false)
    {
      COR_W("stored Bridge '%s' does not read: %s - left out", id, why);
      continue;
    }

    //
    // A --bridges plugin answering to the same name now: the plugin's own Bridge wins, as a file's Channel wins
    // over a stored one
    //
    if ((bridgeLookup(spec.alias) != NULL) || (bridgeInstanceLookup(spec.alias) != NULL))
    {
      COR_W("stored Bridge '%s' left out: a Bridge of that name is already here", id);
      continue;
    }

    char* options = bridgeOptionsText(spec.optionsP);

    if ((options == NULL) || (bridgeInstanceCreate(spec.alias, spec.plugin, options) == NULL))
    {
      COR_W("stored Bridge '%s' left out: out of memory", id);
      if (options != NULL) free(options);
      continue;
    }

    ++loaded;
  }

  return loaded;
}
