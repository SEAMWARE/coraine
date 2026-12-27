#ifndef DB_DBDRIVER_H_
#define DB_DBDRIVER_H_

//
// FILE            DbDriver.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdint.h>                                       // uint64_t
#include <stdbool.h>                                      // bool

#include "corAlloc/CorAlloc.h"                            // CorAlloc
#include "corArgs/CorArg.h"                               // CorArg
#include "corTree/CorNode.h"                              // CorNode

#include "corNgsild/ldEntityMerge.h"                       // LdMergeReport
#include "corNgsild/LdSubCache.h"                          // LdGeoMatchFunc
#include "corNgsild/LdRegCache.h"                          // LdCsrGeoMatchFunc

#include "db/DbQueryFilter.h"                             // DbQueryFilter
#include "db/Tenant.h"                                    // Tenant
#include "ha/HaEvent.h"                                   // HaApplyFunc



// -----------------------------------------------------------------------------
//
// Error codes
//
#define DB_OK                  0
#define DB_ERR                -1
#define DB_ALREADY_EXISTS     -2
#define DB_NOT_FOUND          -3
#define DB_INVALID_GEOMETRY   -4   // geometry is well-formed JSON but the storage
                                   // layer rejects it (e.g. mongo 2dsphere/S2
                                   // rejects polygons with self-intersection or
                                   // degenerate edges that GeoJSON itself allows)
#define DB_BAD_INPUT          -5   // user-supplied data was structurally accepted
                                   // by the API layer but rejected by the storage
                                   // layer's own validator (e.g. mongo's PCRE
                                   // regex rejects patterns that POSIX regcomp
                                   // accepted). Caller should respond 400, not 500.
#define DB_GEO_TYPE_CONFLICT  -6   // an Attribute name is already established in
                                   // this tenant as a GeoProperty and the write
                                   // uses it as something else, or the reverse.
                                   // A mongoc-only limit: its 2dsphere index is
                                   // per attribute PATH and collection-wide, so
                                   // one name cannot hold both kinds. Caller
                                   // should respond 409 Conflict. (corDB has no
                                   // such index and accepts the mix.)
#define DB_CHANGED            -7   // a conditional write (entityChangesApplyIf) found
                                   // the entity written since it was read: nothing
                                   // was written



// -----------------------------------------------------------------------------
//
// Function pointer types
//
typedef int  (*DbInitFunc)(void);
typedef void (*DbCloseFunc)(void);

//
// JSON-LD context persistence (NGSI-LD § 13 Context Hosting).
//
// Context rows are stored in a fixed, reserved database (e.g. "coraine")
// independent of any tenant. Hosted, Cached, and ImplicitlyCreated contexts
// are persisted. ImplicitlyCreated covers contexts the broker mints on
// behalf of a request — most notably the one synthesised for a Subscription
// whose @context is an inline array or object (§ 8.2.5 / § 10.5.2.4): the
// resulting URL is stored as the subscription's `jsonldContext` and has to
// resolve again after a restart.
//
#define DB_CONTEXT_KIND_CACHED   1
#define DB_CONTEXT_KIND_HOSTED   2
#define DB_CONTEXT_KIND_IMPLICIT 3

typedef struct DbContextRow
{
  char*  id;     // canonical identifier (URL for Cached, urn:ngsi-ld:Context: for Hosted)
  char*  url;    // download URL (NULL for Hosted)
  int    kind;   // DB_CONTEXT_KIND_*
  char*  body;   // raw JSON body (the @context document)
} DbContextRow;

typedef int (*DbContextSaveFunc)(const char* id, const char* url, int kind, const char* body);
typedef int (*DbContextDeleteFunc)(const char* id);
typedef int (*DbContextListFunc)(CorAlloc* allocP, DbContextRow** rowsPP, int* countP);
typedef int (*DbContextGetFunc)(const char* id, CorAlloc* allocP, DbContextRow* rowOut);

typedef int  (*DbEntityCreateFunc)(Tenant* tenantP, const char* entityId, CorNode* entityP);

