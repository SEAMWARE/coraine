//
// FILE            entityCache.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <pthread.h>                                 // pthread_mutex_t
#include <stdbool.h>                                 // bool
#include <stdlib.h>                                  // malloc, calloc, free
#include <string.h>                                  // strcmp, strlen, memcpy

#include "corBase/corMemory.h"                       // corMalloc, corCalloc
#include "corAlloc/corAllocBufferInit.h"             // corAllocBufferInit
#include "corAlloc/corAllocBufferReset.h"            // corAllocBufferReset
#include "corLog/corLog.h"                           // COR_I, COR_X
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeChildAdd
#include "corTree/corTreeClone.h"                    // corTreeClone
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corRest/CorRestState.h"                    // corRest

#include "db/DbDriver.h"                             // db, DbDriver, DB_OK
#include "db/Tenant.h"                               // Tenant
#include "db/entityCache.h"                          // Own interface



// -----------------------------------------------------------------------------
//
// CacheEntry - an entity in RAM. The tree never changes: a reader takes a reference under the stripe's lock and
// copies the tree without it
//
typedef struct CacheEntry
{
  struct CacheEntry*  next;         // in the bucket
  struct CacheEntry*  newer;        // in the stripe's list, by last read
  struct CacheEntry*  older;
  Tenant*             tenantP;
  uint64_t            hash;
  int                 refs;         // the cache's own, and one per reader copying
  size_t              bytes;        // this allocation and what the tree took beyond it
  CorAlloc            alloc;        // of the tree
  CorNode*            entityP;
  char                id[];         // and after it the room for the tree
} CacheEntry;



// -----------------------------------------------------------------------------
//
// CacheStripe - a part of the cache, with a lock of its own
//
// writesN/writes: the writes under way and the writes ever begun - a read keeps its entity only if no write was under
// way when it asked the store and none began since.
//
typedef struct CacheStripe
{
  pthread_mutex_t     mutex;
  CacheEntry**        bucketV;
  CacheEntry*         newestP;
  CacheEntry*         oldestP;
  int                 writesN;
  uint64_t            writes;
  EntityCacheStats    stats;
} __attribute__((aligned(64))) CacheStripe;

static CacheStripe  stripeV[64];
static bool         started = false;
static uint64_t     bucketMask;     // buckets per stripe - 1
static size_t       stripeBytesMax;
static DbDriver     store;          // the plugin's own functions



// -----------------------------------------------------------------------------
//
// hashOf / stripeOf / bucketOf - FNV-1a over the id, started from the tenant
//
static uint64_t hashOf(Tenant* tenantP, const char* entityId)
{
  uint64_t h = 0xcbf29ce484222325ULL ^ (uint64_t) (uintptr_t) tenantP;

  for (const unsigned char* p = (const unsigned char*) entityId; *p != 0; p++)
    h = (h ^ *p) * 0x100000001b3ULL;

  return h ^ (h >> 32);
}

static inline CacheStripe* stripeOf(uint64_t hash)
{
  return &stripeV[hash & 63];
}

static inline CacheEntry** bucketOf(CacheStripe* stripeP, uint64_t hash)
{
  return &stripeP->bucketV[(hash >> 6) & bucketMask];
}



// -----------------------------------------------------------------------------
//
// entryRelease - one reference less; the last one frees
//
static void entryRelease(CacheEntry* entryP)
{
  if (__atomic_sub_fetch(&entryP->refs, 1, __ATOMIC_ACQ_REL) != 0)
    return;

  corAllocBufferReset(&entryP->alloc, false);
  free(entryP);
}



// -----------------------------------------------------------------------------
//
// listRemove / listNewest - the stripe's list by last read (stripe locked)
//
static void listRemove(CacheStripe* stripeP, CacheEntry* entryP)
{
  if (entryP->newer != NULL) entryP->newer->older = entryP->older; else stripeP->newestP = entryP->older;
  if (entryP->older != NULL) entryP->older->newer = entryP->newer; else stripeP->oldestP = entryP->newer;
}

static void listNewest(CacheStripe* stripeP, CacheEntry* entryP)
{
  entryP->newer = NULL;
  entryP->older = stripeP->newestP;

  if (stripeP->newestP != NULL) stripeP->newestP->newer = entryP; else stripeP->oldestP = entryP;
  stripeP->newestP = entryP;
}



