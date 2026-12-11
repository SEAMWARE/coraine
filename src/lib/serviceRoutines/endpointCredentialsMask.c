//
// FILE            endpointPasswordMask.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                  // NULL
#include <string.h>                                  // strlen, strstr, strcspn, memcpy, strcpy

#include "corBase/corUriPasswordMask.h"              // corUriPasswordMask
#include "corBase/corUriHasUserinfo.h"               // corUriHasUserinfo
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corRest/CorRestState.h"                    // corRest
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup

#include "serviceRoutines/endpointPasswordMask.h"    // Own interface



// -----------------------------------------------------------------------------
//
// uriMask - a string node holding a URI: its password as "***"
//
// Only the authority is masked - up to the first '/', '?' or '#' (RFC 3986 3.2): an '@' in the path, the query or the
// fragment is not user information, and a URI without user information is answered as it is.
//
static void uriMask(CorNode* uriP)
{
  if ((uriP == NULL) || (uriP->type != CorString) || (corUriHasUserinfo(uriP->value.s) == false))
    return;

  const char* uri          = uriP->value.s;
  const char* authority    = strstr(uri, "://") + 3;    // corUriHasUserinfo: there is one
  int         prefixLen    = (authority - uri) + strcspn(authority, "/?#");
  int         size         = strlen(uri) + 8;            // "***" may be longer than the password
  char*       prefix       = (char*) corAlloc(&corRest.kalloc, prefixLen + 1);
  char*       buf          = (char*) corAlloc(&corRest.kalloc, size);

  if ((prefix == NULL) || (buf == NULL))
    return;

  memcpy(prefix, uri, prefixLen);
  prefix[prefixLen] = 0;

  corUriPasswordMask(prefix, buf, size);
  strcpy(&buf[strlen(buf)], &uri[prefixLen]);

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