//
// DbEntityBulkCreateFunc - batch insert of N entities in a single DB
// round-trip where the driver supports it (mongoc: insert_many).
//
// entitiesArr is a CorArray of DB-format entities (each already an object
// with _id / type / attrs wrappers — ldApiEntityToDbModel already ran).
//
// resultsV is a caller-allocated int[N], populated per-entity with one
// of: DB_OK on success, DB_ALREADY_EXISTS on duplicate id, DB_ERR on
// anything else. N must equal the number of entities in entitiesArr.
//
// Return value is DB_OK if at least one entity succeeded, otherwise
// DB_ERR. The per-entity outcome is carried in resultsV; callers map
// that to the BatchOperationResult body.
//
typedef int  (*DbEntityBulkCreateFunc)(Tenant* tenantP, CorNode* entitiesArr, int* resultsV);

//
// DbEntityBulkUpdateFunc - batch replace of N already-merged entities in a
// single DB round-trip where the driver supports it (mongoc: bulk_write
// with replace_one operations).
//
// entitiesArr is a CorArray of DB-format entities — each one the final
// merged state as computed by the service routine (post multi-instance
// merge). The caller has already run ldApiEntityToDbModel and each
// entity carries its id (or _id).
//
// resultsV is a caller-allocated int[N] populated per-entity with one
// of: DB_OK on success, DB_NOT_FOUND if the id doesn't exist (batch
// update requires pre-existence), DB_ERR on anything else.
//
typedef int  (*DbEntityBulkUpdateFunc)(Tenant* tenantP, CorNode* entitiesArr, int* resultsV);

//
// Batch Merge (§ 10.3.5) is done in two driver calls bracketing the merge,
// which the broker performs itself (ldEntityMerge) — so the merge engine lives
// in one place and a new DB plugin only implements these two storage primitives:
//
// DbEntityBulkRetrieveFunc - fetch the current DB-form trees for a batch of
// fragments in one round-trip where the driver supports it (mongoc: one $in).
// Also the fetch of a page of an EntityMap (getEntities.c, entityMapServe) and of
// the entities of a batch update or upsert (dbEntitiesRetrieve): the fragments are
// { "id" } only, and each tree is what entityRetrieve returns. DB_ERR: the store
// could not say - a slot left NULL is then not "not found".
// targetsV is a caller-allocated, zeroed CorNode*[N] parallel to fragmentsArr;
// each slot receives the request-arena tree of the current entity, or stays
// NULL when the id does not exist. Fragments that share an id share ONE target
// tree so the broker's sequential merges accumulate (array-order semantics).
//
typedef int  (*DbEntityBulkRetrieveFunc)(Tenant* tenantP, CorNode* fragmentsArr,
                                         CorNode** targetsV);

//
// DbEntityBulkChangesApplyFunc - persist a batch of already-merged entities.
// The broker has run ldEntityMerge over each targetsV tree, producing
// reportsV[i] (the per-fragment change record, also used for subscription
// notification matching). This stages one surgical update per changed entity
// (mongoc: a single bulk_write) and executes it.
//
// resultsV is a caller-allocated int[N]: DB_OK for slots the broker merged
// (others are skipped here); staged slots may be demoted to DB_ERR on failure.
// mergedTargetsV are the post-merge trees (= targetsV from the retrieve).
//
typedef int  (*DbEntityBulkChangesApplyFunc)(Tenant* tenantP, CorNode* fragmentsArr,
                                             CorNode** mergedTargetsV,
                                             LdMergeReport* reportsV, int* resultsV);

typedef int  (*DbEntityRetrieveFunc)(Tenant* tenantP, const char* entityId, CorNode** entityPP);
typedef int  (*DbEntityQueryFunc)(Tenant* tenantP, DbQueryFilter* filterP, CorNode** arrayPP);
typedef int  (*DbEntityDeleteFunc)(Tenant* tenantP, const char* entityId);

//
// DbEntityBulkDeleteFunc - batch delete (§ 10.3.6) of N entity ids.
//
// idV is a caller-provided char*[N]; resultsV[N] is populated per id
// with DB_OK / DB_NOT_FOUND / DB_ERR. snapshotsV[N] is populated on
// DB_OK with the pre-delete entity (request-arena lifetime via the
// broker's active allocator) so the service can fire delete
// notifications without an extra retrieve.
//
// mongoc impl does one $in fetch + one bulk_write of delete_one ops
// (2 round-trips total). corDB just loops.
//
typedef int  (*DbEntityBulkDeleteFunc)(Tenant* tenantP, const char** idV, int N,
                                       int* resultsV, CorNode** snapshotsV);
