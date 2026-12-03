//
// FILE            troeMongocInit.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The client pool, the tenants' history databases and their collections.
//
// A tenant's history is a database of its own, as its current state is: the default tenant's is
// --troeName ("corh"), every other tenant's <troeName>-<tenant>. It is set up on the tenant's first
// use - the default tenant's at the start, so a server that cannot be reached or refuses shows then:
//
//   attrs     TIME-SERIES: timeField t (the instance's modifiedAt), metaField meta { e, a } (the
//             entity id and the attribute name) - one series per attribute of an entity, granularity
//             minutes. Index { meta.e, meta.a, t }: every read is one entity's, or one attribute's of it.
//             MongoDB adds { meta, t } (meta_1_t_1) itself, and it is dropped: no read here uses it, and its upkeep
//             costs MongoDB's inserts 18-39 % of their time. MongoDB reopens a series' bucket with it after a
//             restart; without it, a restart starts a new bucket of every series (doc/performance.md)
//   entities  a document per entity event (created, replaced, deleted). Index { e, at }
//
#include <stdbool.h>                                      // bool
#include <stdio.h>                                        // snprintf
#include <stdlib.h>                                       // malloc, free
#include <string.h>                                       // strcmp
#include <pthread.h>                                      // pthread_mutex_*
#include <unistd.h>                                       // sleep
#include <time.h>                                         // time
#include <mongoc/mongoc.h>                                // mongoc_*

#include "corLog/corLog.h"                                // COR_E, COR_I, COR_W
#include "corArgs/corArgsSecret.h"                        // corArgsSecret
#include "corBase/corUriPasswordMask.h"                   // corUriPasswordMask

#include "db/Tenant.h"                                    // Tenant, tenant0, tenantList
#include "troe/TroeDriver.h"                              // TROE_OK, TROE_ERR
#include "shared/geoMatch.h"                              // geoMatchInit, geoMatchClose
#include "shared/mongocLog.h"                             // mongocLogInit

#include "temporal/mongoc/troeMongocGlobals.h"            // troeMongoc*
#include "temporal/mongoc/troeMongocWriter.h"             // troeMongocWriterStart, troeMongocWriterStop, troeMongocWriterBarrier
#if COR_FEATURE_DB_INDEXES
#include "temporal/mongoc/troeMongocValueIndexes.h"      // troeMongocValueIndexesInit, troeMongocValueIndexesApply, troeMongocValueIndexesClose
#endif
#include "temporal/mongoc/troeMongocInit.h"               // Own interface




static pthread_mutex_t  tenantMutex = PTHREAD_MUTEX_INITIALIZER;
static char             uriString[1024];



// -----------------------------------------------------------------------------
//
// dbNameFor - a tenant's history database: --troeName, and for a tenant other than the default
// <troeName>-<tenant>, the tenant's name as timescale's (timescalePool.c): every run of characters outside
// a-z 0-9 one '_', none at either end - a snapshot's tenant "-_snap_3" is <troeName>-snap_3. A name with
// nothing left is "_": never the default tenant's database.
//
static void dbNameFor(Tenant* tenantP, char* buf, int bufSize)
{
  const char* base = (troeMongocName != NULL) ? troeMongocName : "corh";

  if ((tenantP == NULL) || (tenantP->name[0] == 0))
  {
    snprintf(buf, bufSize, "%s", base);
    return;
  }

  char suffix[sizeof(((Tenant*) 0)->name)];
  int  q       = 0;
  bool lastSep = true;                                 // leading separators dropped

  for (const char* s = tenantP->name; (*s != 0) && (q < (int) sizeof(suffix) - 1); s++)
  {
    char c = *s;

    if (((c >= 'a') && (c <= 'z')) || ((c >= '0') && (c <= '9')))
    {
      suffix[q++] = c;
      lastSep     = false;
    }
    else if (lastSep == false)
    {
      suffix[q++] = '_';
      lastSep     = true;
    }
  }

  while ((q > 0) && (suffix[q - 1] == '_'))
    --q;
  suffix[q] = 0;

  snprintf(buf, bufSize, "%s-%s", base, (q > 0) ? suffix : "_");
}



