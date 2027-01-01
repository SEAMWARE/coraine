//
// FILE            getEntityAttr.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /ngsi-ld/v1/entities/{entityId}/attrs/{attrId}
//
// Retrieve a single NGSI-LD Attribute. Not in v1.9.1; pre-emptive addition
// awaiting the next spec release. See doc/spec-doubts.md entry #13.
//
// Local-only for now — distops forwarding for this endpoint is a follow-up
// once the operation name is standardized (candidates: "retrieveAttribute"
// vs reusing the entity retrieve flow with attrs constraint).
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp

#include "corRest/CorRestState.h"                      // corRest

#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                   // corTreeLookup

#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdInit.h"                       // corLdCoreContext

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild, ldContextResolve
#include "corNgsild/ldEntityToApi.h"                  // ldEntityToApi
#include "corNgsild/ldObjectList.h"                   // ldObjectListWrap
#include "corNgsild/ldStripSysAttrs.h"                // ldStripSysAttrs
#include "corNgsild/ldLangReduce.h"                   // ldLangReduce
#include "corNgsild/ldRender.h"                       // ldToConcise, ldToSimplified
#include "corNgsild/ldEntityMatch.h"                  // ldEntityMatchType

#include "linkedEntities/ldLinkedEntities.h"         // ldLinkedEntitiesInlineAttr

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/dbExpiredEntities.h"                    // dbExpiredEntityIs
#include "db/Tenant.h"                               // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck, authEntityWanted, authEntityDeny
#endif
#include "serviceRoutines/entityMapBuild.h"          // RetrieveMap, retrieveMapOpen, retrieveMapSource, retrieveMapClose
#include "serviceRoutines/getEntityAttr.h"           // Own interface



