//
// FILE            postEntityBatchUpdate.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entityOperations/update — Batch Entity Update (§ 10.3.4).
//
// Semantics match Update Attributes (§ 10.2.3) per-entity, extended to a
// list. Multiple instances of the same entity id in one batch are
// **combined in array order** — first element is oldest, last is
// newest — so the merge sequence is deterministic even though every
// instance shares the same wall-clock modifiedAt. Notifications for
// intermediate merged states are queued via ldNotifyDefer and emitted
// post-response as one Notification per subscription with data[]
// carrying every matched state in encounter order.
//
// Flow:
//
//   Pass 1 — validate + group by id (preserving array order within a group).
//
//   Pass 2 — per group: retrieve existing; for each fragment in array
//            order, chop attrs claimed by exclusive/redirect CSRs into
//            per-CSR forwarding queues, clone (non-detaching) for
//            inclusive CSRs, then merge what remains into the in-memory
//            state. Defer one notification candidate per merged state.
//
//   Pass 3 — synchronous distops forward — for each accumulating CSR,
//            one POST /entityOperations/update carrying the ordered
//            array of its chopped/cloned fragments. URL is unchanged
//            from the incoming request (minimal-changes rule). Forward
//            failures populate errors[] with the CSR's registrationId.
//
//   Pass 4 — bulk DB write of the final merged states via
//            db.entityBulkUpdate.
//
//   Pass 5 — response: BatchOperationResult (§ 5.2.6.8.1). 204 all-OK,
//            207 partial, 409 all-failed.
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp, strlen, strncpy, strcasecmp, strcpy
#include <strings.h>                                 // strcasecmp
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbPost

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeClone.h"                    // corTreeClone
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corTree/corTreeChildAddOrReplace.h"         // corTreeChildAddOrReplace
#include "corJson/corJsonParse.h"                    // corJsonParse
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize

#include "corJsonld/corLdInit.h"                     // CORLD_CORE_CONTEXT_URL
#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl
#include "corJsonld/corLdCompactTree.h"                // corLdCompactTreeWith

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdOp.h"                           // LdOpUpdateAttrs, LdOpAppendAttrs, LdOpBatchUpdate
#include "corNgsild/LdNormalizeInput.h"               // ldNormalizeInput
#include "corNgsild/ldCheckEntity.h"                  // ldCheckEntity
#include "corNgsild/ldApiEntityToDbModel.h"           // ldApiEntityToDbModel
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/LdProblem.h"                      // LD_ERROR_RESOURCE_NOT_FOUND, LD_ERROR_CONFLICT, LD_ERROR_INTERNAL_ERROR
#include "corNgsild/ldEntityAttrsSet.h"               // ldEntityAttrsSet
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport
#include "db/dbChanges.h"                              // dbChangesAdd, dbChangesFinish
#include "db/dbEntitiesRetrieve.h"                     // dbEntitiesRetrieve
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_SCOPE
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "bridge/channelCache.h"                      // channelOutCount
#include "bridge/bridgeServiceSync.h"             // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#include "serviceRoutines/distWriteRespond.h"         // distWriteBatchNotFoundPrune
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite, channelChecksActive
#endif

#include "troe/troeDispatch.h"                       // troeFromWrites
#include "troe/troeFromMerge.h"                      // troeDeferAttrEventsFromMerge
#include "corNgsild/LdSubCache.h"                     // LdSubCache

#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                       // ldDistOp*
#include "corNgsild/ldEntityFragment.h"               // ldEntityFragmentForInfo
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsNotAttributeName
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND, DB_ERR
#include "db/Tenant.h"                               // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityBatchAllowed
#endif
#include "serviceRoutines/postEntityBatchUpdate.h"   // Own interface



// -----------------------------------------------------------------------------
//
// noOverwriteChopLocal - strip from `fragment` every attribute that already
// exists on `existing` (matching by attr name and by instance datasetId).
// Returns the number of attribute conflicts (a "skip" count) — when > 0,
// the merge had nothing to do at attribute granularity.
//
// Mirror of postEntityAttrs::classifyAndChopLocal, minus the updated[] /
// notUpdated[] reporting (the batch response is a BatchOperationResult,
// not an UpdateResult — we only need the skip-count to drive 207-vs-204).
//
static int noOverwriteChopLocal(CorNode* fragment, CorNode* existing)
{
  if (fragment == NULL || existing == NULL)
    return 0;

  int skipped = 0;
  CorNode* fAttrP = fragment->value.head;
  while (fAttrP != NULL)
  {
    CorNode* nextAttr = fAttrP->next;
    if (ldIsNotAttribute(fAttrP) || fAttrP->type != CorObject)
    {
      fAttrP = nextAttr;
      continue;
    }

    CorNode* tAttrP   = corTreeLookup(existing, fAttrP->name);
    bool    anyConflict = false;
    bool    anyKept     = false;

    if (tAttrP != NULL)
    {
      CorNode* fInstP = fAttrP->value.head;
      while (fInstP != NULL)
      {
        CorNode* nextInst = fInstP->next;
        if (fInstP->type == CorObject)
        {
          CorNode* tInstP = corTreeLookup(tAttrP, fInstP->name);
          if (tInstP != NULL)
          {
            anyConflict = true;
            corTreeChildRemove(fAttrP, fInstP);
            fInstP = nextInst;
            continue;
          }
        }
        anyKept = true;
        fInstP = nextInst;
      }
    }
    else
    {
      anyKept = true;
    }

    if (anyConflict)
      skipped++;

    if (!anyKept)
      corTreeChildRemove(fragment, fAttrP);

    fAttrP = nextAttr;
  }
  return skipped;
}


// -----------------------------------------------------------------------------
//
// addBatchError - append a BatchEntityError (§ 5.2.6.8.2) to errors[].
//
// -----------------------------------------------------------------------------
//
// dbErrorFirst - is this the first write of Entity 'eid' the store refused? An Entity written once per
// state (eachState) fails its later states as it failed its first - one error for it, not one per state
//
static bool dbErrorFirst(const char** allIdV, bool* dbErrorV, int gN, const char* eid)
{
  for (int gi = 0; gi < gN; gi++)
  {
    if (strcmp(allIdV[gi], eid) == 0)
    {
      bool first = (dbErrorV[gi] == false);

      dbErrorV[gi] = true;
      return first;
    }
  }

  return true;
}



static void addBatchError(CorNode* errorsP, const char* entityId, int statusCode,
                          const char* errType, const char* title,
                          const char* detail, const char* regId)
{
  CorNode* err = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(err, corTreeString(corRest.kallocP, "entityId", (char*) entityId));

  CorNode* pd = corTreeObject(corRest.kallocP, "error");
  corTreeChildAdd(pd, corTreeString (corRest.kallocP, "type", (char*) errType));
  corTreeChildAdd(pd, corTreeString (corRest.kallocP, "title", (char*) title));
  corTreeChildAdd(pd, corTreeInteger(corRest.kallocP, "status", statusCode));
  corTreeChildAdd(pd, corTreeString (corRest.kallocP, "detail", (char*) detail));
  corTreeChildAdd(err, pd);

  if (regId != NULL)
    corTreeChildAdd(err, corTreeString(corRest.kallocP, "registrationId", (char*) regId));

  corTreeChildAdd(errorsP, err);
}


