### Documentation

- doc/performance.md, "NGSIv2: coraine against Orion": one report of reads, writes and writes that notify 10 and 100
  subscriptions, against Orion 4.3.0 with `-reqMutexPolicy all` (and its notification thread pool), on MongoDB and on
  corDB - requests a second, p50 and p99 for every case, each compared with Orion. The sections before it are in
  doc/history/performance.md, with the three faults the script had.

### Fixed

- `test/perf/v2Compare.sh`: wrk's threads each from their own place in the entities (they all shared one, and
  `create`'s ids collided: about three of four creates over 16 connections were refused, and counted); the reads,
  over every protocol, before any write; the subscription cases `subs10` and `subs100` (four receivers a target, the
  notifications received against expected, the subscriptions with a failed notification); 16 connections by default;
  Orion only with `-reqMutexPolicy all`.
