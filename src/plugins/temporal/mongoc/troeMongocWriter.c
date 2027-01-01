//
// FILE            troeMongocWriter.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The writers of a tenant's history - see troeMongocWriter.h
//
#include <stdbool.h>                                      // bool
#include <stddef.h>                                       // NULL
#include <stdint.h>                                       // int64_t, uint64_t
#include <stdlib.h>                                       // calloc, malloc, free
#include <string.h>                                       // memset, strcmp
#include <unistd.h>                                       // _exit
#include <time.h>                                         // clock_gettime
#include <pthread.h>                                      // pthread_*
#include <stdatomic.h>                                    // _Atomic, atomic_*
#include <mongoc/mongoc.h>                                // mongoc_*

#include "corBase/corMemory.h"                            // corMalloc, corCalloc
#include "corLog/corLog.h"                                // COR_E, COR_W

#include "troe/TroeDriver.h"                              // TROE_OK, TROE_ERR, TroeHistoryStatus

#include "temporal/mongoc/troeMongocGlobals.h"            // troeMongocWriters, troeMongocDownExit
#include "temporal/mongoc/troeMongocInit.h"               // TroeMongocTenant, TroeMongocConn, troeMongocConnOpen
#include "temporal/mongoc/troeMongocWrite.h"              // TroeMongocDocs, troeMongocDocsFree
#include "temporal/mongoc/troeMongocWriter.h"             // Own interface



// -----------------------------------------------------------------------------
//
// The caps of a batch and of the queue - timescale's
//
#define BATCH_UNITS_MAX   512
#define BATCH_BYTES_MAX   (1 * 1024 * 1024)
#define QUEUE_BYTES_MAX   (8 * 1024 * 1024)



struct TroeMongocWriter;

// -----------------------------------------------------------------------------
//
// WriterThread - one writer: its thread, the first unit of the batch it is writing
//
typedef struct WriterThread
{
  struct TroeMongocWriter*  wP;
  pthread_t                 tid;
  bool                      started;
  uint64_t                  batchSeq;          // seq of the first unit of the batch in flight, 0 when idle
} WriterThread;



// -----------------------------------------------------------------------------
//
// TroeMongocWriter - the queue and the writers of a tenant
//
typedef struct TroeMongocWriter
{
  TroeMongocTenant*  mtP;
  pthread_mutex_t    mutex;
  pthread_cond_t     workCond;                 // a unit is queued, or stop, or the server is back (CLOCK_MONOTONIC)
  pthread_cond_t     doneCond;                 // a batch is done - for the barriers
  int                barrierN;
  pthread_cond_t     roomCond;                 // the queue is below its cap again, or the server is down
  TroeMongocUnit*    head;
  TroeMongocUnit*    tail;
  int64_t            queuedBytes;
  int                queuedN;
  int                busyN;                    // writers writing a batch
  uint64_t           seq;                      // seq of the last unit queued
  bool               stop;
  int                threadN;
  WriterThread*      threadV;

  bool               down;                     // the server cannot be reached: the units wait, one writer tries again
  bool               probing;
  int64_t            downSinceMs;              // monotonic
  int64_t            nextProbeMs;
  int                backoffMs;                // 100 ms, twice as late each try, up to 5 s
  int64_t            lostAtDown;
} TroeMongocWriter;



// -----------------------------------------------------------------------------
//
// The history over every tenant's writers - troeMongocHistoryStatus
//
static _Atomic int      downN        = 0;
static _Atomic int64_t  downSinceMs  = 0;
static _Atomic int64_t  heldBytes    = 0;
static _Atomic int64_t  lostDocs     = 0;
static _Atomic int64_t  lostLoggedMs = 0;



// -----------------------------------------------------------------------------
//
// monotonicMs -
//
static int64_t monotonicMs(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}



// -----------------------------------------------------------------------------
//
// condWaitMs - wait on a CLOCK_MONOTONIC condition for at most ms
//
static void condWaitMs(pthread_cond_t* condP, pthread_mutex_t* mutexP, int64_t ms)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  ts.tv_sec  += ms / 1000;
  ts.tv_nsec += (ms % 1000) * 1000000;
  if (ts.tv_nsec >= 1000000000)
  {
    ts.tv_sec  += 1;
    ts.tv_nsec -= 1000000000;
  }

  pthread_cond_timedwait(condP, mutexP, &ts);
}



