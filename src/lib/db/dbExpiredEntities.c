//
// FILE            dbExpiredEntities.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Lazy expiry of transient Entities and Attributes (§ 5.2.4).
//
// The broker runs no clean-up thread. An expired Entity - or an Attribute
// instance past its own expiresAt - is noticed by whatever read happens to walk
// over it: that read drops it from the response and calls dbExpiredEntityDefer,
// and the post-response hook removes it from storage. The hook reads the Entity
// again and decides on that copy: a write in between (a new expiresAt, say) is
// never undone by a decision taken on an older copy.
//
// Removing an expired Entity is a deletion like any other: its subscribers are
// notified (entityDeleted) and its history gets the deletion, at the time of
// the request that found it expired. An expired Attribute instance is reported
// as a Delete Attribute of that instance (attributeDeleted, with its datasetId).
//
// Two consequences worth stating, since they are deliberate:
//   - An Entity nobody reads is never deleted. It is also never served, so it
//     is invisible rather than wrong.
//     The same for an Attribute: a read of another one (DbDriver.entityAttrRetrieve)
//     does not come across it.
//   - The read paths must NOT push an expiresAt predicate into the database.
//     The expired rows have to reach RAM for the broker to notice them at all;
//     filtering them away in SQL/mongo would hide exactly what we came for.
//
// The queue lives in the per-connection corNgsild state, NOT in a thread-local:
// the post-response hook does not necessarily run on the thread that served the
// request, so a __thread queue is simply empty by the time it drains. Same
// placement as the notification and CSR-probe queues next to it.
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp, memset
#ifdef COR_T_ON
#include <stdlib.h>                                  // getenv, atoi
#include <unistd.h>                                  // usleep
#endif

#include "corLog/corLog.h"                           // COR_E, COR_T
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corAlloc/corAllocStrdup.h"                 // corAllocStrdup

#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeBuilder.h"                   // corTreeChildRemove, corTreeObject, corTreeArray, corTreeString
#include "corTree/corTreeClone.h"                     // corTreeClone

#include "corRest/CorRestState.h"                      // corRest
#include "corNgsild/corNgsild.h"                       // corNgsild
#include "corNgsild/ldDistMerge.h"                    // ldDistInstanceIsExpired
#include "corNgsild/ldEntityMatch.h"                  // ldEntityMatchQ
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsEntityMember
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampModify
#include "corNgsild/ldTermId.h"                       // ldNodeRename
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer, ldNotifyDeferDelete, ldNotifyDispatchPending

#include "db/DbDriver.h"                             // db
#include "db/Tenant.h"                               // Tenant
#include "db/dbExpiredEntities.h"                    // Own interface
#include "troe/TroeDriver.h"                         // TroeEvent, TroeOpEntityDeleted, TroeOpAttrDeleted
#include "troe/troeDispatch.h"                       // troeEventsOn, troeDeferEntityEvent, troeDeferAttrEvent, troeDispatchPending



