#ifndef TEMPORAL_MONGOC_TROEMONGOCHISTORYWRITE_H_
#define TEMPORAL_MONGOC_TROEMONGOCHISTORYWRITE_H_

//
// FILE            troeMongocHistoryWrite.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                      // bool

#include "corTree/CorNode.h"                              // CorNode
#include "db/Tenant.h"                                    // Tenant



// -----------------------------------------------------------------------------
//
// The temporal API's writes (§ 5.6.11 - § 5.6.16) - TroeDriver's entityTemporal*
//
extern int troeMongocEntityTemporalCreate(Tenant* tenantP, CorNode* rootP);
extern int troeMongocEntityTemporalAttrsAdd(Tenant* tenantP, const char* entityId, CorNode* rootP);
extern int troeMongocEntityTemporalDelete(Tenant* tenantP, const char* entityId);
extern int troeMongocEntityTemporalAttrDelete(Tenant* tenantP, const char* entityId, const char* attrName, const char* datasetId, bool deleteAll);
extern int troeMongocEntityTemporalInstanceModify(Tenant* tenantP, const char* entityId, const char* attrName, const char* instanceId, CorNode* rootP);
extern int troeMongocEntityTemporalInstanceDelete(Tenant* tenantP, const char* entityId, const char* attrName, const char* instanceId);

#endif  // TEMPORAL_MONGOC_TROEMONGOCHISTORYWRITE_H_