// -----------------------------------------------------------------------------
//
// unitDocN - the documents of a unit (what a loss is counted in)
//
static int unitDocN(TroeMongocUnit* uP)
{
  return uP->docs.attrN + uP->docs.entityN;
}



// -----------------------------------------------------------------------------
//
// troeMongocUnitNew -
//
TroeMongocUnit* troeMongocUnitNew(TroeMongocDocs* docsP)
{
  TroeMongocUnit* uP = (docsP->oom == false) ? (TroeMongocUnit*) corCalloc(1, sizeof(TroeMongocUnit)) : NULL;

  if (uP == NULL)
  {
    troeMongocDocsFree(docsP);
    return NULL;
  }

  uP->docs = *docsP;
  memset(docsP, 0, sizeof(*docsP));

  for (int ix = 0; ix < uP->docs.attrN; ix++)
    uP->bytes += uP->docs.attrV[ix]->len;
  for (int ix = 0; ix < uP->docs.entityN; ix++)
    uP->bytes += uP->docs.entityV[ix]->len;

  return uP;
}



// -----------------------------------------------------------------------------
//
// unitFree -
//
static void unitFree(TroeMongocUnit* uP)
{
  troeMongocDocsFree(&uP->docs);
  free(uP);
}



// -----------------------------------------------------------------------------
//
// queueCount / queueAdd - bytes into (or, negative, out of) the queue - and, queueAdd, what is held (mutex held)
//
static void queueCount(TroeMongocWriter* wP, int64_t bytes, int n)
{
  wP->queuedBytes += bytes;
  wP->queuedN     += n;
}

static void queueAdd(TroeMongocWriter* wP, int64_t bytes, int n)
{
  queueCount(wP, bytes, n);
  atomic_fetch_add(&heldBytes, bytes);
}



// -----------------------------------------------------------------------------
//
// troeMongocHistoryLost -
//
void troeMongocHistoryLost(const char* dbName, int docN, const char* why)
{
  int64_t lost = atomic_fetch_add(&lostDocs, docN) + docN;

  if (troeMongocDownExit > 0)
  {
    COR_E("mongoc TRoE: HISTORY LOST in db '%s': %s - %d document(s); --troeDownExit: the broker exits", dbName, why, docN);
    _exit(1);
  }

  int64_t nowMs    = monotonicMs();
  int64_t loggedMs = atomic_load(&lostLoggedMs);

  if (((loggedMs == 0) || (nowMs - loggedMs >= 10000)) && (atomic_compare_exchange_strong(&lostLoggedMs, &loggedMs, nowMs) == true))
    COR_E("mongoc TRoE: HISTORY LOST in db '%s': %s - %lld document(s) of history lost since the start", dbName, why, (long long) lost);
}



// -----------------------------------------------------------------------------
//
// troeMongocHistoryStatus -
//
void troeMongocHistoryStatus(TroeHistoryStatus* sP)
{
  int64_t sinceMs = atomic_load(&downSinceMs);

  sP->recording = (atomic_load(&downN) == 0);
  sP->downForMs = ((sP->recording == false) && (sinceMs != 0)) ? monotonicMs() - sinceMs : 0;
  sP->heldBytes = atomic_load(&heldBytes);
  sP->lostRows  = atomic_load(&lostDocs);
}



