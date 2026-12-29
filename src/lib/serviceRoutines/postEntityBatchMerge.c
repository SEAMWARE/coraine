//
// FILE            postEntityBatchMerge.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entityOperations/merge — Batch Entity Merge (§ 10.3.5).
//
// Semantics match Merge Attribute (§ 10.2.9) per-entity, extended to a
// list. Merge is surgical: only attributes named in the fragment are
// touched; null values remove. Unlike Update, unrelated attributes on
// the target entity are untouched.
//
// Multi-instance same id in one batch: fragments are applied in array
// order (first = oldest, last = newest). Each fragment's merge is
// processed individually by the DB plugin (retrieve + apply + write)
// so null-delete-then-reset sequences are correct.
//
// Flow:
//
//   Pass 1 — validate + group by id (array order preserved).
//   Pass 2 — per fragment: distops chop + accumulate non-empty local
//            fragments into localFragsArr.
//   Pass 3 — synchronous distops forward per CSR.
//   Pass 4 — db.entityBulkRetrieve fetches all current docs, the broker
//            ldEntityMerge's each fragment into its target (array order),
//            then db.entityBulkChangesApply persists the surgical change-sets.
//   Pass 5 — defer-notify per successful fragment (in array order).
//   Pass 6 — response: BatchOperationResult § 5.2.6.8.1. Dedup success[]
//            by id.
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strlen, strncpy, strcasecmp, strcpy
#include <strings.h>                                 // strcasecmp
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbPost, CorVerbPatch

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
#include "corNgsild/LdOp.h"                           // LdOpMergeEntity, LdOpBatchMerge
#include "corNgsild/LdNormalizeInput.h"               // ldNormalizeInput
#include "corNgsild/ldCheckEntity.h"                  // ldCheckEntity
#include "corNgsild/ldApiEntityToDbModel.h"           // ldApiEntityToDbModel
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/LdProblem.h"                      // LD_ERROR_RESOURCE_NOT_FOUND, LD_ERROR_CONFLICT, LD_ERROR_INTERNAL_ERROR
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityUpdate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "corNgsild/ldIsEntityKeyword.h"              // ldIsNotAttributeName
#include "bridge/channelCache.h"                      // channelOutCount
#include "bridge/bridgeServiceSync.h"             // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#include "serviceRoutines/distWriteRespond.h"         // distWriteBatchNotFoundPrune, distWriteBatchEntityBody, distWriteBatchEntityResult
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
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "corAlloc/corAllocStrdup.h"                  // corAllocStrdup
#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND, DB_ERR, DB_BAD_INPUT
#include "db/Tenant.h"                               // Tenant

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityBatchAllowed
#endif
#include "serviceRoutines/idIndex.h"                  // IdIndex, idIndexInit, idIndexAdd, idIndexLookup
#include "serviceRoutines/postEntityBatchMerge.h"    // Own interface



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
    IdIndex sentIndex;

    idIndexInit(&sentIndex, N);
    for (int i = 0; i < N; i++)
      idIndexAdd(&sentIndex, idV[i], i);

    for (CorNode* sP = remoteSuccess->value.head; sP != NULL; sP = sP->next)
    {
      int i = (sP->type == CorString)? idIndexLookup(&sentIndex, sP->value.s) : -1;

      if (i != -1)
        anyOkV[i] = true;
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
// CsrAccum -
//
typedef struct CsrAccum
{
  LdRegCacheItem* csr;
  LdRegMode       mode;
  CorNode**       fragV;
  const char**    idV;
  int             count;
  int             capacity;
} CsrAccum;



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
// call has run with detach=false. The detach has to be deferred until
// all redirect CSRs covering this entity have been served, otherwise the
// second-and-onwards ones find an empty fragment (D008_01_red-class
// bug for the batch-merge path).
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
// fragmentId - a fragment's entity id, as the DDS step names it
//
static const char* fragmentId(CorNode* fragP, const char* fallback)
{
  CorNode* idNodeP = corTreeLookup(fragP, "id");

  return ((idNodeP != NULL) && (idNodeP->type == CorString)) ? idNodeP->value.s : fallback;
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
// postEntityBatchMerge -
//
bool postEntityBatchMerge(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  if (bodyP->type != CorArray)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Array",
            "Batch Entity Merge body must be a JSON array");
    return true;
  }

  int total = 0;
  for (CorNode* c = bodyP->value.head; c != NULL; c = c->next)
  {
    if (c->type == CorNull)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
              "Batch Entity Merge: null entry at position %d", total);
      return true;
    }
    total++;
  }

  bool hasPreErrors = (corNgsild.batchPreErrors != NULL &&
                       corNgsild.batchPreErrors->value.head != NULL);
  if (total == 0 && !hasPreErrors)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Empty Array",
            "Batch Entity Merge: input array is empty");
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
  // Pass 1 — validate + extract id per fragment. We keep the array order
  // and the fragment list flat; same-id duplicates are applied in order
  // by the DB plugin.
  //
  CorNode**    fragV   = (CorNode**)    corAlloc(&corRest.kalloc, sizeof(CorNode*) * total);
  const char** idV     = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * total);
  int          fragN   = 0;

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
    // In MERGE mode, as PATCH /entities/{id} is - each entity of a Batch Merge
    // IS a Merge Entity. Not in merge mode, an Attribute object without a type
    // was wrapped as a new Property whose VALUE is that object:
    //   "P1": { "datasetId": "urn:ds:1", "x": "urn:ngsi-ld:null" }
    // - delete sub-Attribute x of instance urn:ds:1 - was stored as the value of
    // P1's DEFAULT instance, with a 204.
    //
    // Never simplified: unlike Merge Entity (§ 10.2.9.3), Batch Entity Merge has
    // no format parameter (§ 10.3.5.3 - the Entity array is all its input), so
    // a bare value is a concise Property here, as § 5.3.2.3 has it.
    //
    if (ldNormalizeInput(inP, &corRest.kalloc, true, false) == false ||
        ldCheckEntity(inP, LdOpBatchMerge, NULL, &corRest.kalloc) == false)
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

    fragV[fragN] = inP;
    idV[fragN]   = idP->value.s;
    fragN++;
  }

  if (fragN == 0)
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
  // Pass 2 — distops chop per fragment in array order. Build the flat
  // localFragsArr of fragments whose non-keyword attrs survived the
  // chop and therefore need a local merge.
  //
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  LdSubCache* subCacheP = (LdSubCache*) tenantP->subCacheP;

  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  if (dispatch && ldDistOpLoopDetected(ownAlias))
    dispatch = false;

  CsrAccum* csrAccums    = NULL;
  int       csrAccumsN   = 0;
  int       csrAccumsCap = 0;

  CorNode*     localFragsArr = corTreeArray(corRest.kallocP, NULL);
  const char** localIdV      = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * fragN);
  int          localN        = 0;

  // anySuccessV: per unique id flag — true if any local or distop succeeded for that id.
  // Unique ids live in uniqueIdV; uniqueIdN is the count.
  const char** uniqueIdV  = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * fragN);
  bool*        anySuccessV = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * fragN);
  int          uniqueIdN  = 0;
  IdIndex      idIndex;                               // from an id to its index in uniqueIdV

  idIndexInit(&idIndex, fragN);

  for (int i = 0; i < fragN; i++)
  {
    CorNode*    fragP = fragV[i];
    const char* id    = idV[i];

    // Record unique id if new
    if (idIndexAdd(&idIndex, id, uniqueIdN) == uniqueIdN)
    {
      uniqueIdV[uniqueIdN]   = id;
      anySuccessV[uniqueIdN] = false;
      uniqueIdN++;
    }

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

      // Exclusive: detach as we accumulate — each excl CSR owns its
      // attrs uniquely. Redirect: clone (multiple redirect CSRs may
      // cover the same entity, all must receive a copy), then
      // purgeRedirAttrsFromFragment chops the redirect-claimed
      // attrs once. Inclusive: clone — local merge keeps them.
      chopForMode(tenantP, id, typeArr, scopeV, fragP,
                  LdRegModeExclusive, /*detach=*/true,
                  &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
      chopForMode(tenantP, id, typeArr, scopeV, fragP,
                  LdRegModeRedirect,  /*detach=*/false,
                  &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
      purgeRedirAttrsFromFragment(tenantP, id, typeArr, scopeV, fragP, ownAlias);
      chopForMode(tenantP, id, typeArr, scopeV, fragP,
                  LdRegModeInclusive, /*detach=*/false,
                  &csrAccums, &csrAccumsN, &csrAccumsCap, ownAlias);
    }

    if (!hasAnyNonKeywordAttr(fragP))
      continue;

    ldApiEntityToDbModel(fragP, &corRest.kalloc, 0);

    corTreeChildAdd(localFragsArr, fragP);
    localIdV[localN++] = id;
  }

  //
  // Pass 3 — concurrent distops forward per CSR via ldDistOpSendMulti: one Batch Entity Merge to a CSR that supports
  // it; to one that supports only Merge Entity, a Merge Entity per Entity (§ 10.3.5.4 "Otherwise, if the Merge Entity
  // operation (clause 10.2.27) is supported by CSR"), all in the same fan-out.
  //
  {
    int itemMax = csrAccumsN;
    for (int ai = 0; ai < csrAccumsN; ai++)
      itemMax += csrAccums[ai].count;

    LdDistOpBatchItem*   bItems   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchItem));
    memset(bItems, 0, itemMax * sizeof(LdDistOpBatchItem));
    LdDistOpBatchResult* bResults = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchResult));
    int                  bIdx[itemMax + 1];      // +1: a VLA of 0 elements is undefined (no CSR to forward to)
    int                  bEntity[itemMax + 1];   // a Merge Entity's: the index of its Entity in the CSR's idV; a batch's: -1
    int                  bCount   = 0;
    memset(bResults, 0, itemMax * sizeof(LdDistOpBatchResult));

    const char* batchPath = "/ngsi-ld/v1/entityOperations/merge";
    int         batchPathLen = strlen(batchPath);

    for (int ai = 0; ai < csrAccumsN; ai++)
    {
      CsrAccum*       a   = &csrAccums[ai];
      LdRegCacheItem* csr = a->csr;

      if (a->count == 0) continue;

      if ((ldRegOpSupported(csr, LdOpBatchMerge) == false) && (ldRegOpSupported(csr, LdOpMergeEntity) == true))
      {
        int pathLen = sizeof("/ngsi-ld/v1/entities/") - 1;
        int baseLen = strlen(csr->endpoint);

        IdIndex sentIndex;

        idIndexInit(&sentIndex, a->count);
        for (int i = 0; i < a->count; i++)
        {
          if (idIndexAdd(&sentIndex, a->idV[i], i) != i)  // its Entity has its request already (distWriteBatchEntityBody)
            continue;

          int   idLen = strlen(a->idV[i]);
          char* url   = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + 1);
          char* body  = distWriteBatchEntityBody(csr, a->fragV, a->idV, a->count, i, DistWriteJoinMerge);

          memcpy(url, csr->endpoint, baseLen);
          memcpy(url + baseLen, "/ngsi-ld/v1/entities/", pathLen);
          memcpy(url + baseLen + pathLen, a->idV[i], idLen + 1);

          bItems[bCount].csr     = csr;
          bItems[bCount].url     = url;
          bItems[bCount].body    = body;
          bItems[bCount].bodyLen = strlen(body);
          bItems[bCount].hasVerb = true;
          bItems[bCount].verb    = CorVerbPatch;
          bIdx[bCount]           = ai;
          bEntity[bCount]        = i;
          bCount++;
        }
        continue;
      }

      if (!ldRegOpSupported(csr, LdOpBatchMerge))
      {
        if (a->mode == LdRegModeExclusive || a->mode == LdRegModeRedirect)
        {
          const char* detail = (a->mode == LdRegModeExclusive)
                               ? "exclusive registration does not support mergeBatch nor mergeEntity"
                               : "redirect registration does not support mergeBatch nor mergeEntity";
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
          distWriteBatchEntityResult(bResults[bi].statusCode, respTreeP, bResults[bi].errorDetail, bItems[bi].csr->regId, errorsP,
                                     a->idV[bEntity[bi]], "Attributes not merged", &groupOk[bEntity[bi]]);
        else
          applyRemoteBatchResult(bResults[bi].statusCode, respTreeP, bItems[bi].csr->regId,
                                 errorsP, groupOk, a->idV, a->count);

        for (int k = 0; k < a->count; k++)
        {
          if (!groupOk[k]) continue;

          int ui = idIndexLookup(&idIndex, a->idV[k]);
          if (ui != -1)
            anySuccessV[ui] = true;
        }
      }
    }
  }

  //
  // Pass 4 — bulk DB merge. The plugin loops per fragment in array order,
  // applying each surgical merge. Returns per-fragment result + report +
  // post-merge snapshot.
  //
  if (localN > 0)
  {
    if (db.entityBulkRetrieve == NULL || db.entityBulkChangesApply == NULL)
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Batch Entity Merge not supported by this DB plugin");
      return true;
    }

    int*            resultsV    = (int*)            corAlloc(&corRest.kalloc, sizeof(int)            * localN);
    LdMergeReport*  reportsV    = (LdMergeReport*)  corAlloc(&corRest.kalloc, sizeof(LdMergeReport)  * localN);
    CorNode**       snapshotsV  = (CorNode**)       corAlloc(&corRest.kalloc, sizeof(CorNode*)       * localN);
    CorNode**       targetsV    = (CorNode**)       corAlloc(&corRest.kalloc, sizeof(CorNode*)       * localN);
    bool            requestsFirst    = (channelOutCount() > 0);
