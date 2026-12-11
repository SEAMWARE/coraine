//
// FILE            endpointPasswordMask.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                  // NULL
#include <string.h>                                  // strlen, strcmp

#include "corBase/corUriPasswordMask.h"              // corUriPasswordMask
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corRest/CorRestState.h"                    // corRest
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup

#include "serviceRoutines/endpointPasswordMask.h"    // Own interface



// -----------------------------------------------------------------------------
//
// uriMask - a string node holding a URI: its password as "***"
//
static void uriMask(CorNode* uriP)
{
  if ((uriP == NULL) || (uriP->type != CorString))
    return;

  int   size = strlen(uriP->value.s) + 8;            // "***" may be longer than the password
  char* buf  = (char*) corAlloc(&corRest.kalloc, size);

  if (corUriPasswordMask(uriP->value.s, buf, size) != NULL)
    uriP->value.s = buf;
}



// -----------------------------------------------------------------------------
//
// endpointPasswordMask -
//
void endpointPasswordMask(CorNode* treeP)
{
  if (treeP == NULL)
    return;

  // A subscription: notification.endpoint.uri
  CorNode* notifP = corTreeLookup(treeP, "notification");

  if ((notifP != NULL) && (notifP->type == CorObject))
  {
    CorNode* endpointP = corTreeLookup(notifP, "endpoint");

    if ((endpointP != NULL) && (endpointP->type == CorObject))
      uriMask(corTreeLookup(endpointP, "uri"));
  }

  // A registration: endpoint
  CorNode* endpointP = corTreeLookup(treeP, "endpoint");

  if ((endpointP != NULL) && (endpointP->type == CorString))
    uriMask(endpointP);
}
