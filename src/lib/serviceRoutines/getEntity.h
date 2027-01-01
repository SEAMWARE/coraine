#ifndef GET_ENTITY_H
#define GET_ENTITY_H

//
// FILE            getEntity.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdbool.h>                              // bool

#include "corAlloc/CorAlloc.h"                     // CorAlloc
#include "corTree/CorNode.h"                       // CorNode
#include "db/Tenant.h"                             // Tenant
#include "corNgsild/LdTypeExpr.h"                  // LdTypeExpr
#include "serviceRoutines/entityMapBuild.h"        // RetrieveMap



// -----------------------------------------------------------------------------
//
// getEntity -
//
extern bool getEntity(void);



// -----------------------------------------------------------------------------
//
// apiAttrToStorageWrap - an entity a Context Source answered or notified (API shape, expanded) in storage shape:
// each attribute under its datasetId ("@none" when it has none) - "speed": {"@none": {type, value}}
//
extern void apiAttrToStorageWrap(CorNode* entityP, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// DistRetrieveErr - exclusive-source failure carried out of
// distributedRetrieveOne so the caller chooses how to react (502 for a
// top-level retrieve, "link unfollowed" for a join).
//
typedef struct DistRetrieveErr
{
  int          status;          // 0 = ok; 504 = single-source timeout, 502 = other single-source failure
  bool         noEndpoint;      // true: exclusive registration had no endpoint
  const char*  upstreamDetail;  // upstream error detail, or NULL
  const char*  regId;           // failing registration id
  int          upstreamCode;    // upstream status that triggered the 502, or 0
  bool         storeFailed;     // true (status 500): the local store could not say whether it has a part - nothing was forwarded
} DistRetrieveErr;



// -----------------------------------------------------------------------------
//
// distributedRetrieveOne - § 10.4.2.4 single-entity distributed assemble
// (local + type-matched registrations, merged per § 8.5.3). See the
// implementation in getEntity.c for the full contract.
//
extern CorNode* distributedRetrieveOne(const char* entityId, char** typeV, LdTypeExpr* typeExpr, Tenant* tP,
                                      bool wholeForward, bool* matchedP, DistRetrieveErr* errP, RetrieveMap* rmP,
                                      const char* skipRegId);

#endif  // GET_ENTITY_H
