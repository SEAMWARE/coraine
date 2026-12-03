#ifndef TEMPORAL_MONGOC_TROEMONGOCTIMEPOINT_H_
#define TEMPORAL_MONGOC_TROEMONGOCTIMEPOINT_H_

//
// FILE            troeMongocTimepoint.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdint.h>                                       // uint64_t

#include "corTree/CorNode.h"                              // CorNode
#include "db/Tenant.h"                                    // Tenant
#include "db/DbQueryFilter.h"                             // DbQueryFilter



// -----------------------------------------------------------------------------
//
// troeMongocTimepointRetrieve - TroeDriver.entityAtRetrieve: the entity as it was at atNs, in the store's
// model; TROE_NOT_FOUND: it did not exist then
//
extern int troeMongocTimepointRetrieve(Tenant* tenantP, const char* entityId, uint64_t atNs, int axis, CorNode** entityPP);



// -----------------------------------------------------------------------------
//
// troeMongocTimepointQuery - TroeDriver.entityAtQuery: the entities as they were at atNs that match the query,
// in the store's model, paged
//
extern int troeMongocTimepointQuery(Tenant* tenantP, DbQueryFilter* filterP, uint64_t atNs, int axis, CorNode** arrayPP);

#endif  // TEMPORAL_MONGOC_TROEMONGOCTIMEPOINT_H_