// -----------------------------------------------------------------------------
//
// entryFind - the pointer to the entry in its bucket's chain; *result NULL: not there (stripe locked)
//
static CacheEntry** entryFind(CacheStripe* stripeP, uint64_t hash, Tenant* tenantP, const char* entityId)
{
  CacheEntry** pp = bucketOf(stripeP, hash);

  while ((*pp != NULL) && (((*pp)->hash != hash) || ((*pp)->tenantP != tenantP) || (strcmp((*pp)->id, entityId) != 0)))
    pp = &(*pp)->next;

  return pp;
}



// -----------------------------------------------------------------------------
//
// entryUnlink - out of the cache (stripe locked)
//
static void entryUnlink(CacheStripe* stripeP, CacheEntry** pp)
{
  CacheEntry* entryP = *pp;

  *pp = entryP->next;
  listRemove(stripeP, entryP);
  stripeP->stats.entities -= 1;
  stripeP->stats.bytes    -= entryP->bytes;
  entryRelease(entryP);
}



// -----------------------------------------------------------------------------
//
// treeBytes - the room corTreeClone needs for a tree (each node rounded up to 8, as corAlloc does)
//
static size_t treeBytes(CorNode* nodeP)
{
  size_t bytes = sizeof(CorNode) + 16;

  if (nodeP->name != NULL)
    bytes += strlen(nodeP->name);

  if ((nodeP->type == CorString) && (nodeP->value.s != NULL))
    bytes += strlen(nodeP->value.s);
  else if ((nodeP->type == CorObject) || (nodeP->type == CorArray))
  {
    for (CorNode* mP = nodeP->value.head; mP != NULL; mP = mP->next)
      bytes += treeBytes(mP);
  }

  return bytes;
}



// -----------------------------------------------------------------------------
//
// entryCreate - an entry with a copy of the entity, in one allocation
//
static CacheEntry* entryCreate(uint64_t hash, Tenant* tenantP, const char* entityId, CorNode* entityP)
{
  size_t      idLen  = strlen(entityId) + 1;
  size_t      head   = (sizeof(CacheEntry) + idLen + 7) & ~(size_t) 7;
  size_t      room   = treeBytes(entityP);

  if (head + room > stripeBytesMax / 4)
    return NULL;

  CacheEntry* entryP = (CacheEntry*) corMalloc(head + room);

  if (entryP == NULL)
    return NULL;

  memset(entryP, 0, sizeof(CacheEntry));
  memcpy(entryP->id, entityId, idLen);
  entryP->tenantP = tenantP;
  entryP->hash    = hash;
  entryP->refs    = 1;
  entryP->bytes   = head + room;

  corAllocBufferInit(&entryP->alloc, (char*) entryP + head, room, 1024, NULL, "entityCache");
  entryP->entityP = corTreeClone(&entryP->alloc, entityP);

  if (entryP->entityP == NULL)
  {
    entryRelease(entryP);
    return NULL;
  }

  return entryP;
}



// -----------------------------------------------------------------------------
//
// oneAttrClone - the entity's own members (no attribute: those are objects) and the attribute 'attrName'
//
static CorNode* oneAttrClone(CorNode* entityP, const char* attrName)
{
  CorNode* copyP = corTreeObject(corRest.kallocP, NULL);

  copyP->flags = entityP->flags;
  copyP->kind  = entityP->kind;

  for (CorNode* mP = entityP->value.head; mP != NULL; mP = mP->next)
  {
    if ((mP->type != CorObject) || ((mP->name != NULL) && (strcmp(mP->name, attrName) == 0)))
      corTreeChildAdd(copyP, corTreeClone(corRest.kallocP, mP));
  }

  return copyP;
}



// -----------------------------------------------------------------------------
//
// cacheable - only what a GET request reads: a request that writes, and a thread that serves none (a bridge), take the
// entity from the store
//
static inline bool cacheable(void)
{
  return (corRest.in.verb == CorVerbGet) && (corRest.in.urlPath != NULL);
}



