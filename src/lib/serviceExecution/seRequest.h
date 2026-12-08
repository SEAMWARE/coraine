#ifndef SRC_LIB_SERVICEEXECUTION_SEREQUEST_H_
#define SRC_LIB_SERVICEEXECUTION_SEREQUEST_H_

//
// FILE            seRequest.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The request's own parts that Service Execution reads - a header, a URL parameter.
//
// SE_PARAM_* - Service Execution's URL parameters, registered by the broker (corRestParamExtAdd).
// The broker's own URL parameters are not NGSI-LD's: their bits are corRest's extension field, a 64 apart from
// NGSI-LD's LD_PARAM_*. The broker's are taken from the top, an API plugin's (corNgsiV2's mq, coords) from bit 0:
// ddsSync 63 (bridgeServiceSync.h), the admin plugin 62 (adminRegister.c) and 61 (the bridge inventory,
// adminBridgeInventory.h), the executor's reportTo 60, GET /entities' page position 59 (getEntities.h), and these
// three, 56-58: the three filters of GET /services share one - they are allowed on that route only, and together.
// A bit another table already has in the field is refused at start-up (corRest names both).
//
#define SE_PARAM_INCLUDE_SERVICES  (1ULL << 56)   // GET /entities, /entities/{id}
#define SE_PARAM_SERVICE_DETAILS   (1ULL << 57)   // GET /entities, /entities/{id}
#define SE_PARAM_SERVICES_QUERY    (1ULL << 58)   // GET /services: entityId, serviceName, executionStatus
#define SE_PARAM_REPORT_TO         (1ULL << 60)   // /ngsi-ld/ex/v1/executor: reportTo - where another broker wants its reports



// -----------------------------------------------------------------------------
//
// seRequestHeader - a request header's value, NULL if absent (case-insensitive)
//
extern const char* seRequestHeader(const char* key);



// -----------------------------------------------------------------------------
//
// seRequestParam - a URL parameter's value, NULL if absent
//
extern const char* seRequestParam(const char* key);

#endif  // SRC_LIB_SERVICEEXECUTION_SEREQUEST_H_