//
// DbEntityChangesApplyFunc - persist a merged single entity (Merge Entity §
// 10.2.9 / Partial Attribute Update § 10.2.5). The broker has already merged
// `mergedEntity` in memory (ldEntityMerge / ldEntityFragmentApply, against the
// tree from db.entityRetrieve) and produced `reportP` describing which
// top-level attributes were created/modified/deleted. The driver translates the
// report into a surgical write (mongoc: $set/$unset) — no merge logic here.
//
typedef int  (*DbEntityChangesApplyFunc)(Tenant* tenantP, const char* entityId,
                                         CorNode* mergedEntity, LdMergeReport* reportP);
//
// DbEntityChangesApplyIfFunc - entityChangesApply, written only if the stored entity's modifiedAt is still
// modifiedAtNs (the one it was read with; its createdAt when it has none); else DB_CHANGED and nothing written.
// For a write two requests can both decide on the same read - an expired Attribute instance removed - so that
// only one of them writes (and reports) it. Optional: NULL in a driver without it.
//
typedef int  (*DbEntityChangesApplyIfFunc)(Tenant* tenantP, const char* entityId,
                                           CorNode* mergedEntity, LdMergeReport* reportP, int64_t modifiedAtNs);
typedef int  (*DbEntityReplaceFunc)(Tenant* tenantP, const char* entityId,
                                    CorNode* newEntityP, CorNode** oldEntityPP);
//
// DbEntityAttrsSetFunc - generic "set attrs/dsKeys on an entity".
//
// For each top-level attribute in fragmentP, and for each dsKey-keyed
// instance within, set it on the target entity:
//   - if target has a matching (attrName, dsKey) → replace the instance
//     preserving createdAt;
//   - otherwise → append the instance.
// In both cases bump the entity's and touched attr's modifiedAt to ts.
//
// Handles "type" (union into target's type array) and "scope" (replaced
// when overwriteScope is true, union-appended otherwise) at top level.
//
// Fragment is in storage (DB-model) format — the caller has already run
// ldApiEntityToDbModel on it. reportP is filled for subscription
// matching; pass NULL to skip reporting.
//
// Returns DB_OK / DB_NOT_FOUND / DB_ERR.
//
typedef int  (*DbEntityAttrsSetFunc)(Tenant* tenantP, const char* entityId,
                                     CorNode* fragmentP, bool overwriteScope,
                                     uint64_t ts, LdMergeReport* reportP);

//
// DbTypeListFunc - aggregate distinct entity types and their attribute sets.
//
// Returns a CorArray of objects, each:
//   { "typeIri":    "<IRI>",
//     "attrs":      [ "<attrIri>", ... ],
//     "attrTypes":  { "<attrIri>": [ "Property", "Relationship", ... ] },
//     "entityCount": <int> }
//
// attrTypes and entityCount are only populated when details is true —
// the simple list case short-circuits the heavier per-type scan.
//
// Nodes are allocated via corRest.kallocP.
//
typedef int  (*DbTypeListFunc)(Tenant* tenantP, bool details, CorNode** arrayPP);

//
// DbAttrListFunc - aggregate distinct attribute names and the entity
// types they appear on.
//
// Returns a CorArray of objects, each:
//   { "attrIri":       "<IRI>",
//     "typeNames":     [ "<typeIri>", ... ],
//     "attrTypes":     [ "Property", "Relationship", ... ],
//     "attrCount":     <int> }
//
typedef int  (*DbAttrListFunc)(Tenant* tenantP, bool details, CorNode** arrayPP);
typedef int  (*DbSubscriptionCreateFunc)(Tenant* tenantP, const char* subId, CorNode* subP);
typedef int  (*DbSubscriptionRetrieveFunc)(Tenant* tenantP, const char* subId, CorNode** subPP);
typedef int  (*DbSubscriptionQueryFunc)(Tenant* tenantP, int limit, int offset, CorNode** arrayPP);
typedef int  (*DbSubscriptionUpdateFunc)(Tenant* tenantP, const char* subId, CorNode* fragmentP);
typedef int  (*DbSubscriptionReplaceFunc)(Tenant* tenantP, const char* subId, CorNode* subP);
typedef int  (*DbSubscriptionDeleteFunc)(Tenant* tenantP, const char* subId);
typedef CorNode* (*DbSubscriptionListFunc)(Tenant* tenantP);