// -----------------------------------------------------------------------------
//
// entityGet - the entity's entry, referenced: from the cache, or read from the store and kept
//
// NULL: *resultP says what the store said; DB_OK with *entityPP set: read, and not kept.
//
static CacheEntry* entityGet(Tenant* tenantP, const char* entityId, CorNode** entityPP, int* resultP)
{
  uint64_t      hash    = hashOf(tenantP, entityId);
  CacheStripe*  stripeP = stripeOf(hash);

  pthread_mutex_lock(&stripeP->mutex);

  CacheEntry* entryP = *entryFind(stripeP, hash, tenantP, entityId);

  if (entryP != NULL)
  {
    __atomic_add_fetch(&entryP->refs, 1, __ATOMIC_RELAXED);

    if (stripeP->newestP != entryP)
    {
      listRemove(stripeP, entryP);
      listNewest(stripeP, entryP);
    }

    stripeP->stats.hits += 1;
    pthread_mutex_unlock(&stripeP->mutex);
    *resultP = DB_OK;
    return entryP;
  }

  uint64_t writes  = stripeP->writes;
  bool     writing = (stripeP->writesN != 0);

  stripeP->stats.misses += 1;
  pthread_mutex_unlock(&stripeP->mutex);

  *entityPP = NULL;
  *resultP  = store.entityRetrieve(tenantP, entityId, entityPP);

  if ((*resultP != DB_OK) || (*entityPP == NULL))
    return NULL;

  if (writing == false)
    entryP = entryCreate(hash, tenantP, entityId, *entityPP);

  pthread_mutex_lock(&stripeP->mutex);

  CacheEntry** pp = entryFind(stripeP, hash, tenantP, entityId);

  if ((entryP != NULL) && (stripeP->writesN == 0) && (stripeP->writes == writes) && (*pp == NULL))
  {
    entryP->next = *pp;
    *pp          = entryP;
    listNewest(stripeP, entryP);
    stripeP->stats.entities += 1;
    stripeP->stats.bytes    += entryP->bytes;

    while (stripeP->stats.bytes > stripeBytesMax)
    {
      CacheEntry* oldP = stripeP->oldestP;

      entryUnlink(stripeP, entryFind(stripeP, oldP->hash, oldP->tenantP, oldP->id));
      stripeP->stats.evictions += 1;
    }

    entryP = NULL;                                   // the cache's now
  }
  else
    stripeP->stats.notKept += 1;

  pthread_mutex_unlock(&stripeP->mutex);

  if (entryP != NULL)
    entryRelease(entryP);

  return NULL;                                       // *entityPP is the request's own already
}



// -----------------------------------------------------------------------------
//
// The reads
//
static int cachedEntityRetrieve(Tenant* tenantP, const char* entityId, CorNode** entityPP)
{
  if (cacheable() == false)
    return store.entityRetrieve(tenantP, entityId, entityPP);

  int         r;
  CacheEntry* entryP = entityGet(tenantP, entityId, entityPP, &r);

  if (entryP != NULL)
  {
    *entityPP = corTreeClone(corRest.kallocP, entryP->entityP);
    entryRelease(entryP);
  }

  return r;
}

static int cachedEntityAttrRetrieve(Tenant* tenantP, const char* entityId, const char* attrName, CorNode** entityPP)
{
  if (cacheable() == false)
    return store.entityAttrRetrieve(tenantP, entityId, attrName, entityPP);

  int         r;
  CacheEntry* entryP = entityGet(tenantP, entityId, entityPP, &r);   // not there: the entity whole, to keep it

  if (entryP != NULL)
  {
    *entityPP = oneAttrClone(entryP->entityP, attrName);
    entryRelease(entryP);
  }

  return r;
}

static int cachedEntityTypes(Tenant* tenantP, const char* entityId, CorNode** typePP)
{
  if (cacheable() == false)
    return store.entityTypes(tenantP, entityId, typePP);

  int         r;
  CorNode*    entityP = NULL;
  CacheEntry* entryP  = entityGet(tenantP, entityId, &entityP, &r);
  CorNode*    typeP   = NULL;

  if (entryP != NULL)
    typeP = corTreeLookup(entryP->entityP, "type");
  else if (entityP != NULL)
    typeP = corTreeLookup(entityP, "type");

  *typePP = (typeP != NULL) ? corTreeClone(corRest.kallocP, typeP) : NULL;

  if (entryP != NULL)
    entryRelease(entryP);

  return r;
}



// -----------------------------------------------------------------------------
//
// writeBegin / writeEnd - around a write of the store: the entity out of the cache, and not back in while it lasts
//
static void writeMark(Tenant* tenantP, const char* entityId, int begin)
{
  if (entityId == NULL)
    return;

  uint64_t      hash    = hashOf(tenantP, entityId);
  CacheStripe*  stripeP = stripeOf(hash);

  pthread_mutex_lock(&stripeP->mutex);

  CacheEntry** pp = entryFind(stripeP, hash, tenantP, entityId);

  if (*pp != NULL)
  {
    entryUnlink(stripeP, pp);
    stripeP->stats.drops += 1;
  }

  stripeP->writesN += begin;
  stripeP->writes  += 1;
  pthread_mutex_unlock(&stripeP->mutex);
}

