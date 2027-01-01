//
// FILE            postJsonldContexts.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/jsonldContexts — Add JSON-LD Context.
// TS 104-175 § 13.2.
//
// Two body forms (§ 13.2.3):
//   Hosted:  { "@context": { ... } }              → stored verbatim
//   Cached:  { "url": "http://example/ctx.jsonld" } → broker downloads
//
// On success: 201 Created + Location: /ngsi-ld/v1/jsonldContexts/{contextId}.
// For Cached, the context id equals the downloaded URL. For Hosted, the
// broker mints a fresh urn:ngsi-ld:Context: id.
//

#include <stddef.h>                                   // NULL
#include <string.h>                                   // strlen, strcpy, strcat

#include "corRest/CorRestState.h"                       // corRest
#include "corRest/corRestOutHeader.h"                   // corRestOutHeaderAdd
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corAlloc/corAllocStrdup.h"                  // corAllocStrdup
#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/CorNode.h"                          // CorNode
#include "corJson/corJsonRenderSize.h"                // corJsonFastRenderSize
#include "corJson/corJsonRender.h"                    // corJsonFastRender
#include "corJsonld/CorLdContext.h"                     // CorLdContext, CorLdContextKind
#include "corJsonld/CorLdContextCache.h"                // CorLdContextCache
#include "corJsonld/corLdCache.h"                       // corLdCacheLookup, corLdCacheInsert
#include "corJsonld/corLdContextParse.h"                // corLdContextFromObject, corLdContextFromTree
#include "corJsonld/corLdDownload.h"                    // corLdContextFromUrl
#include "corJsonld/corLdIdGen.h"                       // corLdIdGenerate
#include "corNgsild/corNgsild.h"                        // ldError, LD_ERROR_*, corNgsild

#include "db/DbDriver.h"                              // db, DB_CONTEXT_KIND_*

#include "serviceRoutines/postJsonldContexts.h"       // Own interface



// -----------------------------------------------------------------------------
//
// corLdCacheGet - internal accessor in corJsonld/corLdInit.c
//
extern CorLdContextCache* corLdCacheGet(void);