// -----------------------------------------------------------------------------
//
// renderBatchBody - serialise the CorArray of fragments for forwarding.
//
// Two modes per § 9.5.2 + TS 104-176 § 6.5.4:
//
//   - CSR has no "jsonldContext": per-element @context (core context URL),
//     application/ld+json.
//
//   - CSR has "jsonldContext": compact against that context + strip every
//     in-body @context; Content-Type application/json; Link header (set
//     by the dist-op layer) carries the URL.
//
static char* renderBatchBody(LdRegCacheItem* csr, CorNode* batchArr)
{
  //
  // § 9.5.2: compact every fragment against the effective forward
  // context — csi.jsonldContext > incoming request @context > core
  // (ldDistOpForwardContext: the same context buildHeaders names in the
  // Link header) — and strip in-body @context (the forward goes out as
  // application/json + Link).
  //
  CorLdContext* fwdCtx = ldDistOpForwardContext(csr);

  for (CorNode* fragP = batchArr->value.head; fragP != NULL; fragP = fragP->next)
  {
    corLdCompactTreeWith(fragP, fwdCtx, &corRest.kalloc);

    CorNode* atCtx = corTreeLookup(fragP, "@context");
    if (atCtx != NULL)
      corTreeChildRemove(fragP, atCtx);
  }

  int   bufSize = corJsonFastRenderSize(batchArr) + 1;
  char* buf     = (char*) corAlloc(&corRest.kalloc, bufSize);
  corJsonFastRender(batchArr, buf);
  return buf;
}


// -----------------------------------------------------------------------------
//
// applyRemoteBatchResult - map the remote broker's BatchOperationResult
// to per-id outcomes. 2xx with no body means all forwarded ids OK; 207 with
// body → parse success[] and errors[]; anything else → one Bad-Gateway per
// forwarded id.
//
static void applyRemoteBatchResult(int status, CorNode* respTreeP,
                                    const char* csrRegId,
                                    CorNode* errorsP,
                                    bool* anyOkV,
                                    const char** idV, int N)
{
  bool success2xx = (status >= 200 && status < 300);

  if (success2xx && respTreeP == NULL)
  {
    for (int i = 0; i < N; i++) anyOkV[i] = true;
    return;
  }

  if (!success2xx || respTreeP == NULL)
  {
    char detail[256];
    snprintf(detail, sizeof(detail), "forward to '%s' failed (status %d)",
             csrRegId ? csrRegId : "?", status);
    for (int i = 0; i < N; i++)
      addBatchError(errorsP, idV[i], (status >= 400) ? status : 502,
                    LD_ERROR_INTERNAL_ERROR, "Forward failed", detail, csrRegId);
    return;
  }

  CorNode* remoteSuccess = corTreeLookup(respTreeP, "success");
  CorNode* remoteErrors = corTreeLookup(respTreeP, "errors");

  if (remoteSuccess != NULL && remoteSuccess->type == CorArray)
  {
    for (CorNode* sP = remoteSuccess->value.head; sP != NULL; sP = sP->next)
    {
      if (sP->type != CorString) continue;
      for (int i = 0; i < N; i++)
        if (strcmp(idV[i], sP->value.s) == 0) { anyOkV[i] = true; break; }
    }
  }

  if (remoteErrors != NULL && remoteErrors->type == CorArray)
  {
    for (CorNode* eP = remoteErrors->value.head; eP != NULL; eP = eP->next)
    {
      CorNode* idP    = corTreeLookup(eP, "entityId");
      CorNode* errP   = corTreeLookup(eP, "error");
      const char* eid = (idP != NULL && idP->type == CorString) ? idP->value.s : "";

      const char* type   = LD_ERROR_INTERNAL_ERROR;
      const char* title  = "Forward failed";
      const char* detail = "forward error";
      int         status = 502;
      if (errP != NULL && errP->type == CorObject)
      {
        CorNode* tP = corTreeLookup(errP, "type");
        CorNode* hP = corTreeLookup(errP, "title");
        CorNode* dP = corTreeLookup(errP, "detail");
        CorNode* sP = corTreeLookup(errP, "status");
        if (tP != NULL && tP->type == CorString) type   = tP->value.s;
        if (hP != NULL && hP->type == CorString) title  = hP->value.s;
        if (dP != NULL && dP->type == CorString) detail = dP->value.s;
        if (sP != NULL && sP->type == CorInt)    status = sP->value.i;
      }
      addBatchError(errorsP, eid, status, type, title, detail, csrRegId);
    }
  }
}


// -----------------------------------------------------------------------------
//
// applyRemoteSingleResult - the outcome of one Update Attributes (Append Attributes under noOverwrite) forwarded
// for one Entity of the batch (§ 10.3.4.4 "Otherwise, if the Update Attributes operation ... is supported by CSR").
// 204 = updated. 207 = an UpdateResult: the Entity is a success when anything was updated, and the Attributes left
// in notUpdated are an error beside it - as the local leg reports the Attributes noOverwrite kept. Anything else is
// an error of the Entity, with the source's own problem details when it sent them (a 404 included: "not found"
// is pruned later where somebody else has the Entity).
//
static void applyRemoteSingleResult(int status, CorNode* respTreeP, const char* errorDetail, const char* csrRegId,
                                    CorNode* errorsP, const char* entityId, bool* okP)
{
  if ((status >= 200) && (status < 300))
  {
    CorNode* updatedP    = (respTreeP != NULL) ? corTreeLookup(respTreeP, "updated")    : NULL;
    CorNode* notUpdatedP = (respTreeP != NULL) ? corTreeLookup(respTreeP, "notUpdated") : NULL;
    bool     anyNot      = (notUpdatedP != NULL) && (notUpdatedP->type == CorArray) && (notUpdatedP->value.head != NULL);

    if ((anyNot == false) || ((updatedP != NULL) && (updatedP->type == CorArray) && (updatedP->value.head != NULL)))
      *okP = true;

    if (anyNot == true)
    {
      char detail[512];
      int  len = snprintf(detail, sizeof(detail), "not updated:");

      for (CorNode* nP = notUpdatedP->value.head; (nP != NULL) && (len < (int) sizeof(detail)); nP = nP->next)
      {
        CorNode*    nameP  = corTreeLookup(nP, "attributeName");
        CorNode*    whyP   = corTreeLookup(nP, "reason");
        const char* name   = ((nameP != NULL) && (nameP->type == CorString)) ? nameP->value.s : "?";
        const char* reason = ((whyP  != NULL) && (whyP->type  == CorString)) ? whyP->value.s  : "?";

        len += snprintf(&detail[len], sizeof(detail) - len, "%s %s (%s)", (nP == notUpdatedP->value.head) ? "" : ",", name, reason);
      }

      addBatchError(errorsP, entityId, 400, LD_ERROR_BAD_REQUEST_DATA,
                    (corNgsild.noOverwrite == true) ? "Already Exists" : "Attributes not updated", detail, csrRegId);
    }
    return;
  }

  const char* type   = LD_ERROR_INTERNAL_ERROR;
  const char* title  = "Forward failed";
  const char* detail = ldDistOpForwardFailureReason(status, errorDetail);

  if ((respTreeP != NULL) && (respTreeP->type == CorObject))
  {
    CorNode* tP = corTreeLookup(respTreeP, "type");
    CorNode* hP = corTreeLookup(respTreeP, "title");
    CorNode* dP = corTreeLookup(respTreeP, "detail");

    if ((tP != NULL) && (tP->type == CorString)) type   = tP->value.s;
    if ((hP != NULL) && (hP->type == CorString)) title  = hP->value.s;
    if ((dP != NULL) && (dP->type == CorString)) detail = dP->value.s;
  }

  addBatchError(errorsP, entityId, (status >= 400) ? status : 502, type, title, detail, csrRegId);
}


// -----------------------------------------------------------------------------
//
// Group - fragments targeting one entity id, in arrival order.
//
typedef struct Group
{
  const char*  id;
  CorNode**    fragV;
  int          count;
  int          capacity;
} Group;


// -----------------------------------------------------------------------------
//
// CsrAccum - one entry per CSR that accumulates forwardable fragments.
//
typedef struct CsrAccum
{
  LdRegCacheItem* csr;
  LdRegMode       mode;       // first mode that populated this accum — drives error behaviour
  CorNode**       fragV;      // chopped/cloned fragments, in encounter order
  const char**    idV;        // entity id per fragment (for error reporting)
  int             count;
  int             capacity;
} CsrAccum;


