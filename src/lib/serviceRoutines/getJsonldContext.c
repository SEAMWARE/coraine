//
// FILE            getJsonldContext.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /ngsi-ld/v1/jsonldContexts/{contextId} — Retrieve JSON-LD Context.
// TS 104-175 § 13.4.
//
// {contextId} is the context URL (URL-encoded in the path; the REST layer
// decodes it into corRest.in.wildcard[0]). Response is the raw JSON-LD body
// as received at download time.
//
// Lazy-reload: if the entry isn't in the in-memory cache (LRU eviction
// under churn), fall back to the persisted "coraine" DB and reinstate it
// before responding. Lets persisted Hosted/Cached survive eviction.
//

#include <stddef.h>                                    // NULL
#include <stdio.h>                                     // snprintf
#include <string.h>                                    // strlen, memcpy
#include <time.h>                                      // gmtime_r, struct tm

#include "corRest/CorRestState.h"                        // corRest
#include "corRest/corRestOutHeader.h"                    // corRestOutHeaderAdd
#include "corJson/CorJson.h"                           // CorJson
#include "corTree/corTreeBuilder.h"                    // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corJson/corJsonCreate.h"                     // corJsonCreate
#include "corJson/corJsonParse.h"                      // corJsonParse
#include "corTree/corTreeLookup.h"                     // corTreeLookup
#include "corAlloc/corAlloc.h"                         // corAlloc
#include "corAlloc/corAllocStrdup.h"                   // corAllocStrdup
#include "corAlloc/CorAlloc.h"                           // CorAlloc
#include "corJsonld/CorLdContext.h"                      // CorLdContext, CorLdContextKind
#include "corJsonld/CorLdContextCache.h"                 // CorLdContextCache
#include "corJsonld/corLdCache.h"                        // corLdCacheLookup, corLdCacheInsert
#include "corJsonld/corLdContextParse.h"                 // corLdContextFromObject, corLdContextFromTree
#include "corJsonld/corLdUrlResolve.h"                   // corLdUrlResolve
#include "corJsonld/corLdDownload.h"                     // corLdContextFromUrl, corLdIsCoreContextUrl
#include "corJsonld/corLdInit.h"                         // corLdCoreContext
#include "corNgsild/corNgsild.h"                         // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/CorNgsild.h"                         // ldBrokerHttpEndpoint

#include "db/DbDriver.h"                               // db, DB_OK, DB_CONTEXT_KIND_*

#include "startup/startupContext.h"                       // startupContextFromDb
#include "serviceRoutines/getJsonldContext.h"          // Own interface



// -----------------------------------------------------------------------------
//
// kindString - NGSI-LD § 13.1 kind name
//
static const char* kindString(CorLdContextKind k)
{
  switch (k)
  {
    case CorLdKindHosted:   return "Hosted";
    case CorLdKindCached:   return "Cached";
    case CorLdKindImplicit: return "ImplicitlyCreated";
  }
  return "ImplicitlyCreated";
}



// -----------------------------------------------------------------------------
//
// epochToIso - render a unix-epoch (seconds, with optional fractional ms)
// as an ISO 8601 DateTime string in UTC. Buffer lives in corRest.kalloc.
// § 13.3.5 createdAt / lastUsage are DateTime strings (parseable by
// ETSI's `Parse Ngsild Date`), not Unix timestamps.
//
static char* epochToIso(double t)
{
  time_t   secs = (time_t) t;
  struct tm tm;
  gmtime_r(&secs, &tm);
  char* buf = (char*) corAlloc(&corRest.kalloc, 80);
  snprintf(buf, 80, "%04d-%02d-%02dT%02d:%02d:%02d.000Z",
           tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_sec);
  return buf;
}



// -----------------------------------------------------------------------------
//
// corLdCacheGet - internal accessor in corJsonld/corLdInit.c (cache allocator)
//
extern CorLdContextCache* corLdCacheGet(void);



