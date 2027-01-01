//
// FILE            ldLinkedEntities.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// NGSI-LD § 7.7 — linked-entity retrieval (flat representation).
//
#include <stdlib.h>                                   // calloc, free
#include <string.h>                                   // strcmp, strdup, memcpy

#include "corBase/corMemory.h"                        // corMalloc, corCalloc, corRealloc
#include "corAlloc/corAlloc.h"                        // corAlloc

#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeBuilder.h"                   // corTreeArray, corTreeChildAdd
#include "corJson/corJsonParse.h"                     // corJsonParse

#include "corRest/CorRestState.h"                       // corRest
#include "corRest/CorRestVerb.h"                        // CorVerbGet

#include "corNgsild/LdVocab.h"                         // LD_VOCAB_HAS_OBJECT
#include "corNgsild/CorNgsild.h"                       // ldDistributed, corNgsild
#include "corNgsild/LdProj.h"                          // LdProjItem, ldProjectionFindChild, ldProjectionTopLevelNames
#include "corNgsild/ldPickOmit.h"                      // ldPickOmit
#include "corNgsild/LdRegCache.h"                      // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                      // ldRegCacheMatchForRetrieve
#include "corNgsild/ldDistOp.h"                        // ldDistOpSendReceive, ldDistOpCsrWouldLoop
#include "corNgsild/ldCsourceAlias.h"                  // ldCsourceAliasForTenant
#include "corNgsild/ldApiEntityToDbModel.h"            // ldApiEntityToDbModel
#include "corNgsild/ldStripAtContext.h"                // ldStripAtContext
#include "corNgsild/ldTermId.h"                        // ldTermId, CorTerm*

#include "corJsonld/corLdExpandTree.h"                  // corLdExpandTree

#include "db/DbDriver.h"                              // db, DB_OK
#include "db/Tenant.h"                                // Tenant

#include "serviceRoutines/getEntity.h"               // distributedRetrieveOne, DistRetrieveErr

#include "linkedEntities/ldLinkedEntities.h"          // Own interface


// -----------------------------------------------------------------------------
//
// isRelationshipType - a Relationship or a ListRelationship: both link to entities
//
static bool isRelationshipType(const char* type)
{
  return (strcmp(type, "Relationship") == 0) || (strcmp(type, "ListRelationship") == 0);
}



// -----------------------------------------------------------------------------
//
// targetsNode - the API-format member that holds the target URIs: a Relationship's object, a ListRelationship's
//               objectList
//
static CorNode* targetsNode(CorNode* instP, const char* type)
{
  return corTreeLookup(instP, (type[0] == 'L') ? "objectList" : "object");
}



// -----------------------------------------------------------------------------
//
// itemUriString - a target URI: a string, or an objectList item {"object": <URI>}; NULL for anything else
//
static const char* itemUriString(CorNode* itemP)
{
  if (itemP->type == CorString)
    return itemP->value.s;

  if ((itemP->type == CorObject) && (itemP->value.head != NULL) && (itemP->value.head->next == NULL) &&
      (itemP->value.head->type == CorString) && (ldTermId(itemP->value.head) == CorTermObject))
    return itemP->value.head->value.s;

  return NULL;
}



// -----------------------------------------------------------------------------
//
// VisitedNode - linked list of entity ids already added to the result
//
typedef struct VisitedNode
{
  const char*         id;       // borrowed pointer into the entity tree
  struct VisitedNode* next;
} VisitedNode;



static bool visitedContains(VisitedNode* head, const char* id)
{
  for (VisitedNode* n = head; n != NULL; n = n->next)
    if (n->id != NULL && strcmp(n->id, id) == 0)
      return true;
  return false;
}



static VisitedNode* visitedAppend(VisitedNode* head, const char* id)
{
  VisitedNode* n = (VisitedNode*) corCalloc(1, sizeof(VisitedNode));
  if (n == NULL)                                     // visited again, perhaps: the join level ends it
    return head;

  n->id   = id;
  n->next = head;
  return n;
}



static void visitedFree(VisitedNode* head)
{
  while (head != NULL)
  {
    VisitedNode* next = head->next;
    free(head);
    head = next;
  }
}



//
// visitedSeedFromContainedBy - pre-populate the visited set with the
// entity ids that came in via ?containedBy= (§ 10.4.2.4 cycle prevention
// for linked-entity retrieval). Returns the new head — or the input
// head when ?containedBy is absent. Callers must visitedFree() the
// returned head.
//
static VisitedNode* visitedSeedFromContainedBy(VisitedNode* head)
{
  if (corNgsild.containedByV == NULL) return head;
  for (int i = 0; corNgsild.containedByV[i] != NULL; i++)
    head = visitedAppend(head, corNgsild.containedByV[i]);
  return head;
}



