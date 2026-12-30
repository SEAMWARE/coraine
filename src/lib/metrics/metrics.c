//
// FILE            metrics.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Prometheus metrics for coraine — see metrics.h.
//
#include <stdbool.h>                               // bool
#include <stddef.h>                                // NULL
#include <string.h>                                // strlen
#include <time.h>                                  // clock_gettime
#include <stdint.h>                                // uint64_t
#include <pthread.h>                               // pthread_mutex_t

#include "corAlloc/corAlloc.h"                     // corAlloc
#include "corTree/CorNode.h"                       // CorNode, CorArray
#include "corProm/corProm.h"                       // corProm*

#include "corRest/CorRestState.h"                    // corRest
#include "corRest/corRestInit.h"                     // corRestDispatchCounts
#include "corNgsild/LdOp.h"                         // LdOp*
#include "corNgsild/LdSubCache.h"                   // LdSubCache, LdSubCacheItem
#include "corNgsild/LdRegCache.h"                   // LdRegCache, LdRegCacheItem
#include "corNgsild/ldSubCache.h"                   // ldSubCacheRdLock, ldSubCacheUnlock
#include "corNgsild/ldRegCache.h"                   // ldRegCacheRdLock, ldRegCacheUnlock
#include "corNgsild/ldPernotCache.h"                // ldPernotCacheRdLock, ldPernotCacheUnlock
#include "corNgsild/ldEntityMap.h"                  // ldEntityMapStoreRdLock, ldEntityMapStoreUnlock, ldEntityMapBytesTotal
#include "corNgsild/LdPernotCache.h"                // LdPernotCache, LdPernotItem
#include "corNgsild/LdEntityMap.h"                  // LdEntityMapStore, LdEntityMap

#include "db/Tenant.h"                             // tenant0, tenantList
#if COR_FEATURE_ENTITY_CACHE
#include "db/entityCache.h"                        // entityCacheStats, EntityCacheStats
#endif
#if COR_FEATURE_DB_INDEXES
#include <stdio.h>                                 // snprintf, vsnprintf
#include <stdarg.h>                                // va_list

#include "corTree/corTreeLookup.h"                 // corTreeLookup
#include "corJsonld/corLdCompact.h"                // corLdCompact
#include "corJsonld/corLdInit.h"                   // corLdCoreContext

#include "db/DbDriver.h"                           // db
#include "troe/TroeDriver.h"                       // troe
#endif

#include "metrics/metrics.h"                       // Own interface



// -----------------------------------------------------------------------------
//
// Per-LdOp request counters, indexed by LdOp bit position (0..63).
// LdOp is a bit-flag, so at most one bit set per service; the index is
// the trailing-zero count.
//
static CorPromMetric* reqCounterByOp[64];
static bool         initialized = false;

//
// Error counters
//
static CorPromMetric* errors4xx;
static CorPromMetric* errors5xx;

//
// Notification counters (entity-sub + CSR-sub, each with sent/failed).
//
static CorPromMetric* notifSent;
static CorPromMetric* notifFailed;
static CorPromMetric* csrNotifSent;
static CorPromMetric* csrNotifFailed;

//
// Cache-size gauges. Populated on-demand at render time by walking
// the per-tenant caches. Cheap: a few small linked-list counts per
// scrape, negligible relative to the HTTP roundtrip.
//
static CorPromMetric* gTenants;
static CorPromMetric* gSubCacheSize;
static CorPromMetric* gRegSubCacheSize;
static CorPromMetric* gRegCacheSize;
static CorPromMetric* gPernotCacheSize;
static CorPromMetric* gEntityMapStoreSize;
static CorPromMetric* gEntityMapBytes;

//
// Where requests were processed - on the I/O thread that read them (inline) or handed to a worker.
// corRest counts; these follow it at every scrape (dispatchCounts).
//
static CorPromMetric*  dispatchInline;
static CorPromMetric*  dispatchWorker;

//
// The memory budget (src/app/coraine/memoryBudget.h): what it is, where the broker stands, and how many
// requests it turned away. Read at every scrape through memoryValuesFunc, which the broker sets - the
// budget lives in the app, not in this lib.
//
static CorPromMetric*  memBudget;
static CorPromMetric*  memUsed;
static CorPromMetric*  memResident;
static CorPromMetric*  memRefused;
static MetricsMemoryValuesFunc memoryValuesFunc = NULL;

#if COR_FEATURE_ENTITY_CACHE
//
// The entity cache (--entityCache): its own counters, read at every scrape. All 0 without the option
//
static CorPromMetric*  cacheHits;
static CorPromMetric*  cacheMisses;
static CorPromMetric*  cacheEvictions;
static CorPromMetric*  cacheEntities;
static CorPromMetric*  cacheBytes;
#endif

