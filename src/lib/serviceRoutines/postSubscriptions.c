//
// FILE            postSubscriptions.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <string.h>                                  // strlen, strcpy, strcat, strstr, strchr, memcpy
#include <strings.h>                                 // strcasecmp
#include <stdio.h>                                   // snprintf
#include <time.h>                                    // time

#include "corBase/corStrAppendf.h"                       // corStrAppendf

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/corRestOutHeader.h"                  // corRestOutHeaderAdd
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corTree/corTreeClone.h"                    // corTreeClone
#include "corTree/corTreeBuilder.h"                  // corTreeString, corTreeChildAdd
#include "corTree/CorNode.h"                         // CorNode, CorString
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corAlloc/CorAlloc.h"                         // CorAlloc
#include "corJsonld/corLdInit.h"                       // corLdCoreContext
#include "corJsonld/CorLdContext.h"                    // CorLdContext
#include "corJsonld/CorLdContextCache.h"               // CorLdContextCache
#include "corJsonld/corLdCache.h"                      // corLdCacheInsert
#include "corJsonld/corLdContextParse.h"               // corLdContextFromObject, corLdContextFromTree
#include "corJsonld/corLdIdGen.h"                      // corLdIdGenerate
#include "corJson/corJsonRender.h"                   // corJsonFastRender
#include "corJson/corJsonRenderSize.h"               // corJsonFastRenderSize

extern CorLdContextCache* corLdCacheGet(void);
#include "corNgsild/CorNgsild.h"                     // ldBrokerHttpEndpoint, corNgsild
#include "db/DbDriver.h"                             // db, DB_CONTEXT_KIND_IMPLICIT
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckSubscription.h"            // ldCheckSubscription
#include "corNgsild/LdOp.h"                           // LdOpCreateSubscription
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_IS_ACTIVE, LD_VOCAB_STATUS
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldSubCache.h"                     // ldSubCacheItemAdd
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampCreate
#include "corNgsild/ldPernotCache.h"                  // ldPernotCacheItemAdd
#include "corNgsild/LdRegCache.h"                     // LdRegCache
#include "corNgsild/ldDistSub.h"                      // ldDistSubFanout
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldTermId.h"                          // ldNodeRename

#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl

#include "db/DbDriver.h"                             // db, DB_OK, DB_ALREADY_EXISTS
#include "db/Tenant.h"                               // Tenant, tenantApiName

#include "corNgsild/ldIdGenerate.h"                  // ldIdGenerate
#include "serviceRoutines/geopropertyAnyRefused.h"   // geopropertyAnyRefused, geoQAnyRefused
#include "serviceRoutines/subscriptionQExpand.h"   // subscriptionQExpand
#include "serviceRoutines/subscriptionPickOmit.h"   // subscriptionPickOmitExpand, subscriptionPickOmitCompact
#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authSubscriptionOwnerKeep
#endif
#if COR_FEATURE_SSE
#include "sse/sse.h"                                 // sseCreateCheck, sseCreateRegister, sseCreateRespond
#endif
#include "serviceRoutines/distSubPersist.h"          // distSubPersist
#include "serviceRoutines/postSubscriptions.h"       // Own interface
#if !COR_FEATURE_GEOQ
#include "serviceRoutines/geoNotInThisBuild.h"       // geoQueryRefused, geoQRefused
#endif



// -----------------------------------------------------------------------------
//
// subIdGenerate - generate a subscription id if none provided
//
static char* subIdGenerate(CorAlloc* allocP)
{
  return ldIdGenerate(allocP, "Subscription");   // shared, atomic counter - see corNgsild ldIdGenerate.c
}



