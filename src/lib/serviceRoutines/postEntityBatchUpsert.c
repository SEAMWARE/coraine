//
// FILE            postEntityBatchUpsert.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entityOperations/upsert — Batch Entity Upsert (§ 10.3.3).
//
// Per-entity semantics decided by the entity's existence at first
// occurrence:
//
//   - Entity does NOT exist → first fragment CREATES it. Subsequent
//     fragments for the same id always MERGE (not replace), regardless
//     of the request's ?options= mode.
//
//   - Entity exists + ?options=replace (default) → first fragment
//     REPLACES the entity (non-specified attrs disappear). Subsequent
//     fragments MERGE.
//
//   - Entity exists + ?options=update → first fragment MERGES into
//     existing. Subsequent fragments MERGE.
//
// Multi-instance rule per project_batch_multi_instance_ordering: array
// index = time-of-arrival. First element is oldest, last is newest.
// Merges run in array order; the last merged state is what gets
// persisted. Each intermediate state is a notification candidate.
//
// DB flow:
//   - entities that didn't exist at first-occurrence → db.entityBulkCreate.
//   - entities that already existed → db.entityBulkUpdate (replace
//     semantics against the merged final state).
//
// Distops forwarding (§ 10.3.3.4) mirrors Batch Update: per-CSR accum,
// synchronous POST /entityOperations/upsert with the accumulated
// fragments in array order, URL unchanged (minimal-changes rule).
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp, strlen, strncpy, strcasecmp, strcpy
#include <strings.h>                                 // strcasecmp
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corBase/corUriPasswordMask.h"                // corUriPasswordMask
#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbPost, CorVerbPut, CorVerbPatch

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeClone.h"                    // corTreeClone
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/corJsonParse.h"                    // corJsonParse
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize

#include "corJsonld/corLdInit.h"                     // CORLD_CORE_CONTEXT_URL
#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl
#include "corJsonld/corLdCompactTree.h"                // corLdCompactTreeWith

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdOp.h"                           // LdOpCreateEntity, LdOpReplaceEntity, LdOpUpdateAttrs, LdOpBatchUpsert
#include "corNgsild/LdNormalizeInput.h"               // ldNormalizeInput
#include "corNgsild/ldCheckEntity.h"                  // ldCheckEntity
#include "corNgsild/ldApiEntityToDbModel.h"           // ldApiEntityToDbModel
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsEntityKeyword
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*
#include "corNgsild/ldEntityAttrsSet.h"               // ldEntityAttrsSet
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport
#include "db/dbChanges.h"                              // dbChangesAdd, dbChangesFinish
#include "db/dbEntitiesRetrieve.h"                     // dbEntitiesRetrieve
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityCreate, LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "bridge/channelCache.h"                      // channelOutCount
#include "bridge/bridgeServiceSync.h"             // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#include "serviceRoutines/distWriteFragment.h"        // distWriteFragment, distWriteTypeV, distWriteScopeV
#include "serviceRoutines/distWriteRespond.h"         // distWriteBatchEntityJoin, distWriteTreeRender, distWriteBatchEntityResult
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite, channelChecksActive
#endif

#include "troe/TroeDriver.h"                         // TroeEvent, TroeOpEntityCreated
#include "troe/troeDispatch.h"                       // troeDeferEntityEvent, troeFromWrites
#include "troe/troeFromMerge.h"                      // troeDeferAttrEventsFromMerge, troeDeferMembersReplaced
#include "corNgsild/LdSubCache.h"                     // LdSubCache

#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                       // ldDistOp*
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND, DB_ERR, DB_ALREADY_EXISTS
#include "db/Tenant.h"                               // Tenant

#include "corLog/corLog.h"                           // COR_T
#include "coraineTraceLevels.h"                     // CtDistOpRequest

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityBatchAllowed
#endif
#include "serviceRoutines/postEntityBatchUpsert.h"   // Own interface



// -----------------------------------------------------------------------------
//
// addBatchError - append a BatchEntityError (§ 5.2.6.8.2) to errors[].
//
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