// -----------------------------------------------------------------------------
//
// errorIsDown - the server, not the documents, is why a write failed: it cannot be reached, or it shuts
// down, or it is no primary - the write is tried again once it is back
//
static bool errorIsDown(const bson_error_t* eP, const bson_t* replyP)
{
  if ((eP->domain == MONGOC_ERROR_SERVER_SELECTION) || (eP->domain == MONGOC_ERROR_STREAM) || (eP->domain == MONGOC_ERROR_CLIENT))
    return true;

  if ((replyP != NULL) && (mongoc_error_has_label(replyP, "RetryableWriteError") == true))
    return true;

  switch (eP->code)
  {
  case 6:      // HostUnreachable
  case 7:      // HostNotFound
  case 89:     // NetworkTimeout
  case 91:     // ShutdownInProgress
  case 189:    // PrimarySteppedDown
  case 9001:   // SocketException
  case 10107:  // NotWritablePrimary
  case 11600:  // InterruptedAtShutdown
  case 11602:  // InterruptedDueToReplStateChange
  case 13435:  // NotPrimaryNoSecondaryOk
  case 13436:  // NotPrimaryOrSecondary
    return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// failedIndexes - the indexes of the documents an insertMany's reply says failed, marked in failedV
//
static void failedIndexes(const bson_t* replyP, bool* failedV, int docN)
{
  bson_iter_t it;
  bson_iter_t arr;

  if ((bson_iter_init_find(&it, replyP, "writeErrors") == false) || (bson_iter_recurse(&it, &arr) == false))
    return;

  while (bson_iter_next(&arr))
  {
    bson_iter_t errIt;

    if ((bson_iter_recurse(&arr, &errIt) == false) || (bson_iter_find(&errIt, "index") == false))
      continue;

    int ix = BSON_ITER_HOLDS_INT32(&errIt) ? bson_iter_int32(&errIt) : (int) bson_iter_as_int64(&errIt);

    if ((ix >= 0) && (ix < docN))
      failedV[ix] = true;
  }
}



// -----------------------------------------------------------------------------
//
// collectionWrite - one collection's documents of the batch, unordered
//
// Returns false when the server is down (nothing known written). A document the server refuses is lost,
// and counted; the others are written.
//
static bool collectionWrite(mongoc_collection_t* collP, TroeMongocUnit** unitV, int unitN, bool entities)
{
  int docN = 0;

  for (int ix = 0; ix < unitN; ix++)
  {
    if (entities && unitV[ix]->entitiesDone)
      continue;
    docN += entities ? unitV[ix]->docs.entityN : unitV[ix]->docs.attrN;
  }

  if (docN == 0)
    return true;

  const bson_t**   docV  = (const bson_t**) corMalloc(docN * sizeof(bson_t*));
  bool*            badV  = (bool*) corCalloc(docN, sizeof(bool));

  if ((docV == NULL) || (badV == NULL))
  {
    if (docV != NULL) free(docV);
    if (badV != NULL) free(badV);
    troeMongocHistoryLost(mongoc_collection_get_name(collP), docN, "out of memory writing a batch");
    return true;
  }

  int n = 0;

  for (int ix = 0; ix < unitN; ix++)
  {
    TroeMongocUnit* uP = unitV[ix];

    if (entities && uP->entitiesDone)
      continue;

    bson_t** vP = entities ? uP->docs.entityV : uP->docs.attrV;
    int      vN = entities ? uP->docs.entityN : uP->docs.attrN;

    for (int dx = 0; dx < vN; dx++)
    {
      docV[n++] = vP[dx];
    }
  }

  bson_t       opts;
  bson_t       reply;
  bson_error_t error;

  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "ordered", false);

  bool ok   = mongoc_collection_insert_many(collP, docV, docN, &opts, &reply, &error);
  bool down = false;

  if (ok == false)
  {
    if (errorIsDown(&error, &reply) == true)
      down = true;
    else
    {
      failedIndexes(&reply, badV, docN);

      int badN = 0;
      for (int ix = 0; ix < docN; ix++)
      {
        if (badV[ix] == true)
          ++badN;
      }

      if (badN == 0)                               // an error with no document named: the batch's
        badN = docN;

      troeMongocHistoryLost(mongoc_collection_get_name(collP), badN, "the server refused the documents");
      COR_E("mongoc TRoE: %d of %d documents not written into '%s': %s", badN, docN, mongoc_collection_get_name(collP), error.message);
    }
  }

  bson_destroy(&reply);
  bson_destroy(&opts);
  free(docV);
  free(badV);

  return (down == false);
}



// -----------------------------------------------------------------------------
//
// batchWrite - the batch's entity events, then its instances
//
// Returns false when the server is down: the batch is to be tried again (its entity events, once written,
// are not).
//
static bool batchWrite(TroeMongocTenant* mtP, TroeMongocUnit** unitV, int unitN)
{
  TroeMongocConn conn;

  if (troeMongocConnOpen(mtP, &conn) == false)       // the database set up on its first use: the server is down
    return false;

  bool up = collectionWrite(conn.entitiesP, unitV, unitN, true);

  if (up == true)
  {
    for (int ix = 0; ix < unitN; ix++)
      unitV[ix]->entitiesDone = true;

    up = collectionWrite(conn.attrsP, unitV, unitN, false);
  }

  troeMongocConnRelease(&conn);
  return up;
}



// -----------------------------------------------------------------------------
//
// writerDown - a try found the server down (mutex held)
//
static void writerDown(TroeMongocWriter* wP)
{
  int64_t nowMs = monotonicMs();

  if (wP->down == false)
  {
    wP->down        = true;
    wP->downSinceMs = nowMs;
    wP->backoffMs   = 100;
    wP->lostAtDown  = atomic_load(&lostDocs);

    if (atomic_fetch_add(&downN, 1) == 0)
      atomic_store(&downSinceMs, nowMs);

    COR_E("mongoc TRoE: the history database '%s' cannot be reached - THE HISTORY IS NOT BEING RECORDED. "
          "Held in memory up to %d MiB and retried; past that it is lost. The current state is served as before",
          wP->mtP->dbName, QUEUE_BYTES_MAX / (1024 * 1024));

    pthread_cond_broadcast(&wP->roomCond);
    pthread_cond_broadcast(&wP->doneCond);
  }
  else if (wP->backoffMs < 5000)
    wP->backoffMs = (wP->backoffMs * 2 < 5000) ? wP->backoffMs * 2 : 5000;

  if (troeMongocDownExit > 0)
  {
    int64_t exitMs = wP->downSinceMs + (int64_t) troeMongocDownExit * 1000;

    if (nowMs >= exitMs)
    {
      COR_E("mongoc TRoE: the history database '%s' has been unreachable for %d s; --troeDownExit: the broker exits, "
            "%d request(s) of history held in memory not recorded", wP->mtP->dbName, troeMongocDownExit, wP->queuedN);
      _exit(1);
    }

    if (nowMs + wP->backoffMs > exitMs)
    {
      wP->nextProbeMs = exitMs;
      return;
    }
  }

  wP->nextProbeMs = nowMs + wP->backoffMs;
}



// -----------------------------------------------------------------------------
//
// writerUp - a batch went in while the server was down: it is back (mutex held)
//
static void writerUp(TroeMongocWriter* wP)
{
  int64_t lost = atomic_load(&lostDocs) - wP->lostAtDown;

  wP->down = false;
  if (atomic_fetch_sub(&downN, 1) == 1)
    atomic_store(&downSinceMs, 0);

  if (lost > 0)
    COR_E("mongoc TRoE: the history database '%s' is back after %lld s - recording again. %lld document(s) of history were LOST meanwhile",
          wP->mtP->dbName, (long long) ((monotonicMs() - wP->downSinceMs) / 1000), (long long) lost);
  else
    COR_W("mongoc TRoE: the history database '%s' is back after %lld s - recording again, nothing lost",
          wP->mtP->dbName, (long long) ((monotonicMs() - wP->downSinceMs) / 1000));

  pthread_cond_broadcast(&wP->workCond);
}



// -----------------------------------------------------------------------------
//
// workWait - until there is a batch to take, or stop (mutex held); the server down, one writer tries again,
// once its time came
//
static void workWait(TroeMongocWriter* wP)
{
  while (wP->stop == false)
  {
    if ((wP->head != NULL) && (wP->down == false))
      return;

    if ((wP->head != NULL) && (wP->probing == false))
    {
      int64_t waitMs = wP->nextProbeMs - monotonicMs();

      if (waitMs <= 0)
        return;

      condWaitMs(&wP->workCond, &wP->mutex, waitMs);
    }
    else
      pthread_cond_wait(&wP->workCond, &wP->mutex);
  }
}



// -----------------------------------------------------------------------------
//
// writerMain -
//
static void* writerMain(void* arg)
{
  WriterThread*     tP = (WriterThread*) arg;
  TroeMongocWriter* wP = tP->wP;
  TroeMongocUnit*   unitV[BATCH_UNITS_MAX];

  pthread_mutex_lock(&wP->mutex);

  while (true)
  {
    workWait(wP);

    if (wP->head == NULL)                          // stopping, and nothing left to write
      break;

    int     unitN = 0;
    int64_t bytes = 0;
    bool    probe = wP->down;

    if (probe == true)
      wP->probing = true;

    tP->batchSeq = wP->head->seq;

    while ((wP->head != NULL) && (unitN < BATCH_UNITS_MAX))
    {
      int64_t uBytes = wP->head->bytes;

      if ((unitN > 0) && (bytes + uBytes > BATCH_BYTES_MAX))
        break;

      unitV[unitN++] = wP->head;
      bytes         += uBytes;
      wP->head       = wP->head->next;
    }

    if (wP->head == NULL)
      wP->tail = NULL;
    else if (probe == false)
      pthread_cond_signal(&wP->workCond);          // more to do - for another writer

    queueCount(wP, -bytes, -unitN);
    wP->busyN += 1;
    pthread_cond_broadcast(&wP->roomCond);
    pthread_mutex_unlock(&wP->mutex);

    bool up = batchWrite(wP->mtP, unitV, unitN);

    pthread_mutex_lock(&wP->mutex);

    wP->busyN   -= 1;
    tP->batchSeq = 0;
    if (probe == true)
      wP->probing = false;

    if (up == true)
    {
      if ((probe == true) && (wP->down == true))
        writerUp(wP);

      for (int ix = 0; ix < unitN; ix++)
        unitFree(unitV[ix]);
      atomic_fetch_add(&heldBytes, -bytes);
    }
    else if (wP->stop == false)
    {
      //
      // The server is down: the batch back to the head of the queue, in its order - still held
      //
      for (int ix = unitN - 1; ix >= 0; ix--)
      {
        unitV[ix]->next = wP->head;
        wP->head        = unitV[ix];
        if (wP->tail == NULL)
          wP->tail = unitV[ix];
      }

      queueCount(wP, bytes, unitN);
      writerDown(wP);
    }
    else
    {
      //
      // Stopping, and the server down: what is held cannot be written - this batch and every unit queued
      //
      int docN = 0;

      for (int ix = 0; ix < unitN; ix++)
      {
        docN += unitDocN(unitV[ix]);
        unitFree(unitV[ix]);
      }
      atomic_fetch_add(&heldBytes, -bytes);

      while (wP->head != NULL)
      {
        TroeMongocUnit* uP = wP->head;

        wP->head = uP->next;
        queueAdd(wP, -uP->bytes, -1);
        docN  += unitDocN(uP);
        unitFree(uP);
      }
      wP->tail = NULL;

      troeMongocHistoryLost(wP->mtP->dbName, docN, "the broker stops and the history database cannot be reached");
    }

    if (wP->barrierN > 0)
      pthread_cond_broadcast(&wP->doneCond);
  }

  pthread_mutex_unlock(&wP->mutex);
  return NULL;
}



// -----------------------------------------------------------------------------
//
// troeMongocWriterStart -
//
int troeMongocWriterStart(TroeMongocTenant* mtP)
{
  if (troeMongocWriters <= 0)
    return TROE_OK;

  TroeMongocWriter* wP = (TroeMongocWriter*) corCalloc(1, sizeof(TroeMongocWriter));
  WriterThread*     tV = (wP != NULL) ? (WriterThread*) corCalloc(troeMongocWriters, sizeof(WriterThread)) : NULL;

  if (tV == NULL)
  {
    if (wP != NULL) free(wP);
    COR_E("mongoc TRoE: out of memory starting the writers of db '%s'", mtP->dbName);
    return TROE_ERR;
  }

  wP->mtP     = mtP;
  wP->threadN = troeMongocWriters;
  wP->threadV = tV;
  pthread_mutex_init(&wP->mutex, NULL);

  pthread_condattr_t monotonic;
  pthread_condattr_init(&monotonic);
  pthread_condattr_setclock(&monotonic, CLOCK_MONOTONIC);
  pthread_cond_init(&wP->workCond, &monotonic);
  pthread_condattr_destroy(&monotonic);

  pthread_cond_init(&wP->doneCond, NULL);
  pthread_cond_init(&wP->roomCond, NULL);

  mtP->writerP = wP;

  for (int ix = 0; ix < wP->threadN; ix++)
  {
    tV[ix].wP = wP;

    if (pthread_create(&tV[ix].tid, NULL, writerMain, &tV[ix]) != 0)
    {
      COR_E("mongoc TRoE: cannot start writer %d of db '%s'", ix, mtP->dbName);
      troeMongocWriterStop(mtP);
      return TROE_ERR;
    }

    tV[ix].started = true;
  }

  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// troeMongocWriterStop -
//
void troeMongocWriterStop(TroeMongocTenant* mtP)
{
  TroeMongocWriter* wP = (TroeMongocWriter*) mtP->writerP;

  if (wP == NULL)
    return;

  pthread_mutex_lock(&wP->mutex);
  wP->stop = true;
  pthread_cond_broadcast(&wP->workCond);
  pthread_mutex_unlock(&wP->mutex);

  for (int ix = 0; ix < wP->threadN; ix++)
  {
    if (wP->threadV[ix].started == true)
      pthread_join(wP->threadV[ix].tid, NULL);
  }

  if (wP->down == true)
  {
    if (atomic_fetch_sub(&downN, 1) == 1)
      atomic_store(&downSinceMs, 0);
  }

  mtP->writerP = NULL;

  pthread_cond_destroy(&wP->roomCond);
  pthread_cond_destroy(&wP->doneCond);
  pthread_cond_destroy(&wP->workCond);
  pthread_mutex_destroy(&wP->mutex);
  free(wP->threadV);
  free(wP);
}



// -----------------------------------------------------------------------------
//
// troeMongocWriterSubmit -
//
bool troeMongocWriterSubmit(TroeMongocTenant* mtP, TroeMongocUnit* uP)
{
  TroeMongocWriter* wP = (mtP != NULL) ? (TroeMongocWriter*) mtP->writerP : NULL;

  if (wP == NULL)
    return false;

  pthread_mutex_lock(&wP->mutex);

  if (wP->stop == true)                            // shutting down - the caller writes it itself
  {
    pthread_mutex_unlock(&wP->mutex);
    return false;
  }

  while ((wP->queuedBytes > 0) && (wP->queuedBytes + uP->bytes > QUEUE_BYTES_MAX) && (wP->stop == false) && (wP->down == false))
    pthread_cond_wait(&wP->roomCond, &wP->mutex);

  if ((wP->down == true) && (wP->queuedBytes > 0) && (wP->queuedBytes + uP->bytes > QUEUE_BYTES_MAX))
  {
    int docN = unitDocN(uP);

    pthread_mutex_unlock(&wP->mutex);
    unitFree(uP);
    troeMongocHistoryLost(mtP->dbName, docN, "the database cannot be reached and the history held in memory is at its cap");
    return true;
  }

  uP->next = NULL;
  uP->seq  = ++wP->seq;

  if (wP->tail == NULL)
    wP->head = uP;
  else
    wP->tail->next = uP;
  wP->tail = uP;
  queueAdd(wP, uP->bytes, 1);

  //
  // Another writer only when none is writing, or the queue is past what a batch of a few requests is
  //
  if ((wP->busyN == 0) || (wP->queuedN >= 8))
    pthread_cond_signal(&wP->workCond);

  pthread_mutex_unlock(&wP->mutex);
  return true;
}



// -----------------------------------------------------------------------------
//
// recordedSeq - every unit up to this seq is written (mutex held)
//
static uint64_t recordedSeq(TroeMongocWriter* wP)
{
  uint64_t seq = (wP->head != NULL) ? wP->head->seq - 1 : wP->seq;

  for (int ix = 0; ix < wP->threadN; ix++)
  {
    uint64_t batchSeq = wP->threadV[ix].batchSeq;

    if ((batchSeq != 0) && (batchSeq - 1 < seq))
      seq = batchSeq - 1;
  }

  return seq;
}



// -----------------------------------------------------------------------------
//
// troeMongocWriterBarrier -
//
void troeMongocWriterBarrier(TroeMongocTenant* mtP)
{
  TroeMongocWriter* wP = (mtP != NULL) ? (TroeMongocWriter*) mtP->writerP : NULL;

  if (wP == NULL)
    return;

  pthread_mutex_lock(&wP->mutex);

  uint64_t target = wP->seq;

  wP->barrierN += 1;
  while ((recordedSeq(wP) < target) && (wP->down == false))
    pthread_cond_wait(&wP->doneCond, &wP->mutex);
  wP->barrierN -= 1;

  pthread_mutex_unlock(&wP->mutex);
}