// -----------------------------------------------------------------------------
//
// receiverInfoContextUrl - the URL of an @context Link in notification.endpoint.receiverInfo, or NULL
//
// {"key": "Link", "value": "<URL>; rel=\"http://www.w3.org/ns/json-ld#context\"; ..."} - a Link of
// another rel is just a header for the receiver.
//
static const char* receiverInfoContextUrl(CorNode* subP, CorAlloc* allocP)
{
  CorNode* notifP    = corTreeLookup(subP, LD_VOCAB_NOTIFICATION);
  CorNode* endpointP = (notifP != NULL) ? corTreeLookup(notifP, LD_VOCAB_ENDPOINT) : NULL;
  CorNode* riP       = (endpointP != NULL) ? corTreeLookup(endpointP, "receiverInfo") : NULL;

  if ((riP == NULL) || (riP->type != CorArray))
    return NULL;

  for (CorNode* kvP = riP->value.head; kvP != NULL; kvP = kvP->next)
  {
    CorNode* kP = (kvP->type == CorObject) ? corTreeLookup(kvP, "key")   : NULL;
    CorNode* vP = (kvP->type == CorObject) ? corTreeLookup(kvP, "value") : NULL;

    if ((kP == NULL) || (kP->type != CorString) || (vP == NULL) || (vP->type != CorString))
      continue;
    if ((strcasecmp(kP->value.s, "Link") != 0) || (strstr(vP->value.s, "json-ld#context") == NULL))
      continue;

    const char* lt = strchr(vP->value.s, '<');
    const char* gt = (lt != NULL) ? strchr(lt, '>') : NULL;

    if ((gt == NULL) || (gt == lt + 1))
      return NULL;

    int   len = (int) (gt - (lt + 1));
    char* url = (char*) corAlloc(allocP, len + 1);

    memcpy(url, lt + 1, len);
    url[len] = 0;
    return url;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// postSubscriptions -
//
bool postSubscriptions(void)
{
  CorNode* subP = corRest.in.requestTree;

  //
  // Must have a JSON payload
  //
  //
  // Validate the subscription. The notification format is parsed here and
  // carried to ldSubCacheItemAdd below, so the string is matched only once.
  //
  LdFormat notifFormat = LdFormatNone;
#if !COR_FEATURE_GEOQ
  if (geoQRefused(subP))
    return true;
#endif
#if !COR_FEATURE_GEOPROPERTY_ANY
  if (geoQAnyRefused(subP))
    return true;
#endif

  if (ldCheckSubscription(subP, LdOpCreateSubscription, /*merged*/false, &notifFormat, &corRest.kalloc) == false)
    return true;

  //
  // Extract or generate subscription id
  //
  CorNode* idP = corTreeLookup(subP, "id");

  if (idP == NULL)
  {
    char* generatedId = subIdGenerate(&corRest.kalloc);

    idP = corTreeString(corRest.kallocP, "id", generatedId);
    corTreeChildAdd(subP, idP);
  }
  else if (idP->type != CorString)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value", "subscription 'id' must be a string");
    return true;
  }

  //
  // Reject id collision with an existing CSR-subscription — the mongo
  // collection is shared across /subscriptions and /csourceSubscriptions.
  //
  {
    Tenant*     _t           = (Tenant*) corNgsild.tenantP;
    LdSubCache* regSubCacheP = (_t != NULL) ? (LdSubCache*) _t->regSubCacheP : NULL;

    // Under the CSR-sub cache's rdlock (as postCsourceSubscriptions does) - it had none
    ldSubCacheRdLock(regSubCacheP);
    bool exists = (regSubCacheP != NULL) && (ldSubCacheItemLookup(regSubCacheP, idP->value.s) != NULL);
    ldSubCacheUnlock(regSubCacheP);

    if (exists)
    {
      ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists",
              "subscription '%s' already exists", idP->value.s);
      return true;
    }
  }

  //
  // q is stored with its attribute names EXPANDED (subscriptionQExpand), and each cache parses the
  // stored q itself, into memory it owns. This used to parse it into the subscription cache's
  // shared arena - outside its lock, so two POSTs at once raced on it - meaning to store it
  // expanded too; but it looked q up by an IRI the tree does not carry, so that never ran, and
  // the expanded form it would have stored was one ldQParse could not read back.
  //
  subscriptionQExpand(subP);
  subscriptionPickOmitExpand(subP);                   // pick/omit stored with their attribute names expanded

  //
  // Add "status" = "active"|"paused"|"expired" (read-only field, computed from isActive + expiresAt)
  //
  CorNode* isActiveP = corTreeLookup(subP, LD_VOCAB_IS_ACTIVE);
  CorNode* expiresAtP = corTreeLookup(subP, LD_VOCAB_EXPIRES_AT);
  bool    isActive   = (isActiveP == NULL || isActiveP->type != CorBoolean || isActiveP->value.b == true);

  // § 5.2.6.5.2 — `isActive` is cardinality 0..1 and "true by default". When
  // the user creates a subscription WITHOUT isActive, do not synthesize a
  // default value into the stored subTree: the active/paused state is
  // already observable through `status`, and emitting isActive=true here
  // would surface it in retrieve responses even though the user didn't
  // ask for it (ETSI 028_06). The user's explicit value (e.g.
  // `isActive: false`) is preserved unchanged.

  //
  // Per spec 5.8.1.4: expiresAt in the past is an error
  //
  if (expiresAtP != NULL && expiresAtP->type == CorString)
  {
    uint64_t expiresNs = ldIsoToNanoseconds(expiresAtP->value.s);
    if (expiresNs > 0 && expiresNs < corRest.requestStartTime)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Subscription",
              "'expiresAt' must be a DateTime in the future");
      return true;
    }
  }

  CorNode* statusP = corTreeString(corRest.kallocP, LD_VOCAB_STATUS, isActive ? "active" : "paused");
  corTreeChildAdd(subP, statusP);

  // § 6.4.5 — system-generated createdAt/modifiedAt (nanosecond integers in
  // the persisted tree; rendered to ISO only when the client asks for sysAttrs)
  ldSysTimestampCreate(subP);

  //
  // § 8.2.2 / § 10.5.2.4 — auto-populate `jsonldContext` when the user
  // didn't supply one. Three flavours, in priority order:
  //
  //   1. user already gave jsonldContext             → keep as-is
  //   2. @context is a single URL string             → use that URL
  //   3. @context is an array or inline-object form  → mint an
  //      ImplicitlyCreated @context entry, persist it, use its served URL
  //
  // Without this, a notification fired by this subscription would carry
  // a Link header (TS 104-176 § 6.5.2) pointing at a context the receiver can't
  // dereference (the inline body has no URL of its own).
  //
  //
  // § 10.5.2.4 — when the user supplies `jsonldContext`, validate it
  // is dereferenceable up front. If the URL can't be fetched, the
  // notification renderer will fail later with no good way to
  // report it; surface the failure now as 504 (matches
  // /jsonldContexts create + 043_01_05 CSR-create behaviour).
  //
  CorNode* userJcP = corTreeLookup(subP, "jsonldContext");
  if (userJcP != NULL && userJcP->type == CorString)
  {
    if (corLdContextFromUrl(userJcP->value.s, &corRest.kalloc) == NULL)
    {
      ldError(504, LD_ERROR_LD_CONTEXT_NOT_AVAILABLE, "Context Not Available",
              "subscription jsonldContext '%s' could not be fetched", userJcP->value.s);
      return true;
    }
  }

  if (corTreeLookup(subP, "jsonldContext") == NULL)
  {
    const char* jcUrl = receiverInfoContextUrl(subP, &corRest.kalloc);

    CorLdContext* reqCtxP = corNgsild.contextP;
    if (jcUrl != NULL)
    {
      //
      // An @context Link in notification.endpoint.receiverInfo - the way to choose a notification's
      // @context from before the jsonldContext member existed - is the subscriber's own choice, so
      // it initializes jsonldContext, before the request's @context. Initializing it with the
      // request's instead made the Link a dead letter: the subscription cache takes a jsonldContext
      // over a receiverInfo Link, and there always was one.
      //
      // Checked like a jsonldContext the user gives: fetched now, or the notifications fail later
      // with nobody to tell.
      //
      if (corLdContextFromUrl(jcUrl, &corRest.kalloc) == NULL)
      {
        ldError(504, LD_ERROR_LD_CONTEXT_NOT_AVAILABLE, "Context Not Available",
                "subscription receiverInfo @context Link '%s' could not be fetched", jcUrl);
        return true;
      }
    }
    else if (reqCtxP != NULL && reqCtxP->url != NULL)
    {
      //
      // The request's @context has a URL of its own: the Link the client named (an @context inline in the
      // body has none). That URL is the @context applicable, whatever its document holds - an array of
      // contexts is still that one URL. Leaving out the documents holding an array made jsonldContext the
      // core context, and the notifications lost the client's terms.
      //
      jcUrl = reqCtxP->url;
    }
    // An @context body that's an array of a single string URL is
    // semantically the same as just that URL — use it directly instead
    // of minting an Implicit. ETSI 046_10 / 046_11 supply their @context
    // this way, and a notification's Link header is expected to point
    // at the user's URL, not at a broker-minted alias.
    else if (corNgsild.userContextBody != NULL &&
             corNgsild.userContextBody->type == CorArray &&
             corNgsild.userContextBody->value.head != NULL &&
             corNgsild.userContextBody->value.head->next == NULL &&
             corNgsild.userContextBody->value.head->type == CorString)
    {
      jcUrl = corNgsild.userContextBody->value.head->value.s;
    }
    else if (corNgsild.userContextBody != NULL)
    {
      // Mint an Implicit entry from the inline body. The same plumbing
      // that POST /jsonldContexts uses (id generation, body persistence,
      // cache insert), but with kind=ImplicitlyCreated since the broker
      // is the originator, not a client request. Per § 13 the
      // resulting URL is the SPEC-visible `jsonldContext` on the
      // subscription (clients use it to dereference the minted
      // @context) — not the internal `_jcResolved` alias used by the
      // other auto-fill branches.
      CorLdContextCache* cacheP = corLdCacheGet();
      CorAlloc*         storeP = (cacheP != NULL) ? cacheP->kaP : &corRest.kalloc;
      char* implicitId = corLdIdGenerate(storeP);
      if (implicitId != NULL)
      {
        CorLdContext* implicitP = NULL;
        if (corNgsild.userContextBody->type == CorObject)
          implicitP = corLdContextFromObject(corNgsild.userContextBody, storeP, NULL);
        else
          implicitP = corLdContextFromTree(corNgsild.userContextBody, storeP, NULL);  // @context from the request - no URL of its own

        int   bodyLen = corJsonFastRenderSize(corNgsild.userContextBody) + 32;
        char* bodyBuf = (char*) corAlloc(storeP, bodyLen);
        if (bodyBuf != NULL && implicitP != NULL)
        {
          // The body we persist is the wrapper {"@context": <orig>} so
          // GET /jsonldContexts/{id} returns a self-contained document.
          int p = 0;
          corStrAppendf(bodyBuf, bodyLen, &p, "{\"@context\":");
          corJsonFastRender(corNgsild.userContextBody, bodyBuf + p);
          p += strlen(bodyBuf + p);
          corStrAppendf(bodyBuf, bodyLen, &p, "}");
          implicitP->body = bodyBuf;
          implicitP->id   = implicitId;
          implicitP->kind = CorLdKindImplicit;
          corLdCacheInsert(implicitP);
          if (db.contextSave != NULL)
            db.contextSave(implicitId, NULL, DB_CONTEXT_KIND_IMPLICIT, bodyBuf);
        }

        // jsonldContext URL = served URL = <httpEndpoint>/ngsi-ld/v1/jsonldContexts/{id}
        const char* prefix = "/ngsi-ld/v1/jsonldContexts/";
        const char* base   = (ldBrokerHttpEndpoint != NULL) ? ldBrokerHttpEndpoint : "";
        int   baseLen      = strlen(base);
        int   prefixLen    = strlen(prefix);
        int   idLen        = strlen(implicitId);
        char* urlBuf       = (char*) corAlloc(&corRest.kalloc, baseLen + prefixLen + idLen + 1);
        memcpy(urlBuf, base, baseLen);
        memcpy(urlBuf + baseLen, prefix, prefixLen);
        memcpy(urlBuf + baseLen + prefixLen, implicitId, idLen);
        urlBuf[baseLen + prefixLen + idLen] = 0;
        jcUrl = urlBuf;
      }
    }
    else
    {
      // No user context (or only the core was used). Default to the
      // configured core URL so notifications still carry a workable Link.
      CorLdContext* coreP = corLdCoreContext();
      if (coreP != NULL && coreP->url != NULL)
        jcUrl = coreP->url;
    }

    //
    // The URL is spec-visible in EVERY branch, under its spec name.
    //
    // § 10.5.2.4: "If not present, the jsonldContext field shall be
    // initialized with the @context applicable for the Subscription." Not
    // "may", and not "if the broker had to mint one" - a client that reads a
    // subscription back is entitled to see which @context its notifications
    // will carry.
    //
    // Only the minted-Implicit branch used to write the spec name; the
    // passed-through and core-default branches wrote the broker-internal
    // `_jcResolved`, which every retrieve path then stripped. The value was
    // right and simply invisible, which is why this reads as a missing
    // feature and was in fact a naming bug.
    //
    if (jcUrl != NULL)
      corTreeChildAdd(subP, corTreeString(corRest.kallocP, "jsonldContext", (char*) jcUrl));
  }

  //
  // Create subscription in database
  //
  if (db.subscriptionCreate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database", "subscription CRUD not supported by this DB plugin");
    return true;
  }

  //
  // A subscription made on its event stream (Server-Sent Events, sse.h): may it be, before it is stored
  //
  bool onStream = false;
  (void) onStream;