// Subscription stats flush — HA-safe: deltas are added via $inc (never
// read-modify-write), "last*" timestamps are set unconditionally.
//   deltaSent + deltaFailed: 0 is valid (will still update last* if set).
//   lastNotification/Success/Failure: 0 means "don't update this field".
typedef int  (*DbSubscriptionStatsFlushFunc)(Tenant*      tenantP,
                                             const char*  subId,
                                             int          deltaSent,
                                             int          deltaFailed,
                                             uint64_t     lastNotification,
                                             uint64_t     lastSuccess,
                                             uint64_t     lastFailure);

typedef int  (*DbRegistrationCreateFunc)(Tenant* tenantP, const char* regId, CorNode* regP);
typedef int  (*DbRegistrationRetrieveFunc)(Tenant* tenantP, const char* regId, CorNode** regPP);
typedef int  (*DbRegistrationQueryFunc)(Tenant* tenantP, int limit, int offset, CorNode** arrayPP);
typedef int  (*DbRegistrationUpdateFunc)(Tenant* tenantP, const char* regId, CorNode* fragmentP);
typedef int  (*DbRegistrationDeleteFunc)(Tenant* tenantP, const char* regId);
typedef CorNode* (*DbRegistrationListFunc)(Tenant* tenantP);

//
// Documents - a broker-held object kind of its own, one collection per kind: Service Execution's
// "serviceRegistrations" and "serviceExecutions". A document is stored WHOLE (the broker owns every
// merge), keyed by its id; its tree carries "id" too, and gets it back from a retrieve.
//
//   docCreate    DB_ALREADY_EXISTS for an id the collection has
//   docRetrieve  DB_NOT_FOUND; the tree is allocated in corRest.kalloc
//   docQuery     every document of the collection, an array in corRest.kalloc
//   docReplace   DB_NOT_FOUND - never an insert
//   docDelete    DB_NOT_FOUND
//
// NULL-allowed, all five together: a driver without them has no such kinds, and the broker refuses
// the requests that need one (422).
//
typedef int  (*DbDocCreateFunc)(Tenant* tenantP, const char* collection, const char* docId, CorNode* docP);
typedef int  (*DbDocRetrieveFunc)(Tenant* tenantP, const char* collection, const char* docId, CorNode** docPP);
typedef int  (*DbDocQueryFunc)(Tenant* tenantP, const char* collection, CorNode** arrayPP);
typedef int  (*DbDocReplaceFunc)(Tenant* tenantP, const char* collection, const char* docId, CorNode* docP);
typedef int  (*DbDocDeleteFunc)(Tenant* tenantP, const char* collection, const char* docId);

//
// Snapshot persistence (§ 16). The snapshot's *metadata* (tree:
// id, snapshotQueries, snapshotStatus, timestamps, priority,
// snapshotQueriesDetails, plus a hidden "_snapSeq" used to rebuild
// the per-snapshot tenant DB name on boot) lives in the originating
// tenant's "snapshots" collection. Entity bodies live in the
// per-snapshot tenant DB (see snapshotTenant.{c,h}).
//
typedef int  (*DbSnapshotCreateFunc)(Tenant* tenantP, const char* snapId, CorNode* snapP);
typedef int  (*DbSnapshotQueryFunc)(Tenant* tenantP, CorNode** arrayPP);
typedef int  (*DbSnapshotUpdateFunc)(Tenant* tenantP, const char* snapId, CorNode* fragmentP);
typedef int  (*DbSnapshotDeleteFunc)(Tenant* tenantP, const char* snapId);

//
// DbTenantDropFunc - drop the entire per-tenant DB. Used by snapshot
// cleanup (delete/purge) to reclaim the snap-tenant's storage. NULL
// allowed (a plugin that keeps nothing per tenant): the caller treats a
// NULL function pointer as a no-op.
//
typedef int  (*DbTenantDropFunc)(Tenant* tenantP);

