//
// FILE            postEntityBatchCreate.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entityOperations/create — Batch Entity Creation (§ 10.3.2).
//
// Flow (§ 10.3.2.4):
//
//   Pass 1 — validation + normalisation + § 10.3.2.4 first-wins dedup.
//            Produces `eligibleP`, a CorArray of API-form entities that
//            passed per-entity validation. `eligIdV[i]` holds the id of
//            eligibleP's i-th child.
//
//   Pass 2 — distops forwarding. For each mode (exclusive, redirect,
//            inclusive) we group matching entities by CSR and forward
//            all of them in a single POST /entityOperations/create per
//            CSR — one HTTP round-trip per CSR regardless of batch size.
//            For exclusive/redirect the claimed attrs are chopped off
//            the local entity (the broker must not hold them);
//            inclusive leaves the local entity intact.
//
//   Pass 3 — bulk local create on whatever remains in eligibleP. Uses
//            db.entityBulkCreate → one insert_many for mongoc.
//
//   Pass 4 — response assembly. A BatchOperationResult (§ 5.2.6.8.1):
//            201 Created all-OK, 207 Multi-Status partial, 409 Conflict
//            none-succeeded.
//

#include <stddef.h>                                  // NULL
#include <string.h>                                  // strncpy, strlen, strcpy
#include <stdlib.h>                                  // free
#include <stdio.h>                                   // snprintf

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/CorRestVerb.h"                       // CorVerbPost

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/corJsonParse.h"                    // corJsonParse
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize

#include "corJsonld/corLdInit.h"                     // CORLD_CORE_CONTEXT_URL
#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl
#include "corJsonld/corLdCompactTree.h"                // corLdCompactTreeWith
#include "corTree/corTreeBuilder.h"                    // corTreeChildRemove — already transitively pulled by the earlier include

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdOp.h"                           // LdOpCreateEntity, LdOpBatchCreate
#include "corNgsild/LdNormalizeInput.h"               // ldNormalizeInput
#include "corNgsild/ldCheckEntity.h"                  // ldCheckEntity
#include "corNgsild/ldApiEntityToDbModel.h"           // ldApiEntityToDbModel
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/LdProblem.h"                      // LD_ERROR_ALREADY_EXISTS, LD_ERROR_CONFLICT

#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityCreate
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer
#include "bridge/channelCache.h"                      // channelOutCount
#include "bridge/bridgeServiceSync.h"             // bridgeRequestsBeforeWrite, bridgeRequestsWritten, BridgeSyncDone
#include "serviceRoutines/AttrsNotWritten.h"          // AttrsNotWritten
#if COR_FEATURE_CHANNEL_CHECKS
#include "bridge/channelCheck.h"                     // channelChecksBeforeWrite, channelChecksActive
#endif

#include "troe/TroeDriver.h"                         // TroeEvent, TroeOpEntityCreated
#include "troe/troeDispatch.h"                       // troeDeferEntityEvent
#include "corNgsild/LdSubCache.h"                     // LdSubCache

#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode, LdRegInfo
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieveScoped, ldRegOpSupported
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldDistOp.h"                       // ldDistOp*
#include "corNgsild/ldEntityFragment.h"               // ldEntityFragmentForInfo
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "db/DbDriver.h"                             // db, DB_OK, DB_ALREADY_EXISTS, DB_ERR
#include "db/Tenant.h"                               // Tenant
#include "serviceRoutines/distWriteRespond.h"         // distWriteEntityRender, distWriteBatchEntityResult

#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityBatchAllowed
#endif
#include "serviceRoutines/idIndex.h"                  // IdIndex, idIndexInit, idIndexAdd, idIndexLookup
#include "serviceRoutines/postEntityBatchCreate.h"   // Own interface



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



// -----------------------------------------------------------------------------
//
// entityAtIndex - O(i) walk of eligibleP to return its i-th child.
//
// Used by the distops dispatcher when it needs to re-locate an entity
// after recording (group, idx) during the per-entity match pass. A
// linear scan is fine for moderate batches; large ones can be pre-
// indexed if the profiles show it.
//
static CorNode* entityAtIndex(CorNode* eligibleP, int idx)
{
  int i = 0;
  for (CorNode* e = eligibleP->value.head; e != NULL; e = e->next, i++)
    if (i == idx) return e;
  return NULL;
}



