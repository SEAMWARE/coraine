//
// FILE            tenant.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <ctype.h>                                       // tolower
#include <stdint.h>                                      // uint32_t
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // malloc
#include <string.h>                                      // strcmp, strncpy, snprintf
#include <strings.h>                             // strcasecmp
#include <pthread.h>                                     // pthread_mutex_t

#include "corRest/corRestWait.h"                          // corRestMutexLock
#include "corBase/corMemory.h"                           // corMalloc
#include "corBase/corCrc32c.h"                           // corCrc32c
#include "corLog/corLog.h"                               // COR_I
#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/corAllocStrdup.h"                     // corAllocStrdup
#include "corRest/CorRestState.h"                          // corRest
#include "corNgsild/CorNgsild.h"                           // corNgsild
#include "corNgsild/ldExpandParams.h"                     // ldExpandParams
#include "corNgsild/ldParamsValidate.h"                   // ldParamsValidate
#include "corNgsild/ldError.h"                            // ldError
#include "corNgsild/LdProblem.h"                          // LD_ERROR_NONEXISTENT_TENANT
#include "corNgsild/LdOp.h"                               // LdOpCreateEntity

#include "corNgsild/LdSubCache.h"                         // LdSubCache
#include "corNgsild/ldSubCache.h"                         // ldSubCacheCreate, ldSubCacheItemAdd, ldSubRunStateSave/Apply
#include "corNgsild/LdPernotCache.h"                      // LdPernotCache
#include "corNgsild/ldPernotCache.h"                      // ldPernotCacheCreate
#include "corNgsild/LdEntityMap.h"                         // LdEntityMapStore
#include "corNgsild/ldEntityMap.h"                         // ldEntityMapStoreCreate, ldEntityMapRequestHeader
#include "corNgsild/LdSnapshotCache.h"                     // ldSnapshotCacheCreate, ldSnapshotCacheItemAdd, ldSnapshotCacheItemDelete
#include "db/snapshotTenant.h"                            // snapshotTenantCreate, snapshotTenantDestroy
#include "corNgsild/LdRegCache.h"                          // LdRegCache
#include "corNgsild/ldRegCache.h"                         // ldRegCacheCreate, ldRegCacheItemAdd, ldRegRunStateCarry
#include "corTree/corTreeLookup.h"                       // corTreeLookup

#include "db/DbDriver.h"                                // db
#include "db/Tenant.h"                                   // Own interface



// -----------------------------------------------------------------------------
//
// Module state
//
static char     dbPrefix[128];
Tenant          tenant0;
Tenant*         tenantList = NULL;

// Serialises tenant CREATION - see tenantGetOrCreate
static pthread_mutex_t tenantMutex = PTHREAD_MUTEX_INITIALIZER;

// The reserved names (tenantReserve) - lowercased; appended to under tenantMutex, read lock-free
static char reservedV[TENANT_RESERVED_MAX][64];
static int  reservedN = 0;



