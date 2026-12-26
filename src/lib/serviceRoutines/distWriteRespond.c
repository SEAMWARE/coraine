//
// FILE            distWriteRespond.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp
#include <stdio.h>                                    // snprintf

#include "corRest/CorRestState.h"                     // corRest
#include "corAlloc/corAlloc.h"                        // corAlloc

#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeChildAddOrReplace.h"         // corTreeChildAddOrReplace
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize
#include "corJsonld/corLdCompactTree.h"               // corLdCompactTreeWith

#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*
#include "corNgsild/ldWriteResult.h"                  // ldWriteResultNotUpdatedAdd
#include "corNgsild/ldDistOp.h"                       // ldDistOpForwardContext, ldDistOpForwardFailureReason

#include "serviceRoutines/distWriteRespond.h"         // Own interface



// -----------------------------------------------------------------------------
//
// attrUpdateResult - the UpdateResult: the attribute updated or not, a NotUpdatedDetails per failure
//
static CorNode* attrUpdateResult(const char* attrName, bool updated, CorNode* errorsArrayP)
{
  CorNode* updatedP    = corTreeArray(corRest.kallocP, "updated");
  CorNode* notUpdatedP = corTreeArray(corRest.kallocP, "notUpdated");

  if (updated == true)
    corTreeChildAdd(updatedP, corTreeString(corRest.kallocP, NULL, attrName));

  for (CorNode* errP = errorsArrayP->value.head; errP != NULL; errP = errP->next)
  {
    CorNode*    pdP     = corTreeLookup(errP, "error");
    CorNode*    detailP = (pdP != NULL) ? corTreeLookup(pdP, "detail") : NULL;
    CorNode*    titleP  = (pdP != NULL) ? corTreeLookup(pdP, "title")  : NULL;
    CorNode*    statusP = (pdP != NULL) ? corTreeLookup(pdP, "status") : NULL;
    CorNode*    regIdP  = corTreeLookup(errP, "registrationId");
    const char* reason  = "Forward failed";

    if ((detailP != NULL) && (detailP->type == CorString))     reason = detailP->value.s;
    else if ((titleP != NULL) && (titleP->type == CorString))  reason = titleP->value.s;

    ldWriteResultNotUpdatedAdd(notUpdatedP, attrName, reason,
                               ((regIdP != NULL) && (regIdP->type == CorString)) ? regIdP->value.s : NULL,
                               ((statusP != NULL) && (statusP->type == CorInt)) ? (int) statusP->value.i : 0);
  }

  CorNode* resultP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(resultP, updatedP);
  corTreeChildAdd(resultP, notUpdatedP);

  return resultP;
}



// -----------------------------------------------------------------------------
//
// distWriteSingleSourceError -
//
bool distWriteSingleSourceError(bool anySucceeded, CorNode* errorsArrayP, bool singleAuthoritative,
                                int forwardFailCount, bool forwardTimedOut)
{
  CorNode* errP = errorsArrayP->value.head;

  if ((anySucceeded == true) || (singleAuthoritative == false) || (errP == NULL) || (errP->next != NULL))
    return false;

  CorNode*    pdP     = corTreeLookup(errP, "error");
  CorNode*    detailP = (pdP != NULL) ? corTreeLookup(pdP, "detail") : NULL;
  const char* detail  = ((detailP != NULL) && (detailP->type == CorString)) ? detailP->value.s : "the Context Source failed";

  if (forwardFailCount != 1)   // not a failed forward: the registration does not support the operation
  {
    CorNode*    titleP = (pdP != NULL) ? corTreeLookup(pdP, "title") : NULL;
    const char* title  = ((titleP != NULL) && (titleP->type == CorString)) ? titleP->value.s : "Operation not supported by the registration";
    ldError(409, LD_ERROR_CONFLICT, title, "%s", detail);
  }
  else if (forwardTimedOut == true)
    ldError(504, LD_ERROR_INTERNAL_ERROR, "Gateway Timeout", "the Context Source did not answer in time: %s", detail);
  else
    ldError(502, LD_ERROR_INTERNAL_ERROR, "Bad Gateway", "%s", detail);

  return true;
}



