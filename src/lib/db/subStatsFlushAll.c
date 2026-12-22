//
// FILE            subStatsFlushAll.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                   // NULL
#include <stdint.h>                                   // uint64_t

#include "corNgsild/LdSubCache.h"                      // LdSubCache
#include "corNgsild/LdPernotCache.h"                   // LdPernotCache
#include "corNgsild/LdRegCache.h"                      // LdRegCache
#include "corNgsild/ldSubStatsFlush.h"                 // ldSubStatsFlush, ldPernotStatsFlush, ldRegStatsFlush

#include "db/DbDriver.h"                              // db (DbDriver)
#include "db/Tenant.h"                                // tenant0, tenantList
#include "db/snapshotTenant.h"                        // snapshotTenantsVisit

#include "db/subStatsFlushAll.h"                 // Own interface



// -----------------------------------------------------------------------------
//
// dbFlushAdapter - bridges DbDriver's Tenant*-taking signature to the
// corNgsild-side generic (void*) one.
//
static int dbFlushAdapter(void*        tenantP,
                          const char*  subId,
                          int          deltaSent,
                          int          deltaFailed,
                          uint64_t     lastNotification,
                          uint64_t     lastSuccess,
                          uint64_t     lastFailure)
{
  if (db.subscriptionStatsFlush == NULL)
    return -1;
  return db.subscriptionStatsFlush((Tenant*) tenantP, subId,
                                   deltaSent, deltaFailed,
                                   lastNotification, lastSuccess, lastFailure);
}



// -----------------------------------------------------------------------------
//
// regFlushAdapter - the same for a registration's counters (db.registrationStatsFlush)
//
static int regFlushAdapter(void* tenantP, const char* regId, int deltaSent, int deltaFailed, uint64_t lastNotification, uint64_t lastSuccess, uint64_t lastFailure)
{
  if (db.registrationStatsFlush == NULL)
    return -1;
  return db.registrationStatsFlush((Tenant*) tenantP, regId, deltaSent, deltaFailed, lastNotification, lastSuccess, lastFailure);
}



// -----------------------------------------------------------------------------
//
// tenantStatsFlush - one tenant's caches
//
static void tenantStatsFlush(Tenant* tP, void* arg)
{
  (void) arg;

  if (tP->subCacheP != NULL)
    ldSubStatsFlush(tP, (LdSubCache*) tP->subCacheP, dbFlushAdapter);

  if (tP->regSubCacheP != NULL)
    ldSubStatsFlush(tP, (LdSubCache*) tP->regSubCacheP, dbFlushAdapter);

  if (tP->pernotCacheP != NULL)
    ldPernotStatsFlush(tP, (LdPernotCache*) tP->pernotCacheP, dbFlushAdapter);

  if (tP->regCacheP != NULL)
    ldRegStatsFlush(tP, (LdRegCache*) tP->regCacheP, regFlushAdapter);
}



// -----------------------------------------------------------------------------
//
// subStatsFlushAll -
//
void subStatsFlushAll(void)
{
  for (Tenant* tP = &tenant0;
       tP != NULL;
       tP = (tP == &tenant0) ? __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE) : tP->next)
  {
    tenantStatsFlush(tP, NULL);
#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
    snapshotTenantsVisit(tP, tenantStatsFlush, NULL);   // the subscriptions on its Snapshots
#endif
  }
}