// -----------------------------------------------------------------------------
//
// entityIdOf - extract the "id" of an entity tree (borrowed pointer)
//
static const char* entityIdOf(CorNode* entityP)
{
  if (entityP == NULL || entityP->type != CorObject)
    return NULL;

  CorNode* idP = corTreeLookup(entityP, "id");
  if (idP == NULL || idP->type != CorString)
    return NULL;

  return idP->value.s;
}



// -----------------------------------------------------------------------------
//
// linkedFetchOne - § 7.7 entity lookup, local DB first, then dist-op
//
// Tries db.entityRetrieve in storage shape first. On miss, walks the
// tenant's reg-cache for any registration covering this id (across all
// modes), forwards GET /entities/{id} via ldDistOpSendReceive, parses
// the API-shape response, and converts to storage via
// ldApiEntityToDbModel so the caller (walker / q-evaluator) sees one
// consistent shape.
//
// Returns 0 on success and *entityPP set; non-zero on miss.
//
int linkedFetchOne(const char* entityId, char** objectTypeV, bool typedRemoteOnly, CorNode** entityPP, Tenant* tenantP)
{
  if (entityId == NULL || entityPP == NULL || tenantP == NULL)
    return -1;

  *entityPP = NULL;

  // ---------------------------------------------------------------------------
  // § 7.7.1 join retrieval. Assemble the (possibly split) target from the
  // local copy + every type-matched registration — same § 8.5.3 merge a
  // top-level retrieveEntity does. objectType is both the fan-out GATE (a
  // non-local target with no type is left as a bare object URI, not followed)
  // and the type that SCOPES the registration lookup so the GET reaches only
  // the sources serving that type.
  // ---------------------------------------------------------------------------
  if (typedRemoteOnly)
  {
    if (objectTypeV != NULL && ldDistributed && tenantP->regCacheP != NULL)
    {
      DistRetrieveErr err     = {0};
      bool            matched = false;
      CorNode*        merged  = distributedRetrieveOne(entityId, objectTypeV, NULL, tenantP, true, &matched, &err, NULL, NULL);
      if (matched && merged != NULL)
      {
        *entityPP = merged;
        return 0;
      }
      // No type-matched source (or an exclusive source failed) — fall back to
      // the local part; a missed remote link is not fatal to the join.
    }

    // Gate / fallback: local part only. A non-local typeless target (or one
    // whose type matches no registration) is followed only if held locally.
    if (db.entityRetrieve != NULL)
    {
      int r = db.entityRetrieve(tenantP, entityId, entityPP);
      if (r == DB_OK && *entityPP != NULL)
        return 0;
    }
    return -1;
  }

  // ---------------------------------------------------------------------------
  // q-filter evaluation / notification linked-entity inclusion: ASSEMBLE the
  // (possibly split) target by id — the local copy MERGED with every
  // registration covering the id (§ 8.5.3), exactly as a top-level
  // retrieveEntity does. No § 7.7.1 objectType gate (following the link is
  // required to evaluate the predicate / include the entity; the id alone
  // drives the lookup, so type does NOT scope it). This is what lets a
  // predicate on a split-off REMOTE attribute see it — a local-only fetch
  // would miss the remote half of a split target.
  // ---------------------------------------------------------------------------
  if (ldDistributed && tenantP->regCacheP != NULL)
  {
    DistRetrieveErr err     = {0};
    bool            matched = false;
    CorNode*        merged  = distributedRetrieveOne(entityId, NULL, NULL, tenantP, true, &matched, &err, NULL, NULL);
    if (matched && merged != NULL)
    {
      *entityPP = merged;
      return 0;
    }
    // No registration contributed — fall through to the local part.
  }

  if (db.entityRetrieve != NULL)
  {
    int r = db.entityRetrieve(tenantP, entityId, entityPP);
    if (r == DB_OK && *entityPP != NULL)
      return 0;
  }

  return -1;
}