//
// DbTenantReleaseFunc - free what the plugin hung on the tenant (Tenant.pluginData), right before the
// broker frees the Tenant itself. The broker calls it only when nothing can reach the tenant any more -
// no request, no loop, no cache: for a Snapshot's tenant, at the snapshot's last unpin
// (snapshotTenantDestroy). Memory only: the tenant's data stays where it is (tenantDrop is what deletes
// it, and may come first). NULL allowed (a plugin that hangs nothing on a tenant).
//
// Why a call of its own and not part of tenantDrop: a drop cannot know whether a request still holds
// what it empties - it keeps the struct for that request, and only the broker knows when the last one
// is gone.
//
typedef int  (*DbTenantReleaseFunc)(Tenant* tenantP);

typedef int  (*DbTenantSetupFunc)(Tenant* tenantP);
typedef void (*DbVersionInfoFunc)(CorAlloc* allocP, CorNode* root);

//
// DbHaWatchStartFunc - start watching the store for what OTHER broker instances
// write, turning each change into an HaEvent + haEventApply() (see src/lib/ha).
//
// The watch is the store's own mechanism, which is why it lives in the driver
// and not in the broker: mongo has change streams, another store would have
// something else, and a store that is not shared with the other instances (a
// process-local one) has nothing to report at all. NULL means exactly that, and
// '-ha mongo' then refuses to start.
//
// Called once, after init(), only when -ha names this channel. Returns once the
// watch is running - it does its work in a thread of its own.
//
typedef int  (*DbHaWatchStartFunc)(HaApplyFunc applyF);

//
// DbHaMember - one broker instance of an HA group (--high-availability peers), as the shared store keeps it
//
// alias:        the broker's --csourceAlias - its name in the group, unique per broker
// url:          where its peers reach it: cor://<host>:<--corPort>
// bootId:       a random number drawn at every start: the same alias with another bootId is the broker started again
// leaseUntilMs: until when the entry counts (epoch ms) - the broker renews it while it runs
//
typedef struct DbHaMember
{
  char*    alias;
  char*    url;
  uint64_t bootId;
  int64_t  leaseUntilMs;
} DbHaMember;

//
// DbHaMemberPutFunc / DbHaMemberListFunc / DbHaMemberDeleteFunc - the members of the HA group, kept in the store
// the brokers share, outside every tenant (as the @contexts are)
//
// What a starting broker reads to find the others (--high-availability peers): it puts itself in, lists the rest,
// and connects to them - its connection then tells each of them it exists, so nobody reads the list again to learn
// of a new member. The list holds only the members whose lease has not run out. NULL means a store the brokers do not
// share (corDB), and '-ha peers' then refuses to start.
//
typedef int  (*DbHaMemberPutFunc)(const char* alias, const char* url, uint64_t bootId, int64_t leaseUntilMs);
typedef int  (*DbHaMemberListFunc)(CorAlloc* allocP, DbHaMember** membersPP, int* countP);
typedef int  (*DbHaMemberDeleteFunc)(const char* alias);

//
// DbPingFunc - is the store reachable? DB_OK if it answered within timeoutMs, else DB_ERR
//
// For the health port (src/app/coraine/health.h): called once a second from a thread of its own, never
// from a request, so it must not use the request's allocator or its pooled connections - a pool that a
// loaded broker has emptied would make the ping wait for a request to finish. It may block, but never
// much past timeoutMs. NULL: there is nothing to reach (a store in the broker's own process, corDB).
//
typedef int  (*DbPingFunc)(int timeoutMs);

//
// DbPausedFunc - is the store paused: it cannot keep a write (its log cannot be written to its disk)?
//
// While it is, the store refuses every write and the broker answers every request that writes 503
// PersistenceUnavailable before it reaches the store (src/app/coraine/storePause.h), GET /ready
// answers 503. The store ends the pause itself, once it can keep writes again. reason (reasonLen bytes)
// and *sinceNsP (ns since the epoch) are filled when given; with both NULL it must cost no more than an
// atomic load - it is asked on every request. NULL: a store that never pauses.
//
typedef bool (*DbPausedFunc)(char* reason, int reasonLen, uint64_t* sinceNsP);

//
// DbEntityTypesFunc - an entity's "type" member alone (a string, or an array of them), as entityRetrieve's
// tree has it, allocated in corRest.kalloc; DB_NOT_FOUND. For what needs the types and not the entity (the
// auth plugin's decision before a write): no copy of the attributes. NULL: the broker retrieves the entity.
//
typedef int  (*DbEntityTypesFunc)(Tenant* tenantP, const char* entityId, CorNode** typePP);

