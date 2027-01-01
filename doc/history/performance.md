# Performance - history

What was tried for speed and dropped, regressions and how they were found, and the before-and-after
of the changes behind today's numbers. The numbers as they are now are in
[Performance and footprint](../performance.md). Newest first.

## 2027-01-01 - Ten subscribers a PATCH: one sender thread full, the other not

A `PATCH` that notifies ten, nine of them subscriptions on the type and so shared by all entities. corDB, libmicrohttpd, the broker on
four CPUs, `wrk` with 50 connections, a fresh broker a run, the versions in a rotated order; release images (PGO), 6 s a run.

| | sender threads | `PATCH`/s | runs | against 0.12.0 |
|---|---:|---:|---:|---:|
| 0.12.0 | 4 | 23 686 ± 730 | 6 | |
| 0.12.2 | 4 | 21 566 ± 710 | 6 | -8.1 % ± 5.9 |
| main, `31880c8a` | 2 | 16 316 ± 430 | 6 | -30.7 % ± 3.4 |
| the same, `--notifyThreads 4` | 4 | 21 014 ± 670 | 6 | -10.5 % ± 5.4 |

The default had gone from one sender thread per CPU to one per two CPUs, measured with subscriptions on single entities only. Here one
of the two threads was always full and the other busy 61-79 % of the time: a subscription's notifications went out on the thread its
address hashed to, another split at every start - the runs of one version differed by up to 25 % for that reason.

| `PATCH`/s, four runs each | 2 threads | 4 threads |
|---|---:|---:|
| main | 16 997 | 20 679 (18 768 - 23 475) |
| a new subscription to the thread with the fewest, for as long as it has notifications waiting | 15 187, main 15 236 in the same sitting | 21 332, main 22 141 |
| and one with more waiting moves to a thread that has two fewer | 18 998 (18 952 - 19 059) | 22 853 (22 524 - 23 118) |

The first attempt gained nothing: a subscription notified faster than it is sent always has notifications waiting, so it never left the
thread it was given in the first moments - six of the nine on one, whose queue held 20 000. The second is +11.8 % with two threads
and +10.5 % with four. With one and with ten subscriptions an entity and with batch updates it is between -2.5 % and +2.9 %, two runs each.
The default stays: four threads send 19-21 % less than two with one subscription an entity.

## 2026-12-31 - 0.12.0 against 0.12.1

The image of 0.12.0 against 0.12.1 (`067074b7` and the libraries of its pre-release campaign), both from the release's Dockerfile.
`perfRun.sh`, libmicrohttpd, the broker on four cores (CPUs 0-3), `wrk` on 8-15, CPU idle states deep, nothing else running,
0.12.0 - 0.12.1 - 0.12.1 - 0.12.0. Each figure is the mean of the two runs, requests/s; p99 in ms, 0.12.0 / 0.12.1. corDB with
`--dbDir` on the SSD (19:14-20:24), MongoDB 9.0 on the same machine (20:24-21:30).

| Four cores | corDB: 0.12.0 | 0.12.1 | | p99 | mongoc: 0.12.0 | 0.12.1 | | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 290 936 | 290 502 | -0.1 % | 0.21 / 0.20 | 27 162 | 29 438 | +8.4 % | 3.21 / 3.08 |
| query, 20 entities | 80 416 | 79 677 | -0.9 % | 0.97 / 0.85 | 25 406 | 24 826 | -2.3 % | 3.21 / 3.28 |
| query, 100 entities | 19 656 | 19 614 | -0.2 % | 3.52 / 3.71 | 7 032 | 6 900 | -1.9 % | 13.08 / 13.45 |
| query, 20 entities, 200 connections | 79 036 | 78 604 | -0.5 % | 2.97 / 3.30 | 24 882 | 24 778 | -0.4 % | 9.50 / 9.50 |
| retrieve | 324 986 | 322 164 | -0.9 % | 0.19 / 0.18 | 63 630 | 64 416 | +1.2 % | 1.78 / 1.81 |
| PATCH, 50 connections | 200 384 | 195 508 | -2.4 % | 0.38 / 0.39 | 16 171 | 16 294 | +0.8 % | 8.99 / 9.22 |
| PATCH, 1 connection | 39 604 | 39 186 | -1.1 % | 0.03 / 0.03 | 1 095 | 1 071 | -2.2 % | 1.78 / 1.82 |
| create | 155 755 | 197 014 | +26.5 % | 1.00 / 1.14 | 17 744 | 17 682 | -0.3 % | 17.27 / 13.90 |
| create, 1 connection | 31 222 | 33 745 | +8.1 % | 0.06 / 0.05 | 1 258 | 1 260 | +0.2 % | 1.62 / 1.59 |
| merge | 207 598 | 208 365 | +0.4 % | 0.44 / 0.40 | 17 288 | 17 189 | -0.6 % | 9.59 / 10.67 |
| delete | 249 248 | 257 452 | +3.3 % | 0.27 / 0.26 | 17 808 | 18 615 | +4.5 % | 4.17 / 4.01 |
| batch update (20) | 31 152 | 30 286 | -2.8 % | 3.58 / 3.69 | 1 819 | 1 840 | +1.2 % | 60.47 / 55.25 |
| batch create (20) | 25 788 | 25 764 | -0.1 % | 4.95 / 5.00 | 6 682 | 6 593 | -1.3 % | 27.48 / 27.80 |
| batch delete (20) | 81 324 | 85 615 | +5.3 % | 1.05 / 1.02 | 2 550 | 2 578 | +1.1 % | 68.50 / 65.32 |
| PATCH, 1 subscriber | 106 430 | 106 057 | -0.4 % | 2.00 / 1.98 | 13 960 | 14 034 | +0.5 % | 14.60 / 9.64 |
| PATCH, ~210 subscriptions | 97 464 | 94 542 | -3.0 % | 1.89 / 2.03 | 13 698 | 13 664 | -0.3 % | 9.39 / 9.84 |
| PATCH, 10 subscribers (10 notifications a PATCH) | 11 432 | 10 622 | -7.1 % | 8.16 / 9.90 | 8 018 | 7 408 | -7.6 % | 14.48 / 15.48 |
| query on a rare type, offset 500 | 62 402 | 62 302 | -0.2 % | 1.17 / 0.95 | 4 133 | 3 922 | -5.1 % | 17.79 / 18.18 |
| 300 000 entities: query, offset 1000 | 45 182 | 45 124 | -0.1 % | 1.61 / 1.52 | 1 670 | 1 659 | -0.7 % | 41.09 / 40.65 |
| 300 000 entities: retrieve | 287 686 | 286 158 | -0.5 % | 0.21 / 0.22 | 62 770 | 62 056 | -1.1 % | 1.80 / 1.81 |
| 300 000 entities: PATCH | 122 343 | 121 832 | -0.4 % | 0.83 / 0.71 | 16 702 | 16 820 | +0.7 % | 10.22 / 10.59 |
| 300 000 entities: create | 140 798 | 185 710 | +31.9 % | 1.17 / 1.35 | 17 590 | 17 532 | -0.3 % | 9.12 / 10.11 |

The PATCHes and the batch update measured again on their own (21:31-21:56), four runs of each version a database, alternating,
requests/s:

| Four runs each | corDB: 0.12.0 | 0.12.1 | | mongoc: 0.12.0 | 0.12.1 | |
|---|---:|---:|---:|---:|---:|---:|
| PATCH, 50 connections | 202 661 | 198 487 | -2.1 % | 16 370 | 16 128 | -1.5 % |
| PATCH, 1 subscriber | 96 614 | 95 619 | -1.0 % | 13 337 | 13 320 | -0.1 % |
| PATCH, ~210 subscriptions | 90 929 | 89 122 | -2.0 % | 13 308 | 13 206 | -0.8 % |
| PATCH, 10 subscribers | 10 652 | 10 006 | -6.1 % | 7 988 | 8 039 | +0.6 % |
| batch update (20) | 30 624 | 30 033 | -1.9 % | 1 779 | 1 778 | -0.0 % |

- **Creates on corDB are faster**: +26 - +32 % with 50 connections, +8 % with one.
- **PATCH on corDB is not slower**: the -2 % in both tables is the order of the runs. The first one, on a rested machine, is
  the fastest, and it was always 0.12.0. 24 runs, alternating (2027-01-01, a new broker each, 100 entities): 196 647 against 195 226
  requests/s, -0.7 % with a standard error of 0.7; user-space instructions a request 54 417 against 54 588, +0.3 %.
- **Batch update (20) on corDB is 1.3 % slower**: 16 runs the same way, 31 222 against 30 805 requests/s, and 1.4 % more
  instructions, 840 an entity. Most of it is two corrections in corDB: a batch refuses a geometry that is not valid, as the other
  writes do (270 instructions an entity), and an id given twice is found with a hash table (160; made for large batches).
- **PATCH with 10 subscribers on corDB is not settled**: the six runs of 0.12.0 gave 9 577 - 11 636 requests/s, those of 0.12.1
  8 596 - 11 542, and a run of 0.12.0 the same afternoon 8 076. On `mongoc` the -7.6 % of the first table is one run (6 863); the eight runs after it are within 7 854 - 8 123.
- **`mongoc`, beyond the spread between its runs**: the query of 1 entity +8.4 %, delete +4.5 %, the query of 20 entities -2.3 %.
- **`mongoc`, the query at offset 500, -5.1 %**: the two runs of 0.12.0 are 12 % apart (3 876 and 4 390). Not measured again.

## 2026-12-27 - 0.11.1 against main, before 0.12.0