// -----------------------------------------------------------------------------
//
// instObjectTypeV - NULL-terminated array of a Relationship instance's
// objectType value(s), or NULL when the instance carries no objectType.
//
// objectType is @vocab-coerced (core context, annex B: "@type":"@vocab"),
// so the stored value(s) are already expanded type IRIs — the same
// namespace the reg-cache matches on. Both the single-string and the
// String[] form (§ 5.2.6.4.4) are handled.
//
static char** instObjectTypeV(CorNode* instP)
{
  CorNode* otP = corTreeLookup(instP, "objectType");
  if (otP == NULL)
    return NULL;

  if (otP->type == CorString && otP->value.s != NULL)
  {
    char** v = (char**) corAlloc(&corRest.kalloc, 2 * sizeof(char*));
    v[0] = otP->value.s;
    v[1] = NULL;
    return v;
  }

  if (otP->type == CorArray)
  {
    int n = 0;
    for (CorNode* eP = otP->value.head; eP != NULL; eP = eP->next)
      if (eP->type == CorString && eP->value.s != NULL)
        n++;
    if (n == 0)
      return NULL;

    char** v = (char**) corAlloc(&corRest.kalloc, (n + 1) * sizeof(char*));
    int    i = 0;
    for (CorNode* eP = otP->value.head; eP != NULL; eP = eP->next)
      if (eP->type == CorString && eP->value.s != NULL)
        v[i++] = eP->value.s;
    v[i] = NULL;
    return v;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// flatBfs - BFS body shared by single-primary and array expanders
//
// Seeded with `frontier`, BFS up to `joinLevel` hops; each newly-fetched
// target is appended to `outArr` and tracked in **visitedPP. Caller owns
// the initial frontier malloc; the helper frees it (and the per-level
// next-frontier).
//
// Flat-BFS frontier carries per-entity pick/omit sub-trees so the
// projection's `parent{child1,child2}` clause applies to entities reached
// via that parent relationship — and recurses into deeper {…} clauses
// across BFS levels.
typedef struct FlatFrontier
{
  CorNode*     entityP;
  LdProjItem*  pickSub;
  LdProjItem*  omitSub;
} FlatFrontier;



// -----------------------------------------------------------------------------
//
// flatAddTarget - follow one Relationship target URI, append it to the flat
// result and to the next BFS frontier
//
// Shared by the single-valued and multivalued (§ C.2.2.1.3, `object` is an
// array) cases so both follow the identical fetch / § 7.7.1 gate / pick-omit /
// visited-set path. A miss (unfollowable or already visited) is a no-op.
//
static void flatAddTarget(const char*    tid,
                          CorNode*       instP,
                          CorNode*       outArr,
                          LdProjItem*    subPick,
                          LdProjItem*    subOmit,
                          Tenant*        tenantP,
                          VisitedNode**  visitedPP,
                          FlatFrontier** nextFrontierPP,
                          int*           nextCountP,
                          int*           nextCapP)
{
  if (tid == NULL || visitedContains(*visitedPP, tid))
    return;

  CorNode* targetEntityP = NULL;
  int     r             = linkedFetchOne(tid, instObjectTypeV(instP), true, &targetEntityP, tenantP);
  if (r != 0 || targetEntityP == NULL)
  {
    *visitedPP = visitedAppend(*visitedPP, tid);
    return;
  }

  // Apply pick/omit on the linked entity in storage form (the projection
  // trees carry expanded IRIs). renderHook converts to API form afterwards.
  if (subPick != NULL || subOmit != NULL)
  {
    char** subPickV = (subPick != NULL) ? ldProjectionTopLevelNames(subPick, &corRest.kalloc, true)  : NULL;
    char** subOmitV = (subOmit != NULL) ? ldProjectionTopLevelNames(subOmit, &corRest.kalloc, false) : NULL;
    ldPickOmit(targetEntityP, subPickV, subOmitV);
  }

  corTreeChildAdd(outArr, targetEntityP);
  *visitedPP = visitedAppend(*visitedPP, entityIdOf(targetEntityP));

  if (*nextCountP >= *nextCapP)
  {
    *nextCapP       = (*nextCapP == 0) ? 8 : (*nextCapP) * 2;
    *nextFrontierPP = (FlatFrontier*) corRealloc(*nextFrontierPP, (*nextCapP) * sizeof(FlatFrontier));
  }
  (*nextFrontierPP)[*nextCountP].entityP = targetEntityP;
  (*nextFrontierPP)[*nextCountP].pickSub = subPick;
  (*nextFrontierPP)[*nextCountP].omitSub = subOmit;
  (*nextCountP)++;
}


static void flatBfs(CorNode*        outArr,
                    FlatFrontier*   frontier,
                    int             frontierCount,
                    int             joinLevel,
                    Tenant*         tenantP,
                    VisitedNode**   visitedPP)
{
  if (frontier == NULL || frontierCount <= 0)
    return;
  if (joinLevel < 1 || tenantP == NULL)
  {
    free(frontier);
    return;
  }

  for (int depth = 0; depth < joinLevel; depth++)
  {
    FlatFrontier* nextFrontier      = NULL;
    int           nextFrontierCount = 0;
    int           nextFrontierCap   = 0;

    for (int i = 0; i < frontierCount; i++)
    {
      CorNode*    fromP    = frontier[i].entityP;
      LdProjItem* fromPick = frontier[i].pickSub;
      LdProjItem* fromOmit = frontier[i].omitSub;

      // Walk the from-entity's relationship attributes, fetching each
      // target with the projection sub-tree determined by the from-side
      // pick/omit's child for THIS attribute name.
      for (CorNode* attrP = fromP->value.head; attrP != NULL; attrP = attrP->next)
      {
        if (attrP->name == NULL)                                      continue;
        if (attrP->name[0] == '@')                                    continue;
        if (attrP->type != CorObject)                                 continue;
        if (ldTermId(attrP) == CorTermId)          continue;
        if (ldTermId(attrP) == CorTermType)        continue;
        if (ldTermId(attrP) == CorTermCreatedAt)   continue;
        if (ldTermId(attrP) == CorTermModifiedAt)  continue;
        if (ldTermId(attrP) == CorTermScope)       continue;

        LdProjItem* subPick = ldProjectionFindChild(fromPick, attrP->name);
        LdProjItem* subOmit = ldProjectionFindChild(fromOmit, attrP->name);

        for (CorNode* instP = attrP->value.head; instP != NULL; instP = instP->next)
        {
          if (instP->type != CorObject)
            continue;

          CorNode* typeP = corTreeLookup(instP, "type");
          if (typeP == NULL || typeP->type != CorString)              continue;
          if (!isRelationshipType(typeP->value.s))                   continue;

          CorNode* valP = corTreeLookup(instP, "value");
          if (valP == NULL)
            continue;

          // § C.2.2.1.3: a single-valued object is one target URI; a
          // multivalued object (`value` is an array) is a set of target URIs
          // — each followable target entity is appended to the flat array.
          if (valP->type == CorString)
            flatAddTarget(valP->value.s, instP, outArr, subPick, subOmit, tenantP,
                          visitedPP, &nextFrontier, &nextFrontierCount, &nextFrontierCap);
          else if (valP->type == CorArray)
          {
            for (CorNode* oP = valP->value.head; oP != NULL; oP = oP->next)
              if (oP->type == CorString)
                flatAddTarget(oP->value.s, instP, outArr, subPick, subOmit, tenantP,
                              visitedPP, &nextFrontier, &nextFrontierCount, &nextFrontierCap);
          }
        }
      }
    }

    free(frontier);
    frontier      = nextFrontier;
    frontierCount = nextFrontierCount;

    if (frontierCount == 0)
      break;
  }

  free(frontier);
}



// -----------------------------------------------------------------------------
//
// ldLinkedEntitiesFlat -
//
CorNode* ldLinkedEntitiesFlat(CorNode* primaryP, int joinLevel, Tenant* tenantP)
{
  CorNode* outArr = corTreeArray(corRest.kallocP, NULL);
  if (primaryP == NULL)
    return outArr;

  const char* primaryId = entityIdOf(primaryP);
  if (primaryId == NULL)
  {
    corTreeChildAdd(outArr, primaryP);
    return outArr;
  }

  corTreeChildAdd(outArr, primaryP);

  VisitedNode*   visited  = visitedAppend(NULL, primaryId);
  visited                 = visitedSeedFromContainedBy(visited);
  FlatFrontier*  frontier = (FlatFrontier*) corMalloc(sizeof(FlatFrontier));
  frontier[0].entityP     = primaryP;
  frontier[0].pickSub     = corNgsild.pickTree;
  frontier[0].omitSub     = corNgsild.omitTree;
  flatBfs(outArr, frontier, 1, joinLevel, tenantP, &visited);

  visitedFree(visited);
  return outArr;
}



// -----------------------------------------------------------------------------
//
// ldLinkedEntitiesExpandArrayFlat -
//
void ldLinkedEntitiesExpandArrayFlat(CorNode* arrayP, int joinLevel, Tenant* tenantP)
{
  if (arrayP == NULL || arrayP->type != CorArray)
    return;
  if (arrayP->value.head == NULL)
    return;

  // Count primaries + seed visited-set with their ids
  VisitedNode* visited      = NULL;
  int          primaryCount = 0;
  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
  {
    const char* id = entityIdOf(eP);
    if (id != NULL)
      visited = visitedAppend(visited, id);
    primaryCount++;
  }
  visited = visitedSeedFromContainedBy(visited);

  // Build a frontier snapshot (corTreeChildAdd inside the BFS would otherwise
  // mutate the live ->next chain we're iterating). Each primary inherits
  // the request's top-level pick/omit sub-trees as its starting point.
  FlatFrontier* frontier = (FlatFrontier*) corMalloc(primaryCount * sizeof(FlatFrontier));
  int           idx      = 0;
  for (CorNode* eP = arrayP->value.head; eP != NULL && idx < primaryCount; eP = eP->next)
  {
    frontier[idx].entityP = eP;
    frontier[idx].pickSub = corNgsild.pickTree;
    frontier[idx].omitSub = corNgsild.omitTree;
    idx++;
  }

  flatBfs(arrayP, frontier, primaryCount, joinLevel, tenantP, &visited);

  visitedFree(visited);
}



// -----------------------------------------------------------------------------
//
// ldLinkedEntitiesExpandArrayInline - inline-expand each primary in arrayP
//
// Each primary gets its own per-primary visited-set: a target shared by
// two primaries is correctly inlined under both. (For flat the spec
// dedupes globally; inline is per-linking-entity by design.)
//
void ldLinkedEntitiesExpandArrayInline(CorNode* arrayP, int joinLevel, Tenant* tenantP)
{
  if (arrayP == NULL || arrayP->type != CorArray)
    return;

  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    ldLinkedEntitiesInline(eP, joinLevel, tenantP);
}



#include "corNgsild/ldEntityToApi.h"                   // ldEntityToApi
#include "corNgsild/ldStripSysAttrs.h"                 // ldStripSysAttrs



static void inlineWalk(CorNode* entityP, int remaining, VisitedNode** visitedPP, Tenant* tenantP, LdProjItem* pickTree, LdProjItem* omitTree);



// -----------------------------------------------------------------------------
//
// inlineFetchTarget - follow one Relationship target URI and return the
// inlined, API-shape linked entity (or NULL for an unfollowable / already
// visited target)
//
// Shared by the single-valued and multivalued (§ C.2.2.1.2, `object` is an
// array → `entity` becomes an array) cases: identical fetch / § 7.7.1 gate /
// recursion / pick-omit / API-conversion path. The caller attaches the result
// (single: as the `entity` sub-attribute; array: as one array element).
//
static CorNode* inlineFetchTarget(const char*  tid,
                                 CorNode*      instP,
                                 int           remaining,
                                 VisitedNode** visitedPP,
                                 Tenant*       tenantP,
                                 LdProjItem*   subPick,
                                 LdProjItem*   subOmit)
{
  if (tid == NULL || visitedContains(*visitedPP, tid))
    return NULL;

  CorNode* targetP = NULL;
  int     r       = linkedFetchOne(tid, instObjectTypeV(instP), true, &targetP, tenantP);
  if (r != 0 || targetP == NULL)
  {
    *visitedPP = visitedAppend(*visitedPP, tid);
    return NULL;
  }

  *visitedPP = visitedAppend(*visitedPP, entityIdOf(targetP));

  // Recurse while the target is still in storage shape so the storage walker
  // can find its Relationships. The target's pick/omit sub-trees become the
  // "current level" for one more step.
  inlineWalk(targetP, remaining - 1, visitedPP, tenantP, subPick, subOmit);

  // Apply pick/omit BEFORE API-conversion — the parsed projection trees carry
  // expanded IRIs, matching the storage form of attribute names.
  if (subPick != NULL || subOmit != NULL)
  {
    char** subPickV = (subPick != NULL) ? ldProjectionTopLevelNames(subPick, &corRest.kalloc, true)  : NULL;
    char** subOmitV = (subOmit != NULL) ? ldProjectionTopLevelNames(subOmit, &corRest.kalloc, false) : NULL;
    ldPickOmit(targetP, subPickV, subOmitV);
  }

  // Convert the target itself to API (post-order). Its inlined children are
  // already API-converted from the recursion above.
  ldEntityToApi(targetP, &corRest.kalloc);

  return targetP;
}



// -----------------------------------------------------------------------------
//
// inlineWalk - recursive depth-bounded traversal for the inline shape
//
// Post-order: descend storage targets first (so the storage walker can
// find their relationships), then call ldEntityToApi on each child
// before attaching to its parent. The primary stays in storage; the
// service routine's renderHook converts it.
//
static void inlineWalk(CorNode*      entityP,
                       int           remaining,
                       VisitedNode** visitedPP,
                       Tenant*       tenantP,
                       LdProjItem*   pickTree,
                       LdProjItem*   omitTree)
{
  if (entityP == NULL || remaining <= 0)
    return;

  for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if (attrP->name == NULL)                                      continue;
    if (attrP->name[0] == '@')                                    continue;
    if (attrP->type != CorObject)                                 continue;
    if (ldTermId(attrP) == CorTermId)          continue;
    if (ldTermId(attrP) == CorTermType)        continue;
    if (ldTermId(attrP) == CorTermCreatedAt)   continue;
    if (ldTermId(attrP) == CorTermModifiedAt)  continue;
    if (ldTermId(attrP) == CorTermScope)       continue;

    // § 7.3.2 / § 7.7 attribute projection: when pick/omit is
    // `parent{child1,child2}`, the {…} sub-projection applies to the
    // linked entity reached through `parent`. Compute the per-relationship
    // sub-trees here once; both inline-recursion and fetch-time
    // pick/omit at this level use them.
    LdProjItem* subPick = ldProjectionFindChild(pickTree, attrP->name);
    LdProjItem* subOmit = ldProjectionFindChild(omitTree, attrP->name);

    for (CorNode* instP = attrP->value.head; instP != NULL; instP = instP->next)
    {
      if (instP->type != CorObject)
        continue;

      CorNode* typeP = corTreeLookup(instP, "type");
      if (typeP == NULL || typeP->type != CorString)              continue;
      if (!isRelationshipType(typeP->value.s))                   continue;

      CorNode* valP = corTreeLookup(instP, "value");
      if (valP == NULL)                                           continue;

      bool        isList   = (typeP->value.s[0] == 'L');      // ListRelationship: entityList, an array always (§ 5.2.6.4.9)
      const char* listName = isList ? "entityList" : "entity";

      if ((valP->type == CorString) && !isList)
      {
        // Single-valued object → one `entity` sub-attribute (§ C.2.2.1.2).
        CorNode* targetP = inlineFetchTarget(valP->value.s, instP, remaining, visitedPP, tenantP, subPick, subOmit);
        if (targetP != NULL)
        {
          ldNodeRename(targetP, "entity");
          corTreeChildAdd(instP, targetP);
        }
      }
      else if ((valP->type == CorArray) || isList)
      {
        // Multivalued object → `entity` is an ARRAY holding one inlined linked
        // entity per followable target URI, in object order (§ C.2.2.1.2);
        // a ListRelationship's objectList → `entityList`, in list order.
        CorNode* entityArr = corTreeArray(corRest.kallocP, listName);
        CorNode* oP        = (valP->type == CorArray) ? valP->value.head : valP;
        CorNode* lastP     = (valP->type == CorArray) ? NULL : valP->next;
        for (; oP != lastP; oP = oP->next)
        {
          if (oP->type != CorString)                              continue;
          CorNode* targetP = inlineFetchTarget(oP->value.s, instP, remaining, visitedPP, tenantP, subPick, subOmit);
          if (targetP != NULL)
          {
            ldNodeRename(targetP, NULL);
            corTreeChildAdd(entityArr, targetP);
          }
        }
        if (entityArr->value.head != NULL)
          corTreeChildAdd(instP, entityArr);
      }
    }
  }
}



// -----------------------------------------------------------------------------
//
// ldLinkedEntitiesInline -
//
CorNode* ldLinkedEntitiesInline(CorNode* primaryP, int joinLevel, Tenant* tenantP)
{
  if (primaryP == NULL)
    return NULL;

  const char* primaryId = entityIdOf(primaryP);
  if (primaryId == NULL || joinLevel < 1 || tenantP == NULL)
    return primaryP;

  VisitedNode* visited = visitedAppend(NULL, primaryId);
  visited              = visitedSeedFromContainedBy(visited);
  inlineWalk(primaryP, joinLevel, &visited, tenantP, corNgsild.pickTree, corNgsild.omitTree);
  visitedFree(visited);

  return primaryP;
}



// -----------------------------------------------------------------------------
//
// ldLinkedEntitiesInlineAttr -
//
void ldLinkedEntitiesInlineAttr(CorNode* holderP, const char* primaryId, int joinLevel, Tenant* tenantP)
{
  if (holderP == NULL || primaryId == NULL || joinLevel < 1 || tenantP == NULL)
    return;

  VisitedNode* visited = visitedAppend(NULL, primaryId);
  visited              = visitedSeedFromContainedBy(visited);

  inlineWalk(holderP, joinLevel, &visited, tenantP, NULL, NULL);   // no pick/omit on Retrieve Attribute
  visitedFree(visited);
}



// -----------------------------------------------------------------------------
//
// idsAppend - append one target id to the grow-on-demand id vector
//
static void idsAppend(const char*** outIdsP, int* outCountP, int* outCapP, const char* id)
{
  if (id == NULL)
    return;

  if (*outCountP >= *outCapP)
  {
    int newCap = (*outCapP == 0) ? 8 : (*outCapP) * 2;
    *outIdsP   = (const char**) corRealloc((void*) *outIdsP, newCap * sizeof(char*));
    *outCapP   = newCap;
  }
  (*outIdsP)[(*outCountP)++] = id;
}



// -----------------------------------------------------------------------------
//
// collectRelationshipTargetsApi - API-format equivalent of collectRelationshipTargets
//
// API shape per attribute child:
//   - single instance:  { "type": "Relationship", "object": "<uri>", ... }
//   - multi-instance:   [ { "type": "Relationship", "object": "<uri>", ... }, ... ]
//
// A single-valued `object` yields one target; a multivalued `object` (array)
// yields one target per element (§ C.2.2.1.3).
//
static void collectRelationshipTargetsApi(CorNode* entityP, const char*** outIdsP, int* outCountP, int* outCapP)
{
  for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if (attrP->name == NULL || attrP->name[0] == '@')               continue;
    if (ldTermId(attrP) == CorTermId)          continue;
    if (ldTermId(attrP) == CorTermType)        continue;
    if (ldTermId(attrP) == CorTermCreatedAt)   continue;
    if (ldTermId(attrP) == CorTermModifiedAt)  continue;
    if (ldTermId(attrP) == CorTermScope)       continue;

    CorNode* instances[16];
    int     instCount = 0;

    if (attrP->type == CorObject)
      instances[instCount++] = attrP;
    else if (attrP->type == CorArray)
    {
      for (CorNode* iP = attrP->value.head; iP != NULL && instCount < 16; iP = iP->next)
        if (iP->type == CorObject)
          instances[instCount++] = iP;
    }
    else
      continue;

    for (int i = 0; i < instCount; i++)
    {
      CorNode* typeP = corTreeLookup(instances[i], "type");
      if (typeP == NULL || typeP->type != CorString)                continue;
      if (!isRelationshipType(typeP->value.s))                     continue;

      CorNode* objP = targetsNode(instances[i], typeP->value.s);
      if (objP == NULL)                                             continue;

      if (objP->type == CorString)
        idsAppend(outIdsP, outCountP, outCapP, objP->value.s);
      else if (objP->type == CorArray)
      {
        for (CorNode* oP = objP->value.head; oP != NULL; oP = oP->next)
        {
          const char* uri = itemUriString(oP);
          if (uri != NULL)
            idsAppend(outIdsP, outCountP, outCapP, uri);
        }
      }
    }
  }
}