// -----------------------------------------------------------------------------
//
// attrWriteRespond -
//
void attrWriteRespond(const char* attrName, bool anySucceeded, CorNode* errorsArrayP,
                      bool singleAuthoritative, int forwardFailCount, bool forwardTimedOut)
{
  if (distWriteSingleSourceError(anySucceeded, errorsArrayP, singleAuthoritative, forwardFailCount, forwardTimedOut) == true)
    return;

  corRest.out.responseTree   = attrUpdateResult(attrName, anySucceeded, errorsArrayP);
  corRest.out.httpStatusCode = 207;
}



// -----------------------------------------------------------------------------
//
// entityWriteRespond -
//
void entityWriteRespond(const char* entityId, bool anySucceeded, CorNode* errorsArrayP,
                        bool singleAuthoritative, int forwardFailCount, bool forwardTimedOut)
{
  if (distWriteSingleSourceError(anySucceeded, errorsArrayP, singleAuthoritative, forwardFailCount, forwardTimedOut) == true)
    return;

  CorNode* successArrayP = corTreeArray(corRest.kallocP, "success");
  if (anySucceeded == true)
    corTreeChildAdd(successArrayP, corTreeString(corRest.kallocP, NULL, entityId));

  CorNode* respBodyP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(respBodyP, successArrayP);
  corTreeChildAdd(respBodyP, errorsArrayP);

  corRest.out.responseTree   = respBodyP;
  corRest.out.httpStatusCode = 207;
}



// -----------------------------------------------------------------------------
//
// notFoundId - the entityId of a BatchEntityError whose error is a 404, NULL for any other
//
static const char* notFoundId(CorNode* batchErrorP)
{
  CorNode* idP     = corTreeLookup(batchErrorP, "entityId");
  CorNode* errP    = corTreeLookup(batchErrorP, "error");
  CorNode* statusP = ((errP != NULL) && (errP->type == CorObject)) ? corTreeLookup(errP, "status") : NULL;

  if ((idP == NULL) || (idP->type != CorString) || (statusP == NULL) || (statusP->type != CorInt) || (statusP->value.i != 404))
    return NULL;

  return idP->value.s;
}



