#ifndef TEMPORAL_MONGOC_TROEMONGOCREAD_H_
#define TEMPORAL_MONGOC_TROEMONGOCREAD_H_

//
// FILE            troeMongocRead.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "corTree/CorNode.h"                              // CorNode

#include "db/Tenant.h"                                    // Tenant
#include "troe/TroeDriver.h"                              // TroeQueryFilter, TroeRangeInfo



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalRetrieve - TroeDriver.entityTemporalRetrieve (§ 11.3.2)
//
extern int troeMongocEntityTemporalRetrieve(Tenant* tenantP, const char* entityId, TroeQueryFilter* fP, CorNode** resultPP, TroeRangeInfo* rangeOut);



// -----------------------------------------------------------------------------
//
// troeMongocEntityTemporalQuery - TroeDriver.entityTemporalQuery (§ 11.3.3)
//
extern int troeMongocEntityTemporalQuery(Tenant* tenantP, TroeQueryFilter* fP, CorNode** resultPP, TroeRangeInfo* rangeOut);

#endif  // TEMPORAL_MONGOC_TROEMONGOCREAD_H_
