//
// FILE            mongocHaWatch.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stddef.h>                                    // NULL
#include <string.h>                                    // strcmp, strncmp, strlen
#include <unistd.h>                                    // sleep
#include <pthread.h>                                   // pthread_create, pthread_detach

#include <mongoc/mongoc.h>                             // mongoc_*

#include "corAlloc/corAlloc.h"                         // corAllocBufferInit, corAllocBufferReset
#include "corTree/corTreeLookup.h"                     // corTreeLookup
#include "corLog/corLog.h"                             // KT_*

#include "db/DbDriver.h"                               // DB_OK, DB_ERR
#include "db/Tenant.h"                                 // Tenant, tenant0, tenantLookup, tenantGetOrCreate
#include "ha/HaEvent.h"                                // HaEvent, HaApplyFunc
#include "ha/haInit.h"                                 // haApplyWait

#include "currentState/mongoc/mongocGlobals.h"         // mongocDbName, mongocGlobalDb, mongocUriString
#include "currentState/mongoc/mongocBsonToTree.h"      // mongocBsonToTree
#include "currentState/mongoc/mongocHaWatch.h"         // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



// -----------------------------------------------------------------------------
//
// Shared from mongocInit.c
//
extern mongoc_client_pool_t* poolP;



// -----------------------------------------------------------------------------
//
// The change stream's own parse arena
//
// NOT corRest.kalloc: the apply resets that one for what IT reads from the
// database, and the event tree - which the HaEvent's id points into - has to
// outlive the apply. One arena per owner, each reset by its owner.
//
static CorAlloc  haAlloc;
static char      haAllocBuffer[8 * 1024];



// -----------------------------------------------------------------------------
//
// haApply - what to do with an event, handed over by the broker at start
//
// Not called by name: a DB plugin is a shared object of its own, and a broker
// symbol it references but the broker itself does not is dropped at link time -
// the plugin then fails to LOAD, at run time, on a build that compiled cleanly.
//
static HaApplyFunc  haApply = NULL;



// -----------------------------------------------------------------------------
//
// replicaSetCheck - is the mongod we are talking to part of a replica set?
//
// Change streams read the oplog, and a standalone mongod has none - it answers
// every watch with "The $changeStream stage is only supported on replica sets".
//
// The check ASKS THE SERVER rather than looking at the connection options. A
// single-node replica set is reached perfectly well over a direct connection
// with no replicaSet= in the URI, so going by the URI would refuse a deployment
// that is in fact perfectly able to run.
//
static bool replicaSetCheck(void)
{
  mongoc_client_t* clientP = mongocClientPop(poolP);

  if (clientP == NULL)
  {
    COR_E("HA: no mongo connection to check the deployment with");
    return false;
  }

  bson_t*       commandP     = BCON_NEW("isMaster", BCON_INT32(1));
  bson_t        reply;
  bson_error_t  error;
  bool          isReplicaSet = false;

  if (mongoc_client_command_simple(clientP, "admin", commandP, NULL, &reply, &error) == true)
  {
    bson_iter_t iter;

    // A replica set member names its set; a standalone has no 'setName'
    if (bson_iter_init_find(&iter, &reply, "setName") == true)
      isReplicaSet = true;
  }
  else
    COR_E("HA: unable to ask mongo whether it is a replica set (%s)", error.message);

  bson_destroy(&reply);
  bson_destroy(commandP);
  mongoc_client_pool_push(poolP, clientP);

  return isReplicaSet;
}



