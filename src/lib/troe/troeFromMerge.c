//
// FILE            troeFromMerge.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdbool.h>                                  // bool
#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp, memset

#include "corBase/corTimeIso.h"                       // corTimeIso
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeBuilder.h"                   // corTreeChildAdd
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corTree/corTreeEqual.h"                     // corTreeEqual

#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/CorNgsild.h"                      // ldTimestampHighPrecision
#include "corNgsild/ldInstanceWritten.h"              // ldInstanceWritten
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "troe/TroeDriver.h"                          // TroeEvent, TroeOp*
#include "troe/troeDispatch.h"                        // troeDeferAttrEvent, troeEventsOn
#include "troe/troeFromMerge.h"                       // Own interface



// -----------------------------------------------------------------------------
//
// reasonToOp - map LdMergeReport reason string to TroeOp.
//
static TroeOp reasonToOp(const char* reason)
{
  if (reason == NULL)                              return TroeOpAttrModified;
  if (strcmp(reason, "attributeCreated")  == 0)    return TroeOpAttrCreated;
  if (strcmp(reason, "attributeDeleted")  == 0)    return TroeOpAttrDeleted;
  /* "attributeModified" or anything else */       return TroeOpAttrModified;
}



// -----------------------------------------------------------------------------
//
// multiInstance - is this dataset-keyed Attribute more than one instance?
//
static bool multiInstance(CorNode* attrP)
{
  return (attrP != NULL) && (attrP->type == CorObject) &&
         (attrP->value.head != NULL) && (attrP->value.head->next != NULL);
}



// -----------------------------------------------------------------------------
//
// instanceEvent - defer the event of ONE instance, in a one-instance wrapper
//
// The wrapper is a copy of the Attribute's with a clone of the instance as its
// only member: the deferred event outlives nothing, but it must not share the
// instance's ->next with the entity.
//
static void instanceEvent(TroeOp op, Tenant* tenantP, const char* entityId, const char* entityType, const char* attrName,
                          CorNode* mergedEntity, CorNode* attrP, CorNode* instP, uint64_t modifiedAtNs)
{
  CorNode* wrapperP = (CorNode*) corAlloc(&corRest.kalloc, sizeof(CorNode));

  *wrapperP = *attrP;
  wrapperP->next              = NULL;
  wrapperP->value.head = NULL;
  wrapperP->value.tail        = NULL;
  corTreeChildAdd(wrapperP, corTreeClone(corRest.kallocP, instP));

  TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
  memset(tevP, 0, sizeof(*tevP));
  tevP->op             = op;
  tevP->tenantP        = tenantP;
  tevP->entityId       = entityId;
  tevP->entityType     = entityType;
  tevP->attrName       = attrName;
  tevP->datasetId      = (strcmp(instP->name, "@none") != 0) ? instP->name : "";
  tevP->modifiedAtNs   = modifiedAtNs;
  tevP->attrSnapshot   = wrapperP;
  tevP->entitySnapshot = mergedEntity;
  troeDeferAttrEvent(tevP);
}



// -----------------------------------------------------------------------------
//
// removedInstances - a deletion event for each instance of preP that postP lacks
//
static void removedInstances(Tenant* tenantP, const char* entityId, const char* entityType, const char* attrName,
                             CorNode* entityP, CorNode* preP, CorNode* postP, uint64_t modifiedAtNs)
{
  if ((preP == NULL) || (preP->type != CorObject))
    return;

  for (CorNode* instP = preP->value.head; instP != NULL; instP = instP->next)
  {
    if ((instP->name == NULL) || (instP->type != CorObject))
      continue;

    if ((postP == NULL) || (corTreeLookup(postP, instP->name) == NULL))
      instanceEvent(TroeOpAttrDeleted, tenantP, entityId, entityType, attrName, entityP, preP, instP, modifiedAtNs);
  }
}



// -----------------------------------------------------------------------------
//
// instanceEvents - an event per instance the write touched
//
// ldInstanceWritten is the one answer to "touched" - the one a subscription
// watching attr@datasetId gets too. An instance only in preP went away.
//
static void instanceEvents(Tenant* tenantP, const char* entityId, const char* entityType, const char* attrName,
                           CorNode* mergedEntity, CorNode* preP, CorNode* postP, uint64_t modifiedAtNs)
{
  if ((postP != NULL) && (postP->type == CorObject))
  {
    for (CorNode* instP = postP->value.head; instP != NULL; instP = instP->next)
    {
      if ((instP->name == NULL) || (instP->type != CorObject) || (ldInstanceWritten(preP, postP, instP->name) == false))
        continue;

      bool   isNew = (preP == NULL) || (corTreeLookup(preP, instP->name) == NULL);
      TroeOp op    = (isNew == true) ? TroeOpAttrCreated : TroeOpAttrModified;

      instanceEvent(op, tenantP, entityId, entityType, attrName, mergedEntity, postP, instP, modifiedAtNs);
    }
  }

  removedInstances(tenantP, entityId, entityType, attrName, mergedEntity, preP, postP, modifiedAtNs);
}



