#ifndef TROE_TROEDRIVER_H_
#define TROE_TROEDRIVER_H_

//
// FILE            TroeDriver.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Plugin interface for Temporal Representation of Entities (NGSI-LD § 11.3.3 /
// § 11.2+). Mirrors the shape of db/DbDriver.h. The plugin owns hot/cold
// tier routing; the broker hands events one-at-a-time via the defer queue.
//

#include <stdint.h>                                       // uint64_t
#include <stdbool.h>                                      // bool

#include "corAlloc/CorAlloc.h"                            // CorAlloc
#include "corArgs/CorArg.h"                               // CorArg
#include "corTree/CorNode.h"                              // CorNode

#include "db/Tenant.h"                                    // Tenant
#include "db/DbDriver.h"                                  // DbIndexListFunc, DbIndexAddFunc, DbIndexDeleteFunc



// -----------------------------------------------------------------------------
//
// Error codes — same convention as DbDriver.
//
#define TROE_OK         0
#define TROE_ERR        -1
#define TROE_NOT_FOUND  -2
#define TROE_UPDATED    1   // entityTemporalCreate found a pre-existing entity and appended (§ 11.2.2.4)



// -----------------------------------------------------------------------------
//
// TroeOp - what kind of event is being recorded.
//
// Single timestamp per row; the op disambiguates "what does ts mean".
// Note: there is no 'observed' op — a value-confirmation with a fresh
// observedAt is still a 'modified' event with the new observedAt as a
// column. Distinct row-types only for state transitions.
//
typedef enum
{
  TroeOpEntityCreated  = 1,
  TroeOpEntityReplaced = 2,
  TroeOpEntityDeleted  = 3,
  TroeOpAttrCreated    = 11,
  TroeOpAttrModified   = 12,
  TroeOpAttrReplaced   = 13,
  TroeOpAttrDeleted    = 14
} TroeOp;



// -----------------------------------------------------------------------------
//
// TroeEvent - one queued event awaiting persistence.
//
// Filled at write time by service routines (via troeDeferEntityEvent /
// troeDeferAttrEvent) and consumed post-response by troeDispatchPending.
//
// Lifetime: the event and its referenced strings/trees must live until the
// post-response dispatch runs. Allocate from the per-request kalloc arena.
//
typedef struct TroeEvent
{
  TroeOp             op;
  Tenant*            tenantP;

  // Entity-level fields (always present)
  const char*        entityId;
  const char*        entityType;
  uint64_t           modifiedAtNs;     // broker-receipt time

  // Attribute-level fields (NULL on entity-level ops)
  const char*        attrName;          // expanded IRI
  const char*        datasetId;         // empty string for the default instance
  CorNode*           attrSnapshot;      // value + observedAt + sub-attrs (post-merge)

  // Optional entity-level snapshot (used for replaced / created when the
  // plugin wants the full body without re-fetching).
  CorNode*           entitySnapshot;

  struct TroeEvent*  next;

  //
  // An imported instance (src/lib/migrate, coraine-import) keeps the identity and the creation time it
  // had in the store it came from: instanceId and createdAtNs. NULL / 0 for every live write - the
  // plugin then generates the id and takes createdAt from modifiedAtNs, as always. Last in the
  // struct: a plugin built against an older header never reads them.
  //
  const char*        instanceId;
  uint64_t           createdAtNs;
} TroeEvent;



