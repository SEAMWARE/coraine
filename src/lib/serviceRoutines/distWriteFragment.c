//
// FILE            distWriteFragment.c
//
// Copyright 2027 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <string.h>                                   // strcmp

#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeChildAdd
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize
#include "corRest/corRest.h"                          // corRest

#include "corNgsild/LdRegCache.h"                     // LdRegCacheItem, LdRegInfo
#include "corNgsild/ldDistOp.h"                       // ldRegInfoCoversEntity
#include "corNgsild/ldEntityFragment.h"               // ldEntityFragmentForInfo
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*
#include "corNgsild/LdGeoRel.h"                       // LdGeoRel, LdGeoWithin

#include "db/DbDriver.h"                              // db

#include "serviceRoutines/distWriteFragment.h"        // Own interface



// -----------------------------------------------------------------------------
//
// stringV - the strings of a member that is a string or an array of them, NULL-terminated; NULL: it has none
//
static char** stringV(CorNode* nodeP)
{
  if (nodeP == NULL)
    return NULL;

  int n = (nodeP->type == CorString) ? 1 : 0;

  if (nodeP->type == CorArray)
  {
    for (CorNode* sP = nodeP->value.head; sP != NULL; sP = sP->next)
      if (sP->type == CorString) n++;
  }

  if (n == 0)
    return NULL;

  char** v  = (char**) corAlloc(&corRest.kalloc, (n + 1) * sizeof(char*));
  int    ix = 0;

  if (v == NULL)
    return NULL;

  if (nodeP->type == CorString)
    v[ix++] = nodeP->value.s;
  else
  {
    for (CorNode* sP = nodeP->value.head; sP != NULL; sP = sP->next)
      if (sP->type == CorString) v[ix++] = sP->value.s;
  }

  v[ix] = NULL;
  return v;
}



// -----------------------------------------------------------------------------
//
// distWriteTypeV -
//
char** distWriteTypeV(CorNode* entityP)
{
  return stringV(corTreeLookup(entityP, "type"));
}



// -----------------------------------------------------------------------------
//
// distWriteScopeV -
//
char** distWriteScopeV(CorNode* entityP)
{
  return stringV(corTreeLookup(entityP, "scope"));
}