// -----------------------------------------------------------------------------
//
// typeVecOf - build a temporary char*[] for an entity's "type" field.
//
static char** typeVecOf(CorNode* entityP, char* slot[2])
{
  slot[0] = NULL;
  slot[1] = NULL;
  CorNode* tP = corTreeLookup(entityP, "type");
  if (tP == NULL || tP->type != CorString) return NULL;
  slot[0] = tP->value.s;
  return slot;
}



// -----------------------------------------------------------------------------
//
// renderBatchBody - serialise the CorArray of fragments for forwarding.
//
// Two modes per § 9.5.2 + TS 104-176 § 6.5.4:
//
//   - CSR has no "jsonldContext" in contextSourceInfo:
//       Each fragment gets a per-element @context (core context URL).
//       The request goes out as application/ld+json (per TS 104-176 § 6.2.4's
//       per-element ld+json rule — see spec-doubts #15).
//
//   - CSR has "jsonldContext":
//       Broker MUST (§ 9.5.2) compact the body against that context
//       AND strip every @context from the body, AND set Content-Type
//       to application/json. The Link header emitted by buildHeaders
//       then carries the context URL. This function handles the body
//       side (compact + strip); the headers are set elsewhere.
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
// applyRemoteBatchResult - map a remote broker's BatchOperationResult
// onto per-entity outcomes.
//
//   201 Created (no body)         → every forwarded id succeeded
//   207 Multi-Status with body    → parse success[] + errors[]
//   transport / other failure     → one Bad-Gateway error per forwarded id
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
// dispatchOneMode - group matching entities by CSR for one mode and
// forward each group in a single batch POST /entityOperations/create.
//
typedef struct Group
{
  LdRegCacheItem* csr;
  int*            idxV;     // entity indices into eligibleP's child order
  LdRegInfo**     riV;      // matching RegistrationInfo per entry
  int             count;
  int             capacity;
} Group;

