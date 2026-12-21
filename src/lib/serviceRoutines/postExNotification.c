//
// FILE            postExNotification.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/ex/v1/notifications/{parentSubId} — receive a
// notification produced by a remote Context Source for a derived
// subscription that this broker forwarded (NGSI-LD § 10.5.7).
//
// The handler:
//   * looks up parentSubId in the local subscription cache,
//   * rewrites the body's "subscriptionId" field back to parentSubId
//     (the remote knew the derived id, our subscriber expects the
//     parent's), and
//   * POSTs the body to the original sub's notification endpoint, as a
//     notification of the sub itself: its tenant, its receiverInfo
//     (Authorization and the like - the Context Source never had it),
//     its timeout, and its transport when the endpoint is not HTTP.
//
// A subscription with split entities (splitEntities, ldSubSplitEntities): its subordinates were given no
// filters (ldDistSub) - each entity of the notification is assembled from the local store and every other
// Context Source with information about it (§ 8.5.3), and the subscription's q, geoQ and scopeQ decide on
// the whole entity; what matches is notified as one of the subscription's own notifications (TS 104-175
// § 10.5.x, "If a Notification with a subscriptionId is received ...").
//
// Always replies 204 to the remote when the local sub exists — the
// fact that our subscriber accepted or refused the re-dispatch is
// not something the remote should care about. Missing parent → 404.
//

#include <string.h>                                  // strlen, strcmp, strncasecmp
#include <stdio.h>                                   // snprintf

#include "corLog/corLog.h"                           // COR_W
#include "corRest/CorRestState.h"                      // corRest
#include "corRest/corRestClient.h"                     // CorRestClientRequest, corRestClientSend
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize
#include "corAlloc/corAlloc.h"                       // corAlloc

#include "corJsonld/corLdInit.h"                     // corLdCoreContext
#include "corJsonld/corLdCompactTree.h"                // corLdCompactTree, corLdCompactTreeWith
#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdSubCache.h"                     // LdSubCache, LdSubCacheItem
#include "corNgsild/ldSubCache.h"                     // ldSubCacheItemLookup, ldSubCacheRdLock, ldSubCacheItemPin
#include "corNgsild/ldNotifyStatsHook.h"              // ldNotifyStatsHookInvoke
#include "corNgsild/ldNotifyTransport.h"              // ldNotifyIsHttp, ldNotifyTransportSend
#include "corNgsild/ldReceiverInfoHeaders.h"          // ldReceiverInfoHeadersAdd
#include "corNgsild/ldTenantHeader.h"                 // ldTenantHeaderAdd
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/ldExpiresAtPropagate.h"          // ldExpiresAtPropagate
#include "corNgsild/ldDistMerge.h"                   // ldDistMergeSourceInto
#include "corNgsild/ldSubscriptionNotify.h"          // ldSubscriptionNotifyAssembled

#include "db/DbDriver.h"                             // db
#include "db/dbExpiredEntities.h"                    // dbExpiredEntityIs
#include "db/Tenant.h"                               // Tenant
#include "serviceRoutines/getEntity.h"               // distributedRetrieveOne, apiAttrToStorageWrap

#include "serviceRoutines/postExNotification.h"      // Own interface



