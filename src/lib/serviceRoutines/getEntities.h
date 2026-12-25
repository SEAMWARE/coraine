//
// FILE            getEntities.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#ifndef GET_ENTITIES_H
#define GET_ENTITIES_H

#include <stdbool.h>                              // bool

#include "corAlloc/CorAllocStruct.h"                 // CorAlloc
#include "corJsonld/CorLdContext.h"                 // CorLdContext
#include "corNgsild/LdQ.h"                          // LdQNode
#include "corNgsild/LdRegCache.h"                   // LdRegCacheItem



// -----------------------------------------------------------------------------
//
// GET_ENTITIES_PARAM_PAGE - ?pageAfter and ?pageBefore, the page position of GET /entities (one bit, both)
//
// A position in the default order (createdAt, id) that the links of a local query name instead of an
// offset - see getEntities.c, PagePosition. A bit of corRest's extension field, the broker's own parameters'
// (seRequest.h has the list).
//
#define GET_ENTITIES_PARAM_PAGE  (1ULL << 59)



#if COR_FEATURE_AUTO_ENTITY_MAP
// -----------------------------------------------------------------------------
//
// AutoEntityMaps - which queries get an EntityMap the client did not ask for (--autoEntityMaps)
//
// A distributed query is paginated through a map - the sources are not asked for offset/limit, so
// without one there is no correct second page. A local query pages by offset/limit in the store, and
// an automatic map for it costs its first page an extra query for the ids of every match (and the
// maps' memory); it buys pages that are slices of the set as it was at the first page. The default
// is the distributed ones only (doc/installation.md#entitymaps has the measured cost).
//
typedef enum AutoEntityMaps
{
  AutoEntityMapsNone,           // none - a map only when a client asks for one
  AutoEntityMapsDistributed,    // the queries forwarded to Context Sources (the default)
  AutoEntityMapsAll             // every query of more than one page, local ones included
} AutoEntityMaps;

extern AutoEntityMaps autoEntityMaps;
#endif



// -----------------------------------------------------------------------------
//
// getEntities -
//
extern bool getEntities(void);



// -----------------------------------------------------------------------------
//
// ForwardUnit - one forward to a Context Source, cut from one part of its registration
//
// A forward never asks a source for more than its registration covers (TS 104-175 § 9.3.2): the
// types, the entities and the attributes of one RegistrationInfo. One query string cannot say
// "Vehicle:2 or any OffStreetParking", so a registration whose parts differ in what they pin is
// asked once per part:
//
//   - the EntityInfos of a RegistrationInfo with a type only: one forward, their types, and the
//     client's own id / idPattern (narrower than the registration, so passed on)
//   - the EntityInfos with an id: one forward per type, type=<T>&id=<the ids of T> - the client's
//     ids or idPattern pick from those ids, never add to them
//   - an EntityInfo with an idPattern: one forward, type=<T>&idPattern=<its pattern> - or, if the
//     client gave ids, the ids the pattern matches. The client's own idPattern is applied to the
//     answer (applyResultFilters), since a query string carries one idPattern only.
//   - a RegistrationInfo without entities: the client's types and ids, its attributes
//
// The attributes of every forward are the RegistrationInfo's, intersected with the wanted ones
// (intersectAndPick). A part the query does not reach gives no forward; a registration without
// any gives none at all.
//
typedef struct ForwardUnit
{
  char**       typeV;      // the types asked for (expanded), NULL = the client's (none given)
  bool         clientIds;  // the client's id / idPattern go on the forward
  const char*  idParam;    // "&id=..." / "&idPattern=..." of the registration part, or ""
  const char** idV;        // the ids of idParam's "&id=" (decoded), NULL when it has none
  int          idN;        // number of ids in idV
  char**       attrsV;     // the RegistrationInfo's attributeNames (NULL = all)
} ForwardUnit;



// -----------------------------------------------------------------------------
//
// csrForwardUnits - the forwards a registration gets for the request's types, ids and idPattern (see ForwardUnit)
//
extern ForwardUnit* csrForwardUnits(LdRegCacheItem* csr, int* unitNP, CorAlloc* kaP);



// -----------------------------------------------------------------------------
//
// compactForUrl - an expanded IRI compacted via ctx, safe as a URL query-string value
//
extern const char* compactForUrl(CorLdContext* ctx, const char* iri, CorAlloc* kaP);



// -----------------------------------------------------------------------------
//
// bindEntityMapFilters - a page of an EntityMap: its filters the map's (§ 9.6 "the same parameters") - a
// different or a new one 400 (answered: true), one left out put back from the map
//
struct LdEntityMap;
extern bool bindEntityMapFilters(struct LdEntityMap* mapP);

// -----------------------------------------------------------------------------
//
// mapEntryLive - entryP, or the first entry after it, that is still in the map (not dropped), NULL: none
//
struct LdEntityMapEntry;
extern struct LdEntityMapEntry* mapEntryLive(struct LdEntityMapEntry* entryP);

// -----------------------------------------------------------------------------
//
// attrsSelection - `attrs` as a selection: an existence term per attribute, in OR, AND the q given (NULL: none)
//
extern LdQNode* attrsSelection(LdQNode* qP, char** attrsV, CorAlloc* kaP);



#endif  // GET_ENTITIES_H