static void dispatchOneMode(Tenant*       tenantP,
                             LdRegMode    mode,
                             bool         detach,
                             bool         conflictOnNoOp,
                             CorNode*     eligibleP,
                             const char** idV,
                             int          N,
                             bool*        anySuccessV,
                             CorNode*     errorsP,
                             const char*  ownAlias)
{
  Group* groups = NULL;
  int    gN     = 0;
  int    gCap   = 0;

  int idx = 0;
  for (CorNode* ent = eligibleP->value.head; ent != NULL; ent = ent->next, idx++)
  {
    CorNode* idP = corTreeLookup(ent, "id");
    if (idP == NULL || idP->type != CorString) continue;

    char*   slot[2];
    char**  typeArr = typeVecOf(ent, slot);

    CorNode* scopeP      = corTreeLookup(ent, "scope");
    char*   scopeBuf[2]  = { NULL, NULL };
    char**  scopeV       = NULL;
    if (scopeP != NULL && scopeP->type == CorString)
    {
      scopeBuf[0] = scopeP->value.s;
      scopeV      = scopeBuf;
    }

    LdRegCacheItem** matchV = NULL;
    int matchN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                   idP->value.s, typeArr, scopeV,
                                                   mode, &matchV);
    for (int m = 0; m < matchN; m++)
    {
      LdRegCacheItem* csr = matchV[m];
      if (csr->endpoint == NULL) continue;
      if (ldDistOpCsrWouldLoop(csr, ownAlias)) continue;

      LdRegInfo* selectedRi = NULL;
      for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
      {
        if (ldRegInfoCoversEntity(riP, idP->value.s, typeArr))
        {
          selectedRi = riP;
          break;
        }
      }
      if (selectedRi == NULL) continue;

      Group* g = NULL;
      for (int k = 0; k < gN; k++)
        if (groups[k].csr == csr) { g = &groups[k]; break; }

      if (g == NULL)
      {
        if (gN >= gCap)
        {
          int newCap = gCap == 0 ? 4 : gCap * 2;
          Group* newGroups = (Group*) corAlloc(&corRest.kalloc, sizeof(Group) * newCap);
          for (int c = 0; c < gN; c++) newGroups[c] = groups[c];
          groups = newGroups;
          gCap   = newCap;
        }
        groups[gN].csr      = csr;
        groups[gN].idxV     = NULL;
        groups[gN].riV      = NULL;
        groups[gN].count    = 0;
        groups[gN].capacity = 0;
        g = &groups[gN];
        gN++;
      }

      if (g->count >= g->capacity)
      {
        int newCap = g->capacity == 0 ? 4 : g->capacity * 2;
        int*        newIdx = (int*)        corAlloc(&corRest.kalloc, sizeof(int)       * newCap);
        LdRegInfo** newRi  = (LdRegInfo**) corAlloc(&corRest.kalloc, sizeof(LdRegInfo*) * newCap);
        for (int c = 0; c < g->count; c++)
        {
          newIdx[c] = g->idxV[c];
          newRi[c]  = g->riV[c];
        }
        g->idxV     = newIdx;
        g->riV      = newRi;
        g->capacity = newCap;
      }
      g->idxV[g->count] = idx;
      g->riV[g->count]  = selectedRi;
      g->count++;
    }

    ldRegCacheMatchRelease(matchV, matchN);
  }

  //
  // Phase 1: build per-CSR batch bodies (skip unsupported-op groups, emit
  // Conflict errors when relevant). Phase 2: ldDistOpSendMulti across all
  // supported groups in parallel. Phase 3: apply each per-CSR result.
  //
  // A CSR without Batch Entity Creation but with Create Entity gets a Create Entity per Entity (§ 10.3.2.4
  // "Otherwise, if the Create Entity operation (clause 10.2.2) is supported by CSR"), in the same fan-out - one item each
  //
  int itemMax = gN;
  for (int gi = 0; gi < gN; gi++)
    itemMax += groups[gi].count;

  LdDistOpBatchItem*   bItems   = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchItem));
  memset(bItems, 0, itemMax * sizeof(LdDistOpBatchItem));
  LdDistOpBatchResult* bResults = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, itemMax * sizeof(LdDistOpBatchResult));
  const char***        bFwdIdV  = (const char***)        corAlloc(&corRest.kalloc, itemMax * sizeof(const char**));
  int**                bFwdOrig = (int**)                corAlloc(&corRest.kalloc, itemMax * sizeof(int*));
  int*                 bFwdN    = (int*)                 corAlloc(&corRest.kalloc, itemMax * sizeof(int));
  bool*                bSingle  = (bool*)                corAlloc(&corRest.kalloc, itemMax * sizeof(bool));   // a Create Entity, not a batch
  int                  bItemCount = 0;
  memset(bResults, 0, itemMax * sizeof(LdDistOpBatchResult));

  const char* batchPath = "/ngsi-ld/v1/entityOperations/create";
  int         batchPathLen = strlen(batchPath);

  for (int gi = 0; gi < gN; gi++)
  {
    Group* g = &groups[gi];
    LdRegCacheItem* csr = g->csr;

    if ((ldRegOpSupported(csr, corRest.serviceP->ldOp) == false) && (ldRegOpSupported(csr, LdOpCreateEntity) == true))
    {
      int pathLen = sizeof("/ngsi-ld/v1/entities") - 1;
      int baseLen = strlen(csr->endpoint);

      for (int e = 0; e < g->count; e++)
      {
        int      i   = g->idxV[e];
        CorNode* ent = entityAtIndex(eligibleP, i);
        if (ent == NULL) continue;

        CorNode* fragP = ldEntityFragmentForInfo(ent, g->riV[e], corRest.kallocP, detach);
        if (fragP == NULL) continue;

        char*        url   = (char*)         corAlloc(&corRest.kalloc, baseLen + pathLen + 1);
        const char** fwdId = (const char**)  corAlloc(&corRest.kalloc, sizeof(char*));
        int*         fwdIx = (int*)          corAlloc(&corRest.kalloc, sizeof(int));
        char*        body  = distWriteEntityRender(csr, fragP);

        memcpy(url, csr->endpoint, baseLen);
        memcpy(url + baseLen, "/ngsi-ld/v1/entities", pathLen + 1);
        fwdId[0] = idV[i];
        fwdIx[0] = i;

        bItems[bItemCount].csr     = csr;
        bItems[bItemCount].url     = url;
        bItems[bItemCount].body    = body;
        bItems[bItemCount].bodyLen = strlen(body);
        bFwdIdV[bItemCount]        = fwdId;
        bFwdOrig[bItemCount]       = fwdIx;
        bFwdN[bItemCount]          = 1;
        bSingle[bItemCount]        = true;
        bItemCount++;
      }
      continue;
    }

    if (!ldRegOpSupported(csr, corRest.serviceP->ldOp))
    {
      if (conflictOnNoOp)
      {
        for (int e = 0; e < g->count; e++)
        {
          int i = g->idxV[e];
          CorNode* ent = entityAtIndex(eligibleP, i);
          if (ent != NULL && detach)
            ldEntityFragmentForInfo(ent, g->riV[e], corRest.kallocP, true);

          char detail[256];
          snprintf(detail, sizeof(detail),
                   "%s registration does not support createBatch nor createEntity",
                   mode == LdRegModeExclusive ? "exclusive" :
                   mode == LdRegModeRedirect  ? "redirect"  : "inclusive");
          addBatchError(errorsP, idV[i], 409,
                        LD_ERROR_CONFLICT, "Operation not supported by the registration", detail, csr->regId);
        }
      }
      continue;
    }

    CorNode*     batchArr      = corTreeArray(corRest.kallocP, NULL);
    const char** forwardedIdV  = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * g->count);
    int*         forwardedOrigIdx = (int*)      corAlloc(&corRest.kalloc, sizeof(int)  * g->count);
    int          forwardedN    = 0;

    for (int e = 0; e < g->count; e++)
    {
      int i = g->idxV[e];
      CorNode* ent = entityAtIndex(eligibleP, i);
      if (ent == NULL) continue;

      CorNode* fragP = ldEntityFragmentForInfo(ent, g->riV[e], corRest.kallocP, detach);
      if (fragP == NULL) continue;

      corTreeChildAdd(batchArr, fragP);
      forwardedIdV[forwardedN]     = idV[i];
      forwardedOrigIdx[forwardedN] = i;
      forwardedN++;
    }

    if (forwardedN == 0) continue;

    int   baseLen = strlen(csr->endpoint);
    char* url     = (char*) corAlloc(&corRest.kalloc, baseLen + batchPathLen + 1);
    strcpy(url, csr->endpoint);
    strcpy(url + baseLen, batchPath);

    char* body    = renderBatchBody(csr, batchArr);
    int   bodyLen = strlen(body);

    bItems[bItemCount].csr     = csr;
    bItems[bItemCount].url     = url;
    bItems[bItemCount].body    = body;
    bItems[bItemCount].bodyLen = bodyLen;
    bFwdIdV[bItemCount]        = forwardedIdV;
    bFwdOrig[bItemCount]       = forwardedOrigIdx;
    bFwdN[bItemCount]          = forwardedN;
    bSingle[bItemCount]        = false;
    bItemCount++;
  }

  if (bItemCount > 0)
  {
    ldDistOpSendMulti(bItems, bItemCount, CorVerbPost, ownAlias, bResults);

    for (int i = 0; i < bItemCount; i++)
    {
      CorNode* respTreeP = bResults[i].responseTree;     // parsed at reception (HTTP), or as it came (cor://, no text)

      if (respTreeP != NULL)
        ldStripAtContext(respTreeP);

      bool* groupOk = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * bFwdN[i]);
      for (int k = 0; k < bFwdN[i]; k++) groupOk[k] = false;

      if (bSingle[i] == true)
        distWriteBatchEntityResult(bResults[i].statusCode, respTreeP, bResults[i].errorDetail, bItems[i].csr->regId, errorsP,
                                   bFwdIdV[i][0], "Attributes not created", &groupOk[0]);
      else
        applyRemoteBatchResult(bResults[i].statusCode, respTreeP, bItems[i].csr->regId, errorsP,
                               groupOk, bFwdIdV[i], bFwdN[i]);

      for (int k = 0; k < bFwdN[i]; k++)
        if (groupOk[k])
          anySuccessV[bFwdOrig[i][k]] = true;
    }
  }
}