// -----------------------------------------------------------------------------
//
// notifierRegId - the registration whose Context Source sent the notification: the one of the subordinate it names
//
static const char* notifierRegId(LdSubCacheItem* itemP, const char* remoteSubId)
{
  if (remoteSubId == NULL)
    return NULL;

  for (LdSubSubordinate* subP = itemP->subordinateP; subP != NULL; subP = subP->next)
  {
    if ((subP->remoteSubId != NULL) && (strcmp(subP->remoteSubId, remoteSubId) == 0))
      return subP->regId;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// exNotificationSplit - the notification of a subscription with split entities
//
// Each entity of data[]: the notified part (normalized, with sysAttrs - splitReduce), the local part and the
// parts of every other Context Source that registered it (distributedRetrieveOne, the source that notified
// skipped), merged by § 8.5.3. An entity an exclusive source failed to give is left out: filtered on a
// part of it, it could be notified for what it does not hold.
//
static void exNotificationSplit(LdSubCache* subCacheP, LdSubCacheItem* itemP, CorNode* bodyTree, const char* skipRegId)
{
  Tenant*  tenantP = (Tenant*) corNgsild.tenantP;
  CorNode* dataP   = corTreeLookup(bodyTree, "data");

  if ((dataP == NULL) || (dataP->type != CorArray))
    return;

  int entityN = 0;
  for (CorNode* eP = dataP->value.head; eP != NULL; eP = eP->next)
    ++entityN;

  CorNode** entityV = (CorNode**) corAlloc(&corRest.kalloc, (entityN + 1) * sizeof(CorNode*));
  int       ix      = 0;

  for (CorNode* eP = dataP->value.head; eP != NULL; )
  {
    CorNode* nextP = eP->next;
    CorNode* idP   = corTreeLookup(eP, "id");

    eP->next = NULL;

    if ((eP->type != CorObject) || (idP == NULL) || (idP->type != CorString))
    {
      eP = nextP;
      continue;
    }

    ldStripAtContext(eP);
    apiAttrToStorageWrap(eP, corRest.kallocP);
    ldExpiresAtPropagate(eP, corRest.kallocP);

    //
    // The entity's types - the registrations of the other sources are matched by them
    //
    CorNode* typeP = corTreeLookup(eP, "type");
    char**   typeV = NULL;

    if ((typeP != NULL) && (typeP->type == CorString))
    {
      typeV    = (char**) corAlloc(&corRest.kalloc, 2 * sizeof(char*));
      typeV[0] = typeP->value.s;
      typeV[1] = NULL;
    }
    else if ((typeP != NULL) && (typeP->type == CorArray))
    {
      int n = 0;
      for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
        ++n;

      typeV = (char**) corAlloc(&corRest.kalloc, (n + 1) * sizeof(char*));
      n     = 0;
      for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
      {
        if (tP->type == CorString)
          typeV[n++] = tP->value.s;
      }
      typeV[n] = NULL;
    }

    bool            matched = false;
    DistRetrieveErr err;
    CorNode*        wholeP  = distributedRetrieveOne(idP->value.s, typeV, NULL, tenantP, true, &matched, &err, NULL, skipRegId);

    if (err.status != 0)
    {
      COR_W("subscription '%s' (split entities): entity '%s' left out of a notification - registration '%s' did not give its part (%d)",
            itemP->subId, idP->value.s, (err.regId != NULL) ? err.regId : "?", err.status);
      eP = nextP;
      continue;
    }

    if (matched == false)                         // no registration but the notifier's: the local part only
    {
      wholeP = NULL;
      db.entityRetrieve(tenantP, idP->value.s, &wholeP);

      if ((wholeP != NULL) && dbExpiredEntityIs(tenantP, wholeP, NULL))
        wholeP = NULL;
    }

    if (wholeP == NULL)
      wholeP = eP;
    else
      ldDistMergeSourceInto(wholeP, eP, corRest.requestStartTime, corRest.kallocP, false);

    entityV[ix++] = wholeP;
    eP            = nextP;
  }

  if (ix > 0)
    ldSubscriptionNotifyAssembled(subCacheP, itemP, entityV, ix);
}



// -----------------------------------------------------------------------------
//
// exNotificationForward - re-dispatch the notification to the parent subscription's subscriber
//
// itemP is pinned by the caller for the whole call - this POSTs to the subscriber and writes the
// item's counters, all with no cache lock held.
//
static bool exNotificationForward(LdSubCache* subCacheP, LdSubCacheItem* itemP, const char* parentSubId)
{
  //
  // Body is parsed by the framework. parseHook left it in the same
  // expanded shape as any other application/json payload — the keys
  // we touch here ("subscriptionId", "data") are core-context terms
  // and survive expansion as short names.
  //
  CorNode* bodyTree = corRest.in.requestTree;
  if (bodyTree == NULL || bodyTree->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Not a JSON Object",
            "notification body must be a JSON object");
    return true;
  }

  //
  // Rewrite subscriptionId from derived to parent. Notifications without
  // the field are still re-dispatched (best-effort).
  //
  CorNode*    subIdP      = corTreeLookup(bodyTree, "subscriptionId");
  const char* remoteSubId = NULL;

  if (subIdP != NULL && subIdP->type == CorString)
  {
    remoteSubId     = subIdP->value.s;
    subIdP->value.s = (char*) parentSubId;
  }

  //
  // Drop the subscriber forward when the parent is paused / expired.
  // Returning 204 keeps the remote happy (no retry storm).
  //
  bool isActive = (itemP->status == LdSubStatusActive);
  if (!isActive || itemP->endpointUri == NULL)
  {
    corRest.out.httpStatusCode = 204;
    return true;
  }

  if (itemP->splitEntities == true)
  {
    exNotificationSplit(subCacheP, itemP, bodyTree, notifierRegId(itemP, remoteSubId));
    corRest.out.httpStatusCode = 204;
    return true;
  }

  //
  // parseHook expanded the keys against the request's @context. Compact them back with the parent
  // subscription's jsonldContext (§ 10.5.2.4: "The @context to be used for sending Notifications related to
  // this Subscription shall be the one specified in the jsonldContext field"), as a local notification of
  // it is (ldSubscriptionNotify) - the core context alone leaves the user's terms expanded. The Link below
  // names the same context.
  //
  CorLdContext* notifCtxP = (itemP->contextUrl != NULL) ? corLdContextFromUrl(itemP->contextUrl, &corRest.kalloc) : NULL;

  if (notifCtxP != NULL)
    corLdCompactTreeWith(bodyTree, notifCtxP, &corRest.kalloc);
  else
    corLdCompactTree(bodyTree, &corRest.kalloc);

  //
  // Render the (modified) body and POST to the original subscriber.
  //
  int   bodyLen = corJsonFastRenderSize(bodyTree) + 1;
  char* body    = (char*) corAlloc(&corRest.kalloc, bodyLen);
  corJsonFastRender(bodyTree, body);

  char linkBuf[512];   // the Link header - req keeps a pointer to it until the send

  linkBuf[0] = 0;

  const char* ctxUrl = (itemP->contextUrl != NULL) ? itemP->contextUrl : NULL;
  if (ctxUrl == NULL)
  {
    CorLdContext* coreP = corLdCoreContext();
    if (coreP != NULL)
      ctxUrl = coreP->url;
  }
  if (ctxUrl != NULL)
    snprintf(linkBuf, sizeof(linkBuf),
             "<%s>; rel=\"http://www.w3.org/ns/json-ld#context\"; type=\"application/ld+json\"",
             ctxUrl);

  bool ok;

  if (ldNotifyIsHttp(itemP->endpointUri) == false)
  {
    //
    // Anything but HTTP (§ 7 - mqtt[s]://...) - the transport the application installed for the scheme,
    // as for a notification of the sub itself (ldSubscriptionNotify)
    //
    ok = ldNotifyTransportSend(itemP->endpointUri, body, "application/json",
                               (linkBuf[0] != 0) ? linkBuf : NULL,
                               itemP->receiverInfo, itemP->notifierInfo);
  }
  else
  {
    CorRestClientRequest  req;
    CorRestClientResponse resp;

    corRestClientRequestInit(&req, CorVerbPost, itemP->endpointUri, NULL);
    corRestClientRequestHeader(&req, "Content-Type", "application/json");
    ldTenantHeaderAdd(&req, corNgsild.tenantName);   // § 6.4.8 - the parent's tenant: the one it was found in

    if (linkBuf[0] != 0)
      corRestClientRequestHeader(&req, "Link", linkBuf);

    //
    // § 5.2.6.6.1 endpoint.receiverInfo - the parent's, which the subordinate on the Context Source does not
    // carry (ldDistSub). The request on this thread is the Context Source's notification, not the one
    // that triggered it: a "urn:ngsi-ld:request" entry has nothing to take and is left out.
    //
    ldReceiverInfoHeadersAdd(&req, itemP->receiverInfo, false);

    corRestClientRequestBody(&req, body, strlen(body));

    // § 5.2.6.6.1 endpoint.timeout - the parent's; default 10 s
    int reqTmoMs = (itemP->timeoutMs > 0) ? itemP->timeoutMs : 10000;
    corRestClientRequestTimeout(&req, 5000, reqTmoMs);

    corRestClientSend(&req, &resp);
    corRestClientResponseCleanup(&resp);   // free the grown response header vector
    corRestClientRequestCleanup(&req);     // the header vector, malloc'd when receiverInfo made it outgrow the inline one

    ok = (resp.statusCode >= 200 && resp.statusCode < 300);
  }

  //
  // Update the parent sub's notification counters — same accounting as
  // a locally-emitted notification.
  //
  itemP->timesSent       += 1;
  itemP->lastNotification = corRest.requestStartTime;

  if (ok)
    itemP->lastSuccess = corRest.requestStartTime;
  else
  {
    itemP->timesFailed += 1;
    itemP->lastFailure  = corRest.requestStartTime;
  }

  ldNotifyStatsHookInvoke(false /*csrSub*/, ok);

  corRest.out.httpStatusCode = 204;
  return true;
}



// -----------------------------------------------------------------------------
//
// postExNotification -
//
bool postExNotification(void)
{
  const char* parentSubId = corRest.in.wildcard[0];

  if (parentSubId == NULL || parentSubId[0] == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Component", "missing parent subscription id in URL");
    return true;
  }

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  if (tenantP->subCacheP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Tenant has no subscriptions", "no subscription cache for this tenant");
    return true;
  }

  //
  // Looked up under the rdlock and PINNED: what follows POSTs to the subscriber and writes the
  // item's counters, with no lock held - and a DELETE of the subscription meanwhile freed the
  // item under it. The pin keeps it alive until exNotificationForward returns.
  //
  LdSubCache*     subCacheP = (LdSubCache*) tenantP->subCacheP;
  LdSubCacheItem* itemP;

  ldSubCacheRdLock(subCacheP);
  itemP = ldSubCacheItemLookup(subCacheP, parentSubId);
  if (itemP != NULL)
    ldSubCacheItemPin(itemP);
  ldSubCacheUnlock(subCacheP);

  if (itemP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Subscription not found",
            "parent subscription '%s' not found", parentSubId);
    return true;
  }

  bool r = exNotificationForward(subCacheP, itemP, parentSubId);

  ldSubCacheItemUnpin(itemP);
  return r;
}
