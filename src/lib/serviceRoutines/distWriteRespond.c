//
// FILE            distWriteRespond.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp

#include "corRest/CorRestState.h"                     // corRest

#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                    // corTreeLookup

#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*
#include "corNgsild/ldWriteResult.h"                  // ldWriteResultNotUpdatedAdd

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
