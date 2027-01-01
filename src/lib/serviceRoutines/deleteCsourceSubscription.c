//
// FILE            deleteCsourceSubscription.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/v1/csourceSubscriptions/{id}  (NGSI-LD § 12.4.6)
//
#include <stddef.h>                                  // NULL

#include "corRest/CorRestState.h"                      // corRest

#include "corNgsild/corNgsild.h"                       // ldError, corNgsild
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldSubCache.h"                     // ldSubCacheItemRemove, ldSubCacheItemLookup

#include "db/DbDriver.h"                             // db, DB_OK
#include "db/Tenant.h"                               // Tenant

#if COR_FEATURE_SSE
#include "sse/sse.h"                                 // sseForget
#endif
#include "serviceRoutines/deleteCsourceSubscription.h" // Own interface



bool deleteCsourceSubscription(void)
{
  const char* subId = corRest.in.wildcard[0];

  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  LdSubCache* cacheP  = (LdSubCache*) tenantP->regSubCacheP;

  // No reg fanout here — the existence-check Lookup + Remove are a single
  // read-modify-write on the CSR-sub cache, so hold the wrlock across both.
  ldSubCacheWrLock(cacheP);
  if (cacheP == NULL || ldSubCacheItemLookup(cacheP, subId) == NULL)
  {
    ldSubCacheUnlock(cacheP);
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Subscription not found",
            "CSR subscription '%s' not found", subId);
    return true;
  }

  // The database first: still stored, it would be back with the next start
  int r = (db.subscriptionDelete != NULL) ? db.subscriptionDelete(tenantP, subId) : DB_OK;

  if ((r != DB_OK) && (r != DB_NOT_FOUND))
  {
    ldSubCacheUnlock(cacheP);
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error deleting CSR subscription '%s'", subId);
    return true;
  }

  ldSubCacheItemRemove(cacheP, subId);
  ldSubCacheUnlock(cacheP);

#if COR_FEATURE_SSE
  sseForget(tenantP, subId, true);                   // a subscription on its event stream: the stream ends
#endif

  corRest.out.httpStatusCode = 204;
  return true;
}