//
// DbEntityAttrRetrieveFunc - entityRetrieve's tree with ONE of its attributes: the entity's own members (id, type,
// scope, its times and expiresAt) and the attribute 'attrName' (its stored name), every instance of it; without it when
// the entity does not have it (DB_OK), DB_NOT_FOUND without the entity. For a read of one attribute: what it costs does
// not grow with the attributes nobody asked for. NULL: the broker retrieves the entity.
//
typedef int  (*DbEntityAttrRetrieveFunc)(Tenant* tenantP, const char* entityId, const char* attrName, CorNode** entityPP);



// -----------------------------------------------------------------------------
//
// The declared indexes (/admin/indexes; a store's own option at start, mongoc's --dbValueIndexes) - NULL-allowed,
// the three together: the store has no declared indexes, and /admin/indexes answers 501.
//
// A declaration: an attribute - an entity type and a tenant too, if given - whose q value terms an index
// of the store serves. Names expanded (the request's @context).
//
//   indexList    every declaration, a JSON array in corRest.kalloc - with each tenant's index: its size,
//                how often a query used it. DB_OK
//   indexAdd     a declaration made: its indexes created in every tenant it covers, the declaration kept
//                in the store. DB_OK (*declPP: the declaration, in corRest.kalloc), DB_ALREADY_EXISTS,
//                DB_BAD_INPUT, DB_ERR - errorText says why
//   indexDelete  a declaration taken away by its id, its indexes dropped. DB_OK, DB_NOT_FOUND,
//                DB_BAD_INPUT (one the store's start made - not the admin API's to take away), DB_ERR -
//                errorText says why
//
typedef int  (*DbIndexListFunc)(CorNode** arrayPP);
typedef int  (*DbIndexAddFunc)(const char* attr, const char* type, const char* tenant, CorNode** declPP, char* errorText, int errorTextLen);
typedef int  (*DbIndexDeleteFunc)(const char* id, char* errorText, int errorTextLen);