// -----------------------------------------------------------------------------
//
// TroeQueryFilter - compiled form of all temporal-query URL params.
//
// Filled in by the temporal-query service routine, consumed by the plugin's
// entityTemporalQuery / entityTemporalRetrieve. Skeleton only — fields
// arrive as the read path lands.
//
typedef struct TroeQueryFilter
{
  // Time window (§ 11.3.3.4 — timerel + timeAt + endTimeAt)
  const char*  timerel;       // "before" | "after" | "between" — NULL = no time filter
  const char*  timeAtIso;     // raw ISO8601 (parameterised into SQL as ::timestamptz)
  const char*  endTimeAtIso;  // raw ISO8601 (only when timerel=between)

  // Which timestamp axis: "observedAt" (default) | "modifiedAt" | "createdAt"
  const char*  timeproperty;

  // ?attrs= — NULL-terminated array of expanded IRIs, NULL when no filter
  char**       attrV;

  // § 6.4.7.3 temporal pagination: lastN = per-attribute limit in
  // descending order, firstN = same in ascending order (both 0 = unset;
  // mutually exclusive — validated at the API surface). offsetN skips
  // that many instances per attribute in the chosen order.
  int          lastN;
  int          firstN;
  int          offsetN;

  // ?q= compiled to a SQL WHERE fragment (EXISTS-subqueries against
  // troe_attrs keyed on the outer entity_id $1). NULL = no q filter.
  // Service routine produces this via troeQTreeToSql(); plugin AND-
  // merges it into its WHERE, with its window where each EXISTS has /*W*/.
  const char*  qSqlPredicate;

  // ?q= parsed (an LdQNode*), for a store that evaluates it itself rather than in SQL (--troe corDB).
  // Set together with qSqlPredicate; NULL = no q filter.
  void*        qTree;

  // Multi-entity entity selectors (only consumed by entityTemporalQuery,
  // ignored by entityTemporalRetrieve which uses an explicit entityId).
  char**       idV;          // NULL-terminated list of entity-id URIs
  const char*  idPattern;    // POSIX regex for entity id
  char**       typeV;        // NULL-terminated list of expanded type IRIs

  // Pagination (multi-entity query only).
  int          limit;        // 0 = unset (caller defaults) OR explicit 0 — see limitGiven
  int          offset;       // 0 = unset
  bool         count;        // ?count=true — fill TroeRangeInfo.entityCount (§ 6.4.6)
  bool         limitGiven;   // limit URL param was present → limit==0 is an explicit count-only page

  // Per-entity attribute-instance cap (TS 104-176 § 6.4.7.3 temporal pagination).
  // Applied when ?lastN is NOT supplied; ignored when lastN > 0.
  // 0 → caller uses the plugin's hardcoded default.
  int          instanceCap;

  // ?datasetId= — NULL-terminated list of datasetId tokens. Each entry is
  // either a URI or the literal "@none" (matching the default-instance
  // empty-string column). NULL = no datasetId filter.
  char**       datasetIdV;

  // Geo query (§ 7.2.4 / § 11.3.3). When geoRelType != 0 the plugin pushes
  // the geospatial restriction down to SQL (PostGIS) — checked against the
  // GeoProperty instances that fall within the temporal window. geoRelType
  // carries LdGeoRelType values (0 = none); kept as int so this plugin
  // interface stays independent of the Ngsild library.
  int          geoRelType;       // 0 = no geo filter (LdGeoRelType)
  double       geoMaxDistance;   // near: -1 = unset
  double       geoMinDistance;   // near: -1 = unset
  const char*  geoGeometry;      // reference geometry type ("Point", "Polygon", ...)
  const char*  geoCoordinates;   // reference coordinates (JSON array string)
  const char*  geoProperty;      // geoproperty attr_name (expanded IRI; default "location")

  // § 5.3.2.7 aggregatedValues, computed IN the store instead of by the
  // renderHook (multi-entity query only). Set by the service routine only when
  // nothing downstream needs the raw instances (no orderBy, no registrations to
  // merge). The plugin may still decline - it then returns the raw instances
  // as always and the renderHook aggregates them. An aggregated attribute comes
  // back as an object, which ldToAggregatedValues leaves alone.
  bool         aggrPushdown;
  char**       aggrMethodsV;     // NULL-terminated, validated (§ 5.3.2.7)
  uint32_t     aggrPeriodMonths; // aggrPeriodDuration, split as LdDuration
  uint64_t     aggrPeriodNs;     //   both 0: one bucket over the whole window
  uint64_t     timeAtNs;         // timeAtIso as epoch ns (0 = unset)
  uint64_t     endTimeAtNs;      // endTimeAtIso as epoch ns (0 = unset)

  // scopeQ — grows as the read path lands
  void*        opaque;

  // ?q= as a predicate on one troe_attrs row (troeQTreeToRowSql): an entity's
  // temporal representation holds only the instances that meet q (§ 11.3.3).
  // Set together with qSqlPredicate. Last in the struct: a store built against
  // an older header never reads it.
  const char*  qRowPredicate;

  //
  // maxBytes - the byte budget of the fetch (--maxResponseSize; 0 = none), as DbQueryFilter.maxBytes
  //
  // The plugin adds up the size of each instance AS IT FETCHES IT (timescale: the text of the row's
  // values, corDB: the instance's stored record) and of an entity as the sum of its instances:
  //
  //   - a query: the entities in their order, each whole (every instance its page gives it) or not
  //     at all - the page ends before the entity that does not fit. budgetFetched says how many of
  //     the result set's positions the page took (offset + budgetFetched is where the next one starts);
  //   - the FIRST entity of a query that does not fit whole, and the entity of a retrieve: its
  //     instances cut to the K per attribute that fit - the same K for every attribute, in the
  //     page's order, as a smaller instance limit. TroeRangeInfo.size = K and hasMore = true, so the
  //     temporal pagination Link (§ 6.4.7.3) points at offsetN + K.
  //
  // budgetHit: either of the two happened. With nothing returned it means not even one instance of
  // every attribute fits - for the caller to refuse (403 TooManyResults).
  //
  // Last in the struct: a store built against an older header never reads them.
  //
  int64_t      maxBytes;         // input: 0 = no budget
  bool         budgetHit;        // OUTPUT: the budget ended the page or cut the entity's instances
  int          budgetFetched;    // OUTPUT (query): result-set positions the page took - set when budgetHit

  //
  // idsOnly - the caller wants the matching ENTITIES, not their history: an EntityMap of a temporal query
  // (/temporal/entityMaps) - its entity ids. A store may then answer each entity as { "id" } (and
  // "type") without reading its attribute instances; a store that does not look at the flag answers the
  // whole temporal representation, and the caller takes the ids from that. The page's selection is the
  // same either way: the entity selector, the window, q, geo.
  //
  bool         idsOnly;

  //
  // Several EntitySelectors (a POST Query, § 5.2.6.6.3): an entity matches when ONE of them does - its ids (or,
  // without ids, its idPattern) and its type selection (corNgsild's ldEntityMatchSelectors). idV and idPattern
  // are then NULL, and typeV holds all their types in OR (none when one is "*") - a superset a store may narrow
  // with first. NULL / 0: no selectors. TROE_FILTER_SELECTORS says a header has them. Last in the struct: a store
  // built against an older header never reads them.
  //
  struct LdEntitySelector* selectorV;
  int                      selectorCount;
} TroeQueryFilter;