// -----------------------------------------------------------------------------
//
// tenantIsReserved -
//
bool tenantIsReserved(const char* name)
{
  if ((name == NULL) || (name[0] == 0))
    return false;

  int n = __atomic_load_n(&reservedN, __ATOMIC_ACQUIRE);

  for (int ix = 0; ix < n; ix++)
  {
    if (strcasecmp(reservedV[ix], name) == 0)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// tenantIsData -
//
bool tenantIsData(Tenant* tP)
{
  return (tP != NULL) && (tP->reserved == false) && (tP->liveTenantP == NULL);
}



// -----------------------------------------------------------------------------
//
// tenantDataVisit -
//
void tenantDataVisit(void (*fn)(const char* name, void* ctx), void* ctx)
{
  fn("", ctx);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
  {
    if (tenantIsData(tP) == true)
      fn(tP->name, ctx);
  }
}



// -----------------------------------------------------------------------------
//
// tenantUnreserve -
//
void tenantUnreserve(const char* name)
{
  corRestMutexLock(&tenantMutex);

  int kept = 0;
  for (int ix = 0; ix < reservedN; ix++)
  {
    if (strcasecmp(reservedV[ix], name) == 0)
      continue;
    if (kept != ix)
      memcpy(reservedV[kept], reservedV[ix], sizeof(reservedV[0]));
    ++kept;
  }
  __atomic_store_n(&reservedN, kept, __ATOMIC_RELEASE);

  pthread_mutex_unlock(&tenantMutex);
}



// -----------------------------------------------------------------------------
//
// tenantNameValid - see Tenant.h
//
bool tenantNameValid(const char* name, char* why, int whySize)
{
  int len = strlen(name);
  int max = tenantNameMaxLen();

  if (len > max)
  {
    snprintf(why, whySize, "tenant name too long: '%s' - at most %d characters", name, max);
    return false;
  }

  for (int ix = 0; ix < len; ix++)
  {
    char c = name[ix];

    if (((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_'))
      continue;

    snprintf(why, whySize, "invalid tenant name: '%s' - letters, digits and '_' only", name);
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// tenantReservedValid - see Tenant.h
//
bool tenantReservedValid(void)
{
  bool ok = true;
  int  n  = __atomic_load_n(&reservedN, __ATOMIC_ACQUIRE);
  char why[160];

  for (int ix = 0; ix < n; ix++)
  {
    if (tenantNameValid(reservedV[ix], why, sizeof(why)) == false)
    {
      COR_E("tenant: the reserved tenant '%s' does not fit the database name prefix - %s", reservedV[ix], why);
      ok = false;
    }
  }

  return ok;
}



// -----------------------------------------------------------------------------
//
// tenantNameMaxLen - see Tenant.h
//
int tenantNameMaxLen(void)
{
  int max = 63 - (int) strlen(dbPrefix) - (int) (sizeof(TENANT_RESERVED_DB_MARK) - 1) - (int) (sizeof("-_snap_ffffffff") - 1);

  if (max > (int) sizeof(tenant0.name) - 1)
    max = sizeof(tenant0.name) - 1;

  return max;
}



// -----------------------------------------------------------------------------
//
// tenantReserve -
//
bool tenantReserve(const char* name)
{
  char why[160];

  if ((name == NULL) || (name[0] == 0) || (strlen(name) >= sizeof(reservedV[0])))
    return false;

  if (tenantNameValid(name, why, sizeof(why)) == false)
  {
    COR_E("tenant: '%s' cannot be reserved - %s", name, why);
    return false;
  }

  corRestMutexLock(&tenantMutex);

  if (tenantIsReserved(name) == true)
  {
    pthread_mutex_unlock(&tenantMutex);
    return true;
  }

  Tenant* tP = tenantLookup(name);

  if ((tP != NULL) || (reservedN >= TENANT_RESERVED_MAX))
  {
    pthread_mutex_unlock(&tenantMutex);
    if (tP != NULL)
      COR_E("tenant: '%s' cannot be reserved - an ordinary tenant of that name exists (its data stays where it is)", name);
    else
      COR_E("tenant: '%s' cannot be reserved - %d tenants are reserved already", name, TENANT_RESERVED_MAX);
    return false;
  }

  int ix = reservedN;
  int len = strlen(name);

  for (int i = 0; i < len; i++)
    reservedV[ix][i] = tolower(name[i]);
  reservedV[ix][len] = 0;

  __atomic_store_n(&reservedN, ix + 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&tenantMutex);

  COR_I("tenant: '%s' is a reserved tenant", reservedV[ix]);
  return true;
}



// -----------------------------------------------------------------------------
//
// tenantInit -
//
void tenantInit(const char* prefix)
{
  strncpy(dbPrefix, prefix, sizeof(dbPrefix) - 1);
  dbPrefix[sizeof(dbPrefix) - 1] = 0;

  memset(&tenant0, 0, sizeof(Tenant));
  tenant0.name[0]     = 0;
  strncpy(tenant0.dbName, prefix, sizeof(tenant0.dbName) - 1);
  tenant0.dbName[sizeof(tenant0.dbName) - 1] = 0;
  tenant0.initialized = true;
  tenant0.subCacheP    = ldSubCacheCreate();
  if (tenant0.subCacheP != NULL && db.geoMatchFunc != NULL)
    ((LdSubCache*) tenant0.subCacheP)->geoMatchFunc = db.geoMatchFunc;
  tenant0.pernotCacheP    = ldPernotCacheCreate();
  tenant0.regCacheP       = ldRegCacheCreate();
  if (tenant0.regCacheP != NULL && db.csrGeoMatchFunc != NULL)
    ((LdRegCache*) tenant0.regCacheP)->csrGeoMatchFunc = db.csrGeoMatchFunc;
  tenant0.regSubCacheP    = ldSubCacheCreate();
  tenant0.entityMapStoreP = ldEntityMapStoreCreate();
  tenant0.snapshotCacheP  = ldSnapshotCacheCreate();
  tenant0.next        = NULL;
}



// -----------------------------------------------------------------------------
//
// tenantApiName -
//
const char* tenantApiName(Tenant* tP)
{
  return (tP->liveTenantP != NULL)? tP->liveTenantP->name : tP->name;
}



// -----------------------------------------------------------------------------
//
// tenantHistoryName - see Tenant.h
//
void tenantHistoryName(Tenant* tP, char* out, int maxLen)
{
  static const char hex[] = "0123456789abcdef";
  const char*       name  = tenantApiName(tP);
  int               o     = 0;
  bool              cut   = false;

  for (const unsigned char* p = (const unsigned char*) name; *p != 0; p++)
  {
    if (((*p >= 'a') && (*p <= 'z')) || ((*p >= '0') && (*p <= '9')))
    {
      if (o + 1 > maxLen) { cut = true; break; }
      out[o++] = (char) *p;
    }
    else
    {
      if (o + 4 > maxLen) { cut = true; break; }
      out[o++] = '_';
      out[o++] = 'x';
      out[o++] = hex[*p >> 4];
      out[o++] = hex[*p & 0xF];
    }
  }

  //
  // A Snapshot's own tenant: its internal name is "<live tenant>-_snap_<seq>" - "_snap_<seq>" after the live
  // tenant's part ("snap_<seq>" for the default tenant's snapshot). <seq> is hex: never an 'x' after its '_'.
  //
  if ((cut == false) && (tP->liveTenantP != NULL))
  {
    const char* seq    = tP->name + strlen(tP->liveTenantP->name) + sizeof("-_snap_") - 1;
    int         seqLen = strlen(seq);

    if (o + (int) (sizeof("_snap_") - 1) + seqLen > maxLen)
      cut = true;
    else
    {
      if (o != 0)
        out[o++] = '_';
      memcpy(&out[o], "snap_", sizeof("snap_") - 1);
      o += sizeof("snap_") - 1;
      memcpy(&out[o], seq, seqLen);
      o += seqLen;
    }
  }

  //
  // Too long: cut, then "_h" and 16 hex digits of the whole internal name - two CRC-32Cs with different seeds
  //
  if (cut == true)
  {
    int      len = strlen(tP->name);
    uint32_t h1  = corCrc32c(0,          tP->name, len);
    uint32_t h2  = corCrc32c(0x9E3779B9, tP->name, len);

    if (o > maxLen - 18)
      o = maxLen - 18;

    for (int k = o - 3; k < o; k++)  // never half an escape
    {
      if ((k >= 0) && (out[k] == '_'))
      {
        o = k;
        break;
      }
    }
    snprintf(&out[o], 19, "_h%08x%08x", h1, h2);
    o += 18;
  }

  out[o] = 0;
}



// -----------------------------------------------------------------------------
//
// tenantDbPrefixSet - point the default tenant at the configured DB name
//
// main runs tenantInit() before any DB plugin starts, creating tenant0 and its
// caches with a placeholder prefix. The DB plugin's init then calls this with
// the real database name — binding the default tenant and the multi-tenant
// db-name prefix WITHOUT re-creating the caches (re-running tenantInit would
// orphan them: a startup leak).
//
void tenantDbPrefixSet(const char* prefix)
{
  strncpy(dbPrefix, prefix, sizeof(dbPrefix) - 1);
  dbPrefix[sizeof(dbPrefix) - 1] = 0;

  strncpy(tenant0.dbName, prefix, sizeof(tenant0.dbName) - 1);
  tenant0.dbName[sizeof(tenant0.dbName) - 1] = 0;
}



// -----------------------------------------------------------------------------
//
// tenantLookup - find a tenant by name
//
Tenant* tenantLookup(const char* name)
{
  if (name == NULL || name[0] == 0)
    return &tenant0;

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
  {
    if (strcasecmp(tP->name, name) == 0)
      return tP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// tenantGetOrCreate - find or allocate a new tenant
//
// Double-checked under tenantMutex: the tenant list is prepended to here and
// walked lock-free by every request. Two threads creating the same tenant at the
// same time would otherwise end up with two Tenant structs - two sets of caches,
// only one of them reachable - and a request landing on the losing one would
// find its subscriptions and registrations missing. The HA channel is one such
// thread: a tenant another instance invented is created from its thread.
//
// The lock covers the CREATE only. A reader walking the list concurrently is
// safe as it stands: a new tenant is fully built before it becomes the head, and
// a tenant is never removed from the list.
//
Tenant* tenantGetOrCreate(const char* name)
{
  Tenant* tP = tenantLookup(name);

  if (tP != NULL)
    return tP;

  corRestMutexLock(&tenantMutex);

  // Somebody else may have created it while we were waiting for the lock
  tP = tenantLookup(name);

  if (tP != NULL)
  {
    pthread_mutex_unlock(&tenantMutex);
    return tP;
  }

  //
  // A request's and an import's names were checked (tenantNameValid); a name that is not valid comes from a store:
  // a database made before the rule. Loaded, as its data is the user's, but no request can name it
  //
  char why[160];
  if (tenantNameValid(name, why, sizeof(why)) == false)
    COR_W("tenant: a database of the store holds the tenant '%s' (%s): no request can reach it - rename it in the store", name, why);

  tP = (Tenant*) corMalloc(sizeof(Tenant));
  if (tP == NULL)
  {
    pthread_mutex_unlock(&tenantMutex);
    return NULL;
  }

  memset(tP, 0, sizeof(Tenant));

  // Validate name length: must fit in name[] and dbName[] ("prefix-name", a reserved tenant's "prefix_r-name")
  bool reserved  = tenantIsReserved(name);
  int  nameLen   = strlen(name);
  int  prefixLen = strlen(dbPrefix);
  int  markLen   = reserved ? (int) strlen(TENANT_RESERVED_DB_MARK) : 1;

  if (nameLen >= (int) sizeof(tP->name) || prefixLen + markLen + nameLen >= (int) sizeof(tP->dbName))
  {
    free(tP);
    pthread_mutex_unlock(&tenantMutex);
    return NULL;
  }

  // Lowercase the name
  for (int i = 0; i < nameLen; i++)
    tP->name[i] = tolower(name[i]);
  tP->name[nameLen] = 0;

  // Build DB name: "prefix-tenantname", a reserved tenant's "prefix_r-tenantname" (length already validated above)
  strcpy(tP->dbName, dbPrefix);
  strcat(tP->dbName, reserved ? TENANT_RESERVED_DB_MARK : "-");
  strcat(tP->dbName, tP->name);
  tP->reserved = reserved;

  tP->initialized = false;

  //
  // Set up BEFORE it is published. This used to happen in tenantGet, after the tenant was
  // already in the list, as `if (!initialized) { setup; initialized = true; }` outside any lock:
  // two first writers both ran the setup, a reader could use the tenant before it had run,
  // and tenants created by the HA thread or at mongoc startup never got it at all. Under
  // tenantMutex, and before anyone can see the tenant, it runs exactly once, for every tenant.
  // (corDB's setup creates the tenant's store; mongoc's checks the database's storage format and
  // creates indexes, idempotently.)
  //
  // Before the caches: a setup that fails - a database in a newer storage format than this build
  // knows - leaves no tenant, and nothing to free but the struct.
  //
  if ((db.tenantSetup != NULL) && (db.tenantSetup(tP) != DB_OK))
  {
    COR_E("tenant: the tenant '%s' (db: '%s') could not be set up - not created", tP->name, tP->dbName);
    if (db.tenantRelease != NULL)
      db.tenantRelease(tP);                         // what the setup hung on it before it failed - nobody has seen the tenant
    free(tP);
    pthread_mutex_unlock(&tenantMutex);
    return NULL;
  }

  tP->subCacheP    = ldSubCacheCreate();
  if (tP->subCacheP != NULL && db.geoMatchFunc != NULL)
    ((LdSubCache*) tP->subCacheP)->geoMatchFunc = db.geoMatchFunc;
  tP->pernotCacheP    = ldPernotCacheCreate();
  tP->regCacheP       = ldRegCacheCreate();
  if (tP->regCacheP != NULL && db.csrGeoMatchFunc != NULL)
    ((LdRegCache*) tP->regCacheP)->csrGeoMatchFunc = db.csrGeoMatchFunc;
  tP->regSubCacheP    = ldSubCacheCreate();
  tP->entityMapStoreP = ldEntityMapStoreCreate();
  tP->snapshotCacheP  = ldSnapshotCacheCreate();
  tP->initialized     = true;

  //
  // Prepend to linked list - published with a RELEASE store: tenantLookup walks the list
  // without the mutex, and must see the tenant complete, not just its pointer.
  //
  tP->next = tenantList;
  __atomic_store_n(&tenantList, tP, __ATOMIC_RELEASE);

  COR_I("tenant: created %stenant '%s' (db: '%s')", tP->reserved ? "reserved " : "", tP->name, tP->dbName);

  pthread_mutex_unlock(&tenantMutex);

  return tP;
}



// -----------------------------------------------------------------------------
//
// tenantFromRequest - resolve tenant from NGSILD-Tenant request header
//
Tenant* tenantFromRequest(bool autoCreate)
{
  //
  // Search for NGSILD-Tenant header in the request
  //
  const char* tenantName = NULL;

  for (int i = 0; i < corRest.in.httpHeaderCount; i++)
  {
    if (strcasecmp(corRest.in.httpHeaderV[i].key, "NGSILD-Tenant") == 0)
    {
      tenantName = corRest.in.httpHeaderV[i].value;
      break;
    }
  }

  //
  // No tenant header -- use default tenant
  //
  if (tenantName == NULL || tenantName[0] == 0)
    return &tenant0;

  //
  // A name every store can hold, as a database name of its own (tenantNameValid) - for any request, not only a creation
  //
  char why[160];
  if (tenantNameValid(tenantName, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Tenant", "%s", why);
    return NULL;
  }

  //
  // Look up existing tenant
  //
  Tenant* tP = tenantLookup(tenantName);

  if (tP != NULL)
  {
    // Echo tenant header in response (NGSI-LD spec 6.3.14)
    CorRestKeyValue* hV = corRest.out.headerV;
    int ix = corRest.out.headerCount;
    hV[ix].key   = "NGSILD-Tenant";
    hV[ix].value = tP->name;
    corRest.out.headerCount++;
    return tP;
  }

  //
  // Tenant not found -- created by a creation, 404 for anything else
  //
  if (!autoCreate)
  {
    ldError(404, LD_ERROR_NONEXISTENT_TENANT, "NonexistentTenant", "tenant '%s' does not exist", tenantName);
    return NULL;
  }

  //
  // Auto-create: allocate tenant, set up DB (indexes), mark initialized
  //
  tP = tenantGetOrCreate(tenantName);
  if (tP == NULL)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the database of tenant '%s' could not be set up (the broker's log says why)", tenantName);
    return NULL;
  }

  // (Set up inside tenantGetOrCreate, before it was published - see there)

  // Echo tenant header in response
  CorRestKeyValue* hV = corRest.out.headerV;
  int ix = corRest.out.headerCount;
  hV[ix].key   = "NGSILD-Tenant";
  hV[ix].value = tP->name;
  corRest.out.headerCount++;

  return tP;
}



// -----------------------------------------------------------------------------
//
// creates - does the request create an NGSI-LD object? Only such a request creates its tenant (§ 7.8.2:
// Create Entity, Batch Entity Creation, Create or Update Temporal Evolution of an Entity, Create
// Subscription, Register Context Source, Create Context Source Registration Subscription - and the
// creations of the API's other objects: Snapshot, Service Registration, Combined Service Template,
// Service Execution, EntityMap) - and Batch Entity Upsert: on a tenant that does not exist yet there
// is no Entity to update, so every Entity of it is created (as Create or Update Temporal Evolution, an
// upsert too, is on § 7.8.2's list). Any other operation on a tenant that does not exist - a query, an
// update, a PATCH, a DELETE - is a NonexistentTenant. An API plugin's route that creates entities declares it with
// its NGSI-LD operation (NGSIv2's POST /v2/entities is a Create Entity).
//
static bool creates(void)
{
  static const char* createPathV[] =
  {
    "/ngsi-ld/v1/entities",
    "/ngsi-ld/v1/entityOperations/create",
    "/ngsi-ld/v1/entityOperations/upsert",
    "/ngsi-ld/v1/temporal/entities",
    "/ngsi-ld/v1/subscriptions",
    "/ngsi-ld/v1/csourceRegistrations",
    "/ngsi-ld/v1/csourceSubscriptions",
    "/ngsi-ld/v1/snapshots",
    "/ngsi-ld/v1/serviceRegistrations",
    "/ngsi-ld/v1/combinedServiceTemplate",
    "/ngsi-ld/v1/services",
    "/ngsi-ld/v1/entityMaps",
    "/ngsi-ld/ex/v1/channels",
    "/ngsi-ld/ex/v1/dataChannels",
    "/ngsi-ld/ex/v1/assetChannels",
    NULL
  };

  if ((corRest.in.verb != CorVerbPost) || (corRest.in.urlPath == NULL))
    return false;

  if ((corRest.serviceP != NULL) && ((corRest.serviceP->ldOp & (LdOpCreateEntity | LdOpBatchCreate | LdOpBatchUpsert)) != 0))
    return true;

  for (int ix = 0; createPathV[ix] != NULL; ix++)
  {
    if (strcmp(corRest.in.urlPath, createPathV[ix]) == 0)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// tenantPreServiceHook - resolve tenant before every service routine
//
// A request that creates an NGSI-LD object creates its tenant (creates()); any other on a tenant that
// does not exist is a 404 NonexistentTenant. Stores the result in corNgsild.tenantP.
// Returns true to continue to service routine, false to skip (error already set).
//
bool tenantPreServiceHook(void)
{
  //
  // /info/sourceIdentity is tenant-agnostic at the broker level — the
  // alias it returns is derived from the NGSILD-Tenant header, whether
  // or not that tenant has been created on this broker. Bypass the
  // tenant lookup so unknown tenants still get a valid probe response.
  //
  if (corRest.in.urlPath != NULL && strcmp(corRest.in.urlPath, "/ngsi-ld/v1/info/sourceIdentity") == 0)
    return true;

  bool autoCreate = creates();

  Tenant* tP = tenantFromRequest(autoCreate);

  if (tP == NULL)
    return false;

  corNgsild.tenantP    = tP;
  corNgsild.tenantName = tP->name;

  // Expand vocab-bearing URL params (type, pick, omit, etc.) now that
  // @context is resolved and all params are parsed.
  ldExpandParams(&corRest.kalloc);

  // Cross-parameter sanity (pick/omit conflicts, attrs+pick mutex,
  // geo-query shape, etc.). Hooking here — rather than only inside
  // each entity-query service routine — also covers routes that take
  // geo URL params but don't run the per-route validator (e.g.
  // csourceRegistrations / csourceSubscriptions): a malformed Polygon
  // on those endpoints is now caught up front instead of sliding
  // through to the geo matcher.
  //
  // The NGSILD-EntityMap request header - the EntityMap to use, the alternative to ?entityMap=<id> -
  // before the validation: a page served from a map needs no selector of its own, whichever form
  // named the map. A header and a URL parameter naming different maps: 400.
  //
  if (ldEntityMapRequestHeader() == false)
    return false;

  if (ldParamsValidate())
    return false;

  return true;
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheItemKind - which of the three sub caches owns this document?
//
// All three kinds live in ONE collection: entity subscriptions, periodic ones
// (a numeric timeInterval) and CSR-subs (§ 12.4), the last tagged _subKind="csr"
// at insert. Deciding it in one place is what keeps the startup load and the HA
// apply from drifting — two copies of this routing is how a subscription ends up
// cached twice, or in the cache that never looks at it.
//
static int tenantSubCacheItemKind(CorNode* subP)
{
  CorNode* kindP = corTreeLookup(subP, "_subKind");

  if (kindP != NULL && kindP->type == CorString && strcmp(kindP->value.s, "csr") == 0)
    return TENANT_SUB_KIND_CSR;

  CorNode* tiP = corTreeLookup(subP, "timeInterval");

  if (tiP != NULL && (tiP->type == CorInt || tiP->type == CorFloat))
    return TENANT_SUB_KIND_PERNOT;

  return TENANT_SUB_KIND_ENTITY;
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheItemIdGet - the document's id, whichever name it carries
//
static const char* tenantSubCacheItemIdGet(CorNode* subP)
{
  CorNode* idP = corTreeLookup(subP, "id");

  if ((idP == NULL) || (idP->type != CorString))
    idP = corTreeLookup(subP, "_id");

  return ((idP != NULL) && (idP->type == CorString))? idP->value.s : NULL;
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheItemStore - put one subscription document in the cache that owns it
//
// 'replace' is for the callers that may be overwriting a subscription already
// cached (the HA apply); the startup load knows the cache is empty and skips the
// lookup, which would otherwise make loading N subscriptions O(N²).
//
// Returns the TENANT_SUB_KIND_* the document was routed to, or
// TENANT_SUB_KIND_NONE if the cache it belongs in does not exist.
//
int tenantSubCacheItemStore(Tenant* tP, CorNode* subP, bool replace)
{
  int         kind  = tenantSubCacheItemKind(subP);
  const char* subId = tenantSubCacheItemIdGet(subP);

  //
  // A subscription can MOVE between caches - a PATCH that adds or removes
  // timeInterval makes a periodic subscription of an entity one, and back. The
  // copy in the cache it left has to go, or it keeps notifying on its own terms.
  //
  if (replace && (subId != NULL))
  {
    if ((kind != TENANT_SUB_KIND_PERNOT) && (tP->pernotCacheP != NULL))
      ldPernotCacheItemRemove((LdPernotCache*) tP->pernotCacheP, subId);

    if ((kind != TENANT_SUB_KIND_ENTITY) && (tP->subCacheP != NULL))
    {
      ldSubCacheWrLock((LdSubCache*) tP->subCacheP);
      ldSubCacheItemRemove((LdSubCache*) tP->subCacheP, subId);
      ldSubCacheUnlock((LdSubCache*) tP->subCacheP);
    }

    if ((kind != TENANT_SUB_KIND_CSR) && (tP->regSubCacheP != NULL))
    {
      ldSubCacheWrLock((LdSubCache*) tP->regSubCacheP);
      ldSubCacheItemRemove((LdSubCache*) tP->regSubCacheP, subId);
      ldSubCacheUnlock((LdSubCache*) tP->regSubCacheP);
    }
  }

  if (kind == TENANT_SUB_KIND_PERNOT)
  {
    if (tP->pernotCacheP == NULL)
      return TENANT_SUB_KIND_NONE;

    if (replace && (subId != NULL))
      ldPernotCacheItemRemove((LdPernotCache*) tP->pernotCacheP, subId);

    ldPernotCacheItemAdd((LdPernotCache*) tP->pernotCacheP, subP, tP, tenantApiName(tP));
    return TENANT_SUB_KIND_PERNOT;
  }

  LdSubCache* cacheP = (LdSubCache*) ((kind == TENANT_SUB_KIND_CSR)? tP->regSubCacheP : tP->subCacheP);

  if (cacheP == NULL)
    return TENANT_SUB_KIND_NONE;

  //
  // One lock hold for remove+add: a reader walking the cache in between would
  // find the subscription missing and skip a notification it should have sent.
  //
  ldSubCacheWrLock(cacheP);

  LdSubSubordinate* savedSubordinateP     = NULL;
  int               savedSubordinateRunNo = 0;
  LdSubRunState     runState;
  bool              hadOld                = false;

  if (replace && (subId != NULL))
  {
    LdSubCacheItem* oldP = ldSubCacheItemLookup(cacheP, subId);

    if (oldP != NULL)
    {
      //
      // Two things the stored document cannot tell us, both lost if the item
      // is simply thrown away:
      //
      //   o the derived subscriptions this broker has on remote Context
      //     Sources (§ 10.5.2.4). The live mapping is the authoritative one -
      //     the same rule the local PATCH path follows - so it is carried
      //     over unless the document brings one of its own.
      //   o the notifications sent since the last stats flush. They are
      //     counted as a delta against lastFlushed*, so dropping them means
      //     they are never $inc'd into the database at all.
      //
      savedSubordinateP     = oldP->subordinateP;
      savedSubordinateRunNo = oldP->subordinateRunNo;
      oldP->subordinateP    = NULL;   // detached: the item release must not free it

      ldSubRunStateSave(oldP, &runState);
      hadOld = true;

      ldSubCacheItemRemove(cacheP, subId);
    }
  }

  LdSubCacheItem* newP = ldSubCacheItemAdd(cacheP, subP, NULL, LdFormatUnset);

  if (newP != NULL)
  {
    if (savedSubordinateP != NULL)
    {
      ldSubCacheSubordinatesFree(newP->subordinateP);
      newP->subordinateP     = savedSubordinateP;
      newP->subordinateRunNo = savedSubordinateRunNo;
      savedSubordinateP      = NULL;   // ownership transferred
    }

    // lastFlushed* stays as read from the document, so this is exactly what the
    // next flush will $inc.
    if (hadOld)
      ldSubRunStateApply(newP, &runState);
  }

  ldSubCacheUnlock(cacheP);

  // The add bailed out - the detached mapping has no owner left to free it.
  if (savedSubordinateP != NULL)
    ldSubCacheSubordinatesFree(savedSubordinateP);

  return kind;
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheItemDrop - remove a subscription from whichever cache holds it
//
// The kind cannot be derived here - the document is gone. All three are tried,
// and all three are tried even after a hit: a PATCH that added or removed
// timeInterval moves a subscription between caches, so an id in two of them is
// not impossible, and leaving a stale copy behind would keep notifying.
//
bool tenantSubCacheItemDrop(Tenant* tP, const char* subId)
{
  bool removed = false;

  if (tP->subCacheP != NULL)
  {
    ldSubCacheWrLock((LdSubCache*) tP->subCacheP);
    removed |= ldSubCacheItemRemove((LdSubCache*) tP->subCacheP, subId);
    ldSubCacheUnlock((LdSubCache*) tP->subCacheP);
  }

  if (tP->regSubCacheP != NULL)
  {
    ldSubCacheWrLock((LdSubCache*) tP->regSubCacheP);
    removed |= ldSubCacheItemRemove((LdSubCache*) tP->regSubCacheP, subId);
    ldSubCacheUnlock((LdSubCache*) tP->regSubCacheP);
  }

  if (tP->pernotCacheP != NULL)
    removed |= ldPernotCacheItemRemove((LdPernotCache*) tP->pernotCacheP, subId);

  return removed;
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheLoad - load subscriptions for a single tenant
//
static void tenantSubCacheLoad(Tenant* tP)
{
  if (db.subscriptionQuery == NULL)
    return;

  CorNode* arrayP = NULL;
  int     r      = db.subscriptionQuery(tP, 0, 0, &arrayP);

  if (r != DB_OK || arrayP == NULL)
    return;

  int normalCount = 0;
  int pernotCount = 0;
  int csrCount    = 0;

  for (CorNode* subP = arrayP->value.head; subP != NULL; subP = subP->next)
  {
    switch (tenantSubCacheItemStore(tP, subP, false))
    {
    case TENANT_SUB_KIND_ENTITY:  normalCount++;  break;
    case TENANT_SUB_KIND_PERNOT:  pernotCount++;  break;
    case TENANT_SUB_KIND_CSR:     csrCount++;     break;
    }
  }

  if (normalCount + pernotCount + csrCount > 0)
    COR_I("tenant '%s': loaded %d subscription(s) + %d pernot + %d csr-sub into cache",
          tP->name[0] ? tP->name : "(default)", normalCount, pernotCount, csrCount);
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheReload -
//
void tenantSubCacheReload(void)
{
  // Default tenant
  tenantSubCacheLoad(&tenant0);

  // All other tenants
  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
    tenantSubCacheLoad(tP);
}



// -----------------------------------------------------------------------------
//
// tenantRegCacheLoad - load registrations for a single tenant
//
static void tenantRegCacheLoad(Tenant* tP)
{
  if (tP->regCacheP == NULL || db.registrationQuery == NULL)
    return;

  CorNode* arrayP = NULL;
  int     r      = db.registrationQuery(tP, 0, 0, &arrayP);

  if (r != DB_OK || arrayP == NULL)
    return;

  int count = 0;
  for (CorNode* regP = arrayP->value.head; regP != NULL; regP = regP->next)
  {
    // corRest.kalloc is the startup buffer here (coraine main reset it right
    // after the cache reloads) — fine as the transient arena for resolving a
    // CSR's forwarding @context.
    ldRegCacheItemAdd((LdRegCache*) tP->regCacheP, regP, &corRest.kalloc);
    count++;
  }

  if (count > 0)
    COR_I("tenant '%s': loaded %d registration(s) into cache", tP->name[0] ? tP->name : "(default)", count);
}



// -----------------------------------------------------------------------------
//
// tenantRegCacheReload -
//
void tenantRegCacheReload(void)
{
  tenantRegCacheLoad(&tenant0);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
    tenantRegCacheLoad(tP);
}



// -----------------------------------------------------------------------------
//
// tenantSubCacheItemRefresh - re-read one subscription from the DB into the cache
//
// For a caller that knows only that the row changed - the HA apply, told so by
// another broker instance. Reading it back and running it through the very
// function the startup load uses is what makes a subscription that arrived over
// HA identical to one created locally; a second, hand-written conversion here is
// how the two copies would drift.
//
// A row that is gone is not an error: a create and a delete can both have
// happened before either was applied. Dropping the cached copy is then exactly
// right - it is what the (already queued) delete would do anyway, and doing it
// now means the cache is never left holding a subscription the database does not
// have.
//
bool tenantSubCacheItemRefresh(Tenant* tP, const char* subId)
{
  if (db.subscriptionRetrieve == NULL)
    return false;

  CorNode* subP = NULL;
  int     r    = db.subscriptionRetrieve(tP, subId, &subP);

  if ((r == DB_NOT_FOUND) || ((r == DB_OK) && (subP == NULL)))
  {
    tenantSubCacheItemDrop(tP, subId);
    return true;
  }

  if (r != DB_OK)
    return false;

  return (tenantSubCacheItemStore(tP, subP, true) != TENANT_SUB_KIND_NONE);
}



// -----------------------------------------------------------------------------
//
// tenantRegCacheItemDrop - remove a registration from the cache
//
bool tenantRegCacheItemDrop(Tenant* tP, const char* regId)
{
  if (tP->regCacheP == NULL)
    return false;

  ldRegCacheWrLock((LdRegCache*) tP->regCacheP);
  bool removed = ldRegCacheItemRemove((LdRegCache*) tP->regCacheP, regId);
  ldRegCacheUnlock((LdRegCache*) tP->regCacheP);

  return removed;
}



// -----------------------------------------------------------------------------
//
// tenantRegCacheItemRefresh - re-read one registration from the DB into the cache
//
// Same shape as the subscription refresh. The reg cache has no update-in-place,
// so the old item must go first - a registration cached twice is matched twice,
// and the same request is forwarded twice to the same Context Source.
//
bool tenantRegCacheItemRefresh(Tenant* tP, const char* regId)
{
  if ((tP->regCacheP == NULL) || (db.registrationRetrieve == NULL))
    return false;

  CorNode* regP = NULL;
  int     r    = db.registrationRetrieve(tP, regId, &regP);

  if ((r == DB_NOT_FOUND) || ((r == DB_OK) && (regP == NULL)))
  {
    tenantRegCacheItemDrop(tP, regId);
    return true;
  }

  if (r != DB_OK)
    return false;

  ldRegCacheWrLock((LdRegCache*) tP->regCacheP);

  // The counters, with what of them is not written yet: carried over to the item rebuilt from the document
  LdRegCacheItem* oldP = ldRegCacheItemLookup((LdRegCache*) tP->regCacheP, regId);
  LdRegCacheItem* newP = ldRegCacheItemAdd((LdRegCache*) tP->regCacheP, regP, &corRest.kalloc);

  if ((oldP != NULL) && (newP != NULL))
    ldRegRunStateCarry(oldP, newP);

  if (oldP != NULL)
    ldRegCacheItemRemove((LdRegCache*) tP->regCacheP, regId);   // the FIRST with the id: the old one (the new one is appended)

  ldRegCacheUnlock((LdRegCache*) tP->regCacheP);

  return true;
}



// -----------------------------------------------------------------------------
//
// idCollect - append a copy of 'id' to the vector, grown in kaP (a duplicate is harmless: refreshed twice)
//
static void idCollect(CorAlloc* kaP, char*** idVP, int* nP, int* sizeP, const char* id)
{
  if (id == NULL)
    return;

  if (*nP == *sizeP)
  {
    int    newSize = (*sizeP == 0)? 64 : *sizeP * 2;
    char** newV    = (char**) corAlloc(kaP, newSize * sizeof(char*));

    if (*nP > 0)
      memcpy(newV, *idVP, *nP * sizeof(char*));

    *idVP  = newV;
    *sizeP = newSize;
  }

  (*idVP)[(*nP)++] = corAllocStrdup(kaP, id);
}



// -----------------------------------------------------------------------------
//
// idsOfArray - the ids of the items of a query's array
//
static void idsOfArray(CorAlloc* kaP, CorNode* arrayP, char*** idVP, int* nP, int* sizeP)
{
  for (CorNode* itemP = (arrayP != NULL)? arrayP->value.head : NULL; itemP != NULL; itemP = itemP->next)
  {
    CorNode* idP = corTreeLookup(itemP, "id");

    if (idP == NULL)
      idP = corTreeLookup(itemP, "_id");

    if ((idP != NULL) && (idP->type == CorString))
      idCollect(kaP, idVP, nP, sizeP, idP->value.s);
  }
}



// -----------------------------------------------------------------------------
//
// tenantCacheResync - make the tenant's subscription and registration caches match the database
//
// For a broker that may have missed changes another one made (--high-availability peers: a push that never arrived,
// from a broker that died between its write and its push). Every id the caches hold and every id the database holds
// is refreshed - the same refresh an HA apply does: an item the database has is read into the cache, one it no longer
// has is dropped from it. Nothing is emptied first, so the caches are never without what they should have.
//
void tenantCacheResync(Tenant* tP)
{
  CorAlloc* kaP   = &corRest.kalloc;
  char**    subV  = NULL;
  int       subN  = 0;
  int       subSz = 0;
  char**    regV  = NULL;
  int       regN  = 0;
  int       regSz = 0;

  //
  // What the caches hold
  //
  LdSubCache* subCacheV[2] = { (LdSubCache*) tP->subCacheP, (LdSubCache*) tP->regSubCacheP };

  for (int ix = 0; ix < 2; ix++)
  {
    if (subCacheV[ix] == NULL)
      continue;

    ldSubCacheRdLock(subCacheV[ix]);
    for (LdSubCacheItem* itemP = subCacheV[ix]->itemList; itemP != NULL; itemP = itemP->next)
      idCollect(kaP, &subV, &subN, &subSz, itemP->subId);
    ldSubCacheUnlock(subCacheV[ix]);
  }

  if (tP->pernotCacheP != NULL)
  {
    LdPernotCache* pernotP = (LdPernotCache*) tP->pernotCacheP;

    ldPernotCacheRdLock(pernotP);
    for (LdPernotItem* itemP = pernotP->head; itemP != NULL; itemP = itemP->next)
      idCollect(kaP, &subV, &subN, &subSz, itemP->subId);
    ldPernotCacheUnlock(pernotP);
  }

  if (tP->regCacheP != NULL)
  {
    LdRegCache* regCacheP = (LdRegCache*) tP->regCacheP;

    ldRegCacheRdLock(regCacheP);
    for (LdRegCacheItem* itemP = regCacheP->itemList; itemP != NULL; itemP = itemP->next)
      idCollect(kaP, &regV, &regN, &regSz, itemP->regId);
    ldRegCacheUnlock(regCacheP);
  }

  //
  // What the database holds
  //
  CorNode* arrayP = NULL;

  if ((db.subscriptionQuery != NULL) && (db.subscriptionQuery(tP, 0, 0, &arrayP) == DB_OK))
    idsOfArray(kaP, arrayP, &subV, &subN, &subSz);

  arrayP = NULL;
  if ((tP->regCacheP != NULL) && (db.registrationQuery != NULL) && (db.registrationQuery(tP, 0, 0, &arrayP) == DB_OK))
    idsOfArray(kaP, arrayP, &regV, &regN, &regSz);

  //
  // Each of them refreshed
  //
  int failed = 0;

  for (int ix = 0; ix < subN; ix++)
  {
    if (tenantSubCacheItemRefresh(tP, subV[ix]) == false)
      ++failed;
  }

  for (int ix = 0; ix < regN; ix++)
  {
    if (tenantRegCacheItemRefresh(tP, regV[ix]) == false)
      ++failed;
  }

  COR_I("tenant '%s': caches resynchronised with the database - %d subscription and %d registration id(s) refreshed%s",
        tP->name[0] ? tP->name : "(default)", subN, regN, (failed > 0)? " (some could not be read - see the warnings)" : "");
}



// -----------------------------------------------------------------------------
//
// tenantSnapshotCacheLoad - load persisted snapshots for one tenant.
//
// Each persisted snapshot has a hidden "_snapSeq" field — used to
// rebuild the snap-tenant. Without it the entity store can't be
// located after restart, so the snapshot is skipped (and logged).
//
static void tenantSnapshotCacheLoad(Tenant* tP)
{
  if (tP->snapshotCacheP == NULL || db.snapshotQuery == NULL)
    return;

  CorNode* arrayP = NULL;
  int     r      = db.snapshotQuery(tP, &arrayP);
  if (r != DB_OK || arrayP == NULL)
    return;

  LdSnapshotCache* cacheP = (LdSnapshotCache*) tP->snapshotCacheP;

  int  count   = 0;
  int  maxSeq  = -1;

  for (CorNode* snapP = arrayP->value.head; snapP != NULL; snapP = snapP->next)
  {
    CorNode* seqP = corTreeLookup(snapP, "_snapSeq");
    if (seqP == NULL || (seqP->type != CorInt && seqP->type != CorFloat))
    {
      COR_E("tenant '%s': persisted snapshot missing _snapSeq — skipped", tP->name[0] ? tP->name : "(default)");
      continue;
    }
    int snapSeq = (seqP->type == CorInt) ? (int) seqP->value.i : (int) seqP->value.f;

    // ldSnapshotCacheItemAdd assigns its own snapSeq from cacheP->nextSnapSeq;
    // override that with the persisted one so the snap-tenant DB name matches
    // what's already on disk. We do that by bumping nextSnapSeq right before.
    int saved = cacheP->nextSnapSeq;
    cacheP->nextSnapSeq = snapSeq;

    LdSnapshotCacheItem* itemP = ldSnapshotCacheItemAdd(cacheP, snapP);

    cacheP->nextSnapSeq = saved;

    if (itemP == NULL)
    {
      COR_E("tenant '%s': failed to add persisted snapshot to cache", tP->name[0] ? tP->name : "(default)");
      continue;
    }

    itemP->snapSeq     = snapSeq;
    itemP->snapTenantP = snapshotTenantCreate(tP, itemP);
    if (itemP->snapTenantP == NULL)
    {
      COR_E("tenant '%s': snapshot '%s': failed to reconstruct snap-tenant",
            tP->name[0] ? tP->name : "(default)", itemP->id);
      ldSnapshotCacheItemDelete(cacheP, itemP->id);
      ldSnapshotCacheItemUnpin(itemP);          // Add returned it pinned
      continue;
    }

#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
    tenantSubCacheLoad((Tenant*) itemP->snapTenantP);   // the subscriptions on the snapshot (§ 7.9.2)
#endif

    ldSnapshotCacheItemUnpin(itemP);            // Add returned it pinned; the cache keeps its own reference

    if (snapSeq > maxSeq)
      maxSeq = snapSeq;
    count++;
  }

  if (maxSeq >= 0 && cacheP->nextSnapSeq <= maxSeq)
    cacheP->nextSnapSeq = maxSeq + 1;

  if (count > 0)
    COR_I("tenant '%s': loaded %d snapshot(s) into cache (nextSnapSeq=%d)",
          tP->name[0] ? tP->name : "(default)", count, cacheP->nextSnapSeq);
}



// -----------------------------------------------------------------------------
//
// tenantSnapshotCacheReload -
//
void tenantSnapshotCacheReload(void)
{
  tenantSnapshotCacheLoad(&tenant0);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
    tenantSnapshotCacheLoad(tP);
}