// -----------------------------------------------------------------------------
//
// entityAttrRetrieve - the attribute, from the local copy of the entity
//
static bool entityAttrRetrieve(const char* entityId)
{
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // the stored entity's types - before anything is forwarded, bridged or written
    return true;
#endif
  const char* attrWild = corRest.in.wildcard[1];

  //
  // join (TS 104 176 § 7.5.3.1): "inline" or "@none" - an attribute has no flat form (flat is an array of
  // entities)
  //
  if ((corNgsild.join != NULL) && (strcmp(corNgsild.join, "flat") == 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid request", "'join' on an attribute must be 'inline' or '@none'");
    return true;
  }
  bool joinInline = (corNgsild.join != NULL) && (strcmp(corNgsild.join, "inline") == 0);

#if COR_FEATURE_AUTH
  if (joinInline && (authEntityWanted() == true))   // its linked entities are not asked about one by one - as Retrieve Entity
  {
    authEntityDeny("join=inline is not decided entity by entity");
    return true;
  }
#endif

  ldContextResolve();

  CorLdContext* ctxP    = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*  attrIri = corLdExpand(ctxP, attrWild, &corRest.kalloc, NULL, NULL);
  if (attrIri == NULL)
    attrIri = attrWild;

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  CorNode* entityP = NULL;
  int     r;

  if (db.entityAttrRetrieve != NULL)                 // the entity's own members and this attribute - not the others
    r = db.entityAttrRetrieve(tenantP, entityId, attrIri, &entityP);
  else
    r = db.entityRetrieve(tenantP, entityId, &entityP);

  // § 5.2.6.4.1: an expired Entity is not there; an expired Attribute instance leaves entityP (both deleted after the response)
  if ((r == DB_OK) && dbExpiredEntityIs(tenantP, entityP, NULL))
    r = DB_NOT_FOUND;

  if ((r == DB_NOT_FOUND) || ((r == DB_OK) && (entityP == NULL)))
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  if (r != DB_OK)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "database error retrieving entity '%s'", entityId);
    return true;
  }

  // § 10.4.4.4: the entity is found only "where specified type" matches - a ?type that names none of its types
  // is a not-found, like an unknown id
  if ((corNgsild.typeExpr != NULL) && !ldEntityMatchType(corTreeLookup(entityP, "type"), corNgsild.typeExpr))
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  CorNode* attrWrapperP = corTreeLookup(entityP, attrIri);
  if (attrWrapperP == NULL || attrWrapperP->type != CorObject)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute not found",
            "attribute '%s' not found in entity '%s'", attrWild, entityId);
    return true;
  }

  //
  // TS 104-175 § 10.4.4.4: the instances of the datasetIds asked for - and when none is asked for, the default
  // instance only; an Attribute without one is not found. Storage keys each instance by its datasetId, "@none"
  // for the default.
  //
  static char* defaultOnlyV[] = { (char*) "@none", NULL };
  char**       datasetIdV     = (corNgsild.datasetIdV != NULL) ? corNgsild.datasetIdV : defaultOnlyV;
  CorNode*     instP          = attrWrapperP->value.head;

  while (instP != NULL)
  {
    CorNode* nextP = instP->next;
    bool    keep  = false;
    for (int i = 0; datasetIdV[i] != NULL; i++)
    {
      if (instP->name != NULL && strcmp(instP->name, datasetIdV[i]) == 0)
      {
        keep = true;
        break;
      }
    }
    if (!keep)
      corTreeChildRemove(attrWrapperP, instP);
    instP = nextP;
  }

  if (attrWrapperP->value.head == NULL)
  {
    if (corNgsild.datasetIdV != NULL)
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
              "no matching datasetId for attribute '%s' in entity '%s'", attrWild, entityId);
    else
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
              "attribute '%s' in entity '%s' has no default instance", attrWild, entityId);
    return true;
  }

  //
  // Unwrap storage-format to API-format via a transient entity wrapper
  // holding only the one attribute. ldEntityToApi handles the
  // single-instance/array distinction and the timestamp-to-ISO conversion.
  //
  corTreeChildRemove(entityP, attrWrapperP);
  CorNode* wrap = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(wrap, attrWrapperP);

  //
  // join=inline: the linked entities nested in the Relationship, down to joinLevel (default 1, § 7.7.4) - walked
  // while the attribute is still in storage shape, as Retrieve Entity does
  //
  if (joinInline)
    ldLinkedEntitiesInlineAttr(wrap, entityId, (corNgsild.joinLevel > 0) ? corNgsild.joinLevel : 1, tenantP);

  ldEntityToApi(wrap, &corRest.kalloc);

  //
  // Representation format. This route sets rawResponse (below) to skip the
  // renderHook, so apply the same transforms it would — in the same order
  // (strip sysAttrs → format) — here on the transient single-attr wrapper.
  // Reusing ldToConcise/ldToSimplified means the attribute renders exactly
  // as it does inside GET /entities{,/{id}}: a value-only Property/Geo
  // collapses to its bare value under both concise and simplified; every
  // other type keeps its value-key. (sysAttrs + simplified is not a spec
  // error — in simplified the sysAttrs simply have nowhere to appear.)
  //
  if (corNgsild.sysAttrs == false)
    ldStripSysAttrs(wrap);

  // lang reduction must run BEFORE format simplification (§ 5.3.2.4): the
  // simplification strips the LanguageProperty wrapper, leaving the bare
  // languageMap with nothing left to reduce. Same order as the renderHook.
  if (corNgsild.lang != NULL)
    ldLangReduce(wrap, corNgsild.lang, &corRest.kalloc);

  if (corNgsild.format == LdFormatConcise)
    ldToConcise(wrap, &corRest.kalloc);
  else if (corNgsild.format == LdFormatSimplified)
    ldToSimplified(wrap, &corRest.kalloc);
  else
    ldObjectListWrap(wrap, corRest.kallocP);   // § 5.2.6.4.9: normalized objectList items are {"object": <URI>}

  CorNode* unwrapped = wrap->value.head;
  if (unwrapped == NULL)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
            "failed to transform attribute '%s'", attrWild);
    return true;
  }

  //
  // Root: rawResponse prevents renderHook from running ldEntityToApi again
  // (would misinterpret sub-attribute objects as entity-level wrappers).
  // Compaction and @context injection still run.
  //
  corRest.out.responseTree   = unwrapped;
  corRest.out.httpStatusCode = 200;
  corNgsild.rawResponse      = true;
  return true;
}



// -----------------------------------------------------------------------------
//
// getEntityAttr - with its EntityMap (TS 104-175 § 10.4.4.4 / TS 104-176 table 7.5.3.1-1): the entity is the local copy
//
bool getEntityAttr(void)
{
  const char* entityId = corRest.in.wildcard[0];
  RetrieveMap rm;

  retrieveMapOpen(&rm, entityId);
  entityAttrRetrieve(entityId);

  if (corRest.out.problemType == NULL)
  {
    retrieveMapSource(&rm, "@none", NULL);
    retrieveMapClose(&rm, entityId);
  }

  return true;
}
