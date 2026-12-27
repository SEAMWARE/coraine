//
// FILE            mongocRegister.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <string.h>                                    // memset

#include "corNgsild/LdSubCache.h"                       // LdSubCacheItem
#include "db/DbDriver.h"                               // DbDriver
#include "db/DbQueryFilter.h"                          // DbQueryFilter
#include "shared/geoMatch.h"                           // geoMatch, geoMatchInit, csrGeoMatchOverlap, csrGeoMatchExact

#include "currentState/mongoc/mongocGlobals.h"                      // mongocArgV
#include "currentState/mongoc/mongocInit.h"                         // mongocInit
#include "currentState/mongoc/mongocClose.h"                        // mongocClose
#include "currentState/mongoc/mongocEntityCreate.h"                 // mongocEntityCreate
#include "currentState/mongoc/mongocEntityBulkCreate.h"             // mongocEntityBulkCreate
#include "currentState/mongoc/mongocEntityBulkUpdate.h"             // mongocEntityBulkUpdate
#include "currentState/mongoc/mongocEntityBulkMerge.h"              // mongocEntityBulkMerge
#include "currentState/mongoc/mongocEntityBulkDelete.h"             // mongocEntityBulkDelete
#include "currentState/mongoc/mongocEntityRetrieve.h"               // mongocEntityRetrieve
#include "currentState/mongoc/mongocEntityTypes.h"                  // mongocEntityTypes
#include "currentState/mongoc/mongocEntityQuery.h"                  // mongocEntityQuery
#include "currentState/mongoc/mongocEntityDelete.h"                 // mongocEntityDelete
#include "currentState/mongoc/mongocEntityMerge.h"                  // mongocEntityMerge
#include "currentState/mongoc/mongocEntityReplace.h"                // mongocEntityReplace
#include "currentState/mongoc/mongocEntityAttrsSet.h"               // mongocEntityAttrsSet
#include "currentState/mongoc/mongocTypeList.h"                     // mongocTypeList
#include "currentState/mongoc/mongocAttrList.h"                     // mongocAttrList
#include "currentState/mongoc/mongocContext.h"                      // mongocContext*
#include "currentState/mongoc/mongocHaWatch.h"                   // mongocHaWatchStart
#include "currentState/mongoc/mongocTenantSetup.h"                  // mongocTenantSetup
#include "currentState/mongoc/mongocVersion.h"                     // mongocVersionInfo
#if COR_FEATURE_HEALTH
#include "currentState/mongoc/mongocPing.h"                        // mongocPing
#endif
#if COR_FEATURE_SUBSCRIPTIONS
#include "currentState/mongoc/mongocSubscriptionCreate.h"           // mongocSubscriptionCreate
#include "currentState/mongoc/mongocSubscriptionRetrieve.h"         // mongocSubscriptionRetrieve
#include "currentState/mongoc/mongocSubscriptionQuery.h"            // mongocSubscriptionQuery
#include "currentState/mongoc/mongocSubscriptionUpdate.h"           // mongocSubscriptionUpdate
#include "currentState/mongoc/mongocSubscriptionReplace.h"          // mongocSubscriptionReplace
#include "currentState/mongoc/mongocSubscriptionDelete.h"           // mongocSubscriptionDelete
#include "currentState/mongoc/mongocSubscriptionStatsFlush.h"       // mongocSubscriptionStatsFlush, mongocRegistrationStatsFlush
#endif
#if COR_FEATURE_REGISTRATIONS
#include "currentState/mongoc/mongocRegistrationCreate.h"           // mongocRegistrationCreate
#include "currentState/mongoc/mongocRegistrationRetrieve.h"         // mongocRegistrationRetrieve
#include "currentState/mongoc/mongocRegistrationQuery.h"            // mongocRegistrationQuery
#include "currentState/mongoc/mongocRegistrationUpdate.h"           // mongocRegistrationUpdate
#include "currentState/mongoc/mongocRegistrationDelete.h"           // mongocRegistrationDelete
#endif
#include "currentState/mongoc/mongocHaMember.h"                     // mongocHaMemberPut, ...
#include "currentState/mongoc/mongocDoc.h"                          // mongocDocCreate, ...
#include "currentState/mongoc/mongocSnapshotCreate.h"               // mongocSnapshotCreate
#include "currentState/mongoc/mongocSnapshotQuery.h"                // mongocSnapshotQuery
#include "currentState/mongoc/mongocSnapshotUpdate.h"               // mongocSnapshotUpdate
#include "currentState/mongoc/mongocSnapshotDelete.h"               // mongocSnapshotDelete
#include "currentState/mongoc/mongocTenantDrop.h"                   // mongocTenantDrop
#include "currentState/mongoc/mongocTenantRelease.h"                // mongocTenantRelease
#if COR_FEATURE_DB_INDEXES && COR_FEATURE_Q_PREFILTER
#include "currentState/mongoc/mongocIndexes.h"                     // mongocIndexList, mongocIndexAdd, mongocIndexDelete
#endif
#include "shared/dbPluginAbi.h"                          // dbPluginAbiBrokerCheck



// -----------------------------------------------------------------------------
//
// mongocGeoMatchCb - generic geo match callback
//
static bool mongocGeoMatchCb(CorNode* entityP, LdGeoRel* geoRel, const char* geometry,
                              const char* coordinates, const char* geoproperty)
{
  DbQueryFilter filter;

  memset(&filter, 0, sizeof(filter));
  filter.geoRel       = geoRel;
  filter.geometry      = (char*) geometry;
  filter.coordinates   = (char*) coordinates;
  filter.geoproperty   = (char*) geoproperty;

  return geoMatch(entityP, &filter, NULL);
}