// -----------------------------------------------------------------------------
//
// notifFlatBfs - § 7.7.3 BFS for the API-format notification path
//
static void notifFlatBfs(CorNode* outArr, CorNode** frontier, int frontierCount,
                         int joinLevel, bool sysAttrs, Tenant* tenantP, VisitedNode** visitedPP)
{
  if (frontier == NULL || frontierCount <= 0) return;
  if (joinLevel < 1 || tenantP == NULL) { free(frontier); return; }

  for (int depth = 0; depth < joinLevel; depth++)
  {
    const char** targets = NULL;
    int          targetN = 0;
    int          targetCap = 0;

    for (int i = 0; i < frontierCount; i++)
      collectRelationshipTargetsApi(frontier[i], &targets, &targetN, &targetCap);

    CorNode** nextFrontier     = NULL;
    int      nextFrontierCount = 0;
    int      nextFrontierCap   = 0;

    for (int t = 0; t < targetN; t++)
    {
      const char* tid = targets[t];
      if (visitedContains(*visitedPP, tid)) continue;

      CorNode* targetEntityP = NULL;
      // Notification linked-entity inclusion keeps the legacy fetch-by-id
      // path (typedRemoteOnly=false); the § 7.7.1 gate is applied on the
      // GET ?join retrieval path only for now.
      int     r             = linkedFetchOne(tid, NULL, false, &targetEntityP, tenantP);
      if (r != 0 || targetEntityP == NULL)
      {
        *visitedPP = visitedAppend(*visitedPP, tid);
        continue;
      }

      // linkedFetchOne returns storage shape — convert to API to match
      // the existing entries in the notification's data[] array. Strip
      // sysAttrs unless the subscription explicitly asked for them, so
      // the linked entity matches the primary's behavior.
      ldEntityToApi(targetEntityP, &corRest.kalloc);
      if (!sysAttrs)
        ldStripSysAttrs(targetEntityP);

      corTreeChildAdd(outArr, targetEntityP);
      *visitedPP = visitedAppend(*visitedPP, entityIdOf(targetEntityP));

      if (nextFrontierCount >= nextFrontierCap)
      {
        nextFrontierCap = (nextFrontierCap == 0) ? 8 : nextFrontierCap * 2;
        nextFrontier    = (CorNode**) corRealloc(nextFrontier, nextFrontierCap * sizeof(CorNode*));
      }
      nextFrontier[nextFrontierCount++] = targetEntityP;
    }

    free(targets);
    free(frontier);
    frontier      = nextFrontier;
    frontierCount = nextFrontierCount;
    if (frontierCount == 0) break;
  }
  free(frontier);
}



