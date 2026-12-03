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
// TroeMongocTenant - what Tenant.troePoolP holds once the tenant's database is set up
//
typedef struct TroeMongocTenant
{
  char   dbName[128];
  void*  writerP;                      // its writers (troeMongocWriter.c), NULL: --troeWriters 0
  bool   tObserved;                    // t is the instance's observedAt (layout 2), else its modifiedAt (troeMongocInit.c)
} TroeMongocTenant;



// -----------------------------------------------------------------------------
//
// troeMongocTenantGet - the tenant's database set up on its first use, and its writers started; NULL: it could
// not be (the log says why)
//
extern TroeMongocTenant* troeMongocTenantGet(Tenant* tenantP);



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
  bool                  tObserved;     // the tenant's layout (TroeMongocTenant)
} TroeMongocConn;



// -----------------------------------------------------------------------------
//
// troeMongocConnGet - a client and the tenant's collections, its database set up on its first use, once the
// history its writers hold is written (a read finds every write answered before it); false: the database could
// not be set up (the log says why)
//
extern bool troeMongocConnGet(Tenant* tenantP, TroeMongocConn* cP);



// -----------------------------------------------------------------------------
//
// troeMongocConnOpen - a client and the tenant's collections - the writers' own, no waiting
//
extern bool troeMongocConnOpen(TroeMongocTenant* mtP, TroeMongocConn* cP);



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