#define TROE_FILTER_SELECTORS



// -----------------------------------------------------------------------------
//
// TROE_QUERY_FILTER_MAX_BYTES - this header has TroeQueryFilter.maxBytes, budgetHit and budgetFetched
//
// A plugin built outside this tree (corDB) tests it, so it builds against a coraine with and without them.
//
#define TROE_QUERY_FILTER_MAX_BYTES



// -----------------------------------------------------------------------------
//
// TroeRangeInfo - response-level temporal pagination info.
//
// Out-param populated by the plugin. Two independent dimensions coexist
// (RFC 8288 multiple Link headers):
//   * § 6.4.7.3 TEMPORAL pagination — `hasMore` set when instances remain
//     beyond the returned page in the pagination direction; service routine
//     emits Link rel="intervalafter"/"intervalbefore". Bounds are formatted
//     ISO (kept for diagnostics).
//   * § 6.4.7.2 GENERAL pagination — `moreEntities` set when matching
//     entities remain beyond this entity page; service routine emits Link
//     rel="next"/"prev". `entityCount` is the total number of matching
//     ENTITIES (§ 6.4.6, for NGSILD-Results-Count) when ?count was
//     requested, else -1.
//
typedef struct TroeRangeInfo
{
  bool         hasMore;          // instances remain beyond this page (per § 6.4.7.3 direction)
  const char*  rangeStartIso;    // earliest timestamp returned (forward) / latest (backward)
  const char*  rangeEndIso;      // latest timestamp returned (forward) / earliest (backward)
  int          size;             // effective per-attribute page limit (firstN/lastN/default cap)

  bool         moreEntities;     // matching entities remain beyond this page (§ 6.4.7.2)
  long         entityCount;      // total matching entities (§ 6.4.6); -1 when ?count absent
  bool         aggregated;       // the answer is aggregated (TroeQueryFilter.aggrPushdown), not instances to aggregate
} TroeRangeInfo;



