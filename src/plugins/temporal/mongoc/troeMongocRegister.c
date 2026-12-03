//
// FILE            troeMongocRegister.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Plugin entry point - --troe mongoc: the temporal history in MongoDB, its attribute instances in a
// time-series collection (troeMongocInit.c)
//
#define PLUGIN_VERSION "0.1.0"

#include <stddef.h>                                       // NULL

#include "troe/TroeDriver.h"                              // TroeDriver
#include "shared/dbPluginAbi.h"                           // dbPluginAbiBrokerCheck

#if COR_FEATURE_DB_INDEXES
#include "temporal/mongoc/troeMongocValueIndexes.h"      // troeMongocValueIndexList, troeMongocValueIndexAdd, troeMongocValueIndexDelete
#endif
#include "temporal/mongoc/troeMongocGlobals.h"            // troeMongocArgV
#include "temporal/mongoc/troeMongocInit.h"               // troeMongocInit, troeMongocClose, troeMongocTenantDrop, troeMongocPing
#include "temporal/mongoc/troeMongocWrite.h"              // troeMongocEventList
#include "temporal/mongoc/troeMongocWriter.h"             // troeMongocHistoryStatus
#include "temporal/mongoc/troeMongocRead.h"               // troeMongocEntityTemporalRetrieve, troeMongocEntityTemporalQuery
#if COR_FEATURE_TIMEPOINT
#include "temporal/mongoc/troeMongocTimepoint.h"          // troeMongocTimepointRetrieve
#endif
#include "temporal/mongoc/troeMongocHistoryWrite.h"       // troeMongocEntityTemporal*



// -----------------------------------------------------------------------------
//
// troeRegister -
//
// The events of a request go to the tenant's writers (eventList - after the response, or before it,
// --troeSync); every read and Temporal API write waits for what they hold first. An import's batch by historyImport: refused whole when an instance is there already.
//
void troeRegister(TroeDriver* driverP)
{
  dbPluginAbiBrokerCheck("TRoE");                     // exits on a broker built against another interface

  driverP->alias                        = "mongoc";
  driverP->version                      = PLUGIN_VERSION;
  driverP->args                         = troeMongocArgV;
  driverP->init                         = troeMongocInit;
  driverP->close                        = troeMongocClose;
  driverP->tenantSetup                  = NULL;       // a tenant's database is set up on its first use
  driverP->tenantDrop                   = troeMongocTenantDrop;
  driverP->migrate                      = NULL;
  driverP->entityEvent                  = NULL;
  driverP->attrEvent                    = NULL;
  driverP->eventList                    = troeMongocEventList;
  driverP->historyImport                = troeMongocHistoryImport;   // an instance already there refuses the batch
  driverP->entityTemporalQuery          = troeMongocEntityTemporalQuery;
  driverP->entityTemporalRetrieve       = troeMongocEntityTemporalRetrieve;
  driverP->entityTemporalDelete         = troeMongocEntityTemporalDelete;
  driverP->entityTemporalAttrDelete     = troeMongocEntityTemporalAttrDelete;
  driverP->entityTemporalCreate         = troeMongocEntityTemporalCreate;
  driverP->entityTemporalAttrsAdd       = troeMongocEntityTemporalAttrsAdd;
  driverP->entityTemporalInstanceModify = troeMongocEntityTemporalInstanceModify;
  driverP->entityTemporalInstanceDelete = troeMongocEntityTemporalInstanceDelete;
  driverP->versionInfo                  = NULL;
  driverP->dumpInfo                     = NULL;
  driverP->historyStatus                = troeMongocHistoryStatus;  // the health report: recording, held, lost
#if COR_FEATURE_TIMEPOINT
  driverP->entityAtRetrieve             = troeMongocTimepointRetrieve;   // the timepoint retrieve
  driverP->entityAtQuery                = troeMongocTimepointQuery;      // the timepoint query
#endif
#if COR_FEATURE_DB_INDEXES
  driverP->indexList                    = troeMongocValueIndexList;     // /admin/troeIndexes
  driverP->indexAdd                     = troeMongocValueIndexAdd;
  driverP->indexDelete                  = troeMongocValueIndexDelete;
#endif
#if COR_FEATURE_HEALTH
  driverP->ping                         = troeMongocPing;   // the health port's pinger
#endif
}