static void notifInlineWalk(CorNode* primaryP, int joinLevel, bool sysAttrs, VisitedNode** visitedPP, Tenant* tenantP);



// -----------------------------------------------------------------------------
//
// notifFetchTarget - follow one Relationship target URI (notification path)
// and return the API-shape linked entity, recursing one join level deeper
//
// Shared by the single-valued and multivalued (`object` is an array → `entity`
// becomes an array) cases. Returns NULL for an unfollowable / already visited
// target. The caller attaches the result (single: as `entity`; array: element).
//
static CorNode* notifFetchTarget(const char* tid, int joinLevel, bool sysAttrs, VisitedNode** visitedPP, Tenant* tenantP)
{
  if (tid == NULL || visitedContains(*visitedPP, tid))
    return NULL;

  CorNode* targetEntityP = NULL;
  // Legacy fetch-by-id (see notifFlatBfs) — the § 7.7.1 gate is GET ?join only.
  int     r             = linkedFetchOne(tid, NULL, false, &targetEntityP, tenantP);
  if (r != 0 || targetEntityP == NULL)
  {
    *visitedPP = visitedAppend(*visitedPP, tid);
    return NULL;
  }

  ldEntityToApi(targetEntityP, &corRest.kalloc);
  if (!sysAttrs)
    ldStripSysAttrs(targetEntityP);
  *visitedPP = visitedAppend(*visitedPP, entityIdOf(targetEntityP));

  if (joinLevel > 1)
    notifInlineWalk(targetEntityP, joinLevel - 1, sysAttrs, visitedPP, tenantP);

  return targetEntityP;
}