#if COR_FEATURE_CHANNEL_CHECKS
    requestsFirst = requestsFirst || channelChecksActive();   // the payload check goes first too - and reports the same way
#endif
    BridgeSyncDone** doneV      = (requestsFirst == true) ? (BridgeSyncDone**) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone*) * localN) : NULL;  // nothing without a bridge

    for (int k = 0; k < localN; k++)
    {
      reportsV[k].changes = NULL;
      snapshotsV[k]       = NULL;
      targetsV[k]         = NULL;

      if (doneV != NULL)
        doneV[k] = NULL;
      resultsV[k]         = DB_NOT_FOUND;
    }

    //
    // Phase 1 — fetch every current doc (one $in for mongoc). Then merge each
    // fragment into its fetched target HERE in the broker, in array order so
    // same-id fragments accumulate. Phase 2/3 — persist the change-sets.
    // The merge engine lives in the broker; the driver only fetches and writes.
    //
    // DB_ERR: the store could not say - an entity it left NULL is no "not found" but a 500 of its own
    int retrieveR = db.entityBulkRetrieve(tenantP, localFragsArr, targetsV);

    //
    // Requests to the DDS side go FIRST - per fragment, now that its Entity is
    // known to exist (a merge into a missing one is a 404, and no goal must go
    // out for it), before the merge and the bulk write, and never failing the
    // batch: one that cannot be sent, or a goal that is refused, is left out of
    // the fragment and becomes this Entity's error. A fragment left with
    // nothing is not merged.
    //
    // In two passes: every fragment's requests are SENT, and only then is
    // every goal waited for, against one deadline - a goal's answer never
    // waits for the next goal to be sent.
    //
    if (requestsFirst == true)
    {
      int fk = 0;

      for (CorNode* fragP = localFragsArr->value.head; fragP != NULL; fragP = fragP->next, fk++)
      {
        if (targetsV[fk] == NULL)
          continue;

        doneV[fk] = (BridgeSyncDone*) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone));
        memset(doneV[fk], 0, sizeof(BridgeSyncDone));

        AttrsNotWritten* notWrittenP = (AttrsNotWritten*) corAlloc(&corRest.kalloc, sizeof(AttrsNotWritten));
        memset(notWrittenP, 0, sizeof(AttrsNotWritten));