// -----------------------------------------------------------------------------
//
// expiredAttrsPrune - remove the Attribute instances of entityP past their expiresAt
//
// An Attribute left without instances goes too. With changesP, one entry per Attribute touched - the store's
// change record, as for a Delete Attribute: "attributeDeleted" when it went whole, "attributeModified" when other
// instances (other datasetIds) stay, each with its value before (preValue). With notifyChangesP, the report a
// Delete Attribute gives its subscribers: "attributeDeleted", the dataset keys of the expired instances
// ("datasetIds") and the value before.
//
// Returns true if anything was removed.
//
static bool expiredAttrsPrune(CorNode* entityP, int64_t nowNs, CorNode* changesP, CorNode* notifyChangesP)
{
  bool     pruned = false;
  CorNode* attrP  = entityP->value.head;

  while (attrP != NULL)
  {
    CorNode* nextAttrP = attrP->next;

    if ((attrP->type == CorObject) && (attrP->name != NULL) && (ldIsEntityMember(attrP) == false))
    {
      CorNode* preP   = NULL;
      CorNode* dsKeys = NULL;
      CorNode* instP  = attrP->value.head;

      while (instP != NULL)
      {
        CorNode* nextInstP = instP->next;

        if ((instP->type == CorObject) && ldDistInstanceIsExpired(instP, nowNs))
        {
          if ((changesP != NULL) && (preP == NULL))
            preP = corTreeClone(corRest.kallocP, attrP);

          if (notifyChangesP != NULL)
          {
            if (dsKeys == NULL)
              dsKeys = corTreeArray(corRest.kallocP, "datasetIds");
            corTreeChildAdd(dsKeys, corTreeString(corRest.kallocP, NULL, (instP->name != NULL) ? instP->name : "@none"));
          }

          corTreeChildRemove(attrP, instP);
          pruned = true;
        }

        instP = nextInstP;
      }

      if (preP != NULL)
      {
        bool     gone   = (attrP->value.head == NULL);
        CorNode* entryP = corTreeObject(corRest.kallocP, NULL);

        corTreeChildAdd(entryP, corTreeString(corRest.kallocP, "attr", attrP->name));
        corTreeChildAdd(entryP, corTreeString(corRest.kallocP, "reason", gone ? "attributeDeleted" : "attributeModified"));
        ldNodeRename(preP, (char*) "preValue");
        corTreeChildAdd(entryP, preP);
        corTreeChildAdd(changesP, entryP);

        if ((notifyChangesP != NULL) && (dsKeys != NULL))
        {
          CorNode* nEntryP = corTreeObject(corRest.kallocP, NULL);

          corTreeChildAdd(nEntryP, corTreeString(corRest.kallocP, "attr", attrP->name));
          corTreeChildAdd(nEntryP, corTreeString(corRest.kallocP, "reason", "attributeDeleted"));
          corTreeChildAdd(nEntryP, dsKeys);
          corTreeChildAdd(nEntryP, corTreeClone(corRest.kallocP, preP));   // named preValue already
          corTreeChildAdd(notifyChangesP, nEntryP);
        }
      }

      if (attrP->value.head == NULL)
        corTreeChildRemove(entityP, attrP);
    }

    attrP = nextAttrP;
  }

  return pruned;
}



// -----------------------------------------------------------------------------
//
// dbExpiredEntityDefer -
//
void dbExpiredEntityDefer(Tenant* tenantP, const char* entityId)
{
  if (tenantP == NULL || entityId == NULL || entityId[0] == 0)
    return;

  // A query can walk over the same Entity twice (split sources, pagination
  // re-reads). Deleting once is enough and the second DELETE would only log.
  for (int i = 0; i < corNgsild.expiredN; i++)
  {
    if ((corNgsild.expiredV[i].tenantP == tenantP) && (strcmp(corNgsild.expiredV[i].entityId, entityId) == 0))
      return;
  }

  // Beyond the cap the Entity simply stays until some later read finds it —
  // the whole mechanism is opportunistic, so dropping a few is harmless.
  if (corNgsild.expiredN >= LD_EXPIRED_PENDING_MAX)
    return;

  corNgsild.expiredV[corNgsild.expiredN].tenantP  = tenantP;
  corNgsild.expiredV[corNgsild.expiredN].entityId = corAllocStrdup(&corRest.kalloc, entityId);
  corNgsild.expiredN++;
}



// -----------------------------------------------------------------------------
//
// entityTypeOf -
//
static const char* entityTypeOf(CorNode* entityP)
{
  CorNode* typeP = corTreeLookup(entityP, "type");

  return ((typeP != NULL) && (typeP->type == CorString)) ? typeP->value.s : NULL;
}



// -----------------------------------------------------------------------------
//
// modifiedAtOf - the entity's modifiedAt as read (the store's ns), its createdAt without one; 0 with neither
//
static int64_t modifiedAtOf(CorNode* entityP)
{
  CorNode* tP = corTreeLookup(entityP, "modifiedAt");

  if ((tP == NULL) || (tP->type != CorInt))
    tP = corTreeLookup(entityP, "createdAt");

  return ((tP != NULL) && (tP->type == CorInt)) ? (int64_t) tP->value.i : 0;
}