// -----------------------------------------------------------------------------
//
// dbRegister -
//
void dbRegister(DbDriver* driverP)
{
  dbPluginAbiBrokerCheck("DB");                     // exits on a broker built against another interface

  driverP->alias           = "mongoc";
  driverP->version         = MONGOC_PLUGIN_VERSION;
  driverP->args            = mongocArgV;
  driverP->init            = mongocInit;
  driverP->close           = mongocClose;
  driverP->entityCreate     = mongocEntityCreate;
  driverP->entityBulkCreate = mongocEntityBulkCreate;
  driverP->entityBulkUpdate = mongocEntityBulkUpdate;
  driverP->entityBulkRetrieve     = mongocEntityBulkRetrieve;
  driverP->entityBulkChangesApply = mongocEntityBulkChangesApply;
  driverP->entityBulkDelete = mongocEntityBulkDelete;
  driverP->entityRetrieve  = mongocEntityRetrieve;
  driverP->entityTypes     = mongocEntityTypes;
  driverP->entityAttrRetrieve = mongocEntityAttrRetrieve;
  driverP->entityQuery     = mongocEntityQuery;
  driverP->entityDelete    = mongocEntityDelete;
  driverP->entityChangesApply = mongocEntityChangesApply;
  driverP->entityChangesApplyIf = mongocEntityChangesApplyIf;
  driverP->entityReplace   = mongocEntityReplace;
  driverP->entityAttrsSet  = mongocEntityAttrsSet;
  driverP->typeList        = mongocTypeList;
  driverP->attrList        = mongocAttrList;
  driverP->tenantSetup     = mongocTenantSetup;
  driverP->haWatchStart    = mongocHaWatchStart;
#if COR_FEATURE_HA_PEERS
  driverP->haMemberPut     = mongocHaMemberPut;
  driverP->haMemberList    = mongocHaMemberList;
  driverP->haMemberDelete  = mongocHaMemberDelete;
#endif
  driverP->versionInfo     = mongocVersionInfo;
#if COR_FEATURE_DB_INDEXES && COR_FEATURE_Q_PREFILTER
  driverP->indexList       = mongocIndexList;
  driverP->indexAdd        = mongocIndexAdd;
  driverP->indexDelete     = mongocIndexDelete;
#endif

  //
  // With COR_FEATURE_SUBSCRIPTIONS off these sources leave the plugin build
  // (CMakeLists.txt) and the slots stay NULL - the driver-slot convention for
  // "this driver does not do that". Nothing calls them: the routes that would
  // are answered by corNotInThisBuild before any driver is reached.
  //
#if COR_FEATURE_SUBSCRIPTIONS
  driverP->subscriptionCreate    = mongocSubscriptionCreate;
  driverP->subscriptionRetrieve  = mongocSubscriptionRetrieve;
  driverP->subscriptionQuery     = mongocSubscriptionQuery;
  driverP->subscriptionUpdate    = mongocSubscriptionUpdate;
  driverP->subscriptionReplace   = mongocSubscriptionReplace;
  driverP->subscriptionDelete    = mongocSubscriptionDelete;
  driverP->subscriptionStatsFlush = mongocSubscriptionStatsFlush;
  driverP->registrationStatsFlush = mongocRegistrationStatsFlush;
#endif
  driverP->geoMatchFunc          = mongocGeoMatchCb;
  driverP->csrGeoMatchFunc       = csrGeoMatchOverlap;
  driverP->csrGeoMatchExactFunc  = csrGeoMatchExact;

  //
  // With COR_FEATURE_REGISTRATIONS off these five sources leave the plugin build
  // (CMakeLists.txt) and the slots stay NULL - the driver-slot convention for
  // "this driver does not do that". Nothing calls them: the routes that would
  // are answered by corNotInThisBuild before any driver is reached.
  //
#if COR_FEATURE_REGISTRATIONS
  driverP->registrationCreate    = mongocRegistrationCreate;
  driverP->registrationRetrieve  = mongocRegistrationRetrieve;
  driverP->registrationQuery     = mongocRegistrationQuery;
  driverP->registrationUpdate    = mongocRegistrationUpdate;
  driverP->registrationDelete    = mongocRegistrationDelete;
#endif

  driverP->docCreate             = mongocDocCreate;
  driverP->docRetrieve           = mongocDocRetrieve;
  driverP->docQuery              = mongocDocQuery;
  driverP->docReplace            = mongocDocReplace;
  driverP->docDelete             = mongocDocDelete;

  driverP->snapshotCreate        = mongocSnapshotCreate;
  driverP->snapshotQuery         = mongocSnapshotQuery;
  driverP->snapshotUpdate        = mongocSnapshotUpdate;
  driverP->snapshotDelete        = mongocSnapshotDelete;
  driverP->tenantDrop            = mongocTenantDrop;
  driverP->tenantRelease         = mongocTenantRelease;

  driverP->contextSave           = mongocContextSave;
  driverP->contextDelete         = mongocContextDelete;
  driverP->contextList           = mongocContextList;
  driverP->contextGet            = mongocContextGet;

#if COR_FEATURE_HEALTH
  driverP->ping                  = mongocPing;     // the health port's pinger (src/app/coraine/health.h)
#endif
}