// -----------------------------------------------------------------------------
//
// Function pointer types
//
typedef int  (*TroeInitFunc)(void);
typedef void (*TroeCloseFunc)(void);
typedef int  (*TroeTenantSetupFunc)(Tenant* tenantP);
typedef int  (*TroeTenantDropFunc)(Tenant* tenantP);
typedef int  (*TroeMigrateFunc)(Tenant* tenantP);

//
// One-event write entry-points. The plugin chooses whether to batch
// internally (e.g. a per-thread bulk that flushes at end-of-dispatch).
//
typedef int  (*TroeAttrEventFunc)(const TroeEvent* evP);
typedef int  (*TroeEntityEventFunc)(const TroeEvent* evP);

//
// Bulk variant — drained as a single linked list per request. Drivers
// that benefit from one-shot writes (timescale COPY, parquet append) use
// this; simple drivers can ignore it and rely on the per-event path.
//
typedef int  (*TroeEventListFunc)(const TroeEvent* listHead, int count);

//
// Read entry-points.
//
typedef int  (*TroeEntityTemporalQueryFunc)(Tenant* tenantP, TroeQueryFilter* fP,
                                            CorNode** resultPP, TroeRangeInfo* rangeOut);
typedef int  (*TroeEntityTemporalRetrieveFunc)(Tenant* tenantP, const char* entityId,
                                               TroeQueryFilter* fP, CorNode** resultPP,
                                               TroeRangeInfo* rangeOut);

//
// Delete the entire temporal evolution of one entity (§ 11.2.7).
// Returns TROE_OK on success, TROE_NOT_FOUND when the entity has no
// rows in TRoE, TROE_ERR on DB failure.
//
typedef int  (*TroeEntityTemporalDeleteFunc)(Tenant* tenantP, const char* entityId);

//
// Delete one attribute from the temporal evolution (§ 11.2.4).
// Match: entityId + attrName (expanded IRI). Optional datasetId narrows
// to a single instance set; when NULL + deleteAll==false, only the
// default dataset is removed; when deleteAll==true, all datasets.
//
typedef int  (*TroeEntityTemporalAttrDeleteFunc)(Tenant* tenantP, const char* entityId,
                                                 const char* attrName,
                                                 const char* datasetId, bool deleteAll);

//
// Create / Add — both insert into the TRoE store via raw EntityTemporal
// trees, bypassing the current-state DB. The plugin treats each row as
// an authoritative historical record (ie. doesn't generate side-effects
// like fanout). NULL implementation → 501 from the service routine.
//
// rootP is the (already JSON-LD expanded) EntityTemporal root.
//
typedef int  (*TroeEntityTemporalCreateFunc)(Tenant* tenantP, CorNode* rootP);
typedef int  (*TroeEntityTemporalAttrsAddFunc)(Tenant* tenantP, const char* entityId,
                                               CorNode* rootP);

//
// Modify / delete one specific attribute instance, identified by its
// system-generated instanceId (§ 11.2.5, § 11.2.6).
//
// Modify: replaces the row's value-bearing columns with values extracted
// from the EntityTemporal-Fragment's single instance (rootP); modified_at
// is bumped to the request time. createdAt is preserved by the schema's
// pre-existing values (no column for createdAt; modified_at after this
// call is the new modifiedAt; the row's ageless creation marker is its
// initial modified_at — but since the spec says createdAt should remain,
// we leave the existing modified_at untouched and bump only the
// value/observed columns. See implementation comment.)
//
// Delete: removes one row. Returns TROE_NOT_FOUND if no instance with
// that id exists for the (entity, attr) pair.
//
typedef int  (*TroeEntityTemporalInstanceModifyFunc)(Tenant* tenantP,
                                                     const char* entityId,
                                                     const char* attrName,
                                                     const char* instanceId,
                                                     CorNode* rootP);