static Group* groupFindOrCreate(Group** groupsP, int* gNp, int* gCapP, const char* id)
{
  for (int i = 0; i < *gNp; i++)
    if (strcmp((*groupsP)[i].id, id) == 0)
      return &(*groupsP)[i];

  if (*gNp >= *gCapP)
  {
    int newCap = (*gCapP == 0) ? 8 : *gCapP * 2;
    Group* newV = (Group*) corAlloc(&corRest.kalloc, newCap * sizeof(Group));
    for (int i = 0; i < *gNp; i++) newV[i] = (*groupsP)[i];
    *groupsP = newV;
    *gCapP   = newCap;
  }

  (*groupsP)[*gNp].id       = id;
  (*groupsP)[*gNp].fragV    = NULL;
  (*groupsP)[*gNp].count    = 0;
  (*groupsP)[*gNp].capacity = 0;
  return &(*groupsP)[(*gNp)++];
}


static void groupFragAppend(Group* g, CorNode* fragP)
{
  if (g->count >= g->capacity)
  {
    int newCap = (g->capacity == 0) ? 4 : g->capacity * 2;
    CorNode** newV = (CorNode**) corAlloc(&corRest.kalloc, newCap * sizeof(CorNode*));
    for (int i = 0; i < g->count; i++) newV[i] = g->fragV[i];
    g->fragV    = newV;
    g->capacity = newCap;
  }
  g->fragV[g->count++] = fragP;
}


static CsrAccum* csrAccumFindOrCreate(CsrAccum** aV, int* aN, int* aCap,
                                      LdRegCacheItem* csr, LdRegMode mode)
{
  for (int i = 0; i < *aN; i++)
    if ((*aV)[i].csr == csr)
      return &(*aV)[i];

  if (*aN >= *aCap)
  {
    int newCap = (*aCap == 0) ? 4 : *aCap * 2;
    CsrAccum* newV = (CsrAccum*) corAlloc(&corRest.kalloc, newCap * sizeof(CsrAccum));
    for (int i = 0; i < *aN; i++) newV[i] = (*aV)[i];
    *aV   = newV;
    *aCap = newCap;
  }

  (*aV)[*aN].csr      = csr;
  (*aV)[*aN].mode     = mode;
  (*aV)[*aN].fragV    = NULL;
  (*aV)[*aN].idV      = NULL;
  (*aV)[*aN].count    = 0;
  (*aV)[*aN].capacity = 0;
  return &(*aV)[(*aN)++];
}


// -----------------------------------------------------------------------------
//
// singleEntityBody - the body of the Update Attributes (Append Attributes under noOverwrite) forwarded for the
// Entity a->idV[first], to a CSR without Batch Entity Update (§ 10.3.4.4): every fragment the CSR got for that
// Entity, in batch order, as ONE Entity Fragment - one request per Entity, as the requests of one fan-out have no
// order among them. A later Attribute replaces an earlier one of the same name; under noOverwrite the first stays.
// Compacted as renderBatchBody does; "id" (it is in the URL) and "@context" leave.
//
static char* singleEntityBody(LdRegCacheItem* csr, CsrAccum* a, int first)
{
  CorLdContext* fwdCtx = ldDistOpForwardContext(csr);
  CorNode*      bodyP  = corTreeObject(corRest.kallocP, NULL);

  for (int i = first; i < a->count; i++)
  {
    if (strcmp(a->idV[i], a->idV[first]) != 0)
      continue;

    CorNode* fragP = a->fragV[i];

    corLdCompactTreeWith(fragP, fwdCtx, &corRest.kalloc);

    CorNode* memberP = fragP->value.head;
    while (memberP != NULL)
    {
      CorNode* nextP = memberP->next;

      memberP->next = NULL;                           // ⚠ corTreeChildAdd would take the rest of the list along
      if ((strcmp(memberP->name, "id") != 0) && (strcmp(memberP->name, "@context") != 0))
      {
        if (corNgsild.noOverwrite == false)
          corTreeChildAddOrReplace(bodyP, memberP->name, memberP);
        else if (corTreeLookup(bodyP, memberP->name) == NULL)
          corTreeChildAdd(bodyP, memberP);
      }
      memberP = nextP;
    }
    fragP->value.head = NULL;                         // its members moved
    fragP->value.tail = NULL;
  }

  int   bufSize = corJsonFastRenderSize(bodyP) + 1;
  char* buf     = (char*) corAlloc(&corRest.kalloc, bufSize);
  corJsonFastRender(bodyP, buf);
  return buf;
}



static void csrAccumAppend(CsrAccum* a, CorNode* fragP, const char* id)
{
  if (a->count >= a->capacity)
  {
    int newCap = (a->capacity == 0) ? 4 : a->capacity * 2;
    CorNode**    newF  = (CorNode**)    corAlloc(&corRest.kalloc, newCap * sizeof(CorNode*));
    const char** newId = (const char**) corAlloc(&corRest.kalloc, newCap * sizeof(char*));
    for (int i = 0; i < a->count; i++)
    {
      newF[i]  = a->fragV[i];
      newId[i] = a->idV[i];
    }
    a->fragV    = newF;
    a->idV      = newId;
    a->capacity = newCap;
  }
  a->fragV[a->count]  = fragP;
  a->idV[a->count]    = id;
  a->count++;
}


// -----------------------------------------------------------------------------
//
// chopForMode - walk every matching CSR of the given mode for (id, type, scope),
// chop or clone attrs from fragP into the per-CSR accumulator.
//
//   mode == exclusive or redirect → detach=true (attrs leave fragP)
//   mode == inclusive             → detach=false (clone; fragP keeps the attrs)
//
static void chopForMode(Tenant*      tenantP,
                         const char*  entityId,
                         char**       typeArr,
                         char**       scopeV,
                         CorNode*     fragP,
                         LdRegMode    mode,
                         bool         detach,
                         CsrAccum**   aVp,
                         int*         aNp,
                         int*         aCapP,
                         const char*  ownAlias)
{
  if (tenantP->regCacheP == NULL)
    return;

  LdRegCacheItem** matchV = NULL;
  int matchN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                 entityId, typeArr, scopeV,
                                                 mode, &matchV);

  for (int m = 0; m < matchN; m++)
  {
    LdRegCacheItem* csr = matchV[m];
    if (csr->endpoint == NULL)                 continue;
    if (ldDistOpCsrWouldLoop(csr, ownAlias))   continue;

    for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
    {
      if (!ldRegInfoCoversEntity(riP, entityId, typeArr)) continue;   // the part covers this entity

      CorNode* chopped = ldEntityFragmentForInfo(fragP, riP, corRest.kallocP, detach);
      if (chopped == NULL)
        continue;

      CsrAccum* a = csrAccumFindOrCreate(aVp, aNp, aCapP, csr, mode);
      csrAccumAppend(a, chopped, entityId);
    }
  }

  ldRegCacheMatchRelease(matchV, matchN);
}


//
// purgeRedirAttrsFromFragment - strip from `fragP` every attribute
// that any redirect-matched CSR claims, AFTER the redirect chopForMode
// call has run with detach=false. We have to defer the detach until all
// redirect CSRs covering this entity have been served, otherwise the
// second-and-onwards ones find an empty fragment (D008_01_red-class
// bug; surfaced here by ETSI D013_01/02_red).
//
static void purgeRedirAttrsFromFragment(Tenant*     tenantP,
                                         const char* entityId,
                                         char**      typeArr,
                                         char**      scopeV,
                                         CorNode*    fragP,
                                         const char* ownAlias)
{
  if (tenantP->regCacheP == NULL)
    return;

  LdRegCacheItem** matchV = NULL;
  int matchN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                 entityId, typeArr, scopeV,
                                                 LdRegModeRedirect, &matchV);

  for (int m = 0; m < matchN; m++)
  {
    LdRegCacheItem* csr = matchV[m];
    if (csr->endpoint == NULL)                 continue;
    if (ldDistOpCsrWouldLoop(csr, ownAlias))   continue;

    for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
      if (ldRegInfoCoversEntity(riP, entityId, typeArr))
        (void) ldEntityFragmentForInfo(fragP, riP, corRest.kallocP, /*detach=*/true);
  }

  ldRegCacheMatchRelease(matchV, matchN);
}


