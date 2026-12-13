### Faster

- Append Entity Attributes on MongoDB: one read of the entity, not two - the routine hands the entity it read to the
  driver's write (`corNgsild.entityReadP`), which merges into it instead of fetching it again.
- NGSIv2 updates (the NGSIv2 API plugin): Append Entity Attributes, Batch Entity Update and Batch Entity Upsert give
  an API plugin its word on each entity they read, before writing (`corNgsild.attrsAppendHook`) - an NGSIv2 update
  needs no read of its own, and `/v2/op/update` runs as one batch: one read and one write of all its entities.

### Documentation

- doc/performance.md, "NGSIv2 writes: coraine against Orion": PATCH and POST `/attrs`, PUT `.../value`,
  `/v2/op/update` (update and append) and POST `/v2/entities`, on MongoDB and on corDB, against Orion 4.3.0 with
  `-reqMutexPolicy all` - `test/perf/v2Compare.sh` with its new write cases.
