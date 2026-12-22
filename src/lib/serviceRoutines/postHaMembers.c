//
// FILE            postHaMembers.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/ha/members - a broker of the HA group says it exists (--high-availability peers, doc/high-availability.md)
//
//   { "alias": "<its --csourceAlias>", "url": "cor://<host>:<corPort>", "bootId": "<hex>" }
//
// 204 once it is in the group as this broker knows it; 400 if it is not a member the shared database lists.
//
#include <stddef.h>                                   // NULL

#include "corRest/CorRestState.h"                     // corRest
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_*

#include "ha/haPeers.h"                               // haPeersHello
#include "serviceRoutines/postHaMembers.h"            // Own interface



// -----------------------------------------------------------------------------
//
// stringMember -
//
static const char* stringMember(CorNode* objectP, const char* name)
{
  CorNode* nodeP = (objectP != NULL)? corTreeLookup(objectP, name) : NULL;

  return ((nodeP != NULL) && (nodeP->type == CorString))? nodeP->value.s : NULL;
}



// -----------------------------------------------------------------------------
//
// postHaMembers -
//
bool postHaMembers(void)
{
  CorNode* bodyP = corRest.in.requestTree;
  char     why[256];

  if ((bodyP == NULL) || (bodyP->type != CorObject))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid hello", "the body must be an object: alias, url, bootId");
    return true;
  }

  if (haPeersHello(stringMember(bodyP, "alias"), stringMember(bodyP, "url"), stringMember(bodyP, "bootId"), why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a member of the group", "%s", why);
    return true;
  }

  corRest.out.httpStatusCode = 204;
  return true;
}
