#ifndef TEMPORAL_MONGOC_TROEMONGOCINIT_H_
#define TEMPORAL_MONGOC_TROEMONGOCINIT_H_

//
// FILE            troeMongocInit.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <mongoc/mongoc.h>                                // mongoc_client_t, mongoc_collection_t

#include "db/Tenant.h"                                    // Tenant



// -----------------------------------------------------------------------------
//
// troeMongocInit - the client pool, and the default tenant's database set up (a start waits for the
// server, --troeConnectTimeout)
//
extern int troeMongocInit(void);



// -----------------------------------------------------------------------------
//
// troeMongocClose -
//
extern void troeMongocClose(void);



// -----------------------------------------------------------------------------
//
// TroeMongocConn - a client of the pool and the tenant's two collections, for the length of one call
//
typedef struct TroeMongocConn
{
  mongoc_client_t*      clientP;
  mongoc_collection_t*  attrsP;        // the attribute instances (time-series)
  mongoc_collection_t*  entitiesP;     // the entity events
  const char*           dbName;
} TroeMongocConn;



// -----------------------------------------------------------------------------
//
// troeMongocConnGet - a client and the tenant's collections, its database set up on its first use;
// false: the database could not be set up (the log says why)
//
extern bool troeMongocConnGet(Tenant* tenantP, TroeMongocConn* cP);



// -----------------------------------------------------------------------------
//
// troeMongocConnRelease -
//
extern void troeMongocConnRelease(TroeMongocConn* cP);



// -----------------------------------------------------------------------------
//
// troeMongocTenantDrop - TroeDriver.tenantDrop: the tenant's history database dropped (never the
// default tenant's)
//
extern int troeMongocTenantDrop(Tenant* tenantP);



#if COR_FEATURE_HEALTH
// -----------------------------------------------------------------------------
//
// troeMongocPing - TroeDriver.ping, for the health port: a ping on a client of its own
//
extern int troeMongocPing(int timeoutMs);
#endif

#endif  // TEMPORAL_MONGOC_TROEMONGOCINIT_H_
