#ifndef SRC_PLUGINS_TEMPORAL_MONGOC_TROEMONGOCVALUEINDEXES_H_
#define SRC_PLUGINS_TEMPORAL_MONGOC_TROEMONGOCVALUEINDEXES_H_

//
// FILE            troeMongocValueIndexes.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "corTree/CorNode.h"                         // CorNode

#include "db/Tenant.h"                               // Tenant



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexesInit - --troeValueIndexes's declarations, then the admin API's: before any tenant's
// history is opened. 0, or -1 (the log says why)
//
extern int troeMongocValueIndexesInit(void);



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexesClose -
//
extern void troeMongocValueIndexesClose(void);



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexesApply - a tenant's history just opened: its declared indexes created, the stale ones
// dropped, an index on a field that may hold an array reported
//
extern void troeMongocValueIndexesApply(Tenant* tenantP, const char* dbName);



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexList, troeMongocValueIndexAdd, troeMongocValueIndexDelete - TroeDriver.indexList, indexAdd,
// indexDelete (/admin/troeIndexes)
//
extern int troeMongocValueIndexList(CorNode** arrayPP);
extern int troeMongocValueIndexAdd(const char* attr, const char* type, const char* tenant, CorNode** declPP, char* errorText, int errorTextLen);
extern int troeMongocValueIndexDelete(const char* id, char* errorText, int errorTextLen);

#endif  // SRC_PLUGINS_TEMPORAL_MONGOC_TROEMONGOCVALUEINDEXES_H_