// -----------------------------------------------------------------------------
//
// contextUrl - the URL of a stored @context, as details=true says it and ?core= puts it first in the array:
//   - Cached:  the URL the broker downloaded it from (contextP->url)
//   - Hosted / ImplicitlyCreated: the URL where the broker serves it - from --httpEndpoint when set, else a
//     server-relative path
//
static const char* contextUrl(CorLdContext* contextP, const char* localId)
{
  if (contextP->url != NULL)
    return contextP->url;

  const char* prefix    = "/ngsi-ld/v1/jsonldContexts/";
  const char* base      = (ldBrokerHttpEndpoint != NULL) ? ldBrokerHttpEndpoint : "";
  int         baseLen   = strlen(base);
  int         prefixLen = sizeof("/ngsi-ld/v1/jsonldContexts/") - 1;
  int         idLen     = strlen(localId);
  char*       buf       = (char*) corAlloc(&corRest.kalloc, baseLen + prefixLen + idLen + 1);

  if (buf == NULL)
    return NULL;

  memcpy(buf, base, baseLen);
  memcpy(buf + baseLen, prefix, prefixLen);
  memcpy(buf + baseLen + prefixLen, localId, idLen);
  buf[baseLen + prefixLen + idLen] = 0;

  return buf;
}



// -----------------------------------------------------------------------------
//
// coreUrl - the location of the core @context of NGSI-LD <major.minor>: https://uri.etsi.org/ngsi-ld/v1/ngsi-ld-core-context-v<core>.jsonld
//
// The version asked, also when it is not the broker's core: the array is the client's to use. A core URL of another
// version in an @context is recognised as core and its mappings skipped (corJsonld), so the array expands as the
// user @context and the broker's own core.
//
static char* coreUrl(const char* core)
{
  const char* prefix    = "https://uri.etsi.org/ngsi-ld/v1/ngsi-ld-core-context-v";
  int         prefixLen = sizeof("https://uri.etsi.org/ngsi-ld/v1/ngsi-ld-core-context-v") - 1;
  int         coreLen   = strlen(core);
  int         suffixLen = sizeof(".jsonld") - 1;
  char*       buf       = (char*) corAlloc(&corRest.kalloc, prefixLen + coreLen + suffixLen + 1);

  if (buf == NULL)
    return NULL;

  memcpy(buf, prefix, prefixLen);
  memcpy(buf + prefixLen, core, coreLen);
  memcpy(buf + prefixLen + coreLen, ".jsonld", suffixLen + 1);

  return buf;
}