//
// applyRemoteBatchResult - a Context Source's answer to a forwarded batch
//
// anyOkV[i]: the source took idV[i]. createdV[i]: it did not have it before. A 201 names the created ones; a 207 does
// not tell created from updated, and the batch is then no 201 either.
//
static void applyRemoteBatchResult(int status, CorNode* respTreeP,
                                    const char* csrRegId,
                                    CorNode* errorsP,
                                    bool* anyOkV,
                                    bool* createdV,
                                    const char** idV, int N)
{
  bool success2xx = (status >= 200 && status < 300);

  // 204: no body; 201: the ids of the created ones as a plain array (TS 104-176), the others updated - no errors in either
  if (success2xx && ((respTreeP == NULL) || (respTreeP->type == CorArray)))
  {
    for (int i = 0; i < N; i++) anyOkV[i] = true;

    if ((status == 201) && (respTreeP != NULL))
    {
      for (CorNode* idP = respTreeP->value.head; idP != NULL; idP = idP->next)
      {
        for (int i = 0; (idP->type == CorString) && (i < N); i++)
          if (strcmp(idV[i], idP->value.s) == 0) createdV[i] = true;
      }
    }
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
// Group - fragments targeting one entity id, in arrival order.
//
typedef struct Group
{
  const char*  id;
  CorNode**    fragV;
  int          count;
  int          capacity;
} Group;



typedef struct CsrAccum
{
  LdRegCacheItem* csr;
  LdRegMode       mode;
  CorNode**       fragV;
  const char**    idV;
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



//
// chopForMode - the fragment's parts to the registrations of one mode. true: one of them, at least, has a part of it
//
static bool chopForMode(Tenant*      tenantP,
                         const char*  entityId,
                         char**       typeArr,
                         char**       scopeV,
                         CorNode*     fragP,
                         bool         bare,
                         LdRegMode    mode,
                         bool         detach,
                         CsrAccum**   aVp,
                         int*         aNp,
                         int*         aCapP,
                         const char*  ownAlias)
{
  if (tenantP->regCacheP == NULL)
    return false;

  bool             any    = false;
  LdRegCacheItem** matchV = NULL;
  int matchN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                 entityId, typeArr, scopeV,
                                                 mode, &matchV);

  for (int m = 0; m < matchN; m++)
  {
    LdRegCacheItem* csr = matchV[m];
    if (csr->endpoint == NULL)                 continue;
    if (ldDistOpCsrWouldLoop(csr, ownAlias))   continue;

    CorNode* chopped = distWriteFragment(fragP, csr, entityId, typeArr, bare, detach);
    if (chopped == NULL)
      continue;

    CsrAccum* a = csrAccumFindOrCreate(aVp, aNp, aCapP, csr, mode);
    csrAccumAppend(a, chopped, entityId);
    any = true;
  }

  ldRegCacheMatchRelease(matchV, matchN);

  return any;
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

    (void) distWriteFragment(fragP, csr, entityId, typeArr, false, /*detach=*/true);
  }

  ldRegCacheMatchRelease(matchV, matchN);
}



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



static bool hasAnyNonKeywordAttr(CorNode* fragP)
{
  if (fragP == NULL || fragP->type != CorObject) return false;
  for (CorNode* c = fragP->value.head; c != NULL; c = c->next)
  {
    if (c->name == NULL)                 continue;
    if (c->name[0] == '@')               continue;
    if (ldTermId(c) == CorTermId)    continue;
    if (ldTermId(c) == CorTermType)  continue;
    return true;
  }
  return false;
}



// -----------------------------------------------------------------------------
//
// postEntityBatchUpsert -
//
bool postEntityBatchUpsert(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  if (bodyP->type != CorArray)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Array",
            "Batch Entity Upsert body must be a JSON array");
    return true;
  }

  int total = 0;
  for (CorNode* c = bodyP->value.head; c != NULL; c = c->next)
  {
    if (c->type == CorNull)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
              "Batch Entity Upsert: null entry at position %d", total);
      return true;
    }
    total++;
  }

  bool hasPreErrors = (corNgsild.batchPreErrors != NULL &&
                       corNgsild.batchPreErrors->value.head != NULL);
  if (total == 0 && !hasPreErrors)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Empty Array",
            "Batch Entity Upsert: input array is empty");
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

  bool updateMode = corNgsild.upsertUpdate;  // false (default) → replace semantics

  //
  // Pass 1 — validate + group by id.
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
        ldCheckEntity(inP, LdOpCreateEntity, NULL, &corRest.kalloc) == false)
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
      corNgsild.rawResponse      = true;
    }
    return true;
  }

  //
  // Pass 2 — per group: retrieve (to decide create-vs-update branch),
  // chop, merge-in-order, defer notifications.
  //
  Tenant*      tenantP   = (Tenant*) corNgsild.tenantP;
  LdSubCache*  subCacheP = (LdSubCache*) tenantP->subCacheP;

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  if (dispatch && ldDistOpLoopDetected(ownAlias))
    dispatch = false;

  CsrAccum*    csrAccums   = NULL;
  int          csrAccumsN  = 0;
  int          csrAccumsCap= 0;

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

  CorNode*     finalsCreate  = corTreeArray(corRest.kallocP, NULL); // new entities → bulk create
  CorNode*     finalsUpdate  = corTreeArray(corRest.kallocP, NULL); // existing entities → bulk replace
  const char** createIdV     = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * slotMax);
  const char** updateIdV     = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * slotMax);
  CorNode**    createEntityV = (CorNode**)    corAlloc(&corRest.kalloc, sizeof(CorNode*) * slotMax);
  CorNode**    updateEntityV = (CorNode**)    corAlloc(&corRest.kalloc, sizeof(CorNode*) * slotMax);
  LdMergeReport* updateReportV = (LdMergeReport*) corAlloc(&corRest.kalloc, sizeof(LdMergeReport) * slotMax);   // ?options=update: what changed, for the store (dbChanges.h)

  //
  // Requests to the DDS side go FIRST, per fragment, before the bulk writes -
  // and what they sent is released once those are done. Only when a bridge
  // carries anything.
  //
  bool             requestsFirst = (channelOutCount() > 0);
#if COR_FEATURE_CHANNEL_CHECKS
  requestsFirst = requestsFirst || channelChecksActive();   // the payload check goes first too - and reports the same way