// -----------------------------------------------------------------------------
//
// postJsonldContexts -
//
bool postJsonldContexts(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  //
  // Content-Type / payload checks
  //
  if (bodyP->type != CorObject)
  {
    // § 13.2.4: structurally-wrong @context POST body → InvalidRequest.
    ldError(400, LD_ERROR_INVALID_REQUEST, "Invalid Request", "payload must be a JSON object");
    return true;
  }

  //
  // Dispatch on body shape: @context ⇒ Hosted, url ⇒ Cached.
  //
  CorNode* atContextP = corTreeLookup(bodyP, "@context");
  CorNode* urlP      = corTreeLookup(bodyP, "url");

  CorLdContextCache* cacheP   = corLdCacheGet();
  CorAlloc*         storeP   = cacheP->kaP;
  const char*       location = NULL;

  if (atContextP != NULL)
  {
    //
    // HOSTED — body is a full JSON-LD Context document. Store it verbatim
    // and parse the inner @context into the name/value hash tables.
    //
    if (atContextP->type != CorObject && atContextP->type != CorArray)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Context",
              "'@context' must be a JSON object or array");
      return true;
    }

    CorLdContext* contextP = NULL;

    if (atContextP->type == CorObject)
      contextP = corLdContextFromObject(atContextP, storeP, NULL);
    else
      //
      // Array form. Each element is a URL string (downloaded as Implicit
      // and referenced) or an inline object. corLdContextFromTree builds
      // a wrapper CorLdContext with isArray=true and contextV[] populated.
      //
      contextP = corLdContextFromTree(atContextP, storeP, NULL);  // Hosted @context - identified by localId, no URL of its own to resolve against

    if (contextP == NULL)
    {
      //
      // The JSON-LD layer may already have said WHY (corLdInit's error callback - a cyclic @context, an
      // @import): that error stands. Only a failure it did not name gets the generic 400.
      //
      if (corNgsild.contextError == false)
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Context",
                "unable to parse JSON-LD context");
      return true;
    }

    //
    // § 13.1 (ETSI 050_04): "Implementations may also create new
    // @context entries through references to other @contexts (using
    // @context arrays). When a referenced @context is not yet stored,
    // the broker downloads it and adds it as a Cached @context."
    //
    // corLdContextFromTree just-downloaded each URL element of the
    // @context array as kind=Implicit; promote those to Cached so a
    // subsequent GET ?details=true reports the spec-mandated kind.
    // Inline-object elements stay Implicit (they have no URL — they
    // can't be Cached per definition).
    //
    if (atContextP->type == CorArray)
    {
      for (CorNode* el = atContextP->value.head; el != NULL; el = el->next)
      {
        if (el->type != CorString) continue;
        CorLdContext* refP = corLdCacheLookup(el->value.s);
        if (refP != NULL && refP->kind == CorLdKindImplicit && refP->url != NULL)
        {
          refP->kind = CorLdKindCached;
          if (db.contextSave != NULL && refP->body != NULL)
            db.contextSave(refP->url, refP->url, DB_CONTEXT_KIND_CACHED, refP->body);
        }
      }
    }

    //
    // Assign broker-minted id and preserve the raw body for later GETs.
    //
    char* id = corLdIdGenerate(storeP);
    if (id == NULL)
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "id generation failed");
      return true;
    }
    contextP->id   = id;
    contextP->kind = CorLdKindHosted;

    int   bodyLen = corJsonFastRenderSize(bodyP) + 1;
    char* bodyBuf = (char*) corAlloc(storeP, bodyLen);
    if (bodyBuf != NULL)
    {
      corJsonFastRender(bodyP, bodyBuf);
      contextP->body = bodyBuf;
    }

    //
    // Persist (only mongoc plugin implements this; corDB leaves it NULL).
    //
    if (db.contextSave != NULL && contextP->body != NULL)
    {
      if (db.contextSave(id, NULL, DB_CONTEXT_KIND_HOSTED, contextP->body) != DB_OK)
      {
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error storing the @context");
        return true;
      }
    }

    corLdCacheInsert(contextP);

    location = id;
  }
  else if (urlP != NULL)
  {
    //
    // CACHED — broker downloads the URL and caches.
    //
    if (urlP->type != CorString || urlP->value.s[0] == '\0')
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value",
              "'url' must be a non-empty string");
      return true;
    }

    const char* url = urlP->value.s;

    //
    // If already in cache (as Implicit): upgrade to Cached per § 13.1.
    // Otherwise download. Either way, location = url.
    //
    CorLdContext* existingP = corLdCacheLookup(url);

    if (existingP == NULL)
    {
      existingP = corLdContextFromUrl(url, storeP);

      if (existingP == NULL)
      {
        ldError(504, LD_ERROR_LD_CONTEXT_NOT_AVAILABLE, "Context Not Available",
                "unable to retrieve @context from '%s'", url);
        return true;
      }
    }

    // Upgrade kind to Cached (idempotent if already Cached/Hosted).
    if (existingP->kind == CorLdKindImplicit)
      existingP->kind = CorLdKindCached;

    //
    // Persist. body was captured at download time (or by an earlier POST).
    //
    if (db.contextSave != NULL && existingP->body != NULL)
      db.contextSave(url, url, DB_CONTEXT_KIND_CACHED, existingP->body);

    location = url;
  }
  else
  {
    // § 13.2.4: "If the payload is incorrect, an error of type
    // InvalidRequest shall be raised." A body that's a JSON object but
    // carries neither '@context' nor 'url' is structurally wrong, not
    // bad data — InvalidRequest is the right type per ETSI 050_02_01.
    ldError(400, LD_ERROR_INVALID_REQUEST, "Invalid Request",
            "payload must contain either '@context' (Hosted) or 'url' (Cached)");
    return true;
  }

  //
  // 201 Created + Location
  //
  corRest.out.httpStatusCode = 201;

  //
  // Build "/ngsi-ld/v1/jsonldContexts/<id>" in the request arena.
  //
  static const char prefix[] = "/ngsi-ld/v1/jsonldContexts/";
  int   locLen = sizeof(prefix) - 1 + strlen(location) + 1;
  char* locBuf = (char*) corAlloc(&corRest.kalloc, locLen);
  if (locBuf != NULL)
  {
    strcpy(locBuf, prefix);
    strcat(locBuf, location);

    corRestOutHeaderAdd("Location", locBuf);
  }

  return true;
}