// -----------------------------------------------------------------------------
//
// indexCreate - one index of a collection, created if it is not there
//
static bool indexCreate(mongoc_collection_t* collP, const bson_t* keysP, const char* name)
{
  bson_t opts;
  bson_init(&opts);
  BSON_APPEND_UTF8(&opts, "name", name);

  mongoc_index_model_t* modelP = mongoc_index_model_new(keysP, &opts);
  bson_error_t          error;
  bool                  ok     = mongoc_collection_create_indexes_with_opts(collP, &modelP, 1, NULL, NULL, &error);

  if (ok == false)
    COR_E("mongoc TRoE: index %s of %s: %s", name, mongoc_collection_get_name(collP), error.message);

  mongoc_index_model_destroy(modelP);
  bson_destroy(&opts);
  return ok;
}



// -----------------------------------------------------------------------------
//
// tenantDbSetup - the collections of a history database and their indexes; true when they are there
//
// The time-series collection is created explicitly - an insert would create a plain one. One that is
// there already is taken as it is (MongoDB answers NamespaceExists, 48).
//
static bool tenantDbSetup(const char* dbName)
{
  mongoc_client_t*    clientP = mongoc_client_pool_pop(troeMongocPoolP);
  mongoc_database_t*  dbP     = mongoc_client_get_database(clientP, dbName);
  bson_error_t        error;
  bool                ok      = true;

  bson_t opts;
  bson_t ts;
  bson_init(&opts);
  BSON_APPEND_DOCUMENT_BEGIN(&opts, "timeseries", &ts);
  BSON_APPEND_UTF8(&ts, "timeField",   "t");
  BSON_APPEND_UTF8(&ts, "metaField",   "meta");
  BSON_APPEND_UTF8(&ts, "granularity", "minutes");
  bson_append_document_end(&opts, &ts);

  mongoc_collection_t* collP = mongoc_database_create_collection(dbP, TROE_MONGOC_ATTRS, &opts, &error);
  bson_destroy(&opts);

  if (collP != NULL)
    mongoc_collection_destroy(collP);
  else if (error.code != 48)                          // NamespaceExists
  {
    COR_E("mongoc TRoE: db '%s': the time-series collection '%s' cannot be created: %s", dbName, TROE_MONGOC_ATTRS, error.message);
    ok = false;
  }

  if (ok == true)
  {
    mongoc_collection_t* attrsP    = mongoc_client_get_collection(clientP, dbName, TROE_MONGOC_ATTRS);
    mongoc_collection_t* entitiesP = mongoc_client_get_collection(clientP, dbName, TROE_MONGOC_ENTITIES);
    bson_t               keys;

    bson_init(&keys);
    BSON_APPEND_INT32(&keys, "meta.e", 1);
    BSON_APPEND_INT32(&keys, "meta.a", 1);
    BSON_APPEND_INT32(&keys, "t",      1);
    ok = indexCreate(attrsP, &keys, "e_a_t");
    bson_destroy(&keys);

    //
    // MongoDB's own { meta, t }, dropped - in a collection made now and in one an earlier coraine made.
    // Not there (27, IndexNotFound): dropped before. A drop that fails otherwise leaves it, and the history works.
    //
    if (mongoc_collection_drop_index_with_opts(attrsP, "meta_1_t_1", NULL, &error) == false)
    {
      if (error.code != 27)
        COR_W("mongoc TRoE: db '%s': index meta_1_t_1 of %s not dropped: %s", dbName, TROE_MONGOC_ATTRS, error.message);
    }
    else
      COR_I("mongoc TRoE: db '%s': index meta_1_t_1 of %s dropped", dbName, TROE_MONGOC_ATTRS);

    bson_init(&keys);
    BSON_APPEND_INT32(&keys, "e",  1);
    BSON_APPEND_INT32(&keys, "at", 1);
    ok = indexCreate(entitiesP, &keys, "e_at") && ok;
    bson_destroy(&keys);

    mongoc_collection_destroy(attrsP);
    mongoc_collection_destroy(entitiesP);
  }

  mongoc_database_destroy(dbP);
  mongoc_client_pool_push(troeMongocPoolP, clientP);

  return ok;
}



