#ifndef TEMPORAL_MONGOC_TROEMONGOCWRITER_H_
#define TEMPORAL_MONGOC_TROEMONGOCWRITER_H_

//
// FILE            troeMongocWriter.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The writers of a tenant's history (--troeWriters) - timescale's design (timescaleWriter.c), on MongoDB
//
// A request's documents (a unit) are queued for the tenant's writer threads; a writer takes what is queued -
// up to 512 units, 1 MiB - and writes it with one unordered insertMany per collection. The queue holds 8 MiB;
// past it a request waits for room.
//
// The server down (it cannot be reached, it shuts down, it is no primary): the batch goes back to the head of
// the queue and one writer tries again - 100 ms, twice as late each time, up to 5 s. What is queued is held,
// up to 8 MiB; past that a request's history is lost, and counted (troeMongocHistoryStatus). With
// --troeDownExit the broker exits instead. A write the server refuses for its documents loses only those, and
// is logged.
//
// No transaction holds a batch together (a time-series collection takes none): a batch cut off by the
// server going down in the middle of its insert may, once it is back, be written twice - never lost. Its
// entity events written already are not written again.
//
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // int64_t, uint64_t

#include "troe/TroeDriver.h"                              // TroeHistoryStatus

#include "temporal/mongoc/troeMongocWrite.h"              // TroeMongocDocs

struct TroeMongocTenant;



// -----------------------------------------------------------------------------
//
// TroeMongocUnit - a request's documents, queued
//
typedef struct TroeMongocUnit
{
  TroeMongocDocs          docs;
  int64_t                 bytes;
  bool                    entitiesDone;   // its entity events are written - a retry writes its instances only
  uint64_t                seq;
  struct TroeMongocUnit*  next;
} TroeMongocUnit;



// -----------------------------------------------------------------------------
//
// troeMongocUnitNew - a unit taking over the documents (*docsP emptied); NULL: out of memory (the documents freed)
//
extern TroeMongocUnit* troeMongocUnitNew(TroeMongocDocs* docsP);



// -----------------------------------------------------------------------------
//
// troeMongocWriterStart / troeMongocWriterStop - a tenant's writers; the stop writes what is queued first
//
extern int  troeMongocWriterStart(struct TroeMongocTenant* mtP);
extern void troeMongocWriterStop(struct TroeMongocTenant* mtP);



// -----------------------------------------------------------------------------
//
// troeMongocWriterSubmit - the unit to the tenant's writers
//
// false: no writers (--troeWriters 0, stopping) - the caller writes it itself; the unit is still the caller's.
// true: the unit is the writers' (or, the server down and the queue at its cap, lost and counted).
//
extern bool troeMongocWriterSubmit(struct TroeMongocTenant* mtP, TroeMongocUnit* uP);



// -----------------------------------------------------------------------------
//
// troeMongocWriterBarrier - until every unit queued before the call is written (the server down: at once)
//
extern void troeMongocWriterBarrier(struct TroeMongocTenant* mtP);



// -----------------------------------------------------------------------------
//
// troeMongocHistoryLost - documents of history lost (counted; logged at most every 10 s) - --troeDownExit: exit
//
extern void troeMongocHistoryLost(const char* dbName, int docN, const char* why);



// -----------------------------------------------------------------------------
//
// troeMongocHistoryStatus - TroeDriver.historyStatus
//
extern void troeMongocHistoryStatus(TroeHistoryStatus* sP);

#endif  // TEMPORAL_MONGOC_TROEMONGOCWRITER_H_