// -----------------------------------------------------------------------------
//
// distWriteBatchNotFoundPrune -
//
void distWriteBatchNotFoundPrune(CorNode* errorsArrayP, CorNode* successArrayP)
{
  CorNode* prevP = NULL;
  CorNode* errP  = errorsArrayP->value.head;

  while (errP != NULL)
  {
    CorNode*    nextP = errP->next;
    const char* eid   = notFoundId(errP);
    bool        drop  = false;

    if (eid != NULL)
    {
      for (CorNode* sP = (successArrayP != NULL) ? successArrayP->value.head : NULL; (sP != NULL) && (drop == false); sP = sP->next)
        drop = (sP->type == CorString) && (strcmp(sP->value.s, eid) == 0);

      for (CorNode* kP = errorsArrayP->value.head; (kP != errP) && (drop == false); kP = kP->next)   // a 404 of it kept already
      {
        const char* keptId = notFoundId(kP);
        drop = (keptId != NULL) && (strcmp(keptId, eid) == 0);
      }
    }

    if (drop == true)
    {
      if (prevP == NULL)
        errorsArrayP->value.head = nextP;
      else
        prevP->next = nextP;

      if (errorsArrayP->value.tail == errP)
        errorsArrayP->value.tail = prevP;

      errP->next = NULL;
    }
    else
      prevP = errP;

    errP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// batchErrorAdd - a BatchEntityError (§ 5.2.6.8.2) to errors[]
//
static void batchErrorAdd(CorNode* errorsP, const char* entityId, int statusCode, const char* errType, const char* title,
                          const char* detail, const char* regId)
{
  CorNode* err = corTreeObject(corRest.kallocP, NULL);
  CorNode* pd  = corTreeObject(corRest.kallocP, "error");

  corTreeChildAdd(err, corTreeString(corRest.kallocP, "entityId", (char*) entityId));
  corTreeChildAdd(pd,  corTreeString (corRest.kallocP, "type",   (char*) errType));
  corTreeChildAdd(pd,  corTreeString (corRest.kallocP, "title",  (char*) title));
  corTreeChildAdd(pd,  corTreeInteger(corRest.kallocP, "status", statusCode));
  corTreeChildAdd(pd,  corTreeString (corRest.kallocP, "detail", (char*) detail));
  corTreeChildAdd(err, pd);

  if (regId != NULL)
    corTreeChildAdd(err, corTreeString(corRest.kallocP, "registrationId", (char*) regId));

  corTreeChildAdd(errorsP, err);
}



// -----------------------------------------------------------------------------
//
// distWriteTreeRender -
//
char* distWriteTreeRender(CorNode* treeP)
{
  int   bufSize = corJsonFastRenderSize(treeP) + 1;
  char* buf     = (char*) corAlloc(&corRest.kalloc, bufSize);

  corJsonFastRender(treeP, buf);
  return buf;
}



// -----------------------------------------------------------------------------
//
// distWriteBatchEntityJoin -
//
CorNode* distWriteBatchEntityJoin(LdRegCacheItem* csr, CorNode** fragV, const char** idV, int count, int first, DistWriteJoin join)
{
  CorLdContext* fwdCtx = ldDistOpForwardContext(csr);
  CorNode*      bodyP  = corTreeObject(corRest.kallocP, NULL);
  int           last   = first;                       // DistWriteJoinLastOnly: the Entity's last fragment, alone

  if (join == DistWriteJoinLastOnly)
  {
    for (int i = first + 1; i < count; i++)
      if (strcmp(idV[i], idV[first]) == 0)
        last = i;
  }

  for (int i = (join == DistWriteJoinLastOnly) ? last : first; i < count; i++)
  {
    if (strcmp(idV[i], idV[first]) != 0)
      continue;

    CorNode* fragP = fragV[i];

    corLdCompactTreeWith(fragP, fwdCtx, &corRest.kalloc);

    CorNode* memberP = fragP->value.head;
    while (memberP != NULL)
    {
      CorNode* nextP = memberP->next;

      memberP->next = NULL;                           // ⚠ corTreeChildAdd would take the rest of the list along
      if (strcmp(memberP->name, "@context") != 0)
      {
        CorNode* earlierP = corTreeLookup(bodyP, memberP->name);

        if (earlierP == NULL)
          corTreeChildAdd(bodyP, memberP);
        else if (join == DistWriteJoinFirstWins)
          ;
        else if ((join == DistWriteJoinMerge) && (earlierP->type == CorObject) && (memberP->type == CorObject))
        {
          CorNode* subP = memberP->value.head;        // an Attribute named twice: the later one's members win, one by one
          while (subP != NULL)
          {
            CorNode* subNextP = subP->next;

            subP->next = NULL;
            corTreeChildAddOrReplace(earlierP, subP->name, subP);
            subP = subNextP;
          }
        }
        else
          corTreeChildAddOrReplace(bodyP, memberP->name, memberP);
      }
      memberP = nextP;
    }
    fragP->value.head = NULL;                         // its members moved
    fragP->value.tail = NULL;
  }

  return bodyP;
}



// -----------------------------------------------------------------------------
//
// distWriteBatchEntityBody -
//
char* distWriteBatchEntityBody(LdRegCacheItem* csr, CorNode** fragV, const char** idV, int count, int first, DistWriteJoin join)
{
  CorNode* bodyP = distWriteBatchEntityJoin(csr, fragV, idV, count, first, join);
  CorNode* idP   = corTreeLookup(bodyP, "id");

  if (idP != NULL)
    corTreeChildRemove(bodyP, idP);

  return distWriteTreeRender(bodyP);
}



// -----------------------------------------------------------------------------
//
// distWriteEntityRender -
//
char* distWriteEntityRender(LdRegCacheItem* csr, CorNode* entityP)
{
  corLdCompactTreeWith(entityP, ldDistOpForwardContext(csr), &corRest.kalloc);

  CorNode* atCtxP = corTreeLookup(entityP, "@context");
  if (atCtxP != NULL)
    corTreeChildRemove(entityP, atCtxP);

  return distWriteTreeRender(entityP);
}



// -----------------------------------------------------------------------------
//
// distWriteBatchEntityResult -
//
void distWriteBatchEntityResult(int status, CorNode* respTreeP, const char* errorDetail, const char* csrRegId, CorNode* errorsP,
                                const char* entityId, const char* notUpdatedTitle, bool* okP)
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

      batchErrorAdd(errorsP, entityId, 400, LD_ERROR_BAD_REQUEST_DATA, notUpdatedTitle, detail, csrRegId);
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

  batchErrorAdd(errorsP, entityId, (status >= 400) ? status : 502, type, title, detail, csrRegId);
}
