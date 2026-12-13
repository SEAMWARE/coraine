### Documentation

- doc/performance.md, "NGSIv2: coraine against Orion": one report of reads, writes and writes that notify 10 and 100
  subscriptions, against Orion 4.3.0 with `-reqMutexPolicy all` (and its notification thread pool), on MongoDB and on
  corDB - requests a second, p50 and p99 for every case, each compared with Orion - and why Orion is slower: its
  semaphore, two MongoDB requests a read, a journal wait under the semaphore a write, a thread and a connection a
  notification (`test/perf/v2Costs.sh`). The sections it replaces are in doc/history/performance.md, with the five
  faults the script had.
- doc/performance.md: NGSI-LD against NGSIv2 on coraine - what the NGSIv2 layer costs, per request (`v2Compare.sh`'s
  new `ld*` cases).
- doc/options.md `--connectionPoolSize`, doc/performance.md: with corDB the worker count is also the number of
  notifications on their way at once - 32 workers against the default 5, measured: notifications and writes.

### Fixed

- `test/perf/v2Compare.sh`: wrk's threads each from their own place in the entities (they all shared one, and
  `create`'s ids collided: about three of four creates over 16 connections were refused, and counted); every write a
  change, with a value no other write of the run writes (entity k was written the value k again and again, and Orion
  skips the write of an unchanged value; two threads could write one value to one entity, and the second write
  notified nobody); the reads, over every protocol, before any write; the subscription cases `subs10` and `subs100`
  (four receivers a target, the notifications received against expected, the subscriptions with a failed
  notification); 16 connections by default; Orion only with `-reqMutexPolicy all`.
- `test/perf/v2Compare.sh`: the notification receivers start for any subscription case (with only `ldSubs10` /
  `ldSubs100` none started).