// -----------------------------------------------------------------------------
//
// troeMongocTenantGet -
//
TroeMongocTenant* troeMongocTenantGet(Tenant* tenantP)
{
  if (tenantP == NULL)
    tenantP = &tenant0;

  TroeMongocTenant* mtP = (TroeMongocTenant*) tenantP->troePoolP;

  if (mtP != NULL)
    return mtP;

  pthread_mutex_lock(&tenantMutex);

  mtP = (TroeMongocTenant*) tenantP->troePoolP;
  if (mtP == NULL)
  {
    char dbName[128];

    dbNameFor(tenantP, dbName, sizeof(dbName));

    if (tenantDbSetup(dbName) == true)
    {
#if COR_FEATURE_DB_INDEXES
      troeMongocValueIndexesApply(tenantP, dbName);     // its declared indexes; an index that would refuse arrays reported
#endif
      mtP = (TroeMongocTenant*) calloc(1, sizeof(TroeMongocTenant));
      if (mtP != NULL)
      {
        snprintf(mtP->dbName, sizeof(mtP->dbName), "%s", dbName);

        if (troeMongocWriterStart(mtP) == TROE_OK)
          tenantP->troePoolP = mtP;
        else
        {
          free(mtP);
          mtP = NULL;
        }
      }
    }
  }

  pthread_mutex_unlock(&tenantMutex);
  return mtP;
}



// -----------------------------------------------------------------------------
//
// troeMongocConnGet -
//
bool troeMongocConnGet(Tenant* tenantP, TroeMongocConn* cP)
{
  TroeMongocTenant* mtP = troeMongocTenantGet(tenantP);

  if (mtP == NULL)
    return false;

  troeMongocWriterBarrier(mtP);
  return troeMongocConnOpen(mtP, cP);
}



// -----------------------------------------------------------------------------
//
// troeMongocConnOpen -
//
bool troeMongocConnOpen(TroeMongocTenant* mtP, TroeMongocConn* cP)
{
  cP->clientP   = mongoc_client_pool_pop(troeMongocPoolP);
  cP->attrsP    = mongoc_client_get_collection(cP->clientP, mtP->dbName, TROE_MONGOC_ATTRS);
  cP->entitiesP = mongoc_client_get_collection(cP->clientP, mtP->dbName, TROE_MONGOC_ENTITIES);
  cP->dbName    = mtP->dbName;

  return true;
}



// -----------------------------------------------------------------------------
//
// troeMongocConnRelease -
//
void troeMongocConnRelease(TroeMongocConn* cP)
{
  if (cP->attrsP != NULL)
    mongoc_collection_destroy(cP->attrsP);
  if (cP->entitiesP != NULL)
    mongoc_collection_destroy(cP->entitiesP);
  if (cP->clientP != NULL)
    mongoc_client_pool_push(troeMongocPoolP, cP->clientP);

  cP->attrsP    = NULL;
  cP->entitiesP = NULL;
  cP->clientP   = NULL;
}