#if COR_FEATURE_SSE
  if (sseCreateCheck(subP, &onStream) == false)
    return true;
#endif

  int r = db.subscriptionCreate((Tenant*) corNgsild.tenantP, idP->value.s, subP);

#if COR_FEATURE_SSE
  if (onStream && (r != DB_OK))
    sseCreateAbort();
#endif

  if (r == DB_ALREADY_EXISTS)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "subscription '%s' already exists", idP->value.s);
    return true;
  }

  if (r != DB_OK)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error creating subscription '%s'", idP->value.s);
    return true;
  }

#if COR_FEATURE_AUTH
  //
  // Who made it - its notifications are decided for them. Before it is in the cache: its first
  // notification finds its owner.
  //
  authSubscriptionOwnerKeep(idP->value.s);
#endif

  //
  // Add to subscription cache
  //
  Tenant* tenantP = (Tenant*) corNgsild.tenantP;
  //
  // mongocTreeToBson renames "id" to "_id" in-place — restore it.
  //
  if (idP->name[0] == '_')
    ldNodeRename(idP, "id");

  CorNode* timeIntervalP = corTreeLookup(subP, "timeInterval");
  bool isPernot = (timeIntervalP != NULL && (timeIntervalP->type == CorInt || timeIntervalP->type == CorFloat));

