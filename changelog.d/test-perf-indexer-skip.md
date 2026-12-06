### Documentation

- The eight-core table's corDB-on-disk columns measured again with the `--dbDir` out of reach of the
  desktop's file indexer: batch update (20) 35 258 requests/s at p99 3.09 ms, 20 940 with history (they
  were 26 531 and 17 196 with the indexer reading every snapshot). A new section says why, and
  `test/perf/perfRun.sh` warns when `PERF_DB_DIR` is watched by the indexer.
  ([Performance](doc/performance.md#a-desktops-file-indexer-reads-cordbs-snapshots))
- A warning in [corDB on disk](doc/installation.md#cordb-on-disk) and at `--dbDir`: on a desktop, a
  `--dbDir` under `$HOME` has its snapshots read by the file indexer on the broker's cores (batch update
  (20), 8 cores: 28 566 requests/s at p99 9.04 ms against 38 287 at 2.34 ms) - keep it out of `$HOME` or
  put a `.trackerignore` above it. The daemon examples no longer put the `--dbDir` in a watched directory.

### Fixed

- `test/perf/perfRun.sh` run from a copy not beside `corLibs` (with no `PERF_RECEIVER`) ended 11 minutes
  in, at the scenarios with subscriptions, with nothing printed and no JSON. It now looks for the
  notification receiver before measuring - beside the checkout, else `corTestClient` on the PATH - and
  says so when there is none.
