### Faster

- Batch update and batch upsert (`?options=update`) read the entities of a batch in one call to the
  store - corDB: one read lock, the entities copied under it and their system times put back after it;
  MongoDB: one `{_id: {$in}}` query - where they read them one at a time. Batch update (20), corDB on
  disk, 8 cores, 50 connections: 38 290 → 42 480 requests/s, p99 2.34 → 2.08 ms.
  ([Performance](doc/performance.md))

### Fixed

- On MongoDB, a batch update, upsert or merge whose read of the entities failed answers 500 for them -
  it answered 404 "entity does not exist" for entities the database did not answer about.