// -----------------------------------------------------------------------------
//
// DbDriver -
//
typedef struct DbDriver
{
  const char*             alias;           // short plugin name, e.g. "mongoc" (for usage text)
  const char*             version;         // plugin version string
  CorArg*                 args;            // plugin-contributed CLI args (NULL if none)
  DbInitFunc              init;
  DbCloseFunc             close;
  DbEntityCreateFunc      entityCreate;
  DbEntityBulkCreateFunc  entityBulkCreate;
  DbEntityBulkUpdateFunc  entityBulkUpdate;
  DbEntityBulkRetrieveFunc     entityBulkRetrieve;
  DbEntityBulkChangesApplyFunc entityBulkChangesApply;
  DbEntityBulkDeleteFunc  entityBulkDelete;
  DbEntityRetrieveFunc    entityRetrieve;
  DbEntityQueryFunc       entityQuery;
  DbEntityDeleteFunc      entityDelete;
  DbEntityChangesApplyFunc entityChangesApply;
  DbEntityChangesApplyIfFunc entityChangesApplyIf;
  DbEntityReplaceFunc     entityReplace;
  DbEntityAttrsSetFunc    entityAttrsSet;
  DbTypeListFunc          typeList;        // Discovery § 10.6.3 / § 10.6.4 / § 10.6.5
  DbAttrListFunc          attrList;        // Discovery § 10.6.6 / § 10.6.7 / § 10.6.8
  DbSubscriptionCreateFunc   subscriptionCreate;
  DbSubscriptionRetrieveFunc subscriptionRetrieve;
  DbSubscriptionQueryFunc    subscriptionQuery;
  DbSubscriptionUpdateFunc   subscriptionUpdate;   // partial field-patch (subordinates, status)
  DbSubscriptionReplaceFunc  subscriptionReplace;  // full-document store (user PATCH; broker owns the merge)
  DbSubscriptionDeleteFunc   subscriptionDelete;
  DbSubscriptionListFunc     subscriptionList;
  DbSubscriptionStatsFlushFunc subscriptionStatsFlush; // NULL-allowed (ramDB: nothing to keep)
  DbRegistrationCreateFunc   registrationCreate;
  DbRegistrationRetrieveFunc registrationRetrieve;
  DbRegistrationQueryFunc    registrationQuery;
  DbRegistrationUpdateFunc   registrationUpdate;
  DbRegistrationDeleteFunc   registrationDelete;
  DbSubscriptionStatsFlushFunc registrationStatsFlush; // NULL-allowed: a registration's § 5.2.6.5.3 counters (timesSent, timesFailed
                                                      // at the top of its document, $inc; lastSuccess, lastFailure, ns), lastNotification 0
  DbRegistrationListFunc     registrationList;
  DbSnapshotCreateFunc       snapshotCreate;       // NULL-allowed (corDB)
  DbSnapshotQueryFunc        snapshotQuery;        // NULL-allowed
  DbSnapshotUpdateFunc       snapshotUpdate;       // NULL-allowed
  DbSnapshotDeleteFunc       snapshotDelete;       // NULL-allowed
  DbTenantDropFunc           tenantDrop;           // NULL-allowed
  DbTenantReleaseFunc        tenantRelease;        // NULL-allowed
  DbTenantSetupFunc       tenantSetup;
  DbVersionInfoFunc       versionInfo;
  DbHaWatchStartFunc      haWatchStart;    // NULL-allowed (e.g. corDB) — see the typedef
  DbHaMemberPutFunc       haMemberPut;     // NULL-allowed (e.g. corDB) — see the typedef
  DbHaMemberListFunc      haMemberList;    // NULL-allowed
  DbHaMemberDeleteFunc    haMemberDelete;  // NULL-allowed
  LdGeoMatchFunc       geoMatchFunc;    // geo match callback for subscription notifications
  LdCsrGeoMatchFunc    csrGeoMatchFunc; // geoQ ↔ CSR geo-coverage, CONSERVATIVE - for dispatch
  //
  // The same question asked two ways, and they are not interchangeable:
  //
  //   csrGeoMatchFunc       "could anything behind this CSR match?" - the
  //                         registration's geo field is a superset of its
  //                         entities' geometries (§ 5.2.6.5.3 "includes"), so the
  //                         topological relations collapse to overlap and a
  //                         pass means "worth asking", never "an answer".
  //
  //   csrGeoMatchExactFunc  "does this CSR's own geometry satisfy the georel?"
  //                         - for GET /csourceRegistrations, where the query is
  //                         about the registrations themselves.
  //
  // They differ most on `disjoint`, where the conservative filter must never
  // prune and the exact one must actually mean disjoint.
  //
  LdCsrGeoMatchFunc    csrGeoMatchExactFunc;

  // JSON-LD context persistence — optional; NULL means no persistence
  // (e.g. corDB). The reserved DB name ("coraine") is used internally.
  DbContextSaveFunc       contextSave;
  DbContextDeleteFunc     contextDelete;
  DbContextListFunc       contextList;
  DbContextGetFunc        contextGet;

  // Documents (see the typedefs) - NULL-allowed, all five together. Appended: a plugin built against
  // an older header leaves them zero (pluginLoadDb memsets the driver before dbRegister).
  DbDocCreateFunc         docCreate;
  DbDocRetrieveFunc       docRetrieve;
  DbDocQueryFunc          docQuery;
  DbDocReplaceFunc        docReplace;
  DbDocDeleteFunc         docDelete;

  // Appended, as the documents: NULL-allowed (see the typedef)
  DbPingFunc              ping;

  // Appended: NULL-allowed (see the typedef)
  DbEntityTypesFunc       entityTypes;

  // Appended: NULL-allowed, the three together (see the typedefs)
  DbIndexListFunc         indexList;
  DbIndexAddFunc          indexAdd;
  DbIndexDeleteFunc       indexDelete;

  // Appended: NULL-allowed (see the typedef)
  DbPausedFunc            paused;

  //
  // Appended: set by init() - every wait of this store yields in a coroutine (corRestWaitFd), so a request
  // that uses it may run as a coroutine of its HTTP loop (mongoc --dbCoroutines). false: it blocks its thread
  //
  bool                    waitsYield;

  // Appended: NULL-allowed (see the typedef)
  DbEntityAttrRetrieveFunc entityAttrRetrieve;
} DbDriver;



// -----------------------------------------------------------------------------
//
// DbRegisterFunc -
//
typedef void (*DbRegisterFunc)(DbDriver* driverP);



// -----------------------------------------------------------------------------
//
// dbDriver - global driver instance
//
extern DbDriver db;

#endif  // DB_DBDRIVER_H_