static void writeBegin(Tenant* tenantP, const char* entityId)
{
  writeMark(tenantP, entityId, 1);
}

static int writeEnd(Tenant* tenantP, const char* entityId, int r)
{
  writeMark(tenantP, entityId, -1);
  return r;
}

//
// writeMarkArray - of every entity in an array of entities or fragments: by "id" ("_id")
//
static void writeMarkArray(Tenant* tenantP, CorNode* arrayP, int begin)
{
  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
  {
    CorNode* idP = corTreeLookup(eP, "id");

    if (idP == NULL)
      idP = corTreeLookup(eP, "_id");

    if ((idP != NULL) && (idP->type == CorString))
      writeMark(tenantP, idP->value.s, begin);
  }
}



// -----------------------------------------------------------------------------
//
// tenantForget - every entity of a tenant out of the cache: its database dropped, or the Tenant freed
//
static void tenantForget(Tenant* tenantP, int begin)
{
  for (int sIx = 0; sIx < 64; sIx++)
  {
    CacheStripe* stripeP = &stripeV[sIx];

    pthread_mutex_lock(&stripeP->mutex);

    for (uint64_t bIx = 0; bIx <= bucketMask; bIx++)
    {
      CacheEntry** pp = &stripeP->bucketV[bIx];

      while (*pp != NULL)
      {
        if ((*pp)->tenantP == tenantP)
        {
          entryUnlink(stripeP, pp);
          stripeP->stats.drops += 1;
        }
        else
          pp = &(*pp)->next;
      }
    }

    stripeP->writesN += begin;
    stripeP->writes  += 1;
    pthread_mutex_unlock(&stripeP->mutex);
  }
}



// -----------------------------------------------------------------------------
//
// The writes
//
static int cachedEntityCreate(Tenant* tenantP, const char* entityId, CorNode* entityP)
{
  writeBegin(tenantP, entityId);
  return writeEnd(tenantP, entityId, store.entityCreate(tenantP, entityId, entityP));
}

static int cachedEntityDelete(Tenant* tenantP, const char* entityId)
{
  writeBegin(tenantP, entityId);
  return writeEnd(tenantP, entityId, store.entityDelete(tenantP, entityId));
}

static int cachedEntityChangesApply(Tenant* tenantP, const char* entityId, CorNode* mergedEntity, LdMergeReport* reportP)
{
  writeBegin(tenantP, entityId);
  return writeEnd(tenantP, entityId, store.entityChangesApply(tenantP, entityId, mergedEntity, reportP));
}

static int cachedEntityChangesApplyIf(Tenant* tenantP, const char* entityId, CorNode* mergedEntity, LdMergeReport* reportP, int64_t modifiedAtNs)
{
  writeBegin(tenantP, entityId);
  return writeEnd(tenantP, entityId, store.entityChangesApplyIf(tenantP, entityId, mergedEntity, reportP, modifiedAtNs));
}

static int cachedEntityReplace(Tenant* tenantP, const char* entityId, CorNode* newEntityP, CorNode** oldEntityPP)
{
  writeBegin(tenantP, entityId);
  return writeEnd(tenantP, entityId, store.entityReplace(tenantP, entityId, newEntityP, oldEntityPP));
}

static int cachedEntityAttrsSet(Tenant* tenantP, const char* entityId, CorNode* fragmentP, bool overwriteScope, uint64_t ts, LdMergeReport* reportP)
{
  writeBegin(tenantP, entityId);
  return writeEnd(tenantP, entityId, store.entityAttrsSet(tenantP, entityId, fragmentP, overwriteScope, ts, reportP));
}

static int cachedEntityBulkCreate(Tenant* tenantP, CorNode* entitiesArr, int* resultsV)
{
  writeMarkArray(tenantP, entitiesArr, 1);
  int r = store.entityBulkCreate(tenantP, entitiesArr, resultsV);
  writeMarkArray(tenantP, entitiesArr, -1);
  return r;
}

static int cachedEntityBulkUpdate(Tenant* tenantP, CorNode* entitiesArr, int* resultsV)
{
  writeMarkArray(tenantP, entitiesArr, 1);
  int r = store.entityBulkUpdate(tenantP, entitiesArr, resultsV);
  writeMarkArray(tenantP, entitiesArr, -1);
  return r;
}