// -----------------------------------------------------------------------------
//
// hasNonKeywordAttr - true if the entity still has at least one attr
// after distops chopping.
//
static bool hasNonKeywordAttr(CorNode* entityP)
{
  if (entityP == NULL || entityP->type != CorObject) return false;
  for (CorNode* c = entityP->value.head; c != NULL; c = c->next)
  {
    if (c->name == NULL)                     continue;
    if (c->name[0] == '@')                   continue;
    if (ldTermId(c) == CorTermId)    continue;
    if (ldTermId(c) == CorTermType)  continue;
    return true;
  }
  return false;
}



// -----------------------------------------------------------------------------
//
// postEntityBatchCreate -
//
bool postEntityBatchCreate(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  if (bodyP->type != CorArray)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Array",
            "Batch Entity Creation body must be a JSON array");
    return true;
  }

  int total = 0;
  for (CorNode* c = bodyP->value.head; c != NULL; c = c->next)
  {
    if (c->type == CorNull)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
              "Batch Entity Creation: null entry at position %d", total);
      return true;
    }
    total++;
  }

  // batchPreErrors (set by ldParseHook on per-element @context misses) is
  // not "empty body" — it carries entries to surface. Empty-array 400 only
  // applies when nothing arrived AND nothing was pre-rejected.
  bool hasPreErrors = (corNgsild.batchPreErrors != NULL &&
                       corNgsild.batchPreErrors->value.head != NULL);
  if (total == 0 && !hasPreErrors)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Empty Array",
            "Batch Entity Creation: input array is empty");
    return true;
  }

  CorNode* successP = corTreeArray(corRest.kallocP, "success");
  CorNode* errorsP = corTreeArray(corRest.kallocP, "errors");

  // Splice parse-time per-entity errors (e.g. ld+json element missing
  // @context) onto errorsP. errorsP is freshly empty here, so this is O(1).
  if (hasPreErrors)
  {
    errorsP->value.head = corNgsild.batchPreErrors->value.head;
    errorsP->value.tail        = corNgsild.batchPreErrors->value.tail;
    corNgsild.batchPreErrors    = NULL;
  }

  //
  // Pass 1 — validate, normalise, dedup.
  //
  CorNode*     eligibleP = corTreeArray(corRest.kallocP, NULL);
  const char** eligIdV   = (const char**) corAlloc(&corRest.kalloc, sizeof(char*) * total);
  bool*        hadAttrsV = (bool*)        corAlloc(&corRest.kalloc, sizeof(bool) * total);
  int          eligN     = 0;

  IdIndex idIndex;                                    // the ids so far: one that comes again is refused
  idIndexInit(&idIndex, total);

  CorNode* inP = bodyP->value.head;
  while (inP != NULL)
  {
    CorNode* nextP = inP->next;

    if (inP->type != CorObject)
    {
      addBatchError(errorsP, "", 400,
                    LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
                    "entity must be a JSON object", NULL);
      inP = nextP;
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

      inP = nextP;
      continue;
    }

    CorNode* idP = corTreeLookup(inP, "id");
    if (idP == NULL || idP->type != CorString)
    {
      addBatchError(errorsP, "", 400,
                    LD_ERROR_BAD_REQUEST_DATA, "Invalid Array Entry",
                    "entity id is missing or not a string", NULL);
      inP = nextP;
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
        inP = nextP;
        continue;
      }
    }

    const char* eid = idP->value.s;

