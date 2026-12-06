### Documentation

- The eight-core table's corDB-on-disk columns measured again with the `--dbDir` out of reach of the
  desktop's file indexer: batch update (20) 35 258 requests/s at p99 3.09 ms, 20 940 with history (they
  were 26 531 and 17 196 with the indexer reading every snapshot). A new section says why, and
  `test/perf/perfRun.sh` warns when `PERF_DB_DIR` is watched by the indexer.
  ([Performance](doc/performance.md#a-desktops-file-indexer-reads-cordbs-snapshots))