//
// The store's pause (src/app/coraine/storePause.h): paused or not, and the requests refused for it
//
static CorPromMetric*  storePaused;
static CorPromMetric*  storePauseRefused;
static MetricsStorePauseValuesFunc storePauseValuesFunc = NULL;

#if COR_FEATURE_SSE
//
// Server-Sent Events (src/lib/sse, doc/sse.md): the streams there, the events written on them, the
// streams refused. Read at every scrape through sseValuesFunc, which the broker sets.
//
static CorPromMetric*  sseStreams;
static CorPromMetric*  sseEvents;
static CorPromMetric*  sseRefused;
static MetricsSseValuesFunc sseValuesFunc = NULL;
#endif

//
// Distop forwarding — counters + latency histogram.
//
static CorPromMetric* distopForwarded;
static CorPromMetric* distopForwardFailed;
static CorPromMetric* distopLatency;

// End-to-end request latency — observed in the post-response hook.
// Buckets cover the fast path (a retrieve or a small query: tens of µs, hence 0.1 ms and 0.25 ms) and
// outliers out to a few seconds for distops and large batches.
static CorPromMetric* requestLatency;
static double       requestLatencyBuckets[] = { 0.0001, 0.00025, 0.0005, 0.001, 0.002, 0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1.0, 2.5 };

// Response body bytes, observed in the same post-response hook. The one
// HTTP-level number the broker did not have: request counts, error counts and
// latency were all here already, bytes were not. corRest renders the body and
// leaves its size in corRest.out.payloadSize, which is still valid when the
// hook runs (the hook fires before corRestStateRelease).
static CorPromMetric* responseBodyBytes;

// Buckets in seconds. Tuned for typical intra-DC HTTP roundtrips with
// tail coverage out to 5s to catch slow CPs. The +Inf bucket is added
// by corProm automatically.
static double distopLatencyBuckets[] = { 0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1.0, 2.5, 5.0 };

// Batch op item count — observed in metricsPreService when the op is
// one of the six /entityOperations/* batch ops and the payload tree
// is a JSON array.
static CorPromMetric* batchItemCount;
static double       batchItemCountBuckets[] = { 1, 5, 10, 25, 50, 100, 250, 500, 1000, 2500 };

// Mask of LdOp bits for the six /entityOperations/* batch ops
// (bits 12..17: create, upsert, update, delete, merge, query).
#define LD_OPS_BATCH_MASK ( (1ULL << 12) | (1ULL << 13) | (1ULL << 14) | \
                            (1ULL << 15) | (1ULL << 16) | (1ULL << 17) )



// -----------------------------------------------------------------------------
//
// The name and help-text table for each op bit. Kept as a simple array
// so the init loop stays readable. Name-bit mismatch is a compile-time
// bug if/when new LdOps are added — bump the table.
//
typedef struct OpMeta
{
  int         bit;
  const char* name;
  const char* help;
} OpMeta;

static const OpMeta opTable[] =
{
  //                                     bit, metric name,                                       help
  { 0,  "ngsild_entity_create_total",            "Entity creation requests (POST /entities)" },
  { 1,  "ngsild_entity_update_total",            "Entity legacy-update requests" },
  { 2,  "ngsild_entity_attrs_append_total",      "Attribute append requests (POST /entities/*/attrs)" },
  { 3,  "ngsild_entity_attrs_update_total",      "Attribute update requests (PATCH /entities/*/attrs*)" },
  { 4,  "ngsild_entity_merge_total",             "Entity merge requests (PATCH /entities/*)" },
  { 5,  "ngsild_entity_replace_total",           "Entity replace requests (PUT /entities/*)" },
  { 6,  "ngsild_entity_delete_total",            "Entity delete requests (DELETE /entities/*)" },
  { 7,  "ngsild_entity_attr_delete_total",       "Attribute delete requests" },
  { 8,  "ngsild_entity_attr_replace_total",      "Attribute replace requests (PUT /entities/*/attrs/*)" },
  { 9,  "ngsild_entity_purge_total",             "Entity purge requests (DELETE /entities)" },
  { 10, "ngsild_entity_retrieve_total",          "Entity retrieve requests (GET /entities/*)" },
  { 11, "ngsild_entity_query_total",             "Entity query requests (GET /entities)" },
  { 12, "ngsild_batch_create_total",             "Batch create requests" },
  { 13, "ngsild_batch_upsert_total",             "Batch upsert requests" },
  { 14, "ngsild_batch_update_total",             "Batch update requests" },
  { 15, "ngsild_batch_delete_total",             "Batch delete requests" },
  { 16, "ngsild_batch_merge_total",              "Batch merge requests" },
  { 17, "ngsild_batch_query_total",              "Batch query requests" },
  { 18, "ngsild_entity_types_get_total",         "Entity types listing" },
  { 19, "ngsild_entity_type_details_total",      "Entity type details" },
  { 20, "ngsild_entity_type_info_total",         "Entity type info" },
  { 21, "ngsild_attr_types_get_total",           "Attribute types listing" },
  { 22, "ngsild_attr_type_details_total",        "Attribute type details" },
  { 23, "ngsild_attr_type_info_total",           "Attribute type info" },
  { 24, "ngsild_subscription_create_total",      "Subscription create" },
  { 25, "ngsild_subscription_update_total",      "Subscription update" },
  { 26, "ngsild_subscription_retrieve_total",    "Subscription retrieve" },
  { 27, "ngsild_subscription_query_total",       "Subscription query" },
  { 28, "ngsild_subscription_delete_total",      "Subscription delete" },
  { 29, "ngsild_registration_create_total",      "CSource registration create" },
  { 30, "ngsild_registration_update_total",      "CSource registration update" },
  { 31, "ngsild_registration_retrieve_total",    "CSource registration retrieve" },
  { 32, "ngsild_registration_query_total",       "CSource registration query" },
  { 33, "ngsild_registration_delete_total",      "CSource registration delete" },
  { 34, "ngsild_csr_sub_create_total",           "CSR subscription create (§ 12.4)" },
  { 35, "ngsild_csr_sub_update_total",           "CSR subscription update (§ 12.4)" },
  { 36, "ngsild_csr_sub_retrieve_total",         "CSR subscription retrieve (§ 12.4)" },
  { 37, "ngsild_csr_sub_query_total",            "CSR subscription query (§ 12.4)" },
  { 38, "ngsild_csr_sub_delete_total",           "CSR subscription delete (§ 12.4)" }
};