// -----------------------------------------------------------------------------
//
// getJsonldContext -
//
bool getJsonldContext(void)
{
  const char* contextId = corRest.in.wildcard[0];

  if (contextId == NULL || contextId[0] == '\0')
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Missing URL Component", "context id is missing");
    return true;
  }

  // TS 104 175 13.4.4: details and core both present - BadRequest (details=false too: "present")
  if (corNgsild.detailsSet && (corNgsild.core != NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid request", "'details' and 'core' cannot be combined");
    return true;
  }

  //
  // Any recognised core URL (configured / unversioned / older version)
  // refers to THE core entry — the older versions are ignored stubs for
  // expansion, but the admin API serves the one core (ETSI 051_09 GETs
  // the core's metadata via an older-version URL).
  //
  if (corLdIsCoreContextUrl(contextId))
  {
    CorLdContext* coreP = corLdCoreContext();
    if (coreP != NULL && coreP->url != NULL)
      contextId = coreP->url;
  }

  CorLdContext* contextP = corLdCacheLookup(contextId);

  if (contextP == NULL)
  {
    // Lazy-reload from persistent storage (Hosted/Cached only — Implicit
    // is never persisted).
    int dbResult;

    contextP = startupContextFromDb(contextId, &dbResult);

    if ((contextP == NULL) && (dbResult != DB_OK) && (dbResult != DB_NOT_FOUND))
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving the @context '%s'", contextId);
      return true;
    }
  }

  if (contextP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "@context not found",
            "JSON-LD context '%s' not found", contextId);
    return true;
  }

  // § 13.4.4 / § 13.3.5: ?details=true returns metadata about the
  // @context (URL, localId, kind, createdAt, ...) instead of the body
  // itself.
  //
  // URL field semantics:
  //   - Cached:  the URL the broker downloaded from (stored as contextP->url).
  //   - Hosted / ImplicitlyCreated: the URL where the broker serves the
  //     context. Built from --httpEndpoint when set, otherwise as a
  //     server-relative path (the test fixtures only require a non-empty
  //     string).
  const char* localId = (contextP->id != NULL) ? contextP->id : contextId;

  // TS 104 175 13.4.4: ?core=<major.minor> - an @context that is an array of two reference URLs: the original location
  // of the requested user @context and the location of the core @context. For every kind, Cached too (this rule comes
  // before the one that refuses a Cached context's body).
  if (corNgsild.core != NULL)
  {
    const char* userUrl = contextUrl(contextP, localId);
    char*       core    = coreUrl(corNgsild.core);

    if ((userUrl == NULL) || (core == NULL))
    {
      ldError(500, LD_ERROR_INTERNAL_ERROR, "Out of memory", "allocating the @context array");
      return true;
    }

    CorNode* bodyP  = corTreeObject(corRest.kallocP, NULL);
    CorNode* arrayP = corTreeArray(corRest.kallocP, "@context");

    corTreeChildAdd(arrayP, corTreeString(corRest.kallocP, NULL, (char*) userUrl));
    corTreeChildAdd(arrayP, corTreeString(corRest.kallocP, NULL, core));
    corTreeChildAdd(bodyP, arrayP);

    // Not an NGSI-LD document: no render hook (compaction, sysAttrs), served as a JSON Object, as the body is
    corNgsild.rawResponse      = true;
    corRest.out.responseTree   = bodyP;
    corRest.out.httpStatusCode = 200;
    return true;
  }

  if (corNgsild.details)
  {
    const char* urlOut = contextUrl(contextP, localId);

    CorNode* meta = corTreeObject(corRest.kallocP, NULL);
    corTreeChildAdd(meta, corTreeString(corRest.kallocP, "URL", (char*) urlOut));
    corTreeChildAdd(meta, corTreeString(corRest.kallocP, "localId", (char*) localId));
    corTreeChildAdd(meta, corTreeString(corRest.kallocP, "kind", (char*) kindString(contextP->kind)));
    corTreeChildAdd(meta, corTreeString(corRest.kallocP, "createdAt", epochToIso(contextP->createdAt)));
    corTreeChildAdd(meta, corTreeString(corRest.kallocP, "lastUsage", epochToIso(contextP->usedAt)));

    // Bypass the JSON-LD render hook — its ldStripSysAttrs would otherwise
    // remove the createdAt / modifiedAt members we just put in. The
    // jsonldContext metadata response is not an Entity / NGSI-LD document.
    corNgsild.rawResponse      = true;
    corRest.out.responseTree   = meta;
    corRest.out.httpStatusCode = 200;
    return true;
  }

  // § 13.4.4: details=false (or absent) — return the @context body for
  // Hosted / ImplicitlyCreated; OperationNotSupported for Cached.
  if (contextP->kind == CorLdKindCached)
  {
    ldError(422, "https://uri.etsi.org/ngsi-ld/errors/OperationNotSupported",
            "Operation Not Supported",
            "@context '%s' is of kind 'Cached'; only metadata (?details=true) is available",
            contextId);
    return true;
  }

  if (contextP->body == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "@context not found",
            "JSON-LD context '%s' body not available", contextId);
    return true;
  }

  corRest.out.payload     = contextP->body;
  corRest.out.payloadSize = strlen(contextP->body);
  // TS 104-176 § 10.3.3.1 / § 13.4: served as a JSON Object — application/json,
  // not application/ld+json. The body is a JSON-LD context document
  // syntactically but the spec's response type column is "JSON Object",
  // and the ETSI test fixtures pin application/json.
  corRest.out.contentType = (char*) corMimeString(CorMimeJson);

  // A volatile context is a broker-internal, ephemeral Link target whose URL
  // can change across a reap + re-host: tell the fetcher not to store it
  // (Cache-Control: no-store). It is content-addressed and shared across all
  // requests carrying the same inline @context, so it is NOT dropped here —
  // the sliding-TTL reaper retires it once it stops being used.
  if (contextP->volatileCtx)
    corRestOutHeaderAdd("Cache-Control", "no-store");

  corRest.out.httpStatusCode = 200;
  return true;
}