static int cachedEntityBulkChangesApply(Tenant* tenantP, CorNode* fragmentsArr, CorNode** mergedTargetsV, LdMergeReport* reportsV, int* resultsV)
{
  writeMarkArray(tenantP, fragmentsArr, 1);
  int r = store.entityBulkChangesApply(tenantP, fragmentsArr, mergedTargetsV, reportsV, resultsV);
  writeMarkArray(tenantP, fragmentsArr, -1);
  return r;
}

static int cachedEntityBulkDelete(Tenant* tenantP, const char** idV, int N, int* resultsV, CorNode** snapshotsV)
{
  for (int i = 0; i < N; i++) writeMark(tenantP, idV[i], 1);
  int r = store.entityBulkDelete(tenantP, idV, N, resultsV, snapshotsV);
  for (int i = 0; i < N; i++) writeMark(tenantP, idV[i], -1);
  return r;
}

static int cachedTenantDrop(Tenant* tenantP)
{
  tenantForget(tenantP, 1);
  int r = store.tenantDrop(tenantP);
  tenantForget(tenantP, -1);
  return r;
}

static int cachedTenantRelease(Tenant* tenantP)
{
  tenantForget(tenantP, 0);
  return (store.tenantRelease != NULL) ? store.tenantRelease(tenantP) : DB_OK;
}



// -----------------------------------------------------------------------------
//
// entityCacheStart -
//
void entityCacheStart(int mib)
{
  uint64_t buckets = 16;

  stripeBytesMax = ((size_t) mib) * 1024 * 1024 / 64;

  while (buckets * 1024 < stripeBytesMax)              // one per KiB: about one entity a bucket when full
    buckets *= 2;

  bucketMask = buckets - 1;

  for (int i = 0; i < 64; i++)
  {
    pthread_mutex_init(&stripeV[i].mutex, NULL);
    stripeV[i].bucketV = (CacheEntry**) corCalloc(buckets, sizeof(CacheEntry*));

    if (stripeV[i].bucketV == NULL)
      COR_X(1, "--entityCache: no memory for %d MiB", mib);
  }

  store   = db;
  started = true;

  if (store.entityRetrieve         != NULL) db.entityRetrieve         = cachedEntityRetrieve;
  if (store.entityAttrRetrieve     != NULL) db.entityAttrRetrieve     = cachedEntityAttrRetrieve;
  if (store.entityTypes            != NULL) db.entityTypes            = cachedEntityTypes;
  if (store.entityCreate           != NULL) db.entityCreate           = cachedEntityCreate;
  if (store.entityDelete           != NULL) db.entityDelete           = cachedEntityDelete;
  if (store.entityChangesApply     != NULL) db.entityChangesApply     = cachedEntityChangesApply;
  if (store.entityChangesApplyIf   != NULL) db.entityChangesApplyIf   = cachedEntityChangesApplyIf;
  if (store.entityReplace          != NULL) db.entityReplace          = cachedEntityReplace;
  if (store.entityAttrsSet         != NULL) db.entityAttrsSet         = cachedEntityAttrsSet;
  if (store.entityBulkCreate       != NULL) db.entityBulkCreate       = cachedEntityBulkCreate;
  if (store.entityBulkUpdate       != NULL) db.entityBulkUpdate       = cachedEntityBulkUpdate;
  if (store.entityBulkChangesApply != NULL) db.entityBulkChangesApply = cachedEntityBulkChangesApply;
  if (store.entityBulkDelete       != NULL) db.entityBulkDelete       = cachedEntityBulkDelete;
  if (store.tenantDrop             != NULL) db.tenantDrop             = cachedTenantDrop;
  db.tenantRelease = cachedTenantRelease;

  COR_I("--entityCache: up to %d MiB of entities read by id kept in RAM", mib);
}



// -----------------------------------------------------------------------------
//
// entityCacheStats -
//
void entityCacheStats(EntityCacheStats* statsP)
{
  memset(statsP, 0, sizeof(*statsP));

  if (started == false)
    return;

  for (int i = 0; i < 64; i++)
  {
    pthread_mutex_lock(&stripeV[i].mutex);
    statsP->hits      += stripeV[i].stats.hits;
    statsP->misses    += stripeV[i].stats.misses;
    statsP->notKept   += stripeV[i].stats.notKept;
    statsP->evictions += stripeV[i].stats.evictions;
    statsP->drops     += stripeV[i].stats.drops;
    statsP->entities  += stripeV[i].stats.entities;
    statsP->bytes     += stripeV[i].stats.bytes;
    pthread_mutex_unlock(&stripeV[i].mutex);
  }
}