static const int opTableSize = sizeof(opTable) / sizeof(opTable[0]);



// -----------------------------------------------------------------------------
//
// metricsInit -
//
bool metricsInit(void)
{
  if (initialized)
    return true;

  for (int i = 0; i < opTableSize; i++)
    reqCounterByOp[opTable[i].bit] = corPromCounterCreate(opTable[i].name, opTable[i].help);

  errors4xx = corPromCounterCreate("ngsild_errors_4xx_total",
                                 "Responses with 4xx status code (client-side error)");
  errors5xx = corPromCounterCreate("ngsild_errors_5xx_total",
                                 "Responses with 5xx status code (server-side error)");

  notifSent      = corPromCounterCreate("ngsild_notifications_sent_total",
                                      "Entity-subscription notifications POSTed (2xx reply)");
  notifFailed    = corPromCounterCreate("ngsild_notifications_failed_total",
                                      "Entity-subscription notifications that failed (non-2xx or no reply)");
  csrNotifSent   = corPromCounterCreate("ngsild_csource_notifications_sent_total",
                                      "CSR-subscription notifications POSTed (§ 12.4)");
  csrNotifFailed = corPromCounterCreate("ngsild_csource_notifications_failed_total",
                                      "CSR-subscription notifications that failed");

  gTenants            = corPromGaugeCreate("ngsild_tenants_total",
                                         "Number of tenants (including default)");
  gSubCacheSize       = corPromGaugeCreate("ngsild_subscription_cache_size",
                                         "Entity-subscriptions cached (sum across tenants)");
  gRegSubCacheSize    = corPromGaugeCreate("ngsild_csource_subscription_cache_size",
                                         "CSR-subscriptions cached (sum across tenants)");
  gRegCacheSize       = corPromGaugeCreate("ngsild_csource_registration_cache_size",
                                         "Context Source registrations cached (sum across tenants)");
  gPernotCacheSize    = corPromGaugeCreate("ngsild_pernot_cache_size",
                                         "Periodic-notification subscriptions cached (sum across tenants)");
  gEntityMapStoreSize = corPromGaugeCreate("ngsild_entity_map_store_size",
                                         "EntityMap store entries (sum across tenants)");
  gEntityMapBytes     = corPromGaugeCreate("ngsild_entity_map_bytes",
                                         "Memory the EntityMaps hold, automatic and requested (an estimate; the cap is --entityMapMemory)");

  dispatchInline      = corPromCounterCreate("ngsild_requests_inline_total",
                                           "Requests processed on the I/O thread that read them (see --noInline)");
  dispatchWorker      = corPromCounterCreate("ngsild_requests_worker_total",
                                           "Requests handed from their I/O thread to a worker thread");

  memBudget           = corPromGaugeCreate("ngsild_memory_budget_bytes",
                                         "Memory budget (--memoryLimit, else 85% of the container's limit); 0 = none");
  memUsed             = corPromGaugeCreate("ngsild_memory_used_bytes",
                                         "Memory counted against the budget: anonymous + shared (RssAnon + RssShmem)");
  memResident         = corPromGaugeCreate("ngsild_memory_resident_bytes",
                                         "The broker's resident set, file-backed pages included");
  memRefused          = corPromCounterCreate("ngsild_requests_refused_memory_total",
                                           "Requests refused (503) for being over the memory budget");
  storePaused         = corPromGaugeCreate("ngsild_store_paused",
                                         "1 while the store cannot keep a write (its log cannot be written to its disk) and writes are refused");
  storePauseRefused   = corPromCounterCreate("ngsild_requests_refused_store_paused_total",
                                           "Requests refused (503) while the store was paused");

#if COR_FEATURE_ENTITY_CACHE
  cacheHits           = corPromCounterCreate("ngsild_entity_cache_hits_total",
                                           "Entities read by id and served from the entity cache (--entityCache)");
  cacheMisses         = corPromCounterCreate("ngsild_entity_cache_misses_total",
                                           "Entities read by id that were not in the entity cache - read from the database");
  cacheEvictions      = corPromCounterCreate("ngsild_entity_cache_evictions_total",
                                           "Entities put out of the entity cache to make room (the least recently read)");
  cacheEntities       = corPromGaugeCreate("ngsild_entity_cache_entities",
                                         "Entities in the entity cache");
  cacheBytes          = corPromGaugeCreate("ngsild_entity_cache_bytes",
                                         "Memory the entity cache's entities take (the cap is --entityCache)");
#endif

#if COR_FEATURE_SSE
  sseStreams          = corPromGaugeCreate("ngsild_sse_streams",
                                         "Server-Sent Events streams there - open, or their 201 on its way (the cap is --sseStreams)");
  sseEvents           = corPromCounterCreate("ngsild_sse_events_total",
                                           "Notifications written as events on a Server-Sent Events stream");
  sseRefused          = corPromCounterCreate("ngsild_sse_streams_refused_total",
                                           "Subscriptions on urn:ngsi-ld:self refused (503): --sseStreams streams there, or the broker stopping");
#endif

  distopForwarded     = corPromCounterCreate("ngsild_distop_forwarded_total",
                                           "Distributed-op forward attempts (every outbound request)");
  distopForwardFailed = corPromCounterCreate("ngsild_distop_forward_failed_total",
                                           "Distributed-op forwards that failed (transport error or non-2xx)");
  distopLatency       = corPromHistogramCreate("ngsild_distop_forward_latency_seconds",
                                             "Distributed-op forward round-trip latency (seconds)",
                                             distopLatencyBuckets,
                                             sizeof(distopLatencyBuckets) / sizeof(distopLatencyBuckets[0]));

  responseBodyBytes   = corPromCounterCreate("ngsild_response_body_bytes_total",
                                           "Response body bytes rendered (sum over all requests)");

  requestLatency      = corPromHistogramCreate("ngsild_request_latency_seconds",
                                             "End-to-end request latency — service-routine processing time (seconds)",
                                             requestLatencyBuckets,
                                             sizeof(requestLatencyBuckets) / sizeof(requestLatencyBuckets[0]));

  batchItemCount      = corPromHistogramCreate("ngsild_batch_item_count",
                                             "Number of items per /entityOperations batch request",
                                             batchItemCountBuckets,
                                             sizeof(batchItemCountBuckets) / sizeof(batchItemCountBuckets[0]));

  initialized = true;
  return true;
}



