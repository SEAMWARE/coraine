//
// FILE            deleteEntityAttr.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/v1/entities/{entityId}/attrs/{attrId}
//
// § 10.2.7 Delete Attribute. Removes an Attribute (or a specific instance)
// from an Entity.
//   - ?deleteAll=true → remove the Attribute and all its instances
//   - ?datasetId=X    → remove only that instance
//   - neither         → remove the default instance ("@none")
//
// Forwarding propagates the same URL (incl. query string) to matching CSRs
// with op "deleteAttrs".
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp, strlen, memcpy, strchr
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbDelete

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeString, corTreeChildAdd, corTreeArray
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corTree/corTreeClone.h"                    // corTreeClone

#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdInit.h"                       // corLdCoreContext

#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampModify
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_SCOPE, LD_VOCAB_NGSILD_NULL
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport

#include "corLog/corLog.h"                           // COR_W
#include "corBridge/BridgeBroker.h"                  // BRIDGE_OK, BRIDGE_UNSUPPORTED
#include "bridge/bridgeGoal.h"                        // bridgeGoalCancel
#include "troe/TroeDriver.h"                         // TroeEvent, TroeOpAttrDeleted
#include "troe/troeDispatch.h"                       // troeDeferAttrEvent

#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode, LdRegInfo
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                       // ldDistOp*
#include "corNgsild/ldQRender.h"                      // ldCompactOrEncode
#include "corNgsild/ldTermId.h"                          // ldNodeRename

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/dbEntityTypeV.h"                         // dbEntityTypeV
#include "db/Tenant.h"                               // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck
#endif
#include "serviceRoutines/distWriteRespond.h"         // attrWriteRespond
#include "serviceRoutines/entityTypeSelected.h"      // entityTypeSelected
#include "serviceRoutines/deleteEntityAttr.h"        // Own interface
#include "serviceRoutines/attrPathEntityMember.h"    // attrPathEntityMember



