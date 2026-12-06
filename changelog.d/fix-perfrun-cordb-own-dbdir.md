### Fixed

- `test/perf/perfRun.sh corDB` without `PERF_DB_DIR` stopped at once (since corDB is always on disk), and
  with it the nightly's and the pre-release campaign's `performance` job. It now gives corDB a `--dbDir` of
  its own under `/tmp`, emptied at every reset and removed at the end. The nightly compares corDB's runs only
  with those on disk, from 2026-12-06 on - the ones before measured corDB in RAM.