#if COR_FEATURE_CHANNEL_CHECKS
        channelChecksBeforeWrite(tenantP, fragmentId(fragP, localIdV[fk]), fragP, BRIDGE_REQ_PER_ENTITY | BRIDGE_REQ_SEND_ONLY | BRIDGE_REQ_MERGE, notWrittenP);
#endif
        bridgeRequestsBeforeWrite(tenantP, fragmentId(fragP, localIdV[fk]), fragP, BRIDGE_REQ_PER_ENTITY | BRIDGE_REQ_SEND_ONLY | BRIDGE_REQ_MERGE, doneV[fk], notWrittenP);
      }

      int64_t dueMs = bridgeRequestsDeadline();

      fk = 0;
      for (CorNode* fragP = localFragsArr->value.head; fragP != NULL; fragP = fragP->next, fk++)
      {
        if (doneV[fk] == NULL)
          continue;

        const char* fragId = fragmentId(fragP, localIdV[fk]);

        bridgeRequestsAwait(fragP, doneV[fk], dueMs);

        for (int ix = 0; ix < doneV[fk]->notWrittenP->n; ix++)
        {
          addBatchError(errorsP, fragId, doneV[fk]->notWrittenP->statusV[ix],
                        doneV[fk]->notWrittenP->typeV[ix],
                        doneV[fk]->notWrittenP->titleV[ix],
                        doneV[fk]->notWrittenP->reasonV[ix], NULL);
        }

        if ((doneV[fk]->notWrittenP->n > 0) && (hasAttribute(fragP) == false))
          resultsV[fk] = DB_BAD_INPUT;   // reported above - the merge skips it, the bulk write and the switch too
      }
    }

    int fi = 0;
    for (CorNode* fragP = localFragsArr->value.head; fragP != NULL; fragP = fragP->next, fi++)
    {
      if (targetsV[fi] == NULL)
      {
        resultsV[fi] = (retrieveR == DB_OK) ? DB_NOT_FOUND : DB_ERR;
        continue;
      }

      if (resultsV[fi] == DB_BAD_INPUT)
        continue;                                     // the DDS step left nothing to merge - reported

      // Batch Merge = true RFC 7396 deep-merge (§ 5.6.10 → § 10.2.9). Like the
      // single Merge Entity it may NOT change an attribute's type (§ 10.3.5
      // delegates to the Merge Entity behaviour). ldEntityMerge rejects such a
      // fragment — and any other mid-merge problem — by returning false and
      // setting the error. Capture it per-fragment NOW (the next fragment
      // overwrites the shared problemDetail buffer), then skip persisting this
      // one: no extra DB access, the single bulk write already skips non-DB_OK
      // slots.
      if (ldEntityMerge(targetsV[fi], fragP, &reportsV[fi], corRest.requestStartTime, corRest.kallocP) == false)
      {
        CorNode*    fidP = corTreeLookup(fragP, "id");
        const char* fid  = (fidP != NULL && fidP->type == CorString) ? fidP->value.s : "";
        int         st   = (corRest.out.httpStatusCode >= 400) ? corRest.out.httpStatusCode : 400;
        addBatchError(errorsP, fid, st, corRest.out.problemType, corRest.out.problemTitle,
                      corAllocStrdup(&corRest.kalloc, corRest.out.problemDetail), NULL);
        resultsV[fi] = DB_BAD_INPUT;   // != DB_OK → bulk write skips; switch skips (already reported)
        continue;
      }
      //
      // The notifications and the TRoE events of the fragments go out after the
      // bulk write, and the fragments of one Entity share its target - a later
      // one merges into it in place. A fragment with another one of its Entity
      // after it keeps a copy of its state, or each of them reports the last
      // fragment's values (§ 10.3.5.3: in chronological order, each one its
      // own). Only a batch that names an Entity twice looks.
      //
      snapshotsV[fi] = targetsV[fi];
      resultsV[fi]   = DB_OK;

      if (uniqueIdN < fragN)
      {
        for (int later = fi + 1; later < localN; later++)
        {
          if (targetsV[later] == targetsV[fi])
          {
            snapshotsV[fi] = corTreeClone(corRest.kallocP, targetsV[fi]);
            break;
          }
        }
      }
    }


    //
    // The store records the history from its own writes, and an Entity comes more than once: it is given
    // each fragment's own state (snapshotsV), in order - with the shared target alone, every fragment of
    // the Entity is the last one in the history (§ 10.3.5.3: each fragment its own)
    //
    CorNode** writeV = targetsV;

    if ((uniqueIdN < fragN) && (troeFromWrites() == true))
    {
      writeV = (CorNode**) corAlloc(&corRest.kalloc, sizeof(CorNode*) * localN);

      for (int k = 0; k < localN; k++)
        writeV[k] = (snapshotsV[k] != NULL) ? snapshotsV[k] : targetsV[k];
    }

    db.entityBulkChangesApply(tenantP, localFragsArr, writeV, reportsV, resultsV);

    for (int k = 0; (doneV != NULL) && (k < localN); k++)
    {
      if (doneV[k] != NULL)
        bridgeRequestsWritten(doneV[k]);            // late replies and goals: released after the notifications
    }

    //
    // Pass 5 — per-fragment notify + per-unique-id success tracking.
    //
    for (int k = 0; k < localN; k++)
    {
      const char* eid = localIdV[k];

      switch (resultsV[k])
      {
        case DB_OK:
        {
          // Mark success on the unique-id slot
          anySuccessV[idIndexLookup(&idIndex, eid)] = true;

          if (subCacheP != NULL && snapshotsV[k] != NULL)
            ldNotifyDefer(subCacheP, snapshotsV[k],
                          LdNotifyEntityUpdate, &reportsV[k]);

          // TRoE: per-fragment attr events for the entities the bulk
          // actually persisted.
          if (snapshotsV[k] != NULL)
          {
            CorNode* tn = corTreeLookup(snapshotsV[k], "type");
            const char* etype = (tn != NULL && tn->type == CorString) ? tn->value.s : NULL;
            troeDeferAttrEventsFromMerge(tenantP, eid, etype, snapshotsV[k], &reportsV[k],
                                         corRest.requestStartTime);
          }
          break;
        }
        case DB_NOT_FOUND:
          addBatchError(errorsP, eid, 404,
                        LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                        "entity does not exist", NULL);
          break;
        case DB_BAD_INPUT:
          // The fragment was rejected by ldEntityMerge (e.g. an attribute
          // type change) and already reported with its precise per-fragment
          // detail in the merge loop above — nothing more to do here.
          break;
        case DB_GEO_TYPE_CONFLICT:
          addBatchError(errorsP, eid, 409,
                        LD_ERROR_CONFLICT, "Attribute Type Conflict",
                        "an Attribute name is already in use with a conflicting Attribute type in this tenant "
                        "(a GeoProperty and another type cannot share one Attribute name here)", NULL);
          break;
        case DB_INVALID_GEOMETRY:
          addBatchError(errorsP, eid, 400,
                        LD_ERROR_BAD_REQUEST_DATA, "Invalid GeoProperty",
                        "GeoProperty rejected by storage geometry validator (likely self-intersecting or degenerate polygon)", NULL);
          break;
        default:
          addBatchError(errorsP, eid, 500,
                        LD_ERROR_INTERNAL_ERROR, "Internal Error",
                        "database error during batch merge", NULL);
          break;
      }
    }
  }

  //
  // Pass 6 — response assembly. Dedup success[] by unique id.
  //
  int successCount = 0;
  for (int ui = 0; ui < uniqueIdN; ui++)
  {
    if (!anySuccessV[ui]) continue;
    corTreeChildAdd(successP, corTreeString(corRest.kallocP, NULL, (char*) uniqueIdV[ui]));
    successCount++;
  }

  //
  // "Not found" only where nobody has the entity: not beside a success, once for an entity found nowhere
  //
  distWriteBatchNotFoundPrune(errorsP, successP);

  int errorCount = 0;
  for (CorNode* p = errorsP->value.head; p != NULL; p = p->next) errorCount++;

  // § 10.3.5 — batch ops return 204 when there are no errors. The
  // successCount==0 && errorCount==0 case (e.g. an "empty" merge fragment
  // that touches nothing) is also a success: nothing failed.
  if (errorCount == 0)
  {
    corRest.out.httpStatusCode = 204;
    return true;
  }

  // Partial-success → 207 with the BatchOperationResult body. All-failed-
  // with-one-cause → that cause's plain status + a plain Problem Details
  // body (cloned from the first error entry); easier on clients than 207
  // wrapping a uniform error in a multi-status envelope.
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