#endif
  BridgeSyncDone** doneV    = NULL;
  int              doneN    = 0;

  if (requestsFirst == true)                              // nothing at all without a bridge - not even the count
  {
    int fragTotal = 0;

    for (int gi = 0; gi < gN; gi++)
      fragTotal += groups[gi].count;

    doneV = (BridgeSyncDone**) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone*) * (fragTotal + 1));
  }
  int          createN       = 0;
  int          updateN       = 0;
  bool*        anySuccessV   = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * gN);
  bool*        wasCreatedV   = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * gN);
  bool*        srcCreatedV   = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * gN);   // a Context Source created it
  bool*        srcUpdatedV   = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * gN);   // a Context Source had it already
  const char** allIdV        = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * gN);
  bool*        dbErrorV      = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * gN);   // the store refused a write of it (dbErrorFirst)

  memset(dbErrorV,    0, sizeof(bool) * gN);
  memset(srcCreatedV, 0, sizeof(bool) * gN);
  memset(srcUpdatedV, 0, sizeof(bool) * gN);

  //
  // ⭐ TWO LOOPS, split where the DDS step waits. Loop 1 chops each fragment and
  // SENDS its requests to the DDS side; every goal of the batch is then waited
  // for against one deadline; loop 2 applies what the transport accepted. In
  // one loop, each Entity's goals would wait before the next Entity's were even
  // sent - a batch's wait the sum of its goals', not the slowest of them.
  //
  // What crosses from one loop to the other is per Entity (a group) or per
  // fragment, below. Errors are collected per Entity and joined in batch order
  // at the end, so the split does not reorder errors[].
  //
  int fragAll = 0;

  for (int gi = 0; gi < gN; gi++)
    fragAll += groups[gi].count;

  CorNode**        existingDbV  = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * gN);
  CorNode**        groupErrorsV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * gN);
  bool*            groupLiveV   = (bool*)    corAlloc(&corRest.kalloc, sizeof(bool)   * gN);   // got past the retrieve
  bool*            existsV      = (bool*)    corAlloc(&corRest.kalloc, sizeof(bool)   * gN);
  int*             fragBaseV    = (int*)     corAlloc(&corRest.kalloc, sizeof(int)    * gN);   // a group's first fragment, in the per-fragment arrays
  bool*            readyV       = (bool*)    corAlloc(&corRest.kalloc, sizeof(bool)   * (fragAll + 1));   // made it through loop 1
  BridgeSyncDone** fragDoneV    = (requestsFirst == true) ? (BridgeSyncDone**) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone*) * (fragAll + 1)) : NULL;

  memset(groupErrorsV, 0, sizeof(CorNode*) * gN);
  memset(groupLiveV,   0, sizeof(bool)    * gN);
  memset(readyV,       0, sizeof(bool)    * (fragAll + 1));

  if (fragDoneV != NULL)
    memset(fragDoneV, 0, sizeof(BridgeSyncDone*) * (fragAll + 1));

  for (int gi = 0, base = 0; gi < gN; gi++)
  {
    fragBaseV[gi]  = base;
    base          += groups[gi].count;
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

    groupErrorsV[gi]   = groupErrorsP;
    anySuccessV[gi]    = false;
    wasCreatedV[gi]    = false;

    if (retrieved == false)
    {
      addBatchError(groupErrorsP, g->id, 500,
                    LD_ERROR_INTERNAL_ERROR, "Internal Error",
                    "entityRetrieve not supported by this DB plugin", NULL);
      continue;
    }

    CorNode* existingDb = retrievedV[gi];
    int      r          = retrieveRV[gi];

    bool exists = (r == DB_OK && existingDb != NULL);
    if (!exists && r != DB_NOT_FOUND && r != DB_OK)
    {
      addBatchError(groupErrorsP, g->id, 500,
                    LD_ERROR_INTERNAL_ERROR, "Internal Error",
                    "database error during retrieve", NULL);
      continue;
    }

    groupLiveV[gi]  = true;
    existingDbV[gi] = existingDb;
    existsV[gi]     = exists;

    //
    // Each fragment in array order: distops chop, then - the fragment being
    // final now - its requests to the DDS side are SENT. Applied in loop 2.
    //
    for (int fi = 0; fi < g->count; fi++)
    {
      CorNode* fragP = g->fragV[fi];

      // Track whether the fragment had any user-supplied attribute
      // BEFORE the chop runs. If the user typed in attrs and all of
      // them were chopped (claimed by exclusive / redirect CSRs), the
      // local store has nothing to write and the entity must NOT be
      // created locally as a bare {id, type} stub. Distinguishing this
      // from a legit "user posted only id/type/scope" upsert is the
      // whole point of preChopHadAttrs.
      bool preChopHadAttrs = hasAnyNonKeywordAttr(fragP);

      //
      // Distops chop (order: exclusive → redirect → inclusive).
      //
      if (dispatch)
      {
        char**  typeArr = distWriteTypeV(fragP);
        char**  scopeV  = distWriteScopeV(fragP);

        bool bare    = (preChopHadAttrs == false);
        bool claimed = chopForMode(tenantP, g->id, typeArr, scopeV, fragP, bare,
                                   LdRegModeExclusive, true,
                                   &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
        // Redirect: clone (multiple redirect CSRs may cover the same
        // entity, all must receive a copy), then purge the redirect-
        // claimed attrs once, so the local apply only sees what's left.
        claimed = chopForMode(tenantP, g->id, typeArr, scopeV, fragP, bare,
                              LdRegModeRedirect, false,
                              &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias) || claimed;

        if (bare && claimed)   // no Attributes, and the whole Entity is another broker's: nothing of it is local
          continue;

        purgeRedirAttrsFromFragment(tenantP, g->id, typeArr, scopeV, fragP, ownAlias);
        chopForMode(tenantP, g->id, typeArr, scopeV, fragP, bare,
                    LdRegModeInclusive, false,
                    &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
      }

      //
      // Nothing-left-to-apply local shortcut: if the fragment's attrs
      // were all chopped, skip local merge for THIS instance. The
      // create/update decision still depends on whether THE GROUP sees
      // any local write by the end, so we only decide post-loop.
      //
      // Exception: a fragment with no non-keyword attrs in the
      // ORIGINAL user input (preChopHadAttrs == false) is a legit
      // upsert payload (entity carrying only id / type / scope, e.g.
      // building-with-two-types.jsonld). Without this carve-out the
      // entity-level shape change (type singular → array, scope
      // changes) wouldn't reach the bulk-update path and the test
      // 004_03_05 / 004_08_01 type-mutation assertion fails. Any
      // fragment, not only the Entity's first: in replace mode a later
      // one leaves the Entity without Attributes (§ 10.3.3.3: in
      // chronological order). But if the user DID supply attrs and the
      // chop emptied the fragment, skip local — the entity has nothing
      // to live by here.
      //
      if (!hasAnyNonKeywordAttr(fragP) && preChopHadAttrs)
        continue;

      //
      // An API plugin's word on the fragment (corNgsild.attrsAppendHook), on the entity read above - NULL: there is
      // none, the fragment creates it. false: the fragment is not written, and the plugin reports it
      //
      if ((corNgsild.attrsAppendHook != NULL) && (corNgsild.attrsAppendHook(corNgsild.attrsAppendHookCtx, exists ? existingDb : NULL, fragP) == false))
        continue;

      ldApiEntityToDbModel(fragP, &corRest.kalloc, 0);

      readyV[fragBaseV[gi] + fi] = true;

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
  // DDS step refused is reported, and the rest applied, notified and recorded.
  //
  for (int gi = 0; gi < gN; gi++)
  {
    if (groupLiveV[gi] == false)
      continue;

    Group*  g            = &groups[gi];
    CorNode* existingDb  = existingDbV[gi];
    bool    exists       = existsV[gi];
    CorNode* groupErrorsP = groupErrorsV[gi];

    // finalP is our in-memory running state. For upsert:
    //   - exists && replace mode: we'll set finalP to a clone of first frag
    //     AFTER the chop for the first frag (so chopped attrs aren't kept).
    //   - exists && update mode: finalP = existingDb; merge all frags in order.
    //   - !exists: finalP = clone of first frag (post-chop); merge remaining.
    CorNode* finalP = exists ? existingDb : NULL;

    bool          anyLocal = false;
    LdMergeReport dbReport = { NULL };

    //
    // The store records the history from its own writes, and the batch names this Entity more than once:
    // the store is given each fragment's state, in order, with what that fragment changed - written only
    // as the last, the history holds the last state alone (§ 10.3.3.3: each fragment its own)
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
      // refused, was left out of the fragment and is this Entity's error. In
      // the default (replace) mode leaving it out would DELETE it, so it keeps
      // the value it had - not written means unchanged, as for a replace of
      // one Entity.
      //
      if (doneP != NULL)
      {
        for (int ix = 0; ix < doneP->notWrittenP->n; ix++)
        {
          addBatchError(groupErrorsP, g->id, doneP->notWrittenP->statusV[ix],
                        doneP->notWrittenP->typeV[ix],
                        doneP->notWrittenP->titleV[ix],
                        doneP->notWrittenP->reasonV[ix], NULL);

          if (updateMode == false)
          {
            CorNode* prevP = (finalP != NULL) ? finalP : existingDb;
            CorNode* keepP = (prevP != NULL) ? corTreeLookup(prevP, doneP->notWrittenP->attrV[ix]) : NULL;

            if (keepP != NULL)
              corTreeChildAdd(fragP, corTreeClone(corRest.kallocP, keepP));
          }
        }
      }

      //
      // Branch: the fragment that creates the Entity vs the ones after it. Not by its place in the batch: the
      // fragments before it may all be a Context Source's.
      //
      LdMergeReport report = { NULL };
      LdNotifyOp  notifyOp = LdNotifyEntityUpdate;

      if ((finalP == NULL) && !exists)
      {
        // First local fragment for a MISSING entity → create.
        finalP    = corTreeClone(corRest.kallocP, fragP);
        notifyOp  = LdNotifyEntityCreate;
        wasCreatedV[gi] = true;
      }
      else if (!updateMode)
      {
        // § 10.3.3.3 default (replace) — every fragment fully replaces
        // the previous state. Synthesise a merge report between previous
        // finalP (or existingDb on the first iteration) and the new fragP
        // so attr-level notification triggers still fire.
        //
        // § 5.2.4 — entity-level createdAt is set when the entity was first
        // entered into the system; carry it over from prevP so a replace
        // doesn't reset it. modifiedAt gets stamped fresh by the DB
        // layer on every write.
        CorNode* prevP = (finalP != NULL) ? finalP : existingDb;
        CorNode* newFinalP = corTreeClone(corRest.kallocP, fragP);

        if (prevP != NULL)
        {
          CorNode* prevCreatedP = corTreeLookup(prevP, "createdAt");
          if (prevCreatedP != NULL && prevCreatedP->type == CorInt)
          {
            // ldApiEntityToDbModel stamped fragP with a fresh createdAt;
            // overwrite that with the previous entity's value (§ 5.2.4).
            CorNode* nCreated = corTreeLookup(newFinalP, "createdAt");
            if (nCreated == NULL)
              corTreeChildAdd(newFinalP, corTreeClone(corRest.kallocP, prevCreatedP));
            else if (nCreated->type == CorInt)
              nCreated->value.i = prevCreatedP->value.i;
          }

          // § 10.2.3.4 — replacing an attribute instance must keep its
          // original createdAt. DB-shape attrs are objects keyed by
          // datasetId: { "@none": {createdAt,...}, "urn:x": {...} }.
          // Walk newFinalP's attrs and patch instance-level createdAt
          // from the matching prev instance (same attr + datasetId).
          for (CorNode* nAttr = newFinalP->value.head; nAttr != NULL; nAttr = nAttr->next)
          {
            if (nAttr->name == NULL || ldIsEntityMember(nAttr)) continue;
            if (nAttr->type != CorObject)                               continue;

            CorNode* pAttr = corTreeLookup(prevP, nAttr->name);
            if (pAttr == NULL || pAttr->type != CorObject)              continue;

            for (CorNode* nInst = nAttr->value.head; nInst != NULL; nInst = nInst->next)
            {
              if (nInst->type != CorObject) continue;
              CorNode* pInst = corTreeLookup(pAttr, nInst->name);
              if (pInst == NULL || pInst->type != CorObject) continue;

              CorNode* pInstCreated = corTreeLookup(pInst, "createdAt");
              if (pInstCreated == NULL || pInstCreated->type != CorInt) continue;

              CorNode* nInstCreated = corTreeLookup(nInst, "createdAt");
              if (nInstCreated == NULL)
                corTreeChildAdd(nInst, corTreeClone(corRest.kallocP, pInstCreated));
              else if (nInstCreated->type == CorInt)
                nInstCreated->value.i = pInstCreated->value.i;
            }
          }
        }

        //
        // The change report of a Replace - the one PUT /entities/{id} makes.
        // A copy of it here skipped none of the Entity's own members (its
        // createdAt and modifiedAt came out as changed Attributes, in the
        // notifications and as rows of the temporal history) and carried no
        // preValue, so an instance the replace removed was never a deletion.
        //
        if (prevP != NULL)
        {
          ldEntityReplaceReport(prevP, newFinalP, &report);

          //
          // The report has no entity members: the Scope the replace set, changed or removed is its own event
          //
          CorNode* typeP = corTreeLookup(newFinalP, "type");
          troeDeferMembersReplaced(tenantP, g->id, ((typeP != NULL) && (typeP->type == CorString)) ? typeP->value.s : NULL,
                                 prevP, newFinalP, corRest.requestStartTime);
        }
        else
        {
          report.changes = corTreeArray(corRest.kallocP, NULL);
          for (CorNode* fAttr = fragP->value.head; fAttr != NULL; fAttr = fAttr->next)
          {
            if (fAttr->name == NULL || ldIsNotAttribute(fAttr))  continue;
            CorNode* chg = corTreeObject(corRest.kallocP, NULL);
            corTreeChildAdd(chg, corTreeString(corRest.kallocP, "attr", (char*) fAttr->name));
            corTreeChildAdd(chg, corTreeString(corRest.kallocP, "reason", (char*) "attributeCreated"));
            corTreeChildAdd(report.changes, chg);
          }
        }

        finalP = newFinalP;
      }
      else
      {
        // Update mode (?options=update): merge into running state.
        if (finalP == NULL)
          finalP = corTreeClone(corRest.kallocP, fragP);
        else
        {
          ldEntityAttrsSet(finalP, fragP, true,
                           corRest.requestStartTime, &report, corRest.kallocP);
          dbChangesAdd(&dbReport, &report);
        }
      }

      anyLocal = true;

      if (subCacheP != NULL)
      {
        CorNode* snapshot = corTreeClone(corRest.kallocP, finalP);
        ldNotifyDefer(subCacheP, snapshot, notifyOp,
                      (notifyOp == LdNotifyEntityUpdate) ? &report : NULL);
      }

      // TRoE: optimistic per-fragment events. For created entities,
      // emit one entityCreated; the per-attr breakdown comes from the
      // corDB plugin walking entitySnapshot at dispatch time. For
      // update mode, emit per-attr events from the merge report.
      //
      // The events are written after the batch, and in update mode a later
      // fragment of the same Entity merges into finalP in place - so a fragment
      // with another one after it hands over a copy of its state, or every
      // instance it made records the last fragment's values (§ 10.3.3.3: the
      // fragments are processed in chronological order, each one its own).
      //
      CorNode* stateP = (fi < g->count - 1) ? corTreeClone(corRest.kallocP, finalP) : finalP;

      {
        CorNode*    tn     = corTreeLookup(stateP, "type");
        const char* etype  = (tn != NULL && tn->type == CorString) ? tn->value.s : NULL;

        if (notifyOp == LdNotifyEntityCreate)
        {
          TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
          memset(tevP, 0, sizeof(*tevP));
          tevP->op             = TroeOpEntityCreated;
          tevP->tenantP        = tenantP;
          tevP->entityId       = g->id;
          tevP->entityType     = etype;
          tevP->modifiedAtNs   = corRest.requestStartTime;
          tevP->entitySnapshot = stateP;
          troeDeferEntityEvent(tevP);
        }
        else
        {
          troeDeferAttrEventsFromMerge(tenantP, g->id, etype, stateP, &report,
                                       corRest.requestStartTime);
        }
      }

      if (eachState == true)
      {
        LdMergeReport stateRep = { NULL };

        if (updateMode == true)
        {
          dbChangesAdd(&stateRep, &report);
          dbChangesFinish(&stateRep, stateP);
        }

        stateV[stateN]    = stateP;
        stateRepV[stateN] = stateRep;
        stateN++;
      }
    }

    if (!anyLocal)
      continue;  // everything chopped away; distops will carry the ids

    //
    // Each state its own write: a created Entity's first state to the create slots, every later one
    // (and every state of an Entity that existed) to the update slots - in order, which the store keeps
    //
    if ((eachState == true) && (stateN > 1))
    {
      for (int si = 0; si < stateN; si++)
      {
        if ((si == 0) && (wasCreatedV[gi] == true))
        {
          createEntityV[createN] = stateV[si];
          createIdV[createN++]   = g->id;
          corTreeChildAdd(finalsCreate, stateV[si]);
        }
        else
        {
          updateReportV[updateN] = stateRepV[si];
          updateEntityV[updateN] = stateV[si];
          updateIdV[updateN++]   = g->id;
          corTreeChildAdd(finalsUpdate, stateV[si]);
        }
      }
      continue;
    }

    //
    // Route to the right bulk write slot.
    //
    if (wasCreatedV[gi])
    {
      createEntityV[createN] = finalP;
      createIdV[createN++]   = g->id;
      corTreeChildAdd(finalsCreate, finalP);
    }
    else
    {
      if (updateMode)
        dbChangesFinish(&dbReport, finalP);
      updateReportV[updateN] = dbReport;
      updateEntityV[updateN] = finalP;
      updateIdV[updateN++]   = g->id;
      corTreeChildAdd(finalsUpdate, finalP);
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
  // Pass 3 — synchronous distops forward, one POST /entityOperations/upsert
  // per accumulating CSR. The forward inherits the incoming options mode via
  // query string so the remote makes the same create/update decision.
  //
  const char* forwardQueryString = updateMode ? "?options=update" : NULL;
  int         fwdQsLen           = (forwardQueryString != NULL) ? (int) strlen(forwardQueryString) : 0;

  //
  // A CSR without Batch Entity Upsert gets, per Entity (§ 10.3.3.4), in the same fan-out: a Create Entity when it
  // supports that - and, when that Entity already exists there, a second round: a Replace Entity (replace mode) or
  // an Update Attributes (?options=update), when supported, an OperationNotSupported error otherwise. Without
  // Create Entity: the Replace Entity or Update Attributes directly. One request per Entity: its fragments joined -
  // the last one alone for a replace, the later Attribute winning for an update - the requests of one fan-out
  // having no order among them.
  //
  {
    int itemMax = csrAccumsN;
    for (int ai = 0; ai < csrAccumsN; ai++)
      itemMax += csrAccums[ai].count;

    LdDistOpBatchItem*   bItems   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchItem));
    memset(bItems, 0, itemMax * sizeof(LdDistOpBatchItem));
    LdDistOpBatchResult* bResults = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchResult));
    int*                 bIdx     = (int*)  corAlloc(&corRest.kalloc, (itemMax + 1) * sizeof(int));    // a forward's: the index of its CSR in csrAccums. As big as the batch: not on the stack
    int*                 bEntity  = (int*)  corAlloc(&corRest.kalloc, (itemMax + 1) * sizeof(int));    // a single-Entity request's: the index of its Entity in the CSR's idV; a batch's: -1
    bool*                bCreate  = (bool*) corAlloc(&corRest.kalloc, (itemMax + 1) * sizeof(bool));   // a Create Entity - an AlreadyExists answer goes to round 2
    LdDistOpBatchItem*   b2Items  = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchItem));   // round 2, per round-1 item
    int                  bCount   = 0;
    memset(bResults, 0, itemMax * sizeof(LdDistOpBatchResult));
    memset(b2Items,  0, itemMax * sizeof(LdDistOpBatchItem));

    const char* batchPath    = "/ngsi-ld/v1/entityOperations/upsert";
    int         batchPathLen = strlen(batchPath);

    for (int ai = 0; ai < csrAccumsN; ai++)
    {
      CsrAccum*       a   = &csrAccums[ai];
      LdRegCacheItem* csr = a->csr;

      if (a->count == 0) continue;

      bool canCreate  = ldRegOpSupported(csr, LdOpCreateEntity);
      bool canReplace = (updateMode == false) && ldRegOpSupported(csr, LdOpReplaceEntity);
      bool canUpdate  = (updateMode == true)  && ldRegOpSupported(csr, LdOpUpdateAttrs);

      if ((ldRegOpSupported(csr, LdOpBatchUpsert) == false) && (canCreate || canReplace || canUpdate))
      {
        int baseLen = strlen(csr->endpoint);
        int pathLen = sizeof("/ngsi-ld/v1/entities/") - 1;
        int sufLen  = sizeof("/attrs/") - 1;          // trailing slash: TS 104-176 § 7.4.2

        for (int i = 0; i < a->count; i++)
        {
          bool seen = false;                          // its Entity has its request already (distWriteBatchEntityJoin)
          for (int j = 0; (j < i) && (seen == false); j++)
            seen = (strcmp(a->idV[j], a->idV[i]) == 0);
          if (seen == true)
            continue;

          CorNode* entityP  = distWriteBatchEntityJoin(csr, a->fragV, a->idV, a->count, i,
                                                       (updateMode == true) ? DistWriteJoinLaterWins : DistWriteJoinLastOnly);
          char*    fullBody = distWriteTreeRender(entityP);           // Create Entity, Replace Entity: the Entity, id and all
          CorNode* idP      = corTreeLookup(entityP, "id");

          if (idP != NULL)
            corTreeChildRemove(entityP, idP);

          char* attrsBody = distWriteTreeRender(entityP);             // Update Attributes: the id is in the URL
          int   idLen     = strlen(a->idV[i]);
          char* entityUrl = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + 1);
          char* attrsUrl  = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + sufLen + 1);

          memcpy(entityUrl, csr->endpoint, baseLen);
          memcpy(entityUrl + baseLen, "/ngsi-ld/v1/entities/", pathLen);
          memcpy(entityUrl + baseLen + pathLen, a->idV[i], idLen + 1);
          memcpy(attrsUrl, entityUrl, baseLen + pathLen + idLen);
          memcpy(attrsUrl + baseLen + pathLen + idLen, "/attrs/", sufLen + 1);

          //
          // The replace, or the update - round 2 after a Create Entity, the request itself without one
          //
          LdDistOpBatchItem* r2P = &b2Items[bCount];

          r2P->csr     = csr;
          r2P->hasVerb = true;
          if (canReplace == true)
          {
            r2P->url     = entityUrl;
            r2P->verb    = CorVerbPut;
            r2P->body    = fullBody;
            r2P->bodyLen = strlen(fullBody);
          }
          else if (canUpdate == true)
          {
            r2P->url     = attrsUrl;
            r2P->verb    = CorVerbPatch;
            r2P->body    = attrsBody;
            r2P->bodyLen = strlen(attrsBody);
          }
          else
            r2P->csr = NULL;                          // nothing to retry an AlreadyExists with

          if (canCreate == true)
          {
            char* createUrl = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen);   // "/ngsi-ld/v1/entities", no slash

            memcpy(createUrl, csr->endpoint, baseLen);
            memcpy(createUrl + baseLen, "/ngsi-ld/v1/entities", pathLen);   // pathLen - 1 chars + the zero

            bItems[bCount].csr     = csr;
            bItems[bCount].url     = createUrl;
            bItems[bCount].body    = fullBody;
            bItems[bCount].bodyLen = strlen(fullBody);
            bCreate[bCount]        = true;
          }
          else
          {
            bItems[bCount] = *r2P;
            bCreate[bCount] = false;
          }

          bIdx[bCount]    = ai;
          bEntity[bCount] = i;
          bCount++;
        }
        continue;
      }

      if (!ldRegOpSupported(csr, LdOpBatchUpsert))
      {
        if (a->mode == LdRegModeExclusive || a->mode == LdRegModeRedirect)
        {
          const char* detail = (a->mode == LdRegModeExclusive)
                               ? ((updateMode == true) ? "exclusive registration does not support upsertBatch, createEntity nor updateAttrs"
                                                       : "exclusive registration does not support upsertBatch, createEntity nor replaceEntity")
                               : ((updateMode == true) ? "redirect registration does not support upsertBatch, createEntity nor updateAttrs"
                                                       : "redirect registration does not support upsertBatch, createEntity nor replaceEntity");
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
      char* url     = (char*) corAlloc(&corRest.kalloc, baseLen + batchPathLen + fwdQsLen + 1);
      strcpy(url, csr->endpoint);
      strcpy(url + baseLen, batchPath);
      if (fwdQsLen > 0) strcpy(url + baseLen + batchPathLen, forwardQueryString);

      char* body = renderBatchBody(csr, batchArr);

      char shown[1024];
      COR_T(CtDistOpRequest, "forward: POST %s", corUriPasswordMask(url, shown, sizeof(shown)));
      bItems[bCount].csr     = csr;
      bItems[bCount].url     = url;
      bItems[bCount].body    = body;
      bItems[bCount].bodyLen = strlen(body);
      bIdx[bCount]           = ai;
      bEntity[bCount]        = -1;
      bCreate[bCount]        = false;
      bCount++;
    }

    if (bCount > 0)
    {
      ldDistOpSendMulti(bItems, bCount, CorVerbPost, ownAlias, bResults);

      //
      // Round 2: a Create Entity answered AlreadyExists - the replace or the update, when there is one
      //
      LdDistOpBatchItem*   r2Items   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, bCount * sizeof(LdDistOpBatchItem));
      LdDistOpBatchResult* r2Results = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, bCount * sizeof(LdDistOpBatchResult));
      int*                 r2Of      = (int*) corAlloc(&corRest.kalloc, (bCount + 1) * sizeof(int));   // the round-1 item a round-2 item retries
      int                  r2Count   = 0;

      memset(r2Results, 0, bCount * sizeof(LdDistOpBatchResult));

      for (int bi = 0; bi < bCount; bi++)
      {
        if (bCreate[bi] == false)                     continue;
        if (bResults[bi].statusCode != 409)           continue;

        CorNode* typeP = (bResults[bi].responseTree != NULL) ? corTreeLookup(bResults[bi].responseTree, "type") : NULL;
        if ((typeP != NULL) && (typeP->type == CorString) && (strstr(typeP->value.s, "AlreadyExists") == NULL))
          continue;                                   // a Conflict of another kind: an error as it is

        if (b2Items[bi].csr == NULL)
        {
          CsrAccum* a = &csrAccums[bIdx[bi]];

          addBatchError(errorsP, a->idV[bEntity[bi]], 422, LD_ERROR_OP_NOT_SUPPORTED, "Operation not supported by the registration",
                        (updateMode == true) ? "the Entity exists at the source, which supports no updateAttrs"
                                             : "the Entity exists at the source, which supports no replaceEntity",
                        bItems[bi].csr->regId);
          bCreate[bi] = false;
          bEntity[bi] = -2;                           // done: no outcome of its own
          continue;
        }

        r2Items[r2Count] = b2Items[bi];
        r2Of[r2Count]    = bi;
        r2Count++;
      }

      if (r2Count > 0)
      {
        ldDistOpSendMulti(r2Items, r2Count, CorVerbPost, ownAlias, r2Results);

        for (int ri = 0; ri < r2Count; ri++)        // the retry's outcome is the Entity's
        {
          int bi = r2Of[ri];

          bItems[bi]   = r2Items[ri];
          bResults[bi] = r2Results[ri];
        }
      }

      for (int bi = 0; bi < bCount; bi++)
      {
        CsrAccum* a = &csrAccums[bIdx[bi]];

        if (bEntity[bi] == -2)
          continue;

        CorNode* respTreeP = bResults[bi].responseTree;     // parsed at reception (HTTP), or as it came (cor://, no text)

        if (respTreeP != NULL)
          ldStripAtContext(respTreeP);

        bool* groupOk = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * a->count);
        bool* created = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * a->count);
        for (int k = 0; k < a->count; k++) groupOk[k] = false;
        for (int k = 0; k < a->count; k++) created[k] = false;

        if (bEntity[bi] >= 0)
        {
          distWriteBatchEntityResult(bResults[bi].statusCode, respTreeP, bResults[bi].errorDetail, bItems[bi].csr->regId, errorsP,
                                     a->idV[bEntity[bi]], "Attributes not updated", &groupOk[bEntity[bi]]);
          created[bEntity[bi]] = (bResults[bi].statusCode == 201);
        }
        else
          applyRemoteBatchResult(bResults[bi].statusCode, respTreeP, bItems[bi].csr->regId,
                                 errorsP, groupOk, created, a->idV, a->count);

        for (int k = 0; k < a->count; k++)
        {
          if (!groupOk[k]) continue;
          for (int gi = 0; gi < gN; gi++)
          {
            if (strcmp(allIdV[gi], a->idV[k]) == 0)
            {
              anySuccessV[gi] = true;
              if (created[k] == true)
                srcCreatedV[gi] = true;
              else
                srcUpdatedV[gi] = true;
              break;
            }
          }
        }
      }
    }
  }

  //
  // Pass 4 — bulk DB writes: create for new ids, update for existing.
  //
  if (createN > 0)
  {
    if (db.entityBulkCreate == NULL)
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Batch Entity Upsert (create path) not supported by this DB plugin");
      return true;
    }
    int* resultsV = (int*) corAlloc(&corRest.kalloc, sizeof(int) * createN);
    db.entityBulkCreate(tenantP, finalsCreate, resultsV);

    //
    // Released after the LAST bulk write - the update path's below, when there
    // is one - so that nothing sent before either lands before it.
    //

    for (int k = 0; k < createN; k++)
    {
      const char* eid = createIdV[k];

      if ((resultsV[k] != DB_OK) && (dbErrorFirst(allIdV, dbErrorV, gN, eid) == false))
        continue;

      switch (resultsV[k])
      {
        case DB_OK:
          for (int gi = 0; gi < gN; gi++)
            if (strcmp(allIdV[gi], eid) == 0) { anySuccessV[gi] = true; break; }
          break;
        case DB_ALREADY_EXISTS:
          // Rare race: entity appeared between retrieve and bulk-create.
          addBatchError(errorsP, eid, 409,
                        LD_ERROR_ALREADY_EXISTS, "Already Exists",
                        "entity appeared between retrieve and bulk create", NULL);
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
                        "database error during batch upsert create", NULL);
          break;
      }
    }
  }

  if (updateN > 0)
  {
    //
    // ?options=update: to the store as what changed in each entity (dbChanges.h) - it applies and logs
    // just those attributes. The default replaces the entity, and the entity is the change.
    //
    bool asChanges = (updateMode == true) && (db.entityBulkChangesApply != NULL);

    if ((asChanges == false) && (db.entityBulkUpdate == NULL))
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Batch Entity Upsert (update path) not supported by this DB plugin");
      return true;
    }
    int* resultsV = (int*) corAlloc(&corRest.kalloc, sizeof(int) * updateN);

    if (asChanges)
    {
      for (int k = 0; k < updateN; k++)
        resultsV[k] = DB_OK;
      db.entityBulkChangesApply(tenantP, finalsUpdate, updateEntityV, updateReportV, resultsV);
    }
    else
      db.entityBulkUpdate(tenantP, finalsUpdate, resultsV);

    for (int k = 0; k < updateN; k++)
    {
      const char* eid = updateIdV[k];

      if ((resultsV[k] != DB_OK) && (dbErrorFirst(allIdV, dbErrorV, gN, eid) == false))
        continue;

      switch (resultsV[k])
      {
        case DB_OK:
          for (int gi = 0; gi < gN; gi++)
            if (strcmp(allIdV[gi], eid) == 0) { anySuccessV[gi] = true; break; }
          break;
        case DB_NOT_FOUND:
          // Rare race: entity disappeared between retrieve and bulk-update.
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
                        "database error during batch upsert update", NULL);
          break;
      }
    }
  }

  //
  // Both bulk writes are done: what went to the DDS side before them may land.
  //
  for (int ix = 0; ix < doneN; ix++)
    bridgeRequestsWritten(doneV[ix]);

  //
  // Pass 5 — response.
  //
  int successCount = 0;
  int createdCount = 0;
  for (int gi = 0; gi < gN; gi++)
  {
    if (!anySuccessV[gi])
      continue;

    //
    // Created by a Context Source: an entity not existing prior to the request (TS 104-176 § 7.8.3.1) - unless it was here,
    // or another source had it
    //
    if (srcCreatedV[gi] && (srcUpdatedV[gi] == false) && (existsV[gi] == false))
      wasCreatedV[gi] = true;

    corTreeChildAdd(successP, corTreeString(corRest.kallocP, NULL, (char*) allIdV[gi]));
    successCount++;
    if (wasCreatedV[gi])
      createdCount++;
  }

  int errorCount = 0;
  for (CorNode* p = errorsP->value.head; p != NULL; p = p->next) errorCount++;

  //
  // Status code per TS 104-176 § 7.8.3.1:
  //   201 Created — all entities succeeded AND at least one was created.
  //   204 No Content — all succeeded AND none were created (i.e. all updates).
  //   207 Multi-Status — some success + some errors.
  //   409 Conflict — all failed.
  //
  // § 10.3.3 — batch upsert: 201 if anything was created, 204 if all updates,
  // both also require errors=0. The (success=0, errors=0) case is success too.
  if (errorCount == 0)
  {
    corRest.out.httpStatusCode = (createdCount > 0) ? 201 : 204;
    if (createdCount > 0)
    {
      // § 10.3.3.5: 201 body is the array of newly-created entity IDs (the
      // "S Array"), not the BatchOperationResult shape — that's reserved
      // for 207 Multi-Status.
      CorNode* createdP = corTreeArray(corRest.kallocP, NULL);
      for (int gi = 0; gi < gN; gi++)
      {
        if (anySuccessV[gi] && wasCreatedV[gi])
          corTreeChildAdd(createdP, corTreeString(corRest.kallocP, NULL, (char*) allIdV[gi]));
      }
      corRest.out.responseTree = createdP;
      corNgsild.rawResponse    = true;
    }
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
    corRest.out.responseTree   = respBodyP;
    corRest.out.httpStatusCode = 207;
  }
  corNgsild.rawResponse      = true;
  return true;
}