// -----------------------------------------------------------------------------
//
// troeMongocTenantDrop -
//
int troeMongocTenantDrop(Tenant* tenantP)
{
  if ((tenantP == NULL) || (tenantP->name[0] == 0))   // never the default tenant's - the live broker's history
    return TROE_OK;

  pthread_mutex_lock(&tenantMutex);

  char dbName[128];
  dbNameFor(tenantP, dbName, sizeof(dbName));

  if (tenantP->troePoolP != NULL)
  {
    troeMongocWriterStop((TroeMongocTenant*) tenantP->troePoolP);
    free(tenantP->troePoolP);
    tenantP->troePoolP = NULL;
  }

  mongoc_client_t*   clientP = mongoc_client_pool_pop(troeMongocPoolP);
  mongoc_database_t* dbP     = mongoc_client_get_database(clientP, dbName);
  bson_error_t       error;

  if (mongoc_database_drop_with_opts(dbP, NULL, &error) == false)
    COR_E("mongoc TRoE: dropping db '%s': %s", dbName, error.message);

  mongoc_database_destroy(dbP);
  mongoc_client_pool_push(troeMongocPoolP, clientP);

  pthread_mutex_unlock(&tenantMutex);
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// serverPing - is the server there
//
static bool serverPing(mongoc_client_t* clientP, bson_error_t* errorP)
{
  bson_t ping;
  bson_t reply;

  bson_init(&ping);
  BSON_APPEND_INT32(&ping, "ping", 1);

  bool ok = mongoc_client_command_simple(clientP, "admin", &ping, NULL, &reply, errorP);

  bson_destroy(&ping);
  bson_destroy(&reply);

  return ok;
}



// -----------------------------------------------------------------------------
//
// troeMongocInit -
//
int troeMongocInit(void)
{
  corArgsSecret("--troePwd");                         // never shown: GET /admin/config masks them
  corArgsSecret("--troeURI");                         // a URI may carry user:password

  mongoc_init();
  mongocLogInit();                                    // the driver's errors and warnings through corLog, nothing else
  geoMatchInit();                                     // q and the geo-query are evaluated here (troeMongocRead.c)

  if (troeMongocURI != NULL)
    snprintf(uriString, sizeof(uriString), "%s", troeMongocURI);
  else if ((troeMongocUser != NULL) && (troeMongocPwd != NULL))
    snprintf(uriString, sizeof(uriString), "mongodb://%s:%s@%s:%u", troeMongocUser, troeMongocPwd, troeMongocHost, troeMongocPort);
  else
    snprintf(uriString, sizeof(uriString), "mongodb://%s:%u", troeMongocHost, troeMongocPort);

  char uriShown[1024];
  corUriPasswordMask(uriString, uriShown, sizeof(uriShown));

  bson_error_t  error;
  mongoc_uri_t* uriP = mongoc_uri_new_with_error(uriString, &error);

  if (uriP == NULL)
  {
    COR_E("mongoc TRoE: invalid URI '%s': %s", uriShown, error.message);
    return TROE_ERR;
  }

  //
  // An operation waits 2 s for a server it cannot reach: a writer finds the server down in that time, and
  // holds the history while it tries again; a read fails. A start waits longer - --troeConnectTimeout, below
  //
  mongoc_uri_set_option_as_int32(uriP, MONGOC_URI_SERVERSELECTIONTIMEOUTMS, 2000);
  mongoc_uri_set_appname(uriP, "coraine-troe");

  troeMongocPoolP = mongoc_client_pool_new(uriP);
  mongoc_uri_destroy(uriP);

  if (troeMongocPoolP == NULL)
  {
    COR_E("mongoc TRoE: the client pool cannot be created ('%s')", uriShown);
    return TROE_ERR;
  }

  //
  // A server that is not there yet - started with the broker, restarting - is waited for, --troeConnectTimeout
  //
  mongoc_client_t* clientP = mongoc_client_pool_pop(troeMongocPoolP);
  time_t           endAt   = time(NULL) + troeMongocConnectTimeout;
  bool             ok;

  bool             told    = false;

  while (((ok = serverPing(clientP, &error)) == false) && (time(NULL) < endAt))
  {
    if (told == false)                                // each try waits 2 s for the server
    {
      COR_W("mongoc TRoE: the history database cannot be reached - trying again every 2 s, for %d s (--troeConnectTimeout)", troeMongocConnectTimeout);
      told = true;
    }
  }

  mongoc_client_pool_push(troeMongocPoolP, clientP);

  if (ok == false)
  {
    COR_E("mongoc TRoE: failed to initialise the default-tenant database (%d s, --troeConnectTimeout) - %s cannot be reached: %s", troeMongocConnectTimeout, uriShown, error.message);
    return TROE_ERR;
  }

#if COR_FEATURE_DB_INDEXES
  if (troeMongocValueIndexesInit() != 0)              // --troeValueIndexes, the admin API's: before the default tenant applies them
    return TROE_ERR;
#endif

  if (troeMongocTenantGet(&tenant0) == NULL)
  {
    COR_E("mongoc TRoE: the default tenant's history database cannot be set up");
    return TROE_ERR;
  }

  COR_I("mongoc TRoE: ready (%s, base db '%s')", uriShown, (troeMongocName != NULL) ? troeMongocName : "corh");
  return TROE_OK;
}



#if COR_FEATURE_HEALTH
// -----------------------------------------------------------------------------
//
// pingClientP - the ping's own client, single-threaded: the health port's pinger only
//
// Not one of the pool: under load every pooled client can be out, and the ping would measure the load
// instead of whether the server is there. After a failure it is destroyed and the next ping makes a new
// one (a single-threaded client waits 5 s before it tries a server that failed again).
//
static mongoc_client_t* pingClientP = NULL;



// -----------------------------------------------------------------------------
//
// troeMongocPing -
//
int troeMongocPing(int timeoutMs)
{
  if (pingClientP == NULL)
  {
    bson_error_t  error;
    mongoc_uri_t* uriP = mongoc_uri_new_with_error(uriString, &error);

    if (uriP == NULL)
      return TROE_ERR;

    mongoc_uri_set_option_as_int32(uriP, MONGOC_URI_SERVERSELECTIONTIMEOUTMS, timeoutMs);
    mongoc_uri_set_option_as_int32(uriP, MONGOC_URI_CONNECTTIMEOUTMS,         timeoutMs);
    mongoc_uri_set_option_as_int32(uriP, MONGOC_URI_SOCKETTIMEOUTMS,          timeoutMs);

    pingClientP = mongoc_client_new_from_uri(uriP);
    mongoc_uri_destroy(uriP);

    if (pingClientP == NULL)
      return TROE_ERR;
  }

  bson_error_t error;

  if (serverPing(pingClientP, &error) == false)
  {
    mongoc_client_destroy(pingClientP);
    pingClientP = NULL;
    return TROE_ERR;
  }

  return TROE_OK;
}
#endif



// -----------------------------------------------------------------------------
//
// troeMongocClose -
//
void troeMongocClose(void)
{
#if COR_FEATURE_HEALTH
  if (pingClientP != NULL)
  {
    mongoc_client_destroy(pingClientP);
    pingClientP = NULL;
  }
#endif

  pthread_mutex_lock(&tenantMutex);

  //
  // The writers first write what they hold
  //
  if (tenant0.troePoolP != NULL)
  {
    troeMongocWriterStop((TroeMongocTenant*) tenant0.troePoolP);
    free(tenant0.troePoolP);
    tenant0.troePoolP = NULL;
  }

  for (Tenant* tP = tenantList; tP != NULL; tP = tP->next)
  {
    if (tP->troePoolP != NULL)
    {
      troeMongocWriterStop((TroeMongocTenant*) tP->troePoolP);
      free(tP->troePoolP);
      tP->troePoolP = NULL;
    }
  }

  pthread_mutex_unlock(&tenantMutex);

#if COR_FEATURE_DB_INDEXES
  troeMongocValueIndexesClose();
#endif

  if (troeMongocPoolP != NULL)
  {
    mongoc_client_pool_destroy(troeMongocPoolP);
    troeMongocPoolP = NULL;
  }

  geoMatchClose();
}
