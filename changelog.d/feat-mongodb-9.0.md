### Faster

- `--database mongoc`, `--troe mongoc`: **MongoDB 9.0 is now the stack's MongoDB**, and coraine is faster on it than
  on 8.2 - same build, same machine, ABBA ([Performance](doc/performance.md#mongodb-90-against-82)):
  - queries **+24-27 %** (`limit=20`: 16 587 -> 20 888 requests/s; `limit=100`, a store of 300 000 entities alike)
  - batch create **+31 %**, PATCH on one connection **+23 %**, retrieve, PATCH, create, merge, delete +6-9 %
  - the history (`--troe mongoc`): writes **+25 %** (14 017 -> 17 469 instances/s), reads 8-19 % faster, modifying
    or deleting an instance 19 % faster
  - nothing slower: `limit=1` queries and PATCH with 10 subscriptions unchanged; memory and disk use the same

### Changed behaviour

- MongoDB 9.0 replaces 8.2 everywhere the stack names a MongoDB: the docker-compose files, the Docker Hub
  instructions, CI, the nightly and the pre-release jobs. 8.2 is a minor release, out of support since
  2026-07-31; 9.0 is supported until 2031-10-31. 8.2 still works.
