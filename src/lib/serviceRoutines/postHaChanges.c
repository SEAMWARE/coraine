//
// FILE            postHaChanges.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/ha/changes - another broker of the HA group changed these items (--high-availability peers)
//
//   { "changes": [ { "kind": "subscription|registration|context", "op": "upsert|delete",
//                    "tenant": "<name, '' for the default>", "reserved": true (a reserved tenant), "id": "<id>" }, ... ],
//     "resync": true (optional: changes were lost - the caches are made to match the database) }
//
// Each one applied before the answer - the writer answers its client only once we have it: re-read from the
// database the brokers share and put in the cache, or dropped from it (haEventApplyHere). Nothing in the body is
// stored: it names what changed, the database says what it now is - a forged push can cause a re-read, nothing more.
//
// 204 when all of them are applied, 400 if one could not be.
//
#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp

#include "corLog/corLog.h"                            // COR_W
#include "corRest/CorRestState.h"                     // corRest
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corNgsild/CorNgsild.h"                      // corNgsild
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "db/Tenant.h"                                // Tenant, tenant0, tenantGetOrCreate, tenantReserve, tenantIsReserved
#include "ha/HaEvent.h"                               // HaEvent
#include "ha/haEventApply.h"                          // haEventApplyHere
#include "ha/haInit.h"                                // haApplyWait
#include "ha/haPeers.h"                               // haPeersResyncRequest
#include "serviceRoutines/postHaChanges.h"            // Own interface



// -----------------------------------------------------------------------------
//
// stringMember -
//
static const char* stringMember(CorNode* objectP, const char* name)
{
  CorNode* nodeP = corTreeLookup(objectP, name);

  return ((nodeP != NULL) && (nodeP->type == CorString))? nodeP->value.s : NULL;
}



// -----------------------------------------------------------------------------
//
// tenantOf - the tenant a change names, created if this broker has not heard of it (as the change stream channel does)
//
static Tenant* tenantOf(const char* name, bool reserved)
{
  if ((name == NULL) || (name[0] == 0))
    return &tenant0;

  if (reserved == true)
    return (tenantReserve(name) == true)? tenantGetOrCreate(name) : NULL;

  if (tenantIsReserved(name) == true)
    return NULL;                                      // an ordinary tenant under a name this broker reserved: not its

  return tenantGetOrCreate(name);
}



// -----------------------------------------------------------------------------
//
// postHaChanges -
//
bool postHaChanges(void)
{
  CorNode* bodyP    = corRest.in.requestTree;
  CorNode* changesP = ((bodyP != NULL) && (bodyP->type == CorObject))? corTreeLookup(bodyP, "changes") : NULL;

  if ((changesP == NULL) || (changesP->type != CorArray))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid changes", "the body must be an object with an array 'changes'");
    return true;
  }

  //
  // A push that reaches a broker still loading its caches waits for the load (haInit.h)
  //
  haApplyWait();

  //
  // The request's tenant, put back after the applies: an apply runs AS the tenant of its change
  //
  Tenant*     requestTenantP = corNgsild.tenantP;
  const char* requestTenant  = corNgsild.tenantName;
  int         failed         = 0;

  for (CorNode* changeP = changesP->value.head; changeP != NULL; changeP = changeP->next)
  {
    HaEvent     event;
    const char* kind     = (changeP->type == CorObject)? stringMember(changeP, "kind") : NULL;
    const char* op       = (changeP->type == CorObject)? stringMember(changeP, "op")   : NULL;
    CorNode*    reservedP = (changeP->type == CorObject)? corTreeLookup(changeP, "reserved") : NULL;
    bool        reserved  = ((reservedP != NULL) && (reservedP->type == CorBoolean) && (reservedP->value.b == true));

    event.id     = (changeP->type == CorObject)? stringMember(changeP, "id") : NULL;
    event.apiP   = NULL;
    event.op     = ((op != NULL) && (strcmp(op, "delete") == 0))? HaOpDelete : HaOpUpsert;

    if      ((kind != NULL) && (strcmp(kind, "subscription") == 0))  event.kind = HaSubscription;
    else if ((kind != NULL) && (strcmp(kind, "registration") == 0))  event.kind = HaRegistration;
    else if ((kind != NULL) && (strcmp(kind, "context")      == 0))  event.kind = HaContext;
    else
    {
      ++failed;
      continue;
    }

    event.tenantP = (event.kind == HaContext)? NULL : tenantOf(stringMember(changeP, "tenant"), reserved);

    if ((event.id == NULL) || ((event.kind != HaContext) && (event.tenantP == NULL)))
    {
      ++failed;
      continue;
    }

    corNgsild.tenantP    = event.tenantP;
    corNgsild.tenantName = (event.tenantP != NULL)? event.tenantP->name : NULL;

    if (haEventApplyHere(&event) == false)
      ++failed;
  }

  corNgsild.tenantP    = requestTenantP;
  corNgsild.tenantName = requestTenant;

  CorNode* resyncP = corTreeLookup(bodyP, "resync");
  if ((resyncP != NULL) && (resyncP->type == CorBoolean) && (resyncP->value.b == true))
    haPeersResyncRequest();

  if (failed > 0)
  {
    COR_W("HA peers: %d change(s) of a push could not be applied", failed);
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Changes not applied", "%d of the changes could not be applied", failed);
    return true;
  }

  corRest.out.httpStatusCode = 204;
  return true;
}