//
// anyCsrMatchesEntity - true if any exclusive/redirect/inclusive CSR
// matches the entity (id + type). § 10.x: a batch-update target unknown
// locally is ResourceNotFound only when "no matching registrations
// apply" (§ 9.4) — with a match, the update still forwards and only the
// local merge leg is skipped.
//
static bool anyCsrMatchesEntity(Tenant* tenantP, const char* entityId, CorNode* firstFragP)
{
  if (tenantP->regCacheP == NULL)
    return false;

  CorNode* typeP     = (firstFragP != NULL) ? corTreeLookup(firstFragP, "type") : NULL;
  char*   typeArr[2] = { NULL, NULL };
  char**  typeArgP   = NULL;
  if (typeP != NULL && typeP->type == CorString)
  {
    typeArr[0] = typeP->value.s;
    typeArgP   = typeArr;
  }

  static const LdRegMode modes[] = { LdRegModeExclusive, LdRegModeRedirect, LdRegModeInclusive };
  for (int i = 0; i < 3; i++)
  {
    LdRegCacheItem** v = NULL;
    int n = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                              entityId, typeArgP, NULL, modes[i], &v);
    if (v != NULL) free(v);
    if (n > 0) return true;
  }
  return false;
}


// -----------------------------------------------------------------------------
//
// hasLocalPayload - true if fragP still carries something to merge
// locally (i.e. it's not just { id, @context } after chopping).
//
// `type` and `scope` count — they aren't "attributes" strictly but they
// trigger entity-level union/replace updates that the local store must
// see, otherwise a fragment of { id, type: NewType } is silently lost
// (ETSI 005_05_01: Batch Update used only to add an Entity Type).
//
static bool hasLocalPayload(CorNode* fragP)
{
  if (fragP == NULL || fragP->type != CorObject) return false;
  for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
  {
    if (c->name == NULL)                 continue;
    if (c->name[0] == '@')               continue;
    if (ldTermId(c) == CorTermId)  continue;
    return true;
  }
  return false;
}


// -----------------------------------------------------------------------------
//
// hasAttribute - is anything left in the fragment to merge?
//
static bool hasAttribute(CorNode* fragP)
{
  for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
  {
    if ((c->type == CorObject) && (ldIsNotAttribute(c) == false))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// seenAdd - noOverwrite: the attributes and instances a fragment brings, for the later fragments of its Entity
//
// What noOverwriteChopLocal looks at in an Entity - an attribute, and its
// instances by datasetId - and nothing else: names only, empty objects. In
// one loop the merge put them in existingDb; with the merge in loop 2, a
// later fragment is chopped against this as well.
//
static CorNode* seenAdd(CorNode* seenP, CorNode* fragP)
{
  if (seenP == NULL)
    seenP = corTreeObject(corRest.kallocP, NULL);

  for (CorNode* attrP = fragP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if ((attrP->type != CorObject) || (ldIsNotAttribute(attrP) == true))
      continue;

    CorNode* seenAttrP = corTreeLookup(seenP, attrP->name);

    if (seenAttrP == NULL)
    {
      seenAttrP = corTreeObject(corRest.kallocP, attrP->name);
      corTreeChildAdd(seenP, seenAttrP);
    }

    for (CorNode* instP = attrP->value.head; instP != NULL; instP = instP->next)
    {
      if ((instP->type == CorObject) && (corTreeLookup(seenAttrP, instP->name) == NULL))
        corTreeChildAdd(seenAttrP, corTreeObject(corRest.kallocP, instP->name));
    }
  }

  return seenP;
}



// -----------------------------------------------------------------------------
//
// postEntityBatchUpdate -
//
bool postEntityBatchUpdate(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  if (bodyP->type != CorArray)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Array",
            "Batch Entity Update body must be a JSON array");
    return true;
  }

  int total = 0;
  for (CorNode* c = bodyP->value.head; c != NULL; c = c->next)
  {
    if (c->type == CorNull)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
              "Batch Entity Update: null entry at position %d", total);
      return true;
    }
    total++;
  }

  bool hasPreErrors = (corNgsild.batchPreErrors != NULL &&
                       corNgsild.batchPreErrors->value.head != NULL);
  if (total == 0 && !hasPreErrors)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Empty Array",
            "Batch Entity Update: input array is empty");
    return true;
  }

  CorNode* successP = corTreeArray(corRest.kallocP, "success");
  CorNode* errorsP = corTreeArray(corRest.kallocP, "errors");

  if (hasPreErrors)
  {
    errorsP->value.head = corNgsild.batchPreErrors->value.head;
    errorsP->value.tail        = corNgsild.batchPreErrors->value.tail;
    corNgsild.batchPreErrors    = NULL;
  }

  //
  // Pass 1 — validate, normalise, group by id.
  //
  Group* groups = NULL;
  int    gN     = 0;
  int    gCap   = 0;

  for (CorNode* inP = bodyP->value.head; inP != NULL; inP = inP->next)
  {
    if (inP->type != CorObject)
    {
      addBatchError(errorsP, "", 400,
                    LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
                    "entity must be a JSON object", NULL);
      continue;
    }

    //
    // Normalization can REFUSE now - an attribute whose "type" names no NGSI-LD
    // Attribute type is an error, not something to infer a type for. It has
    // already set the problem, so it joins the existing check: short-circuit
    // means ldCheckEntity is skipped and the handling below reports it.
    //
    if (ldNormalizeInput(inP, &corRest.kalloc, false, false) == false ||
        ldCheckEntity(inP, LdOpUpdateAttrs, NULL, &corRest.kalloc) == false)
    {
      const char* eid = "";
      CorNode* idP = corTreeLookup(inP, "id");
      if (idP != NULL && idP->type == CorString) eid = idP->value.s;

      //
      // problemDetail is handed straight to addBatchError - no local copy. It
      // ends up in corTreeString(), which memcpy's the value into the CorNode's own
      // allocation, so the buffer is free to be reused on the next iteration
      // before this one is rendered.
      //
      // "Invalid Entity" is DELIBERATE, and decided here rather than taken from
      // corRest.out.problemTitle: an invalid attribute makes the whole entity
      // invalid, and the whole entity is what gets discarded. The specific title
      // the check function set is not lost - ldError logs it, with its own file
      // and line.
      //
      addBatchError(errorsP, eid, 400,
                    LD_ERROR_BAD_REQUEST_DATA, "Invalid Entity", corRest.out.problemDetail, NULL);

      corRest.out.httpStatusCode   = 0;
      corRest.out.problemType      = NULL;
      corRest.out.problemTitle     = NULL;
      corRest.out.problemDetail[0] = 0;
      continue;
    }

    CorNode* idP = corTreeLookup(inP, "id");
    if (idP == NULL || idP->type != CorString)
    {
      addBatchError(errorsP, "", 400,
                    LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
                    "entity id is missing or not a string", NULL);
      continue;
    }

    //
    // § 9.3.3 guard — a ?local=true write must not produce local data that
    // an exclusive or redirect registration claims.
    //
    if (corNgsild.local == true && ((Tenant*) corNgsild.tenantP)->regCacheP != NULL)
    {
      const char* cRegId = ldRegCacheLocalWriteConflictTree((LdRegCache*) ((Tenant*) corNgsild.tenantP)->regCacheP,
                                                            idP->value.s, inP, &corRest.kalloc);
      if (cRegId != NULL)
      {
        addBatchError(errorsP, idP->value.s, 409,
                      LD_ERROR_ALREADY_EXISTS, "Inside an exclusive registration",
                      "local write overlaps with registration (§ 9.3.3 — no local data for an exclusive/redirect scope)",
                      cRegId);
        continue;
      }
    }

#if COR_FEATURE_AUTH
    {
      const char* authDetail = NULL;

      if (authEntityBatchAllowed(idP->value.s, inP, true, &authDetail) == false)
      {
        addBatchError(errorsP, idP->value.s, 403, "about:blank", "Forbidden", authDetail, NULL);
        continue;
      }
    }
#endif

    Group* g = groupFindOrCreate(&groups, &gN, &gCap, idP->value.s);
    groupFragAppend(g, inP);
  }

  if (gN == 0)
  {
    int singleStatus = ldBatchErrorsSingleStatus(errorsP);
    if (singleStatus > 0)
    {
      corRest.out.responseTree   = ldBatchErrorAsProblemDetails(errorsP);
      corRest.out.httpStatusCode = singleStatus;
    }
    else
    {
      CorNode* respBodyP = corTreeObject(corRest.kallocP, NULL);
      corTreeChildAdd(respBodyP, successP);
      corTreeChildAdd(respBodyP, errorsP);
      corRest.out.responseTree   = respBodyP;
      corRest.out.httpStatusCode = 207;
    }
    // rawResponse for BOTH branches — neither ProblemDetails nor
    // BatchOperationResult is an entity tree; ldEntityToApi must not
    // run on them.
    corNgsild.rawResponse = true;
    return true;
  }

  //
  // Pass 2 — per group: retrieve, per fragment chop + merge, defer notifs.
  //
  Tenant*      tenantP   = (Tenant*) corNgsild.tenantP;
  LdSubCache*  subCacheP = (LdSubCache*) tenantP->subCacheP;

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  if (dispatch && ldDistOpLoopDetected(ownAlias))
    dispatch = false;

  CsrAccum*    csrAccums = NULL;
  int          csrAccumsN   = 0;
  int          csrAccumsCap = 0;

  //
  // A write slot per Entity - or, when the store records the history from its own writes, one per
  // fragment: an Entity the batch names more than once is then written once per fragment (eachState)
  //
  bool fromWrites = troeFromWrites();
  int  slotMax    = gN;

  if (fromWrites == true)
  {
    slotMax = 0;
    for (int gi = 0; gi < gN; gi++)
      slotMax += groups[gi].count;
  }

  CorNode*     finals   = corTreeArray(corRest.kallocP, NULL);
  const char** finalIdV = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * slotMax);
  CorNode**    finalEntityV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * slotMax);
  LdMergeReport* finalReportV = (LdMergeReport*) corAlloc(&corRest.kalloc, sizeof(LdMergeReport) * slotMax);   // what changed, for the store (dbChanges.h)

  //
  // Requests to the DDS side go FIRST, per fragment, before the bulk write -
  // and what they sent is released once that write is done. Only when a bridge
  // carries anything: a batch of five hundred with no bridge allocates nothing.
  //
  bool             requestsFirst  = (channelOutCount() > 0);
