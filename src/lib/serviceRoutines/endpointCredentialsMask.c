//
// FILE            endpointCredentialsMask.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                  // NULL
#include <string.h>                                  // strlen, strstr, strcspn, memcpy, strcpy
#include <strings.h>                                 // strcasecmp

#include "corBase/corUriPasswordMask.h"              // corUriPasswordMask
#include "corBase/corUriHasUserinfo.h"               // corUriHasUserinfo
#include "corBase/corHeaderIsCredential.h"           // corHeaderIsCredential
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corRest/CorRestState.h"                    // corRest
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup

#include "serviceRoutines/endpointCredentialsMask.h"    // Own interface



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
// keyValueMask - a [ { key, value } ] array (receiverInfo, notifierInfo, contextSourceInfo): a credential's value as "***"
//
static void keyValueMask(CorNode* arrayP)
{
  if ((arrayP == NULL) || (arrayP->type != CorArray))
    return;

  for (CorNode* kvP = arrayP->value.head; kvP != NULL; kvP = kvP->next)
  {
    if (kvP->type != CorObject)
      continue;

    CorNode* keyP   = corTreeLookup(kvP, "key");
    CorNode* valueP = corTreeLookup(kvP, "value");

    if ((keyP != NULL) && (keyP->type == CorString) && (valueP != NULL) && (valueP->type == CorString) && ((corHeaderIsCredential(keyP->value.s) == true) || (strcasecmp(keyP->value.s, "Kafka-Password") == 0)))
      valueP->value.s = (char*) "***";
  }
}



// -----------------------------------------------------------------------------
//
// headersMask - a { name: value } object of headers (x-ngsiv2-httpCustom's): a credential's value as "***"
//
static void headersMask(CorNode* objectP)
{
  if ((objectP == NULL) || (objectP->type != CorObject))
    return;

  for (CorNode* hP = objectP->value.head; hP != NULL; hP = hP->next)
  {
    if ((hP->type == CorString) && (corHeaderIsCredential(hP->name) == true))
      hP->value.s = (char*) "***";
  }
}



// -----------------------------------------------------------------------------
//
// endpointCredentialsMask -
//
void endpointCredentialsMask(CorNode* treeP)
{
  if (treeP == NULL)
    return;

  // A subscription, a Service Registration, a Service Execution: notification.endpoint
  CorNode* notifP = corTreeLookup(treeP, "notification");

  if ((notifP != NULL) && (notifP->type == CorObject))
  {
    CorNode* endpointP = corTreeLookup(notifP, "endpoint");

    if ((endpointP != NULL) && (endpointP->type == CorObject))
    {
      uriMask(corTreeLookup(endpointP, "uri"));
      keyValueMask(corTreeLookup(endpointP, "receiverInfo"));
      keyValueMask(corTreeLookup(endpointP, "notifierInfo"));           // Kafka-Password

      CorNode* hcP = corTreeLookup(endpointP, "x-ngsiv2-httpCustom");

      if ((hcP != NULL) && (hcP->type == CorObject))
      {
        uriMask(corTreeLookup(hcP, "url"));
        headersMask(corTreeLookup(hcP, "headers"));
      }

      CorNode* kcP = corTreeLookup(endpointP, "x-ngsiv2-kafkaCustom");

      if ((kcP != NULL) && (kcP->type == CorObject))
        headersMask(corTreeLookup(kcP, "headers"));
    }
  }

  // A registration, a Service Registration: endpoint
  CorNode* endpointP = corTreeLookup(treeP, "endpoint");

  if ((endpointP != NULL) && (endpointP->type == CorString))
    uriMask(endpointP);

  keyValueMask(corTreeLookup(treeP, "contextSourceInfo"));    // a registration's - the context source's headers
  keyValueMask(corTreeLookup(treeP, "receiverInfo"));         // a Service Registration's - the executor's headers
}
