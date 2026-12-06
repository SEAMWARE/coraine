# Performance - history

What was tried for speed and dropped, regressions and how they were found, and the before-and-after
of the changes behind today's numbers. The numbers as they are now are in
[Performance and footprint](../performance.md). Newest first.

## 2026-12-06 - batch update reads its entities at once; corDB copies them under its lock

Batch update and batch upsert (`?options=update`) read the entities of a batch one at a time - twenty
read locks for a batch of twenty. They now read them in one call to the store (`dbEntitiesRetrieve`):
corDB's bulk retrieve, one read lock, and since `SEAMWARE-cor/corDB#59` the entities are copied under it and
their inherited system times put back after it, out of the lock. Batch update (20), corDB on disk, 8 cores,
50 connections, the `--dbDir` skipped by the file indexer:

| build | requests/s | p99 |
|---|---:|---:|
| 0.9.1 | 38 290 | 2.34 ms |
| + one bulk read (coraine only) | 35 400 | 2.16 ms |
| + the system times put back out of the lock (corDB#59) | **42 480** | **2.08 ms** |
| + a store lock that spins before it blocks | 48 890 | 3.28 ms |

*(A loop of batch update alone: the broker on CPUs 0-7, `--troe none`, 100 entities of five attributes,
`wrk` (`batchUpdate.lua`) on CPUs 8-15, 3 × 10 s, two starts of each build, 2026-12-06.)* The bulk read alone gave less throughput and a
lower p99: corDB's bulk retrieve then held its one lock for all twenty copies, the system times put back
under it too. The spinning lock was dropped: +15 % throughput on the previous row, but a p99 of 3.28 ms and more
CPU per request.

`perfRun.sh`, one run each (2026-12-06, 0.9.1 00:59-01:32, the change 01:33-02:06): batch update (20)
35 258 → **38 292** (p99 3.09 → 2.26 ms), with history 20 940 → **21 638** (p99 4.44 → 4.04 ms); every other
row within 2.3 %. The eight-core table's corDB-on-disk columns are the change's run.

#### The two corDB-on-disk columns before (0.9.1, 2026-12-06, requests/s)

| | coraine, corDB on disk | coraine, corDB on disk + history |
|---|---:|---:|
| create | 153 563 | 93 482 |
| create, 1 connection | 29 806 | 22 967 |
| batch create (20) | 23 699 | 8 654 |
| merge | 103 136 | 75 648 |
| `PATCH` | 157 239 | 125 116 |
| `PATCH`, 1 connection | 37 133 | 35 467 |
| batch update (20) | 35 258 | 20 940 |
| `DELETE` | 214 401 | 197 063 |
| batch delete (20) | 88 139 | 58 993 |
| `GET /entities/{id}` | 470 793 | 474 941 |
| query, `limit=20` | 85 121 | 86 344 |

## 2026-12-06 - batch update on corDB on disk: a desktop's file indexer, not the code

The eight-core table of 2026-12-05 had batch update (20), corDB on disk, at 26 531 requests/s and a p99 of
9.09 ms; on 2026-10-05 it was 34 762 at 2.51 ms. The hunt, in order:

- **Builds.** The 10-05 sources rebuilt (coraine `2a20bcf8`, corDB `75fdf8d`) and run 12-05: 26 144/s,
  p99 8.51 ms - as slow as `main`. Not the code since 10-05.
- **Starts.** The same build, started again and again, gave either ~37 000/s at p99 ~2.4 ms or ~27 000
  at ~9 ms, and nothing in between. A start with `--dbLockPrefer reads` gave the fast figure; with it, and
  without it, both figures came back - a start that fell on the fast side, not the lock.
- **Dropped on the way**, each measured with no change: the log's reservation zero-filled instead of
  `fallocate`; the log's memory mapping prefaulted (`MADV_POPULATE_WRITE`) before the lock; `fdatasync`.
  The minor page faults per request rose in the slow starts, but as a result: the stalls came after a
  snapshot had been written and dropped.
- **The cause.** The broker's cores also ran GNOME's file indexer, `localsearch` (nice 19, it watches all
  of `$HOME`). corDB on disk writes a snapshot, a new file, every 64 MiB of log - about once a second under
  batch updates - and the indexer read each one. The `--dbDir` was in `~/perf-logs-*`, which it watches;
  10-05's was, most likely, inside a git tree, which it skips. The indexer took ~2 s of CPU per 9 s
  measured with snapshots, 0.41 s without, none with a `.trackerignore` above the `--dbDir`. A start was
  fast or slow by whether the indexer was busy then. Same build (0.9.1), same ext4 file system, four starts
  each: watched 28 566/s at p99 9.04 ms, with `.trackerignore` 38 287 at 2.34 ms, tmpfs 36 045 at 3.76 ms.

`perfRun.sh` now warns when `PERF_DB_DIR` is watched, and the two corDB-on-disk columns of the eight-core
table were measured again (2026-12-06, 0.9.1, `--dbDir` skipped by the indexer): batch update (20) 35 258
(p99 3.09 ms), with history 20 940 (p99 4.44 ms); every other row within 4.3 % of 12-05. On one core
(libmicrohttpd, one run against 12-05's median of three) the rows were -1.5 to +3.7 % apart, `PATCH` with one
connection +7.5 %, batch update (20) +1.8 % - the one-core table stays.

#### The two corDB-on-disk columns before (2026-12-05, the `--dbDir` watched by the indexer)

| | coraine, corDB on disk | coraine, corDB on disk + history |
|---|---:|---:|
| create | 151 403 | 93 759 |
| create, 1 connection | 29 316 | 22 875 |
| batch create (20) | 23 591 | 8 299 |
| merge | 100 779 | 75 423 |
| `PATCH` | 153 363 | 123 859 |
| `PATCH`, 1 connection | 37 207 | 34 807 |
| batch update (20) | 26 531 | 17 196 |
| `DELETE` | 213 603 | 197 592 |
| batch delete (20) | 90 695 | 58 428 |
| `GET /entities/{id}` | 483 455 | 466 623 |
| query, `limit=20` | 86 142 | 84 978 |

**Latency, p50 / p95 / p99, ms:**

| | coraine, corDB on disk | coraine, corDB on disk + history |
|---|---:|---:|
| create | 0.26 / 1.71 / 2.28 | 0.45 / 2.03 / 17.4 |
| create, 1 connection | 0.03 / 0.04 / 0.81 | 0.04 / 0.06 / 0.85 |
| batch create (20) | 2.01 / 4.25 / 6.00 | 4.19 / 12.4 / 70.4 |
| merge | 0.42 / 0.98 / 1.15 | 0.62 / 1.02 / 1.25 |
| `PATCH` | 0.29 / 0.60 / 2.04 | 0.35 / 0.97 / 1.47 |
| `PATCH`, 1 connection | 0.02 / 0.03 / 0.04 | 0.03 / 0.03 / 0.05 |
| batch update (20) | 1.36 / 5.49 / 9.09 | 2.27 / 6.16 / 9.84 |
| `DELETE` | 0.17 / 0.37 / 0.45 | 0.20 / 0.40 / 0.47 |
| batch delete (20) | 0.48 / 0.64 / 0.75 | 0.78 / 0.99 / 1.11 |
| `GET /entities/{id}` | 0.09 / 0.16 / 0.18 | 0.09 / 0.14 / 0.22 |
| query, `limit=20` | 0.61 / 0.84 / 0.86 | 0.46 / 1.33 / 1.38 |

The bullets under the table said history costs corDB 6-65 %, ramDB is 1.0-1.6× corDB on disk, a retrieve
7.1× MongoDB's rate at 483 455 a second, a batch update's p99 9.84 ms with history.

## 2026-12-05 - 0.9.0: the throughput, the database's cost and the eight cores measured again on MongoDB 9.0

Every throughput section measured again for 0.9.0 (coraine `main` `46c2a0ad`, PGO, MongoDB 9.0.8; the
conditions in [Every scenario, 2026-12-05](../performance.md#every-scenario-2026-12-05)). The tables they
replaced, as they stood:

#### The introduction before

Every number on this page was measured on one machine, from release builds, and
each section says how. Measured on 2026-11-18: Service Execution, the clients curve
(libmicrohttpd) and a spot check of every throughput scenario against the 0.5.0 numbers; on 2026-11-19 today's `main` with PGO, a profile of the queries and the two fixes it led to. Re-measured on 2026-10-10 for 0.5.0, the broker's own code
profile-guided: the libmicrohttpd + `corDB` rows of the first throughput tables, the writes
table (both `corDB` on disk) and "Profile-guided". Re-measured on 2026-10-05, after corDB's log
became memory-mapped (a write's record is in the kernel before the response) and with the
databases on the host network: the eight-core section, what persistence costs, and the
libmicrohttpd + `mongoc` row. The rest of the per-core throughput, the container section
included, is from 2026-09-30 to 10-02, corDB in RAM; everything else (size, RAM, start-up, the `corHttp` rows, the client
curve, the database and eight-core sections) is from 2026-09-16 and says so. Nothing
here is a vendor estimate or a figure carried over from an earlier version. The
summary table is in the [README](https://github.com/SEAMWARE/coraine#footprint-and-speed);
this is the working underneath it. What was tried and dropped, and the regressions
and how they were found: [history](performance.md).


#### Start-up before (2026-09-16; the corHttp note 2026-11-12)


From `exec` to a served HTTP response:

| Configuration | Ready in |
|---------------|---------:|
| libmicrohttpd + `corDB` | **9 ms** |
| `corHttp` + `corDB` | 12 ms |
| libmicrohttpd + `mongoc` | 26 ms |
| `corHttp` + `mongoc` | 31 ms |

[corHttp](https://github.com/SEAMWARE-cor/corHttp)'s extra 3 ms was the connection pool it wrote up front;
since corHttp#18 (a slot set up on first use) and corRest#58 (the listening loop set up last), `corHttp` +
`corDB` with every feature but geo-queries is ready in **3.4-4.5 ms**, from 6.3-8.0 ms, and the port
answers 0.11-0.15 ms after it opens, from 2.2-3.0 ms (median of 15, ABBA, 2026-11-12). Throughput did
not change: perfRun ABBA x4, and broker CPU time per request, retrieve 8.8-10.2 µs before and 9.0-9.2
after, PATCH 16.8-18.9 and 16.9-17.4 - noise. libmicrohttpd + `corDB` on the same build: 4.7 ms.
mongoc's mongoc's
extra 17 ms is the handshake with the database server. All four are fast enough
that the broker is not something you keep warm — it is something you start.
Scale-to-zero, per-test instances, one broker per tenant on a gateway: all of
them stop being awkward at 12 ms and 17 MiB.

#### Per core before (2026-11-19)


**One physical core.** `GET /ngsi-ld/v1/entities?type=Vehicle&limit=N`.

The page size decides the rate. Requests/s and entities/s are the same number
only at `limit=1` - a figure quoted without its page size says little:

| Response | req/s per core | **entities/s per core** |
|---|---:|---:|
| 1 entity | **84 634** | 84 634 |
| 20 entities | 13 976 | **279 520** |
| 100 entities | 3 126 | **312 600** |

*(libmicrohttpd + `corDB` on disk (`--dbDir`, the durable configuration), PGO release, coraine `main` `ae9645b4`, 2026-11-19 evening - the conditions in ["`main`, 2026-11-19 evening"](#main-2026-11-19-evening). The per-request cost is fixed, so the bigger the page the more of it is
amortised — and the entities/s column is still climbing at 100.)*

**All four builds, `limit=20`:**

| Configuration | req/s per core | entities/s per core |
|---------------|---------------:|--------------------:|
| `corHttp` + `corDB` | **14 074** | **281 480** |
| libmicrohttpd + `corDB` | 13 976 | 279 520 |
| libmicrohttpd + `mongoc` | 7 248 | 144 960 |
| `corHttp` + `mongoc` | 6 914 | 138 280 |

*(All four 2026-11-19, coraine `main` `ae9645b4`, PGO release (each server its own profile-guided
build), the median of three runs. `corDB` on disk (`--dbDir`); `mongoc` against MongoDB 8.2 in a
container on the host network, pinned to seven other physical cores, the load generator on the eight
left. `corHttp` with `--httpLoops 1`. The conditions in ["`main`, 2026-11-19 evening"](#main-2026-11-19-evening).)*

Every `perfRun.sh` scenario on `mongoc`, two cores, 2026-10-08: ["mongoc: every scenario"](#mongoc-every-scenario-2026-10-08).

One core of a laptop CPU, going through MongoDB, still serves ~7 200 NGSI-LD
queries a second, delivering 145 000 entities each second.

#### Forwarding before (2026-10-02, built-in server, two rounds)

**Forwarding** - three brokers chained, a GET on A forwarded to C through B (`test/perf/corChain.sh`),
each broker on two cores, `corDB`, the built-in server, the release build with PGO (as the Docker
image), deep idle states, two rounds (2026-10-02):

| A -> B -> C | 1 caller req/s | p50 | 16 callers req/s | p50 | p99 |
|---|---:|---:|---:|---:|---:|
| HTTP all the way, small entity | 8 003-8 067 | 128 µs | 42 992-44 418 | 342-349 µs | 0.85-2.23 ms |
| HTTP all the way, 20 attributes | 4 651-5 694 | 156-217 µs | 24 415-25 127 | 631-654 µs | 1.26-1.30 ms |
| HTTP in front, cor:// between, small entity | 12 829-12 998 | 69 µs | 79 991-80 764 | 202-203 µs | 333-346 µs |
| HTTP in front, cor:// between, 20 attributes | 6 578-8 653 | 112-157 µs | 39 703-40 871 | 373-383 µs | 784-810 µs |
| cor:// end to end, small entity | 11 405-11 407 | 91 µs | 91 490-91 945 | 171-172 µs | 235-237 µs |
| cor:// end to end, 20 attributes | 6 880-6 980 | 145-147 µs | 50 988-53 642 | 292-312 µs | 398-402 µs |

#### Writes per core before (2026-11-19)


**Per core, `corDB`:**

| Operation | req/s | **entities/s** | vs one at a time |
|---|---:|---:|---:|
| `PATCH` one attribute, 50 clients | 101 528 | 101 528 | — |
| `PATCH`, 1 client | 48 861 | 48 861 | — |
| batch update, 20 per request | 10 144 | **202 880** | **2.0×** |
| merge (`PATCH /entities/{id}`), 50 clients | 76 114 | 76 114 | — |
| create one entity | 59 954 | 59 954 | — |
| batch create, 20 per request | 6 117 | **122 340** | **2.0×** |
| delete one entity | 129 873 | 129 873 | — |
| batch delete, 20 per request | 23 592 | **471 840** | **3.6×** |

*(2026-11-19, libmicrohttpd, `corDB` on disk (`--dbDir`, the durable configuration), PGO release,
coraine `main` `ae9645b4`, 2026-11-19 evening - the conditions in ["`main`, 2026-11-19 evening"](#main-2026-11-19-evening). Deletes are measured against a store of 40 000 entities, refilled before every repeat -
a delete consumes what it measures.)*

Batching is worth two to four times per entity: one HTTP request, one
URL-parameter parse, one `@context` resolution and one lock acquisition amortised
over twenty instead of paid twenty times. (libmicrohttpd: a batch is handed to a
worker; on the built-in server it is a coroutine - above.)

#### Spot check, 2026-11-18

This check ran every `perfRun.sh` scenario on one core, libmicrohttpd + `corDB` on disk, with the same build as above (`-O2`, **no PGO**). The patched and the released libmicrohttpd ran in ABBA order, 2026-11-18 23:40 to 11-19 00:45. The two libraries agree on every scenario within the run-to-run spread. The largest difference is batch create's p99, 11 % higher with the patch, on runs that were 4 % apart. The table compares tonight's numbers with the PGO `--dbDir` column of "Profile-guided" below (coraine 0.5.0, 2026-10-10):

| One core, libmicrohttpd, `corDB` on disk | 2026-11-18, no PGO | range of 4 runs | vs 0.5.0 PGO |
|---|---:|---:|---:|
| query, 1 entity | 76 589 | 75 517-77 234 | -7.4 % |
| query, 20 entities | 11 128 | 10 911-11 304 | -11.5 % |
| query, 100 entities | 2 433 | 2 395-2 459 | -11.5 % |
| query, 20 entities, 200 connections | 11 080 | 10 932-11 160 | -11.2 % |
| retrieve | 87 741 | 86 042-88 977 | -3.5 % |
| PATCH, 1 connection | 43 294 | 36 785-46 199 | -11.0 % |
| PATCH, 50 connections | 95 855 | 95 309-96 805 | -8.2 % |
| create | 54 358 | 53 821-54 664 | -0.6 % |
| create, 1 connection | 33 068 | 31 886-33 561 | -2.8 % |
| merge | 70 852 | 69 001-72 313 | -9.8 % |
| delete | 125 543 | 121 507-127 324 | -0.9 % |
| batch update (20) | 8 792 | 8 708-8 871 | -12.3 % |
| batch create (20) | 5 600 | 5 513-5 715 | -4.6 % |
| batch delete (20) | 23 169 | 23 014-23 450 | -2.7 % |
| PATCH, 1 subscriber | 21 266 | 21 045-21 550 | -3.5 % |
| PATCH, ~210 subscriptions | 20 148 | 19 952-20 411 | -5.9 % |

PGO is worth +1 % to +9 % on this build (see "Profile-guided"), which covers most of the gap, but not all of it: the queries are 11.5 % lower against PGO's +8 %, batch update 12.3 % lower against PGO's +7 %. The night of 2026-11-19 followed that up, below.

#### Where the queries went, 2026-11-19

**Today's `main` with PGO.** coraine `main` (`edc2c52c`) and every library at its `main`, `make pgo PGO_RESTORE_DEBUG=0`, three perfRun runs, the same machine and configuration as the spot check (one core, libmicrohttpd, `corDB` `--dbDir`), 02:22-03:12. Medians, against 0.5.0's PGO `--dbDir` column of "Profile-guided":

| One core, libmicrohttpd, `corDB` on disk | `main` PGO | range of 3 runs | vs 0.5.0 PGO |
|---|---:|---:|---:|
| query, 1 entity | 80 454 | 80 330-81 748 | -2.7 % |
| query, 20 entities | 12 177 | 12 102-12 230 | -3.2 % |
| query, 100 entities | 2 655 | 2 632-2 656 | -3.5 % |
| query, 20 entities, 200 connections | 12 088 | 12 085-12 135 | -3.1 % |
| retrieve | 92 041 | 91 372-94 242 | +1.2 % |
| PATCH, 1 connection | 48 853 | 46 457-49 636 | +0.5 % |
| PATCH, 50 connections | 103 491 | 102 838-106 632 | -0.9 % |
| create | 59 683 | 59 014-59 887 | +9.1 % |
| create, 1 connection | 35 910 | 33 341-35 947 | +5.5 % |
| merge | 75 976 | 75 362-77 344 | -3.3 % |
| delete | 122 217 | 119 895-126 273 | -3.5 % |
| batch update (20) | 9 740 | 9 658-9 834 | -2.8 % |
| batch create (20) | 5 796 | 5 736-5 841 | -1.3 % |
| batch delete (20) | 23 697 | 23 337-23 860 | -0.5 % |
| PATCH, 1 subscriber | 21 987 | 21 952-22 203 | -0.3 % |
| PATCH, ~210 subscriptions | 20 979 | 20 441-21 039 | -2.0 % |

The gap is down to ~3 % on the queries and batch update, with create 5-9 % faster. These are runs five weeks apart, not ABBA, so 3 % is within what the machine's day-to-day state can move. The 0.5.0 tables below stand.

**coraine#589 checked.** `main` (`edc2c52c`) and #589's branch (`fe7019c7`, Service Execution), built the same way from clean trees, release without PGO, one core, 10 s queries interleaved: 11.1-11.5 k/s for both. #589 costs nothing on the query path.

**Profile.** `perf record` of the broker on the query scenario (limit 20, 50 connections, entities of five attributes), PGO `main`:

- `corTimeIso` **~7.7 %**: the response turned every createdAt/modifiedAt (entity and each attribute) into an ISO string, then stripped them, since the request did not ask for sysAttrs. 12 of the 13 strings per entity were thrown away.
- libc float printing **~8 %**: corJson's render-size estimate printed every float to measure it, then the render printed it again.
- the JSON render itself: `pushEscapedStringF` ~16 %, the size estimate (`escapedStringLen`) 6-7 %.

Neither waste is new. 0.5.0's sources (corNgsild `5cfed34`, corJson `bd0c7b4`) do the same, so these explain where the time goes, not the 3 %.

**Fixed: [corNgsild#128](https://github.com/SEAMWARE-cor/corNgsild/pull/128)** strips the system attributes before the ISO conversion, and **[corJson#17](https://github.com/SEAMWARE-cor/corJson/pull/17)** makes a float's size a bound instead of a second print (fuzzed against the printer over 9 million values, never below it). Measured together, perfRun on one core, libmicrohttpd, `corDB` `--dbDir`, release **without** PGO, ABBA order (A B B A, 2026-11-19 04:59-06:05). A = `main`, B = `main` + both PRs:

| One core, libmicrohttpd, `corDB` on disk | A (`main`) | B (+ both) | gain | p99 A -> B |
|---|---:|---:|---:|---:|
| query, 1 entity | 79 004 | 83 941 | +6.2 % | 0.7 -> 0.6 ms |
| query, 20 entities | 11 577 | 13 576 | **+17.3 %** | 4.2 -> 3.6 ms |
| query, 100 entities | 2 517 | 2 976 | **+18.2 %** | 19.2 -> 16.2 ms |
| query, 20 entities, 200 connections | 11 560 | 13 514 | **+16.9 %** | 17.7 -> 14.9 ms |
| query, rare type in 300 000 entities, offset 1000 | 8 422 | 9 308 | +10.5 % | 5.8 -> 5.2 ms |
| retrieve | 89 952 | 98 312 | +9.3 % | 0.6 -> 0.5 ms |
| PATCH, 1 connection | 42 895 | 46 935 | +9.4 % | |
| merge | 71 947 | 74 592 | +3.7 % | 1.0 -> 1.2 ms |
| PATCH (50), create, delete, batches, subscriptions | | | -0.7 % to +4.4 %, the runs overlapping | unchanged |

Both B runs beat both A runs on every query scenario. The writes don't render entities, so they don't change. The gain is on top of PGO's (the two are independent: one removes work, the other lays the remaining work out better), which puts the queries well past 0.5.0's numbers once the two PRs are in.

#### `main`, 2026-11-19 evening

Every `perfRun.sh` scenario on all four builds, today's `main` after the query work of the night before
(corNgsild#128, corJson#17) was merged. Medians of three runs, requests/s:

| One core | libmicrohttpd, `corDB` | `corHttp`, `corDB` | libmicrohttpd, `mongoc` | `corHttp`, `mongoc` | libmicrohttpd, `corDB`: vs the night before |
|---|---:|---:|---:|---:|---:|
| query, 1 entity | 84 634 | 81 885 | 20 504 | 17 678 | +5.2 % |
| query, 20 entities | 13 976 | 14 074 | 7 248 | 6 914 | +14.8 % |
| query, 100 entities | 3 126 | 3 134 | 1 581 | 1 568 | +17.7 % |
| query, 20 entities, 200 connections | 13 966 | 14 055 | 7 457 | 6 401 | +15.5 % |
| retrieve | 97 566 | 92 473 | 23 312 | 19 660 | +6.0 % |
| PATCH, 1 connection | 48 861 | 47 997 | 4 932 | 4 897 | +0.0 % |
| PATCH, 50 connections | 101 528 | 94 385 | 14 278 | 12 358 | -1.9 % |
| create | 59 954 | 58 089 | 23 495 | 18 924 | +0.5 % |
| create, 1 connection | 34 027 | 37 029 | 9 049 | 9 321 | -5.2 % |
| merge | 76 114 | 72 279 | 16 507 | 14 736 | +0.2 % |
| delete | 129 873 | 110 834 | 19 984 | 16 798 | +6.3 % |
| batch update (20) | 10 144 | 11 342 | 2 239 | 2 291 | +4.1 % |
| batch create (20) | 6 117 | 6 983 | 6 725 | 6 432 | +5.5 % |
| batch delete (20) | 23 592 | 30 548 | 8 115 | 7 791 | -0.4 % |
| PATCH, 1 subscriber | 22 236 | 41 552 | 8 386 | 8 113 | +1.1 % |
| PATCH, ~210 subscriptions | 21 215 | 37 834 | 7 938 | 7 743 | +1.1 % |

The queries gained the 15-18 % the night's A/B measured; everything else is within the run-to-run
spread. `corHttp` sends notifications at about twice libmicrohttpd's rate (PATCH, 1 subscriber), as in
0.5.0.

| | |
|---|---|
| Source | coraine `main` `ae9645b4`, every library at its `main` |
| Builds | `make pgo PGO_RESTORE_DEBUG=0` + `make install_pgo`, once with libmicrohttpd and once with `COR_HTTP_SERVER=builtin`, each trained by `pgoTrain.sh` |
| Machine | as in "Profile-guided"; idle states **deep**; no browser running |
| Load | `perfRun.sh`, `PERF_BROKER_CORES=1` (the broker on CPU 0), 5 s x 3 per scenario, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` (those scenarios not reported); `--httpLoops 1` on `corHttp` |
| Store | `corDB` on disk (`--dbDir`, the default `--dbSync`); `mongoc` against MongoDB 8.2 in a container on the host network, `--cpuset-cpus 1-7`, `PERF_RESERVED_CORES=7`, the load generator on CPUs 8-15 |
| Runs | 2026-11-19 17:11-20:43: libmicrohttpd `corDB`, then `mongoc`, then `corHttp` `corDB`, then `mongoc`; each run waited for the load average to drop below 1.5 |

**Core scaling** (`coreScale.sh`: `limit=20` queries on its own fixture, libmicrohttpd, `corDB` in RAM): 17 307 requests/s on one physical
core, 32 873 on two, 58 007 on four, 102 302 on eight - 5.9 times one core's rate on eight.

#### What the database costs, before (2026-10-05; MongoDB 8.2)


Every figure above pins the *broker* to one core and lets the database have the
rest of the machine. That is the right way to measure a broker core, and it
quietly assumes a database that is never the limit. Here is the price of that
assumption.

**Cores of *deployment* behind one saturated broker core** — measured CPU of
both processes, not assumed:

| | `corDB` | `mongoc` |
|---|---:|---:|
| query, `limit=20` | **1.00** | 1.65 |
| `GET /entities/{id}` | **1.00** | 2.27 |
| `PATCH` | **1.00** | 3.61 |
| batch update | **1.00** | **5.06** |

**And the sweep that answers "how much does MongoDB need in order not to be the
bottleneck?"** — broker fixed at one core, mongod's core budget narrowed with
the container's cpuset:

| mongod cores | query | `PATCH` | batch-20 |
|---:|---:|---:|---:|
| 1 | 4 978 | 4 491 | 544 |
| 2 | 4 862 | 7 776 | 959 |
| 3 | 4 517 | **8 553** | 1 243 |
| 4 | 4 486 | 8 265 | **1 392** |
| 5 | 4 838 | 8 148 | 1 390 |
| 6 | 4 604 | 8 290 | 1 426 |
| 7 | 4 499 | 8 193 | 1 388 |

**Reads need one mongod core. Writes need three, and batch writes four.** Five
cores of machine to do what `corDB` does on one.

#### One machine, eight cores, shared by everything

**Requests/s:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 43 811 | 25 605 | 117 299 | 83 325 | 201 907 | 6 508 | 5 009 |
| create, 1 connection | 8 181 | 8 112 | 28 540 | 22 816 | 31 407 | 4 203 | 1 043 |
| batch create (20) | 12 070 | 2 463 | 13 864 | 7 955 | 51 141 | 3 610 | 1 804 |
| merge | 27 150 | 19 195 | 101 528 | 80 441 | 124 902 | 6 437 | 5 308 |
| `PATCH` | 17 486 | 13 215 | 145 664 | 120 379 | 174 382 | 6 519 | 5 497 |
| `PATCH`, 1 connection | 3 891 | 3 424 | 38 332 | 36 714 | 39 631 | 3 504 | 964 |
| batch update (20) | 3 130 | 2 227 | 34 762 | 23 239 | 40 501 | 2 472 | 2 120 |
| `DELETE` | 28 399 | 23 547 | 205 280 | 183 448 | 221 244 | 18 912 | 9 343 |
| batch delete (20) | 7 351 | 6 278 | 67 070 | 48 329 | 69 480 | 3 163 | 2 467 |
| `GET /entities/{id}` | 55 595 | 51 998 | 481 812 | 493 889 | 469 348 | 31 727 | 31 441 |
| query, `limit=20` | 24 143 | 22 957 | 76 649 | 78 933 | 76 213 | 5 543 | 5 507 |

**Latency, p50 / p95 / p99, ms:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 1.08 / 1.44 / 2.37 | 1.59 / 13.9 / 28.5 | 0.32 / 8.38 / 15.6 | 0.42 / 16.4 / 35.9 | 0.23 / 0.37 / 0.45 | 6.86 / 14.6 / 19.3 | 9.41 / 18.3 / 25.4 |
| create, 1 connection | 0.11 / 0.18 / 0.20 | 0.11 / 0.15 / 0.17 | 0.03 / 0.04 / 1.02 | 0.04 / 0.06 / 1.32 | 0.03 / 0.03 / 0.04 | 0.23 / 0.28 / 0.34 | 0.92 / 1.13 / 1.21 |
| batch create (20) | 3.60 / 9.55 / 27.3 | 18.4 / 68.3 / 109 | 2.35 / 10.1 / 12.5 | 4.09 / 24.8 / 78.6 | 0.83 / 1.92 / 2.85 | 12.4 / 27.9 / 38.3 | 26.2 / 46.6 / 61.8 |
| merge | 1.76 / 2.15 / 2.50 | 2.44 / 4.10 / 4.78 | 0.46 / 0.86 / 1.06 | 0.54 / 1.15 / 1.43 | 0.38 / 0.63 / 0.76 | 7.35 / 11.9 / 15.2 | 8.95 / 17.0 / 22.9 |
| `PATCH` | 2.73 / 3.20 / 3.48 | 3.56 / 5.98 / 6.70 | 0.32 / 0.56 / 0.69 | 0.36 / 0.76 / 0.94 | 0.26 / 0.45 / 0.54 | 7.25 / 11.8 / 14.7 | 8.63 / 16.6 / 22.8 |
| `PATCH`, 1 connection | 0.24 / 0.29 / 0.31 | 0.28 / 0.33 / 0.37 | 0.02 / 0.03 / 0.03 | 0.03 / 0.03 / 0.03 | 0.02 / 0.02 / 0.03 | 0.28 / 0.29 / 0.32 | 1.04 / 1.09 / 1.19 |
| batch update (20) | 15.3 / 17.8 / 19.1 | 21.5 / 28.9 / 32.8 | 1.32 / 1.83 / 2.51 | 1.95 / 2.97 / 3.97 | 1.17 / 1.37 / 1.50 | 18.6 / 31.4 / 39.3 | 21.7 / 40.9 / 53.8 |
| `DELETE` | 1.65 / 1.98 / 2.49 | 1.94 / 3.42 / 4.33 | 0.19 / 0.37 / 0.45 | 0.23 / 0.40 / 0.47 | 0.17 / 0.37 / 0.46 | 2.46 / 3.91 / 5.37 | 5.09 / 8.93 / 12.0 |
| batch delete (20) | 5.71 / 13.3 / 15.9 | 6.93 / 14.8 / 19.2 | 0.66 / 0.86 / 0.96 | 0.92 / 1.34 / 1.49 | 0.57 / 0.80 / 1.18 | 13.7 / 27.0 / 35.9 | 16.5 / 38.1 / 75.2 |
| `GET /entities/{id}` | 0.86 / 1.11 / 1.33 | 0.92 / 1.21 / 1.48 | 0.10 / 0.17 / 0.18 | 0.09 / 0.13 / 0.14 | 0.10 / 0.16 / 0.17 | 1.47 / 2.79 / 4.11 | 1.48 / 2.84 / 4.18 |
| query, `limit=20` | 1.98 / 2.76 / 3.36 | 2.07 / 3.00 / 3.66 | 0.63 / 1.16 / 1.17 | 0.54 / 0.93 / 0.94 | 0.60 / 1.06 / 1.08 | 7.94 / 17.2 / 21.7 | 8.01 / 17.5 / 22.4 |

Eight physical cores for the whole deployment - the broker, and the databases it needs (mongod 8.2 and
PostgreSQL 16 + TimescaleDB as containers on the host network - no port mapping - pinned to the same
cores); the load generator on the other eight, standing in for clients. 50 connections unless said,
median of 3 × 5 s, `test/perf/perfRun.sh`, AMD Ryzen 9 8940HX, 2026-10-05 - the column coraine +
MongoDB + TimescaleDB 2026-10-21, its history written by the writers (`--troeWriters`, 8); the reads,
which no history touches, came out 3-6 % apart across the two dates. coraine a PGO release,
corDB on disk with `--dbDir`, its log memory-mapped: a write's record is in the kernel before the
response, so a broker that dies loses nothing it acknowledged, and a machine that dies at most the
last 100 ms - MongoDB's default. Orion-LD 1.15.0-next, its release build (`-O3`), `-mongocOnly`.

- **History is where it shows.** In a database server it costs a write 1-80 % (coraine + MongoDB +
  TimescaleDB: create 43 811 → 25 605, batch create (20) 12 070 → 2 463; Orion-LD + PostgreSQL 14-75 %);
  in corDB 4-43 %, and coraine with corDB and its history outruns MongoDB without any on every write but
  batch create (20) - and MongoDB + TimescaleDB 2.8-11×.
- **Against Orion-LD with its history**: coraine with corDB and its history is 4.4-38× on every row,
  reads included.
- **Persistence costs little:** ramDB, no disk at all, is 1.0-1.7× corDB on disk; 3.7× on batch
  create, which grows the store fastest and so snapshots most.
- **Reads** do not touch history in any configuration. corDB answers a retrieve 8.7× MongoDB's rate,
  481 812 a second at a p99 of 0.18 ms.
- **The tails of a write** follow the throughput: p99 of a batch update 3.97 ms (corDB + history) against
  32.8 ms (MongoDB + TimescaleDB).

#### mongoc: every scenario, 2026-10-08

`test/perf/perfRun.sh mongoc` on `main` `6493d6c2` (with the `{type, createdAt, _id}` index), three runs
(2026-10-08 23:21 - 2026-10-09 00:08, between them the runs of the commit before - above):

| | |
|---|---|
| Build | `make release`, every library release (no `COR_T_ON` marker in the broker or `mongoc.so`), no PGO, libmicrohttpd |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states deep |
| MongoDB | 8.2.12 in a container (`mongo:8.2`) through a port mapping (`-p 27017:27017`), not pinned |
| Load | `PERF_BROKER_CORES=2` (broker on CPUs 0-1, wrk on 2-15), `PERF_DURATION=4s`, `PERF_REPEATS=3`; the delete scenarios' wrk ceiling cut from 60 s to 3 s as in "The request arena's sizes" |

Requests/s; the spread is (largest - smallest) / mean of the three:

| scenario | run 1 | run 2 | run 3 | spread | p99 ms, runs 1 / 2 / 3 |
|---|---:|---:|---:|---:|---:|
| query `limit=1`, c50 | 27 106 | 28 446 | 29 033 | 6.8 % | 3.75 / 3.62 / 3.18 |
| query `limit=20`, c50 | 11 264 | 11 416 | 11 438 | 1.5 % | 7.33 / 7.17 / 6.86 |
| query `limit=20`, c200 | 10 822 | 11 353 | 11 405 | 5.2 % | 21.96 / 20.81 / 21.25 |
| query `limit=100`, c50 | 3 088 | 3 193 | 3 230 | 4.5 % | 35.28 / 27.17 / 36.34 |
| `GET /entities/{id}`, c50 | 33 741 | 35 531 | 35 721 | 5.7 % | 3.62 / 3.25 / 3.21 |
| `PATCH .../attrs`, c50 | 17 266 | 18 335 | 18 199 | 6.0 % | 4.14 / 3.83 / 3.88 |
| `PATCH .../attrs`, c1 | 3 178 | 3 182 | 3 468 | 8.9 % | 2.03 / 0.99 / 0.67 |
| merge, c50 | 21 426 | 22 665 | 22 987 | 7.0 % | 3.87 / 3.50 / 3.99 |
| batch update (20), c50 | 1 551 | 1 649 | 1 707 | 9.5 % | 44.49 / 33.98 / 32.89 |
| create, c50 | 30 825 | 33 287 | 33 651 | 8.7 % | 4.14 / 4.13 / 3.68 |
| create, c1 | 6 808 | 7 410 | 7 410 | 8.4 % | 1.75 / 1.10 / 0.26 |
| batch create (20), c50 | 6 005 | 6 222 | 6 682 | 10.7 % | 26.91 / 53.19 / 40.31 |
| `DELETE`, c50 | 23 421 | 25 563 | 26 005 | 10.3 % | 6.50 / 4.64 / 4.52 |
| batch delete (20), c50 | 3 091 | 3 165 | 3 251 | 5.0 % | 24.55 / 26.45 / 25.32 |
| `PATCH`, 1 subscriber, c50 | 11 051 | 11 721 | 11 873 | 7.1 % | 9.28 / 9.07 / 7.10 |
| `PATCH`, ~210 subscriptions, c50 | 10 871 | 11 277 | 11 357 | 4.4 % | 8.70 / 8.26 / 7.95 |
| 100 000 entities, 1 % type: `limit=20` | 11 377 | 11 369 | 11 499 | 1.1 % | 7.06 / 6.95 / 6.92 |
| 100 000, 1 %: `limit=100` | 3 157 | 3 177 | 3 200 | 1.4 % | 28.00 / 29.10 / 34.09 |
| 100 000, 1 %: `limit=20&offset=500` | 3 653 | 3 928 | 3 910 | 7.2 % | 20.20 / 20.09 / 20.07 |
| 300 000 entities, 1 % type: `limit=20` | 11 383 | 11 495 | 11 426 | 1.0 % | 6.93 / 7.07 / 7.76 |
| 300 000, 1 %: `limit=20&offset=1000` | 1 953 | 1 960 | 1 750 | 11.1 % | 34.22 / 32.98 / 39.03 |
| 300 000, 0.1 % type: `limit=20` | 11 219 | 11 491 | 11 265 | 2.4 % | 7.00 / 7.07 / 6.95 |
| 300 000, 0.1 %: `limit=20&offset=200` | 6 649 | 7 022 | 6 801 | 5.5 % | 10.92 / 10.87 / 11.12 |

Two broker cores and an unpinned MongoDB behind a port mapping: not the conditions of the per-core
tables above (one core, PGO, MongoDB on the host network and pinned), and not to be compared with them.
One run of the commit before, in this session, ended at the delete pool's fill (`curl` exit 52, an empty
reply) and was run again; the runs of `main` did not.

## 2026-10-27 - the persistence pause measured; batches waiting on the tree heap

**The pause (#485, corDB#44) cost nothing a request, and batches looked 26-48 % slower.**
`perfRun.sh corDB`, the durable configuration (`--dbDir` on ext4, NVMe, `--dbSync interval`, `--troe
none`), plain release, A = coraine `f5334c12` + corDB `e5245d4`, B = coraine `2fa6186e` + corDB `173c7c7`,
the same libraries, A B B A: every single-entity scenario within ±2.5 % (create c50 +0.1 %, PATCH c50
−2.4 %, merge −1.3 %, reads and subscriptions within ±2 %), but batch update (20) −26.5 %, batch create
(20) −27.6 %, batch delete (20) −47.5 %, both runs of a side within 1 %.

**Not the pause.** Measured one at a time, with wrk at 50 connections against a fresh store of 100
entities:

- *The log allocated ahead.* corDB's flusher allocates 8 MiB ahead of the records every round
  (`posix_fallocate`, under the log's mutex). Allocating only when less than 8 MiB is left, then 16 MiB
  at once: 16 200-16 400 batch updates/s against B's 14 700-16 500 - no change.
- *corDB at all.* A's corDB built against B's coraine: as slow as B (16 600-16 800 against A's 23 300 -
  23 500). The admission check (`storePauseAdmit`) is one atomic load, and there `db.paused` was NULL.
- *The data layout.* B's globals are A's moved by 0x2000 - whole pages, no new false sharing.

**Contention.** The CPU and the context switches of the broker a request (`/proc`): a batch update
~1 000 µs of CPU and 20 voluntary switches on A, ~1 650 µs and 36 on B - against 27 µs and 2 for a
PATCH on both. With one connection the two did the same work (~100 µs a batch update, B 3 % faster);
from 8 to 50 connections even A lost throughput (27 800 → 23 000) while its CPU a request grew
tenfold. Thread stacks sampled with gdb under the load (30 stops, 2 100 stacks a side) named it: the
tree heap's mutex per size class, in `corTreeHeapAlloc` and `corTreeHeapFree`, taken for every node
the batch's merge cloned and freed - with the store's write lock, most of what the threads waited on.
B's small changes moved more of the waiting onto the heap's mutexes; they added no work.

**The fix: a cache per thread and class (corTree).** First with 32 blocks a batch whatever their size:
batch update 23 500 → 35 000, batch create 13 400 → 32 300, but a 16-thread stress test spread over
every class held 35 MiB of heap against 2.5 MiB without caches - a 1 KiB block's batch is 32 KiB. A
batch of 4 KiB worth (32 blocks of up to 128 bytes, 4 of 1 024) brought it to 8.7 MiB, the batch
numbers unchanged. The full perfRun then showed single deletes −8.7 % and creates into the large store
−9.3 %: the cache was filled by linking 32 fresh blocks of the page under the class's mutex - the
first touch of a new page, its fault, under the lock. Filling it with a range of the page instead
(pointers only; the memory touched when used, with no lock) put single deletes back at B's rate. The
full perfRun of the final code against B (B F F B): batch update +78.7 %, batch create +186 %, batch
delete +225 %, single delete −2.4 %, create into the large store +0.8 %, RSS of 300 000 entities
unchanged - in [Threads building trees at once](../performance.md#threads-building-trees-at-once). The
stress test (16 threads, 9.3 million frees, 300 000 of them by another thread, threads ending with
full caches) found no block handed out twice nor overwritten, under ThreadSanitizer and UBSan too.

The batch delete "still open" since 2026-10-05 (11-20 % below the tables before the worker pool) was
this: more workers, more of them waiting on the same classes. With the caches it is above those tables.

## 2026-10-21 - size on disk measured again; the smallest broker

The size tables were from 2026-10-01. Measured again on main `f4f4a92a`, the same way (stripped, against a
bare `ubuntu:26.04`), with `coraine-build --release --bridges none`:

- `corHttp` + `corDB`: 4.28 → 4.83 MiB. coraine's own code 1.00 → 1.66 MiB: the executable ~0.95 →
  1.46 MiB (Service Execution, the bridge layer's DataChannels and AssetChannels, auth, the transports,
  SSE, the policy API - built since), `corDB.so` 39 → 189 KiB (the store on disk and its history).
- The added libraries 3 → 2: libmosquitto is no longer counted - the tables are without bridges now.
- libmicrohttpd's nine libraries 7.29 → 7.72 MiB (libmicrohttpd 1.0.10). `corHttp` is in both HTTP
  server builds since the bridges' ports (#429), so the built-in server no longer adds 12 KiB.
- New: the smallest broker - every switch off but `HEALTH`, `CHANNEL_STATUS_IN`, `CHANNEL_CHECKS` -
  1.35 MiB and no library; its executable 20 % smaller than the default build's.

## 2026-10-10 - 0.5.0: the broker's own code profile-guided (#307)

Until #307 (2026-10-09) `make pgo` and `make tune` profile-guided the libraries only: CMake's
`CMAKE_C_FLAGS_RELEASE` replaced the profile flags for the broker's own sources. Every PGO figure up
to then is a libraries-only one. Measured again on 0.5.0's source ("Profile-guided" on the performance
page); the per-core tables it replaced:

#### Per core, before (libmicrohttpd + `corDB`, PGO release - the libraries only, 2026-10-05)

| Response | req/s per core | entities/s per core |
|---|---:|---:|
| 1 entity | 83 372 | 83 372 |
| 20 entities | 12 703 | 254 060 |
| 100 entities | 2 737 | 273 700 |

#### Writes per core, before (libmicrohttpd, `corDB` in RAM, release without PGO, 2026-10-01)

| Operation | req/s | entities/s | vs one at a time |
|---|---:|---:|---:|
| `PATCH` one attribute, 50 clients | 96 965 | 96 965 | — |
| `PATCH`, 1 client | 47 003 | 47 003 | — |
| batch update, 20 per request | 8 056 | 161 120 | 1.7× |
| merge (`PATCH /entities/{id}`), 50 clients | 76 783 | 76 783 | — |
| create one entity | 62 500 | 62 500 | — |
| batch create, 20 per request | 8 442 | 168 840 | 2.7× |
| delete one entity | 117 398 | 117 398 | — |
| batch delete, 20 per request | 20 556 | 411 120 | 3.5× |

The tables that replace them are `corDB` on disk (`--dbDir`); the same PGO build in RAM is beside them
in "Profile-guided" (create 69 936, batch create 8 470, against 54 707 and 5 873 on disk).

## 2026-10-05 - batch update as what changed; `--dbCompress`; every table from one clean run

Every table of the performance page from one run (12:29-14:48): Chrome closed - a browser that spins
up beside a measurement is noise nobody sees - the databases on the host network, PGO release.

- **Batch update gives the store what changed**, not the whole entity (coraine#240): corDB on disk
  27 630 → 34 762 (+25.8 %), with history 19 060 → 23 239 (+21.9 %), coraine + MongoDB 2 662 → 3 130
  (+17.6 %, a `$set` of the attributes instead of a document rewrite). The rows it does not touch
  moved −3.4 % to +2.5 %.
- **The way there:** the change reports applied under corDB's write lock first - the clones, the
  record's encoding, a walk of the store for every entity - and batch update lost 13-15 % against the
  whole-entity path, which prepared all of that before the lock. Prepared before the lock, with the
  id index, it is the +22-26 % above.
- **`--dbCompress`** (corDB#8): within the noise on every row but batch create with history, −7.4 %.
- A first measurement of the change-report path ran partly while Chrome was open; its rows the
  change does not touch came out 2-7 % low. Not used.

#### The eight-core tables before (2026-10-05 01:04-03:17 and 2026-10-04 23:46-00:52: corDB with ATTRS_PUT, batch update still the whole entity)

**Requests/s:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 43 660 | 4 732 | 121 450 | 84 417 | 204 312 | 6 466 | 4 991 |
| create, 1 connection | 7 985 | 747 | 28 433 | 22 846 | 31 280 | 4 175 | 1 114 |
| batch create (20) | 12 236 | 396 | 13 521 | 7 680 | 51 660 | 3 571 | 1 770 |
| merge | 26 595 | 7 455 | 103 106 | 82 574 | 131 220 | 6 381 | 5 319 |
| `PATCH` | 17 360 | 8 516 | 144 465 | 119 962 | 183 151 | 6 500 | 5 374 |
| `PATCH`, 1 connection | 3 859 | 897 | 38 266 | 36 057 | 39 777 | 3 500 | 974 |
| batch update (20) | 2 662 | 767 | 27 630 | 19 060 | 38 396 | 2 482 | 2 081 |
| `DELETE` | 28 575 | 4 826 | 211 939 | 189 868 | 225 379 | 18 494 | 9 457 |
| batch delete (20) | 7 346 | 2 178 | 66 526 | 49 863 | 66 600 | 3 138 | 2 489 |
| `GET /entities/{id}` | 53 102 | 54 024 | 470 714 | 496 282 | 467 884 | 31 199 | 30 918 |
| query, `limit=20` | 22 107 | 23 567 | 76 563 | 80 441 | 77 306 | 5 521 | 5 217 |

**Latency, p50 / p95 / p99, ms:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 1.08 / 1.46 / 2.37 | 9.45 / 18.6 / 31.2 | 0.31 / 5.94 / 9.71 | 0.43 / 15.7 / 33.6 | 0.22 / 0.38 / 0.47 | 6.89 / 14.6 / 21.6 | 9.44 / 18.1 / 24.7 |
| create, 1 connection | 0.12 / 0.18 / 0.20 | 1.32 / 1.45 / 23.4 | 0.03 / 0.04 / 1.02 | 0.04 / 0.06 / 1.30 | 0.03 / 0.03 / 0.04 | 0.23 / 0.28 / 0.35 | 0.90 / 0.98 / 1.14 |
| batch create (20) | 3.62 / 8.26 / 22.0 | 109 / 241 / 326 | 2.34 / 10.6 / 14.8 | 4.14 / 27.9 / 98.2 | 0.83 / 1.89 / 2.82 | 12.6 / 27.8 / 38.9 | 26.4 / 47.6 / 63.7 |
| merge | 1.80 / 2.20 / 2.55 | 5.68 / 13.2 / 16.2 | 0.44 / 0.80 / 1.01 | 0.56 / 1.06 / 1.30 | 0.32 / 0.82 / 1.02 | 7.36 / 11.9 / 15.1 | 8.88 / 16.5 / 22.4 |
| `PATCH` | 2.76 / 3.24 / 3.51 | 5.01 / 10.8 / 13.4 | 0.31 / 0.64 / 0.79 | 0.37 / 0.78 / 0.99 | 0.26 / 0.40 / 0.47 | 7.27 / 11.8 / 14.7 | 8.76 / 17.3 / 23.8 |
| `PATCH`, 1 connection | 0.24 / 0.29 / 0.34 | 1.10 / 1.21 / 1.28 | 0.02 / 0.03 / 0.03 | 0.03 / 0.03 / 0.04 | 0.02 / 0.02 / 0.03 | 0.28 / 0.29 / 0.31 | 1.03 / 1.09 / 1.20 |
| batch update (20) | 17.8 / 21.3 / 23.0 | 56.7 / 133 / 162 | 1.60 / 2.70 / 3.23 | 2.29 / 4.12 / 5.01 | 1.23 / 1.47 / 1.62 | 18.6 / 32.3 / 40.6 | 21.9 / 43.4 / 56.7 |
| `DELETE` | 1.64 / 1.97 / 2.44 | 7.81 / 19.0 / 24.1 | 0.21 / 0.35 / 0.42 | 0.19 / 0.42 / 0.50 | 0.18 / 0.32 / 0.38 | 2.50 / 4.06 / 5.70 | 5.00 / 8.90 / 12.2 |
| batch delete (20) | 5.70 / 12.6 / 16.0 | 14.2 / 50.3 / 80.2 | 0.67 / 0.85 / 0.97 | 0.92 / 1.10 / 1.19 | 0.59 / 0.83 / 0.98 | 14.0 / 28.1 / 35.9 | 16.1 / 36.4 / 66.6 |
| `GET /entities/{id}` | 0.90 / 1.16 / 1.37 | 0.89 / 1.14 / 1.36 | 0.10 / 0.15 / 0.17 | 0.09 / 0.13 / 0.15 | 0.10 / 0.14 / 0.91 | 1.49 / 2.87 / 4.26 | 1.51 / 2.86 / 4.17 |
| query, `limit=20` | 2.08 / 3.51 / 4.34 | 2.02 / 2.88 / 3.56 | 0.64 / 0.84 / 0.85 | 0.59 / 0.89 / 0.92 | 0.52 / 1.54 / 1.60 | 7.95 / 17.5 / 22.3 | 8.48 / 18.8 / 25.0 |

Eight physical cores for the whole deployment - the broker, and the databases it needs (mongod 8.2 and
PostgreSQL 16 + TimescaleDB as containers on the host network - no port mapping - pinned to the same
cores); the load generator on the other eight, standing in for clients. 50 connections unless said,
median of 3 × 5 s, `test/perf/perfRun.sh`, AMD Ryzen 9 8940HX, 2026-10-04/05. coraine a PGO release,
corDB on disk with `--dbDir`, its log memory-mapped: a write's record is in the kernel before the
response, so a broker that dies loses nothing it acknowledged, and a machine that dies at most the
last 100 ms - MongoDB's default. Orion-LD 1.15.0-next, its release build (`-O3`), `-mongocOnly`.

- **History is where it shows.** In a database server it costs a write 51-97 % (coraine + MongoDB +
  TimescaleDB: create 43 660 → 4 732; Orion-LD + PostgreSQL 16-73 %); in corDB 6-43 %, and coraine with corDB
  and its history outruns MongoDB without any on every write but batch create (20) - and MongoDB + TimescaleDB
  11-40×.
- **Against Orion-LD with its history**: coraine with corDB and its history is 4.3-37× on every row,
  reads included.
- **Persistence costs little:** ramDB, no disk at all, is 1.0-1.7× corDB on disk; 3.8× on batch
  create, which grows the store fastest and so snapshots most.
- **Reads** do not touch history in any configuration. corDB answers a retrieve 8.9× MongoDB's rate,
  470 714 a second at a p99 of 0.17 ms.
- **The tails of a write** follow the throughput: p99 of a batch update 5.01 ms (corDB + history) against
  162 ms (MongoDB + TimescaleDB).

#### What persistence costs, before (2026-10-05 03:28-04:00)

`--dbDir` makes corDB survive a restart: every write appends its effect to a log - memory-mapped, so
the record is in the kernel's page cache before the response - synced every 100 ms (`--dbSync
interval`, the default), with snapshots as the log grows
([corDB's persistence](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md)).
`test/perf/perfRun.sh corDB`, PGO release, one tenant, the log on an NVMe disk (ext4), AMD Ryzen 9
8940HX (32 threads, nothing pinned), 2026-10-05 - requests/s, against the same broker without
`--dbDir`:

| scenario | in RAM | `--dbDir` | change | `--dbSync request` | change |
|---|---:|---:|---:|---:|---:|
| query, `limit=20`, c50 | 140 093 | 141 287 | +1 % | 127 746 | −9 % |
| `GET /entities/{id}`, c50 | 651 255 | 661 057 | +2 % | 581 824 | −11 % |
| `PATCH`, c50 | 142 304 | 111 438 | −22 % | 24 100 | −83 % |
| `PATCH`, c1 | 51 094 | 48 131 | −6 % | 1 809 | −96 % |
| merge, c50 | 84 944 | 73 824 | −13 % | 24 058 | −72 % |
| `DELETE`, c50 | 170 449 | 160 439 | −6 % | 23 407 | −86 % |
| batch update (20), c50 | 37 858 | 27 041 | −29 % | 13 826 | −63 % |
| batch delete (20), c50 | 56 348 | 50 834 | −10 % | 21 677 | −62 % |
| create, c50 | 124 399 | 84 444 | −32 % | 18 870 | −85 % |
| create, c1 | 37 839 | 33 175 | −12 % | 1 739 | −95 % |
| batch create (20), c50 | 69 536 | 21 444 | −69 % | 8 654 | −88 % |

- **Reads cost nothing.** A query or a retrieve never touches the log.
- **A write that changes the store costs 6-29 %** - the encoding of its record and its copy into the
  mapped log. A write that updates attributes logs those attributes, not the entity (corDB's design,
  § 3): the more attributes an entity has beside the one a PATCH touches, the more that saves.
- **Creates cost more because the store grows**, and a growing store needs snapshots: batch create
  loses 69 % of its throughput, its p99 22.2 ms against 1.93 ms in RAM - a snapshot takes the write lock
  for a few milliseconds at a time.
- **`--dbSync request` is the disk's speed**: a write answers when its record is synced, so one
  connection does ~1 800 writes/s and fifty share each sync (group commit) for ~19 000-24 000.
- **Recovery is not a pause worth planning for**: 100 000 entities (38 MB of log or of snapshot) are
  back in **0.19 s** after `kill -9` (the log replayed) or a clean stop (the snapshot loaded) -
  measured 2026-10-04, the format unchanged since.

## 2026-10-05 - an attribute update logs the attributes, not the entity

corDB logged a whole entity for every write, a PATCH of one attribute too. Now a write that updates
attributes logs those attributes (corDB's `ATTRS_PUT`): the members it named, each whole after the
write. On the perf fixture's entity (five attributes, ~550 bytes), PGO release, against the run before
it (corDB with the mapped log, same build otherwise):

| | before | after | |
|---|---:|---:|---:|
| `PATCH`, corDB on disk, 8 cores | 127 762 | 144 465 | +13.1 % |
| `PATCH`, corDB on disk + history, 8 cores | 107 860 | 119 962 | +11.2 % |
| `PATCH`, `--dbDir`, nothing pinned | 99 571 | 111 438 | +11.9 % |
| merge, corDB on disk / + history, 8 cores | 96 317 / 77 202 | 103 106 / 82 574 | +7.0 % |
| `PATCH`, `--dbSync request` | 22 558 | 24 100-25 301 | +7-12 % |
| *in RAM, which the change does not touch* | | | −2.8 % to +1.8 % |

An entity with a 2 KB attribute: twenty PATCHes of a small one grew the log by 47 194 bytes before,
under 20 KB now (`cordb_persist_attr_updates`). The bigger the entity, the bigger the saving.

The first `--dbSync request` run had `DELETE` at 10 582 (24 621 before): the run again, same build,
23 407. A write there waits for its sync, and that run's syncs stalled - the page has the second run.

## 2026-10-05 - every corDB-on-disk number measured again: the log memory-mapped, the databases on the host network

**Why.** corDB on disk buffered a write's log record in the process for up to 100 ms: a broker that
died (`kill -9`, a crash, an OOM kill) lost writes it had acknowledged, and the numbers published for
corDB on disk were the numbers of a store that could. The log is memory-mapped now (corDB): the record
is in the kernel before the response; only a machine that dies loses anything - the last 100 ms, as
MongoDB's default. Every number of corDB on disk was measured again; so was every number with a
database in a container: MongoDB and PostgreSQL ran behind a port mapping (`docker run -p`), a
userland proxy on every database round trip. Now `--network host`.

What changed between the tables below and today's:

- **The mapped log** costs a write 0-8.5 % (batch update the most), a read nothing - corDB's
  [persistence history](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/history/persistence.md) has
  the table, and the page preparation (`MADV_POPULATE_*`) tried and dropped.
- **The host network** gave Orion-LD + MongoDB + PostgreSQL 4-7 % on writes (create 4 656 → 4 991,
  PATCH 5 100 → 5 374, `DELETE` 8 813 → 9 457); its reads within the noise.
- **The worker pool** (as many workers as cores for a store that never waits, 2026-10-04) and **the id
  table growing in steps** (corDB) took the p99 of most rows down by a factor: a retrieve 4.3 ms →
  0.2 ms, ramDB's batch create 239 ms → 3.3 ms.
- **The PGO training** runs corDB on disk with its history too (`pgoTrain.sh`): +1-5 % on those rows
  against the build trained on corDB in RAM alone (create 81 754 → 84 559, PATCH 103 004 → 107 860).
- **Still open: batch delete** is 11 % (corDB) and 20 % (ramDB, no log at all) below the tables
  below - the pool or the id table, not the log; to be found.
- Orion-LD + TRoE crashed on a stop four times in one run (two SIGSEGV, two SIGABRT) - between
  scenarios, every number was in.

The slide for the FIWARE TSC (2026-10-05) carries the first run with the mapped log, before the PGO
training was extended - 2-5 % below this page's corDB columns.

#### Per core, before (libmicrohttpd, 2026-09-30/10-01, MongoDB 4.4 behind a port mapping)

| Response | req/s per core | entities/s per core |
|---|---:|---:|
| 1 entity | 74 915 | 74 915 |
| 20 entities | 9 822 | 196 440 |
| 100 entities | 2 082 | 208 200 |

libmicrohttpd + `mongoc`, `limit=20`: 5 858 req/s, 117 160 entities/s.

#### The eight-core tables before (2026-10-04: the log buffered in the process, the databases behind a port mapping)

**Requests/s:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 44 252 | 4 128 | 95 870 | 83 967 | 178 969 | 6 353 | 4 656 |
| create, 1 connection | 7 255 | 645 | 28 116 | 22 913 | 31 305 | 3 449 | 897 |
| batch create (20) | 12 131 | 311 | 17 059 | 7 379 | 47 090 | 3 507 | 1 522 |
| merge | 26 506 | 6 614 | 97 777 | 79 135 | 124 705 | 6 267 | 4 989 |
| `PATCH` | 16 080 | 7 240 | 133 862 | 112 056 | 173 299 | 6 407 | 5 100 |
| `PATCH`, 1 connection | 2 874 | 816 | 37 611 | 35 787 | 39 932 | 3 008 | 848 |
| batch update (20) | 2 197 | 605 | 29 076 | 20 188 | 36 650 | 2 330 | 2 000 |
| `DELETE` | 28 821 | 8 942 | 201 909 | 196 254 | 214 114 | 18 119 | 8 813 |
| batch delete (20) | 6 963 | 1 659 | 74 373 | 54 247 | 83 702 | 3 105 | 2 400 |
| `GET /entities/{id}` | 54 394 | 55 293 | 432 549 | 434 841 | 428 273 | 31 622 | 31 460 |
| query, `limit=20` | 21 304 | 21 982 | 77 273 | 77 390 | 78 052 | 5 405 | 5 403 |

**Latency, p50 / p95 / p99, ms:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 1.03 / 1.76 / 3.15 | 11.1 / 22.0 / 48.5 | 0.41 / 9.78 / 21.8 | 0.44 / 16.4 / 35.6 | 0.24 / 0.81 / 5.63 | 6.95 / 14.7 / 22.8 | 10.2 / 18.0 / 24.4 |
| create, 1 connection | 0.13 / 0.16 / 0.20 | 1.52 / 1.67 / 33.0 | 0.03 / 0.04 / 0.99 | 0.04 / 0.05 / 1.34 | 0.03 / 0.03 / 0.04 | 0.28 / 0.39 / 0.42 | 1.06 / 1.35 / 1.42 |
| batch create (20) | 3.55 / 9.16 / 28.0 | 141 / 300 / 410 | 2.14 / 12.1 / 20.3 | 4.50 / 30.3 / 62.3 | 0.79 / 10.8 / 239 | 12.7 / 28.8 / 40.1 | 30.9 / 53.4 / 68.3 |
| merge | 1.75 / 2.52 / 3.13 | 6.24 / 15.4 / 19.9 | 0.46 / 1.45 / 2.05 | 0.61 / 1.56 / 2.25 | 0.38 / 1.04 / 1.46 | 7.13 / 16.2 / 27.9 | 9.51 / 16.3 / 21.7 |
| `PATCH` | 2.92 / 3.99 / 4.65 | 5.78 / 12.9 / 16.3 | 0.37 / 1.07 / 1.55 | 0.42 / 1.30 / 1.89 | 0.26 / 0.81 / 1.12 | 6.82 / 16.5 / 31.8 | 9.30 / 16.0 / 21.3 |
| `PATCH`, 1 connection | 0.34 / 0.39 / 0.47 | 1.29 / 1.47 / 1.61 | 0.02 / 0.03 / 0.03 | 0.03 / 0.03 / 0.03 | 0.02 / 0.02 / 0.03 | 0.33 / 0.35 / 0.40 | 1.17 / 1.23 / 1.37 |
| batch update (20) | 21.5 / 28.1 / 31.1 | 73.8 / 153 / 193 | 1.62 / 3.73 / 5.39 | 2.26 / 4.62 / 6.45 | 1.34 / 2.77 / 3.78 | 19.4 / 37.9 / 50.2 | 22.3 / 46.2 / 59.0 |
| `DELETE` | 1.59 / 2.33 / 3.39 | 4.06 / 9.92 / 12.9 | 0.16 / 0.57 / 0.81 | 0.17 / 0.62 / 0.92 | 0.14 / 0.54 / 0.77 | 2.54 / 4.64 / 6.56 | 5.33 / 9.58 / 13.2 |
| batch delete (20) | 6.12 / 13.2 / 16.3 | 19.5 / 63.7 / 120 | 0.54 / 1.38 / 2.15 | 0.82 / 1.56 / 2.05 | 0.41 / 1.30 / 1.96 | 14.1 / 30.0 / 38.3 | 18.0 / 39.0 / 50.7 |
| `GET /entities/{id}` | 0.84 / 1.41 / 1.98 | 0.83 / 1.40 / 1.98 | 0.07 / 2.49 / 4.49 | 0.06 / 2.25 / 4.34 | 0.07 / 2.12 / 4.22 | 1.45 / 3.01 / 4.62 | 1.46 / 2.97 / 4.53 |
| query, `limit=20` | 2.15 / 3.57 / 5.08 | 2.08 / 3.44 / 4.87 | 0.32 / 6.21 / 9.02 | 0.30 / 6.22 / 9.19 | 0.32 / 5.66 / 6.50 | 8.35 / 15.5 / 20.7 | 8.40 / 15.8 / 21.9 |

Eight physical cores for the whole deployment - the broker, and the databases it needs (mongod 8.2 and
PostgreSQL 16 + TimescaleDB as containers pinned to the same cores); the load generator on the other
eight, standing in for clients. 50 connections unless said, median of 3 × 5 s, `test/perf/perfRun.sh`,
AMD Ryzen 9 8940HX, 2026-10-04. coraine a PGO release, corDB on disk with `--dbDir`; Orion-LD
1.15.0-next, its release build (`-O3`), `-mongocOnly`.

- **History is where it shows.** In a database server it costs a write 55-97 % (coraine + MongoDB +
  TimescaleDB: create 44 252 → 4 128); in corDB 3-57 %, and coraine with corDB and its history
  outruns MongoDB without any on every write but batch create - and MongoDB + TimescaleDB 12-44×.
- **Persistence costs little:** ramDB, no disk at all, is 1.0-1.9× corDB on disk; 2.8× on batch
  create, which grows the store fastest and so snapshots most.
- **Reads** do not touch history in any configuration. corDB answers a retrieve 8× MongoDB's rate; its
  p95/p99 there are higher (2-9 ms) because it serves 430 000 requests/s on the same 50 connections.
- **The tails of a write** follow the throughput: p99 of a batch update 6 ms (corDB + history) against
  193 ms (MongoDB + TimescaleDB).

#### What persistence costs, before (2026-10-04: the log buffered in the process)

`--dbDir` makes corDB survive a restart: every write appends its effect to a log,
synced every 100 ms (`--dbSync interval`, the default), with snapshots as the log
grows ([corDB's persistence](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md)).
`test/perf/perfRun.sh corDB`, PGO release, one tenant, the log on an NVMe disk
(ext4), AMD Ryzen 9 8940HX (32 threads, nothing pinned), 2026-10-04 - requests/s,
against the same broker without `--dbDir`:

| scenario | in RAM | `--dbDir` | change | `--dbSync request` | change |
|---|---:|---:|---:|---:|---:|
| query, `limit=20`, c50 | 134 111 | 140 810 | +5 % | 139 692 | +4 % |
| `GET /entities/{id}`, c50 | 640 083 | 665 814 | +4 % | 638 030 | 0 % |
| `PATCH`, c50 | 140 886 | 103 343 | −27 % | 16 525 | −88 % |
| `PATCH`, c1 | 51 414 | 48 155 | −6 % | 1 311 | −97 % |
| merge, c50 | 87 189 | 71 410 | −18 % | 16 072 | −82 % |
| `DELETE`, c50 | 173 285 | 160 999 | −7 % | 15 033 | −91 % |
| batch update (20), c50 | 38 330 | 31 998 | −17 % | 16 665 | −57 % |
| batch delete (20), c50 | 59 495 | 53 829 | −10 % | 19 548 | −67 % |
| create, c50 | 124 364 | 77 424 | −38 % | 15 083 | −88 % |
| create, c1 | 38 333 | 33 160 | −13 % | 1 205 | −97 % |
| batch create (20), c50 | 67 629 | 16 497 | −76 % | 10 260 | −85 % |

- **Reads cost nothing.** A query or a retrieve never touches the log.
- **A write that changes the store costs 6-27 %** - the encoding of its record
  (the whole entity today; a PATCH that logs only the attributes it touched is
  the next step - corDB's design, § 3).
- **Creates cost more because the store grows**, and a growing store needs
  snapshots: batch create, which grows it by a million entities in ten seconds,
  loses 76 % of its throughput. Its p99 drops by 94 % (257 ms to 16 ms): a
  snapshot takes the write lock for at most a few milliseconds at a time.
- **`--dbSync request` is the disk's speed**: a write answers when its record is
  synced, so one connection does ~1 200-1 300 writes/s and fifty share each sync
  (group commit) for ~15 000-16 500.
- **Recovery is not a pause worth planning for**: 100 000 entities (38 MB of log
  or of snapshot) are back in **0.19 s** after `kill -9` (the log replayed) or a
  clean stop (the snapshot loaded). A clean stop of that store, its last sync and
  its snapshot included, takes 0.19 s.

## 2026-10-04 - eight cores: coraine and Orion-LD, MongoDB, TimescaleDB, corDB, ramDB

"One machine, eight cores" in [the performance page](../performance.md) measured again: corDB on disk
now, its history in the store, ramDB, Orion-LD beside coraine, the databases as containers pinned to
the same eight cores, p50 and p95 beside p99 (`perfRun.sh` gained them: a `done()` hook in every wrk
run). What the run found on the way:

- **ramDB ran without the fast paths.** Inline dispatch and coroutines were switched on for the plugin
  NAMED corDB; ramDB - corDB in RAM only - ran every request on a worker: its retrieve 2.4× below
  corDB's. Asked of what the store is now (`neverWaits`): 178 000 → 428 000 retrieves/s.
- **The first ramDB column was a debug ramDB.so**: the local corDB `main` was not pulled after corDB#4,
  so `make pgo` built no ramDB and an old debug build stayed installed. Measured again.
- **Orion-LD**: the installed binary was a debug build; its release build (`make release`, `-O3`) was
  measured, run from its build directory. With MongoDB 8 it needs `-mongocOnly` - the legacy driver's
  OP_QUERY is gone from MongoDB 8. One Orion-LD + TRoE broker aborted on a stop between two scenarios;
  every number was in.

#### The table before (corDB in RAM, no Orion-LD, p99 only)

The tables above are per broker core. This one is the question somebody buying
a machine actually asks: eight cores, and whatever the configuration needs
running on them. The load generator is not in the budget — it stands in for
clients, which are somebody else's machines.

| Configuration | `limit=1` | `limit=20` | ent/s | `PATCH` | batch-20 | ent/s |
|---|---:|---:|---:|---:|---:|---:|
| `corDB` | **152 448** | **40 073** | **801 460** | **125 187** | 17 239 | **344 780** |
| `corDB` + history in-process | 150 056 | 40 257 | 805 140 | 123 307 | 17 013 | 340 260 |
| `corDB` + history in PostgreSQL | 147 654 | 39 806 | 796 120 | 11 099 | 1 055 | 21 100 |
| `mongoc` | 60 527 | 23 185 | 463 700 | 19 961 | 1 994 | 39 880 |
| `mongoc` + history in PostgreSQL | 59 754 | 22 947 | 458 940 | 8 251 | 753 | 15 060 |

Three things fall out of that table.

**Temporal history in-process is free.** `--troe corDB` against `--troe none`:
40 257 against 40 073 on queries, 123 307 against 125 187 on PATCH. Within the
noise, on every shape. History in PostgreSQL costs `corDB` **91% of its PATCH
rate and 94% of its batch rate** — not because PostgreSQL is slow, but because
`corDB`'s writes are otherwise nearly free, so the database becomes all of the
cost. On `mongoc`, where writes already cost something, TRoE takes a further
59%.

**Queries do not care.** Every configuration reads at the same speed with
history on or off, which is what you would hope: nothing on the read path
touches the history database.

**Scaling to eight cores is 6.1×**, not 8: 6 588 req/s on one core against
40 073 on eight. The missing 24% is the store's lock and the memory system,
and it is measured rather than extrapolated.

> ⚠️ The `limit=1` column may be partly **load-generator bound**. All three
> `corDB` rows land at 147–152k, and at that rate `wrk` on eight physical cores
> is doing ~19 000 requests/s per core of its own. Treat those as a floor.

> ⚠️ The `corDB` rows above are corDB **in RAM** (no `--dbDir`). What
> persistence costs is the next section. It costs no libraries — everything it
> needs is in libc.


## 2026-10-04 - corDB measured on the wrong build

From corDB's move to its own repository (2026-10-03 12:40) a local `make pgo` ended with `make di` on
every library it had built with the profile. corDB is a plugin, not an archive linked into the PGO
broker, so the **debug** corDB.so (no `-O`, traces compiled in) stayed installed beside the
profile-guided broker; `make install_pgo` did not install corDB at all. The Docker image and the
nightly (`PGO_RESTORE_DEBUG=0`) were not affected. `make install_pgo` now installs corDB's PGO release
plugins.

"corDB on disk" in [the performance page](../performance.md) was measured again with it (32 threads,
nothing pinned). Before → after, `--dbDir` against in RAM: PATCH c50 −24 → −27 %, merge −14 → −18 %,
DELETE −6 → −7 %, batch update −12 → −17 %, batch delete −11 → −10 %, create c50 −28 → −38 %, create c1
−11 → −13 %, batch create −72 → −76 %; recovery of 100 000 entities 0.21 → 0.19 s. The in-RAM baseline
got faster (PATCH 132 → 141k, create 110 → 124k, batch create 48 → 68k req/s); the log's cost did not,
so it weighs more.

One of the three runs was lost: its broker was killed (SIGKILL) during the 200-connection query, with
no OOM kill, no systemd-oomd entry and nothing in the broker that sends one; the same run again was
clean. Noted, not explained.

## 2026-09-30 and later - measured, and dropped or found on the way

### Tried, measured, and dropped

Not every idea that should make a broker faster does. Measured on the same
machine, release builds, and left out:

- **corDB persistence: where a create's 25 % goes** (2026-10-03). With `--dbDir` and snapshots off, one
  tenant's creates at 50 connections ran ~25 % below no `--dbDir`. Three suspects measured and cleared:
  *page faults* of the growing log buffer - 0.74 against 0.76 minor faults a request, the same; *PGO
  treating the log as cold code* (pgoTrain runs no `--dbDir`) - a plain `-O2` corDB loses the same
  25 %; *the append under the write lock* - built to return at once, 94-98k against 97k req/s, noise.
  What it is: ~3 µs of CPU a request for the record's encode (39 against 36 µs, the HTTP workers
  CPU-bound) and ~10 % more futex waits a request (2.77 against 2.51, `strace -c`). Moving the encode
  before the write lock (create, replace, batch create and update) took batch create from 19 088 to
  30 692 req/s; single creates did not move - the lock was not their limit.

- **Link-time optimisation** (`-flto` across the libraries, 2026-09-30): noise.
  About three quarters of a small request's cycles are spent in the kernel - its
  system calls and thread switches - and LTO can only work on the quarter that is
  ours. It did find a real bug on the way: a `corAlloc()` result used unchecked
  in the JSON parser (fixed). Profile-guided optimisation, measured after it, is
  not noise - see "Profile-guided" in `doc/performance.md`.
- **Compiling the traces out of release builds** (2026-09-30): about +1 % on
  writes, nothing measurable on queries. The cost of a disabled trace had already
  gone - a trace level is checked before any of its arguments are evaluated - so
  removing them was a decision about what a release ships (no trace code, and a
  crash report instead), not a speed-up.
- **Every library of a release broker as release** (2026-10-02): `make release`
  builds only corRest, corJsonld and corNgsild as release (`libs-release`); the
  libraries under them - corBase, corAlloc, corJson, corTree, corHttp and the
  rest - come in as whatever was built last, the debug build with its traces
  compiled in. All of them release: 0.2-0.8 % fewer instructions and cycles a
  request (`perf stat`: retrieve, PATCH, a 20-entity query). Not worth a number;
  worth fixing, because a release broker should be one. It needs a change in
  each of those libraries first - they keep ONE archive, and a `make di` after a
  release build leaves the release one in place (objects older than it) - one
  archive per flavour, as corRest, corJsonld and corNgsild have.
- **Multiplexing cor:// on threads** (2026-10-02): 5-11 % *less* cor://
  throughput, because every design put a thread hand-off on each request's path.
  It is deferred to the coroutines, where it costs nothing - the measurements are
  in `doc/history/cor-protocol.md`, "5.3 Multiplexing - on the coroutines".


## 2026-09-26/27 - a create regression, and how it was found


On 2026-09-26/27 the nightly performance run went red: creates had fallen 35 % with
`mongoc`. A merge of 09-25 had put a full retrieve of the entity before
**every** `POST /entities` - needed only when a bridge Channel sends the entity
on, done always. The gate only tripped on the second bad night (a single slow
run is noise to it), which is also how close a regression comes to being absorbed
into the median. It was bisected with the images every merge publishes - a broker
per merge, measured in quarters - and fixed by doing the retrieve only when a
Channel is there (coraine#171): `mongoc` creates back to ~9 400/s with 50
clients, confirmed by the next nightly.


## 2026-09-15 to 09-30 - writes: no locking, a quadratic batch create, deletes that walked the store

Half of what a context broker does is writes, and until 2026-09-15 this page
had no write number on it at all. That was also the half that was broken:
`corDB` had no locking whatsoever, and twenty concurrent PATCHes killed the
broker every time. A read-only benchmark could never have noticed.

It was not always. Until the commit that added the create benchmark, batch
create walked the entire entity list for every incoming entity — with the id
index sitting right there, maintained by the bottom of the same loop — and was
**6× slower per entity than creating them one at a time**. A batch create is
the one operation that grows the store it is scanning, so it got worse as it
ran. Nothing measured it, so nothing caught it.

Deletes had the same history. Until 2026-09-30 there was no delete scenario, and
`corDB` found an entity through its id index and then walked the store from the
first entity to find the one *before* it, to unlink it - under the write lock.
Deletes slowed down as the store grew, and a batch of twenty against 40 000
entities took up to 0.9 s at p99. The index now maps each id to the entity's
predecessor, so an unlink is O(1): single deletes 4.2× faster, batch deletes 60×.

## Measurement notes

- **The error guard in perfRun.sh** exists because a create scenario once reported 166 036 creates/s -
  faster than a PATCH, impossible - which turned out to be the speed of answering 409 to duplicate ids.
- **The `mongoc` RAM figure** fell from 202 to 68 MiB when the fixture moved from single POSTs to
  batches of 200: the measurement changed, not the broker.
- **`corHttp` against libmicrohttpd on one core** used to favour `corHttp`; by 2026-09 it was the other
  way round (5 901 against 6 588) - the `--connectionPoolSize` question in `doc/performance.md`.