// -----------------------------------------------------------------------------
//
// memberEventDefer - an event of the history of an entity member (the Scope, expiresAt): its snapshot from
// troeScopeSnapshot or troeExpiresAtSnapshot
//
static void memberEventDefer(TroeOp op, Tenant* tenantP, const char* entityId, const char* entityType, const char* attrName,
                             CorNode* snapshotP, CorNode* entitySnapshotP, uint64_t modifiedAtNs)
{
  TroeEvent* sevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));

  memset(sevP, 0, sizeof(*sevP));
  sevP->op             = op;
  sevP->tenantP        = tenantP;
  sevP->entityId       = entityId;
  sevP->entityType     = entityType;
  sevP->attrName       = attrName;
  sevP->modifiedAtNs   = modifiedAtNs;
  sevP->attrSnapshot   = snapshotP;
  sevP->entitySnapshot = entitySnapshotP;
  troeDeferAttrEvent(sevP);
}



// -----------------------------------------------------------------------------
//
// troeScopeSnapshot -
//
CorNode* troeScopeSnapshot(CorNode* scopeP, uint64_t atNs)
{
  if ((scopeP == NULL) || ((scopeP->type != CorString) && (scopeP->type != CorArray)))
    return NULL;

  CorNode* wrapperP = corTreeObject(corRest.kallocP, "scope");
  CorNode* instP    = corTreeObject(corRest.kallocP, "@none");
  CorNode* typeP    = corTreeString(corRest.kallocP, "type", "Property");
  CorNode* valueP   = corTreeClone(corRest.kallocP, scopeP);
  CorNode* obsP     = corTreeInteger(corRest.kallocP, "observedAt", (long long) atNs);

  if ((wrapperP == NULL) || (instP == NULL) || (typeP == NULL) || (valueP == NULL) || (obsP == NULL))
    return NULL;

  valueP->name   = (char*) "value";
  typeP->termId  = CorTermType;
  valueP->termId = CorTermValue;
  obsP->termId   = CorTermObservedAt;

  corTreeChildAdd(instP, typeP);
  corTreeChildAdd(instP, valueP);
  corTreeChildAdd(instP, obsP);
  corTreeChildAdd(wrapperP, instP);

  return wrapperP;
}



// -----------------------------------------------------------------------------
//
// troeExpiresAtSnapshot -
//
CorNode* troeExpiresAtSnapshot(CorNode* expiresAtP, uint64_t atNs)
{
  if (expiresAtP == NULL)
    return NULL;

  const char* iso = NULL;

  if (expiresAtP->type == CorString)                   // an ISO string already, or urn:ngsi-ld:null (a deletion)
    iso = expiresAtP->value.s;
  else if (expiresAtP->type == CorInt)                 // the DB model's epoch nanoseconds
  {
    char* buf = (char*) corAlloc(&corRest.kalloc, 32);

    if (buf == NULL)
      return NULL;

    corTimeIso(expiresAtP->value.i, ldTimestampHighPrecision ? 9 : 6, true, buf);   // as the entity renders it (§ 5.2.2.4)
    iso = buf;
  }
  else
    return NULL;

  CorNode* wrapperP = corTreeObject(corRest.kallocP, "expiresAtHistory");
  CorNode* instP    = corTreeObject(corRest.kallocP, "@none");
  CorNode* typeP    = corTreeString(corRest.kallocP, "type", "Property");
  CorNode* valueP   = corTreeString(corRest.kallocP, "value", iso);
  CorNode* obsP     = corTreeInteger(corRest.kallocP, "observedAt", (long long) atNs);

  if ((wrapperP == NULL) || (instP == NULL) || (typeP == NULL) || (valueP == NULL) || (obsP == NULL))
    return NULL;

  typeP->termId  = CorTermType;
  valueP->termId = CorTermValue;
  obsP->termId   = CorTermObservedAt;

  corTreeChildAdd(instP, typeP);
  corTreeChildAdd(instP, valueP);
  corTreeChildAdd(instP, obsP);
  corTreeChildAdd(wrapperP, instP);

  return wrapperP;
}