// -----------------------------------------------------------------------------
//
// distWriteHasAttribute -
//
bool distWriteHasAttribute(CorNode* entityP)
{
  if ((entityP == NULL) || (entityP->type != CorObject))
    return false;

  for (CorNode* memberP = entityP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if ((memberP->name == NULL) || (memberP->name[0] == '@'))
      continue;

    CorTerm term = ldTermId(memberP);

    if ((term != CorTermId) && (term != CorTermType))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// wrapApiGeoPropAsStorage - synthesize a minimal storage-format entity that
// holds just one GeoProperty, for passing to db.geoMatchFunc.
//
// Dispatch runs on the API-form entity (pre-ldApiEntityToDbModel), so the
// entity's `location` is `{type: "GeoProperty", value: {...}}` at top level.
// db.geoMatchFunc's entityGeoPropGet expects storage-format — wrap as
// `{ <propIri>: { @none: {type: "GeoProperty", value: {...}} } }`.
//
// Returns NULL if the entity has no attribute at apiPropName (or it's
// malformed) — caller treats that as "no geo property on entity".
//
static CorNode* wrapApiGeoPropAsStorage(CorNode* entityP, const char* apiPropName,
                                       const char* storagePropIri)
{
  CorNode* attrP = corTreeLookup(entityP, apiPropName);
  if (attrP == NULL || attrP->type != CorObject)
    return NULL;

  CorNode* synthetic = corTreeObject(corRest.kallocP, NULL);
  CorNode* prop     = corTreeObject(corRest.kallocP, (char*) storagePropIri);
  CorNode* wrapInst = corTreeObject(corRest.kallocP, "@none");

  // Borrow children of the API attr (type / value) into @none wrapper
  for (CorNode* c = attrP->value.head; c != NULL; c = c->next)
  {
    CorNode* linked = corTreeClone(corRest.kallocP, c);
    corTreeChildAdd(wrapInst, linked);
  }

  corTreeChildAdd(prop, wrapInst);
  corTreeChildAdd(synthetic, prop);
  return synthetic;
}



// -----------------------------------------------------------------------------
//
// distWriteGeoCovers -
//
// For each of the three geo fields the CSR may declare
// (location / observationSpace / operationSpace), check that the
// entity's matching GeoProperty lies within the CSR's declared
// boundary. Uses the DB plugin's registered GEOS callback so
// corNgsild/coraine main need no direct GEOS dependency.
//
// Behaviour:
//   - CSR has no geo fields → match (not restricted).
//   - db.geoMatchFunc unavailable → match (cannot enforce; conservative).
//   - CSR has a geo field but entity lacks the corresponding GeoProperty
//     → NO match (geo-scoped CSR cannot apply to a location-less entity).
//
bool distWriteGeoCovers(LdRegCacheItem* csr, CorNode* entityP)
{
  if (csr->locationP == NULL && csr->observationSpaceP == NULL && csr->operationSpaceP == NULL)
    return true;

  if (db.geoMatchFunc == NULL)
    return true;

  // Pair each CSR geo field with the entity's API-form attr name and its
  // expanded IRI (as used by db.geoMatchFunc internally on stored entities).
  struct {
    CorNode*     csrGeom;
    const char*  apiName;
    const char*  storageIri;
  } pairs[] = {
    { csr->locationP,         "location",         "https://uri.etsi.org/ngsi-ld/location"         },
    { csr->observationSpaceP, "observationSpace", "https://uri.etsi.org/ngsi-ld/observationSpace" },
    { csr->operationSpaceP,   "operationSpace",   "https://uri.etsi.org/ngsi-ld/operationSpace"   },
  };

  LdGeoRel georel = { LdGeoWithin, -1, -1 };

  for (int i = 0; i < 3; i++)
  {
    if (pairs[i].csrGeom == NULL)
      continue;

    CorNode* typeP  = corTreeLookup(pairs[i].csrGeom, "type");
    CorNode* coordsP = corTreeLookup(pairs[i].csrGeom, "coordinates");
    if (typeP == NULL || typeP->type != CorString || coordsP == NULL)
      continue;

    CorNode* synthetic = wrapApiGeoPropAsStorage(entityP, pairs[i].apiName, pairs[i].storageIri);
    if (synthetic == NULL)
      return false;   // entity has no matching geo property → fail this CSR

    int   cbSize = corJsonFastRenderSize(coordsP) + 1;
    char* cbuf   = (char*) corAlloc(&corRest.kalloc, cbSize);
    corJsonFastRender(coordsP, cbuf);

    if (!db.geoMatchFunc(synthetic, &georel, typeP->value.s, cbuf, pairs[i].storageIri))
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// distWriteFragment -
//
CorNode* distWriteFragment(CorNode* entityP, LdRegCacheItem* csr, const char* entityId, char** typeV, bool bare, bool detach)
{
  CorNode* fragmentP = NULL;

  for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
  {
    if (ldRegInfoCoversEntity(riP, entityId, typeV) == false)
      continue;

    if (bare == true)
    {
      if (riP->attributeNamesV != NULL)               // a part for named Attributes: the Entity has none of them
        continue;

      return corTreeClone(corRest.kallocP, entityP);
    }

    CorNode* partP = ldEntityFragmentForInfo(entityP, riP, corRest.kallocP, detach);

    if (partP == NULL)
      continue;

    if (fragmentP == NULL)
    {
      fragmentP = partP;
      continue;
    }

    //
    // One more part of the same registration: its Attributes beside the first one's, each of them once
    //
    CorNode* nextP;
    for (CorNode* memberP = partP->value.head; memberP != NULL; memberP = nextP)
    {
      nextP = memberP->next;

      if ((memberP->name != NULL) && (corTreeLookup(fragmentP, memberP->name) == NULL))
      {
        memberP->next = NULL;
        corTreeChildAdd(fragmentP, memberP);
      }
    }
  }

  return fragmentP;
}