// -----------------------------------------------------------------------------
//
// tenantCounts - walk each tenant's caches once per scrape and update gauges
//
static void tenantCounts(void)
{
  int tenants  = 0;
  int subs     = 0;
  int regSubs  = 0;
  int regs     = 0;
  int pernots  = 0;
  int maps     = 0;

  // tenant0 always exists
  for (Tenant* tP = &tenant0;
       tP != NULL;
       tP = (tP == &tenant0) ? tenantList : tP->next)
  {
    tenants++;

    LdSubCache*       sc   = (LdSubCache*)       tP->subCacheP;
    LdSubCache*       rsc  = (LdSubCache*)       tP->regSubCacheP;
    LdRegCache*       rc   = (LdRegCache*)       tP->regCacheP;
    LdPernotCache*    pc   = (LdPernotCache*)    tP->pernotCacheP;
    LdEntityMapStore* ems  = (LdEntityMapStore*) tP->entityMapStoreP;

    //
    // Each count under its cache's rdlock - they followed `next` with no lock, while requests
    // added and freed items. One lock at a time, so no lock order to keep.
    //
    if (sc != NULL)  { ldSubCacheRdLock(sc);  for (LdSubCacheItem* i = sc->itemList;  i != NULL; i = i->next) subs++;    ldSubCacheUnlock(sc);  }
    if (rsc != NULL) { ldSubCacheRdLock(rsc); for (LdSubCacheItem* i = rsc->itemList; i != NULL; i = i->next) regSubs++; ldSubCacheUnlock(rsc); }
    if (rc != NULL)  { ldRegCacheRdLock(rc);  for (LdRegCacheItem* i = rc->itemList;  i != NULL; i = i->next) regs++;    ldRegCacheUnlock(rc);  }
    if (pc != NULL)  { ldPernotCacheRdLock(pc); for (LdPernotItem* i = pc->head; i != NULL; i = i->next) pernots++; ldPernotCacheUnlock(pc); }
    if (ems != NULL) { ldEntityMapStoreRdLock(ems); for (LdEntityMap* i = ems->head; i != NULL; i = i->next) maps++; ldEntityMapStoreUnlock(ems); }
  }

  corPromGaugeSet(gTenants,          (double) tenants);
  corPromGaugeSet(gSubCacheSize,     (double) subs);
  corPromGaugeSet(gRegSubCacheSize,  (double) regSubs);
  corPromGaugeSet(gRegCacheSize,     (double) regs);
  corPromGaugeSet(gPernotCacheSize,  (double) pernots);
  corPromGaugeSet(gEntityMapStoreSize, (double) maps);
  corPromGaugeSet(gEntityMapBytes,     (double) ldEntityMapBytesTotal());
}