// -----------------------------------------------------------------------------
//
// troeDeferAttrEventsFromMerge -
//
void troeDeferAttrEventsFromMerge(Tenant*         tenantP,
                                  const char*     entityId,
                                  const char*     entityType,
                                  CorNode*        mergedEntity,
                                  LdMergeReport*  reportP,
                                  uint64_t        modifiedAtNs)
{
  if ((reportP == NULL) || (reportP->changes == NULL) || (troeEventsOn() == false))
    return;

  for (CorNode* changeP = reportP->changes->value.head; changeP != NULL; changeP = changeP->next)
  {
    CorNode* attrP  = corTreeLookup(changeP, "attr");
    CorNode* reasonP = corTreeLookup(changeP, "reason");

    const char* attrName = (attrP   != NULL && attrP->type   == CorString) ? attrP->value.s  : NULL;
    const char* reason   = (reasonP != NULL && reasonP->type == CorString) ? reasonP->value.s : NULL;

    if (attrName == NULL)
      continue;

    //
    // The entity's own members are no Attributes: a batch upsert/update reports its "type" as
    // modified (the body carries it), and a history of it would be an Attribute named "type" -
    // the same members troeDeferRemovedByReplace skips (scope is recorded, as an Attribute's history)
    //
    CorNode nameNode;
    memset(&nameNode, 0, sizeof(nameNode));
    nameNode.name = (char*) attrName;

    CorTerm term = ldTermId(&nameNode);
    if ((term == CorTermId) || (term == CorTermType) || (term == CorTermCreatedAt) || (term == CorTermModifiedAt) || (attrName[0] == '@') || (strcmp(attrName, "_id") == 0))
      continue;

    //
    // The entity's expiresAt is no Attribute either (a DateTime, no instance): its history is expiresAtHistory, an
    // instance per value it had (troeExpiresAtSnapshot); a removed expiresAt, a deletion
    //
    if (term == CorTermExpiresAt)
    {
      TroeOp   op        = reasonToOp(reason);
      CorNode* snapshotP = NULL;

      if (op == TroeOpAttrDeleted)
        snapshotP = troeExpiresAtSnapshot(corTreeString(corRest.kallocP, NULL, "urn:ngsi-ld:null"), modifiedAtNs);
      else if (mergedEntity != NULL)
        snapshotP = troeExpiresAtSnapshot(corTreeLookup(mergedEntity, attrName), modifiedAtNs);

      if (snapshotP != NULL)
        memberEventDefer(op, tenantP, entityId, entityType, "expiresAtHistory", snapshotP, mergedEntity, modifiedAtNs);
      continue;
    }

    CorNode* attrSnapshot = NULL;
    if (mergedEntity != NULL)
      attrSnapshot = corTreeLookup(mergedEntity, attrName);

    // A deleted attr is gone from mergedEntity; the report's preValue clone
    // (the pre-delete wrapper) still knows the attr kind — needed for the
    // tombstone row's attr_kind (§ 5.3.2.5: a deleted instance keeps the
    // Attribute's type).
    if (attrSnapshot == NULL)
      attrSnapshot = corTreeLookup(changeP, "preValue");

    //
    // The Scope is a plain member, a string or an array: its history is a Property's (§ 5.3.2.5) - an event with no
    // instance recorded none of it, no value
    //
    if (term == CorTermScope)
    {
      TroeOp   op             = reasonToOp(reason);
      CorNode* scopeSnapshotP = troeScopeSnapshot(attrSnapshot, modifiedAtNs);

      //
      // A deleted Scope: the report has no value of it - a tombstone needs none, only that it is a Property
      //
      if ((scopeSnapshotP == NULL) && (op == TroeOpAttrDeleted))
        scopeSnapshotP = troeScopeSnapshot(corTreeString(corRest.kallocP, "scope", "urn:ngsi-ld:null"), modifiedAtNs);

      if (scopeSnapshotP != NULL)
        memberEventDefer(op, tenantP, entityId, entityType, attrName, scopeSnapshotP, mergedEntity, modifiedAtNs);
      continue;
    }

    //
    // An Attribute with several instances: a row for each instance the write
    // touched, and for no other. The snapshot is the whole Attribute - every
    // instance - so a single event would record them all (or, read by its
    // first instance, the wrong one).
    //
    CorNode* preP = corTreeLookup(changeP, "preValue");
    CorNode* postP = (mergedEntity != NULL) ? corTreeLookup(mergedEntity, attrName) : NULL;

    if (multiInstance(preP) || multiInstance(postP))
    {
      instanceEvents(tenantP, entityId, entityType, attrName, mergedEntity, preP, postP, modifiedAtNs);
      continue;
    }

    TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
    memset(tevP, 0, sizeof(*tevP));
    tevP->op             = reasonToOp(reason);
    tevP->tenantP        = tenantP;
    tevP->entityId       = entityId;
    tevP->entityType     = entityType;
    tevP->attrName       = attrName;
    tevP->modifiedAtNs   = modifiedAtNs;
    tevP->attrSnapshot   = attrSnapshot;
    tevP->entitySnapshot = mergedEntity;
    troeDeferAttrEvent(tevP);
  }
}