// -----------------------------------------------------------------------------
//
// expiredEntityReport - an expired entity deleted: its subscribers notified and its history told, as for a DELETE
//
static void expiredEntityReport(Tenant* tenantP, const char* entityId, CorNode* entityP)
{
  if (tenantP->subCacheP != NULL)
    ldNotifyDeferDelete((LdSubCache*) tenantP->subCacheP, entityP, corRest.requestStartTime);

  if (troeEventsOn() == false)
    return;

  TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));

  memset(tevP, 0, sizeof(*tevP));
  tevP->op             = TroeOpEntityDeleted;
  tevP->tenantP        = tenantP;
  tevP->entityId       = entityId;
  tevP->entityType     = entityTypeOf(entityP);
  tevP->modifiedAtNs   = corRest.requestStartTime;
  tevP->entitySnapshot = entityP;
  troeDeferEntityEvent(tevP);
}



// -----------------------------------------------------------------------------
//
// expiredAttrsReport - expired attribute instances removed: reported as a Delete Attribute of each instance
//
static void expiredAttrsReport(Tenant* tenantP, const char* entityId, CorNode* entityP, LdMergeReport* notifyReportP)
{
  if (tenantP->subCacheP != NULL)
    ldNotifyDefer((LdSubCache*) tenantP->subCacheP, entityP, LdNotifyEntityUpdate, notifyReportP);

  if (troeEventsOn() == false)
    return;

  for (CorNode* chP = notifyReportP->changes->value.head; chP != NULL; chP = chP->next)
  {
    CorNode* attrP   = corTreeLookup(chP, "attr");
    CorNode* dsKeysP = corTreeLookup(chP, "datasetIds");

    if ((attrP == NULL) || (dsKeysP == NULL))
      continue;

    for (CorNode* keyP = dsKeysP->value.head; keyP != NULL; keyP = keyP->next)
    {
      TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));

      memset(tevP, 0, sizeof(*tevP));
      tevP->op             = TroeOpAttrDeleted;
      tevP->tenantP        = tenantP;
      tevP->entityId       = entityId;
      tevP->entityType     = entityTypeOf(entityP);
      tevP->attrName       = attrP->value.s;
      tevP->datasetId      = (strcmp(keyP->value.s, "@none") == 0) ? "" : keyP->value.s;   // "" - the default instance
      tevP->modifiedAtNs   = corRest.requestStartTime;
      tevP->entitySnapshot = entityP;
      tevP->attrSnapshot   = corTreeLookup(chP, "preValue");                               // the wrapper before: the attr kind
      troeDeferAttrEvent(tevP);
    }
  }
}



#ifdef COR_T_ON
// -----------------------------------------------------------------------------
//
// testWriteDelay - a test build's (traces compiled in) way to hold the removal between its read and its write:
// CORAINE_TEST_EXPIRY_WRITE_DELAY_MS, so that a test can make two requests decide on the same read
//
static void testWriteDelay(void)
{
  static int delayMs = -1;                                   // read once; a race on it writes the same value

  if (delayMs < 0)
  {
    const char* envP = getenv("CORAINE_TEST_EXPIRY_WRITE_DELAY_MS");
    delayMs = (envP != NULL) ? atoi(envP) : 0;
  }

  if (delayMs > 0)
    usleep(delayMs * 1000);
}
#endif