typedef int  (*TroeEntityTemporalInstanceDeleteFunc)(Tenant* tenantP,
                                                     const char* entityId,
                                                     const char* attrName,
                                                     const char* instanceId);

typedef void (*TroeVersionInfoFunc)(CorAlloc* allocP, CorNode* root);

//
// Dev/test helper: dump recent events captured by the plugin (e.g. corDB).
// Production plugins (timescale, parquet) leave it NULL — admin route
// returns 501. Allocates onto allocP, appends children to root.
//
typedef void (*TroeDumpInfoFunc)(CorAlloc* allocP, CorNode* root);

//
// TroePingFunc - is the temporal store reachable? TROE_OK if it answered within timeoutMs, else TROE_ERR
//
// As DbPingFunc (db/DbDriver.h): for the health port, from a thread of its own, on a connection of its
// own - never a pooled one. NULL: nothing to reach (none, corDB).
//
typedef int  (*TroePingFunc)(int timeoutMs);



// -----------------------------------------------------------------------------
//
// TroeHistoryStatus - is the history being recorded? For a plugin that records out of the request
// (--troe timescale's writers): what it holds that is not recorded yet, and what it lost
//
typedef struct TroeHistoryStatus
{
  bool     recording;      // false: the plugin's database cannot be reached - the history is held, then lost
  int64_t  downForMs;      // how long it has not been recording - 0 while recording
  int64_t  heldBytes;      // the history taken and not recorded yet
  int64_t  lostRows;       // rows of history lost since the start
} TroeHistoryStatus;

typedef void (*TroeHistoryStatusFunc)(TroeHistoryStatus* sP);



// -----------------------------------------------------------------------------
//
// The entity AS IT WAS at a point in time - the timepoint resources (/temporal/timepoint/entities[/{id}],
// /temporal/timepoint/entityOperations/query): Core API retrieve and query, evaluated at atNs
//
// The answer is in the store's own model - what db.entityRetrieve / db.entityQuery give - so the broker
// projects and renders it as a Core API answer. The axis is the timeline atNs is on:
//   TROE_AT_MODIFIED  system time - what the broker held at atNs: each attribute's last write at or before it
//   TROE_AT_OBSERVED  observedAt - each attribute's last observation at or before it (an instance without
//                     observedAt: its modifiedAt). Whether the entity existed is system time either way.
// TROE_OK, TROE_NOT_FOUND (retrieve: no entity at atNs), TROE_ERR.
//
#define TROE_AT_MODIFIED  0
#define TROE_AT_OBSERVED  1

struct DbQueryFilter;

typedef int (*TroeEntityAtRetrieveFunc)(Tenant* tenantP, const char* entityId, uint64_t atNs, int axis, CorNode** entityPP);
typedef int (*TroeEntityAtQueryFunc)(Tenant* tenantP, struct DbQueryFilter* filterP, uint64_t atNs, int axis, CorNode** arrayPP);



