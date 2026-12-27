#ifndef DB_ENTITYCACHE_H_
#define DB_ENTITYCACHE_H_

//
// FILE            entityCache.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdint.h>                                  // uint64_t



// -----------------------------------------------------------------------------
//
// EntityCacheStats - the counters since the start, and what the cache holds now
//
typedef struct EntityCacheStats
{
  uint64_t hits;
  uint64_t misses;
  uint64_t notKept;       // read from the store and not kept: a write was under way, or too large
  uint64_t evictions;     // the least recently read, for room
  uint64_t drops;         // for a write
  uint64_t entities;
  uint64_t bytes;
} EntityCacheStats;



// -----------------------------------------------------------------------------
//
// entityCacheStart - entities read by id kept in RAM, in front of the store plugin (call after dbStart)
//
// The functions of 'db' that read one entity and those that write entities are replaced by the cache's own, which
// call the plugin's. 'mib': the most the entities may take.
//
// - A GET by id is served from RAM when the entity is there, and leaves it there when it is not. A request that writes
//   reads from the store, always.
// - A write drops its entities from the cache, before the store is written and after. A read that overlaps one keeps
//   nothing: an answer given to a writer is never followed by an older entity.
//
// Correct for ONE broker on the database: a write of another process is not seen.
//
extern void entityCacheStart(int mib);



// -----------------------------------------------------------------------------
//
// entityCacheStats -
//
extern void entityCacheStats(EntityCacheStats* statsP);

#endif  // DB_ENTITYCACHE_H_