// -----------------------------------------------------------------------------
//
// metricsPreService -
//
bool metricsPreService(void)
{
  if (corRest.serviceP == NULL)
    return true;

  uint64_t op = corRest.serviceP->ldOp;
  if (op == 0)
    return true;

  int bit = __builtin_ctzll(op);
  if (bit >= 0 && bit < 64 && reqCounterByOp[bit] != NULL)
    corPromCounterInc(reqCounterByOp[bit]);

  // For batch ops, observe the array length so we can size payloads
  // in dashboards.
  if ((op & LD_OPS_BATCH_MASK) != 0 &&
      corRest.in.requestTree != NULL &&
      corRest.in.requestTree->type == CorArray)
  {
    int n = 0;
    for (CorNode* c = corRest.in.requestTree->value.head; c != NULL; c = c->next)
      n++;
    corPromHistogramObserve(batchItemCount, (double) n);
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// metricsPostResponse -
//
void metricsPostResponse(void)
{
  int sc = corRest.out.httpStatusCode;
  if (sc >= 500 && sc < 600)
    corPromCounterInc(errors5xx);
  else if (sc >= 400 && sc < 500)
    corPromCounterInc(errors4xx);

  if (corRest.out.payloadSize > 0)
    corPromCounterAdd(responseBodyBytes, corRest.out.payloadSize);

  // End-to-end request latency. requestStartTimeMono is CLOCK_MONOTONIC
  // nanoseconds (set by corRest on request entry — the CorRestState.h
  // comment that says "microseconds" is wrong; see corRestInit.c:384).
  // Guard the "never observed" case where the start time is 0.
  if (corRest.requestStartTimeMono != 0)
  {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    uint64_t nowNs   = (uint64_t) now.tv_sec * 1000000000ULL + (uint64_t) now.tv_nsec;
    double   latency = (double) (nowNs - corRest.requestStartTimeMono) / 1e9;
    corPromHistogramObserve(requestLatency, latency);
  }
}



// -----------------------------------------------------------------------------
//
// metricsNotificationSent -
//
void metricsNotificationSent(bool success)
{
  if (success) corPromCounterInc(notifSent);
  else         corPromCounterInc(notifFailed);
}



// -----------------------------------------------------------------------------
//
// metricsCsrNotificationSent -
//
void metricsCsrNotificationSent(bool success)
{
  if (success) corPromCounterInc(csrNotifSent);
  else         corPromCounterInc(csrNotifFailed);
}



// -----------------------------------------------------------------------------
//
// metricsDistopForward -
//
void metricsDistopForward(double latencySec, bool success)
{
  corPromCounterInc(distopForwarded);
  if (!success)
    corPromCounterInc(distopForwardFailed);
  corPromHistogramObserve(distopLatency, latencySec);
}



// -----------------------------------------------------------------------------
//
// dispatchCounts - bring the dispatch counters up to corRest's
//
// A counter only goes up, so what is added is what happened since the last scrape; the mutex keeps
// two scrapes at once from adding the same requests twice.
//
static void dispatchCounts(void)
{
  static pthread_mutex_t mtx          = PTHREAD_MUTEX_INITIALIZER;
  static uint64_t        inlineSeen   = 0;
  static uint64_t        workerSeen   = 0;
  uint64_t               inlineN;
  uint64_t               workerN;

  pthread_mutex_lock(&mtx);
  corRestDispatchCounts(&inlineN, &workerN);
  corPromCounterAdd(dispatchInline, (int64_t) (inlineN - inlineSeen));
  corPromCounterAdd(dispatchWorker, (int64_t) (workerN - workerSeen));
  inlineSeen = inlineN;
  workerSeen = workerN;
  pthread_mutex_unlock(&mtx);
}



// -----------------------------------------------------------------------------
//
// metricsMemoryValuesSet - where the memory figures come from
//
void metricsMemoryValuesSet(MetricsMemoryValuesFunc fn)
{
  memoryValuesFunc = fn;
}



// -----------------------------------------------------------------------------
//
// metricsStorePauseValuesSet - where the store-pause figures come from
//
void metricsStorePauseValuesSet(MetricsStorePauseValuesFunc fn)
{
  storePauseValuesFunc = fn;
}



// -----------------------------------------------------------------------------
//
// storePauseCounts - the pause gauge, and the refused counter brought up to date (as memoryCounts)
//
static void storePauseCounts(void)
{
  static pthread_mutex_t mtx         = PTHREAD_MUTEX_INITIALIZER;
  static uint64_t        refusedSeen = 0;
  bool                   paused;
  uint64_t               refused;

  if (storePauseValuesFunc == NULL)
    return;

  storePauseValuesFunc(&paused, &refused);
  corPromGaugeSet(storePaused, paused ? 1.0 : 0.0);

  pthread_mutex_lock(&mtx);
  corPromCounterAdd(storePauseRefused, (int64_t) (refused - refusedSeen));
  refusedSeen = refused;
  pthread_mutex_unlock(&mtx);
}



// -----------------------------------------------------------------------------
//
// memoryCounts - the memory gauges, and the refused counter brought up to date (as dispatchCounts)
//
static void memoryCounts(void)
{
  static pthread_mutex_t mtx         = PTHREAD_MUTEX_INITIALIZER;
  static uint64_t        refusedSeen = 0;
  uint64_t               budget;
  uint64_t               used;
  uint64_t               resident;
  uint64_t               refused;

  if (memoryValuesFunc == NULL)
    return;

  memoryValuesFunc(&budget, &used, &resident, &refused);
  corPromGaugeSet(memBudget,   (double) budget);
  corPromGaugeSet(memUsed,     (double) used);
  corPromGaugeSet(memResident, (double) resident);

  pthread_mutex_lock(&mtx);
  corPromCounterAdd(memRefused, (int64_t) (refused - refusedSeen));
  refusedSeen = refused;
  pthread_mutex_unlock(&mtx);
}



#if COR_FEATURE_ENTITY_CACHE
// -----------------------------------------------------------------------------
//
// entityCacheCounts - the gauges, and the counters brought up to date (as memoryCounts)
//
static void entityCacheCounts(void)
{
  static pthread_mutex_t  mtx = PTHREAD_MUTEX_INITIALIZER;
  static EntityCacheStats seen;
  EntityCacheStats        now;

  pthread_mutex_lock(&mtx);                          // around the read as well: two scrapes, the older figures last
  entityCacheStats(&now);
  corPromCounterAdd(cacheHits,      (int64_t) (now.hits      - seen.hits));
  corPromCounterAdd(cacheMisses,    (int64_t) (now.misses    - seen.misses));
  corPromCounterAdd(cacheEvictions, (int64_t) (now.evictions - seen.evictions));
  corPromGaugeSet(cacheEntities, (double) now.entities);
  corPromGaugeSet(cacheBytes,    (double) now.bytes);
  seen = now;
  pthread_mutex_unlock(&mtx);
}
#endif



#if COR_FEATURE_SSE
// -----------------------------------------------------------------------------
//
// metricsSseValuesSet - where the Server-Sent Events figures come from
//
void metricsSseValuesSet(MetricsSseValuesFunc fn)
{
  sseValuesFunc = fn;
}



// -----------------------------------------------------------------------------
//
// sseCounts - the streams gauge, and the two counters brought up to date (as memoryCounts)
//
static void sseCounts(void)
{
  static pthread_mutex_t mtx         = PTHREAD_MUTEX_INITIALIZER;
  static uint64_t        eventsSeen  = 0;
  static uint64_t        refusedSeen = 0;
  uint64_t               streams;
  uint64_t               events;
  uint64_t               refused;

  if (sseValuesFunc == NULL)
    return;

  sseValuesFunc(&streams, &events, &refused);
  corPromGaugeSet(sseStreams, (double) streams);

  pthread_mutex_lock(&mtx);
  corPromCounterAdd(sseEvents,  (int64_t) (events  - eventsSeen));
  corPromCounterAdd(sseRefused, (int64_t) (refused - refusedSeen));
  eventsSeen  = events;
  refusedSeen = refused;
  pthread_mutex_unlock(&mtx);
}
#endif



#if COR_FEATURE_DB_INDEXES
// -----------------------------------------------------------------------------
//
// The declared indexes (doc/installation.md, "Declared indexes"): what GET /admin/indexes shows, one series
// per declaration and tenant. Read from the store at every scrape (db.indexList) and written here, after
// corProm's metrics - a series comes and goes with its declaration, and corProm's metrics have no labels.
//
//   ngsild_index_built            1: the index is there (corDB builds it at the first query that can use it)
//   ngsild_index_entries          the values in it (corDB)
//   ngsild_index_bytes            its size
//   ngsild_index_accesses_total   the q terms it served (corDB); mongoc: the uses of its two indexes (value,
//                                 datasetId marker) as MongoDB counts them - $indexStats, since mongod started -
//                                 a query MongoDB's planner answers with another index uses neither
//   ngsild_index_updates_total    the writes that changed it (corDB)
//
// The history's (GET /admin/troeIndexes, troe.indexList): ngsild_troe_index_built, _bytes, _accesses_total -
// timescale: the index scans Postgres counted (pg_stat_user_indexes), its indexes made in the database too.
//
// Labels: id, attribute ("" for an index of every attribute), type (a declaration narrowed to one), tenant
// ("" = the default), snapshot (a Snapshot's store) - the names compacted with the core @context.
//
typedef struct IndexSeries
{
  const char* name;
  const char* member;
  const char* promType;
  const char* help;
} IndexSeries;

static const IndexSeries indexSeries[] =
{
  { "ngsild_index_built",          "built",    "gauge",   "Declared index there: 1, else 0 (corDB builds one at the first query that can use it)" },
  { "ngsild_index_entries",        "entries",  "gauge",   "Values in a declared index" },
  { "ngsild_index_bytes",          "bytes",    "gauge",   "Size of a declared index" },
  { "ngsild_index_accesses_total", "accesses", "counter", "q terms a declared index served (mongoc: the uses of its two MongoDB indexes, since the database server started)" },
  { "ngsild_index_updates_total",  "updates",  "counter", "Writes that changed a declared index" },
  { NULL, NULL, NULL, NULL }
};

static const IndexSeries troeIndexSeries[] =
{
  { "ngsild_troe_index_built",          "built",    "gauge",   "Index of the history that serves q there: 1, else 0" },
  { "ngsild_troe_index_bytes",          "bytes",    "gauge",   "Size of an index of the history that serves q" },
  { "ngsild_troe_index_accesses_total", "accesses", "counter", "Scans of an index of the history that serves q (timescale: Postgres's count, its chunks' added up)" },
  { NULL, NULL, NULL, NULL }
};



// -----------------------------------------------------------------------------
//
// Out - the text written; buf == NULL: only measured
//
typedef struct Out
{
  char*  buf;
  int    size;
  int    len;
} Out;

static void outAdd(Out* oP, const char* fmt, ...)
{
  //
  // Measured only: written into none, a byte that is thrown away - never vsnprintf(NULL, 0). That is valid C,
  // but gcc's fortify check (-Werror=format-truncation) refuses a NULL destination it can see, and an aarch64
  // PGO build (the arm64 image) sees it
  //
  char    none[1];
  char*   to   = (oP->buf != NULL)? &oP->buf[oP->len]    : none;
  int     room = (oP->buf != NULL)? oP->size - oP->len : (int) sizeof(none);
  va_list ap;

  va_start(ap, fmt);
  int n = vsnprintf(to, (room > 0)? room : 0, fmt, ap);
  va_end(ap);

  if (n > 0)
    oP->len += n;
}



// -----------------------------------------------------------------------------
//
// labelAdd - name="value", the value escaped as the text format says (backslash, double quote, newline)
//
static void labelAdd(Out* oP, const char* comma, const char* name, const char* value)
{
  outAdd(oP, "%s%s=\"", comma, name);

  for (const char* cP = value; *cP != 0; ++cP)
  {
    if      (*cP == '\\') outAdd(oP, "\\\\");
    else if (*cP == '"')  outAdd(oP, "\\\"");
    else if (*cP == '\n') outAdd(oP, "\\n");
    else                  outAdd(oP, "%c", *cP);
  }

  outAdd(oP, "\"");
}



// -----------------------------------------------------------------------------
//
// stringOf - a declaration's member, NULL if not there
//
static const char* stringOf(CorNode* nP, const char* name)
{
  CorNode* mP = corTreeLookup(nP, name);

  return ((mP != NULL) && (mP->type == CorString))? mP->value.s : NULL;
}



// -----------------------------------------------------------------------------
//
// indexSeriesWrite - every series of the declared indexes
//
static void indexSeriesWrite(Out* oP, CorNode* arrayP, const IndexSeries* seriesV)
{
  CorLdContext* coreP = corLdCoreContext();

  for (const IndexSeries* sP = seriesV; sP->name != NULL; sP++)
  {
    bool header = false;

    for (CorNode* declP = arrayP->value.head; declP != NULL; declP = declP->next)
    {
      const char* id      = stringOf(declP, "id");
      const char* attr    = stringOf(declP, "attribute");
      const char* type    = stringOf(declP, "type");
      CorNode*    tenantsP = corTreeLookup(declP, "tenants");

      if ((id == NULL) || (tenantsP == NULL) || (tenantsP->type != CorArray))
        continue;

      for (CorNode* tP = tenantsP->value.head; tP != NULL; tP = tP->next)
      {
        CorNode*    valueP   = corTreeLookup(tP, sP->member);
        const char* tenant   = stringOf(tP, "tenant");
        const char* snapshot = stringOf(tP, "snapshot");
        int64_t     value;

        if      (valueP == NULL)              continue;  // not a figure of this store (mongoc: entries, updates)
        else if (valueP->type == CorInt)      value = valueP->value.i;
        else if (valueP->type == CorBoolean)  value = (valueP->value.b == true)? 1 : 0;
        else                                  continue;

        if (header == false)
        {
          outAdd(oP, "# HELP %s %s\n# TYPE %s %s\n", sP->name, sP->help, sP->name, sP->promType);
          header = true;
        }

        outAdd(oP, "%s{", sP->name);
        labelAdd(oP, "",  "id",        id);
        labelAdd(oP, ",", "attribute", (attr != NULL)? corLdCompact(coreP, attr, &corRest.kalloc) : "");
        if (type != NULL)
          labelAdd(oP, ",", "type", corLdCompact(coreP, type, &corRest.kalloc));
        labelAdd(oP, ",", "tenant", (tenant != NULL)? tenant : "");
        if (snapshot != NULL)
          labelAdd(oP, ",", "snapshot", snapshot);
        outAdd(oP, "} %lld\n", (long long) value);
      }
    }
  }
}



// -----------------------------------------------------------------------------
//
// indexMetrics - the declared indexes' series, in corRest.kalloc - NULL if none (*lenP: their length)
//
static char* indexMetrics(int* lenP)
{
  CorNode* arrayP     = NULL;
  CorNode* troeArrayP = NULL;

  *lenP = 0;

  if ((db.indexList == NULL) || (db.indexList(&arrayP) != DB_OK) || (arrayP == NULL) || (arrayP->value.head == NULL))
    arrayP = NULL;
  if ((troe.indexList == NULL) || (troe.indexList(&troeArrayP) != DB_OK) || (troeArrayP == NULL) || (troeArrayP->value.head == NULL))
    troeArrayP = NULL;

  Out out = { NULL, 0, 0 };

  for (int pass = 0; pass < 2; pass++)               // measured, then written
  {
    if (arrayP != NULL)
      indexSeriesWrite(&out, arrayP, indexSeries);
    if (troeArrayP != NULL)
      indexSeriesWrite(&out, troeArrayP, troeIndexSeries);

    if (out.len == 0)
      return NULL;

    if (pass == 0)
    {
      out.size = out.len + 1;
      out.len  = 0;
      out.buf  = (char*) corAlloc(&corRest.kalloc, out.size);
      if (out.buf == NULL)
        return NULL;
    }
  }

  *lenP = out.len;
  return out.buf;
}
#endif



// -----------------------------------------------------------------------------
//
// metricsRender -
//
bool metricsRender(void)
{
  tenantCounts();
  dispatchCounts();
  memoryCounts();
#if COR_FEATURE_ENTITY_CACHE
  entityCacheCounts();
#endif
  storePauseCounts();
#if COR_FEATURE_SSE
  sseCounts();
#endif

  //
  // +1 for the terminating NUL. corPromRenderSize() reports the payload EXCLUDING
  // it, and corPromRender is built on snprintf, which always writes one - so a
  // buffer of exactly bufSize loses its final byte, and that byte is the newline
  // ending the last metric. The result parses as binary rather than as the
  // Prometheus text format, and corPromRender cannot report it: on an exact fit it
  // returns the same length it would have returned had everything fitted.
  //
  char* indexBuf = NULL;
  int   indexLen = 0;

#if COR_FEATURE_DB_INDEXES
  indexBuf = indexMetrics(&indexLen);
#endif

  //
  // The metrics move while this runs: a counter that has gained a digit since corPromRenderSize makes the render longer than
  // the buffer. corPromRender gives the length it needs, not the one it wrote: then again, in a buffer of that size and
  // some more.
  //
  // bufSize + 1 for corPromRender too - this is the buffer LENGTH, which is what snprintf
  // sizes against. Widening the allocation without widening this changes nothing.
  //
  int   bufSize  = corPromRenderSize();
  int   rendered = 0;
  char* buf      = NULL;

  while (true)
  {
    buf = (char*) corAlloc(&corRest.kalloc, (long long) bufSize + indexLen + 1);

    if (buf != NULL)
      rendered = corPromRender(buf, bufSize + 1);

    if ((buf == NULL) || (rendered < 0))
    {
      corRest.out.httpStatusCode = 500;
      return true;
    }

    if (rendered <= bufSize)
      break;

    bufSize = rendered + 256;
  }

  if (indexBuf != NULL)
  {
    memcpy(&buf[rendered], indexBuf, indexLen + 1);
    rendered += indexLen;
  }

  corRest.out.payload        = buf;
  corRest.out.payloadSize    = rendered;
  corRest.out.contentType    = "text/plain; version=0.0.4";
  corRest.out.httpStatusCode = 200;
  return true;
}
