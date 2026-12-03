#ifndef TEMPORAL_MONGOC_TROEMONGOCWRITE_H_
#define TEMPORAL_MONGOC_TROEMONGOCWRITE_H_

//
// FILE            troeMongocWrite.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdint.h>                                       // int64_t
#include <bson/bson.h>                                    // bson_t

#include "corTree/CorNode.h"                              // CorNode
#include "troe/TroeDriver.h"                              // TroeEvent

#include "temporal/mongoc/troeMongocDoc.h"                // TroeMongocInst
#include "temporal/mongoc/troeMongocInit.h"               // TroeMongocConn



// -----------------------------------------------------------------------------
//
// TroeMongocDocs - the documents of a write, for the two collections
//
typedef struct TroeMongocDocs
{
  bson_t**  attrV;
  int       attrN;
  int       attrMax;
  bson_t**  entityV;
  int       entityN;
  int       entityMax;
  bool      oom;
  bool      tObserved;   // the tenant's layout (TroeMongocTenant) - set before the first troeMongocDocsAttrAdd
} TroeMongocDocs;



// -----------------------------------------------------------------------------
//
// troeMongocDocsAttrAdd / troeMongocDocsEntityAdd - a document of the instance / an entity event added
//
extern void troeMongocDocsAttrAdd(TroeMongocDocs* dP, const TroeMongocInst* iP);
extern void troeMongocDocsEntityAdd(TroeMongocDocs* dP, const char* entityId, CorNode* typeP, const char* entityType, int64_t atNs, const char* op);



// -----------------------------------------------------------------------------
//
// troeMongocDocsWrite - the documents inserted (unordered, a bulk per collection) and freed; TROE_OK / TROE_ERR
//
extern int troeMongocDocsWrite(TroeMongocConn* cP, TroeMongocDocs* dP);



// -----------------------------------------------------------------------------
//
// troeMongocDocsFree -
//
extern void troeMongocDocsFree(TroeMongocDocs* dP);



// -----------------------------------------------------------------------------
//
// troeMongocEventList - TroeDriver.eventList: a request's events recorded, before it returns
//
extern int troeMongocEventList(const TroeEvent* listHead, int count);



// -----------------------------------------------------------------------------
//
// troeMongocHistoryImport - TroeDriver.historyImport: an import's batch (coraine-import), written whole or,
// when the history has one of its instances already, not at all (TROE_ERR)
//
extern int troeMongocHistoryImport(const TroeEvent* listHead, int count);

#endif  // TEMPORAL_MONGOC_TROEMONGOCWRITE_H_
