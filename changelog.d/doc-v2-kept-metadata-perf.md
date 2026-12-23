### Fixed

- NGSIv2 updates (the `ngsiv2` API plugin) no longer grow the entity with every update. The metadata an update does
  not name is kept, and each kept item got one more `createdAt`/`modifiedAt` pair per update: repeated JSON keys with
  `options=sysAttrs`, in the TRoE history too, and documents growing without bound (on MongoDB, after 230 updates of
  an entity with 5 × 3 metadata, 79 KB where 1.5 KB stays now, and 4 800 updates a second where 17 000 stay now).
  The times are kept as stored, to the nanosecond, and repeated pairs already stored are dropped at the attribute's
  next NGSIv2 update. corNgsild#206, corNgsiV2#61.

### Documentation

- `doc/performance.md`, "Updates that keep metadata", and `test/perf/v2KeptMetadata.sh`, which measures them: two builds,
  NGSIv2 and NGSI-LD PATCH, three windows per start; the before and after in `doc/history/performance.md`.
