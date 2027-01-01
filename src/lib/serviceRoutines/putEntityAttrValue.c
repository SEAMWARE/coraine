//
// FILE            putEntityAttrValue.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// PUT /ngsi-ld/v1/entities/{entityId}/attrs/{attrId}/value
//
// Set Attribute Value (TS 104-176 § 7.6.3.2 / TS 104-175 § 10.2.6). The request
// body is a "value only" Attribute Fragment: the bare value itself (a JSON
// Primitive, Object or Array), NOT a JSON-LD document — so it is never
// @context-expanded (ldParseHook leaves it raw). The target Attribute must
// already exist; its type is preserved and only the value is replaced.
//
// Implemented by synthesizing the equivalent Attribute Fragment
// ({ <valueMember>: <body> }) from the existing attribute's type and delegating
// to patchEntityAttr — that reuses the merge (RFC 7396, preserves type +
// sub-attributes) and the distributed-operation forwarding (204 / 207).
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp

#include "corRest/CorRestState.h"                      // corRest

#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeChildAdd
#include "corTree/corTreeLookup.h"                   // corTreeLookup

#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdExpandTree.h"                 // corLdExpandTree
#include "corJsonld/corLdInit.h"                       // corLdCoreContext

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild, ldContextResolve
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_OBSERVED_AT, LD_VOCAB_NGSILD_NULL
#include "corNgsild/ldTermId.h"                          // ldNodeRename
#include "corNgsild/ldObjectList.h"                      // ldListInputReduce

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                               // Tenant

#include "serviceRoutines/patchEntityAttr.h"         // patchEntityAttr
#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck
#endif
#include "serviceRoutines/putEntityAttrValue.h"      // Own interface
#include "serviceRoutines/attrPathEntityMember.h"    // attrPathEntityMember
#include "serviceRoutines/entityTypeSelected.h"      // entityTypeSelected



// -----------------------------------------------------------------------------
//
// valueMemberForType - the value-holding member name for an attribute type
//
static const char* valueMemberForType(const char* typeStr)
{
  if (typeStr == NULL)                              return "value";
  if (strcmp(typeStr, "Relationship")     == 0)     return "object";
  if (strcmp(typeStr, "LanguageProperty") == 0)     return "languageMap";
  if (strcmp(typeStr, "VocabProperty")    == 0)     return "vocab";
  if (strcmp(typeStr, "JsonProperty")     == 0)     return "json";
  if (strcmp(typeStr, "ListProperty")     == 0)     return "valueList";
  if (strcmp(typeStr, "ListRelationship") == 0)     return "objectList";
  return "value";  // Property, GeoProperty
}