#if COR_FEATURE_AUTH
    {
      const char* authDetail = NULL;

      if (authEntityBatchAllowed(eid, inP, false, &authDetail) == false)
      {
        addBatchError(errorsP, eid, 403, "about:blank", "Forbidden", authDetail, NULL);
        inP = nextP;
        continue;
      }
    }
#endif

    if (idIndexAdd(&idIndex, eid, eligN) != eligN)
    {
      addBatchError(errorsP, eid, 409,
                    LD_ERROR_ALREADY_EXISTS, "Already Exists",
                    "duplicate entity id within the same batch", NULL);
      inP = nextP;
      continue;
    }

    eligIdV[eligN]   = eid;
    hadAttrsV[eligN] = hasNonKeywordAttr(inP);
    eligN++;
    corTreeChildAdd(eligibleP, inP);

    inP = nextP;
  }

  if (eligN == 0)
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
  // Pass 2 — distops forwarding (§ 10.3.2.4). Group-by-CSR + one batch
  // forward per CSR.
  //
  bool* anySuccessV = (bool*) corAlloc(&corRest.kalloc, sizeof(bool) * eligN);
  for (int i = 0; i < eligN; i++) anySuccessV[i] = false;

  Tenant*     tenantP  = (Tenant*) corNgsild.tenantP;
  const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);

  bool dispatch = (corNgsild.local == false
                  
                   && tenantP->regCacheP != NULL);

  if (dispatch && ldDistOpLoopDetected(ownAlias))
    dispatch = false;

  if (dispatch)
  {
    // Exclusive: detach in-loop (each excl CSR uniquely owns its
    // attrs). Redirect: clone (multiple redirect CSRs may cover
    // the same entity, all must receive a copy), then iterate
    // matched redirect CSRs once more with detach=true so the
    // local create below only sees what's left. Inclusive: clone.
    dispatchOneMode(tenantP, LdRegModeExclusive, /*detach=*/true,  /*conflictOnNoOp=*/true,
                    eligibleP, eligIdV, eligN, anySuccessV, errorsP, ownAlias);
    dispatchOneMode(tenantP, LdRegModeRedirect,  /*detach=*/false, /*conflictOnNoOp=*/true,
                    eligibleP, eligIdV, eligN, anySuccessV, errorsP, ownAlias);

    // Post-redirect detach sweep: strip redirect-claimed attrs
    // from every entity in eligibleP.
    for (CorNode* ent = eligibleP->value.head; ent != NULL; ent = ent->next)
    {
      CorNode* idP = corTreeLookup(ent, "id");
      if (idP == NULL || idP->type != CorString) continue;
      char*   slot[2];
      char**  typeArr     = typeVecOf(ent, slot);
      CorNode* scopeP     = corTreeLookup(ent, "scope");
      char*   scopeBuf[2] = { NULL, NULL };
      char**  scopeV      = NULL;
      if (scopeP != NULL && scopeP->type == CorString)
      {
        scopeBuf[0] = scopeP->value.s;
        scopeV      = scopeBuf;
      }
      LdRegCacheItem** matchV = NULL;
      int matchN = ldRegCacheMatchForRetrieveScoped((LdRegCache*) tenantP->regCacheP,
                                                     idP->value.s, typeArr, scopeV,
                                                     LdRegModeRedirect, &matchV);
      for (int m = 0; m < matchN; m++)
      {
        LdRegCacheItem* csr = matchV[m];
        if (csr->endpoint == NULL)              continue;
        if (ldDistOpCsrWouldLoop(csr, ownAlias)) continue;
        for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
        {
          if (!ldRegInfoCoversEntity(riP, idP->value.s, typeArr)) continue;
          (void) ldEntityFragmentForInfo(ent, riP, corRest.kallocP, /*detach=*/true);
        }
      }
      ldRegCacheMatchRelease(matchV, matchN);
    }

    dispatchOneMode(tenantP, LdRegModeInclusive, /*detach=*/false, /*conflictOnNoOp=*/false,
                    eligibleP, eligIdV, eligN, anySuccessV, errorsP, ownAlias);
  }

  //
  // Pass 3 — bulk local create. Entities fully consumed by exclusive/
  // redirect chopping skip the local store.
  //
  CorNode* localArr = corTreeArray(corRest.kallocP, NULL);
  int*    localIdxV = (int*) corAlloc(&corRest.kalloc, sizeof(int) * eligN);
  int     localN    = 0;

  {
    //
    // An entity is eligible for local create unless distops consumed
    // every attribute — matching the single-POST path in
    // postEntities.c line 682: `inputHadAttrs && !hasNonKeywordAttr`.
    // An entity that arrived without attrs (pure {id,type} shell)
    // stays local-eligible so its shell is stored.
    //
    int i = 0;
    for (CorNode* ent = eligibleP->value.head; ent != NULL; ent = ent->next, i++)
    {
      bool distopsAteAll = hadAttrsV[i] && !hasNonKeywordAttr(ent);
      if (!distopsAteAll)
        localIdxV[localN++] = i;
    }

    // Second scan moves those entities into localArr. Use the index
    // vector to avoid mutating eligibleP mid-iteration.
    int cursor = 0;
    int pos    = 0;
    CorNode* ent = eligibleP->value.head;
    while (ent != NULL)
    {
      CorNode* nextEnt = ent->next;
      if (cursor < localN && localIdxV[cursor] == pos)
      {
        ldApiEntityToDbModel(ent, &corRest.kalloc, 0);
        corTreeChildAdd(localArr, ent);
        cursor++;
      }
      ent = nextEnt;
      pos++;
    }
  }

  if (localN > 0)
  {
    if (db.entityBulkCreate == NULL)
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database",
              "Batch Entity Creation not supported by this DB plugin");
      return true;
    }

    //
    // Requests to the DDS side go FIRST - per Entity, before the bulk create,
    // and never failing the batch: one that cannot be sent, or a goal that is
    // refused, is left out of the Entity and becomes its error. Every goal is
    // sent before any is waited for. Nothing is sent for an Entity
    // that already exists - its create is refused, and a goal must not go out for
    // it. Only when a bridge carries anything.
    //
    bool             requestsFirst = (channelOutCount() > 0);