// -----------------------------------------------------------------------------
//
// TroeDriver -
//
typedef struct TroeDriver
{
  const char*                       alias;        // short plugin name (e.g. "timescale")
  const char*                       version;
  CorArg*                           args;         // plugin-contributed CLI args (NULL if none)

  TroeInitFunc                      init;
  TroeCloseFunc                     close;
  TroeTenantSetupFunc               tenantSetup;
  TroeTenantDropFunc                tenantDrop;
  TroeMigrateFunc                   migrate;      // applies pending schema migrations

  TroeEntityEventFunc               entityEvent;
  TroeAttrEventFunc                 attrEvent;
  TroeEventListFunc                 eventList;    // optional bulk drain; NULL → per-event path used

  TroeEntityTemporalQueryFunc       entityTemporalQuery;
  TroeEntityTemporalRetrieveFunc    entityTemporalRetrieve;
  TroeEntityTemporalDeleteFunc      entityTemporalDelete;
  TroeEntityTemporalAttrDeleteFunc  entityTemporalAttrDelete;
  TroeEntityTemporalCreateFunc      entityTemporalCreate;
  TroeEntityTemporalAttrsAddFunc    entityTemporalAttrsAdd;
  TroeEntityTemporalInstanceModifyFunc  entityTemporalInstanceModify;
  TroeEntityTemporalInstanceDeleteFunc  entityTemporalInstanceDelete;

  TroeVersionInfoFunc               versionInfo;
  TroeDumpInfoFunc                  dumpInfo;       // dev/test only — NULL for prod plugins

  //
  // historyImport - history that comes from another store (coraine-import, doc/migration.md): the
  // events written AS THEY ARE - the instanceId, createdAtNs and modifiedAtNs they carry, the times
  // in their snapshots - and nothing else recorded for them. For a plugin that takes no live events
  // (--troe corDB records history at its own write sites), or whose eventList returns before the
  // events are written (--troe timescale queues them for its writers - its historyImport waits); a
  // plugin without it is given the import's events through eventList / entityEvent / attrEvent.
  // Last in the struct: a plugin built against
  // an older header never sets it.
  //
  TroeEventListFunc                 historyImport;
  TroePingFunc                      ping;           // NULL-allowed - appended (pluginLoadTroe zeroes the driver)

  //
  // The entity at a point in time (above) - appended: a plugin built against an older header leaves them
  // NULL, and the timepoint resources answer 501 on it
  //
  TroeEntityAtRetrieveFunc          entityAtRetrieve;
  TroeEntityAtQueryFunc             entityAtQuery;

  TroeHistoryStatusFunc             historyStatus;  // NULL-allowed - appended (the health report)

  //
  // The declared indexes of the history (/admin/troeIndexes; the plugin's own option at start,
  // timescale's --troeValueIndexes) - as DbDriver's indexList, indexAdd, indexDelete, the DB_* codes too.
  // NULL-allowed, the three together - appended: /admin/troeIndexes answers 501
  //
  DbIndexListFunc                   indexList;
  DbIndexAddFunc                    indexAdd;
  DbIndexDeleteFunc                 indexDelete;
} TroeDriver;

//
// TROE_DRIVER_HISTORY_IMPORT - this header has TroeDriver.historyImport and TroeEvent.instanceId /
// createdAtNs: a plugin in a repo of its own (corDB) builds its import against it and leaves the import
// out against an older header
//
#define TROE_DRIVER_HISTORY_IMPORT

//
// TROE_DRIVER_ENTITY_AT - this header has TroeDriver.entityAtRetrieve / entityAtQuery: corDB builds its
// timepoint reads against it, and leaves them out against an older header
//
#define TROE_DRIVER_ENTITY_AT



// -----------------------------------------------------------------------------
//
// TroeRegisterFunc -
//
typedef void (*TroeRegisterFunc)(TroeDriver* driverP);



// -----------------------------------------------------------------------------
//
// troe - global driver instance (filled by pluginLoadTroe via troeRegister)
//
extern TroeDriver troe;


//
// troeSync - record TRoE writes BEFORE the response instead of after it.
//
// Off by default, and the default is a deliberate design choice: a temporal
// write is history, not state the caller is waiting on, so it is deferred to
// brokerPostResponseHook and the request pays nothing for it. The cost is that
// a 201 does NOT mean the temporal row is queryable yet - read your own write
// too soon and it is not there.
//
// That is fine for a broker and awkward for a conformance suite, which writes
// through the Core API and reads the temporal representation on the next line.
// With this on, a request's events are handed to the plugin once its service
// routine is done and before the response is sent, so temporal reads are
// read-your-writes. Handed over, not committed: timescale queues them for its
// writers and a temporal read waits for that queue; no response waits for the
// database. Writes pay the handing over inline; it is opt-in.
//
extern bool troeSync;

#endif  // TROE_TROEDRIVER_H_