// -----------------------------------------------------------------------------
//
// tenantOfDatabase - which tenant does this database belong to?
//
// The default tenant's database is mongocDbName itself; every other tenant's is
// "<mongocDbName>-<tenant>". Anything else in the deployment is not ours - the
// watch is cluster-wide, so other applications' databases come past too.
//
// A tenant this instance has never heard of is CREATED, caches and all: another
// instance inventing a tenant is exactly the kind of thing HA has to learn
// about. Its indexes are not set up here - the instance that invented it did
// that, on this very database, and an apply does not write.
//
static Tenant* tenantOfDatabase(const char* db)
{
  int dbNameLen = strlen(mongocDbName);

  if (strcmp(db, mongocDbName) == 0)
    return &tenant0;

  if ((strncmp(db, mongocDbName, dbNameLen) == 0) && (db[dbNameLen] == '-') && (db[dbNameLen + 1] != 0))
  {
    if (tenantIsReserved(&db[dbNameLen + 1]) == true)
      return NULL;                               // an ordinary write under a name this instance reserved: not its tenant's
    return tenantGetOrCreate(&db[dbNameLen + 1]);
  }

  // A reserved tenant's database: "<prefix>_r-<name>" - the other instance reserved it; so does this one
  int markLen = strlen(TENANT_RESERVED_DB_MARK);
  if ((strncmp(db, mongocDbName, dbNameLen) == 0) && (strncmp(&db[dbNameLen], TENANT_RESERVED_DB_MARK, markLen) == 0) && (db[dbNameLen + markLen] != 0))
  {
    const char* name = &db[dbNameLen + markLen];
    return (tenantReserve(name) == true) ? tenantGetOrCreate(name) : NULL;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// eventTreat - turn one change-stream document into an HaEvent and apply it
//
static void eventTreat(const bson_t* bsonP)
{
  //
  // Before anything else, including working out whose database this is: doing
  // that CREATES a tenant, and the caches are not loaded yet.
  //
  haApplyWait();

  CorNode* eventP = mongocBsonToTree(&haAlloc, bsonP);

  if (eventP == NULL)
  {
    COR_E("HA: unable to parse a change stream event");
    return;
  }

  CorNode* opTypeP = corTreeLookup(eventP, "operationType");
  CorNode* nsP    = corTreeLookup(eventP, "ns");

  if ((opTypeP == NULL) || (opTypeP->type != CorString) || (nsP == NULL))
  {
    COR_E("HA: change stream event without operationType or ns - ignored");
    return;
  }

  //
  // 'invalidate', 'drop', 'dropDatabase', 'rename' - the collection or the
  // database itself went away. There is nothing sensible to do per item; the
  // caches are rebuilt at the next start.
  //
  HaOp op;

  if      (strcmp(opTypeP->value.s, "insert")  == 0)  op = HaOpUpsert;
  else if (strcmp(opTypeP->value.s, "update")  == 0)  op = HaOpUpsert;
  else if (strcmp(opTypeP->value.s, "replace") == 0)  op = HaOpUpsert;
  else if (strcmp(opTypeP->value.s, "delete")  == 0)  op = HaOpDelete;
  else
  {
    COR_W("HA: change stream event '%s' - not an item change, ignored", opTypeP->value.s);
    return;
  }

  CorNode* dbP  = corTreeLookup(nsP, "db");
  CorNode* collP = corTreeLookup(nsP, "coll");

  if ((dbP == NULL) || (collP == NULL) || (dbP->type != CorString) || (collP->type != CorString))
  {
    COR_E("HA: change stream event with an incomplete 'ns' - ignored");
    return;
  }

  //
  // What is it, and whose is it?
  //
  // Subscriptions and registrations live in the tenant's own database.
  // @contexts do NOT: the context cache is global - an @context is identified by
  // its URL, and the document at a URL is the same whoever fetched it - and the
  // rows sit in the reserved global database. So a context event is accepted
  // from there and from nowhere else, and it carries no tenant at all.
  //
  HaEvent haEvent;

  if (strcmp(collP->value.s, "contexts") == 0)
  {
    if (strcmp(dbP->value.s, mongocGlobalDb) != 0)
      return;  // A collection called "contexts" in somebody else's database

    haEvent.kind    = HaContext;
    haEvent.tenantP = NULL;
  }
  else
  {
    if      (strcmp(collP->value.s, "subscriptions") == 0)  haEvent.kind = HaSubscription;
    else if (strcmp(collP->value.s, "registrations") == 0)  haEvent.kind = HaRegistration;
    else
      return;  // Entities, snapshots, and everybody else's collections

    haEvent.tenantP = tenantOfDatabase(dbP->value.s);

    if (haEvent.tenantP == NULL)
      return;  // Another application's database
  }

  //
  // The id. Every document this broker writes to these three collections has a
  // string _id (a URI, or the @context identifier).
  //
  // ⚠️ It is looked up as "id": mongocBsonToTree renames _id on the way in, and
  // that applies to the change event's documentKey as much as to a document. The
  // raw name is tried too, so this does not silently break if that ever changes.
  //
  CorNode* documentKeyP = corTreeLookup(eventP, "documentKey");
  CorNode* idP         = (documentKeyP != NULL)? corTreeLookup(documentKeyP, "id") : NULL;

  if ((idP == NULL) && (documentKeyP != NULL))
    idP = corTreeLookup(documentKeyP, "_id");

  if ((idP == NULL) || (idP->type != CorString))
  {
    COR_W("HA: change in %s.%s with no string _id - ignored", dbP->value.s, collP->value.s);
    return;
  }

  haEvent.op   = op;
  haEvent.id   = idP->value.s;
  haEvent.apiP = NULL;  // The mongo channel shares the database: the apply reads the document

  haApply(&haEvent);
}



// -----------------------------------------------------------------------------
//
// The watch - its client, its options and the stream itself
//
// A client of its own, not one from the pool: it is held for the lifetime of the
// broker, by a thread that spends its life blocked.
//
// The stream is opened by mongocHaWatchStart(), on the main thread, and only then
// handed over to haWatchThread. Two reasons:
//   o A stream mongo refuses to open is FATAL at startup - see mongocHaWatchStart.
//   o The channel is started BEFORE the caches are loaded (haInit.h), and that only
//     closes the gap if the stream is already open when the start returns. Opened
//     by the thread, it would be open "some time soon" - possibly after the load
//     had read the very collection a write then went into.
//
static mongoc_client_t*        haClientP  = NULL;
static mongoc_change_stream_t* haStreamP  = NULL;
static bson_t                  haPipeline = BSON_INITIALIZER;   // Empty: everything. The filtering is done in eventTreat
//
// haOpts lives in static storage, like haPipeline, not on the heap: the plugin is
// unloaded at exit, and a heap bson_t whose only pointer was one of the plugin's
// statics is then reported "definitely lost" (valgrind, ha_cache_sync). One small
// key fits the bson_t's inline buffer - nothing is allocated.
//
static bson_t                  haOpts     = BSON_INITIALIZER;



// -----------------------------------------------------------------------------
//
// streamOpen - open the deployment-wide change stream
//
// mongoc_client_watch() runs the initial aggregate right away, so a stream mongo
// refuses (not authorized, ...) is known here - it comes back as a stream whose
// error_document() is set.
//
static mongoc_change_stream_t* streamOpen(bson_error_t* errorP)
{
  const bson_t*           replyP;
  mongoc_change_stream_t* streamP = mongoc_client_watch(haClientP, &haPipeline, &haOpts);

  if (mongoc_change_stream_error_document(streamP, errorP, &replyP) == true)
  {
    mongoc_change_stream_destroy(streamP);
    return NULL;
  }

  COR_I("HA: watching the database for changes made by the other broker instances");
  return streamP;
}



// -----------------------------------------------------------------------------
//
// haWatchThread - one thread, one watch, every tenant and all three collections
//
// mongoc_client_watch() watches the whole deployment, so a single cursor covers
// every tenant's database - a tenant IS a database, and there is no telling in
// advance which ones exist. A watch per database would mean a thread per tenant
// and no way to notice a tenant that appears later.
//
// mongoc_change_stream_next() BLOCKS until something happens, so this thread
// costs nothing while the deployment is quiet. It is not a poll.
//
static void* haWatchThread(void* vP)
{
  mongoc_change_stream_t* streamP = haStreamP;  // Opened by mongocHaWatchStart
  bson_error_t            error;

  while (1)
  {
    const bson_t* bsonP;
    const bson_t* replyP;

    while (1)
    {
      if (mongoc_change_stream_next(streamP, &bsonP) == true)
      {
        //
        // ⚠️ true = REUSE. With false the blocks are freed but the list that
        // holds them is left dangling - the next event frees them again.
        //
        corAllocBufferReset(&haAlloc, true);
        eventTreat(bsonP);
        continue;
      }

      //
      // ⚠️ next() returning false does NOT mean the stream is finished - it
      // means "nothing right now", every maxAwaitTimeMS, for as long as the
      // deployment is quiet. Only error_document() tells the two apart, and
      // treating a quiet moment as a broken stream tears the watch down and
      // rebuilds it once a second, forever, without ever delivering an event.
      //
      if (mongoc_change_stream_error_document(streamP, &error, &replyP) == true)
        break;
    }

    mongoc_change_stream_destroy(streamP);

    //
    // mongoc resumes by itself over a transient error, so getting here means it
    // could not. The stream is reopened from NOW - whatever was written in
    // between is missed until a restart.
    //
    // Not fatal, unlike at startup: this instance has been serving, and a mongo
    // that went away for a while is expected to come back.
    //
    do
    {
      COR_E("HA: change stream error (%s) - restarting the stream in 5 seconds", error.message);
      sleep(5);
      streamP = streamOpen(&error);
    } while (streamP == NULL);
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// mongocHaWatchStart - open the change stream, then start the thread that reads it
//
// ⚠️ A stream that cannot be opened is FATAL (the caller exits on DB_ERR). The
// broker was started with -ha mongo; running on without the stream means running
// UNSYNCHRONISED while looking healthy - every instance keeps only what was
// created on it, requests are served from caches that silently disagree, and the
// only trace is a log line. The typical cause: a mongo user without the privileges
// for a deployment-wide watch.
//
int mongocHaWatchStart(HaApplyFunc applyF)
{
  haApply = applyF;

  if (poolP == NULL)
  {
    COR_E("HA: the mongo plugin is not connected");
    return DB_ERR;
  }

  if (replicaSetCheck() == false)
  {
    COR_E("-ha mongo needs a mongo REPLICA SET - this mongod is a standalone, and a standalone has no oplog for a change stream to read. "
          "Either point the broker at a replica set (a single node is enough: mongod --replSet <name>, then rs.initiate()) or run without -ha");
    return DB_ERR;
  }

  corAllocBufferInit(&haAlloc, haAllocBuffer, sizeof(haAllocBuffer), 4096, NULL, "ha-watch");

  haClientP = mongoc_client_new(mongocUriString);

  if (haClientP == NULL)
  {
    COR_E("HA: unable to create a mongo client for the change stream");
    return DB_ERR;
  }

  //
  // maxAwaitTimeMS is how long the server holds the cursor open waiting for
  // something to happen. It is the difference between a blocked thread and a
  // spinning one.
  //
  bson_error_t error;

  if (bson_empty(&haOpts))
    BSON_APPEND_INT32(&haOpts, "maxAwaitTimeMS", 1000);

  haStreamP = streamOpen(&error);

  if (haStreamP == NULL)
  {
    COR_E("-ha mongo: unable to open the change stream (%s). "
          "The stream watches the whole deployment (a tenant is a database of its own), so, if mongo runs with authentication, "
          "the mongo user needs the actions 'find' and 'changeStream' on ALL databases - see doc/high-availability.md",
          error.message);
    return DB_ERR;
  }

  pthread_t tid;

  if (pthread_create(&tid, NULL, haWatchThread, NULL) != 0)
  {
    COR_E("HA: unable to create the change stream thread");
    return DB_ERR;
  }

  pthread_detach(tid);

  return DB_OK;
}