#if COR_FEATURE_SSE
  if (onStream)                                      // before the cache: a notification may come at once
    sseCreateRegister(tenantP, idP->value.s, false);
#endif

  if (isPernot)
  {
    if (tenantP->pernotCacheP != NULL)
      ldPernotCacheItemAdd((LdPernotCache*) tenantP->pernotCacheP, subP, tenantP, tenantApiName(tenantP));
  }
  else
  {
    // Add under the sub wrlock; pin the new item and drop the lock before the
    // fanout (it reads the reg cache + forwards derived subs over the network —
    // lock order is reg-before-sub, so we must not hold the sub lock across it).
    LdSubCache*     subCacheP = (LdSubCache*) tenantP->subCacheP;
    LdSubCacheItem* cachedP   = NULL;
    ldSubCacheWrLock(subCacheP);
    if (subCacheP != NULL)
    {
      //
      // The subscription is in the database already, and with --high-availability the change event
      // of that very write may have been applied to this cache in the meantime (haEventApply - it
      // stores what it reads back). Whichever comes second replaces, under this one lock hold: a
      // subscription cached twice notifies twice.
      //
      ldSubCacheItemRemove(subCacheP, idP->value.s);
      cachedP = ldSubCacheItemAdd(subCacheP, subP, NULL, notifFormat);   // parses the stored q
      if (cachedP != NULL)
        ldSubCacheItemPin(cachedP);
    }
    ldSubCacheUnlock(subCacheP);

    //
    // § 10.5.2.4 — fan derived subs out to matching CSRs.
    // Skipped silently when --httpEndpoint is unset (ldBrokerHttpEndpoint == NULL),
    // when the tenant has no reg cache, or with --distributed off.
    //
    if (cachedP != NULL && tenantP->regCacheP != NULL && ldDistributed)
    {
      const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);
      ldDistSubFanout(cachedP, (LdRegCache*) tenantP->regCacheP, ownAlias,
                      distSubPersist, tenantP);
    }
    if (cachedP != NULL)
      ldSubCacheItemUnpin(cachedP);
  }

  //
  // 201 Created -- set Location and Link headers, no body
  //
  corRest.out.httpStatusCode = 201;

  //
  // Location header: full path to the new subscription
  //
  const char* prefix  = "/ngsi-ld/v1/subscriptions/";
  int         locLen  = strlen(prefix) + strlen(idP->value.s) + 1;
  char*       locBuf  = corAlloc(&corRest.kalloc, locLen);

  strcpy(locBuf, prefix);
  strcat(locBuf, idP->value.s);
  corRestOutHeaderAdd("Location", locBuf);

  // TS 104-176 § 6.2.3: no Link header on no-body responses.

#if COR_FEATURE_SSE
  if (onStream)                                      // the 201 is the stream of its notifications
    sseCreateRespond(tenantP, idP->value.s, false);
#endif

  return true;
}