#if COR_FEATURE_CHANNEL_CHECKS
    requestsFirst = requestsFirst || channelChecksActive();   // the payload check goes first too - and reports the same way
#endif
    BridgeSyncDone** doneV    = NULL;

    if (requestsFirst == true)                            // nothing at all without a bridge
    {
      doneV = (BridgeSyncDone**) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone*) * localN);
      memset(doneV, 0, sizeof(BridgeSyncDone*) * localN);

      CorNode* ddsEntP = localArr->value.head;

      for (int k = 0; k < localN; k++, ddsEntP = (ddsEntP != NULL) ? ddsEntP->next : NULL)
      {
        const char* eid     = eligIdV[localIdxV[k]];
        CorNode*    existsP = NULL;

        if ((ddsEntP == NULL) || ((db.entityRetrieve != NULL) && (db.entityRetrieve(tenantP, eid, &existsP) == DB_OK) && (existsP != NULL)))
          continue;

        doneV[k] = (BridgeSyncDone*) corAlloc(&corRest.kalloc, sizeof(BridgeSyncDone));
        memset(doneV[k], 0, sizeof(BridgeSyncDone));

        AttrsNotWritten* notWrittenP = (AttrsNotWritten*) corAlloc(&corRest.kalloc, sizeof(AttrsNotWritten));
        memset(notWrittenP, 0, sizeof(AttrsNotWritten));

#if COR_FEATURE_CHANNEL_CHECKS
        channelChecksBeforeWrite(tenantP, eid, ddsEntP, BRIDGE_REQ_PER_ENTITY | BRIDGE_REQ_SEND_ONLY, notWrittenP);
#endif
        bridgeRequestsBeforeWrite(tenantP, eid, ddsEntP, BRIDGE_REQ_PER_ENTITY | BRIDGE_REQ_SEND_ONLY, doneV[k], notWrittenP);
      }

      //
      // Every Entity's goals are out - now they are waited for, against ONE
      // deadline: a goal's answer never waits for the next goal to be sent.
      //
      int64_t dueMs = bridgeRequestsDeadline();

      ddsEntP = localArr->value.head;

      for (int k = 0; k < localN; k++, ddsEntP = (ddsEntP != NULL) ? ddsEntP->next : NULL)
      {
        if (doneV[k] == NULL)
          continue;

        const char* eid = eligIdV[localIdxV[k]];

        bridgeRequestsAwait(ddsEntP, doneV[k], dueMs);

        for (int ix = 0; ix < doneV[k]->notWrittenP->n; ix++)
        {
          int st = doneV[k]->notWrittenP->statusV[ix];

          addBatchError(errorsP, eid, st,
                        doneV[k]->notWrittenP->typeV[ix],
                        doneV[k]->notWrittenP->titleV[ix],
                        doneV[k]->notWrittenP->reasonV[ix], NULL);
        }
      }
    }

    int* resultsV = (int*) corAlloc(&corRest.kalloc, sizeof(int) * localN);
    db.entityBulkCreate(tenantP, localArr, resultsV);

    for (int k = 0; (doneV != NULL) && (k < localN); k++)
    {
      if (doneV[k] != NULL)
        bridgeRequestsWritten(doneV[k]);            // late replies and goals: released after the notifications
    }

    LdSubCache* subCacheP = (LdSubCache*) tenantP->subCacheP;

    CorNode* entP = localArr->value.head;
    for (int k = 0; k < localN; k++, entP = (entP != NULL) ? entP->next : NULL)
    {
      int origIdx = localIdxV[k];
      const char* eid = eligIdV[origIdx];
      switch (resultsV[k])
      {
        case DB_OK:
          anySuccessV[origIdx] = true;

          if (subCacheP != NULL && entP != NULL)
            ldNotifyDefer(subCacheP, entP, LdNotifyEntityCreate, NULL);

          // TRoE: defer one entity-level created event per successful entity.
          if (entP != NULL)
          {
            CorNode* tn = corTreeLookup(entP, "type");
            const char* etype = (tn != NULL && tn->type == CorString) ? tn->value.s : NULL;
            TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));
            memset(tevP, 0, sizeof(*tevP));
            tevP->op             = TroeOpEntityCreated;
            tevP->tenantP        = tenantP;
            tevP->entityId       = eid;
            tevP->entityType     = etype;
            tevP->modifiedAtNs   = corRest.requestStartTime;
            tevP->entitySnapshot = entP;
            troeDeferEntityEvent(tevP);
          }
          break;
        case DB_ALREADY_EXISTS:
          addBatchError(errorsP, eid, 409,
                        LD_ERROR_ALREADY_EXISTS, "Already Exists",
                        "entity already exists", NULL);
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
                        "database error during batch insert", NULL);
          break;
      }
    }
  }

  //
  // Pass 4 — response assembly.
  //
  for (int i = 0; i < eligN; i++)
  {
    if (anySuccessV[i])
      corTreeChildAdd(successP, corTreeString(corRest.kallocP, NULL, (char*) eligIdV[i]));
  }

  int successCount = 0;
  for (CorNode* p = successP->value.head; p != NULL; p = p->next) successCount++;

  int errorCount = 0;
  for (CorNode* p = errorsP->value.head; p != NULL; p = p->next) errorCount++;

  // TS 104-176 § 7.7.3.1 — Batch Entity Creation response shape:
  //   201 Created: body is String[] (URIs of successfully-created entities).
  //   207 Multi-Status: body is BatchOperationResult { success, errors }.
  //   All-failed: collapse to plain status when uniform (e.g. all-409 from
  //   AlreadyExists), otherwise 207 with the multi-status envelope.
  if (errorCount == 0)
  {
    ldNodeRename(successP, NULL);                    // unwrap into a top-level array
    corRest.out.responseTree   = successP;
    corRest.out.httpStatusCode = 201;
    corNgsild.rawResponse      = true;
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
    corNgsild.rawResponse      = true;
  }
  return true;
}