// -----------------------------------------------------------------------------
//
// putEntityAttrValue -
//
bool putEntityAttrValue(void)
{
  const char* entityId = corRest.in.wildcard[0];
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // first: a 404 below would tell what exists to a request that may not know
    return true;
#endif
  const char* attrWild = corRest.in.wildcard[1];
  CorNode*    valueP   = corRest.in.requestTree;  // raw value (NOT @context-expanded)

  if (valueP == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Request", "a value-only request body is required");
    return true;
  }

  // A value-only body is plain JSON — it carries no @context, so ld+json is
  // not a meaningful Content-Type for it.
  if (corRest.in.contentType != NULL && strstr(corRest.in.contentType, "ld+json") != NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Request",
            "a value-only body is plain JSON (no @context); use Content-Type application/json");
    return true;
  }

  ldContextResolve();

  CorLdContext* ctxP    = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*  attrIri = corLdExpand(ctxP, attrWild, &corRest.kalloc, NULL, NULL);
  if (attrIri == NULL) attrIri = attrWild;

  if (attrPathEntityMember(attrWild, attrIri, "modified") == true)
    return true;



  //
  // The target Attribute must already exist (value-only cannot create it, and
  // its type — which is preserved — tells us which member the value goes into).
  //
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  CorNode* entityP = NULL;
  int     r       = db.entityRetrieve(tenantP, entityId, &entityP);

  if ((r == DB_OK) && (entityTypeSelected(entityP) == false))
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

  CorNode* attrWrapperP = corTreeLookup(entityP, attrIri);
  if (attrWrapperP == NULL || attrWrapperP->type != CorObject)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute not found",
            "attribute '%s' not found in entity '%s'", attrWild, entityId);
    return true;
  }

  // Storage keys each instance by datasetId ("@none" for the default); the type
  // lives on the instance object. § 10.2.6.4: with ?datasetId the target is that
  // instance, without it the default one - and it must exist (ResourceNotFound).
  const char* datasetId   = corNgsild.datasetId;
  CorNode*    targetInstP = corTreeLookup(attrWrapperP, (datasetId != NULL) ? datasetId : "@none");

  if ((targetInstP == NULL) && (datasetId != NULL))
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
            "no instance of attribute '%s' with datasetId '%s' on entity '%s'", attrWild, datasetId, entityId);
    return true;
  }

  CorNode*    firstInstP = attrWrapperP->value.head;
  if (targetInstP == NULL) targetInstP = firstInstP;
  CorNode*    typeNodeP  = (targetInstP != NULL) ? corTreeLookup(targetInstP, "type") : NULL;
  const char* typeStr    = (typeNodeP != NULL && typeNodeP->type == CorString) ? typeNodeP->value.s : NULL;
  const char* member     = valueMemberForType(typeStr);

  // § 10.2.6.4 — if the target (default) instance previously carried an observedAt
  // sub-attribute, the value-only set updates it to the ?observedAt param when
  // supplied (handled by the merge's observedAt injection) or REMOVES it when no
  // ?observedAt is given. The removal is expressed with the NGSI-LD Null marker on
  // the synthesized fragment (§ 5.4).
  bool hadObservedAt = (targetInstP != NULL) && (corTreeLookup(targetInstP, LD_VOCAB_OBSERVED_AT) != NULL);

  // § 10.2.6.4 — a null value (or the urn:ngsi-ld:null sentinel) is invalid,
  // except for a JsonProperty whose json value may legitimately be null.
  bool isJsonProperty = (typeStr != NULL && strcmp(typeStr, "JsonProperty") == 0);
  if (!isJsonProperty)
  {
    if (valueP->type == CorNull ||
        (valueP->type == CorString && valueP->value.s != NULL && strcmp(valueP->value.s, "urn:ngsi-ld:null") == 0))
    {
      // § 10.2.6.4: a null / urn:ngsi-ld:null body raises InvalidRequest
      // specifically (not the generic BadRequestData).
      ldError(400, LD_ERROR_INVALID_REQUEST, "Invalid Request",
              "a null value-only body is not allowed for attribute '%s'", attrWild);
      return true;
    }
  }

  //
  // Synthesize the equivalent Attribute Fragment { type, <member>: <body> } and
  // hand it to patchEntityAttr. The existing type is echoed (§ 10.2.6.4 — the
  // type is preserved): it matches patchEntityAttr's type-change guard and keeps
  // the value-shape unambiguous (e.g. a GeoProperty's GeoJSON object must not be
  // mis-inferred as a Property). Sub-attributes are untouched by the merge.
  //
  CorNode* fragP = corTreeObject(corRest.kallocP, NULL);
  if (typeStr != NULL)
    corTreeChildAdd(fragP, corTreeString(corRest.kallocP, "type", typeStr));
  ldNodeRename(valueP, (char*) member);
  corTreeChildAdd(fragP, valueP);

  if (datasetId != NULL)                            // patchEntityAttr targets the instance the fragment names
    corTreeChildAdd(fragP, corTreeString(corRest.kallocP, "datasetId", (char*) datasetId));

  // § 10.2.6.4 observedAt: remove it when the attribute had one and no ?observedAt
  // is supplied. When ?observedAt IS supplied the merge injects it into the
  // fragment (ldEntityMerge), so nothing extra is needed for the update case.
  if (hadObservedAt && corNgsild.observedAt == NULL)
    corTreeChildAdd(fragP, corTreeString(corRest.kallocP, LD_VOCAB_OBSERVED_AT, (char*) LD_VOCAB_NGSILD_NULL));

  // § 5.2.6.4.9 - the body became an objectList / valueList only here, so the request hook's list
  // reduction never saw it: {"object": <URI>} items become their URI, ["urn:ngsi-ld:null"] the Null
  ldListInputReduce(fragP);

  // Expand the synthesized fragment the way ldParseHook would for a normal
  // PATCH /attrs body (the raw value-only body itself was deliberately not
  // expanded). This gives a GeoProperty's GeoJSON / a JsonProperty's json the
  // proper opaque-value treatment in ldApiEntityToDbModel; for a primitive it
  // is a no-op. The fragment has no @context, so the context is unchanged.
  corLdExpandTree(fragP, ctxP, &corRest.kalloc);

  corRest.in.requestTree = fragP;

  return patchEntityAttr();  // merge + distops; 204 (or 207 on partial distop failure)
}