// -----------------------------------------------------------------------------
//
// notifInlineWalk - § 7.7.2 inline walk on API-format primary
//
static void notifInlineWalk(CorNode* primaryP, int joinLevel, bool sysAttrs, VisitedNode** visitedPP, Tenant* tenantP)
{
  if (joinLevel < 1) return;

  for (CorNode* attrP = primaryP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if (attrP->name == NULL || attrP->name[0] == '@')               continue;
    if (ldTermId(attrP) == CorTermId)          continue;
    if (ldTermId(attrP) == CorTermType)        continue;
    if (ldTermId(attrP) == CorTermCreatedAt)   continue;
    if (ldTermId(attrP) == CorTermModifiedAt)  continue;
    if (ldTermId(attrP) == CorTermScope)       continue;

    CorNode* instances[16];
    int     instCount = 0;
    if (attrP->type == CorObject)
      instances[instCount++] = attrP;
    else if (attrP->type == CorArray)
    {
      for (CorNode* iP = attrP->value.head; iP != NULL && instCount < 16; iP = iP->next)
        if (iP->type == CorObject)
          instances[instCount++] = iP;
    }
    else
      continue;

    for (int i = 0; i < instCount; i++)
    {
      CorNode* typeP = corTreeLookup(instances[i], "type");
      if (typeP == NULL || typeP->type != CorString) continue;
      if (!isRelationshipType(typeP->value.s)) continue;

      CorNode* objP = targetsNode(instances[i], typeP->value.s);
      if (objP == NULL)                                             continue;

      bool        isList   = (typeP->value.s[0] == 'L');      // ListRelationship: entityList (§ 5.2.6.4.9)
      const char* listName = isList ? "entityList" : "entity";

      if ((objP->type == CorString) && !isList)
      {
        // Single-valued object → one `entity` sub-attribute (§ C.2.2.1.2).
        CorNode* targetEntityP = notifFetchTarget(objP->value.s, joinLevel, sysAttrs, visitedPP, tenantP);
        if (targetEntityP != NULL)
        {
          ldNodeRename(targetEntityP, (char*) "entity");
          corTreeChildAdd(instances[i], targetEntityP);
        }
      }
      else if (objP->type == CorArray)
      {
        // Multivalued object → `entity` is an ARRAY of inlined linked entities;
        // a ListRelationship's objectList → `entityList`.
        CorNode* entityArr = corTreeArray(corRest.kallocP, listName);
        for (CorNode* oP = objP->value.head; oP != NULL; oP = oP->next)
        {
          const char* uri = itemUriString(oP);
          if (uri == NULL)                                          continue;
          CorNode* targetEntityP = notifFetchTarget(uri, joinLevel, sysAttrs, visitedPP, tenantP);
          if (targetEntityP != NULL)
          {
            ldNodeRename(targetEntityP, NULL);
            corTreeChildAdd(entityArr, targetEntityP);
          }
        }
        if (entityArr->value.head != NULL)
          corTreeChildAdd(instances[i], entityArr);
      }
    }
  }
}