// -----------------------------------------------------------------------------
//
// troeDeferRemovedByReplace -
//
void troeDeferRemovedByReplace(Tenant* tenantP, const char* entityId, const char* entityType, CorNode* oldEntity, CorNode* newEntity, uint64_t modifiedAtNs)
{
  if ((oldEntity == NULL) || (oldEntity->type != CorObject))
    return;

  for (CorNode* oldAttrP = oldEntity->value.head; oldAttrP != NULL; oldAttrP = oldAttrP->next)
  {
    if ((oldAttrP->name == NULL) || (oldAttrP->name[0] == '@') || (oldAttrP->type != CorObject)) continue;
    if (ldTermId(oldAttrP) == CorTermId)  continue;
    if (strcmp(oldAttrP->name, "_id")        == 0)    continue;
    if (ldTermId(oldAttrP) == CorTermType)        continue;
    if (ldTermId(oldAttrP) == CorTermScope)       continue;
    if (ldTermId(oldAttrP) == CorTermCreatedAt)   continue;
    if (ldTermId(oldAttrP) == CorTermModifiedAt)  continue;

    CorNode* newAttrP = (newEntity != NULL) ? corTreeLookup(newEntity, oldAttrP->name) : NULL;

    removedInstances(tenantP, entityId, entityType, oldAttrP->name, newEntity, oldAttrP, newAttrP, modifiedAtNs);
  }
}



// -----------------------------------------------------------------------------
//
// memberOf - an entity's member of the given term (the Scope, expiresAt), NULL if it has none
//
static CorNode* memberOf(CorNode* entityP, CorTerm term)
{
  if ((entityP == NULL) || (entityP->type != CorObject))
    return NULL;

  for (CorNode* memberP = entityP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if ((memberP->name != NULL) && (ldTermId(memberP) == term))
      return memberP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// troeDeferMembersReplaced -
//
void troeDeferMembersReplaced(Tenant* tenantP, const char* entityId, const char* entityType, CorNode* oldEntity, CorNode* newEntity, uint64_t modifiedAtNs)
{
  if (troeEventsOn() == false)
    return;

  CorNode* oldScopeP = memberOf(oldEntity, CorTermScope);
  CorNode* newScopeP = memberOf(newEntity, CorTermScope);

  if ((newScopeP != NULL) && ((oldScopeP == NULL) || (corTreeEqual(oldScopeP, newScopeP) == false)))
  {
    CorNode* snapshotP = troeScopeSnapshot(newScopeP, modifiedAtNs);
    TroeOp   op        = (oldScopeP == NULL) ? TroeOpAttrCreated : TroeOpAttrModified;

    if (snapshotP != NULL)
      memberEventDefer(op, tenantP, entityId, entityType, newScopeP->name, snapshotP, newEntity, modifiedAtNs);
  }
  else if ((newScopeP == NULL) && (oldScopeP != NULL))
  {
    CorNode* snapshotP = troeScopeSnapshot(corTreeString(corRest.kallocP, "scope", "urn:ngsi-ld:null"), modifiedAtNs);

    if (snapshotP != NULL)
      memberEventDefer(TroeOpAttrDeleted, tenantP, entityId, entityType, oldScopeP->name, snapshotP, newEntity, modifiedAtNs);
  }

  CorNode* oldExpiresAtP = memberOf(oldEntity, CorTermExpiresAt);
  CorNode* newExpiresAtP = memberOf(newEntity, CorTermExpiresAt);

  if ((newExpiresAtP != NULL) && ((oldExpiresAtP == NULL) || (corTreeEqual(oldExpiresAtP, newExpiresAtP) == false)))
  {
    CorNode* snapshotP = troeExpiresAtSnapshot(newExpiresAtP, modifiedAtNs);
    TroeOp   op        = (oldExpiresAtP == NULL) ? TroeOpAttrCreated : TroeOpAttrModified;

    if (snapshotP != NULL)
      memberEventDefer(op, tenantP, entityId, entityType, "expiresAtHistory", snapshotP, newEntity, modifiedAtNs);
  }
  else if ((newExpiresAtP == NULL) && (oldExpiresAtP != NULL))
  {
    CorNode* snapshotP = troeExpiresAtSnapshot(corTreeString(corRest.kallocP, NULL, "urn:ngsi-ld:null"), modifiedAtNs);

    if (snapshotP != NULL)
      memberEventDefer(TroeOpAttrDeleted, tenantP, entityId, entityType, "expiresAtHistory", snapshotP, newEntity, modifiedAtNs);
  }
}