// -----------------------------------------------------------------------------
//
// attrUrl - build the forward URL including any ?datasetId / ?deleteAll.
//
static char* attrUrl(const char* endpoint, const char* entityId, const char* attrWild)
{
  const char* p1 = "/ngsi-ld/v1/entities/";
  const char* p2 = "/attrs/";
  const char* dsKey   = corNgsild.datasetId;   // may be NULL
  bool        delAll  = corNgsild.deleteAll;

  int lenE  = strlen(endpoint);
  int lenP1 = strlen(p1);
  int lenId = strlen(entityId);
  int lenP2 = strlen(p2);
  int lenA  = strlen(attrWild);
  int lenDs = (dsKey != NULL) ? strlen(dsKey) : 0;
  int extra = (dsKey != NULL ? 1 + 10 + lenDs : 0) + (delAll ? 1 + 15 : 0);
  //   "?datasetId=" = 11; "?deleteAll=true" = 15; "&..." sep = 1 each.

  char* buf = (char*) corAlloc(&corRest.kalloc, lenE + lenP1 + lenId + lenP2 + lenA + extra + 1);
  char* p = buf;
  memcpy(p, endpoint, lenE); p += lenE;
  memcpy(p, p1, lenP1);      p += lenP1;
  memcpy(p, entityId, lenId); p += lenId;
  memcpy(p, p2, lenP2);      p += lenP2;
  memcpy(p, attrWild, lenA); p += lenA;

  bool first = true;
  if (dsKey != NULL)
  {
    *p++ = first ? '?' : '&'; first = false;
    memcpy(p, "datasetId=", 10); p += 10;
    memcpy(p, dsKey, lenDs);     p += lenDs;
  }
  if (delAll)
  {
    *p++ = first ? '?' : '&'; first = false;
    memcpy(p, "deleteAll=true", 14); p += 14;
  }
  *p = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// applyLocalDelete - remove attr / instance(s) from target, respecting params.
//
// Returns true if any change was made. Populates a report entry the caller
// may use to drive subscription notifications.
//
static bool applyLocalDelete(CorNode* entityP, const char* attrIri)
{
  CorNode* attrP = corTreeLookup(entityP, attrIri);
  if (attrP == NULL)
    return false;

  if (corNgsild.deleteAll || strcmp(attrIri, LD_VOCAB_SCOPE) == 0)
  {
    corTreeChildRemove(entityP, attrP);
    return true;
  }

  const char* dsKey = corNgsild.datasetId;
  if (dsKey == NULL) dsKey = "@none";

  CorNode* instP = corTreeLookup(attrP, dsKey);
  if (instP == NULL)
    return false;

  corTreeChildRemove(attrP, instP);

  // If the wrapper became empty after removing the only instance, drop it.
  if (attrP->value.head == NULL)
    corTreeChildRemove(entityP, attrP);

  return true;
}



// -----------------------------------------------------------------------------
//
// deleteEntityAttr -
//
bool deleteEntityAttr(void)
{
  const char* entityId = corRest.in.wildcard[0];
#if COR_FEATURE_AUTH
  if (authEntityStoredCheck(entityId) == false)      // the stored entity's types - before anything is forwarded, bridged or written
    return true;
#endif
  const char* attrWild = corRest.in.wildcard[1];

  ldContextResolve();

  CorLdContext* ctxP    = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*  attrIri = corLdExpand(ctxP, attrWild, &corRest.kalloc, NULL, NULL);
  if (attrIri == NULL) attrIri = attrWild;

  //
  // § 10.2.7.4: "If the target Attribute is scope, remove the scope Attribute
  // from the target Entity." No error - scope is a legitimate delete target, also
  // as a term of the request's @context for ngsi-ld:scope. Delete Attribute is the
  // only .../attrs/{attrId} operation that takes it: the others refuse it
  // (§ 10.2.5.4, § 10.2.6.4, § 10.2.11.4).
  //
  // id and type are not: mandatory Entity members, never Attributes - § 10.2.7.4's first bullet,
  // "the target Attribute name is not a valid name" (attrPathEntityMember.c).
  //
  if ((strcmp(attrWild, LD_VOCAB_SCOPE) == 0) || (strcmp(attrIri, LD_VOCAB_SCOPE) == 0) ||
      (strcmp(attrIri, "https://uri.etsi.org/ngsi-ld/scope") == 0))
    attrIri = LD_VOCAB_SCOPE;
  else if (attrPathEntityMember(attrWild, attrIri, "deleted") == true)
    return true;

  //
  // createdAt and modifiedAt are the broker's own (§ 5.2.6.4.1: "system generated"). A client cannot
  // set them - ldCheckEntity drops them from every incoming payload - so it cannot delete them
  // either, and saying so beats a 404 that suggests this Entity merely happens to lack one.
  //
  if ((strcmp(attrWild, LD_VOCAB_CREATED_AT) == 0) || (strcmp(attrWild, LD_VOCAB_MODIFIED_AT) == 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Attribute name",
            "'%s' is a system-generated Entity member, not an Attribute - it cannot be deleted", attrWild);
    return true;
  }

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  //
  // The instance of a goal in flight on an action Channel: deleting it is how a
  // goal is CANCELLED (bridgeGoal.h), and DDS goes first. A goal is something
  // the broker asked the DDS side to do, so the DDS side is the master of it:
  // deleting its instance here while the goal runs on would say it had stopped
  // when nothing says so.
  //
  //   the cancel could not be sent  -> the request fails, nothing is deleted
  //   it was sent                   -> 202: accepted, not done. The instance
  //                                    goes when the goal ends - cancelled, or
  //                                    with its result if it finished first.
  //
  int cancelRc;

  if (bridgeGoalCancel(tenantP, entityId, attrIri, corNgsild.datasetId, &cancelRc) == true)
  {
    if (cancelRc == BRIDGE_OK)
      corRest.out.httpStatusCode = 202;
    else if (cancelRc == BRIDGE_UNSUPPORTED)
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Operation Not Supported",
              "the bridge carrying '%s' cannot cancel a goal", attrWild);
    else
      ldError(503, LD_ERROR_INTERNAL_ERROR, "Goal cancellation not sent",
              "the cancellation of goal '%s' could not be sent (%d) - nothing was deleted", corNgsild.datasetId, cancelRc);

    return true;
  }

  CorNode* errorsArrayP = corTreeArray(corRest.kallocP, "errors");
  bool    anySucceeded = false;
  bool    singleAuthoritative = false;   // exactly one exclusive/redirect source, no inclusive
  int     forwardFailCount    = 0;       // forwarded entries that failed (non-2xx, non-404)
  bool    forwardTimedOut     = false;   // that failed forward was a broker per-CSR timeout

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  // Loops handled in the dispatch block (builder marks, ldDistOpLoopReap emits 508).

  bool localApply = true;

  if (dispatch)
  {
    LdRegCacheItem** exclV  = NULL;
    LdRegCacheItem** redirV = NULL;
    LdRegCacheItem** inclV  = NULL;
    int exclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, NULL, NULL,
                                                  LdRegModeExclusive, &exclV);
    int redirN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, NULL, NULL,
                                                  LdRegModeRedirect, &redirV);
    int inclN  = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                  entityId, NULL, NULL,
                                                  LdRegModeInclusive, &inclV);

    singleAuthoritative = ((exclN + redirN) == 1) && (inclN == 0);

    LdDistOpGroup groups[] = {
      { exclV,  exclN,  "exclusive", true  },
      { redirV, redirN, "redirect",  true  },
      { inclV,  inclN,  "inclusive", false },
    };
    static const bool detach[] = { true, true, false };

    //
    // The request does not say the entity's type: the local copy's, to know which parts of a registration
    // cover the entity - read only when a registration matched at all
    //
    char** localTypeV = ((exclN + redirN + inclN) > 0) ? dbEntityTypeV(tenantP, entityId) : NULL;

    LdDistOpEntry* items;
    int n = ldDistOpEntriesBuild(groups, 3, ownAlias,
                                  corRest.serviceP->ldOp, "deleteAttrs",
                                  entityId, /*perRi=*/true, entityId, localTypeV, attrIri,
                                  errorsArrayP, &items);

    // The {attrId} path component is an alias — emit the short the
    // receiver's @context (the one this forward carries) understands;
    // %-encode the IRI when it has no short form there.
    for (int i = 0; i < n; i++)
    {
      const char* fwdAttr = ldCompactOrEncode(attrIri, ldDistOpForwardContext(items[i].csr), &corRest.kalloc, false);
      items[i].url = attrUrl(items[i].csr->endpoint, entityId, fwdAttr);
    }

    n = ldDistOpLoopReap(items, n);

    ldDistOpEntriesPerform(items, n, CorVerbDelete, ownAlias);

    for (int i = 0; i < n; i++)
    {
      int sc = items[i].statusCode;
      if (sc >= 200 && sc < 300)
      {
        anySucceeded = true;
        if (detach[items[i].modeIdx]) localApply = false;
      }
      else if (sc != 404)
      {
        bool to = items[i].timedOut;   // § 6.3.5: honest per-source 504 on timeout
        ldDistOpBatchErrorAdd(errorsArrayP, entityId, to ? 504 : ((sc >= 400) ? sc : 502),
                              LD_ERROR_INTERNAL_ERROR, to ? "Forward timed out" : "Forward failed",
                              ldDistOpForwardFailureReason(sc, items[i].errorDetail),
                              items[i].csr->regId);
        forwardFailCount++;
        if (to) forwardTimedOut = true;
      }
    }

    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
  }

  //
  // Local apply — retrieve entity, mutate in memory, write back via
  // entityReplace. We don't have a DB op dedicated to attribute removal,
  // so a replace with the modified document is the simplest portable way.
  //
  if (localApply)
  {
    CorNode* targetEntity = NULL;
    int     rr           = db.entityRetrieve(tenantP, entityId, &targetEntity);

    if ((rr == DB_OK) && (entityTypeSelected(targetEntity) == false))
      rr = DB_NOT_FOUND;

    if (rr == DB_NOT_FOUND)
    {
      if ((anySucceeded == false) && (errorsArrayP->value.head == NULL))   // a failed forward is the answer, not the local copy's 404
      {
        ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                "entity '%s' not found", entityId);
        return true;
      }
    }
    else if (rr != DB_OK)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
              "database error retrieving entity '%s'", entityId);
      return true;
    }
    else
    {
      if (corTreeLookup(targetEntity, attrIri) == NULL)
      {
        if ((anySucceeded == false) && (errorsArrayP->value.head == NULL))   // a failed forward is the answer, not the local copy's 404
        {
          ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute not found",
                  "attribute '%s' not found in entity '%s'", attrWild, entityId);
          return true;
        }
      }
      else
      {
        // Snapshot the attribute wrapper BEFORE applyLocalDelete so the
        // showChanges renderer can emit previousValue/Object/Vocab/Json.
        // corTreeClone runs on the request-scoped arena; preSnapshot stays valid
        // through db.entityReplace (the kalloc behind both is the same
        // request arena).
        CorNode* preSrc     = corTreeLookup(targetEntity, attrIri);
        CorNode* preSnapshot = (preSrc != NULL) ? corTreeClone(corRest.kallocP, preSrc) : NULL;

        bool changed = applyLocalDelete(targetEntity, attrIri);

        if (!changed && !anySucceeded && (errorsArrayP->value.head == NULL))
        {
          // The entity and the attribute both exist, but the requested
          // instance is absent: either a datasetId that no instance carries,
          // or (no datasetId given) the default "@none" instance on an attr
          // that only has datasetId-bearing instances. A bare "entity not
          // found" would be misleading — report the missing instance.
          if (corNgsild.datasetId != NULL)
            ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
                    "attribute '%s' has no instance with datasetId '%s' in entity '%s'",
                    attrWild, corNgsild.datasetId, entityId);
          else
            ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Attribute instance not found",
                    "attribute '%s' has no default instance in entity '%s'",
                    attrWild, entityId);
          return true;
        }

        if (changed)
        {
          //
          // Deleting an attribute modifies the entity: its modifiedAt is this request's time. Written
          // back with the old one, the entity said it had not changed - and a history kept by the store
          // took the instance that last write had stamped for one this delete wrote.
          //
          ldSysTimestampModify(targetEntity);

          if ((db.entityChangesApply == NULL) && (db.entityReplace == NULL))
          {
            ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
                    "Delete Attribute not supported by this DB plugin");
            return true;
          }

          //
          // To the store as what changed - the one attribute, gone or left with fewer instances - not as
          // the whole entity: a store applies (and logs) just that (mongoc a $unset or a $set of it, corDB
          // a record of it), as for a PATCH. Its own report: "attributeDeleted" removes the attribute
          // whole, so a deleted INSTANCE is the attribute modified. The replace is for a store without it.
          //
          int r;

          if (db.entityChangesApply != NULL)
          {
            LdMergeReport dbReport;
            CorNode*      dbEntry = corTreeObject(corRest.kallocP, NULL);
            bool          gone    = (corTreeLookup(targetEntity, attrIri) == NULL);

            dbReport.changes = corTreeArray(corRest.kallocP, "changes");
            corTreeChildAdd(dbEntry, corTreeString(corRest.kallocP, "attr", attrIri));
            corTreeChildAdd(dbEntry, corTreeString(corRest.kallocP, "reason", gone ? "attributeDeleted" : "attributeModified"));

            if (preSnapshot != NULL)
            {
              CorNode* preValue = corTreeClone(corRest.kallocP, preSnapshot);

              if (preValue != NULL)
              {
                ldNodeRename(preValue, (char*) "preValue");
                corTreeChildAdd(dbEntry, preValue);
              }
            }

            corTreeChildAdd(dbReport.changes, dbEntry);
            r = db.entityChangesApply(tenantP, entityId, targetEntity, &dbReport);
          }
          else
          {
            CorNode* oldEntity = NULL;
            r = db.entityReplace(tenantP, entityId, targetEntity, &oldEntity);
          }

          if (r != DB_OK && r != DB_NOT_FOUND)
          {
            ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error",
                    "database error deleting attribute '%s' on entity '%s'",
                    attrWild, entityId);
            return true;
          }

          if (r == DB_OK)
          {
            anySucceeded = true;

            if (tenantP->subCacheP != NULL)
            {
              // Build a minimal merge report so the subscription matcher
              // can recognise this as an attributeDeleted change (otherwise
              // a sub with notificationTrigger=["attributeDeleted"] would
              // never fire on attr-delete).
              //
              // Per § 10.5.7: record the dsKey of EVERY removed instance on the
              // report entry, so the notification renderer can inject one
              // per-instance null marker alongside whatever survives. The
              // spec requires the datasetId whenever the deleted instance
              // carries one - with deleteAll a multi-instance Attribute loses
              // them all at once, and a single anonymous marker would hide
              // which instances went away.
              //
              // Scope is not a dataset-keyed wrapper, so it keeps the plain
              // "@none" key, as does any snapshot that is not an object.
              CorNode* dsKeys = corTreeArray(corRest.kallocP, "datasetIds");
              if (!corNgsild.deleteAll)
                corTreeChildAdd(dsKeys, corTreeString(corRest.kallocP, NULL,
                                            (corNgsild.datasetId != NULL) ? corNgsild.datasetId : "@none"));
              else if ((preSnapshot != NULL) && (preSnapshot->type == CorObject) &&
                       (strcmp(attrIri, LD_VOCAB_SCOPE) != 0))
              {
                for (CorNode* instP = preSnapshot->value.head; instP != NULL; instP = instP->next)
                  corTreeChildAdd(dsKeys, corTreeString(corRest.kallocP, NULL, instP->name));
              }
              else
                corTreeChildAdd(dsKeys, corTreeString(corRest.kallocP, NULL, "@none"));

              LdMergeReport report;
              report.changes = corTreeArray(corRest.kallocP, "changes");
              CorNode* entry = corTreeObject(corRest.kallocP, NULL);
              corTreeChildAdd(entry, corTreeString(corRest.kallocP, "attr", attrIri));
              corTreeChildAdd(entry, corTreeString(corRest.kallocP, "reason", "attributeDeleted"));
              corTreeChildAdd(entry, dsKeys);
              if (preSnapshot != NULL)
              {
                ldNodeRename(preSnapshot, (char*) "preValue");
                corTreeChildAdd(entry, preSnapshot);
              }
              corTreeChildAdd(report.changes, entry);

              ldNotifyDefer((LdSubCache*) tenantP->subCacheP, targetEntity,
                            LdNotifyEntityUpdate, &report);
            }

            // TRoE: defer one attrDeleted event.
            {
              const char* etype = NULL;
              if (targetEntity != NULL)
              {
                CorNode* tn = corTreeLookup(targetEntity, "type");
                if (tn != NULL && tn->type == CorString) etype = tn->value.s;
              }
              TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
              memset(tevP, 0, sizeof(*tevP));
              tevP->op             = TroeOpAttrDeleted;
              tevP->tenantP        = tenantP;
              tevP->entityId       = entityId;
              tevP->entityType     = etype;
              tevP->attrName       = attrIri;
              //
              // The instance deleted: the one named, or the default one when none
              // is - "" - never NULL, which says "every instance of the wrapper"
              // and is what deleteAll removed.
              //
              if (corNgsild.deleteAll == true)
                tevP->datasetId = NULL;
              else
                tevP->datasetId = (corNgsild.datasetId != NULL) ? corNgsild.datasetId : "";
              tevP->modifiedAtNs   = corRest.requestStartTime;
              tevP->entitySnapshot = targetEntity;
              tevP->attrSnapshot   = preSnapshot;  // pre-delete wrapper — carries the attr kind for the tombstone row
              troeDeferAttrEvent(tevP);
            }
          }
        }
      }
    }
  }

  int errorsCount = 0;
  for (CorNode* p = errorsArrayP->value.head; p != NULL; p = p->next) errorsCount++;

  if (!anySucceeded && errorsCount == 0)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
            "entity '%s' not found", entityId);
    return true;
  }

  if (errorsCount == 0)
  {
    corRest.out.httpStatusCode = 204;
    return true;
  }

  attrWriteRespond(attrIri, anySucceeded, errorsArrayP, singleAuthoritative, forwardFailCount, forwardTimedOut);
  return true;
}