#if COR_FEATURE_CHANNEL_CHECKS
  requestsFirst = requestsFirst || channelChecksActive();   // the payload check goes first too - and reports the same way
#endif
  BridgeSyncDone** doneV     = NULL;
  int              doneN     = 0;

  if (requestsFirst == true)                              // nothing at all without a bridge - not even the count
  {
    int fragN = 0;

    for (int gi = 0; gi < gN; gi++)
      fragN += groups[gi].count;

    doneV = (BridgeSyncDone**) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone*) * (fragN + 1));
  }
  bool*        anySuccessV = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * gN);
  const char** allIdV   = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * gN);
  bool*        dbErrorV = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * gN);   // the store refused a write of it (dbErrorFirst)
  int          finalN   = 0;

  memset(dbErrorV, 0, sizeof(bool) * gN);

  //
  // ⭐ TWO LOOPS, split where the DDS step waits. Loop 1 chops each fragment and
  // SENDS its requests to the DDS side; every goal of the batch is then waited
  // for against one deadline; loop 2 merges what the transport accepted. In
  // one loop, each Entity's goals would wait before the next Entity's were even
  // sent - a batch's wait the sum of its goals', not the slowest of them.
  //
  // What crosses from one loop to the other is per Entity (a group) or per
  // fragment, below. Errors are collected per Entity and joined in batch order
  // at the end, so the split does not reorder errors[].
  //
  int fragTotal = 0;

  for (int gi = 0; gi < gN; gi++)
    fragTotal += groups[gi].count;

  CorNode**        existingDbV      = (CorNode**)        corAlloc(&corRest.kalloc, sizeof(CorNode*) * gN);
  CorNode**        groupErrorsV     = (CorNode**)        corAlloc(&corRest.kalloc, sizeof(CorNode*) * gN);
  bool*            groupLiveV       = (bool*)            corAlloc(&corRest.kalloc, sizeof(bool)   * gN);   // got past the retrieve
  bool*            noOverwriteSkipV = (bool*)            corAlloc(&corRest.kalloc, sizeof(bool)   * gN);
  int*             fragBaseV        = (int*)             corAlloc(&corRest.kalloc, sizeof(int)    * gN);   // a group's first fragment, in the per-fragment arrays
  bool*            readyV           = (bool*)            corAlloc(&corRest.kalloc, sizeof(bool)   * (fragTotal + 1));   // made it through loop 1
  BridgeSyncDone** fragDoneV        = (requestsFirst == true) ? (BridgeSyncDone**) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone*) * (fragTotal + 1)) : NULL;

  memset(groupErrorsV, 0, sizeof(CorNode*) * gN);
  memset(groupLiveV,   0, sizeof(bool)    * gN);
  memset(readyV,       0, sizeof(bool)    * (fragTotal + 1));

  if (fragDoneV != NULL)
    memset(fragDoneV, 0, sizeof(BridgeSyncDone*) * (fragTotal + 1));

  for (int gi = 0, base = 0; gi < gN; gi++)
  {
    fragBaseV[gi]        = base;
    noOverwriteSkipV[gi] = false;
    base                += groups[gi].count;
  }

  //
  // The batch's entities, all of them, in one read of the store (dbEntitiesRetrieve)
  //
  CorNode** retrievedV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * gN);
  int*      retrieveRV = (int*)      corAlloc(&corRest.kalloc, sizeof(int)      * gN);

  for (int gi = 0; gi < gN; gi++)
    allIdV[gi] = groups[gi].id;

  bool retrieved = dbEntitiesRetrieve(tenantP, allIdV, gN, retrievedV, retrieveRV);

  //
  // Loop 1 - chop, and send.
  //
  for (int gi = 0; gi < gN; gi++)
  {
    Group*  g            = &groups[gi];
    CorNode* groupErrorsP = corTreeArray(corRest.kallocP, NULL);

    groupErrorsV[gi] = groupErrorsP;
    anySuccessV[gi] = false;

    if (retrieved == false)
    {
      addBatchError(groupErrorsP, g->id, 500,
                    LD_ERROR_INTERNAL_ERROR, "Internal Error",
                    "entityRetrieve not supported by this DB plugin", NULL);
      continue;
    }

    CorNode* existingDb = retrievedV[gi];
    int      r          = retrieveRV[gi];
    if (r == DB_NOT_FOUND || existingDb == NULL)
    {
      // Not local — still forwardable when a registration matches
      // (§ 9.4); only "unknown locally AND no matching registrations"
      // is ResourceNotFound (ETSI D014_*: the entity lives behind a
      // redirect CSR and the update must reach it).
      existingDb = NULL;
      if (!dispatch || !anyCsrMatchesEntity(tenantP, g->id, (g->count > 0) ? g->fragV[0] : NULL))
      {
        addBatchError(groupErrorsP, g->id, 404,
                      LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                      "entity does not exist", NULL);
        continue;
      }
    }
    else if (r != DB_OK)
    {
      addBatchError(groupErrorsP, g->id, 500,
                    LD_ERROR_INTERNAL_ERROR, "Internal Error",
                    "database error during retrieve", NULL);
      continue;
    }

    groupLiveV[gi]  = true;
    existingDbV[gi] = existingDb;

    //
    // Each fragment in array order: distops chop, then - the fragment being
    // final now - its requests to the DDS side are SENT. Merged in loop 2.
    //
    bool    anyNoOverwriteSkip = false;
    CorNode* seenP             = NULL;                // noOverwrite: what the earlier fragments bring
    for (int fi = 0; fi < g->count; fi++)
    {
      CorNode* fragP = g->fragV[fi];

      //
      // Count the fragment's "real" attrs (Object children excluding
      // entity keywords) BEFORE chopping. If the fragment originally
      // carried attrs but distops chops all of them, the local leg has
      // nothing to do — even though `type`/`scope`/etc. may still be
      // present, those don't count as a successful update on their own
      // when the user actually asked to update attributes that all got
      // forwarded. Without this guard the entity is silently reported
      // as a local success (anyMerge=true → bulkUpdate → success[]) on
      // top of the per-CSR error, which lifts a single-failure batch
      // to 207 instead of the expected 409.
      //
      int realAttrsBefore = 0;
      for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
      {
        if (c->type != CorObject) continue;
        if (ldIsNotAttribute(c)) continue;
        realAttrsBefore++;
      }

      //
      // Distops chop (order matters: exclusive first, then redirect, then
      // inclusive — see § 9.3.4).
      //
      if (dispatch)
      {
        CorNode* typeP = corTreeLookup(fragP, "type");
        char*   typeArr[2] = { NULL, NULL };
        if (typeP != NULL && typeP->type == CorString)
          typeArr[0] = typeP->value.s;

        CorNode* scopeP      = corTreeLookup(fragP, "scope");
        char*   scopeBuf[2]  = { NULL, NULL };
        char**  scopeV       = NULL;
        if (scopeP != NULL && scopeP->type == CorString)
        {
          scopeBuf[0] = scopeP->value.s;
          scopeV      = scopeBuf;
        }

        chopForMode(tenantP, g->id, typeArr, scopeV, fragP,
                    LdRegModeExclusive, true,
                    &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
        // Redirect: clone (multiple redirect CSRs may cover the same
        // entity, all must receive a copy), then purge the redirect-
        // claimed attrs once, so the local apply only sees what's left.
        chopForMode(tenantP, g->id, typeArr, scopeV, fragP,
                    LdRegModeRedirect, false,
                    &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
        purgeRedirAttrsFromFragment(tenantP, g->id, typeArr, scopeV, fragP, ownAlias);
        chopForMode(tenantP, g->id, typeArr, scopeV, fragP,
                    LdRegModeInclusive, false,
                    &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
      }

      //
      // Local merge — only if there are attrs left after chopping. The
      // check runs on API-form fragP before ldApiEntityToDbModel injects
      // createdAt/modifiedAt, so a fully-chopped fragment is correctly
      // seen as attr-less.
      //
      if (!hasLocalPayload(fragP))
        continue;

      //
      // Type-only fragments (5.5.5) are legitimately mergeable with no
      // attribute payload — let them through. But when the user did
      // supply attrs and distops chopped them all, we have nothing local
      // left to write.
      //
      if (realAttrsBefore > 0)
      {
        int realAttrsAfter = 0;
        for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
        {
          if (c->type != CorObject) continue;
          if (ldIsNotAttribute(c)) continue;
          realAttrsAfter++;
        }
        if (realAttrsAfter == 0)
          continue;
      }

      // Entity not local (forward-only target): the attrs that survived
      // the chop have no local entity to land on.
      if (existingDb == NULL)
      {
        addBatchError(groupErrorsP, g->id, 404,
                      LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                      "entity does not exist locally; attributes not covered by any registration", NULL);
        continue;
      }

      //
      // An API plugin's word on the fragment (corNgsild.attrsAppendHook), on the entity read above; false: the
      // fragment is not written, and the plugin reports it
      //
      if ((corNgsild.attrsAppendHook != NULL) && (corNgsild.attrsAppendHook(corNgsild.attrsAppendHookCtx, existingDb, fragP) == false))
        continue;

      ldApiEntityToDbModel(fragP, &corRest.kalloc, 0);

      //
      // ?options=noOverwrite — strip any attrs already present on the
      // entity. Per § 10.3.4 Update Batch, "skipped" attrs aren't an
      // entity-level error, but if EVERY attr was skipped the entity
      // had nothing to update and the batch reports 207 with an entry
      // in errors[] (so the client can see which entities were no-ops).
      //
      // Runs AFTER ldApiEntityToDbModel so both fragP and existingDb
      // share the DB shape (expanded IRIs + @none dataset wrappers).
      //
      if (corNgsild.noOverwrite)
      {
        //
        // Against what is stored AND what this batch's earlier fragments of
        // the same Entity bring - the merge that would have added those to
        // existingDb comes only in the second loop (see "Two loops").
        //
        if (noOverwriteChopLocal(fragP, existingDb) + noOverwriteChopLocal(fragP, seenP) > 0)
          anyNoOverwriteSkip = true;

        // Re-check whether any attribute (not just id/type/timestamps)
        // remains. hasLocalPayload returns true on `type`/`createdAt`/
        // `modifiedAt` alone, which would still proceed to a no-op merge.
        bool anyAttrLeft = false;
        for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
        {
          if (c->type != CorObject) continue;
          if (ldIsNotAttribute(c)) continue;
          anyAttrLeft = true;
          break;
        }
        if (!anyAttrLeft)
          continue;
      }

      readyV[fragBaseV[gi] + fi] = true;

      if (corNgsild.noOverwrite)
        seenP = seenAdd(seenP, fragP);

      if (requestsFirst == true)
      {
        BridgeSyncDone* doneP = (BridgeSyncDone*) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone));

        memset(doneP, 0, sizeof(BridgeSyncDone));
        doneV[doneN++]                = doneP;
        fragDoneV[fragBaseV[gi] + fi] = doneP;

        AttrsNotWritten* notWrittenP = (AttrsNotWritten*) corAlloc(&corRest.kalloc, sizeof(AttrsNotWritten));
        memset(notWrittenP, 0, sizeof(AttrsNotWritten));

#if COR_FEATURE_CHANNEL_CHECKS
        channelChecksBeforeWrite(tenantP, g->id, fragP, BRIDGE_REQ_PER_ENTITY | BRIDGE_REQ_SEND_ONLY, notWrittenP);
#endif
        bridgeRequestsBeforeWrite(tenantP, g->id, fragP, BRIDGE_REQ_PER_ENTITY | BRIDGE_REQ_SEND_ONLY, doneP, notWrittenP);
      }
    }

    noOverwriteSkipV[gi] = anyNoOverwriteSkip;
  }

  //
  // Every goal of the batch is out - now they are waited for, against ONE
  // deadline, so that a goal's answer never waits for the next goal to be
  // sent. A refused one is taken out of its fragment here.
  //
  if (requestsFirst == true)
  {
    int64_t dueMs = bridgeRequestsDeadline();

    for (int gi = 0; gi < gN; gi++)
    {
      for (int fi = 0; fi < groups[gi].count; fi++)
      {
        BridgeSyncDone* doneP = fragDoneV[fragBaseV[gi] + fi];

        if (doneP != NULL)
          bridgeRequestsAwait(groups[gi].fragV[fi], doneP, dueMs);
      }
    }
  }

  //
  // Loop 2 - each fragment the first loop made ready, in array order: what the
  // DDS step refused is reported, and the rest merged, notified and recorded.
  //
  for (int gi = 0; gi < gN; gi++)
  {
    if (groupLiveV[gi] == false)
      continue;

    Group*        g                  = &groups[gi];
    CorNode*      existingDb         = existingDbV[gi];
    CorNode*      groupErrorsP       = groupErrorsV[gi];
    bool          anyNoOverwriteSkip = noOverwriteSkipV[gi];
    bool          anyMerge           = false;
    LdMergeReport dbReport           = { NULL };

    //
    // The store records the history from its own writes, and the batch names this Entity more than once:
    // the store is given each fragment's state, in order, with what that fragment changed - written only
    // as the last, the history holds the last state alone (§ 10.3.4.3: each fragment its own)
    //
    bool           eachState = fromWrites && (g->count > 1);
    CorNode**      stateV    = eachState ? (CorNode**)      corAlloc(&corRest.kalloc, sizeof(CorNode*)      * g->count) : NULL;
    LdMergeReport* stateRepV = eachState ? (LdMergeReport*) corAlloc(&corRest.kalloc, sizeof(LdMergeReport) * g->count) : NULL;
    int            stateN    = 0;

    for (int fi = 0; fi < g->count; fi++)
    {
      if (readyV[fragBaseV[gi] + fi] == false)
        continue;

      CorNode*        fragP = g->fragV[fi];
      BridgeSyncDone* doneP = (fragDoneV != NULL) ? fragDoneV[fragBaseV[gi] + fi] : NULL;

      //
      // A request to the DDS side that could not be sent, or a goal that was
      // refused, was left out of the fragment - this Entity's error. A fragment
      // that had nothing else to write is then not merged at all.
      //
      if (doneP != NULL)
      {
        for (int ix = 0; ix < doneP->notWrittenP->n; ix++)
        {
          addBatchError(groupErrorsP, g->id, doneP->notWrittenP->statusV[ix],
                        doneP->notWrittenP->typeV[ix],
                        doneP->notWrittenP->titleV[ix],
                        doneP->notWrittenP->reasonV[ix], NULL);
        }

        if ((doneP->notWrittenP->n > 0) && (hasAttribute(fragP) == false))
          continue;
      }

      LdMergeReport report = { NULL };
      ldEntityAttrsSet(existingDb, fragP, true /* overwriteScope */,
                       corRest.requestStartTime, &report, corRest.kallocP);
      dbChangesAdd(&dbReport, &report);
      anyMerge = true;

      if (subCacheP != NULL)
      {
        CorNode* snapshot = corTreeClone(corRest.kallocP, existingDb);
        ldNotifyDefer(subCacheP, snapshot, LdNotifyEntityUpdate, &report);
      }

      // TRoE: per-fragment attr events. Optimistic — fires regardless
      // of the later bulk_update outcome (matches the notification
      // dispatch's pre-existing optimism).
      //
      // The events are written after the batch, and a later fragment of the
      // same Entity merges into existingDb in place - so a fragment with another
      // one after it hands over a copy of its state, or every instance it made
      // records the last fragment's values (§ 10.3.4.3: the fragments are
      // processed in chronological order, each one its own).
      //
      CorNode* stateP = (fi < g->count - 1) ? corTreeClone(corRest.kallocP, existingDb) : existingDb;

      {
        CorNode*    tn     = corTreeLookup(stateP, "type");
        const char* etype  = (tn != NULL && tn->type == CorString) ? tn->value.s : NULL;
        troeDeferAttrEventsFromMerge(tenantP, g->id, etype, stateP, &report,
                                     corRest.requestStartTime);
      }

      if (eachState == true)
      {
        LdMergeReport stateRep = { NULL };

        dbChangesAdd(&stateRep, &report);
        dbChangesFinish(&stateRep, stateP);

        stateV[stateN]    = stateP;
        stateRepV[stateN] = stateRep;
        stateN++;
      }
    }

    if (anyMerge)
    {
      if ((eachState == true) && (stateN > 1))
      {
        //
        // Each state its own write, in order - which the store keeps
        //
        for (int si = 0; si < stateN; si++)
        {
          finalReportV[finalN]  = stateRepV[si];
          finalEntityV[finalN]  = stateV[si];
          finalIdV[finalN++]    = g->id;
          corTreeChildAdd(finals, stateV[si]);
        }
      }
      else
      {
        dbChangesFinish(&dbReport, existingDb);
        finalReportV[finalN]  = dbReport;
        finalEntityV[finalN]  = existingDb;
        finalIdV[finalN++]    = g->id;
        corTreeChildAdd(finals, existingDb);
      }

      // Mixed outcome: some attrs were merged, some were skipped by
      // noOverwrite. § 10.3.4: per-entity partial success is reported
      // in errors[] alongside the entity's id in success[], driving the
      // overall response to 207 instead of 204 (ETSI 005_02_03).
      if (anyNoOverwriteSkip)
        addBatchError(groupErrorsP, g->id, 400,
                      LD_ERROR_BAD_REQUEST_DATA, "Already Exists",
                      "some attrs already existed; skipped under noOverwrite",
                      NULL);
    }
    else if (anyNoOverwriteSkip)
    {
      // All attrs skipped by noOverwrite — entity had nothing to update.
      // Surface as a BatchEntityError so the response status is 207, not
      // a silent 204 (ETSI 005_02_01 expects this).
      addBatchError(groupErrorsP, g->id, 400,
                    LD_ERROR_BAD_REQUEST_DATA, "Already Exists",
                    "all attrs already exist; nothing to update under noOverwrite",
                    NULL);
    }
  }

  //
  // Each Entity's errors, in batch order - as one loop would have reported them.
  //
  for (int gi = 0; gi < gN; gi++)
  {
    CorNode* errP = (groupErrorsV[gi] != NULL) ? groupErrorsV[gi]->value.head : NULL;

    while (errP != NULL)
    {
      CorNode* nextP = errP->next;

      errP->next = NULL;                              // ⚠ corTreeChildAdd would take the rest of the list along
      corTreeChildAdd(errorsP, errP);
      errP = nextP;
    }
  }

  //
  // Pass 3 — concurrent distops forward, one POST /entityOperations/update per accumulating CSR; to a CSR that
  // supports only Update Attributes (Append Attributes under noOverwrite), one of those per Entity (§ 10.3.4.4
  // "Otherwise, if the Update Attributes operation (clause 10.2.3) is supported by CSR"), all in flight at once
  // via ldDistOpSendMulti.
  //
  {
    int itemMax = csrAccumsN;
    for (int ai = 0; ai < csrAccumsN; ai++)
      itemMax += csrAccums[ai].count;

    LdDistOpBatchItem*   bItems   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchItem));
    memset(bItems, 0, itemMax * sizeof(LdDistOpBatchItem));
    LdDistOpBatchResult* bResults = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchResult));
    int                  bIdx[itemMax + 1];      // map batch index → csrAccums index (+1: a VLA of 0 elements is undefined - no CSR to forward to)
    int                  bEntity[itemMax + 1];   // a single-Entity request's: the index of its Entity in the CSR's idV; a batch's: -1
    int                  bCount   = 0;
    memset(bResults, 0, itemMax * sizeof(LdDistOpBatchResult));

    LdOp        singleOp     = (corNgsild.noOverwrite) ? LdOpAppendAttrs : LdOpUpdateAttrs;
    CorRestVerb singleVerb   = (corNgsild.noOverwrite) ? CorVerbPost : CorVerbPatch;
    const char* singleSuffix = (corNgsild.noOverwrite) ? "/attrs/?options=noOverwrite" : "/attrs/";   // trailing slash: TS 104-176 § 7.4.2
    int         suffixLen    = strlen(singleSuffix);

    // The forwarded leg must apply the same overwrite mode as the incoming
    // request — propagate ?options=noOverwrite (cf. batch upsert's
    // ?options=update propagation).
    const char* batchPath = (corNgsild.noOverwrite) ? "/ngsi-ld/v1/entityOperations/update?options=noOverwrite"
                                                   : "/ngsi-ld/v1/entityOperations/update";
    int         batchPathLen = strlen(batchPath);

    for (int ai = 0; ai < csrAccumsN; ai++)
    {
      CsrAccum* a   = &csrAccums[ai];
      LdRegCacheItem* csr = a->csr;

      if (a->count == 0) continue;

      if ((ldRegOpSupported(csr, LdOpBatchUpdate) == false) && (ldRegOpSupported(csr, singleOp) == true))
      {
        int pathLen = sizeof("/ngsi-ld/v1/entities/") - 1;
        int baseLen = strlen(csr->endpoint);

        for (int i = 0; i < a->count; i++)
        {
          bool seen = false;                          // its Entity has its request already (singleEntityBody)
          for (int j = 0; (j < i) && (seen == false); j++)
            seen = (strcmp(a->idV[j], a->idV[i]) == 0);
          if (seen == true)
            continue;

          int   idLen = strlen(a->idV[i]);
          char* url   = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + suffixLen + 1);
          char* body  = singleEntityBody(csr, a, i);

          memcpy(url, csr->endpoint, baseLen);
          memcpy(url + baseLen, "/ngsi-ld/v1/entities/", pathLen);
          memcpy(url + baseLen + pathLen, a->idV[i], idLen);
          memcpy(url + baseLen + pathLen + idLen, singleSuffix, suffixLen + 1);

          bItems[bCount].csr     = csr;
          bItems[bCount].url     = url;
          bItems[bCount].body    = body;
          bItems[bCount].bodyLen = strlen(body);
          bItems[bCount].hasVerb = true;
          bItems[bCount].verb    = singleVerb;
          bIdx[bCount]           = ai;
          bEntity[bCount]        = i;
          bCount++;
        }
        continue;
      }

      if (!ldRegOpSupported(csr, LdOpBatchUpdate))
      {
        if (a->mode == LdRegModeExclusive || a->mode == LdRegModeRedirect)
        {
          const char* detail = (a->mode == LdRegModeExclusive)
                               ? ((corNgsild.noOverwrite) ? "exclusive registration does not support updateBatch nor appendAttrs"
                                                          : "exclusive registration does not support updateBatch nor updateAttrs")
                               : ((corNgsild.noOverwrite) ? "redirect registration does not support updateBatch nor appendAttrs"
                                                          : "redirect registration does not support updateBatch nor updateAttrs");
          for (int i = 0; i < a->count; i++)
            addBatchError(errorsP, a->idV[i], 409,
                          LD_ERROR_CONFLICT, "Operation not supported by the registration", detail, csr->regId);
        }
        continue;
      }

      CorNode* batchArr = corTreeArray(corRest.kallocP, NULL);
      for (int i = 0; i < a->count; i++)
        corTreeChildAdd(batchArr, a->fragV[i]);

      int   baseLen = strlen(csr->endpoint);
      char* url     = (char*) corAlloc(&corRest.kalloc, baseLen + batchPathLen + 1);
      strcpy(url, csr->endpoint);
      strcpy(url + baseLen, batchPath);

      char* body = renderBatchBody(csr, batchArr);

      bItems[bCount].csr     = csr;
      bItems[bCount].url     = url;
      bItems[bCount].body    = body;
      bItems[bCount].bodyLen = strlen(body);
      bIdx[bCount]           = ai;
      bEntity[bCount]        = -1;
      bCount++;
    }

    if (bCount > 0)
    {
      ldDistOpSendMulti(bItems, bCount, CorVerbPost, ownAlias, bResults);

      for (int bi = 0; bi < bCount; bi++)
      {
        CsrAccum* a = &csrAccums[bIdx[bi]];

        CorNode* respTreeP = bResults[bi].responseTree;     // parsed at reception (HTTP), or as it came (cor://, no text)

        if (respTreeP != NULL)
          ldStripAtContext(respTreeP);

        bool* groupOk = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * a->count);
        for (int k = 0; k < a->count; k++) groupOk[k] = false;

        if (bEntity[bi] >= 0)
          applyRemoteSingleResult(bResults[bi].statusCode, respTreeP, bResults[bi].errorDetail, bItems[bi].csr->regId,
                                  errorsP, a->idV[bEntity[bi]], &groupOk[bEntity[bi]]);
        else
          applyRemoteBatchResult(bResults[bi].statusCode, respTreeP, bItems[bi].csr->regId,
                                 errorsP, groupOk, a->idV, a->count);

        for (int k = 0; k < a->count; k++)
        {
          if (!groupOk[k]) continue;
          for (int gi = 0; gi < gN; gi++)
          {
            if (strcmp(allIdV[gi], a->idV[k]) == 0)
            {
              anySuccessV[gi] = true;
              break;
            }
          }
        }
      }
    }
  }

  //
  // Pass 4 — bulk DB write of final states.
  //
  if (finalN > 0)
  {
    if ((db.entityBulkChangesApply == NULL) && (db.entityBulkUpdate == NULL))
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Batch Entity Update not supported by this DB plugin");
      return true;
    }

    //
    // To the store as what changed in each entity (dbChanges.h), not as the entities: it applies and
    // logs just those attributes. The whole entities are for a store that cannot.
    //
    int* resultsV = (int*) corAlloc(&corRest.kalloc, sizeof(int) * finalN);

    if (db.entityBulkChangesApply != NULL)
    {
      for (int k = 0; k < finalN; k++)
        resultsV[k] = DB_OK;
      db.entityBulkChangesApply(tenantP, finals, finalEntityV, finalReportV, resultsV);
    }
    else
      db.entityBulkUpdate(tenantP, finals, resultsV);

    for (int ix = 0; ix < doneN; ix++)
      bridgeRequestsWritten(doneV[ix]);             // late replies and goals: released after the notifications

    for (int k = 0; k < finalN; k++)
    {
      const char* eid = finalIdV[k];

      if ((resultsV[k] != DB_OK) && (dbErrorFirst(allIdV, dbErrorV, gN, eid) == false))
        continue;

      switch (resultsV[k])
      {
        case DB_OK:
        {
          // Mark success on the top-level index tracker
          for (int gi = 0; gi < gN; gi++)
            if (strcmp(allIdV[gi], eid) == 0) { anySuccessV[gi] = true; break; }
          break;
        }
        case DB_NOT_FOUND:
          addBatchError(errorsP, eid, 404,
                        LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                        "entity vanished between retrieve and bulk update", NULL);
          break;
        case DB_GEO_TYPE_CONFLICT:
          addBatchError(errorsP, eid, 409,
                        LD_ERROR_CONFLICT, "Attribute Type Conflict",
                        "an Attribute name is already in use with a conflicting Attribute type in this tenant "
                        "(a GeoProperty and another type cannot share one Attribute name here)", NULL);
          break;
        default:
          addBatchError(errorsP, eid, 500,
                        LD_ERROR_INTERNAL_ERROR, "Internal Error",
                        "database error during batch update", NULL);
          break;
      }
    }
  }

  //
  // Pass 5 — response assembly.
  //
  for (int gi = 0; gi < gN; gi++)
  {
    if (anySuccessV[gi])
      corTreeChildAdd(successP, corTreeString(corRest.kallocP, NULL, (char*) allIdV[gi]));
  }

  //
  // "Not found" only where nobody has the entity: not beside a success, once for an entity found nowhere
  //
  distWriteBatchNotFoundPrune(errorsP, successP);

  int successCount = 0;
  for (CorNode* p = successP->value.head; p != NULL; p = p->next) successCount++;

  int errorCount = 0;
  for (CorNode* p = errorsP->value.head; p != NULL; p = p->next) errorCount++;

  // § 10.3.4 — batch update returns 204 when there are no errors. The
  // (success=0, errors=0) case (e.g. an empty input array) is success.
  if (errorCount == 0)
  {
    corRest.out.httpStatusCode = 204;
    return true;
  }

  int singleStatus = (successCount == 0) ? ldBatchErrorsSingleStatus(errorsP) : -1;
  if (singleStatus > 0)
  {
    corRest.out.responseTree   = ldBatchErrorAsProblemDetails(errorsP);
    corRest.out.httpStatusCode = singleStatus;
  }
  else
  {
    CorNode* respBodyP = corTreeObject(corRest.kallocP, NULL);
    corTreeChildAdd(respBodyP, successP);
    corTreeChildAdd(respBodyP, errorsP);
    corRest.out.responseTree = respBodyP;
    corRest.out.httpStatusCode = 207;
  }
  corNgsild.rawResponse      = true;
  return true;
}