The image of 0.11.1 against an image of `main` (`f6f271e1`, the evening of 2026-12-27) - corDB's snapshots a piece at a time
came after it: [Writers during a snapshot](../performance.md#writers-during-a-snapshot). `perfRun.sh`, libmicrohttpd, the
broker on four cores (CPUs 0-3), `wrk` on 8-15, CPU idle states deep, nothing else running, 0.11.1 - main - main -
0.11.1. Each figure is the mean of the two runs, requests/s; p99 in ms, 0.11.1 / main. corDB with `--dbDir` on the SSD
(2026-12-28 00:44-01:50), MongoDB 9.0 on the same machine (23:37-00:43).

| Four cores | corDB: 0.11.1 | main | | p99 | mongoc: 0.11.1 | main | | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 288 512 | 289 574 | +0.4 % | 0.20 / 0.21 | 28 452 | 28 612 | +0.6 % | 3.12 / 3.12 |
| query, 20 entities | 78 516 | 78 285 | -0.3 % | 0.95 / 0.86 | 25 228 | 25 208 | -0.1 % | 3.27 / 3.24 |
| query, 100 entities | 19 390 | 19 526 | +0.7 % | 3.01 / 3.74 | 7 063 | 7 090 | +0.4 % | 13.96 / 12.95 |
| query, 20 entities, 200 connections | 77 850 | 78 232 | +0.5 % | 3.04 / 3.15 | 24 958 | 24 648 | -1.2 % | 9.48 / 9.60 |
| retrieve | 322 826 | 322 217 | -0.2 % | 0.21 / 0.18 | 64 009 | 64 738 | +1.1 % | 1.79 / 1.77 |
| PATCH, 50 connections | 195 090 | 196 478 | +0.7 % | 0.40 / 0.42 | 16 368 | 16 435 | +0.4 % | 14.10 / 7.98 |
| create | 146 082 | 145 270 | -0.6 % | 3.08 / 3.07 | 17 528 | 17 408 | -0.7 % | 11.83 / 18.54 |
| merge | 202 327 | 202 468 | +0.1 % | 0.42 / 0.42 | 17 116 | 16 990 | -0.7 % | 8.96 / 9.31 |
| delete | 251 416 | 255 882 | +1.8 % | 0.27 / 0.26 | 17 906 | 18 565 | +3.7 % | 4.66 / 4.15 |
| batch update (20) | 30 644 | 30 724 | +0.3 % | 3.67 / 3.69 | 1 824 | 1 808 | -0.9 % | 59.98 / 56.62 |
| batch create (20) | 20 299 | 20 044 | -1.3 % | 8.59 / 6.28 | 6 726 | 6 652 | -1.1 % | 31.98 / 39.74 |
| batch delete (20) | 76 851 | 78 400 | +2.0 % | 1.13 / 1.03 | 2 552 | 2 590 | +1.5 % | 69.95 / 65.04 |
| PATCH, 1 subscriber | 99 518 | 106 570 | +7.1 % | 1.97 / 2.04 | 14 136 | 14 058 | -0.6 % | 8.12 / 9.47 |
| PATCH, ~210 subscriptions | 91 466 | 96 320 | +5.3 % | 1.97 / 1.90 | 13 630 | 13 792 | +1.2 % | 9.13 / 8.94 |
| PATCH, 10 subscribers (10 notifications a PATCH) | 9 453 | 11 010 | +16.5 % | 8.45 / 7.20 | 8 142 | 8 123 | -0.2 % | 12.93 / 13.40 |
| query on a rare type, offset 500 | 62 022 | 62 162 | +0.2 % | 1.11 / 1.08 | 4 397 | 4 024 | -8.5 % | 17.31 / 17.97 |
| 300 000 entities: retrieve | 287 312 | 289 049 | +0.6 % | 0.22 / 0.22 | 63 274 | 62 609 | -1.1 % | 1.78 / 1.81 |
| 300 000 entities: PATCH | 120 077 | 120 343 | +0.2 % | 1.91 / 1.93 | 16 571 | 16 630 | +0.4 % | 10.81 / 10.11 |
| 300 000 entities: create | 128 690 | 128 322 | -0.3 % | 3.29 / 5.01 | 17 484 | 17 379 | -0.6 % | 8.73 / 9.45 |

- **No slower on corDB**: its other requests above are within -1.3 - +2.0 %. **`mongoc` within -1.2 - +3.7 %**, but for the query
  at offset 500, below.
- **The PATCHes that notify are faster on corDB**: +5 - +17 %. With `--dbDir` on tmpfs (2026-12-27 22:32-23:36) the
  same three gave +5.5 - +9.3 %.
- **`mongoc`, the query at offset 500, -8.5 %, is one run**: 3 740 in one run of `main`, 4 309 in the other, 4 370 and
  4 424 with 0.11.1. Not measured again.
- **The p99 of the creates into 300 000 entities**, 3.3 against 5.0 ms here, was measured on its own, ten brokers of each version: 5.0
  against 5.3 ms, p = 0.87 - no difference.

## 2026-12-27 - corDB's lower rates: the load generator's place

`corDB`'s single-entity requests measured 12 - 20 % lower on 2026-12-26 23:21 (the entry below) than on 2026-12-17 and
2026-12-24. **Neither coraine nor the machine got slower: `wrk` was on other CPUs.** The runs of 2026-12-17 and 2026-12-24 gave
`PERF_RESERVED_CORES=7` to `mongoc` only, so for `corDB` `wrk` had CPUs 1-15, seven of them on the broker's die. The runs from
2026-12-26 on gave it to `corDB` too: `wrk` on 8-15, all on the other die. `mongoc`'s placement never changed, and its rates did
not either.

The same runs with `wrk` back on CPUs 1-15 (coraine `6a803a44` with the perf scripts of `8edecaf9`, PGO, `perfRun.sh corDB`, the
broker on CPU 0, 5 s x 3, `--dbDir` on tmpfs, 16:09-16:52), requests/s:

| One core, `corDB` | libmicrohttpd, 2026-12-17 | `wrk` on 8-15 | `wrk` on 1-15 | vs 12-17 | `corHttp`, 2026-12-17 | `wrk` on 8-15 | `wrk` on 1-15 | vs 12-17 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 100 055 | 82 391 | 101 134 | +1.1 % | 93 530 | 81 897 | 102 227 | +9.3 % |
| query, 20 entities | 23 589 | 22 842 | 24 363 | +3.3 % | 23 238 | 22 896 | 24 040 | +3.5 % |
| query, 100 entities | 5 554 | 5 539 | 5 739 | +3.3 % | 5 676 | 5 470 | 5 652 | -0.4 % |
| query, 20 entities, 200 connections | 23 485 | 22 868 | 24 208 | +3.1 % | 23 367 | 22 829 | 23 763 | +1.7 % |
| retrieve | 113 829 | 91 580 | 116 234 | +2.1 % | 106 607 | 90 096 | 115 842 | +8.7 % |
| PATCH, 50 connections | 106 455 | 86 528 | 111 911 | +5.1 % | 97 465 | 83 659 | 104 796 | +7.5 % |
| create | 65 454 | 57 685 | 67 224 | +2.7 % | 63 495 | 53 371 | 66 317 | +4.4 % |
| merge | 94 815 | 78 941 | 95 351 | +0.6 % | 86 227 | 76 304 | 92 888 | +7.7 % |
| delete | 129 955 | 103 443 | 132 168 | +1.7 % | 115 407 | 100 123 | 124 476 | +7.9 % |
| batch update (20) | 11 295 | 9 858 | 10 800 | -4.4 % | 12 996 | 12 711 | 12 990 | -0.0 % |
| batch create (20) | 7 076 | 6 899 | 6 981 | -1.3 % | 8 126 | 7 991 | 8 356 | +2.8 % |
| batch delete (20) | 24 818 | 23 303 | 25 236 | +1.7 % | 33 430 | 34 307 | 35 545 | +6.3 % |
| PATCH, 1 subscriber | 35 766 | 31 034 | 36 586 | +2.3 % | 35 787 | 37 409 | 45 662 | +27.6 % |
| PATCH, ~210 subscriptions | 32 430 | 27 908 | 32 608 | +0.5 % | 32 445 | 34 303 | 39 218 | +20.9 % |
| PATCH, 10 subscribers | 5 807 | 5 070 | 5 948 | +2.4 % | 5 818 | 6 682 | 7 645 | +31.4 % |

`corHttp`'s notifying `PATCH`es are faster than on 2026-12-17 for another reason: its sender is on the HTTP loop since 2026-12-25.

The placement alone, the release build on libmicrohttpd, the broker on CPU 0, `wrk -t8 -c50`, two runs each:

| `wrk` on CPUs | requests/s |
|---|---:|
| 8-15 | 94 131 / 100 180 |
| 1-15 | 126 486 / 131 198 |
| 8-15, 1, 2 | 126 949 / 128 965 |
| 1-7 | 128 951 / 129 761 |

`perfRun.sh` now writes both placements into its result (`broker_cpus`, `load_cpus`).

**Before that was found**, the same runs after a reboot, `wrk` on 8-15 in both columns:

| One core, `corDB` | libmicrohttpd, before | after the reboot | | `corHttp`, before | after the reboot | |
|---|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 82 381 | 82 391 | +0.0 % | 82 774 | 81 897 | -1.1 % |
| query, 20 entities | 23 149 | 22 842 | -1.3 % | 23 215 | 22 896 | -1.4 % |
| query, 100 entities | 5 610 | 5 539 | -1.3 % | 5 667 | 5 470 | -3.5 % |
| retrieve | 92 005 | 91 580 | -0.5 % | 91 394 | 90 096 | -1.4 % |
| PATCH, 50 connections | 85 472 | 86 528 | +1.2 % | 83 268 | 83 659 | +0.5 % |
| create | 57 826 | 57 685 | -0.2 % | 57 860 | 53 371 | -7.8 % |
| merge | 77 448 | 78 941 | +1.9 % | 76 236 | 76 304 | +0.1 % |
| delete | 104 543 | 103 443 | -1.1 % | 98 914 | 100 123 | +1.2 % |
| batch update (20) | 9 901 | 9 858 | -0.4 % | 12 970 | 12 711 | -2.0 % |
| batch create (20) | 6 704 | 6 899 | +2.9 % | 8 199 | 7 991 | -2.5 % |
| batch delete (20) | 23 129 | 23 303 | +0.8 % | 34 696 | 34 307 | -1.1 % |
| PATCH, 1 subscriber | 31 518 | 31 034 | -1.5 % | 37 392 | 37 409 | +0.0 % |
| PATCH, ~210 subscriptions | 28 571 | 27 908 | -2.3 % | 33 694 | 34 303 | +1.8 % |
| PATCH, 10 subscribers | 5 150 | 5 070 | -1.6 % | 6 474 | 6 682 | +3.2 % |

"Before" is the entry below (coraine `f19f6a26`). The reboot brought nothing back: within -3.5 - +3.2 %, but for `corHttp`'s create, -7.8 %. Shorter runs, a retrieve of one
entity, the `corHttp` PGO build on CPU 0, `corDB` on tmpfs, `wrk -c48` for 3 or 5 s a run, two or three runs a start, the
variants interleaved:

| Tried | requests/s | |
|---|---:|---|
| glibc 2.43-2ubuntu2.8, the one before 2026-12-25 / 2.43-2ubuntu2.9 | ~100 400 / ~100 800 | not it |
| started from the terminal / as a systemd unit of its own | ~100 900 / ~100 900 | not it |
| the broker on CPU 0 / on CPU 2 | ~100 900 / ~98 200 | not it |
| power profile balanced / performance | ~100 100 / ~100 300 | not it |
| two cores copying memory meanwhile | ~78 000 | the link between the dies was not asleep |
| powered off for a minute (the battery in) | ~100 800 | not it |
| external monitor and USB hub unplugged | ~100 600 | not it |
| a container on the host network / with a loopback of its own, no firewall rules | ~99 400 / ~107 300 | 7 - 8 %, there on any host with such rules; not shown to have changed |
| `wrk` on the other die (CPUs 8-15) / on the broker's own (CPUs 1-7) | ~100 500 / ~132 800 | the largest cost found |

The last row's profile (`perf stat`, `perf record`, the broker alone, 5 s each), per request:

| | `wrk` on the other die | on the broker's die |
|---|---:|---:|
| user instructions | 36 100 | 35 400 |
| user cycles | 13 000 | 12 800 |
| kernel instructions | 21 500 | 21 000 |
| kernel cycles | **40 900** | **27 300** |

The same instructions; the other die's 13 600 extra cycles are the kernel waiting for memory the other die wrote last: socket
buffers (`skb_release_data` 227 against 39 ns), the socket's and the wait queue's locks, wake-ups. A cache line's round trip
between two cores: 51 ns within a die, 370 - 400 ns between the two. A fixed cost a request, then: large on a cheap request, lost in
a large one - the pattern of the loss.

**`wrk` on another machine.** A Dell XPS 13 9370 (i7-8550U, Ubuntu 24.04) with an RTL8153 USB 3 gigabit adapter, cabled straight to
this machine's RTL8168h. coraine `6a803a44`, `make i` (release; `corNgsild` and `corJsonld`
most likely still the profile-guided objects of the PGO build before it: corNgsild#211, corJsonld#38), libmicrohttpd, `corDB` on tmpfs, one entity of five
attributes; "local" is `wrk` on CPUs 8-15 to the same address. `wrk -t8`, 3 s a run (4 s with the broker on CPU 0), every run
listed; the CPU is the broker process's own (user + system):

| Request | `wrk` | broker on CPU 0, which has the network card's interrupts: requests/s | broker on CPU 2: requests/s | CPU 2: µs a request | CPU 2: p99 ms |
|---|---|---:|---:|---:|---:|
| retrieve | cable, 48 connections | 74 217 / 76 394 | 76 244 / 75 190 | 9.0 / 8.6 | 0.95 / 0.77 |
| retrieve | cable, 128 | | 75 886 / 76 464 | 8.8 / 8.1 | 3.60 / 2.87 |
| retrieve | local, 48 | 91 624 / 91 142 | 88 329 | 11.3 | 0.58 |
| one attribute | cable, 48 | 97 387 / 98 002 | 125 612 / 95 713 | 7.3 / 7.2 | 0.81 / 1.62 |
| one attribute | cable, 128 | | 127 078 / 123 763 | 6.9 / 7.0 | 3.91 / 1.94 |
| one attribute | local, 48 | 101 930 / 100 934 | 98 957 | 10.1 | 0.53 |
| `PATCH` | cable, 48 | 79 147 / 80 135 | 86 891 / 87 132 | 9.2 / 9.2 | 1.96 / 1.88 |
| `PATCH` | cable, 128 | | 111 713 / 113 476 | 8.9 / 8.7 | 8.85 / 10.12 |
| `PATCH` | local, 48 | 84 509 / 85 039 | 84 091 | 11.9 | 0.63 |

Over the cable the reads are the laptop's limit: one of its CPUs is 99 % busy, 82 - 99 % of it receiving packets for the one USB
adapter, with the broker at 62 - 92 % of its core. `PATCH`, whose answers are small, fills the broker's core at 128 connections: a
third more than with `wrk` beside the broker, for 41 % of CPU 0 on the network card. Its p99 at 128 connections, 9 - 10 ms, is that
of a full core with more connections than the local run's 48.

The whole of `perfRun.sh corDB` both ways (`PERF_LOAD_SSH`; the same release build, the broker on CPU 2, 3 s x 3, 50 connections;
local `wrk` on CPUs 8-15, 0 and 1), requests/s:

| | local | over the cable |
|---|---:|---:|
| query, 1 entity | 95 898 | 70 841 |
| query, 20 entities | 21 901 | 10 290 |
| query, 100 entities | 5 319 | 2 107 |
| retrieve | 109 707 | 75 139 |
| PATCH, 50 connections | 104 642 | 85 791 |
| create | 64 272 | 71 251 |
| merge | 90 234 | 88 334 |
| delete | 123 064 | 78 965 |
| batch update (20) | 9 636 | 10 373 |
| PATCH, 1 subscriber | 34 969 | 37 816 |
| PATCH, 10 subscribers | 5 882 | 6 022 |

A query of 20 entities fills the gigabit cable; the reads and the delete stop at the laptop. The writes are where the two compare.

## 2026-12-27 - Every scenario measured again: the load generator on the other die

Every `perfRun.sh` scenario on the four builds of [Every scenario](../performance.md#every-scenario-2026-12-17), and
`mongoc` with `--dbCoroutines` (coraine `f19f6a26`, `feat/mongoc-coroutines` on `main` `54a20613`, 0.11.1+dev),
one core, the median of three 5 s runs, requests/s; the last four columns against 2026-12-17:

| One core | libmicrohttpd, `corDB` | `corHttp`, `corDB` | libmicrohttpd, `mongoc` | `corHttp`, `mongoc` | `corHttp`, `mongoc --dbCoroutines` | libmicrohttpd, `corDB`: vs 12-17 | `corHttp`, `corDB`: vs 12-17 | libmicrohttpd, `mongoc`: vs 12-17 | `corHttp`, `mongoc`: vs 12-17 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 82 381 | 82 774 | 22 239 | 18 541 | 32 733 | -17.7 % | -11.5 % | +3.7 % | +0.6 % |
| query, 20 entities | 23 149 | 23 215 | 9 412 | 8 205 | 11 171 | -1.9 % | -0.1 % | +3.2 % | -3.6 % |
| query, 100 entities | 5 610 | 5 667 | 2 042 | 2 032 | 2 986 | +1.0 % | -0.2 % | -0.6 % | -1.4 % |
| query, 20 entities, 200 connections | 23 158 | 23 214 | 9 338 | 7 624 | 10 758 | -1.4 % | -0.7 % | +0.2 % | -3.0 % |
| retrieve | 92 005 | 91 394 | 25 614 | 20 780 | 40 616 | -19.2 % | -14.3 % | +1.5 % | -0.3 % |
| PATCH, 50 connections | 85 472 | 83 268 | 14 186 | 13 143 | 19 418 | -19.7 % | -14.6 % | -3.5 % | +0.8 % |
| create | 57 826 | 57 860 | 24 702 | 19 690 | 35 958 | -11.7 % | -8.9 % | +1.7 % | +0.8 % |
| merge | 77 448 | 76 236 | 17 034 | 15 557 | 26 322 | -18.3 % | -11.6 % | -0.1 % | +1.1 % |
| delete | 104 543 | 98 914 | 20 403 | 17 312 | 30 579 | -19.6 % | -14.3 % | -2.9 % | +0.2 % |
| batch update (20) | 9 901 | 12 970 | 5 776 | 5 833 | 6 567 | -12.3 % | -0.2 % | +0.5 % | +0.7 % |
| batch create (20) | 6 704 | 8 199 | 7 070 | 6 961 | 8 177 | -5.3 % | +0.9 % | +1.4 % | +2.4 % |
| batch delete (20) | 23 129 | 34 696 | 8 617 | 8 590 | 8 587 | -6.8 % | +3.8 % | -0.2 % | +0.6 % |
| PATCH, 1 subscriber | 31 518 | 37 392 | 9 875 | 9 199 | 12 161 | -11.9 % | +4.5 % | +1.4 % | -1.4 % |
| PATCH, ~210 subscriptions | 28 571 | 33 694 | 9 094 | 8 753 | 12 108 | -11.9 % | +3.8 % | -4.2 % | -1.7 % |
| PATCH, 10 subscribers (10 notifications a PATCH) | 5 150 | 6 474 | 3 044 | 2 980 | 4 523 | -11.3 % | +11.3 % | -0.8 % | +2.7 % |

- **`mongoc` is within -4.2 - +3.7 % of 2026-12-17** on both servers; its table, with `--dbCoroutines`, went into
  [mongoc coroutines](../performance.md#mongoc-coroutines).
- **`corDB`'s single-entity requests are 12 - 20 % lower, for `wrk`'s place** (CPUs 8-15 here, 1-15 on 2026-12-17:
  [the entry above](#2026-12-27---cordbs-lower-rates-the-load-generators-place)) (libmicrohttpd's retrieve 113 829 -> 92 005, PATCH
  106 455 -> 85 472; the built-in server's -9 - 15 %); the queries of 20 and 100 entities and the batches within
  -2 - +4 % on the built-in server, libmicrohttpd's batches and notifying PATCHes -5 - -12 %. The built-in server's notifying PATCHes
  +4 - +11 %: the sender on the HTTP loop (2026-12-25).
- **The code of 2026-12-24 measures the same**: coraine `fde4a1ea` - the build whose `perfRun.sh` gave 111 349
  retrieves and 102 812 PATCHes a second on 2026-12-24 ([Six sections measured again](#2026-12-24---six-sections-measured-again))
  - built again with the libraries as they were on 2026-12-24 20:00 (corAlloc and corDB at today's `main`, as that
  run had them), libmicrohttpd, PGO, measured the same night with the same `perfRun.sh` (2026-12-27 02:02-02:17):

| One core, libmicrohttpd, `corDB`, 2026-12-27 | coraine `fde4a1ea` and the libraries of 2026-12-24 | `feat/mongoc-coroutines` `f19f6a26` | |
|---|---:|---:|---:|
| query, 1 entity | 83 656 | 82 381 | -1.5 % |
| query, 20 entities | 22 849 | 23 149 | +1.3 % |
| query, 100 entities | 5 597 | 5 610 | +0.2 % |
| query, 20 entities, 200 connections | 22 864 | 23 158 | +1.3 % |
| retrieve | 91 924 | 92 005 | +0.1 % |
| PATCH, 50 connections | 87 294 | 85 472 | -2.1 % |
| create | 56 037 | 57 826 | +3.2 % |
| merge | 77 427 | 77 448 | +0.0 % |
| delete | 104 208 | 104 543 | +0.3 % |
| batch update (20) | 9 752 | 9 901 | +1.5 % |
| batch create (20) | 6 545 | 6 704 | +2.4 % |
| batch delete (20) | 23 105 | 23 129 | +0.1 % |
| PATCH, 1 subscriber | 31 345 | 31 518 | +0.6 % |
| PATCH, ~210 subscriptions | 28 090 | 28 571 | +1.7 % |
| PATCH, 10 subscribers (10 notifications a PATCH) | 5 058 | 5 150 | +1.8 % |

  Within -2.1 - +3.2 % on every scenario: `wrk` on CPUs 8-15 in both.
- **Shorter A/Bs that same night** (the broker on CPU 0, `corDB` in a fresh `--dbDir`, 100 entities, `wrk -t8 -c50`
  on CPUs 8-15, retrieve and `patchAttr.lua`, the median of three 5 s runs): `corDB.so` of corDB `main` against corDB
  before #76 (the response byte budget, release builds under one broker), A B B A: retrieve 99 374 / 99 151 /
  99 220 / 98 737, PATCH 88 540 / 88 994 / 89 480 / 87 955. PGO builds of libmicrohttpd: `main` `54a20613` 100 056 /
  98 850 retrieves, 89 261 / 88 469 PATCHes; this branch 98 728 / 88 931; `fde4a1ea` with today's libraries
  99 612 / 98 441 and 89 073 / 89 009; `fde4a1ea` with 2026-12-24's libraries 99 113 / 98 615 and 88 553 / 89 024.
- **Nothing had changed in the machine.** The same kernel (7.0.0-48) as on 2026-12-17 and 2026-12-24 (one boot
  since 2026-12-20, the 2026-12-24 runs on it too); glibc 2.43-2ubuntu2.9 on 2026-12-25 (three CVE fixes, none on a
  request's path); clocksource `tsc`; CPU 0 at 5.2 - 5.3 GHz under the load, the broker on it 100 % of the time;
  nothing else on CPUs 0 and 16 (its sibling); the test `mongod`'s 20 GiB released by a restart - no change.
  A PATCH on `corDB` (`perf stat`, the broker alone): 48 700 user instructions in 19 600 cycles and 20 100 kernel
  instructions in 38 700 cycles - the kernel's IPC 0.52; on 2026-10-13 45 000 user and 18 700 kernel
  instructions ran 108 000 PATCHes a second. The kernel's share of the broker's cycles 65 %, netfilter 5.6 % of it
  (the loopback through `nft` and conntrack), system-call entry with the SRSO mitigation 5.9 %. A `mongoc` request is
  ~40 µs of the broker's CPU on one core: the same fixed cost added would be -5 %, within its runs' spread.
- **`perfRun.sh` fixed**: `PERF_DB_DIR` gave a `mongoc` run `--dbDir`, an option `mongoc` does not have, and the broker
  exited at start. Now it is `corDB`'s only (and `mongoc`'s with `PERF_TROE=corDB`).

| | |
|---|---|
| Source | coraine `f19f6a26` with corBase `feat/co-mutex-lock`, corHttp and corRest `perf/coroutine-keeps-registration`, the other libraries' `main`; the A/B above `fde4a1ea` |
| Builds | `make pgo PGO_RESTORE_DEBUG=0` + `make install_pgo`, once with libmicrohttpd and once with `COR_HTTP_SERVER=builtin`, each trained by `pgoTrain.sh` |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, platform profile balanced, on AC, idle states **deep**; no browser running |
| Load | `perfRun.sh`, `PERF_BROKER_CORES=1` (the broker on CPU 0), `PERF_RESERVED_CORES=7`, 5 s x 3 per scenario, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` (those scenarios not reported); `--httpLoops 1` on `corHttp` |
| Store | `corDB` with `--dbDir` on tmpfs (`/tmp`, emptied before every run - 2026-12-17's was on the NVMe disk; 2026-12-24's on tmpfs, as here); `mongoc` against MongoDB 9.0.8 (`mongo:9.0`, standalone) in a container on the host network, `--cpuset-cpus 1-7`; the load generator on CPUs 8-15 |
| Runs | 2026-12-26 23:21-23:36 libmicrohttpd `corDB`, 23:50-00:05 `corHttp` `corDB`; 2026-12-27 00:05-00:37 `corHttp` `mongoc` (without, then with `--dbCoroutines`), 00:51-01:07 libmicrohttpd `mongoc`; each run waited for the load average to drop below 1.5 |

## 2026-12-26 - An entity cache in the broker: estimated with ramDB

Before it was built ([`--entityCache`](../performance.md#the-entity-cache---entitycache)): what a read served from RAM gains over one
from MongoDB, with `ramDB` standing in for a cache hit - the same broker path, the entity in RAM. Attribute GET, a
random one of 10 000 entities, 50 connections, the placement of [mongoc coroutines](../performance.md#mongoc-coroutines), libmicrohttpd:

| | 1 core: req/s | p99 | 4 cores: req/s | p99 |
|---|---:|---:|---:|---:|
| `mongoc` | ~26 000 | 4.3 - 4.5 ms | ~75 000 | 1.5 ms |
| `ramDB` (a cache hit) | ~95 000 | 0.54 - 0.57 ms | ~341 000 | 0.18 ms |
| hit / `mongoc` | x3.7 | | x4.5 | |

`corDB` serves the same as `ramDB` (within noise): it already is that cache, for the whole store. A rendered cache -
the response and its headers kept, sent as they are - would gain about x1.2 more: a `ramDB` GET costs 10.8 µs of
CPU, 7 of them in the kernel (one `recvfrom`, one `sendmsg` - libmicrohttpd already sends headers and body in one
call), and rendering is about half of the rest. Keeping a cache coherent costs a write little (dropping an entry,
under 1 % of a `mongoc` PATCH; updating it in place 1 - 5 %); not measured: a hit rate under 100 %, and the memory.

## 2026-12-26 - mongoc as coroutines: the prototype and the two steps after it

Attribute GET on `mongoc`, 4 cores, the placement of [mongoc coroutines](../performance.md#mongoc-coroutines):

| | GET req/s | p99 | system calls a GET (strace) |
|---|---:|---:|---:|
| libmicrohttpd, 32 workers (the default) | ~76 400 | 1.5 ms | ~16, 5 of them `futex` |
| prototype: the stream of its own, requests as coroutines | ~118 300 | 0.44 ms | `futex` 0.014; `epoll_ctl` 3.8 (`ADD` 1, `DEL` 1, `MOD` 1.8) |
| + the connection kept in the loop's epoll while its coroutine runs (corHttp `corHttpSuspendHere`: no `DEL`, no `ADD`); the stream waits for the reply before its first read | not measured | | 8.2 (`epoll_ctl` 2, `readv` 2, `read` 2, `writev` 1, `sendto` 1) |
| + the reply read in one `readv` (a read-ahead buffer of the stream's); the connection re-armed only when an event came meanwhile | ~134 500 | 0.42 ms | 6.2 (`epoll_ctl` 1, `readv` 1, `read` 2, `writev` 1, `sendto` 1) |

The prototype's PATCH: ~23 000 req/s; now ~23 900.

## 2026-12-25 - The notification sender on the HTTP loop

Three one-core A/Bs (`PERF_BROKER_CORES=1`, PGO, built-in server, corDB, `--notifyThreads 1` against the default,
A, B, B, A) on the way to the numbers in [performance](../performance.md#the-notification-sender-on-the-http-loop-one-core):

1. **The first** (12:31-13:45): the PATCH notifying one subscriber +23.9 %, p99 −45.8 %. But with 10 subscribers
   (`patch_10subs_c50`) the broker answered nothing: it spun in `corCoLoopExpire`, which re-read the clock each round and resumed waits
   armed during the round, so it never returned to its `epoll_wait` (fixed in corBase#27). The sender, full, also
   polled for room every millisecond (replaced by parking the coroutine and waking it). Then the memory grew without
   bound: 2.7 GB in 5 s, the writes answered while their notifications piled up. The fix is the connection hold
   (corHttp#22, `corHttpHold`): a write whose notifications find no room is not followed by that connection's next
   request until they are handed over.
2. **The second** (14:24-15:37, corRest#87): the writes that notify +16.9 % to +22.0 %. But the PATCH with 10
   subscribers had a p99 of 130 ms and 558 ms on the loop against 8.8 ms with the thread. A place freed in the full sender went to
   whichever write asked next, often one just read, ahead of the coroutine woken for it, which then parked again at the
   end of the list. On a debug build: p99 527 ms, 6 553 PATCH/s, peak RSS 100 MB.
3. **The third** (16:21-17:34, corRest#88: the freed place goes to the first write waiting): p99 7.0 ms against
   8.8 ms with the thread, +30.4 % requests/s. On the debug build: p99 7.3 ms, 8 073 PATCH/s, peak RSS 44 MB.

## 2026-12-25 - The response byte budget: counted on the copy

With the budget on (`--maxResponseSize`, on by default), corDB walked each entity of a page with `corJsonFastRenderSize`
before copying it, under the read lock. Since corDB#76 (with corAlloc#12) the copy is made first and its size taken
from the request's allocator (`CorAlloc.bytesUsed` before and after); the entity that would pass the budget is left
out as before. [The current figures](../performance.md#what-the-response-byte-budget-costs): every query within its
spread. Before, the same build without corDB#76, 2026-12-25 09:38-10:34 (and the night before, its `--dbDir` watched
by the indexer):

**corDB**, requests/s; A-A and B-B are the run-to-run spread of the same flag:

| scenario | A1 | B1 | A2 | B2 | A-A | B-B | B vs A | 12-24 night: B vs A | p99 A1 / B1 / A2 / B2 (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| query `limit=1`, c50 | 193 943 | 177 332 | 193 882 | 178 133 | 0.0 % | 0.5 % | -8.3 % | -7.2 % | 0.33 / 0.33 / 0.28 / 0.33 |
| query `limit=20`, c50 | 48 259 | 42 320 | 46 806 | 38 038 | 3.1 % | 10.7 % | -15.5 % | -10.7 % | 1.23 / 1.46 / 1.17 / 2.11 |
| query `limit=20`, c200 | 45 914 | 42 173 | 45 399 | 40 072 | 1.1 % | 5.1 % | -9.9 % | -9.6 % | 4.87 / 5.32 / 4.83 / 5.55 |
| query `limit=100`, c50 | 11 099 | 10 007 | 11 116 | 9 442 | 0.2 % | 5.8 % | -12.5 % | -10.7 % | 4.50 / 5.26 / 5.26 / 7.84 |
| query `type=R1&limit=20` (1 % of 1 000), c50 | 77 684 | 70 844 | 77 962 | 71 070 | 0.4 % | 0.3 % | -8.8 % | -10.2 % | 0.70 / 0.74 / 0.81 / 0.74 |
| `GET /entities/{id}`, c50 | 221 662 | 219 027 | 219 880 | 214 379 | 0.8 % | 2.1 % | -1.8 % | -1.7 % | 0.29 / 0.27 / 0.27 / 0.28 |
| `PATCH .../attrs`, c50 | 198 760 | 194 788 | 196 216 | 190 213 | 1.3 % | 2.4 % | -2.5 % | -1.0 % | 0.37 / 0.35 / 0.37 / 0.42 |
| merge, c50 | 174 844 | 171 801 | 172 813 | 172 515 | 1.2 % | 0.4 % | -1.0 % | +2.2 % | 0.54 / 0.94 / 0.53 / 0.49 |
| batch update (20), c50 | 20 504 | 20 081 | 20 279 | 20 389 | 1.1 % | 1.5 % | -0.8 % | -1.4 % | 4.55 / 4.89 / 4.72 / 4.61 |
| create, c50 | 116 957 | 112 736 | 112 197 | 114 547 | 4.2 % | 1.6 % | -0.8 % | -0.1 % | 3.36 / 2.88 / 2.99 / 2.98 |
| batch create (20), c50 | 12 368 | 12 256 | 12 426 | 12 090 | 0.5 % | 1.4 % | -1.8 % | -0.3 % | 9.66 / 10.40 / 8.49 / 9.13 |
| `DELETE`, c50 | 232 135 | 218 987 | 221 206 | 197 540 | 4.8 % | 10.3 % | -8.1 % | -0.8 % | 0.26 / 0.29 / 0.27 / 0.29 |
| batch delete (20), c50 | 45 392 | 47 907 | 45 664 | 49 745 | 0.6 % | 3.8 % | +7.2 % | -1.3 % | 5.13 / 1.77 / 1.79 / 1.63 |
| `PATCH`, 1 subscriber, c50 | 67 798 | 65 904 | 65 195 | 66 952 | 3.9 % | 1.6 % | -0.1 % | -0.1 % | 3.67 / 3.79 / 3.65 / 3.65 |
| `PATCH`, ~210 subscriptions, c50 | 60 227 | 59 070 | 59 973 | 60 716 | 0.4 % | 2.7 % | -0.3 % | +1.6 % | 3.55 / 3.56 / 3.65 / 3.68 |

- **corDB, the queries: B against A −8 % to −16 %**, in both sittings (−7 % to −11 % the night before), against an
  A-A spread of 0-3 %: `limit=1` −8.3 %, `limit=20` −15.5 % (c200 −9.9 %), `limit=100` −12.5 %. With the budget each
  entity of a page is walked once more under the read lock (`corJsonFastRenderSize`) before it is copied; a one-entity
  query takes ~0.9 µs more of the broker's CPU (2/177 332 s against 2/193 943 s).
- **The writes and a retrieve do not use the budget**: within their spread but `DELETE` (−8.1 % here, −0.8 % the night
  before) and batch delete (+7.2 %, −1.3 %).
- **mongoc: queries and retrieve within −1.6 % to +5.9 %**, one pair, no spread of its own: the BSON length is
  known without a walk.

On 2026-10-08 the budget cost nothing measurable on corDB (each query within its spread, the per-request
instructions alike), when the same scenarios ran at less than half the rate: `limit=20` 22 351 against 48 259 on 2026-12-25
([below](#2026-12-24---six-sections-measured-again)).

## 2026-12-24 - NGSIv2 reads on corDB `type` measured again: a disturbed run, not the code

The NGSIv2 comparison of 2026-12-17 gave coraine-corDB `type` (`GET /v2/entities?type=Room`, a page of 20) 102 474
requests a second over HTTP - 13 % under the run of 2026-12-13, with nothing in between that touches a query's page.
One case, `v2Compare.sh` with `PERF_PORT=4160`, the image of 2026-12-13 (`coraine:perf-v2`, A) against the image of
the 12-17 run (`coraine:perf-v2-1217`, B), A B B A A B, five 10 s points each, the median (2026-12-24 17:50-17:56):

| run | 1 A | 2 B | 3 B | 4 A | 5 A | 6 B |
|---|---:|---:|---:|---:|---:|---:|
| req/s | 113 382 | 117 248 | 117 767 | 117 975 | 115 520 | 117 271 |

The two images run at the same rate, 113 000-118 000 a second; one point of run 1 at 96 908 shows how far a single
point falls. Every read case measured again the same day, the 12-17 image, every target up: `type` 115 818, the rest
within a few per cent of 12-17 - [the current tables](../performance.md#reads). The tables they replaced:

| | Orion req/s | p50 | p99 | coraine-mongo req/s | p50 | p99 | coraine-corDB req/s | p50 | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `byId` | 2 889 | 5 512 µs | 5 999 µs | 48 166 | 315 µs | 723 µs | 356 875 | 38 µs | 99 µs |
| `byIdKv` | 2 857 | 5 572 µs | 6 089 µs | 47 870 | 316 µs | 723 µs | 383 764 | 37 µs | 90 µs |
| `attr` | 2 831 | 5 623 µs | 6 154 µs | 48 481 | 313 µs | 705 µs | 391 455 | 39 µs | 82 µs |
| `type` | 1 680 | 9 438 µs | 10.7 ms | 21 394 | 711 µs | 1 558 µs | 102 474 | 173 µs | 241 µs |
| `q` | 769 | 20.7 ms | 22.0 ms | 5 326 | 2 961 µs | 5 656 µs | 26 446 | 552 µs | 1 161 µs |

coraine against Orion: its requests a second as a multiple of Orion's, and Orion's p50 and p99 divided by coraine's
(how many times shorter coraine's latency is):

| | coraine-mongo req/s × | p50 ÷ | p99 ÷ | coraine-corDB req/s × | p50 ÷ | p99 ÷ |
|---|---:|---:|---:|---:|---:|---:|
| `byId` | 16.7 | 17.5 | 8.3 | 124 | 145 | 60.6 |
| `byIdKv` | 16.8 | 17.6 | 8.4 | 134 | 151 | 67.7 |
| `attr` | 17.1 | 18.0 | 8.7 | 138 | 144 | 75.0 |
| `type` | 12.7 | 13.3 | 6.9 | 61.0 | 54.6 | 44.4 |
| `q` | 6.9 | 7.0 | 3.9 | 34.4 | 37.6 | 18.9 |

coraine over cor:// and over HTTP, the same requests in the same run:

| | coraine-mongo HTTP req/s | p50 | p99 | cor:// req/s | p50 | p99 | coraine-corDB HTTP req/s | p50 | p99 | cor:// req/s | p50 | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `byId` | 48 166 | 315 µs | 723 µs | 62 591 | 250 µs | 470 µs | 356 875 | 38 µs | 99 µs | 409 507 | 36 µs | 81 µs |
| `byIdKv` | 47 870 | 316 µs | 723 µs | 62 687 | 249 µs | 469 µs | 383 764 | 37 µs | 90 µs | 430 301 | 34 µs | 76 µs |
| `attr` | 48 481 | 313 µs | 705 µs | 64 443 | 244 µs | 451 µs | 391 455 | 39 µs | 82 µs | 459 060 | 31 µs | 73 µs |
| `type` | 21 394 | 711 µs | 1 558 µs | 23 848 | 654 µs | 1 287 µs | 102 474 | 173 µs | 241 µs | 123 912 | 121 µs | 244 µs |
| `q` | 5 326 | 2 961 µs | 5 656 µs | 5 482 | 2 807 µs | 5 589 µs | 26 446 | 552 µs | 1 161 µs | 28 425 | 523 µs | 1 089 µs |

- **Orion answers one request at a time** (below, [Why Orion is slower](../performance.md#why-orion-is-slower)): 16 connections give
  it ~2 860 reads a second by id and a p50 of 5.5-5.6 ms - each request waits for the 15 ahead of it. coraine-mongo
  reads 17 times as many, with a p50 of 0.31-0.32 ms and a p99 8-9 times shorter; coraine-corDB 124-138 times as
  many, with a p50 of 37-39 µs and a p99 of 82-99 µs.
- **`q` is MongoDB's work on both**: every Room of the type is read to find the 10 that match (1 000 keys and
  documents examined, on Orion and on coraine-mongo alike). coraine-mongo is 7 times Orion; corDB 34 times.
- **cor://** on MongoDB: 1.30-1.33 times HTTP by id, its p99 a third shorter; a page 1.11 times, `q` 1.03 (MongoDB's
  share of the work larger). On corDB 1.07-1.21 times, the p99 the same or shorter.

## 2026-12-24 - Six sections measured again

`--noInline` on both HTTP servers, corDB on disk, the response byte budget, the HTTP server's connection memory, and
authorization, on coraine `fde4a1ea` (0.11.0+dev), `make pgo` + `make install_pgo`, the night of 2026-12-24 (the
budget's corDB runs again on the morning of 2026-12-25) - [the current figures](../performance.md). The tables they
replaced follow.

- **`--noInline` costs less than it did**: on 2026-10-01 the hand-off kept 45-58 % of a one-entity request's rate on
  libmicrohttpd and 33-50 % on the built-in server; now 58-90 % and 82-90 %. Inline, the one-entity reads are 28-35 %
  faster than then and the writes -1 % to +11 %; handed off, a retrieve 76 505 a second against 43 568 on
  libmicrohttpd, 87 831 against 34 064 on the built-in server.
- **corDB on disk costs the writes nothing measurable** with `--dbSync interval` (−3 % to +9 %), against −5 % to −66 %
  on 2026-10-05; batch create's p99 6.3 ms on disk against 23.6 ms then.
- **The connection memory**: one run each now, within ±5 %; on 2026-10-13 12 kB was +0.8 % to +6.9 % on the
  small requests.
- **The response byte budget cost corDB's queries 8-16 %** (until corDB#76, [above](#2026-12-25---the-response-byte-budget-counted-on-the-copy)) (2026-12-25, A B A B, its A-A spread 0-3 %); on
  2026-10-08 it was within the noise, at less than half today's query rate.
- **Authorization**: the costs in µs per request are where they were (+0.5-1.4 µs a one-entity request per request,
  +1.0-1.7 µs on the entity, 0.3-0.45 µs a further entity), on a broker that serves a 20-entity page 70 % faster than
  on 2026-12-06 - the percentages of a page grew with it (`query_c50` at `n20` −13.1 % -> −18.4 %).

### The response byte budget, before (2026-10-08)

Measured 2026-10-08 with one release binary,
only the flag differing: **A** `--maxResponseSize 0` (no budget), **B** `--maxResponseSize 32` (32 MiB:
the budget of a pod of about 600 MiB), interleaved A, B, A, B.

| | |
|---|---|
| Build | `make i` in coraine `f8b27598` (`feat/response-byte-budget`) with corNgsild `8b0f6b5` and corDB `1c48987` (`feat/query-byte-budget`), corRest `f5164d4`; every library release (`-O2`, no `COR_T_ON` marker in the broker or its plugins), no PGO, libmicrohttpd |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states deep |
| Load | `test/perf/perfRun.sh`, `PERF_BROKER_CORES=2` (broker on CPUs 0-1, wrk on 2-15), `PERF_DURATION=4s`, `PERF_REPEATS=3`, the flag through `PERF_BROKER_ARGS`; the delete scenarios' wrk ceiling cut from 60 s to 3 s as in "The request arena's sizes" |
| corDB | `--dbDir` on the local NVMe disk (ext4), `--dbSync interval` - the durable configuration |
| mongoc | MongoDB 8.2.12 in a container (`mongo:8.2`) through a port mapping (`-p 27017:27017`), not pinned; one pair A, B |
| Counters | after each corDB run, a broker of its own with the same flag: `perf stat -e instructions,cycles -p` per request, wrk c50, 4 s per scenario |

**corDB**, requests/s; A-A and B-B are the run-to-run spread of the same flag:

| scenario | A1 | B1 | A2 | B2 | A-A | B-B | B vs A | p99 A1 / B1 / A2 / B2 (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| query `limit=1`, c50 | 148 831 | 149 434 | 153 935 | 152 897 | 3.4 % | 2.3 % | -0.1 % | 0.38 / 0.41 / 0.40 / 0.67 |
| query `limit=20`, c50 | 22 351 | 21 874 | 22 056 | 22 582 | 1.3 % | 3.2 % | +0.1 % | 2.31 / 2.55 / 2.44 / 2.24 |
| query `limit=20`, c200 | 22 068 | 21 925 | 22 199 | 22 308 | 0.6 % | 1.7 % | -0.1 % | 9.86 / 9.60 / 9.42 / 9.89 |
| query `limit=100`, c50 | 4 993 | 4 954 | 4 622 | 5 039 | 7.7 % | 1.7 % | +3.9 % | 11.22 / 11.55 / 13.80 / 10.46 |
| `GET /entities/{id}`, c50 | 165 729 | 166 874 | 167 418 | 169 679 | 1.0 % | 1.7 % | +1.0 % | 0.36 / 0.35 / 0.40 / 0.32 |
| `PATCH .../attrs`, c50 | 173 487 | 170 906 | 179 849 | 177 305 | 3.6 % | 3.7 % | -1.5 % | 0.69 / 0.46 / 0.54 / 0.68 |
| merge, c50 | 114 692 | 131 341 | 129 762 | 127 479 | 12.3 % | 3.0 % | +5.9 % | 3.98 / 0.76 / 1.00 / 0.54 |
| batch update (20), c50 | 15 693 | 15 606 | 15 569 | 15 828 | 0.8 % | 1.4 % | +0.6 % | 5.38 / 5.25 / 6.75 / 5.29 |
| create, c50 | 87 277 | 88 265 | 89 794 | 89 538 | 2.8 % | 1.4 % | +0.4 % | 4.21 / 4.73 / 4.54 / 3.82 |
| batch create (20), c50 | 9 790 | 9 842 | 10 066 | 10 190 | 2.8 % | 3.5 % | +0.9 % | 13.69 / 12.16 / 13.32 / 12.68 |
| `DELETE`, c50 | 201 881 | 204 728 | 203 394 | 206 958 | 0.7 % | 1.1 % | +1.6 % | 0.34 / 0.30 / 0.32 / 0.28 |
| batch delete (20), c50 | 37 142 | 38 551 | 37 762 | 37 506 | 1.7 % | 2.7 % | +1.5 % | 3.29 / 3.21 / 1.87 / 2.00 |
| `PATCH`, 1 subscriber, c50 | 40 973 | 41 088 | 41 184 | 41 047 | 0.5 % | 0.1 % | -0.0 % | 1.56 / 1.58 / 1.52 / 1.56 |
| `PATCH`, ~210 subscriptions, c50 | 38 448 | 37 677 | 38 582 | 38 494 | 0.3 % | 2.1 % | -1.1 % | 1.85 / 1.64 / 1.70 / 1.71 |

Per request (whole process):

| per request | A1 | B1 | A2 | B2 |
|---|---:|---:|---:|---:|
| query `limit=20`, instructions | 1 481 287 | 1 482 443 | 1 481 469 | 1 481 100 |
| query `limit=20`, cycles | 444 631 | 446 082 | 449 220 | 445 329 |
| query `limit=100`, instructions | 7 198 444 | 7 363 566 | 7 586 171 | 7 585 977 |
| query `limit=100`, cycles | 2 055 124 | 2 242 233 | 2 518 834 | 2 502 515 |
| retrieve, instructions | 107 650 | 107 633 | 107 762 | 107 450 |
| retrieve, cycles | 57 759 | 58 290 | 58 129 | 57 638 |
| `PATCH`, instructions | 80 983 | 81 005 | 81 019 | 80 860 |
| `PATCH`, cycles | 54 355 | 55 311 | 56 651 | 55 396 |

**mongoc**, requests/s, one run each:

| scenario | A | B | B vs A | p99 A / B (ms) |
|---|---:|---:|---:|---:|
| query `limit=1`, c50 | 30 375 | 29 566 | -2.7 % | 3.56 / 3.71 |
| query `limit=20`, c50 | 11 440 | 11 574 | +1.2 % | 7.46 / 6.72 |
| query `limit=20`, c200 | 11 643 | 11 289 | -3.0 % | 20.19 / 20.97 |
| query `limit=100`, c50 | 3 212 | 3 231 | +0.6 % | 28.46 / 28.50 |
| `GET /entities/{id}`, c50 | 36 969 | 36 356 | -1.7 % | 3.31 / 3.24 |
| `PATCH .../attrs`, c50 | 18 505 | 18 261 | -1.3 % | 5.04 / 3.90 |
| merge, c50 | 22 858 | 23 282 | +1.9 % | 4.66 / 3.43 |
| batch update (20), c50 | 1 675 | 1 555 | -7.2 % | 33.69 / 36.71 |
| create, c50 | 32 709 | 33 838 | +3.5 % | 4.39 / 3.64 |
| batch create (20), c50 | 7 657 | 7 185 | -6.2 % | 25.63 / 23.79 |
| `DELETE`, c50 | 26 122 | 26 323 | +0.8 % | 4.86 / 5.04 |
| batch delete (20), c50 | 3 327 | 3 387 | +1.8 % | 23.47 / 23.78 |
| `PATCH`, 1 subscriber, c50 | 11 723 | 12 076 | +3.0 % | 7.99 / 8.75 |
| `PATCH`, ~210 subscriptions, c50 | 11 264 | 11 745 | +4.3 % | 7.88 / 7.51 |

- **corDB, the queries: B against A −0.1 % (`limit=1`), +0.1 % (`limit=20`), −0.1 % (`limit=20`, c200),
  +3.9 % (`limit=100`)** - each inside its own A-A or B-B spread (up to 7.7 %, `limit=100`). Retrieve +1.0 %.
- **The per-request counters do not separate A from B**: query `limit=20` 1.481-1.482 M instructions in
  all four runs; query `limit=100` 7.20 M (A1), 7.36 M (B1), 7.59 M (A2), 7.59 M (B2) - the second A
  and the second B identical, the spread between runs of one flag larger than between the flags.
- **The writes do not use the budget** and move within their spread.
- **mongoc: queries and retrieve within −3.0 % to +1.2 %**, one pair, no spread of its own; the largest
  moves are writes (batch update −7.2 %, batch create −6.2 %), which do not use the budget.

**Conclusion:** the budget's cost is not measurable - within the run-to-run noise on corDB and on
mongoc, for every query page size. It stays on by default.

### `--noInline`, before (2026-10-01)

| One core, libmicrohttpd + `corDB` | `--noInline` | **inline (default)** | |
|---|---:|---:|---:|
| retrieve | 43 568 | **83 785** | x1.92 |
| query, 1 entity | 39 564 | **74 915** | x1.89 |
| query, 20 entities | 7 904 | **9 822** | x1.24 |
| PATCH an attribute | 48 562 | **96 965** | x2.00 |
| create | 36 490 | **62 500** | x1.71 |
| merge | 42 445 | **76 783** | x1.81 |
| delete | 52 546 | **117 398** | x2.23 |

*(2026-10-01.)* On four cores a retrieve: 123 281 a second handed off, 271 497 inline.
`ngsild_requests_inline_total` / `ngsild_requests_worker_total` show the split.

The built-in server also finishes a request's **post-response phase** on its loop: inline when the
request left nothing that can wait (every read, a write no subscription matches), as a coroutine
when it did (a notification to send). With `--noInline` both go to a worker:

| One core, `corHttp` + `corDB` | `--noInline` | **default** | |
|---|---:|---:|---:|
| retrieve | 34 064 | **79 343** | x2.33 |
| query, 1 entity | 32 622 | **72 608** | x2.23 |
| PATCH an attribute | 35 962 | **95 924** | x2.67 |
| create | 29 903 | **59 901** | x2.00 |
| merge | 33 707 | **78 732** | x2.34 |
| delete | 35 948 | **108 607** | x3.02 |

*(`--httpLoops 1`, 2026-10-01.)*

### corDB on disk, before (2026-10-05)

| scenario | in RAM | `--dbDir` | change | `--dbSync request` | change |
|---|---:|---:|---:|---:|---:|
| query, `limit=20`, c50 | 129 809 | 131 029 | +1 % | 135 354 | +4 % |
| `GET /entities/{id}`, c50 | 612 808 | 617 642 | +1 % | 645 924 | +5 % |
| `PATCH`, c50 | 136 257 | 108 000 | −21 % | 23 478 | −83 % |
| merge, c50 | 85 419 | 72 456 | −15 % | 23 903 | −72 % |
| `DELETE`, c50 | 169 207 | 160 588 | −5 % | 20 707 | −88 % |
| batch update (20), c50 | 36 220 | 29 264 | −19 % | 16 920 | −53 % |
| batch delete (20), c50 | 55 676 | 50 342 | −10 % | 12 928 | −77 % |
| create, c50 | 121 491 | 81 895 | −33 % | 22 387 | −82 % |
| batch create (20), c50 | 64 733 | 22 019 | −66 % | 8 716 | −87 % |

- **Reads cost nothing.** A query or a retrieve never touches the log.
- **A write that changes the store costs 5-21 %** - the encoding of its record and its copy into the
  mapped log. A write that updates attributes logs those attributes, not the entity (corDB's design,
  § 3): the more attributes an entity has beside the one a PATCH touches, the more that saves.
- **Creates cost more because the store grows**, and a growing store needs snapshots: batch create
  loses 66 % of its throughput, its p99 23.6 ms against 2.06 ms in RAM - a snapshot takes the write lock
  for a few milliseconds at a time.
- **`--dbSync request` is the disk's speed**: a write answers when its record is synced, and fifty
  connections share each sync (group commit) for ~21 000-24 000.

### The connection memory's perfRun, before (2026-10-13)

perfRun, the same build and libmicrohttpd 1.0.10, `--httpConnectionMemory 32` and `12` (2026-10-13 02:05-02:33,
12 kB last; the last column against libmicrohttpd 1.0.2 with 32 kB - today's):

| requests/s | 32 kB | 12 kB | 12 kB, 1.0.10 vs 32 kB, 1.0.2 |
|---|---:|---:|---:|
| `query_c50` | 11 447 | 11 496 (+0.4 %) | +2.2 % |
| `query_c200` | 11 470 | 11 411 (-0.5 %) | +1.6 % |
| `query_l1_c50` | 76 885 | 79 129 (+2.9 %) | +6.7 % |
| `query_l100_c50` | 2 528 | 2 528 (+0.0 %) | +0.6 % |
| `retrieve_c50` | 88 548 | 90 267 (+1.9 %) | +7.6 % |
| `patch_c50` | 110 459 | 111 395 (+0.8 %) | +2.4 % |
| `batch20_c50` | 10 961 | 11 208 (+2.3 %) | +0.0 % |
| `create_c50` | 65 854 | 67 181 (+2.0 %) | +1.9 % |
| `batch20create_c50` | 7 796 | 7 915 (+1.5 %) | -2.2 % |
| `merge_c50` | 77 961 | 83 334 (+6.9 %) | +1.8 % |
| `delete_c50` | 125 860 | 129 448 (+2.9 %) | +4.1 % |
| `batch20delete_c50` | 24 893 | 25 106 (+0.9 %) | +0.8 % |
| `patch_subs_c50` | 21 942 | 22 598 (+3.0 %) | +2.6 % |
| `patch_manysubs_c50` | 21 005 | 20 822 (-0.9 %) | +0.4 % |
| `rare_l20_c50` | 8 000 | 8 092 (+1.1 %) | -0.1 % |
| `rare_l100_c50` | 1 759 | 1 756 (-0.2 %) | -1.0 % |
| `rare_l20_o500_c50` | 566 | 426 (-24.7 %) | -26.2 % |
| `big_r1_l20_c50` | 8 091 | 8 034 (-0.7 %) | -1.4 % |
| `big_r1_l20_o1000_c50` | 146 | 114 (-21.9 %) | -24.5 % |
| `big_r01_l20_c50` | 2 423 | 2 237 (-7.7 %) | -8.2 % |
| `big_r01_l20_o200_c50` | 51 | 43 (-15.7 %) | -17.3 % |

- **The small requests gain**: retrieve +1.9 % (+7.6 % with the version), `limit=1` query +2.9 % (+6.7 %),
  PATCH +0.8 % (+2.4 %), notifying PATCH +3.0 % (+2.6 %).
- **The deep pages** (`rare_l20_o500` -24.7 %, `big_r1_l20_o1000` -21.9 %, `big_r01_l20_o200` -15.7 %) are not the
  pool: alternating 32 and 12 kB on the same 100 000-entity store (2026-10-13 02:40, three rounds each),
  `type=Rare&limit=20&offset=500` runs at 439 / 440 / 473 and 442 / 462 / 452 requests/s, and `limit=20` at
  7 919 / 7 882 / 7 540 and 7 894 / 7 878 / 8 036. Each of those requests walks the store for 2-20 ms; they are
  perfRun's last scenarios, and the last configuration of a run, where they read low here and in
  [What authorization costs](../performance.md#what-authorization-costs)' first run.

### Security off and on, before (2026-12-06 02:44-05:23, coraine 0.9.1 `main` `46c2a0ad`, PGO)

**requests/s** - the median of the three no-auth runs, its spread, and each configuration against it:

| requests/s | none (median of 3) | the 3 none runs | `token` | `p1` | `p10` | `p20` | `n2` | `n10` | `n20` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `query_c50` | 13 783 | -0.3 .. +1.9 % | 13 602 (-1.3 %) | 13 621 (-1.2 %) | 13 415 (-2.7 %) | 13 366 (-3.0 %) | 12 429 (-9.8 %) | 12 185 (-11.6 %) | 11 975 (-13.1 %) |
| `query_c200` | 13 798 | -0.5 .. +2.9 % | 13 617 (-1.3 %) | 13 527 (-2.0 %) | 13 124 (-4.9 %) | 13 450 (-2.5 %) | 12 454 (-9.7 %) | 12 171 (-11.8 %) | 11 897 (-13.8 %) |
| `query_l1_c50` | 81 328 | -0.3 .. +2.0 % | 79 553 (-2.2 %) | 77 104 (-5.2 %) | 75 037 (-7.7 %) | 76 131 (-6.4 %) | 73 071 (-10.2 %) | 72 954 (-10.3 %) | 71 628 (-11.9 %) |
| `query_l100_c50` | 3 060 | -0.2 .. +1.8 % | 3 040 (-0.7 %) | 3 044 (-0.5 %) | 3 038 (-0.7 %) | 3 047 (-0.4 %) | 2 803 (-8.4 %) | 2 741 (-10.4 %) | 2 677 (-12.5 %) |
| `retrieve_c50` | 95 068 | -0.6 .. +1.5 % | 92 134 (-3.1 %) | 85 677 (-9.9 %) | 84 979 (-10.6 %) | 84 297 (-11.3 %) | 82 618 (-13.1 %) | 82 423 (-13.3 %) | 81 970 (-13.8 %) |
| `patch_c50` | 109 653 | -1.4 .. +0.2 % | 104 941 (-4.3 %) | 101 376 (-7.5 %) | 98 425 (-10.2 %) | 98 740 (-10.0 %) | 94 400 (-13.9 %) | 93 691 (-14.6 %) | 92 423 (-15.7 %) |
| `batch20_c50` | 12 038 | -0.8 .. +0.8 % | 11 781 (-2.1 %) | 11 604 (-3.6 %) | 11 379 (-5.5 %) | 11 311 (-6.0 %) | 10 490 (-12.9 %) | 10 428 (-13.4 %) | 10 141 (-15.8 %) |
| `create_c50` | 72 306 | -0.8 .. +2.3 % | 70 418 (-2.6 %) | 68 357 (-5.5 %) | 64 730 (-10.5 %) | 64 869 (-10.3 %) | 64 462 (-10.8 %) | 64 462 (-10.8 %) | 65 632 (-9.2 %) |
| `batch20create_c50` | 9 176 | -0.6 .. +0.5 % | 9 070 (-1.2 %) | 8 863 (-3.4 %) | 8 179 (-10.9 %) | 8 176 (-10.9 %) | 8 334 (-9.2 %) | 8 285 (-9.7 %) | 8 210 (-10.5 %) |
| `merge_c50` | 80 316 | -0.4 .. +0.6 % | 79 666 (-0.8 %) | 76 341 (-4.9 %) | 73 649 (-8.3 %) | 73 068 (-9.0 %) | 71 830 (-10.6 %) | 70 669 (-12.0 %) | 72 218 (-10.1 %) |
| `delete_c50` | 122 343 | -0.6 .. +1.1 % | 114 965 (-6.0 %) | 113 399 (-7.3 %) | 109 813 (-10.2 %) | 112 703 (-7.9 %) | 108 385 (-11.4 %) | 109 842 (-10.2 %) | 104 805 (-14.3 %) |
| `batch20delete_c50` | 24 673 | -4.0 .. +1.0 % | 24 577 (-0.4 %) | 24 314 (-1.5 %) | 23 518 (-4.7 %) | 23 379 (-5.2 %) | 21 029 (-14.8 %) | 20 793 (-15.7 %) | 20 382 (-17.4 %) |
| `patch_subs_c50` | 22 099 | -0.4 .. +1.2 % | 22 175 (+0.3 %) | 21 551 (-2.5 %) | 21 213 (-4.0 %) | 21 585 (-2.3 %) | 20 712 (-6.3 %) | 20 776 (-6.0 %) | 20 671 (-6.5 %) |
| `patch_manysubs_c50` | 20 930 | -10.6 .. +0.6 % | 20 837 (-0.4 %) | 20 395 (-2.6 %) | 20 049 (-4.2 %) | 20 457 (-2.3 %) | 19 590 (-6.4 %) | 19 434 (-7.1 %) | 19 516 (-6.8 %) |
| `patch_10subs_c50` | 2 971 | -0.3 .. +0.5 % | 2 960 (-0.4 %) | 2 938 (-1.1 %) | 2 954 (-0.6 %) | 2 951 (-0.7 %) | 2 905 (-2.2 %) | 2 880 (-3.1 %) | 2 872 (-3.3 %) |
| `rare_l20_c50` | 13 835 | -0.4 .. +0.4 % | 13 806 (-0.2 %) | 13 763 (-0.5 %) | 13 639 (-1.4 %) | 13 618 (-1.6 %) | 12 527 (-9.5 %) | 12 333 (-10.9 %) | 12 081 (-12.7 %) |
| `rare_l100_c50` | 3 024 | -20.0 .. +0.3 % | 3 038 (+0.5 %) | 2 399 (-20.7 %) | 2 408 (-20.4 %) | 2 429 (-19.7 %) | 2 766 (-8.5 %) | 2 698 (-10.8 %) | 2 650 (-12.4 %) |
| `rare_l20_o500_c50` | 11 972 | -0.1 .. +1.1 % | 11 936 (-0.3 %) | 11 727 (-2.0 %) | 11 669 (-2.5 %) | 11 665 (-2.6 %) | 11 328 (-5.4 %) | 11 199 (-6.5 %) | 11 072 (-7.5 %) |
| `big_r1_l20_c50` | 13 572 | -0.7 .. +0.8 % | 13 637 (+0.5 %) | 13 435 (-1.0 %) | 13 510 (-0.5 %) | 13 439 (-1.0 %) | 12 197 (-10.1 %) | 12 089 (-10.9 %) | 11 895 (-12.4 %) |
| `big_r1_l20_o1000_c50` | 9 419 | -0.6 .. +0.5 % | 9 391 (-0.3 %) | 9 214 (-2.2 %) | 9 301 (-1.3 %) | 9 263 (-1.7 %) | 8 841 (-6.1 %) | 8 890 (-5.6 %) | 8 763 (-7.0 %) |
| `big_r01_l20_c50` | 13 629 | -1.2 .. +0.7 % | 13 650 (+0.2 %) | 13 505 (-0.9 %) | 13 454 (-1.3 %) | 13 341 (-2.1 %) | 12 182 (-10.6 %) | 12 130 (-11.0 %) | 11 848 (-13.1 %) |
| `big_r01_l20_o200_c50` | 12 902 | -0.8 .. +0.2 % | 12 897 (+0.0 %) | 12 712 (-1.5 %) | 12 748 (-1.2 %) | 12 552 (-2.7 %) | 11 973 (-7.2 %) | 12 039 (-6.7 %) | 11 793 (-8.6 %) |

The broker's time per request on its one core (1 / requests/s), and what each configuration adds to it:

| µs per request, added to none's | none | `token` | `p1` | `p10` | `p20` | `n2` | `n10` | `n20` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `patch_c50` | 9.12 | +0.41 | +0.74 | +1.04 | +1.01 | +1.47 | +1.55 | +1.70 |
| `merge_c50` | 12.45 | +0.10 | +0.65 | +1.13 | +1.24 | +1.47 | +1.70 | +1.40 |
| `retrieve_c50` | 10.52 | +0.33 | +1.15 | +1.25 | +1.34 | +1.59 | +1.61 | +1.68 |
| `query_l1_c50` - 1 entity | 12.30 | +0.27 | +0.67 | +1.03 | +0.84 | +1.39 | +1.41 | +1.67 |
| `create_c50` | 13.83 | +0.37 | +0.80 | +1.62 | +1.59 | +1.68 | +1.68 | +1.41 |
| `query_c50` - 20 entities | 72.55 | +0.97 | +0.86 | +1.99 | +2.26 | +7.90 | +9.51 | +10.95 |
| `batch20_c50` - 20 entries | 83.07 | +1.81 | +3.11 | +4.81 | +5.34 | +12.26 | +12.83 | +15.54 |
| `query_l100_c50` - 100 entities | 326.80 | +2.15 | +1.72 | +2.37 | +1.39 | +29.96 | +38.03 | +46.76 |

- **Receiving the token**: +0.1-0.4 µs per request (`token`; `patch_c50` -4.3 %, `retrieve_c50` -3.1 %). On
  libmicrohttpd without the header patch it was ~1.0 µs (run 2 below: -10.2 %).
- **Per request (`pN`)**: +0.7-1.3 µs on a one-entity request at 1, 10 and 20 policies, the token's
  reception included - `patch_c50` -7.5 / -10.2 / -10.0 %, `retrieve_c50` -9.9 / -10.6 / -11.3 %, `merge_c50`
  -4.9 / -8.3 / -9.0 %, `query_l1_c50` -5.2 / -7.7 / -6.4 %; `create_c50` +0.8-1.6 µs (-5.5 / -10.5 / -10.3 %).
  From 10 policies to 20 adds nothing measurable: an `other<K>` is not evaluated for a request of another
  type. A request that carries more work - a 20-entity page, a batch, a deep page - pays the same per
  request: `query_c50` -1.2 to -3.0 %, `batch20_c50` -3.6 to -6.0 %.
- **On the entity (`nN`)**: +1.4-1.7 µs on a one-entity request (`patch_c50` -13.9 / -14.6 / -15.7 %,
  `retrieve_c50` -13.1 / -13.3 / -13.8 %, `merge_c50` -10.6 / -12.0 / -10.1 %), and **0.3-0.5 µs for each further
  entity**: a 20-entity page +7.9-11.0 µs (`query_c50` -9.8 to -13.1 %), 100 entities +30-47 µs
  (`query_l100_c50` -8.4 to -12.5 %), a 20-entry batch update +12.3-15.5 µs (`batch20_c50` -12.9 to -15.8 %) -
  each entry's stored types read before its write. `batch20delete_c50` -14.8 / -15.7 / -17.4 %. 2, 10 or 20
  policies: within 4.1 points of each other on every scenario.
- **Deletes**: `delete_c50` -7.3 / -10.2 / -7.9 % at `p1` / `p10` / `p20`, -11.4 / -10.2 / -14.3 % at `n2` /
  `n10` / `n20` - and -6.0 % with the token alone, more than any other scenario pays for receiving it.
  Not looked into.
- **Notifications**: per request, a notification is not decided - `patch_subs_c50` -2.5 / -4.0 / -2.3 %, the
  PATCH's own decision. On the entity each is decided for its subscription's owner: `patch_subs_c50` -6.0 to
  -6.5 %, `patch_manysubs_c50` -6.4 to -7.1 %, `patch_10subs_c50` (ten per PATCH) -2.2 to -3.3 %.
- **Latency**, `patch_c50` p50 / p99: none 432-440 / 477-500 µs, `token` 452 / 523 µs, `pN` 468-481 / 525-569
  µs, `nN` 501-512 / 574-580 µs.
- **The control**: the three no-auth runs are within -4.0 to +2.9 % of their median on every scenario but
  two, where one of them is off: `patch_manysubs_c50` (the second, -10.6 %), `rare_l100_c50` (the third,
  -20.0 %). The median leaves each out. `rare_l100_c50` ran at one of two rates in this sitting, ~3 030 and
  ~2 410 a second: `p1`, `p10`, `p20` and the last no-auth run at the lower - their -20 % there is that, not
  the policies.
- **Against the sections below** (the same harness, libmicrohttpd without the header patch, before the decision
  skips of [A decision skips what it already knows](../performance.md#a-decision-skips-what-it-already-knows)): `patch_c50` at
  `p20` -14.0 % (run 2) -> -10.0 %, at `n20` -19.9 % ([the stored types alone](../performance.md#the-stored-entitys-types-alone-dbdriverentitytypes)) -> -15.7 %.

## 2026-12-23 - NGSIv2 updates that keep metadata: a document grew with every update

An NGSIv2 update keeps the metadata it does not name. Until corNgsild#206 and corNgsiV2#61 the plugin read them back
in API form - their times ISO text, 6 fractional digits - and the write stamped a pair of its own beside them: every
kept metadata got one more `createdAt` and `modifiedAt` per update, stored as text, which the
[one-timestamp-per-entity](../cor-protocol-details.md#410a-system-timestamps---one-per-created-entity) rule never
leaves out. Now the times are read and written back as stored, to the nanosecond; repeated pairs already stored are
dropped at the attribute's next NGSIv2 update.

`test/perf/v2KeptMetadata.sh`, the setup of [the current figures](../performance.md#updates-that-keep-metadata); A
= the libraries' `main` before the two (corNgsild `8e54978^`, corNgsiV2 `main`), B = with them. Starts A B B A:

| `PATCH /v2/entities/{id}/attrs` | window 1 | window 2 | window 3 | document after (average, largest) | broker RSS |
|---|---:|---:|---:|---:|---:|
| A | 11 868 - 12 234 | 6 613 - 6 626 | 4 760 - 4 809 req/s | 79 KB, 129 KB | 44 MB |
| B | 17 223 - 17 514 | 17 111 - 17 556 | 16 791 - 16 793 req/s | 1 478 B, 1 478 B | 36 MB |

About 230 000 updates a start, 230 an entity: on A each kept metadata carried some 230 pairs at the end, and the rate
kept falling with the documents' size. The NGSI-LD PATCH of the same entities, the control: A 14 215 - 15 518 req/s,
B 14 344 - 15 723; the broker's CPU time 151.2 against 150.9 µs a request (`/proc`, A B B A twice, a run of its
own) - no difference.

## 2026-12-17 - Every documented current figure measured again, one night

All the figures of [performance.md](../performance.md) that a script on `main` reproduces, measured again in one night
(2026-12-16 21:45 - 2026-12-17 05:37, coraine `41325a93`, 0.11.0+dev, the libraries' `main`, PGO release, idle
states deep, Chrome closed; the logs kept outside the repository). What moved, against the figures they replaced:

- **Every `perfRun.sh` scenario** without notifications 2 - 17 % above 2026-12-12 on all four builds, merge on corDB
  21 - 31 %. The notifying PATCHes changed path (the notification sender, 2026-12-14): libmicrohttpd +56 - 91 % on
  corDB, the built-in server -14 - 17 %; on one core the two now notify at the same rate. The mongod core sweep and
  the cores of deployment: the same shape, 2 - 7 % higher rates.
- **Core scaling** 5.5 -> 5.8 times one core's rate on eight.
- **Forwarding** (corChain, now wrk a thread a connection): the built-in server's HTTP chain 43 113 -> 56 509 a second
  (small entity), p99 0.88 -> 2.45 ms at 16 callers; cor:// end to end 89 257 -> 100 010, p99 244 -> 216 µs.
  cor-protocol-details.md § 6 had 2026-11-19's figures (corDB, two runs); now tonight's (ramDB, as the script runs).
- **One broker, HTTP against cor://** (cor-protocol-details.md § 6): HTTP's p99 under load was "4-9 ms" (2026-10-01,
  wrk with several connections on a thread) - 57-58 µs with a wrk thread a connection; HTTP 308 000 a second, cor://
  340 000.
- **Security in the broker or a gateway** (2026-12-05 -> today): the broker's own decision 2.4 -> 1.0 µs on a retrieve;
  APISIX alone 26-27 -> 24-25 µs a request; ngsild-pep +2-3.5 -> +5 µs over APISIX; OPA's chain about 2 800 -> 3 100
  requests a second at most.
- **The provider-side footprint**: coraine 8 -> 12 MiB idle, 45 -> 48 MiB with 10 000 entities; the connector's
  provider side 1 161 -> 1 298 MiB idle (VCVerifier 10 -> 30, PostGIS 47 -> 96, the CCS 306 -> 365).
- **Service Execution** (2026-12-05/06 -> today): one broker 59 900 -> 71 000 services and 43 100 -> 52 700 actions a
  second per core on corDB; two brokers over cor:// 18 740 -> 24 380 services, 12 180 -> 14 110 actions.
- **Split entities** (2026-12-11, release without PGO -> PGO): no split 20 400 -> 32 500 notifications a second, split
  11 500 -> 15 900; 39 -> 32 µs more a notification.
- **The NGSIv2 comparison** on an image of today's code (it was 2026-12-13's, `abf601f2`, without the notification
  sender), 2026-12-17 06:14-07:17, every MongoDB point in the journal's fast mode (the slow-mode check of
  `v2Compare.sh`): reads within 0 - 3 % on MongoDB, corDB's page of 20 117 332 -> 102 474 a second; the subscriptions
  up - corDB 10 730 -> 17 241 updates a second at 10 subscriptions, 1 146 -> 2 931 at 100; NGSI-LD's create on
  MongoDB 0.91 of NGSIv2's (0.60 on 2026-12-16 was the two medians in different journal modes; the same image's
  fast points alone gave 1.01).

**NGSIv2 subscriptions before the notification sender** - performance.md's text on the image of 2026-12-13
(`abf601f2`), replaced by the run of 2026-12-17 on 0.11.0+dev, where corDB sends the most (subs10 coraine-mongo
6 573 -> 7 934 updates a second, corDB 10 730 -> 17 241; subs100 1 488 -> 2 319 and 1 146 -> 2 931):

- **coraine-corDB is below coraine-mongo at 100 subscriptions: its thread pool.** A notification is sent after the
  response by the thread that served the request - with libmicrohttpd one of its I/O threads - which waits for the
  receiver's answer, one notification after the other. With MongoDB there are 32 such threads; with corDB one per
  CPU the broker may run on (`--connectionPoolSize` 0 - a store that never waits needs no more for its requests), 5
  here: at most 5 notifications on their way, against coraine-mongo's 16. The broker then
  uses 1.4-1.7 of its five cores. More workers send more notifications, and cost a write that notifies nobody:
  coraine-corDB, `--connectionPoolSize` 5 (the default on these five cores) against 32, ABBA, 16 connections, the
  median of four 10 s points (2026-12-13; wrk with 4 threads of 4 connections - the p99 of the read by id is wrk's,
  [The p99 of a load generator](#the-p99-of-a-load-generator)):

  | | 5: req/s | p50 | p99 | 32: req/s | p50 | p99 | 32 ÷ 5 |
  |---|---:|---:|---:|---:|---:|---:|---:|
  | read by id | 368 611 | 37 µs | 1 381 µs | 380 887 | 32 µs | 2 554 µs | 1.03 |
  | PATCH, no subscription | 166 875 | 86 µs | 339 µs | 114 334 | 126 µs | 431 µs | 0.69 |
  | PATCH, 10 subscriptions | 9 250 | 1 848 µs | 3 535 µs | 13 132 | 980 µs | 2 774 µs | 1.42 |
  | PATCH, 100 subscriptions | 1 083 | 14.3 ms | 32.1 ms | 1 514 | 8.5 ms | 27.4 ms | 1.40 |

Not measured again: start-up (its script is not in the repository), the eight-core shared machine (needs an
Orion-LD 1.15.0-next build), and the A/B comparisons - of an old build or library they can only be measured on
today's side; of a switch of today's build, not this night (authorization's sweep, the 1 and 10 million entity
stores, the type index, `--troeSync`, PGO against release, the container, MongoDB 9.0 against 8.2, ...).

The 2026-12-12 table "Every scenario" replaced (coraine `f120306c`, the last two columns against 2026-12-05):

| One core | libmicrohttpd, `corDB` | `corHttp`, `corDB` | libmicrohttpd, `mongoc` | `corHttp`, `mongoc` | libmicrohttpd, `corDB`: vs 12-05 | libmicrohttpd, `mongoc`: vs 12-05 |
|---|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 95 978 | 87 913 | 20 421 | 17 512 | +19.7 % | +5.4 % |
| query, 20 entities | 22 619 | 22 696 | 8 782 | 8 053 | +61.7 % | +22.8 % |
| query, 100 entities | 5 398 | 5 451 | 1 973 | 1 983 | +75.5 % | +26.2 % |
| query, 20 entities, 200 connections | 22 617 | 22 503 | 8 803 | 7 438 | +63.3 % | +22.0 % |
| retrieve | 109 168 | 101 291 | 24 234 | 19 708 | +16.7 % | +5.7 % |
| PATCH, 50 connections | 98 434 | 89 690 | 13 561 | 12 234 | +1.5 % | -1.6 % |
| create | 57 147 | 55 061 | 22 507 | 18 335 | +0.8 % | -2.8 % |
| merge | 72 205 | 71 125 | 16 245 | 14 611 | +0.1 % | -0.2 % |
| delete | 118 245 | 111 715 | 19 720 | 16 399 | -1.0 % | +0.5 % |
| batch update (20) | 10 469 | 12 127 | 5 492 | 5 042 | +5.4 % | +152.3 % |
| batch create (20) | 6 038 | 7 107 | 6 724 | 6 422 | +0.1 % | +3.4 % |
| batch delete (20) | 23 910 | 32 036 | 8 363 | 8 311 | +2.1 % | +0.3 % |
| PATCH, 1 subscriber | 22 297 | 43 144 | 8 343 | 8 220 | +5.1 % | +2.0 % |
| PATCH, ~210 subscriptions | 20 729 | 37 613 | 7 962 | 7 891 | +3.9 % | +2.2 % |
| PATCH, 10 subscribers (10 notifications a PATCH) | 3 047 | 6 919 | 3 484 | 3 329 | +4.7 % | +5.6 % |

Its conditions:

| | |
|---|---|
| Source | coraine `f120306c` - `main` `20cc36cc` with `perf/no-attr-times` and `feat/v2-on-io-thread` - and the libraries on the branches of their open PRs (corBase#24, corAlloc#10, corHash#6, corTree#22, corJson#19, corRest#79 + #80, corJsonld#36, corDB#65 + #66) |
| Builds | `make pgo PGO_RESTORE_DEBUG=0` + `make install_pgo`, once with libmicrohttpd and once with `COR_HTTP_SERVER=builtin`, each trained by `pgoTrain.sh` |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states **deep**; no browser running |
| Load | `perfRun.sh`, `PERF_BROKER_CORES=1` (the broker on CPU 0), 5 s x 3 per scenario, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` (those scenarios not reported); `--httpLoops 1` on `corHttp` |
| Store | `corDB` on disk (`--dbDir`, the default `--dbSync`, emptied before every run, in a directory the desktop's file indexer skips); `mongoc` against MongoDB 9.0.8 (`mongo:9.0`) in a container on the host network, `--cpuset-cpus 1-7`, `PERF_RESERVED_CORES=7`, the load generator on CPUs 8-15 |
| Runs | 2026-12-12 00:35-02:11 libmicrohttpd (`corDB`, then `mongoc`), 07:00-08:33 `corHttp` (the same); each run waited for the load average to drop below 1.5 |

## 2026-12-16 - The NGSIv2 comparison measured again: a wrk thread a connection

`test/perf/v2Compare.sh` ran wrk with 4 threads of 4 connections. On the fastest corDB reads (~400 000 a second)
that gave a p99 of 0.6-2.6 ms over HTTP, against ~80 µs over cor://, and it was wrk's: the same broker with a wrk
thread a connection, or corRequest over HTTP, answers with a p99 of 71-86 µs
([The p99 of a load generator](../performance.md#the-p99-of-a-load-generator)). The script runs a thread a connection
since, and every case of [NGSIv2: coraine against Orion](../performance.md#ngsiv2-coraine-against-orion) was measured
again, in one run (same images, cores and setup). What the 2026-12-13 run published, and the same point now:

| | 2026-12-13 (4 wrk threads) | 2026-12-16 (a thread a connection) |
|---|---|---|
| coraine-corDB `byId`, `byIdKv`, `attr` over HTTP | p50 32 µs, p99 586 - 1 613 µs | p50 39 - 41 µs, p99 77 - 84 µs |
| coraine-corDB `type`, `q` over HTTP | p99 250 µs, 1 399 µs | p99 189 µs, 824 µs |
| coraine-mongo `byId` over HTTP | 44 001 req/s, p99 784 µs | 47 466 req/s, p99 719 µs |
| coraine-corDB `patch` | 157 646 req/s, p99 443 µs | 167 187 req/s, p99 408 µs |
| coraine-mongo `create`; Orion `create` | 5 861; 556 req/s | 9 928; 810 req/s |
| Orion `patch` | 794 req/s | 632 req/s |

The `create` rates moved most, and not because of the client: MongoDB's journal has a fast and a slow mode
(a sync 0.65 - 0.69 ms or 1.22 ms) and a 10 s point runs in either - NGSIv2's `create` was in the slow mode on
2026-12-13 and in the fast one here, NGSI-LD's `ldCreate` (5 938) in the slow one. See
[the journal's two modes](../performance.md#mongodbs-journal-a-fast-and-a-slow-mode).

## 2026-12-16 - MongoDB's journal: the slow mode over an hour

Measured to see what the slow mode costs a long load: NGSI-LD PATCH of one attribute on 1 000 Rooms, coraine-mongo
(`coraine:perf-v2`) on a one-member replica set (`mongo-rs` 9.0.8, `w: majority`), broker and `mongod` on cores 0-4,
wrk 16 threads 16 connections on the rest, 343 points of 10 s back to back, CPU idle `deep`.

| | points | PATCH a second | time a journal sync |
|---|---:|---:|---:|
| fast mode | 343 (100 %) | 10 327 mean | 0.657 - 0.741 ms, p50 0.681 |
| slow mode | 0 | - | - |

Before it, in short runs: the slow mode at a fresh `mongod`'s first point (2 of 3 starts on cores 0-4, 0 of 2 on
cores 1-5) and right after a corDB `create` burst (2 of 3). Ruled out as causes: WiredTiger checkpoints, eviction by
application threads, flow control, CPU and NVMe temperatures, CPU clocks, the kernel's write-back, CPU idle states, a
busy CPU 0 (dm-crypt's writer thread). Not found: below the filesystem (the QLC SSD, dm-crypt).

## 2026-12-16 - q on MongoDB: the $expr for the marked attributes only, dropped

NGSI-LD's `q` on MongoDB was 11 % slower than NGSIv2's ([NGSI-LD against NGSIv2](../performance.md#ngsi-ld-against-ngsiv2-what-the-ngsiv2-layer-costs)),
put down to the `$expr` over every instance. Tried: a positive term as
`{ $or: [ <plain conditions on <attr>.@none.value, with the $expr's type checks>, { <attr>.@datasetIds: true, $expr: ... } ] }`
- an attribute without the mark decided by the plain conditions, the `$expr` for the marked ones only. The plain
conditions select exactly what the `$expr` selects of an unmarked attribute: checked in mongosh, 243 terms and paths
(`==`, `<`, `<=`, `>`, `>=`, `~=`, ranges, value lists; strings, numbers, booleans; a sub-attribute, a member leaf)
on 299 documents of every value shape and attribute type, no difference - and 88 and 163 differences with the
not-an-array guard or the type exclusions taken out.

Slower. Through the broker (release build, mongoc, 1 000 Rooms, corRequest over HTTP, 16 connections, ABBA of 10 s,
MongoDB 9.0.8 and the broker on the same 5 cores):

| `q` | today (pre-filter + `$expr`) | the `$expr` for the marked only |
|---|---:|---:|
| `temperature>98` | 4 386 - 4 411 req/s, p99 7.2 - 7.4 ms | 986 - 1 007 req/s, p99 29.1 - 29.8 ms |
| `temperature==50` | 4 420 - 4 498 req/s, p99 7.1 - 7.3 ms | 1 025 - 1 029 req/s, p99 28.5 - 29.7 ms |

MongoDB evaluates a `$or` branch's `$expr` before the branch's mark condition: the `$expr` ran on every document the
type index gives, where today it runs on the ones the pre-filter lets through. In mongosh (ms a query, the same data):
the filter tried 2.38 - 2.49; the mark tested inside the `$expr` first 1.41 - 1.48; the pre-filter's `$or` with the
exact plain conditions and a top-level `$expr` that is true at once for an unmarked attribute 1.18 - 1.20; today's
0.91 - 0.93. Today's pre-filter already confines the `$expr` to the documents it lets through; the 11 % is its
mark condition.

## 2026-12-13 - NGSIv2 against Orion measured again: five faults in the script, one in the doc

The NGSIv2 comparison (`test/perf/v2Compare.sh`) was measured again on 2026-12-13 for one report of reads, writes and
subscriptions ([NGSIv2: coraine against Orion](../performance.md#ngsiv2-coraine-against-orion)). Five faults in the
script were found on the way, the last two after a first version of the report was published that afternoon (PR #755
and its page; its section of doc/performance.md, every number with them, is in commit `6c74cd4c`). The write numbers below, as published before, carry the first and the fourth (the reads below were
measured before the script had writes):

- **wrk's threads shared one place in the entities.** The write scripts declared `tid` a local, which hid the global
  that `thread:set("tid", ...)` gives each thread: every thread had `tid` 0. The four threads walked the same entities
  in the same order with the same values, so their writes of one entity met, and `create`'s ids were the same in
  every thread: about three of every four creates over 16 connections were refused as duplicates (non-2xx; the run
  logs said `errors`, e.g. Orion 13 004 of ~17 300), and the `create` rates below count them.
- **cor:// was measured after the writes.** The script ran every HTTP case, writes included, before the cor://
  reads. The writes had moved the temperatures, so the cor:// `q` (`temperature>98`) filled its page at once instead
  of finding the 1 % that match - on 2026-12-13 3.7 times the HTTP rate on MongoDB. The reads now run first, over
  every protocol.
- **One notification receiver a target** was near its capacity (~130 000 a second) at 10 subscriptions on corDB; a
  notification it could not take failed, and its subscription cooled down (`--cooldownMillis`, 30 s): 82 % received
  in one repeat. Four receivers a target now.
- **Most writes did not change the entity.** The write cases wrote entity k the value `n % 1000` - after the first
  pass over the 1 000 entities every `patch`, `postAttrs`, `putValue`, `opUpdate` and `opAppend` wrote the value the
  entity already had. Orion skips the database write when no value changed (`MongoCommonUpdate.cpp`: "The entity
  wasn't actually modified, so we don't need to update it"), and was measured on that path: the first version of the
  report gave Orion 3 354 PATCHes a second, 662 with every write a change (`opUpdate` 360 against 64.9). coraine wrote
  them at the same rate either way (coraine-mongo 10 445 against 10 449). Every write's value is now new.
- **Two threads could write the same value to one entity.** With the values fixed as 1 000 000 + the request counter,
  every wrk thread drew from the same sequence, offset by its start; a thread that ran ~7 900 requests ahead of
  another wrote, at about the same time, the same value to the same entity. The second write is a no-change, and an
  NGSIv2 subscription is not notified of a no-change - correctly. The subscription cases counted every update as
  notifying: coraine received "99.6 %" in three repeats of the first version of the report, and up to 20 % less in a
  repeat of its own. Shown both ways (corDB, 10 subscriptions, 10 s): four threads writing identical sequences, 68 %
  of the updates notified; the threads' values disjoint, 100 % in four repeats out of four. coraine's `timesSent`
  equalled what the receivers counted every time. Every value is now unique to its thread and to the run.

The first version of the report also said Orion's writes were not journaled (its `-writeConcern 1`). That is wrong:
Orion 4.3.0 sets `-writeConcern 1` as `MONGOC_WRITE_CONCERN_W_DEFAULT` (`mongoConnectionPool.cpp`), the server's
default - `w: majority`, journaled, on a replica set - as coraine does.

The orion-nomutex column is not measured any more: Orion is compared with its default, `-reqMutexPolicy all`.

### NGSIv2: coraine against Orion (as published 2026-12-12/13)

GET `/v2` - the NGSIv2 API plugin ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2), `--apiPlugins ngsiv2`) on
coraine, on MongoDB and on corDB, against Orion. Measured 2026-12-12 with `test/perf/v2Compare.sh`:

- **The cores**: every stack - a broker and its database - has the same five cores to share (CPUs 0-4); the clients
  are on the other 11; CPU idle states `deep`.
- **The brokers**, each in a container of its own, `--network host`, pinned to those five cores:
  - `orion`: Orion 4.3.0 (`telefonicaiot/fiware-orion:4.3.0`), its defaults - `-reqMutexPolicy all`, one request
    at a time;
  - `orion-nomutex`: the same, `-reqMutexPolicy none`;
  - `coraine-mongo`, `coraine-corDB`: the release image (`make docker`: `-O2`, PGO), coraine `f120306c` with the
    libraries of its open PRs (the conditions of the 2026-12-12 table "Every scenario", in [the entry of 2026-12-17](#2026-12-17---every-documented-current-figure-measured-again-one-night)), with the plugin
    compiled in its builder stage (`test/perf/v2Compare.Dockerfile`, corNgsiV2 `50170fa`: the `/v2/entities` routes on the I/O thread).
- **MongoDB** 9.0.8, a container of its own pinned to the same five cores, started for the run: one server for the
  Orions and coraine-mongo, each in a database of its own. corDB is inside its broker.
- **The same indexes**, created before the data: coraine-mongo creates its own - the entity id (`_id`),
  `{type, createdAt, _id}` and `{createdAt, _id}` for a page in creation order, a 2dsphere on location - and the
  script gives the Orions their counterparts: `{_id.id}`, `{_id.type, creDate, _id.id}`, `{creDate, _id.id}`
  (Orion's `_id` is `{id, type, servicePath}`, which a query on `_id.id` cannot use; Orion creates its 2dsphere on
  `location.coords` and an `expDate` index itself). Without them every Orion query was a collection scan. The script
  prints every index, and the plan MongoDB chose for each request on both (the profiler, one request a case).
- **Empty stores**: a new MongoDB container and new broker containers for each run, each broker's entity count
  checked to be 0 before the data is created.
- **The data**: 1 000 Rooms, each with temperature, humidity, name and location - created through NGSIv2 in Orion,
  through NGSI-LD in coraine. Every request answers the same body on all four (its size, checked first; the members
  in another order).
- **The requests**: `byId` `/v2/entities/urn:ngsi-ld:Room:R500`, `byIdKv` the same `?options=keyValues`, `attr`
  `.../attrs/temperature`, `type` `/v2/entities?type=Room` (a page of 20), `q` `/v2/entities?type=Room&q=temperature>98`
  (10 entities).
- **The clients**: wrk over HTTP, `corRequest` (its load mode, a release build) over cor://. 10 s a point, the median
  of three, the brokers interleaved.

Requests per second (p50 latency in µs), over HTTP:

| | orion | orion-nomutex | coraine-mongo | coraine-corDB |
|---|---:|---:|---:|---:|
| `byId`, 16 connections | 2 707 (5 868) | 8 475 (1 817) | 43 554 (347) | 376 829 (37) |
| `byIdKv`, 16 | 2 662 (5 955) | 8 544 (1 798) | 43 117 (350) | 368 212 (31) |
| `attr`, 16 | 2 719 (5 823) | 8 695 (1 767) | 45 591 (333) | 376 208 (41) |
| `type`, 16 | 1 630 (9 686) | 5 101 (3 051) | 20 459 (748) | 108 971 (128) |
| `q`, 16 | 748 (21 235) | 2 756 (5 458) | 5 148 (3 041) | 26 332 (549) |

HTTP against cor://, both in one run of their own (later on 12-12): the images rebuilt from coraine main with the
faster cor:// encoder (corTree#23, corNgsild#177; coraine `e00c9802`, corNgsiV2 `d64545f`), coraine with
`--httpLoops 5` - the cor:// listener with as many loops as libmicrohttpd's workers. Its HTTP numbers are within 3 % of
the table above (one 4.9 %). Requests per second (p50 in µs), and cor:// as a multiple of HTTP:

| | coraine-mongo HTTP | coraine-mongo cor:// | × | coraine-corDB HTTP | coraine-corDB cor:// | × |
|---|---:|---:|---:|---:|---:|---:|
| `byId`, 16 connections | 44 831 (337) | 61 180 (255) | 1.36 | 372 817 (32) | 390 886 (38) | 1.05 |
| `type`, 16 | 20 329 (751) | 22 686 (689) | 1.12 | 114 342 (126) | 119 396 (126) | 1.04 |
| `q`, 16 | 5 088 (3 082) | 5 297 (2 902) | 1.04 | 26 320 (569) | 27 038 (565) | 1.03 |

- **By id**, 16 connections: coraine-mongo 5.1 times orion-nomutex, coraine-corDB 44 times. With its default mutex
  Orion answers one request at a time: 16 connections add latency, not rate.
- **cor:// against HTTP**: on MongoDB 1.36 times by id, 1.12 for a page, 1.04 with `q` (MongoDB's share of the work
  larger); on corDB 1.03-1.05. Over both protocols a read of `/v2/entities` runs on the I/O thread.
- **The plans** are the same on both: an index lookup by id; for `type` and `q` the type's index walked in creation
  order, Orion `{creDate: 1}`, coraine `{createdAt: 1, _id: 1}` ([the default order](#the-default-order-and-its-index-on-mongoc)).
  A `type` page reads its 20 documents; a `q` page reads all 1 000 of the type for the 10 that match, on both.
  Orion sends a second query with each request, a count (`$match` + `$group`) - by id too. coraine's documents are
  the smaller ones (508 bytes, Orion's 804).
- **The two plans at 100 000 entities** - what a q's page of 20 costs MongoDB when the store is bigger than these
  1 000 (a scratch collection in mongoc's storage shape, 451 bytes a document, types `Common` 99 % and `Rare` 1 %,
  MongoDB 9.0, the query alone, 20 times):

  | type | q matches | through `{type, createdAt, _id}`: ms (documents read) | collection scan + sort: ms (documents read) |
  |---|---:|---:|---:|
  | Common | 0.1 % | 57.9 (99 000) | 25.2 (100 000) |
  | Common | 1 % | 1.65 (2 054) | 26.1 (100 000) |
  | Common | 10 % | 0.55 (184) | 29.0 (100 000) |
  | Common | 50 % | 0.45 (42) | 38.1 (100 000) |
  | Common | 100 % | 0.40 (20) | 49.8 (100 000) |
  | Rare | any | 0.40 - 0.55 (191 at most) | 19.5 - 19.9 (100 000) |

  The index is walked in the page's order and left once the page is full: ~20 / (the q's share) documents. A
  collection scan reads every document of every type, and sorts every match. It is the cheaper plan only for a q that
  matches almost nothing of a type that is almost the whole store - what a [declared index](#the-q-pre-filter-and-declared-indexes-on-mongoc)
  on the q's attribute is for. coraine leaves the plan to MongoDB.
- **The memory** at the end of the run (`docker stats`): orion 12 MiB, orion-nomutex 13 MiB, coraine-mongo 25 MiB,
  coraine-corDB 12 MiB (corDB included), and MongoDB 416 MiB (the Orions' databases and coraine-mongo's).

To run it: `make docker DOCKER_TAG=coraine:perf`, the builder stage
(`docker build -f docker/Dockerfile --target builder --build-arg BUILD=release -t coraine:perf-builder .`), the plugin
(`docker build -f test/perf/v2Compare.Dockerfile -t coraine:perf-v2 ../corNgsiV2`), `make -C ../corTools BUILD=release`,
then `test/perf/v2Compare.sh` (its header has the options; it starts its own MongoDB, port 27031 by default).



### NGSIv2 writes: coraine against Orion (as published 2026-12-12/13)

The NGSIv2 updates and creates of the plugin against Orion, measured 2026-12-13 with `test/perf/v2Compare.sh`
(`PERF_CASES="patch postAttrs putValue opUpdate opAppend create"`). The cores, containers, MongoDB, indexes, data
and clients are those of the reads above, with these differences:

- **Orion** only with `-reqMutexPolicy all`, its default: with `none` two concurrent writes of one entity can each
  read the entity before the other writes it, and one update is lost. coraine's updates of one entity are serialized
  by its store.
- **coraine** `48325fa8` with corNgsild `b437a20` (branch `perf/v2-attrs-append-hook`) and the plugin corNgsiV2
  `e61fdaf` (branch `perf/v2-update-one-read`); corDB `821cd55`.
- **Writing to MongoDB**: Orion runs with its default `-writeConcern 1` (acknowledged by the primary, not journaled); coraine
  uses the server's default, on a replica set `w: majority`, journaled - each write waits for the journal, and
  MongoDB journals the waiting writes together.
- **The requests** - each changes a value of the 1 000 Rooms, the entity a different one every request (each wrk
  thread from its own offset):

  | case | request | body |
  |---|---|---|
  | `patch` | PATCH `/v2/entities/{id}/attrs` | temperature |
  | `postAttrs` | POST `/v2/entities/{id}/attrs` | temperature |
  | `putValue` | PUT `/v2/entities/{id}/attrs/temperature/value` | a number, `text/plain` |
  | `opUpdate` | POST `/v2/op/update`, `actionType` `update` | 10 entities, temperature each |
  | `opAppend` | POST `/v2/op/update`, `actionType` `append` | 10 entities, temperature each |
  | `create` | POST `/v2/entities` | a new Room, a new id every request |

  Every request answers 204 (`create` 201) on all three, checked first.

Requests per second over 16 connections (p50 latency in µs), the median of three, and coraine as a multiple of Orion:

| | orion | coraine-mongo | coraine-corDB | mongo / orion | corDB / orion |
|---|---:|---:|---:|---:|---:|
| `patch` | 3 352 (4 726) | 10 411 (1 493) | 149 166 (93) | 3.1 | 45 |
| `postAttrs` | 2 037 (7 728) | 9 892 (1 578) | 119 711 (121) | 4.9 | 59 |
| `putValue` | 3 310 (4 793) | 10 142 (1 531) | 153 839 (90) | 3.1 | 46 |
| `opUpdate` | 351 (45 191) | 4 910 (2 974) | 48 826 (271) | 14.0 | 139 |
| `opAppend` | 350 (45 253) | 5 070 (2 886) | 48 411 (273) | 14.5 | 138 |
| `create` | 2 415 (6 577) | 13 134 (1 229) | 154 500 (87) | 5.4 | 64 |

An `opUpdate` or `opAppend` request writes 10 entities: entities a second are ten times the request rate.

- **One read and one write a request on coraine-mongo** (the profiler, one request a case): the entity by `_id`, then
  its update. An NGSIv2 update needs the entity as stored - which attributes exist, the metadata an update keeps -
  and takes it from the read Append Entity Attributes does anyway (the routine hands it to the plugin,
  `corNgsild.attrsAppendHook`), and the MongoDB driver's write merges into that same document
  (`corNgsild.entityReadP`). `/v2/op/update` of updates only, or of appends only, each entity once, is one NGSI-LD
  Batch Entity Update (or Upsert): one read and one write of its 10 entities. With a registration in the broker an
  update reads the entity through Retrieve Entity first (which asks the registrations), then writes.
- **coraine-mongo** is 3-5 times Orion, and 14 times for `/v2/op/update`, which Orion runs entity by entity, under its
  mutex. coraine-mongo levels off at ~10 000 single-entity writes a second.
- **The memory** at the end of the run (`docker stats`): orion 10 MiB, coraine-mongo 23 MiB, coraine-corDB 1.16 GiB
  (corDB, with the Rooms `create` made, included), MongoDB 2 GiB.

#### The steps, 2026-12-13

The same run before each change (16 connections):

| | coraine-mongo before | after | × | coraine-corDB before | after | × |
|---|---:|---:|---:|---:|---:|---:|
| `patch` | 9 263 | 10 411 | 1.12 | 128 472 | 149 166 | 1.16 |
| `postAttrs` | 5 960 | 9 892 | 1.66 | 108 183 | 119 711 | 1.11 |
| `putValue` | 9 260 | 10 142 | 1.10 | 126 759 | 153 839 | 1.21 |
| `opUpdate` | 954 | 4 910 | 5.15 | 20 093 | 48 826 | 2.43 |
| `opAppend` | 669 | 5 070 | 7.58 | 13 589 | 48 411 | 3.56 |
| `create` | 12 712 | 13 134 | 1.03 | 160 420 | 154 500 | 0.96 |

("before" of `opAppend`: the second step's run, the first having no `opAppend`.)

1. **Before**: an NGSIv2 update on MongoDB was three reads and one write - the plugin's Retrieve Entity, the read of
   Append Entity Attributes, and the driver's own fetch before its update.
2. **Dropped**: the driver's update made from the routine's read through a corDB/mongoc "changes apply" function
   shared with Batch Entity Update. On MongoDB as fast as step 3, but on corDB it re-checked every GeoProperty with
   GEOS under the write lock: corDB 11-24 % slower (`patch` 16: 112 057, `putValue` 16: 96 416).
3. **The plugin's word through the routine's read** (`attrsAppendHook`) and the driver's merge into that read
   (`entityReadP`): single-entity updates one read and one write - coraine-mongo `postAttrs` 16 ×1.7, `patch` and
   `putValue` ×1.1; corDB unchanged within its spread (its read is in memory).
4. **`/v2/op/update` as one batch** (Batch Entity Update for `update`, then Batch Entity Upsert for `append`):
   coraine-mongo 5-7.6 times, corDB 2.4-3.6 times.

`create` did not change (no step touched it); in step 3's run it dropped on all three brokers at 16 connections
(Orion 1 733, coraine-mongo 6 711), the last case of a long run, and is back in the final run.

## 2026-12-12 - the cor:// encoder: cor:// was slower than HTTP; now faster

On 12-12 morning coraine answered NGSIv2 pages slower over cor:// than over HTTP. Two causes:
- the cor:// listener ran 4 loops against libmicrohttpd's 5 workers (`v2Compare.sh` now passes `--httpLoops`);
- the encoder (`corTreeBinEncode`) cost more than the JSON renderer, about 44k cycles a request against 34k on the
  NGSIv2 page.

The rest of the request cost the same on both protocols. Each name was hashed twice and `strcmp`ed twice (the core-term
callback, then the names table), each string value hashed again and walked for its namespace split, each string
copied through a libc `memcpy` call, and the recursive `nodeEncode` paid a stack canary on every node. corTree#23 (a
per-connection string cache, an inline write path) and corNgsild#177 (cheaper term lookups) fixed it; the wire
format is the same.

**Encode of the same 20-entity page** (a standalone bench, tables kept as on a live connection):

| page | JSON size + render | encode before | encode after |
|---|---:|---:|---:|
| NGSIv2 | 7.9 µs | 11.5 µs | 6.4 µs |
| NGSI-LD | 6.9 µs | 6.6 µs | 3.8 µs |

**Broker, ABBA** (release, corDB, 1 core, 16 connections, 1 000 entities; before = main libs, after = the two PRs):

| case | before | after | change | cycles/request |
|---|---:|---:|---:|---:|
| cor:// NGSIv2 by id | 104 263 | 113 801 | +9.1 % | -7.7 % |
| cor:// NGSIv2 page | 20 060 | 25 099 | +25.1 % | -20.7 % |
| cor:// NGSI-LD page (limit 20) | 24 874 | 28 329 | +13.9 % | -11.4 % |
| HTTP, the same three | | | +0.4 / +0.1 / -2.3 % | |

cor:// against HTTP in the same broker: by id -3.7 % -> +4.7 %, NGSIv2 page -18.1 % -> +2.3 %, NGSI-LD page -8.8 % -> +6.4 %.

Two attempts that gave nothing, measured and dropped:
- a per-encode memo by node pointer: names are copied with each tree (`corTreeClone`), so pointers never repeat (-4 to +6 % in an ABBA against the same build without it: noise);
- cor:// responses encoded plain (no codec, no tables), as an experiment on what the codec costs: slower on pages
  (-3 % NGSIv2, -7 % NGSI-LD), +1.6 % by id. The cost was the write path, not the codec - the bench then showed a plain
  encode at 11.2 µs, more than with the codec (8.2 µs, with the cache).

### NGSIv2 over cor:// before (12-12 morning: 4 cor:// loops, the encoder before corTree#23)

| | coraine-mongo | coraine-corDB |
|---|---:|---:|
| `byId`, 1 connection | 17 754 (55) | 42 360 (23) |
| `byIdKv`, 1 | 17 884 (54) | 43 796 (22) |
| `attr`, 1 | 20 408 (47) | 60 476 (16) |
| `type`, 1 | 6 026 (163) | 16 716 (58) |
| `q`, 1 | 1 592 (622) | 5 344 (185) |
| `byId`, 16 connections | 58 437 (266) | 326 497 (39) |
| `byIdKv`, 16 | 59 178 (263) | 333 646 (38) |
| `attr`, 16 | 59 844 (261) | 353 634 (36) |
| `type`, 16 | 21 593 (721) | 77 840 (153) |
| `q`, 16 | 5 264 (2 920) | 20 365 (603) |

## 2026-12-12 - the speed work of 2026-12-11: every throughput section measured again

Every throughput section measured again on the speed work of 2026-12-11 (coraine `f120306c` - `main` `20cc36cc` with `perf/no-attr-times` and `feat/v2-on-io-thread` - and the libraries on the branches of their open PRs (corBase#24, corAlloc#10, corHash#6, corTree#22, corJson#19, corRest#79 + #80, corJsonld#36, corDB#65 + #66); the
conditions of the 2026-12-12 table "Every scenario", in [the entry of 2026-12-17](#2026-12-17---every-documented-current-figure-measured-again-one-night)). The tables they
replaced, as they stood:

### The introduction before

Every number on this page was measured on one machine, from release builds, and
each section says how. **Measured again for 0.9.0, 2026-12-04/05, coraine `main` with MongoDB 9.0:**
start-up, the per-core throughput of all four builds (every `perfRun.sh` scenario), the writes and
what batching is worth, the three-broker chain, core scaling, what the database costs (the cores of
the deployment and how many mongod needs) and the eight-core section with its Orion-LD columns. Every
other section keeps the date it was measured on and says it. Nothing here is a vendor estimate or a
figure carried over from an earlier version. The summary table is in the
[README](https://github.com/SEAMWARE/coraine#footprint-and-speed); this is the working underneath it.
What was tried and dropped, the regressions and how they were found, and the numbers these replaced:
[history](performance.md).

### Start-up before (2026-12-04/05)


From `exec` to a served HTTP response (`GET /ngsi-ld/v1/types` answered), median of 15 starts:

| Configuration | Ready in |
|---------------|---------:|
| `corHttp` + `corDB` | **6.7 ms** |
| libmicrohttpd + `corDB` | 8.2 ms |
| `corHttp` + `mongoc` | 13.5 ms |
| libmicrohttpd + `mongoc` | 15.4 ms |

*(2026-12-04 23:00 and 12-05 04:51, coraine `main` `46c2a0ad`, PGO release as installed by `make install_pgo`,
`--troe none`, `corDB` with no `--dbDir`; `mongoc` against MongoDB 9.0.8 on the host network. Each start
polled every 0.1 ms from `exec` (`startup.py` in the run's log directory); the first `mongoc` start of
each set took 34.6 and 44.0 ms, the other fourteen 12.9-16.3 ms.)*

mongoc's extra ~7 ms is the handshake with the database server. All four are fast enough that the
broker is not something you keep warm — it is something you start. Scale-to-zero, per-test instances,
one broker per tenant on a gateway: none of them is awkward at under 10 ms.

### Per core before (2026-12-04/05)


**One physical core.** `GET /ngsi-ld/v1/entities?type=Vehicle&limit=N`.

The page size decides the rate. Requests/s and entities/s are the same number
only at `limit=1` - a figure quoted without its page size says little:

| Response | req/s per core | **entities/s per core** |
|---|---:|---:|
| 1 entity | **80 191** | 80 191 |
| 20 entities | 13 991 | **279 820** |
| 100 entities | 3 075 | **307 500** |

*(libmicrohttpd + `corDB` on disk (`--dbDir`, the durable configuration), PGO release, coraine `main`
`46c2a0ad`, 2026-12-04 - the conditions in ["Every scenario, 2026-12-05"](#every-scenario-2026-12-05). The per-request cost is fixed, so the bigger the page the more of it
is amortised.)*

**All four builds, `limit=20`:**

| Configuration | req/s per core | entities/s per core |
|---------------|---------------:|--------------------:|
| `corHttp` + `corDB` | **14 029** | **280 580** |
| libmicrohttpd + `corDB` | 13 991 | 279 820 |
| libmicrohttpd + `mongoc` | 7 151 | 143 020 |
| `corHttp` + `mongoc` | 6 800 | 136 000 |

*(All four 2026-12-04/05, coraine `main` `46c2a0ad`, PGO release (each server its own profile-guided
build), the median of three runs. `corDB` on disk (`--dbDir`); `mongoc` against MongoDB 9.0.8 in a
container on the host network, pinned to seven other physical cores, the load generator on the eight
left. `corHttp` with `--httpLoops 1`. The conditions in ["Every scenario, 2026-12-05"](#every-scenario-2026-12-05).)*

One core of a laptop CPU, going through MongoDB, still serves ~7 200 NGSI-LD
queries a second, delivering 143 000 entities each second.

### Forwarding before (2026-12-05)

**Forwarding** - three brokers chained, a GET on A forwarded to C through B (`test/perf/corChain.sh`),
each broker on its own two cores, `corDB`, PGO release, deep idle states (2026-12-05, one round each;
the libmicrohttpd column is the same chain with libmicrohttpd as the HTTP server - its cor:// server is
the same):

| A -> B -> C | built-in: 1 caller req/s | p50 | 16 callers req/s | p50 | p99 | libmicrohttpd: 16 callers req/s |
|---|---:|---:|---:|---:|---:|---:|
| HTTP all the way, small entity | 8 264 | 130 µs | 41 477 | 371 µs | 1.15 ms | 24 158 |
| HTTP all the way, 20 attributes | 4 661 | 216 µs | 25 205 | 639 µs | 1.24 ms | 18 569 |
| HTTP in front, cor:// between, small entity | 11 161 | 91 µs | 78 193 | 207 µs | 401 µs | 42 395 |
| HTTP in front, cor:// between, 20 attributes | 6 259 | 163 µs | 40 449 | 378 µs | 0.89 ms | 30 399 |
| cor:// end to end, small entity | 11 033 | 95 µs | 88 337 | 177 µs | 247 µs | 89 187 |
| cor:// end to end, 20 attributes | 6 403 | 157 µs | 46 387 | 341 µs | 477 µs | 47 274 |

### Writes per core before (2026-12-04)


**Per core, `corDB`:**

| Operation | req/s | **entities/s** | vs one at a time |
|---|---:|---:|---:|
| `PATCH` one attribute, 50 clients | 96 935 | 96 935 | — |
| `PATCH`, 1 client | 44 851 | 44 851 | — |
| batch update, 20 per request | 9 929 | **198 580** | **2.0×** |
| merge (`PATCH /entities/{id}`), 50 clients | 72 101 | 72 101 | — |
| create one entity | 56 708 | 56 708 | — |
| batch create, 20 per request | 6 033 | **120 660** | **2.1×** |
| delete one entity | 119 462 | 119 462 | — |
| batch delete, 20 per request | 23 415 | **468 300** | **3.9×** |

*(2026-12-04, libmicrohttpd, `corDB` on disk (`--dbDir`, the durable configuration), PGO release,
coraine `main` `46c2a0ad` - the conditions in ["Every scenario, 2026-12-05"](#every-scenario-2026-12-05). Deletes are measured against a store of 40 000 entities, refilled
before every repeat - a delete consumes what it measures.)*

Batching is worth two to four times per entity: one HTTP request, one
URL-parameter parse, one `@context` resolution and one lock acquisition amortised
over twenty instead of paid twenty times. (libmicrohttpd: a batch is handed to a
worker; on the built-in server it is a coroutine - above.)

#### Every scenario, 2026-12-05

Every `perfRun.sh` scenario on all four builds, one core, medians of three runs, requests/s. The last
two columns compare with the tables these replaced (2026-11-19, `main` `ae9645b4`, MongoDB 8.2 - in the
[history](performance.md)):

| One core | libmicrohttpd, `corDB` | `corHttp`, `corDB` | libmicrohttpd, `mongoc` | `corHttp`, `mongoc` | libmicrohttpd, `corDB`: vs 11-19 | libmicrohttpd, `mongoc`: vs 11-19 (MongoDB 8.2) |
|---|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 80 191 | 77 692 | 19 367 | 17 268 | -5.2 % | -5.5 % |
| query, 20 entities | 13 991 | 14 029 | 7 151 | 6 800 | +0.1 % | -1.3 % |
| query, 100 entities | 3 075 | 3 116 | 1 564 | 1 556 | -1.6 % | -1.1 % |
| query, 20 entities, 200 connections | 13 847 | 13 899 | 7 215 | 6 271 | -0.9 % | -3.2 % |
| retrieve | 93 585 | 87 134 | 22 936 | 19 343 | -4.1 % | -1.6 % |
| PATCH, 1 connection | 44 851 | 45 292 | 6 197 | 6 224 | -8.2 % | +25.6 % |
| PATCH, 50 connections | 96 935 | 88 392 | 13 784 | 12 320 | -4.5 % | -3.5 % |
| create | 56 708 | 55 220 | 23 151 | 18 577 | -5.4 % | -1.5 % |
| create, 1 connection | 33 417 | 34 917 | 10 451 | 10 668 | -1.8 % | +15.5 % |
| merge | 72 101 | 69 894 | 16 280 | 14 555 | -5.3 % | -1.4 % |
| delete | 119 462 | 102 677 | 19 630 | 16 551 | -8.0 % | -1.8 % |
| batch update (20) | 9 929 | 11 244 | 2 177 | 2 288 | -2.1 % | -2.8 % |
| batch create (20) | 6 033 | 6 787 | 6 506 | 6 263 | -1.4 % | -3.3 % |
| batch delete (20) | 23 415 | 30 901 | 8 339 | 8 328 | -0.8 % | +2.8 % |
| PATCH, 1 subscriber | 21 220 | 40 650 | 8 182 | 8 110 | -4.6 % | -2.4 % |
| PATCH, ~210 subscriptions | 19 957 | 36 642 | 7 794 | 7 754 | -5.9 % | -1.8 % |
| PATCH, 10 subscribers (10 notifications a PATCH) | 2 910 | 6 211 | 3 298 | 3 169 | — | — |

`corHttp` sends notifications at about twice libmicrohttpd's rate (PATCH, 1 subscriber), as before.
Against 11-19, libmicrohttpd + `corDB` is lower on every scenario but one: +0.1 % to -8.2 %, the
median -4.3 %; core scaling (below) -2.5 % on one core and -4.7 % on eight. The two dates are two weeks
apart and not an A/B: a difference this even, reads and writes alike, is either the machine's state or
something every request pays. On `mongoc`, where MongoDB does most of the work, PATCH with one connection
gained 26 % and create with one connection 15 % ([MongoDB 9.0 against 8.2](#mongodb-90-against-82)); the
rest is -5.5 % to +2.8 %.

| | |
|---|---|
| Source | coraine `main` `46c2a0ad` (main `8b881a4d` + the CPU log of `perfRun.sh`), every library at its `main` |
| Builds | `make pgo PGO_RESTORE_DEBUG=0` + `make install_pgo`, once with libmicrohttpd and once with `COR_HTTP_SERVER=builtin`, each trained by `pgoTrain.sh` |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states **deep**; no browser running |
| Load | `perfRun.sh`, `PERF_BROKER_CORES=1` (the broker on CPU 0), 5 s x 3 per scenario, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` (those scenarios not reported); `--httpLoops 1` on `corHttp` |
| Store | `corDB` on disk (`--dbDir`, the default `--dbSync`); `mongoc` against MongoDB 9.0.8 (`mongo:9.0`) in a container on the host network, `--cpuset-cpus 1-7`, `PERF_RESERVED_CORES=7`, the load generator on CPUs 8-15 |
| Runs | 2026-12-04 23:00 - 12-05 06:26: libmicrohttpd `corDB`, then `mongoc`, then `corHttp` `corDB`, then `mongoc`; each run waited for the load average to drop below 1.5 |

**Core scaling** (`coreScale.sh`: `limit=20` queries on its own fixture, libmicrohttpd, `corDB` in RAM,
2026-12-05): 16 872 requests/s on one physical core, 30 850 on two, 55 783 on four,
97 476 on eight - 5.8 times one core's rate on eight.

### What the database costs, before (2026-12-05; the corDB-on-disk eight-core columns 2026-12-06)


Every figure above pins the *broker* to one core and lets the database have the
rest of the machine. That is the right way to measure a broker core, and it
quietly assumes a database that is never the limit. Here is the price of that
assumption.

**Cores of *deployment* behind one saturated broker core** — the CPU both processes used, measured
(`perfRun.sh` with `PERF_CPU_LOG`: the broker's from `/proc`, mongod's from its container's cgroup),
not assumed:

| | `corDB` | `mongoc` | of which mongod |
|---|---:|---:|---:|
| query, `limit=20` | **1.00** | 1.64 | 0.64 |
| `GET /entities/{id}` | **1.00** | 1.70 | 0.70 |
| `PATCH` | **1.00** | 2.70 | 1.70 |
| merge | **1.00** | 2.68 | 1.68 |
| batch update (20) | **1.00** | 3.21 | 2.21 |

*(The one-core `mongoc` runs of ["Every scenario, 2026-12-05"](#every-scenario-2026-12-05), libmicrohttpd, MongoDB
9.0.8 with seven cores of its own; the median of three runs. The broker's core was busy 99.7-99.9 % in
every one.)*

**And the sweep that answers "how much does MongoDB need in order not to be the
bottleneck?"** — broker fixed at one core, mongod's core budget narrowed with
the container's cpuset (`docker update --cpuset-cpus`), requests/s and the cores mongod used:

| mongod cores | query | `GET /entities/{id}` | `PATCH` | batch update (20) | mongod busy: query / PATCH / batch |
|---:|---:|---:|---:|---:|---:|
| 1 | 7 384 | 26 351 | 11 329 | 1 419 | 0.50 / 1.00 / 0.99 |
| 2 | 7 244 | 23 947 | 13 779 | 2 217 | 0.54 / 1.50 / 1.93 |
| 3 | 7 217 | 24 621 | 13 797 | 2 194 | 0.57 / 1.56 / 2.05 |
| 4 | 7 388 | 23 049 | 14 029 | 2 275 | 0.61 / 1.64 / 2.18 |
| 5 | 7 007 | 23 461 | 14 204 | 2 208 | 0.59 / 1.70 / 2.14 |
| 6 | 7 294 | 23 475 | 13 974 | 2 195 | 0.61 / 1.70 / 2.18 |
| 7 | 7 151 | 22 936 | 13 784 | 2 177 | 0.64 / 1.70 / 2.21 |

*(2026-12-05 02:43-04:30, one run per row; the row of 7 is the median of the three one-core runs above.)*

**Reads need less than one mongod core. Writes need two** - a PATCH gets 11 329 a second
with one, ~13 800-14 200 with two or more, and a batch update 1 419 against ~2 200: three cores of
machine to do what `corDB` does on one, and the broker's core then serves a seventh of `corDB`'s PATCHes.

#### One machine, eight cores, shared by everything

**Requests/s:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 49 226 | 27 938 | 152 661 | 94 967 | 228 096 | 6 344 | 4 979 |
| create, 1 connection | 9 214 | 8 688 | 29 441 | 22 920 | 31 933 | 4 741 | 1 127 |
| batch create (20) | 12 380 | 2 481 | 23 160 | 8 322 | 52 449 | 3 751 | 1 717 |
| merge | 31 497 | 22 140 | 102 449 | 75 307 | 131 597 | 6 238 | 5 203 |
| `PATCH` | 25 570 | 16 044 | 157 596 | 124 983 | 192 536 | 6 384 | 5 472 |
| `PATCH`, 1 connection | 5 711 | 4 401 | 37 360 | 35 226 | 38 512 | 3 984 | 1 038 |
| batch update (20) | 3 758 | 2 964 | 38 292 | 21 638 | 42 688 | 2 460 | 2 147 |
| `DELETE` | 34 348 | 28 135 | 217 486 | 191 476 | 226 780 | 19 627 | 9 241 |
| batch delete (20) | 7 893 | 6 822 | 89 551 | 59 249 | 114 054 | 3 184 | 2 723 |
| `GET /entities/{id}` | 68 009 | 66 936 | 475 175 | 451 267 | 470 034 | 32 333 | 32 160 |
| query, `limit=20` | 25 991 | 24 975 | 86 197 | 85 160 | 85 913 | 5 580 | 5 574 |

**Latency, p50 / p95 / p99, ms:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 0.95 / 1.38 / 2.42 | 1.42 / 12.3 / 23.0 | 0.25 / 1.67 / 2.15 | 0.44 / 2.00 / 17.3 | 0.21 / 0.34 / 0.53 | 7.09 / 13.8 / 18.3 | 9.46 / 20.1 / 25.6 |
| create, 1 connection | 0.10 / 0.15 / 0.19 | 0.11 / 0.14 / 0.17 | 0.03 / 0.04 / 0.73 | 0.04 / 0.06 / 0.80 | 0.03 / 0.03 / 0.04 | 0.20 / 0.29 / 0.32 | 0.85 / 1.10 / 1.16 |
| batch create (20) | 3.57 / 9.73 / 30.4 | 16.8 / 66.7 / 90.8 | 2.10 / 4.35 / 6.04 | 4.11 / 11.8 / 70.0 | 0.82 / 1.68 / 2.75 | 12.1 / 24.3 / 32.6 | 27.6 / 50.6 / 68.1 |
| merge | 1.51 / 1.93 / 2.22 | 2.16 / 3.31 / 3.86 | 0.48 / 0.76 / 0.88 | 0.60 / 1.13 / 1.35 | 0.37 / 0.57 / 0.67 | 7.52 / 12.1 / 15.6 | 9.10 / 17.1 / 23.3 |
| `PATCH` | 1.87 / 2.32 / 2.62 | 2.89 / 4.92 / 5.89 | 0.29 / 0.53 / 0.64 | 0.36 / 0.68 / 0.84 | 0.25 / 0.39 / 0.45 | 7.34 / 12.0 / 15.6 | 8.66 / 16.4 / 22.7 |
| `PATCH`, 1 connection | 0.16 / 0.20 / 0.24 | 0.22 / 0.26 / 0.30 | 0.02 / 0.03 / 0.03 | 0.03 / 0.03 / 0.04 | 0.02 / 0.03 / 0.03 | 0.24 / 0.27 / 0.34 | 0.97 / 1.03 / 1.16 |
| batch update (20) | 12.6 / 15.5 / 17.2 | 16.1 / 22.6 / 26.1 | 1.19 / 1.75 / 2.26 | 2.11 / 3.09 / 4.04 | 1.10 / 1.32 / 1.54 | 18.6 / 32.1 / 40.1 | 21.2 / 39.6 / 50.9 |
| `DELETE` | 1.37 / 1.77 / 2.42 | 1.71 / 2.70 / 3.37 | 0.20 / 0.33 / 0.39 | 0.22 / 0.36 / 0.43 | 0.16 / 0.35 / 0.43 | 2.36 / 3.83 / 5.20 | 5.14 / 8.82 / 10.3 |
| batch delete (20) | 5.60 / 9.86 / 13.1 | 6.66 / 11.6 / 14.9 | 0.48 / 0.68 / 0.81 | 0.76 / 0.97 / 1.10 | 0.36 / 0.55 / 0.69 | 14.1 / 26.1 / 33.3 | 16.2 / 32.6 / 42.1 |
| `GET /entities/{id}` | 0.66 / 1.29 / 1.67 | 0.67 / 1.28 / 1.67 | 0.10 / 0.14 / 0.21 | 0.10 / 0.15 / 0.18 | 0.10 / 0.15 / 0.99 | 1.45 / 2.63 / 3.77 | 1.46 / 2.64 / 3.75 |
| query, `limit=20` | 1.77 / 2.90 / 3.52 | 1.83 / 3.10 / 3.87 | 0.40 / 0.93 / 0.96 | 0.60 / 0.84 / 0.88 | 0.56 / 0.84 / 0.87 | 8.21 / 15.3 / 19.6 | 8.17 / 15.1 / 18.5 |

Eight physical cores for the whole deployment - the broker, and the databases it needs (mongod 9.0.8 and
PostgreSQL 16.14 + TimescaleDB 2.29.2 as containers on the host network - no port mapping - pinned to the
same cores); the load generator on the other eight, standing in for clients. 50 connections unless said,
median of 3 × 5 s, `test/perf/perfRun.sh`, AMD Ryzen 9 8940HX, 2026-12-05 00:39-02:40, one run per
column, in the order of the columns - the two corDB-on-disk columns 2026-12-06 01:33-02:06, coraine 0.9.1
with batch update's entities read at once and corDB copying them under its lock (`perf/batch-one-read`,
`SEAMWARE-cor/corDB#59`), their `--dbDir` in a directory the
desktop's file indexer skips ([A desktop's file indexer reads corDB's snapshots](#a-desktops-file-indexer-reads-cordbs-snapshots)).
coraine `main` `46c2a0ad`, a PGO release with libmicrohttpd; the
history in TimescaleDB written by 8 writers (`--troeWriters 8`); corDB on disk with `--dbDir`, its log
memory-mapped: a write's record is in the kernel before the response, so a broker that dies loses nothing
it acknowledged, and a machine that dies at most the last 100 ms - MongoDB's default. Orion-LD
1.15.0-next (`5665658a`), its release build (`-O3`), `-mongocOnly`, against the same mongod; with
`-troe`, against the same PostgreSQL. The scenarios that wrote history wrote it: 2 407 146 rows in
coraine's TimescaleDB database after its last scenario, 519 856 in Orion-LD's.

**Where the eight cores went**, coraine + MongoDB, broker + mongod, in cores: query, `limit=20`
5.1 + 2.9; `GET /entities/{id}` 4.7 + 3.1; `PATCH` 3.3 + 4.7; batch update (20) 2.5 + 5.4 - on the writes
MongoDB takes more of the machine than the broker.

- **History is where it shows.** In a database server it costs a write 6-80 % (coraine +
  MongoDB + TimescaleDB: create 49 226 → 27 938, batch create (20)
  12 380 → 2 481; Orion-LD + PostgreSQL 13-76 %); in corDB
  6-64 %, and coraine with corDB and its history outruns MongoDB without any on every write
  but batch create (20) - and MongoDB + TimescaleDB 2.6-8.7×.
- **Against Orion-LD with its history**: coraine with corDB and its history is 4.8-34× on every row,
  reads included.
- **Persistence costs little:** ramDB, no disk at all, is 1.0-1.5× corDB on disk; 2.3× on batch
  create, which grows the store fastest and so snapshots most.
- **Reads** do not touch history in any configuration. corDB answers a retrieve
  7.0× MongoDB's rate, 475 175 a second at a p99 of 0.21 ms.
- **The tails of a write** follow the throughput: p99 of a batch update 4.04 ms (corDB + history)
  against 26.1 ms (MongoDB + TimescaleDB).

### NGSIv2 against Orion before (2026-12-11, coraine `661146f1`, corNgsiV2 `0344ede`; the same script and conditions)

Requests per second (p50 latency in µs), over HTTP:

| | orion | orion-nomutex | coraine-mongo | coraine-corDB |
|---|---:|---:|---:|---:|
| `byId`, 1 connection | 2 580 (379) | 2 567 (382) | 13 242 (73) | 33 428 (27) |
| `byIdKv`, 1 | 2 573 (382) | 2 569 (382) | 12 849 (75) | 34 574 (26) |
| `attr`, 1 | 2 636 (373) | 2 657 (371) | 13 358 (72) | 30 425 (31) |
| `type`, 1 | 1 370 (722) | 1 362 (726) | 4 661 (206) | 12 428 (77) |
| `q`, 1 | 721 (1 375) | 706 (1 405) | 1 485 (660) | 4 953 (199) |
| `byId`, 16 connections | 2 757 (5 756) | 8 543 (1 806) | 44 083 (344) | 221 211 (63) |
| `byIdKv`, 16 | 2 723 (5 817) | 8 516 (1 801) | 43 916 (347) | 221 524 (64) |
| `attr`, 16 | 2 753 (5 746) | 8 717 (1 762) | 45 925 (330) | 236 515 (58) |
| `type`, 16 | 1 632 (9 652) | 5 165 (3 014) | 18 630 (810) | 66 413 (229) |
| `q`, 16 | 767 (20 691) | 2 787 (5 391) | 5 173 (3 048) | 24 410 (645) |

coraine over cor://, the same requests:

| | coraine-mongo | coraine-corDB |
|---|---:|---:|
| `byId`, 1 connection | 17 988 (54) | 42 013 (23) |
| `byIdKv`, 1 | 18 268 (53) | 54 977 (17) |
| `attr`, 1 | 20 725 (46) | 58 177 (16) |
| `type`, 1 | 5 558 (177) | 13 192 (76) |
| `q`, 1 | 1 610 (616) | 5 280 (186) |
| `byId`, 16 connections | 60 759 (256) | 312 370 (40) |
| `byIdKv`, 16 | 60 371 (258) | 328 511 (38) |
| `attr`, 16 | 62 318 (250) | 357 535 (36) |
| `type`, 16 | 20 712 (748) | 62 388 (192) |
| `q`, 16 | 5 278 (2 923) | 20 161 (608) |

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

## 2026-12-06 - 0.9.0/0.9.1: Service Execution, authorization, the gateways and the footprint measured again

Service Execution (setups 1-3 and 4 on MongoDB 2026-12-05, 4 on corDB 2026-12-06), the one-sitting
authorization run (2026-12-06), the decision in the broker or a gateway, and the connector's footprint
(2026-12-05) measured again on 0.9.0's code and 0.9.1 - the conditions in
[Performance and footprint](../performance.md). The tables they replaced, as they stood:

#### Service Execution before (2026-11-18)

**Setup 1 - one broker, one core:**

| one core | corDB | | | MongoDB + TimescaleDB | | |
|---|---:|---:|---:|---:|---:|---:|
| | **per core** | p50 | p99 | rate | p50 | p99 |
| **service**, 16 clients | **59 900 /s** | 0.25 ms | 1.4 ms | 5 900 /s | 2.7 ms | 5.1 ms |
| service, 64 | 59 700 /s | 1.0 ms | 2.9 ms | 6 100 /s | 10.4 ms | 17.1 ms |
| service, 256 | 58 300 /s | 4.2 ms | 9.1 ms | 5 900 /s | 42.8 ms | 51.7 ms |
| **action**, 16 clients | **43 000 /s** | 0.35 ms | 2.0 ms | 2 360 /s | 6.7 ms | 9.0 ms |
| action, 64 | 42 100 /s | 1.4 ms | 3.5 ms | 2 340 /s | 26.9 ms | 34.3 ms |
| action, 256 | 42 000 /s | 5.7 ms | 12.8 ms | ~2 300 /s | 108 ms | 130 ms |

On MongoDB the broker does not fill its core (0.6-0.9 of it): MongoDB and TimescaleDB set the pace, and
their CPU is not counted here (setups 3 and 4 count it).

**Setups 2-4 - two brokers, one core each.** Rate, and per core of the pair:

| | **2** corDB, cor:// | | **4** corDB, HTTP | | **4** corDB, HTTP, A with 8 workers | | **3** MongoDB, cor:// | | **4** MongoDB, HTTP | |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| | rate | per core | rate | per core | rate | per core | rate | per core | rate | per core |
| **service**, 16 clients | **18 750 /s** | 15 600 | 16 970 /s | 12 200 | **27 000 /s** | 14 300 | 4 540 /s | 2 660 | 4 580 /s | 2 570 |
| service, 64 | 18 900 /s | 15 400 | 16 300 /s | 12 200 | 29 200 /s | 15 500 | 4 700 /s | 2 750 | 4 500 /s | 2 550 |
| service, 256 | 19 150 /s | 15 300 | 16 600 /s | 12 000 | 30 500 /s | 15 900 | 4 710 /s | 2 840 | 4 520 /s | 2 540 |
| **action**, 16 clients | **12 100 /s** | 7 450 | 5 960 /s | 4 970 | **13 000 /s** | 7 780 | 1 870 /s | 1 390 | 1 870 /s | 1 290 |
| action, 64 | 11 900 /s | 7 460 | 4 810 /s | 4 130 | 11 800 /s | 7 430 | 1 810 /s | 1 350 | 1 120 /s | 1 150 |
| action, 256 | 11 800 /s | 7 360 | 4 600 /s | 3 950 | 11 600 /s | 7 500 | 1 800 /s | 1 340 | 1 080 /s | 1 120 |

| latency (p50 / p99) | 2 corDB, cor:// | 4 corDB, HTTP | 4 HTTP, 8 workers | 3 MongoDB, cor:// | 4 MongoDB, HTTP |
|---|---|---|---|---|---|
| service, 16 clients | 0.82 / 4.1 ms | 0.93 / 3.5 ms | 0.54 / 2.4 ms | 3.4 / 6.8 ms | 3.3 / 6.8 ms |
| action (the 202), 16 clients | 1.3 / 3.9 ms | 1.1 / 76 ms | 0.73 / 164 ms | 8.4 / 12.8 ms | 8.4 / 12.2 ms |
| the drain after a 10 s run, actions, 16 / 256 clients | 0.01 / 0.01 s | 12.4 / 22.6 s | 4.6 / 8.3 s | 0.02 / 0.3 s | 0.02 / 9.1 s |
| the database servers' CPU (cores), service / action | - | - | - | 4.0 / 2.8 | 4.0 / 2.8 |

- **cor:// is the faster link, and keeps up**: an action is completed on A as fast as A accepts it (the
  drain stays at milliseconds). Over HTTP the reports fall behind: A accepts the actions faster than B's
  reports come in, and they complete up to 22 s after the last one was accepted - the rate above counts the
  completions, not the 202s.
- **Over HTTP A needs workers.** corDB on one core gives a broker one worker (`--connectionPoolSize 0`: a
  store that never waits); A's invocations wait for B, and B's reports wait for A's one worker. With 8
  (`--connectionPoolSize 8`) HTTP passes cor:// for services (30 500/s against 19 150/s - on the HTTP client
  side many requests are in flight at once, on cor:// one connection carries them) and equals it for actions.
- **Two brokers cost** a quarter of setup 1 per core for services (15 600 against 59 900) and a sixth for
  actions (7 450 against 43 000): each call crosses a transport twice, and an action's reports a third time.
- **On MongoDB the database is the bottleneck**: four of the machine's cores in mongod and the TimescaleDB
  server for 4 600 services a second - more than both brokers together.

*(2026-11-18 22:57-23:40, release `-O2` (no PGO), coraine `fe7019c7` (#589) with corNgsild#127, libmicrohttpd
1.0.10 with the stack's two patches, MongoDB 4.4.30 (the `mongo:4.4` container) and PostgreSQL 18.6 +
TimescaleDB 2.25.1 on the same machine (not pinned - on the load generator's cores); A on CPU 0, B on CPU 1, wrk (8 threads) on 2-15; medians of 3
runs of 10 s, each from empty stores; `test/perf/sePerf.sh` (setup 1) and `test/perf/sePerf2.sh` (2-4).
Machine as in "Profile-guided".)*

#### Security off and on, one sitting, before (2026-10-13 18:06-20:36, release `-O2`, coraine `main` `c44d4b4e`)

| requests/s | none (median of 3) | the 3 none runs | `token` | `p1` | `p10` | `p20` | `n2` | `n10` | `n20` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `query_c50` | 11 447 | -0.7 .. +1.7 % | 11 401 (-0.4 %) | 11 451 (+0.0 %) | 11 296 (-1.3 %) | 11 327 (-1.0 %) | 10 399 (-9.2 %) | 10 322 (-9.8 %) | 10 219 (-10.7 %) |
| `query_c200` | 11 346 | -1.5 .. +1.0 % | 11 336 (-0.1 %) | 11 244 (-0.9 %) | 11 190 (-1.4 %) | 11 229 (-1.0 %) | 10 367 (-8.6 %) | 10 347 (-8.8 %) | 10 150 (-10.5 %) |
| `query_l1_c50` | 79 029 | -2.9 .. +1.9 % | 77 726 (-1.6 %) | 75 136 (-4.9 %) | 74 059 (-6.3 %) | 74 800 (-5.4 %) | 71 065 (-10.1 %) | 71 141 (-10.0 %) | 70 611 (-10.7 %) |
| `query_l100_c50` | 2 476 | -16.4 .. +0.3 % | 2 511 (+1.4 %) | 2 492 (+0.6 %) | 2 483 (+0.3 %) | 2 480 (+0.2 %) | 2 284 (-7.8 %) | 2 273 (-8.2 %) | 2 235 (-9.7 %) |
| `retrieve_c50` | 89 975 | -3.8 .. +1.4 % | 86 909 (-3.4 %) | 85 018 (-5.5 %) | 83 954 (-6.7 %) | 84 864 (-5.7 %) | 80 203 (-10.9 %) | 80 372 (-10.7 %) | 81 253 (-9.7 %) |
| `patch_c50` | 110 348 | -0.3 .. +2.4 % | 108 029 (-2.1 %) | 103 062 (-6.6 %) | 100 993 (-8.5 %) | 100 970 (-8.5 %) | 95 376 (-13.6 %) | 96 704 (-12.4 %) | 95 327 (-13.6 %) |
| `patch_c1` | 49 268 | -1.8 .. +1.1 % | 49 289 (+0.0 %) | 47 025 (-4.6 %) | 42 663 (-13.4 %) | 46 712 (-5.2 %) | 45 940 (-6.8 %) | 43 825 (-11.0 %) | 46 799 (-5.0 %) |
| `batch20_c50` | 11 183 | -8.7 .. +0.2 % | 11 171 (-0.1 %) | 10 915 (-2.4 %) | 10 824 (-3.2 %) | 10 767 (-3.7 %) | 9 955 (-11.0 %) | 9 686 (-13.4 %) | 9 625 (-13.9 %) |
| `create_c50` | 66 576 | -0.1 .. +0.1 % | 64 317 (-3.4 %) | 63 047 (-5.3 %) | 60 138 (-9.7 %) | 60 310 (-9.4 %) | 60 890 (-8.5 %) | 59 892 (-10.0 %) | 59 526 (-10.6 %) |
| `create_c1` | 36 350 | -0.4 .. +2.0 % | 35 576 (-2.1 %) | 34 637 (-4.7 %) | 33 646 (-7.4 %) | 33 390 (-8.1 %) | 32 962 (-9.3 %) | 33 240 (-8.6 %) | 33 590 (-7.6 %) |
| `batch20create_c50` | 7 807 | -0.3 .. +0.7 % | 7 623 (-2.4 %) | 7 713 (-1.2 %) | 7 622 (-2.4 %) | 7 545 (-3.4 %) | 7 235 (-7.3 %) | 7 145 (-8.5 %) | 7 109 (-8.9 %) |
| `merge_c50` | 79 120 | -1.2 .. +3.1 % | 77 533 (-2.0 %) | 76 722 (-3.0 %) | 76 827 (-2.9 %) | 75 312 (-4.8 %) | 73 515 (-7.1 %) | 71 459 (-9.7 %) | 71 848 (-9.2 %) |
| `delete_c50` | 129 156 | -0.2 .. +1.3 % | 125 729 (-2.7 %) | 121 446 (-6.0 %) | 116 133 (-10.1 %) | 113 273 (-12.3 %) | 113 234 (-12.3 %) | 111 476 (-13.7 %) | 105 177 (-18.6 %) |
| `batch20delete_c50` | 25 300 | -2.3 .. +0.5 % | 24 811 (-1.9 %) | 24 481 (-3.2 %) | 24 688 (-2.4 %) | 24 604 (-2.8 %) | 21 532 (-14.9 %) | 20 958 (-17.2 %) | 20 449 (-19.2 %) |
| `patch_subs_c50` | 22 323 | -0.7 .. +1.3 % | 21 977 (-1.5 %) | 21 907 (-1.9 %) | 21 604 (-3.2 %) | 21 519 (-3.6 %) | 21 000 (-5.9 %) | 21 067 (-5.6 %) | 21 014 (-5.9 %) |
| `patch_manysubs_c50` | 20 858 | -0.2 .. +2.0 % | 20 794 (-0.3 %) | 20 520 (-1.6 %) | 20 447 (-2.0 %) | 20 018 (-4.0 %) | 20 136 (-3.5 %) | 19 941 (-4.4 %) | 19 924 (-4.5 %) |
| `patch_10subs_c50` | 2 995 | -0.1 .. +1.2 % | 2 919 (-2.5 %) | 2 967 (-0.9 %) | 2 993 (-0.1 %) | 2 979 (-0.5 %) | 2 938 (-1.9 %) | 2 910 (-2.8 %) | 2 912 (-2.8 %) |
| `rare_l20_c50` | 8 045 | -1.3 .. +0.6 % | 7 889 (-1.9 %) | 7 996 (-0.6 %) | 7 954 (-1.1 %) | 7 905 (-1.7 %) | 7 545 (-6.2 %) | 7 443 (-7.5 %) | 7 369 (-8.4 %) |
| `rare_l100_c50` | 1 764 | -0.2 .. +0.5 % | 1 726 (-2.2 %) | 1 773 (+0.5 %) | 1 766 (+0.1 %) | 1 759 (-0.3 %) | 1 661 (-5.8 %) | 1 647 (-6.6 %) | 1 627 (-7.8 %) |
| `rare_l20_o500_c50` | 561 | -0.9 .. +1.4 % | 549 (-2.1 %) | 551 (-1.8 %) | 563 (+0.4 %) | 554 (-1.2 %) | 567 (+1.1 %) | 555 (-1.1 %) | 533 (-5.0 %) |
| `big_r1_l20_c50` | 8 097 | -0.9 .. +0.5 % | 8 052 (-0.6 %) | 7 916 (-2.2 %) | 8 029 (-0.8 %) | 7 944 (-1.9 %) | 7 579 (-6.4 %) | 7 522 (-7.1 %) | 7 419 (-8.4 %) |
| `big_r1_l20_o1000_c50` | 146 | -4.8 .. +1.4 % | 145 (-0.7 %) | 148 (+1.4 %) | 147 (+0.7 %) | 146 (+0.0 %) | 146 (+0.0 %) | 145 (-0.7 %) | 144 (-1.4 %) |
| `big_r01_l20_c50` | 2 427 | -6.6 .. +0.0 % | 2 413 (-0.6 %) | 2 413 (-0.6 %) | 2 387 (-1.6 %) | 2 435 (+0.3 %) | 2 368 (-2.4 %) | 2 357 (-2.9 %) | 2 371 (-2.3 %) |
| `big_r01_l20_o200_c50` | 49 | +0.0 .. +4.1 % | 50 (+2.0 %) | 50 (+2.0 %) | 50 (+2.0 %) | 49 (+0.0 %) | 49 (+0.0 %) | 50 (+2.0 %) | 50 (+2.0 %) |

| µs per request, added to none's | none | `token` | `p1` | `p10` | `p20` | `n2` | `n10` | `n20` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `patch_c50` | 9.06 | +0.19 | +0.64 | +0.84 | +0.84 | +1.42 | +1.28 | +1.43 |
| `merge_c50` | 12.64 | +0.26 | +0.40 | +0.38 | +0.64 | +0.96 | +1.36 | +1.28 |
| `retrieve_c50` | 11.11 | +0.39 | +0.65 | +0.80 | +0.67 | +1.35 | +1.33 | +1.19 |
| `query_l1_c50` - 1 entity | 12.65 | +0.21 | +0.66 | +0.85 | +0.72 | +1.42 | +1.40 | +1.51 |
| `create_c50` | 15.02 | +0.53 | +0.84 | +1.61 | +1.56 | +1.40 | +1.68 | +1.78 |
| `query_c50` - 20 entities | 87.36 | +0.35 | -0.03 | +1.17 | +0.93 | +8.80 | +9.52 | +10.50 |
| `batch20_c50` - 20 entries | 89.42 | +0.10 | +2.20 | +2.97 | +3.45 | +11.03 | +13.82 | +14.47 |
| `query_l100_c50` - 100 entities | 403.88 | -5.63 | -2.59 | -1.14 | -0.65 | +33.95 | +36.07 | +43.55 |

- **Receiving the token**: +0.2-0.5 µs per request (`token`; `patch_c50` -2.1 %, `retrieve_c50` -3.4 %). On
  libmicrohttpd without the header patch it was ~1.0 µs (run 2 below: -10.2 %).
- **Per request (`pN`)**: +0.4-0.9 µs on a one-entity request at 1, 10 and 20 policies, the token's
  reception included - `patch_c50` -6.6 / -8.5 / -8.5 %, `retrieve_c50` -5.5 / -6.7 / -5.7 %, `merge_c50`
  -3.0 / -2.9 / -4.8 %, `query_l1_c50` -4.9 / -6.3 / -5.4 %; `create_c50` +0.8-1.6 µs (-5.3 / -9.7 / -9.4 %).
  From 10 policies to 20 adds nothing measurable but on the deletes (below): an `other<K>` is not evaluated
  for a request of another type.
  A request that carries more work - a 20-entity page, a batch, a deep page - pays the same per request:
  `query_c50` 0 to -1.3 %, `batch20_c50` -2.4 to -3.7 %.
- **On the entity (`nN`)**: +1.0-1.5 µs on a one-entity request (`patch_c50` -13.6 / -12.4 / -13.6 %,
  `retrieve_c50` -10.9 / -10.7 / -9.7 %, `merge_c50` -7.1 / -9.7 / -9.2 %), and **0.3-0.7 µs for each further
  entity**: a 20-entity page +8.8-10.5 µs (`query_c50` -9.2 to -10.7 %), 100 entities +34-44 µs
  (`query_l100_c50` -7.8 to -9.7 %), a 20-entry batch update +11.0-14.5 µs (`batch20_c50` -11.0 to -13.9 %) -
  each entry's stored types read before its write. `batch20delete_c50` -14.9 / -17.2 / -19.2 %. 2, 10 or 20
  policies: within 3.0 points of each other on every scenario but `delete_c50` (6.2), `rare_l20_o500_c50`
  (6.1), `patch_c1` (6.0) and `batch20delete_c50` (4.3).
- **Deletes grow with the policies**, per request and on the entity: `delete_c50` -6.0 / -10.1 / -12.3 % at
  `p1` / `p10` / `p20`, -12.3 / -13.7 / -18.6 % at `n2` / `n10` / `n20`; `batch20delete_c50` on the entity
  (above). Not looked into.
- **Notifications**: per request, a notification is not decided - `patch_subs_c50` -1.9 / -3.2 / -3.6 %, the
  PATCH's own decision. On the entity each is decided for its subscription's owner: `patch_subs_c50` -5.6 to
  -5.9 %, `patch_manysubs_c50` -3.5 to -4.5 %, `patch_10subs_c50` (ten per PATCH) -1.9 to -2.8 %.
- **Latency**, `patch_c50` p50 / p99: none 421-431 / 469-493 µs, `pN` 460-471 / 517-540 µs, `nN` 491-499 /
  550-580 µs.
- **The control**: the three no-auth runs are within -3.8 to +3.1 % of their median on every scenario but five,
  where one of them is off: `batch20_c50` (the first, -8.7 %), `query_l100_c50` (the third, -16.4 %),
  `big_r01_l20_c50` (the first, -6.6 %), `big_r1_l20_o1000_c50` (the first, -4.8 %), `big_r01_l20_o200_c50`
  (49 / 49 / 51 requests/s). The median leaves each out.
  `patch_c1`'s -13.4 % at `p10` (-4.6 % at `p1`, -5.2 % at `p20`) and -11.0 % at `n10` (-6.8 / -5.0 %) are the
  single-connection spread
  ([Latency depends on how deep the CPU sleeps](../performance.md#latency-depends-on-how-deep-the-cpu-sleeps)).
- **Against the sections below** (the same harness, libmicrohttpd without the header patch, before the decision
  skips of [A decision skips what it already knows](../performance.md#a-decision-skips-what-it-already-knows)): `patch_c50` at
  `p20` -14.0 % (run 2) -> -8.5 %, at `n20` -19.9 % ([the stored types alone](../performance.md#the-stored-entitys-types-alone-dbdriverentitytypes)) -> -13.6 %.

#### The decision in the broker or in a gateway, before (2026-10-14)

**Placement** (`test/perf/gatewayCompare.sh`): the broker on physical core 0, APISIX - one nginx worker - on core
1, OPA - `GOMAXPROCS=1` - on core 2, and the load generator on cores 3-15, in **every** configuration
(`PERF_RESERVED_CORES=2`), so that the load is the same whether a gateway runs or not. APISIX's
`client_body_buffer_size` is `1m` (below). AMD Ryzen 9 8940HX, 16 cores / 32 threads; coraine main of
2026-10-13 (release build, corDB in RAM, `--troe none`), libmicrohttpd 1.0.10; 2026-10-14, Chrome closed.

#### Requests a second

`perfRun.sh`'s scenarios, the median of its repeats; the percentages against the mean of the two runs without
security (they differ by 4 % or less in 20 of the 24 scenarios; `patch_c1`, `delete_c50` and
`rare_l20_o500_c50` by 11-19 %):

| scenario | none | `--auth fdsc` | APISIX | APISIX + OPA | APISIX + ngsild-pep | none again | fdsc | APISIX | ngsild-pep | OPA |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `query_c50` | 11 293 | 11 045 | 11 142 | 2 854 | 11 051 | 11 412 | -2.7 % | -1.9 % | -2.7 % | -74.9 % |
| `query_c200` | 11 333 | 11 170 | 11 082 | 2 710 | 11 042 | 11 363 | -1.6 % | -2.3 % | -2.7 % | -76.1 % |
| `query_l1_c50` | 70 155 | 64 203 | 40 309 | 2 694 | 32 727 | 68 473 | -7.4 % | -41.8 % | -52.8 % | -96.1 % |
| `query_l100_c50` | 2 453 | 2 469 | 2 486 | 2 312 | 2 449 | 2 496 | -0.2 % | +0.5 % | -1.0 % | -6.6 % |
| `retrieve_c50` | 78 619 | 72 615 | 36 338 | 2 890 | 34 174 | 77 761 | -7.1 % | -53.5 % | -56.3 % | -96.3 % |
| `patch_c50` | 106 194 | 98 928 | 40 724 | 2 069 | 34 185 | 110 952 | -8.9 % | -62.5 % | -68.5 % | -98.1 % |
| `patch_c1` | 44 270 | 37 388 | 18 256 | 1 668 | 16 302 | 39 555 | -10.8 % | -56.4 % | -61.1 % | -96.0 % |
| `batch20_c50` | 10 256 | 10 053 | 11 003 | 1 720 | 11 103 | 10 025 | -0.9 % | +8.5 % | +9.5 % | -83.0 % |
| `create_c50` | 57 819 | 53 374 | 37 976 | 2 780 | 28 546 | 59 612 | -9.1 % | -35.3 % | -51.4 % | -95.3 % |
| `create_c1` | 30 038 | 28 043 | 16 240 | 1 868 | 13 699 | 30 671 | -7.6 % | -46.5 % | -54.9 % | -93.8 % |
| `batch20create_c50` | 7 628 | 7 364 | 7 811 | 1 200 | 7 722 | 7 794 | -4.5 % | +1.3 % | +0.1 % | -84.4 % |
| `merge_c50` | 72 385 | 68 367 | 40 873 | 2 996 | 33 357 | 71 934 | -5.3 % | -43.4 % | -53.8 % | -95.8 % |
| `delete_c50` | 105 001 | 113 491 | 39 030 | 3 057 | 31 466 | 118 911 | +1.4 % | -65.1 % | -71.9 % | -97.3 % |
| `batch20delete_c50` | 24 659 | 23 596 | 25 042 | 2 048 | 24 255 | 24 725 | -4.4 % | +1.4 % | -1.8 % | -91.7 % |
| `patch_subs_c50` | 21 139 | 20 192 | 21 262 | 2 158 | 20 729 | 21 606 | -5.5 % | -0.5 % | -3.0 % | -89.9 % |
| `patch_manysubs_c50` | 19 968 | 18 818 | 19 336 | 2 134 | 19 808 | 20 106 | -6.1 % | -3.5 % | -1.1 % | -89.3 % |
| `patch_10subs_c50` | 2 941 | 2 805 | 2 886 | 2 077 | 2 920 | 3 003 | -5.6 % | -2.9 % | -1.7 % | -30.1 % |
| `rare_l20_c50` | 7 865 | 7 767 | 7 728 | 3 006 | 7 653 | 8 015 | -2.2 % | -2.7 % | -3.6 % | -62.1 % |
| `rare_l100_c50` | 1 713 | 1 732 | 1 726 | 1 681 | 1 732 | 1 768 | -0.5 % | -0.8 % | -0.5 % | -3.4 % |
| `rare_l20_o500_c50` | 476 | 470 | 419 | 432 | 431 | 573 | -10.4 % | -20.1 % | -17.8 % | -17.6 % |
| `big_r1_l20_c50` | 8 039 | 7 906 | 7 721 | 3 065 | 7 759 | 8 123 | -2.2 % | -4.5 % | -4.0 % | -62.1 % |
| `big_r1_l20_o1000_c50` | 144 | 146 | 118 | 135 | 127 | 149 | -0.3 % | -19.5 % | -13.3 % | -7.8 % |
| `big_r01_l20_c50` | 2 459 | 2 405 | 2 422 | 2 180 | 2 357 | 2 453 | -2.1 % | -1.4 % | -4.0 % | -11.2 % |
| `big_r01_l20_o200_c50` | 49 | 50 | 45 | 49 | 44 | 50 | +1.0 % | -9.1 % | -11.1 % | -1.0 % |

#### What a request costs each process

CPU time a request, in µs: 10 s of retrieve, then 10 s of PATCH, at 50 connections, each process's core read
from `/proc/stat` (busy ticks over requests; `<label>-cost.json`):

| configuration | retrieve: broker | APISIX | OPA | PATCH: broker | APISIX | OPA |
|---|---:|---:|---:|---:|---:|---:|
| none | 7.5 | - | - | 8.8 | - | - |
| `--auth fdsc` | 8.3 | - | - | 9.4 | - | - |
| APISIX | 7.0 | 24.9 | - | 8.8 | 25.5 | - |
| APISIX + OPA | 12.7 | 212.7 | 324.2 | 16.3 | 208.8 | 495.8 |
| APISIX + ngsild-pep | 4.6 | 29.3 | - | 7.4 | 29.3 | - |
| none again | 7.4 | - | - | 8.5 | - | - |

- **In the broker** the decision costs 0.8 µs on a retrieve and 0.6-0.9 µs on a PATCH: -5 % to -11 % of the
  requests a second on the one-entity scenarios (`delete_c50` within the spread), up to -7 % on queries and
  notifications.
- **APISIX alone** takes 25 µs a request on its core: one nginx worker carries about 40 000 requests a second,
  so every scenario the broker serves faster than that (retrieve, PATCH, create, merge, delete) is APISIX's
  number behind it, -35 % to -65 %. The scenarios slower than that (queries, batches, notifications) do not
  notice it.
- **ngsild-pep** adds 4 µs to APISIX's 25: the decision in the gateway costs about what it costs in the
  broker, plus the request's way across the FFI line. Up to -25 % against APISIX alone where APISIX is the
  limit - the most on a create, whose body the plugin hands over; within the spread elsewhere.
- **APISIX + OPA** takes 210 µs in APISIX and 320-500 µs in OPA a request: about 3 000 requests a second
  at most, -75 % to -98 % where the broker is faster than that.
- The broker's own µs a request behind a gateway (4.6-16 µs) moves with the rate it is offered: at the lower
  rates a request finds it less warm.

#### Run 1 - the request body on disk

The first run (08:14-09:50) used APISIX's default `client_body_buffer_size`. A body larger than it (8 KiB here)
goes to a temporary file, and the request takes 41 ms more: `batch20create_c50` (20 entities, 11.6 KB a
request) was 1 153 a second through APISIX, with and without a plugin (p50 41.0 ms), against 7 764 direct.
One 11.6 KB create: 0.5 ms direct, 41 ms through APISIX, 0.7 ms with `client_body_buffer_size 1m`. With
`1m` (run 3): 7 811 through APISIX, 7 722 with ngsild-pep. Every other scenario of run 1 was within the
spread of run 3. Run 2 is not used: another APISIX was listening on the same port (host networking) and took
part of the load; `gatewayCompare.sh` now refuses to start when a port it needs is in use.

#### The connector's provider side and coraine, before

| process | what it is | idle MiB | 10 000 entities MiB |
|---|---|---:|---:|
| Scorpio java-4.1.10 | the broker | 303 | 1 157 |
| PostGIS 16 | Scorpio's database | 46 | 166 |
| Trusted Issuers List 0.9.1 | which issuers may issue which credentials | 297 | 295 |
| Credentials Config Service 3.4.2 | which credentials each service takes | 365 | 364 |
| VCVerifier 6.23.1 | the token: a credential exchanged for a JWT | 14 | 14 |
| APISIX 3.17.0 (one worker) | the gateway | 31 | 32 |
| OPA 1.11.0 | the policy decision | 19 | 16 |
| odrl-pap 1.7.1 | the policies' API | 26 | 26 |
| PostgreSQL 16 | the TIL's, the CCS's and the PAP's database | 69 | 71 |
| **the connector's provider side** | 9 processes | **1 170** | **2 141** |
| **coraine** | the broker, `--auth fdsc`, `/policy` | **31** | **67** |

| | the connector's provider side | coraine |
|---|---:|---:|
| until the broker answers | 4.2 s (from `docker compose up`, images pulled) | 0.54 s |
| 10 000 entities in | 3.3 s | 0.2 s |
| the store on disk | 126 MiB (`pg_database_size`) | 8.0 MiB (`du` of `--dbDir`) |
| images, compressed (amd64) | Scorpio 281, APISIX 132, OPA 35, odrl-pap 44, VCVerifier 14, CCS 191, TIL 168, PostgreSQL 16-alpine 111, PostGIS 203 MiB | 69 MiB (`quay.io/seamware/coraine:0.5.0`) |

coraine does not do what the TIL, the CCS and VCVerifier do (rows 3-5), and the PostgreSQL of row 9 stays for
the TIL: the 31 and 67 MiB stand for the broker and its database, the gateway, OPA and the PAP, rows 1-2 and
6-8 (425 MiB idle, 1 397 MiB with the entities). Since data-space-connector 10.11.0 the CCS is disabled by
default and VCVerifier serves its API. APISIX's chart default is one nginx worker a core (`worker_processes: auto`); with one worker the
row is the smallest it can be.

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
conditions in [Every scenario, 2026-12-05](#every-scenario-2026-12-05)). The tables they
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