// -----------------------------------------------------------------------------
//
// ldLinkedEntitiesNotifApiArray -
//
void ldLinkedEntitiesNotifApiArray(CorNode* arrayP, const char* mode, int joinLevel, bool sysAttrs, Tenant* tenantP)
{
  if (arrayP == NULL || arrayP->type != CorArray || mode == NULL || tenantP == NULL) return;
  if (arrayP->value.head == NULL) return;

  if (strcmp(mode, "flat") == 0)
  {
    VisitedNode* visited      = NULL;
    int          primaryCount = 0;
    for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    {
      const char* id = entityIdOf(eP);
      if (id != NULL) visited = visitedAppend(visited, id);
      primaryCount++;
    }

    CorNode** frontier = (CorNode**) corMalloc(primaryCount * sizeof(CorNode*));
    int      idx      = 0;
    for (CorNode* eP = arrayP->value.head; eP != NULL && idx < primaryCount; eP = eP->next)
      frontier[idx++] = eP;

    notifFlatBfs(arrayP, frontier, primaryCount, joinLevel, sysAttrs, tenantP, &visited);
    visitedFree(visited);
  }
  else if (strcmp(mode, "inline") == 0)
  {
    for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    {
      const char* id = entityIdOf(eP);
      if (id == NULL) continue;
      VisitedNode* visited = visitedAppend(NULL, id);
      notifInlineWalk(eP, joinLevel, sysAttrs, &visited, tenantP);
      visitedFree(visited);
    }
  }
}