// -----------------------------------------------------------------------------
//
// dbExpiredEntityDispatchPending -
//
// Runs after the hook's notification and TRoE dispatch: what the removals queue is dispatched here.
//
void dbExpiredEntityDispatchPending(void)
{
  if (corNgsild.expiredN == 0)
    return;

  for (int i = 0; i < corNgsild.expiredN; i++)
  {
    Tenant*     tenantP  = (Tenant*) corNgsild.expiredV[i].tenantP;
    const char* entityId = corNgsild.expiredV[i].entityId;
    CorNode*    entityP  = NULL;

    // The decision is taken again on the stored copy - the one the read saw may be out of date
    if ((db.entityRetrieve(tenantP, entityId, &entityP) != DB_OK) || (entityP == NULL))
      continue;

    int r = DB_OK;

    if (ldDistInstanceIsExpired(entityP, (int64_t) corRest.requestStartTime))
    {
      if (db.entityDelete == NULL)
        continue;

      r = db.entityDelete(tenantP, entityId);

      // Not an error worth escalating: the response is already sent, and a
      // concurrent DELETE beating us here is a perfectly ordinary race.
      if (r != DB_OK)
        COR_T(LdTExpiry, "expired entity '%s' not removed (%d)", entityId, r);
      else
      {
        COR_T(LdTExpiry, "expired entity '%s' removed", entityId);
        expiredEntityReport(tenantP, entityId, entityP);
      }

      continue;
    }

    LdMergeReport report;
    LdMergeReport notifyReport;
    report.changes       = corTreeArray(corRest.kallocP, "changes");
    notifyReport.changes = corTreeArray(corRest.kallocP, "changes");

    if (expiredAttrsPrune(entityP, (int64_t) corRest.requestStartTime, report.changes, notifyReport.changes) == false)
      continue;

    //
    // Two requests can find the same instance expired, each on its own read: written only while the entity is
    // still as this one read it, so that one of them removes - and reports - it (the other gets DB_CHANGED)
    //
    int64_t readModifiedAt = modifiedAtOf(entityP);

#ifdef COR_T_ON
    testWriteDelay();
#endif

    // Removing an Attribute modifies the Entity (as a Delete Attribute does)
    ldSysTimestampModify(entityP);

    if ((db.entityChangesApplyIf != NULL) && (readModifiedAt != 0))
      r = db.entityChangesApplyIf(tenantP, entityId, entityP, &report, readModifiedAt);
    else if (db.entityChangesApply != NULL)
      r = db.entityChangesApply(tenantP, entityId, entityP, &report);
    else if (db.entityReplace != NULL)
    {
      CorNode* oldEntityP = NULL;
      r = db.entityReplace(tenantP, entityId, entityP, &oldEntityP);
    }
    else
      continue;

    if (r != DB_OK)
      COR_T(LdTExpiry, "expired attributes of entity '%s' not removed (%d)", entityId, r);
    else
    {
      COR_T(LdTExpiry, "expired attributes of entity '%s' removed", entityId);
      expiredAttrsReport(tenantP, entityId, entityP, &notifyReport);
    }
  }

  corNgsild.expiredN = 0;

  ldNotifyDispatchPending();
  troeDispatchPending();
}



// -----------------------------------------------------------------------------
//
// dbExpiredEntityIs -
//
bool dbExpiredEntityIs(Tenant* tenantP, CorNode* entityP, bool* prunedP)
{
  if ((entityP == NULL) || (entityP->type != CorObject))
    return false;

  // ldDistInstanceIsExpired reads expiresAt off a node in either form
  // (nanosecond integer or ISO string) — an Entity's top-level expiresAt is
  // the same lookup as an Attribute instance's.
  bool expired = ldDistInstanceIsExpired(entityP, (int64_t) corRest.requestStartTime);
  bool pruned  = false;

  //
  // A live Entity may still hold expired Attribute instances: out of this copy they go, and the Entity is
  // queued all the same - the post-response hook tells the two cases apart on the stored copy
  //
  if (expired == false)
  {
    pruned = expiredAttrsPrune(entityP, (int64_t) corRest.requestStartTime, NULL, NULL);
    if (prunedP != NULL)
      *prunedP = pruned;

    if (pruned == false)
      return false;
  }

  CorNode* idP = corTreeLookup(entityP, "id");
  if ((idP != NULL) && (idP->type == CorString))
    dbExpiredEntityDefer(tenantP, idP->value.s);

  return expired;
}



// -----------------------------------------------------------------------------
//
// dbExpiredEntityFilter -
//
void dbExpiredEntityFilter(Tenant* tenantP, CorNode* arrayP, LdQNode* qExpr)
{
  if ((arrayP == NULL) || (arrayP->type != CorArray))
    return;

  CorNode* eP = arrayP->value.head;

  while (eP != NULL)
  {
    CorNode* nextP = eP->next;

    bool pruned = false;

    if (dbExpiredEntityIs(tenantP, eP, &pruned) == true)
      corTreeChildRemove(arrayP, eP);
    else if ((pruned == true) && (qExpr != NULL) && (ldEntityMatchQ(eP, qExpr) == false))   // matched on an expired Attribute
      corTreeChildRemove(arrayP, eP);

    eP = nextP;
  }
}
