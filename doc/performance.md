# Performance and footprint

Every number on this page was measured on one machine, from release builds, and
each section says how. **Measured again 2026-12-12, on the speed work of 2026-12-11** (the JSON rendering, the
JSON-LD compaction, the store's copies - [A query's page, change by change](#a-querys-page-change-by-change-2026-12-11)):
start-up, the per-core throughput of all four builds (every `perfRun.sh` scenario), the writes and what batching is
worth, the three-broker chain, core scaling, what the database costs (the cores of the deployment and how many mongod
needs) and the eight-core section with its Orion-LD columns. Every other section keeps the date it was measured on
and says it. Nothing here is a vendor estimate or a figure carried over from an earlier version. The summary table
is in the [README](https://github.com/SEAMWARE/coraine#footprint-and-speed); this is the working underneath it.
What was tried and dropped, the regressions and how they were found, and the numbers these replaced:
[history](history/performance.md).

## Where these numbers come from

One machine, and a laptop one:

| | |
|---|---|
| CPU | AMD Ryzen 9 8940HX — 16 physical cores / 32 threads, 64 MiB L3, 5.39 GHz boost |
| RAM | 60 GiB |
| OS | Ubuntu 26.04, gcc 15.2.0, x86-64 |
| Build | `CMAKE_BUILD_TYPE=Release` (`-O2`), stripped, `COR_FEATURE_ICU_COLLATION=OFF` |
| Beside it | MongoDB in a container on the host network: 9.0.8 for every section measured 2026-12-04/05 and 2026-12-12, 8.2 from 2026-10-05, the older `mongoc` figures (4.4, then 8.2) through a port mapping, each section says which · PostgreSQL 16 + TimescaleDB (container, host network) for the eight-core section, PostgreSQL 18 + TimescaleDB 2.25 (host) before it |

Four builds are measured throughout — the two axes that change what a coraine
process is made of:

- **HTTP server** — `COR_HTTP_SERVER=builtin`, the epoll server in `corHttp`,
  with no external dependency at all; or `COR_HTTP_SERVER=mhd`, the external
  libmicrohttpd.
- **Current-state DB** — `--database corDB`, entities in this process's own RAM;
  or `--database mongoc`, entities in a MongoDB server. "corDB in RAM" in a figure is corDB with no
  `--dbDir`, as it ran before 0.10.0 - the store `--database ramDB` is (the same code, built without
  the disk); since 0.10.0 corDB is always on disk, and "corDB on disk" is that.

TRoE is `none` unless a row says otherwise, and the `admin` API plugin (23 KiB)
is not loaded.

### Latency depends on how deep the CPU sleeps

A core with nothing to do drops into an idle state, and the deeper the state the
longer it takes to wake. A latency measurement with one client spends most of its
time waking cores: the three-broker cor:// chain (`doc/cor-protocol-details.md` § 6),
one client, is **faster with the deep idle states disabled than with the idle states
as the machine ships them** - the same build, minutes apart.
Throughput with many clients barely moves, since the cores never get to sleep.

So every latency figure states the setting, and two of them are only compared
under the same one. `test/perf/cpuIdle.sh shallow` disables the states deeper
than ~10 µs, `deep` restores them, `show` says which is active (it needs one sudo
rule for `cpupower`, quoted in the script); `corChain.sh` prints the setting on
its first line. Unless a figure says otherwise it was taken **deep** - the
machine's own state, and what a deployment gets.

### A desktop's file indexer reads corDB's snapshots

corDB on disk writes a snapshot, a new file, every 64 MiB of log (`--dbSnapshotEvery`) - about once a
second under batch updates. GNOME's file indexer (`localsearch`) watches all of `$HOME` and reads every
new file there, at nice 19 but on any core, the broker's included. With `--dbDir` under `$HOME`, batch
update (20), 50 connections, broker on 8 cores, build 0.9.1, four starts each, 2026-12-06:

| `--dbDir` | requests/s | p99 |
|---|---:|---:|
| watched by the indexer | 28 566 | 9.04 ms |
| the same directory with a `.trackerignore` | **38 287** | **2.34 ms** |
| tmpfs (`/tmp`), not watched | 36 045 | 3.76 ms |

The indexer then took ~2 s of CPU on the broker's cores per 9 s measured, against none with the
marker. A start fell either way - whether the indexer was busy then - so one build looked fast one start
and slow the next.

The indexer skips a directory holding `.trackerignore`, `.git`, `.hg` or `.nomedia`, and everything
below it. Every corDB-on-disk figure here from 2026-12-06 on has its `--dbDir` in such a directory, and
`test/perf/perfRun.sh` warns when `PERF_DB_DIR` is watched. The `--dbDir` itself takes no file but
corDB's: the marker goes in a directory above it. A server install has no file indexer, and the default
`--dbDir`, `/var/lib/coraine/db`, is outside `$HOME`; on a desktop, [corDB on disk](installation.md#cordb-on-disk) warns
about a `--dbDir` of one's own under `$HOME`.

### Every rate here is per core

A throughput figure with no core count beside it says more about the machine
than about the broker, so the broker is pinned to a stated number of **physical**
cores and the load generator runs on cores the broker was never given. Dividing
a whole-machine total by the core count would be a different measurement — it
assumes the scaling it would be claiming to show.

SMT is the trap, and not a hypothetical: an early run put the load generator on
the **siblings** of the broker's own cores, so the two fought over the same
silicon and the scaling curve turned *down* at the top, which reads exactly like
a broker that fails to scale. The CPU list is read from
`/sys/devices/system/cpu` — one logical CPU per physical core — never assumed.

Each figure is the median of three 5-second `wrk -t8 -c50` runs, and each whole
run waits for the machine to go quiet (load average below 2) before it starts.
Without that wait, a run measured in the wake of the previous one's load
generator came out up to 13% low. Every scenario was measured twice, in
independent passes; the spread between passes was 0.8–7.5%.

The fixture is 100 five-attribute entities of ~550 bytes each, so a `limit=20`
query returns about 11 KB — a realistic page rather than a toy.

A rate measured over error responses is not a rate, so every `wrk` run is
checked for non-2xx answers and the run stops if it finds any.

### The load generator is on the same machine

`wrk` runs beside the broker, on cores of its own, and talks to it over the loopback. No network card, driver or cable is in
any figure here - and a cost no client on another machine causes is: the loopback hands each request over in memory, from
`wrk`'s core to the broker's. The CPU these are measured on has two dies of eight cores (CPUs 0-7
and 8-15), and crossing from one to the other is the dear part of that. `perfRun.sh` gives `wrk` every core the broker does not
have: CPUs 1-15, on both dies. With `PERF_RESERVED_CORES=7` (cores for the database, the `mongoc` runs) `wrk` is on 8-15, the other
die alone, and a small request is 15 - 25 % slower for it. A retrieve, one core, `corHttp` + `corDB` (2026-12-27, coraine
`6a803a44`, PGO):

| `wrk` on | requests/s | kernel cycles a request | user cycles a request |
|---|---:|---:|---:|
| the other die (CPUs 8-15) | ~100 500 | 40 900 | 13 000 |
| the broker's die (CPUs 1-7) | **~132 800** | 27 300 | 12 800 |

**From another machine**, over a gigabit cable, the broker on one core that takes no network interrupts (2026-12-27, the release
build, libmicrohttpd + `corDB`):

| | `wrk` on the same machine, on the other die | on the other machine | the broker's CPU a request |
|---|---:|---:|---:|
| `PATCH` | ~84 100 | **~112 600** | 11.9 -> 8.8 µs |
| read one attribute | ~99 000 | ≥ ~125 000 (86 % of the core) | 10.1 -> 6.9 µs |
| retrieve | ~88 300 | ≥ ~76 200 (64 % of the core) | 11.3 -> 8.4 µs |

The two reads stop at what the other machine, a small laptop of 2018 with a USB network adapter, can receive: the broker has
CPU to spare. The local column is the loopback at its slowest; with `wrk` on both dies (CPUs 8-15, 0 and 1, the broker on CPU 2) the
same build does ~104 600 `PATCH`es and ~109 700 retrieves a second, so a `PATCH` over the loopback costs the broker about what it
costs over a network. The network's interrupts take ~20 - 40 % of another core.

The broker executes the same instructions in both. So a rate here compares with another one only when both had `wrk` in the
same place, on the same machine; the user cycles and instructions of a request are the broker's own, and hardly move.
[How it was measured](history/performance.md#2026-12-27---cordbs-lower-rates-the-load-generators-place).

<a id="size-on-disk--what-installing-coraine-adds"></a>

## Size on disk — what installing coraine adds

Stripped, and counting only what a machine does not already have. The reference
is a bare `ubuntu:26.04`: nine to eleven of the libraries coraine maps — libc,
libm, libstdc++, libgcc_s, libssl, libcrypto, libz, libzstd, libgmp, libresolv,
the dynamic loader, ~14.5 MiB of them — are already in that image for reasons
that have nothing to do with a context broker. They are **mentioned, not
counted**: coraine does not install them and removing coraine does not remove
them.

| Configuration | coraine's own code | Added libraries | **Total added** |
|---------------|-------------------:|----------------:|----------------:|
| `corHttp` + `corDB` | 1.66 MiB | 3.17 MiB (2) | **4.83 MiB** |
| `corHttp` + `mongoc` | 1.62 MiB | 9.94 MiB (5) | **11.56 MiB** |
| libmicrohttpd + `corDB` | 1.67 MiB | 10.89 MiB (11) | **12.56 MiB** |
| libmicrohttpd + `mongoc` | 1.63 MiB | 17.66 MiB (14) | **19.29 MiB** |

*(2026-10-21, main `f4f4a92a`, `coraine-build --release --bridges none` - `-O2`, every feature switch at
its default. Own code: the stripped `coraine`, the DB plugin and `none.so`. A bridge adds its plugin and
its libraries: [every choice `coraine-build` offers](building-details.md#every-choice-coraine-build-offers).)*

**A complete NGSI-LD broker, in-memory store included, is 4.8 MiB of things that
were not on the machine before — and the two libraries among them are GEOS.**

Those four rows all have TRoE off. Turning history on is the same measure, and
it is the clearest single number on this page:

| Configuration | coraine's own code | Added libraries | **Total added** |
|---------------|-------------------:|----------------:|----------------:|
| `corHttp` + `corDB` + **history in-process** | 1.65 MiB | 3.17 MiB (2) | **4.82 MiB** |
| `corHttp` + `corDB` + history in PostgreSQL | 1.73 MiB | 5.47 MiB (12) | 7.20 MiB |
| libmicrohttpd + `mongoc` + history in PostgreSQL | 1.70 MiB | 19.86 MiB (23) | **21.56 MiB** |

`--troe corDB` — temporal history in this process — adds **no library and no
measurable size**. The full conventional deployment is 23 libraries against 2,
and 21.6 MiB against 4.8.

What the three columns are made of:

- **coraine's own code is all of it.** The cor libraries are static archives,
  whole-archived into the binary, so that 1.5 MiB executable is not a `main` calling out to
  something else — it *is* (libmicrohttpd + `corDB`, from the linker map) the broker's own service
  routines (369 KiB), `corNgsild` (325 KiB of NGSI-LD rules), the broker's main program (148 KiB), the
  bridge layer (108 KiB), the exported-symbol tables that let plugins link against the broker (99 KiB),
  `corRest` (83 KiB), Service Execution (56 KiB), `corJsonld` (36 KiB), `corArgs` (26 KiB), `corJson`
  (22 KiB), `corHttp` (18 KiB - in both HTTP server builds, for the bridges' ports), the auth layer
  (18 KiB), `corTree` (17 KiB), `corBase` (14 KiB), and `corLog`, `corAlloc`, `corProm`, `corPlugin`,
  `corHash` under 5 KiB each. Every line of it is in this project's repositories. Add the DB plugin
  (`corDB.so` 189 KiB or `mongoc.so` 145 KiB) and `none.so` (14 KiB) and that is the whole broker.
- **The two added libraries in the first row** are GEOS (`libgeos` + `libgeos_c`, 3.17 MiB —
  geo-queries, loaded by the DB plugin). GEOS is the largest single thing coraine puts on a machine,
  and it is larger than coraine. `GEOQ=OFF` takes it away ([The smallest broker](#the-smallest-broker)).
- **libmicrohttpd costs nine libraries, 7.72 MiB** — not its own 1.02 MiB, because
  it pulls GnuTLS behind it, and p11-kit, nettle, hogweed, tasn1, idn2,
  libunistring, libffi. The built-in HTTP server removes all nine, and its build is no larger: `corHttp`
  is in both. That is the 2-vs-11 in the table.
- **`mongoc` costs three libraries, 6.77 MiB** — `libmongoc`, `libbson`,
  `libsasl2` — before MongoDB itself is installed anywhere.

### Every feature in, geo-queries out

Every feature switch at its default - subscriptions, registrations, Service Execution, the Channels,
auth, cor://, the transports, SSE, metrics - but `GEOQ=OFF` (no GEOS), ICU off, no `mongoc`, no
TimescaleDB and no bridges; every Cor-Lib is linked in.

| Configuration | The executable, stripped | + `corDB.so` | Added libraries | **Total added** |
|---------------|-------------------------:|-------------:|----------------:|----------------:|
| `corHttp` + `corDB` | 1 624 000 bytes | 226 280 bytes | **none** | **1.76 MiB** |
| libmicrohttpd + `corDB` | | | 7.7 MiB (10) | 1.78 MiB + 7.7 MiB |

*(2026-11-12, main `50e44e1f` with `feat/build-only-used-bridges`, `coraine-build --release --bridges none`.)*
OpenSSL, zlib and zstd are counted as the base system, as in the table above.

### The smallest broker

Every feature switch off but `HEALTH`, `CHANNEL_STATUS_IN` and `CHANNEL_CHECKS` (`coraine-build --features
SUBSCRIPTIONS=OFF,REGISTRATIONS=OFF,...`). It keeps
the entity API - create, retrieve, query, update, merge, delete, the batch operations - the in-process
stores and the bridges with their Channels; subscriptions, registrations, geo-queries, Service Execution,
DataChannels and AssetChannels, auth, the policy API, cor://, the transports, SSE, metrics, the admin API,
Snapshot writes, `mongoc` and the rest are not compiled in.

| Configuration | coraine's own code | Added libraries | **Total added** |
|---------------|-------------------:|----------------:|----------------:|
| smallest, `corHttp` + `corDB` | 1.35 MiB | **none** | **1.35 MiB** |
| smallest, `corHttp` + `ramDB` | 1.33 MiB | none | 1.33 MiB |
| smallest, libmicrohttpd + `corDB` | 1.36 MiB | 7.72 MiB (9) | 9.08 MiB |

| The executable, stripped | every switch at its default | smallest | |
|---|---:|---:|---:|
| `corHttp` | 1 533 312 bytes | 1 220 224 bytes | **-20.4 %** |
| libmicrohttpd | 1 546 176 bytes | 1 224 320 bytes | -20.8 % |

*(2026-10-21, main `f4f4a92a`, `coraine-build --release --bridges none`, the same as the table above.)*

- **The switches take a fifth of the executable; GEOS is the rest of the saving.** 4.83 MiB to 1.35 MiB
  is 3.17 MiB of GEOS (`GEOQ=OFF`) and 0.31 MiB of coraine's own code.
- **What goes, from the linker map:** Service Execution (56 KiB), the service routines 369 → 293 KiB,
  the main program 148 → 107 KiB, the bridge layer 108 → 60 KiB (DataChannels, AssetChannels, the
  inventory), `corRest` 83 → 65 KiB, the auth layer (18 KiB), the transports (13 KiB), the policy API
  (8 KiB), SSE (7 KiB), metrics (5 KiB).
- **What stays is mostly NGSI-LD itself.** `corNgsild` (325 KiB), the rules every entity request is
  checked against, is the same in both - over a quarter of the smallest executable.
- **A bridge is added by plugin**: the Modbus bridge 31 KiB, no library
  ([every choice `coraine-build` offers](building-details.md#every-choice-coraine-build-offers)).

> **ICU is off in every row above, deliberately.** § 7.6.2.1 names ICU "root"
> collation as the default order for `orderBy` on strings, and linking ICU for it
> costs **three libraries and 39.2 MiB** — `libicudata` alone is 31.6 MiB, six
> times the whole broker, for a collation table. The ICU-free build orders strings
> by corBase's own `corCollate` - the root order for the Latin letters, and the
> `sv`, `de-u-co-phonebk`, `-u-kn` and `-u-kf` collations, the same order as ICU's
> ([Building - details](building-details.md)). A comparison costs 10.1 ns,
> ICU's 10.7 ns (2026-11-23, this laptop, short names).
## RAM

Resident set of the broker process. *Private dirty* is the part no other process
shares: what a second broker on the same machine actually costs.

| Configuration | Idle RSS | Private dirty | 100 000 entities | Per entity |
|---------------|---------:|--------------:|-----------------:|-----------:|
| libmicrohttpd + `corDB` | **13 MiB** | **3 MiB** | 358 MiB | 3.53 KiB |
| `corHttp` + `corDB` | 17 MiB | 9 MiB | 354 MiB | 3.45 KiB |
| libmicrohttpd + `mongoc` | 20 MiB | 4 MiB | 68 MiB *+ mongod* | — |
| `corHttp` + `mongoc` | 24 MiB | 10 MiB | **45 MiB** *+ mongod* | — |

The built-in server reserves its connection pool at start-up, so no request ever
calls `malloc` for its own machinery. Since corHttp#18 a slot of it is written - and
becomes resident - on its first use, not at start: idle RSS after one request went from
16.1 to **8.0 MiB** (`corHttp` + `corDB`, every feature but geo-queries, 2026-11-12).
A slot once used stays, so the memory follows the most connections ever open at once. libmicrohttpd reserves far more than that, but virtually —
the stacks of its thread pool and of the worker threads put its `VmSize` in the
gigabytes, almost none of it touched.

**The notification sender's threads** ([`--notifyThreads`](options.md#--notifythreads), since 0.11.0) are one per
two CPUs the broker may run on: an idle broker on a machine of 32 CPUs starts 16 of them, ~50 KiB resident each. With
one per CPU, as 0.11.0 and 0.12 start them, the
release images, idle after start-up, libmicrohttpd + `corDB`, the container's memory (cgroup `memory.current`
less the inactive file cache), on that machine (2026-12-24):

| image | memory | anonymous | threads |
|---|---:|---:|---:|
| 0.10.0 | 15.6 MiB | 4.3 MiB | 71 |
| 0.11.0 | 17.9 MiB | 5.4 MiB | 103 |
| 0.11.0, `--notifyThreads 1` | 16.4 MiB | 4.4 MiB | 72 |

With **`corDB` an entity is RAM**, and that is the number to size a box with:
**~3.5 KiB resident per five-attribute entity**, so 100 000 entities is ~355 MiB
and a million is ~3.5 GiB. With `mongoc` the entities are MongoDB's problem and
the broker stays nearly flat — but then MongoDB is on the machine, which is the
next two sections.

**glibc's allocator arenas cost 10-25% on top.** With many threads, glibc gives
them separate arenas, and memory freed in one is not handed back to the
operating system. `MALLOC_ARENA_MAX=2` (libmicrohttpd + `corDB`, 2026-10-01):

| Entities | default | `MALLOC_ARENA_MAX=2` |
|---:|---:|---:|
| 10 000 | 89 MiB | 67 MiB |
| 100 000 | 376 MiB | 335 MiB |

Whether the fewer arenas cost throughput with 32 threads has not been measured
yet, so it is not the default; in a container with a tight memory limit it is the
first thing to set. The broker's [memory budget](installation.md#memory-budget)
counts anonymous memory, the arenas included.

> The entities are loaded in batches of 200 - 500 requests rather than 100 000
> single POSTs. Loaded one at a time, the `mongoc` broker carries far more
> request-arena footprint afterwards (202 MiB against 68): both are real numbers
> about real deployments, and the label has to say which.

### The stored trees

What `corDB` keeps of an entity is a tree of `CorNode`s, and the subscription, registration and
snapshot caches are trees too. They are allocated in the tree heap ([corTree](https://github.com/SEAMWARE-cor/corTree)'s `corTreeHeap.c`): a
node, its name and a string value are one block, 8-byte aligned, carved from 16 KiB pages of one
size each - no allocator header per block and no rounding to 16 bytes, which with `malloc` were 8
to 23 bytes of every block. A node that is not an object or an array is 32 bytes there, not 40: an
object's last child is the node's last 8 bytes ([the CorNode
layout](plugin-architecture.md#the-cornode-layout)), and only a container has one.

100 000 entities of perfRun's larger store (five attributes, 24 nodes each: 13 containers, 6
strings, 3 integers, 2 floats), `corDB` in RAM, release builds, loaded in batches of 500, the
broker's RSS after the load - two runs of each, in the order A B B A, within 0.2 % (2026-10-23):

| Build | RSS | Per entity | |
|---|---:|---:|---:|
| `malloc`, 40-byte nodes (0.5.x) | 270 MiB | 2 445 B | |
| tree heap, 40-byte nodes | 240 MiB | 2 140 B | −11 % |
| tree heap, 32-byte scalars (0.6.0) | 231 MiB | 2 047 B | −14.5 % |

The load took the same time in all three (23.5 - 23.7 s). The nodes outside these trees - a
request's, in its arena - stay 40 bytes: they are thrown away with the request, and code that
turns a node into another kind in place does so on them.

`COR_TREE_HEAP=malloc` puts the trees back in `malloc`, a block per node - for valgrind, which sees
a block's bounds only in `malloc`'s (`corTest -vt` sets it). A build with AddressSanitizer does
the same by itself.

### Threads building trees at once

A tree's nodes come in a few sizes, and every thread writing the store builds and frees them: a batch
update of 20 entities clones and frees thousands. Each thread keeps a cache of free blocks per size
class, taken and freed with no lock; the class's mutex is taken once for a batch of blocks (4 KiB worth,
32 at most) - from the class's free list or, else, a range of its page, whose memory is first touched
outside the mutex - and once to give a batch back when a thread holds two. A thread that ends gives its
cache back. The cost is up to 8 KiB a class a thread; with 300 000 entities stored the broker's RSS did
not move (641 MB both).

`test/perf/perfRun.sh corDB`, the durable configuration (`--dbDir` on ext4, NVMe, `--dbSync interval`,
`--troe none`), plain release, AMD Ryzen 9 8940HX, coraine `2fa6186e` + corDB `173c7c7` with corTree's
heap before and after (corTree `3777629`), two runs of each in the order A B B A, 2026-10-27 -
requests/s:

| scenario | one mutex a class | thread caches | change |
|---|---:|---:|---:|
| batch update (20), c50 | 16 269 | 29 076 | **+78.7 %** |
| batch create (20), c50 | 10 474 | 29 981 | **+186 %** |
| batch delete (20), c50 | 18 590 | 60 452 | **+225 %** |
| merge, c50 | 65 497 | 70 702 | +7.9 % |
| `PATCH`, c50 | 100 513 | 104 067 | +3.5 % |
| create, c50 | 90 415 | 93 566 | +3.5 % |
| create into 300 000 entities, c50 | 87 680 | 88 423 | +0.8 % |
| `DELETE`, c50 | 150 654 | 147 052 | −2.4 % |

Reads and subscriptions: within ±3.3 %. The batch p50s halve or better (batch update 2.92 → 1.53 ms,
batch delete 2.53 → 0.73 ms). With one connection a batch did the same work either way; what the cache
removes is threads waiting for each other on the same few sizes.

## What else has to be running

| `--database` / `--troe` | Also required | What that costs |
|-------------------------|---------------|-----------------|
| `corDB` / `none` | **nothing** | — |
| `corDB` / `corDB` | **nothing** | temporal history in the same process, and it is free — see below |
| `mongoc` | a MongoDB server | 1.02–1.15 GiB resident at rest, and WiredTiger's cache defaults to half of (RAM − 1 GiB): on this 60 GiB host mongod is entitled to ~30 GiB. Plus **cores** — see below. Image: `mongo:4.4` 594 MB, `mongo:8` 1.3 GB |
| `timescale` (TRoE) | a PostgreSQL + TimescaleDB server | 35 MB of packages, 128 MiB of shared buffers by default, 313 MiB across its 10 processes here — and on the broker's own machine **2.3 MiB and 9–10 added libraries** for `libpq`, which drags in Kerberos, LDAP and SASL that a broker never calls. Nine rather than ten when `mongoc` has already brought `libsasl2` |

Which is the point of the first two rows. A `corHttp` + `corDB` deployment with
`--troe corDB` is **one process, 17 MiB, 4.8 MiB of new files on disk, and no socket
to anything else** — with temporal history included.

## Start-up

From `exec` to a served HTTP response (`GET /ngsi-ld/v1/types` answered), median of 15 starts:

| Configuration | Ready in |
|---------------|---------:|
| `corHttp` + `corDB` | **6.9 ms** |
| libmicrohttpd + `corDB` | 8.5 ms |
| `corHttp` + `mongoc` | 10.8 ms |
| libmicrohttpd + `mongoc` | 15.9 ms |

*(2026-12-12, coraine `f120306c` with the libraries of its open PRs, PGO release as installed by `make install_pgo`, `--troe none`; `corDB` on disk, an empty
`--dbDir`; `mongoc` against MongoDB 9.0.8 on the host network. Each start polled every 0.1 ms from `exec`
(`startup.py` in the run's log directory); the first start of each set is the slowest (10.8-12.2 ms on `corDB`):
the binary and its plugins read from disk.)*

mongoc's extra ~4-7 ms is the handshake with the database server. All four are fast enough that the
broker is not something you keep warm — it is something you start. Scale-to-zero, per-test instances,
one broker per tenant on a gateway: none of them is awkward at under 20 ms.

## Throughput — per core

**One physical core.** `GET /ngsi-ld/v1/entities?type=Vehicle&limit=N`.

The page size decides the rate. Requests/s and entities/s are the same number
only at `limit=1` - a figure quoted without its page size says little:

| Response | req/s per core | **entities/s per core** |
|---|---:|---:|
| 1 entity | **100 055** | 100 055 |
| 20 entities | 23 589 | **471 780** |
| 100 entities | 5 554 | **555 400** |

*(libmicrohttpd + `corDB` on disk (`--dbDir`, the durable configuration), PGO release, coraine `41325a93` (0.11.0+dev), 2026-12-16 -
the conditions in ["Every scenario, 2026-12-17"](#every-scenario-2026-12-17). The per-request cost is fixed, so the bigger the page the more of it is amortised.)*

**All four builds, `limit=20`:**

| Configuration | req/s per core | entities/s per core |
|---------------|---------------:|--------------------:|
| libmicrohttpd + `corDB` | **23 589** | **471 780** |
| `corHttp` + `corDB` | 23 238 | 464 760 |
| libmicrohttpd + `mongoc` | 9 116 | 182 320 |
| `corHttp` + `mongoc` | 8 508 | 170 160 |

*(All four 2026-12-16/17, coraine `41325a93` (0.11.0+dev), PGO release (each server its own profile-guided build), the median of three
runs. `corDB` on disk (`--dbDir`); `mongoc` against MongoDB 9.0 (standalone) in a container on the host network, pinned to
seven other physical cores, the load generator on the eight left. `corHttp` with `--httpLoops 1`.
The conditions in ["Every scenario, 2026-12-17"](#every-scenario-2026-12-17).)*

One core of a laptop CPU, going through MongoDB, still serves ~9 100 NGSI-LD
queries a second, delivering 182 000 entities each second.

### Where a request runs

A request that **cannot wait** - the `/ngsi-ld/v1/entities` family, and an API plugin's routes declared
`onIoThread` (corRest's route bit: NGSIv2's `/v2/entities` routes), on `corDB` (TRoE `none` or `corDB`), with every `@context` it needs cached, no registration that could make it distributed, no
`?ddsSync` - runs **inline**, on the I/O thread that read it. A request that **can wait** runs as a
**coroutine** of that thread's event loop on the built-in server and the cor:// server
(`doc/coroutines.md`), and on a **worker thread** with libmicrohttpd. With `mongoc` every request
goes to a worker: a MongoDB round trip blocks inside its driver.

The hand-off to a worker costs two thread switches - on one core, more than a cheap request costs:
`perf stat`, a `corDB` retrieve, ~93 000 cycles a request handed off, three quarters of them in the
kernel; ~50 000 inline (2026-10-01). `--noInline` hands every request off; one core, libmicrohttpd + `corDB` in RAM:

| One core, libmicrohttpd + `corDB` | `--noInline` | **inline (default)** | |
|---|---:|---:|---:|
| retrieve | 76 505 | **113 285** | x1.48 |
| query, 1 entity | 75 244 | **99 310** | x1.32 |
| query, 20 entities | 18 874 | **23 938** | x1.27 |
| PATCH an attribute | 77 057 | **103 732** | x1.35 |
| create | 57 365 | **63 597** | x1.11 |
| merge | 72 860 | **85 004** | x1.17 |
| delete | 73 020 | **126 072** | x1.73 |

*(2026-12-24, coraine `fde4a1ea` (0.11.0+dev), `make pgo` + `make install_pgo`, `perfRun.sh` with
`PERF_BROKER_CORES=1`; inline, `--noInline`, `--noInline`, inline, the mean of each pair - the pairs within 3 %
of each other, merge inline 78 295 and 91 713.)* On four cores a retrieve (2026-10-01): 123 281 a second handed
off, 271 497 inline. `ngsild_requests_inline_total` / `ngsild_requests_worker_total` show the split.

The built-in server also finishes a request's **post-response phase** on its loop: inline when the
request left nothing that can wait (every read, a write no subscription matches), as a coroutine
when it did (a notification to send). With `--noInline` both go to a worker:

| One core, `corHttp` + `corDB` | `--noInline` | **default** | |
|---|---:|---:|---:|
| retrieve | 87 831 | **107 132** | x1.22 |
| query, 1 entity | 81 664 | **93 012** | x1.14 |
| query, 20 entities | 22 702 | **23 509** | x1.04 |
| PATCH an attribute | 80 327 | **94 495** | x1.18 |
| create | 54 738 | **60 497** | x1.11 |
| merge | 74 406 | **84 154** | x1.13 |
| delete | 91 162 | **109 100** | x1.20 |

*(`--httpLoops 1`, `corDB` with `--dbDir`, the same source, `make pgo COR_HTTP_SERVER=builtin`, two runs each,
2026-12-24.)* `--noInline` keeps 82-90 % of the default's rate on a one-entity request here, 58-90 % with
libmicrohttpd; on 2026-10-01 it kept 33-58 % on both servers
([history](history/performance.md#2026-12-24---six-sections-measured-again)).

### A query's page, change by change (2026-12-11)

Each row a separate A/B, the change against the build before it, ABBA (before, after, after, before), the
mean of the two runs of each: one core (CPU 0), libmicrohttpd + `corDB` on disk (`--dbDir`), a release
build (not PGO), 1 000 entities of five attributes, 16 connections, 10 s a case, `perf stat` on the broker.
A page is `?type=Room&limit=20` (NGSI-LD) and `/v2/entities?type=Room` (NGSIv2, 20 by default).

| Change | LD page, cycles/request | NGSIv2 page | LD retrieve | PATCH |
|---|---:|---:|---:|---:|
| JSON rendering: floats trimmed by integer arithmetic (corBase#24), string escapes by table (corJson#19), and the first `corJsonld` lookup change - against `main` | -17 % | -15 % | -4 % (instructions -9 %) | ±0 |
| JSON-LD compaction hashes an IRI once, 8 bytes a step; the "already expanded" test by characters (corJsonld#36, corHash#6) | -11 % | -13 % | +3 % (requests/s) | not measured |
| The store's tree stamped with its term ids as it is written, not every copy as it is read (corDB) | -4 % | -2 % | -1 % (instructions) | ±0 |
| The attribute times nobody reads not put back (`DbQueryFilter.noAttrTimes`, corDB + coraine) | -7 % | -6 % | ±0 | ±0 |
| Compaction looks a name up once when the context is the core; tree nodes not zeroed twice (corAlloc, corTree); the body's length from the render (corRest#80) | -2.5 % | -3.5 % | -1.7 % (instructions) | -1.2 % (instructions) |

The last three together, requests a second: a page of 20, 22 500 -> 26 100 (NGSI-LD) and 20 800 ->
24 200 (NGSIv2); a retrieve +1.2 %; PATCH within the noise. Responses compared byte for byte across
the builds (a page, `sysAttrs` - with an attribute written after its entity was created -, keyValues,
concise, pick, q, `q=modifiedAt`, `orderBy=modifiedAt`, a retrieve, NGSIv2 with and without its dates): the
same. A retrieve and a PATCH are bound by the kernel (loopback TCP: 54 % of a retrieve's cycles), which
none of this touches.

### Requests that wait

**A write that notifies** - one broker on one core, `corHttp` + `corDB`, a subscription matching
every PATCH, the receiver (corTestClient, release, `--traceLevels ""`) on other cores: PATCH with 50
connections **45 000** req/s, p99 **1.1 ms**; with one connection p99 **29 µs**; one
notification per write (2026-10-02, release build without PGO).

**Batches** - a batch can always wait, so it is a coroutine on the built-in server (with `corDB` it
never yields): one core, 20 entities a batch - update **11 418** req/s (p99 4.5 ms), create
**8 039**, delete **28 989** (2026-10-02, release build without PGO).

**Forwarding** - three brokers chained, a GET on A forwarded to C through B (`test/perf/corChain.sh`),
each broker on its own two cores, `ramDB`, PGO release, deep idle states, wrk a thread a connection (2026-12-16/17,
coraine `41325a93`, 0.11.0+dev, one round each; the libmicrohttpd column is the same chain with libmicrohttpd as the
HTTP server - its cor:// server is the same):

| A -> B -> C | built-in: 1 caller p50 | 16 callers req/s | p50 | p99 | libmicrohttpd: 16 callers req/s |
|---|---:|---:|---:|---:|---:|
| HTTP all the way, small entity | 124 µs | 56 509 | 271 µs | 2.45 ms | 35 650 |
| HTTP all the way, 20 attributes | 179 µs | 37 842 | 402 µs | 2.86 ms | 26 378 |
| HTTP in front, cor:// between, small entity | 91 µs | 84 401 | 194 µs | 337 µs | 44 907 |
| HTTP in front, cor:// between, 20 attributes | 135 µs | 49 448 | 310 µs | 746 µs | 35 666 |
| cor:// end to end, small entity | 87 µs | 100 010 | 159 µs | 216 µs | 97 781 |
| cor:// end to end, 20 attributes | 131 µs | 61 585 | 251 µs | 343 µs | 58 464 |

**The p99 at 16 callers over HTTP** is the loops' load, not their cost. In this closed-loop
measurement each loop runs at ~90 % of its core, where a burst queues. At a fixed rate (2026-10-02, release build
without PGO, [corTools](https://github.com/SEAMWARE-cor/corTools)
`corRequest --rate`, latency counted from when a request was due) and 16 connections, HTTP all the
way: small entity at 20 000 req/s p50 174-176 µs, p99 0.23-1.85 ms; at 25 000, p99 0.27-0.81 ms;
20 attributes at 15 000, p50 310-377 µs, p99 0.55-0.65 ms. Past ~30 000 (small) and ~20 000 (20
attributes) the p99 goes to 12-24 ms.

### mongoc coroutines

**`--dbCoroutines`** ([options](options.md#--dbcoroutines), [Coroutines](coroutines.md) § 2): a request that waits for
MongoDB runs as a coroutine of the built-in server's loop instead of on a worker thread. Attribute GET and PATCH on
`mongoc`, a random one of 10 000 entities per request, 50 connections; medians of three 5 s runs, each configuration
twice in ABBA order (both values given):

| `mongoc`, 4 cores | GET req/s | p50 | p99 | broker CPU/GET | PATCH req/s | p99 |
|---|---:|---:|---:|---:|---:|---:|
| libmicrohttpd, 32 workers (the default) | 77 206 / 77 032 | 573 µs | 1.49 / 1.50 ms | 51 µs | 19 075 / 18 520 | 7.8 / 7.9 ms |
| libmicrohttpd, 8 workers | 95 948 / 94 910 | 493 µs | 0.67 / 0.70 ms | 40 µs | 5 995 / 6 026 | 13.6 / 11.8 ms |
| built-in, 32 workers | 83 627 / 82 342 | 551 µs | 1.08 / 1.10 ms | 47 µs | 18 806 / 18 286 | 6.4 / 7.9 ms |
| built-in, 8 workers | 105 476 / 104 173 | 447 µs | 0.66 / 0.67 ms | 37 µs | 6 024 / 5 957 | 13.8 / 12.7 ms |
| **built-in, `--dbCoroutines`** | **135 368 / 133 628** | **350 µs** | **0.42 / 0.43 ms** | **29 µs** | **23 990 / 23 834** | 8.6 / 7.2 ms |

| `mongoc`, 1 core | GET req/s | p50 | p99 | broker CPU/GET | PATCH req/s | p99 |
|---|---:|---:|---:|---:|---:|---:|
| libmicrohttpd, 32 workers (the default) | 25 707 / 25 084 | 1.74 ms | 4.6 ms | 38 µs | 12 133 / 12 211 | 8.3 / 8.2 ms |
| **built-in, `--dbCoroutines`** | **42 587 / 42 543** | **1.12 ms** | **1.17 ms** | **23 µs** | **17 069 / 17 216** | 8.2 / 14.2 ms |

**Against the default, GET +74 % on 4 cores and +68 % on one, PATCH +27 % and +40 %**, the GET's p99 down to
a third (4 cores) and a quarter (one core). A GET costs the broker 29 µs of CPU instead of 51 (4 cores): no worker,
so no hand-off and no wake-up - a GET makes 6 system calls (`read` 2, `readv` 1, `writev` 1, `sendto` 1,
`epoll_ctl` 1 - the stream's one wait for the reply) where the worker path made ~16, five of them `futex`. MongoDB's own
share is unchanged (33 - 51 µs a GET, 230 - 310 µs a PATCH): a PATCH is bound by `mongod`, and gains less.

**A smaller worker pool is no substitute**: 8 workers instead of 32 gain on the GET (no run-queue lock contention
waking 32 workers) and lose two thirds of the PATCHes - a PATCH holds its worker for MongoDB's ~300 µs, and 8 cannot
keep 50 connections' writes in flight. A coroutine holds no worker.

| | |
|---|---|
| Source | coraine `feat/mongoc-coroutines` (on `main` `54a20613`, 0.11.1+dev) with corBase `feat/co-mutex-lock`, corHttp and corRest `perf/coroutine-keeps-registration`, `make i COR_HTTP_SERVER=both` (release, no PGO) |
| Machine | AMD Ryzen 9 8940HX, idle states **deep**; no browser running |
| Placement | the broker on 4 (or 1) physical cores, first sibling only; `mongod` (MongoDB 9.0, container, standalone) on 4 other physical cores and their siblings; `wrk -t8 -c50` on 8 more |
| Runs | 2026-12-26 22:50 - 23:15; broker CPU from `/proc/<pid>/stat` over each run, `mongod`'s from its cgroup |

**Every `perfRun.sh` scenario on `mongoc`, one core** - libmicrohttpd (32 workers, the default), the built-in server
(`--httpLoops 1`, 32 workers) and the built-in server with `--dbCoroutines`, each its own profile-guided build; requests/s,
the median of three 5 s runs, and wrk's p99:

| One core, `mongoc` | libmicrohttpd | `corHttp` | `corHttp`, `--dbCoroutines` | vs libmicrohttpd | p99: libmicrohttpd / `corHttp` / `--dbCoroutines` |
|---|---:|---:|---:|---:|---:|
| query, 1 entity | 22 239 | 18 541 | **32 733** | +47.2 % | 5.83 / 4.64 / 1.50 ms |
| query, 20 entities | 9 412 | 8 205 | **11 171** | +18.7 % | 8.75 / 10.70 / 4.97 ms |
| query, 100 entities | 2 042 | 2 032 | **2 986** | +46.2 % | 54.70 / 45.95 / 17.34 ms |
| query, 20 entities, 200 connections | 9 338 | 7 624 | **10 758** | +15.2 % | 26.17 / 43.94 / 44.77 ms |
| retrieve | 25 614 | 20 780 | **40 616** | +58.6 % | 4.70 / 4.00 / 1.21 ms |
| PATCH, 50 connections | 14 186 | 13 143 | **19 418** | +36.9 % | 9.78 / 6.42 / 2.54 ms |
| create | 24 702 | 19 690 | **35 958** | +45.6 % | 6.09 / 4.41 / 1.61 ms |
| merge | 17 034 | 15 557 | **26 322** | +54.5 % | 6.33 / 5.32 / 1.89 ms |
| delete | 20 403 | 17 312 | **30 579** | +49.9 % | 5.52 / 4.98 / 1.64 ms |
| batch update (20) | 5 776 | 5 833 | **6 567** | +13.7 % | 18.22 / 14.69 / 8.55 ms |
| batch create (20) | 7 070 | 6 961 | **8 177** | +15.7 % | 12.05 / 12.48 / 8.24 ms |
| batch delete (20) | 8 617 | 8 590 | **8 587** | -0.3 % | 11.40 / 11.22 / 12.63 ms |
| PATCH, 1 subscriber | 9 875 | 9 199 | **12 161** | +23.1 % | 12.65 / 9.13 / 4.11 ms |
| PATCH, ~210 subscriptions | 9 094 | 8 753 | **12 108** | +33.1 % | 17.02 / 9.60 / 4.32 ms |
| PATCH, 10 subscribers (10 notifications a PATCH) | 3 044 | 2 980 | **4 523** | +48.6 % | 39.40 / 26.90 / 11.68 ms |

- **`--dbCoroutines` serves 14 - 59 % more than libmicrohttpd on every scenario but the batch delete** (the same rate),
  and the single-entity requests at a quarter to a third of the p99. A batch delete is one `delete_many` for 20
  entities: MongoDB's time, not the broker's.
- **The query with 200 connections has the higher p99 with `--dbCoroutines`** (44.8 ms against 26.2 ms on
  libmicrohttpd, 43.9 ms on the built-in server without it): the 200 connections share one loop, and wrk's p99 is the
  queue's (15 % more requests a second than libmicrohttpd's in it).
- libmicrohttpd and the built-in server without the option are within -4.2 - +3.7 % of the 2026-12-17 table
  ([Every scenario](#every-scenario-2026-12-17)).

| | |
|---|---|
| Source | coraine `f19f6a26` (`feat/mongoc-coroutines` on `main` `54a20613`, 0.11.1+dev) with corBase `feat/co-mutex-lock`, corHttp and corRest `perf/coroutine-keeps-registration`, the other libraries' `main` |
| Builds | `make pgo PGO_RESTORE_DEBUG=0` + `make install_pgo`, once with libmicrohttpd and once with `COR_HTTP_SERVER=builtin`, each trained by `pgoTrain.sh` |
| Load and store | `perfRun.sh mongoc`, `PERF_BROKER_CORES=1` (the broker on CPU 0), `PERF_RESERVED_CORES=7`, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` (those scenarios not reported); MongoDB 9.0.8 (`mongo:9.0`, standalone) in a container on the host network, `--cpuset-cpus 1-7`; the load generator on CPUs 8-15; idle states **deep**, no browser running |
| Runs | 2026-12-27 00:05-00:37 the built-in server (without, then with `--dbCoroutines`), 00:51-01:07 libmicrohttpd; each run waited for the load average to drop below 1.5 |

### Writes, and what batching is worth

**Per core, `corDB`:**

| Operation | req/s | **entities/s** | vs one at a time |
|---|---:|---:|---:|
| `PATCH` one attribute, 50 clients | 106 455 | 106 455 | — |
| batch update, 20 per request | 11 295 | **225 900** | **2.1×** |
| merge (`PATCH /entities/{id}`), 50 clients | 94 815 | 94 815 | — |
| create one entity | 65 454 | 65 454 | — |
| batch create, 20 per request | 7 076 | **141 520** | **2.2×** |
| delete one entity | 129 955 | 129 955 | — |
| batch delete, 20 per request | 24 818 | **496 360** | **3.8×** |

*(2026-12-16, libmicrohttpd, `corDB` on disk (`--dbDir`, the durable configuration), PGO release, coraine `41325a93` (0.11.0+dev) -
the conditions in ["Every scenario, 2026-12-17"](#every-scenario-2026-12-17). Deletes are measured against a store of 40 000 entities, refilled before every repeat - a delete
consumes what it measures.)*

Batching is worth two to four times per entity: one HTTP request, one
URL-parameter parse, one `@context` resolution and one lock acquisition amortised
over twenty instead of paid twenty times. (libmicrohttpd: a batch is handed to a
worker; on the built-in server it is a coroutine - above.)

### What the passes over a request body cost

A write's body is walked more than once before it is stored: parsed, checked for duplicate and empty names,
expanded, searched for an embedded `@context`, stripped of `createdAt`/`modifiedAt`, its lists reduced, normalized,
validated, turned into the DB model - nine walks of one tree. The share of all the broker's cycles, per group of
functions (their own time, `perf record`):

| | PATCH one attribute | create, 5 attributes | create, 50 attributes (~5 KB) |
|---|---:|---:|---:|
| requests/s | 78 100 | 49 800 | 13 750 |
| kernel (the network, mostly `send`) | 48.9 % | 33.6 % | 16.5 % |
| the JSON parse | 0.9 % | 2.6 % | 4.9 % |
| the expansion | 1.6 % | 3.8 % | 7.2 % |
| **every other walk, all it does** | **1.6 %** | **2.7 %** | **5.4 %** |
| `corTreeLookup`, all callers | 2.3 % | 1.2 % | 2.6 % |

*(2026-12-15, coraine `c4ad2617`, release build (not PGO), libmicrohttpd, `--httpLoops 1`, `corDB` on disk
(`--dbDir`), the broker on one core (CPU 2), wrk on four others (4 threads, 16 connections), `perf record -F 2999`,
10 s per case; PATCH and the 5-attribute create are `patchAttr.lua` and `createEntity.lua` on a store of 100.)*

Folding the walks into fewer would save their traversal, not their work: each node is still checked, expanded
and converted once. That is under 1 % of a PATCH, about 1 % of a create and 2-3 % of a 5 KB entity - not done:
it would tangle independent checks into one function for that.

### Clients piling onto one core

Same core, same query, more clients:

| Clients | libmicrohttpd | p99 | `corHttp` | p99 |
|---:|---:|---:|---:|---:|
| 10 | 6 239 | 3.43 ms | 5 359 | **1.79 ms** |
| 50 | 6 030 | 106.8 ms | 5 834 | **42.9 ms** |
| 200 | 6 147 | 206.0 ms | 4 821 | **75.8 ms** |
| 1000 | 5 654 | 292.0 ms | 4 790 | 303.0 ms |

Throughput is **flat across a hundredfold increase in clients** — 6 239 to
5 654, down 9%. The additional clients wait; they do not make the broker slower
at serving the ones already there. That is the property worth having, and it is
a different claim from a peak.

corHttp holds p99 two to three times lower up to 200 clients. Past that both
servers are queueing and the tail is the queue, not the server.

**Re-measured 2026-11-18, libmicrohttpd only.** That was after the stall at ~256 connections was found and fixed. The stall was libmicrohttpd's own epoll loop waiting out its full timeout after a full batch of events. The fix is the patch this stack builds libmicrohttpd with, from [corLibs](https://github.com/SEAMWARE-cor/corLibs) #39, and it has been sent upstream.

| Clients | libmicrohttpd 1.0.10, patched | p99 | libmicrohttpd 1.0.10, as released | p99 |
|---:|---:|---:|---:|---:|
| 10 | 18 097 | 0.46 ms | 18 010 | 0.45-0.47 ms |
| 50 | 18 029 | 2.7 ms | 17 850 | 2.8 ms |
| 200 | 17 801 | 11.6 ms | 17 655 | 11.6-11.9 ms |
| 1000 | 17 578 | 1.06-1.22 s | 17 458 | 1.23-1.39 s |

*Conditions: 2026-11-18 23:37, release `-O2` without PGO, coraine `fe7019c7` (#589), `corDB` on disk (`--dbDir`), one physical core. The data was 100 small `Vehicle` entities (speed, brand, location), queried with `limit=20`, using wrk `-t8` for 10 s per point on 15 other cores. The two libraries ran in ABBA order, and each figure is the mean of two runs. The `corHttp` column of the table above was not re-measured, and the two tables use different data, so compare their shape, not their rates.*

The rate stays flat, down 3 % from 10 to 1000 clients, and the two libraries give the same numbers. The patch fixes the stall and costs nothing. At 1000 clients the tail is the queue: 1 000 connections on a core serving ~17 500 requests a second wait ~57 ms on average, and wrk's p99 catches the ones served last.

### Every scenario, 2026-12-17

Every `perfRun.sh` scenario on all four builds, one core, medians of three runs, requests/s. The last
four columns compare with the tables these replaced (2026-12-12, coraine `f120306c` - in the
[history](history/performance.md)):

| One core | libmicrohttpd, `corDB` | `corHttp`, `corDB` | libmicrohttpd, `mongoc` | `corHttp`, `mongoc` | libmicrohttpd, `corDB`: vs 12-12 | `corHttp`, `corDB`: vs 12-12 | libmicrohttpd, `mongoc`: vs 12-12 | `corHttp`, `mongoc`: vs 12-12 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 100 055 | 93 530 | 21 440 | 18 422 | +4.2 % | +6.4 % | +5.0 % | +5.2 % |
| query, 20 entities | 23 589 | 23 238 | 9 116 | 8 508 | +4.3 % | +2.4 % | +3.8 % | +5.7 % |
| query, 100 entities | 5 554 | 5 676 | 2 054 | 2 060 | +2.9 % | +4.1 % | +4.1 % | +3.9 % |
| query, 20 entities, 200 connections | 23 485 | 23 367 | 9 315 | 7 860 | +3.8 % | +3.8 % | +5.8 % | +5.7 % |
| retrieve | 113 829 | 106 607 | 25 245 | 20 849 | +4.3 % | +5.2 % | +4.2 % | +5.8 % |
| PATCH, 50 connections | 106 455 | 97 465 | 14 707 | 13 036 | +8.1 % | +8.7 % | +8.5 % | +6.6 % |
| create | 65 454 | 63 495 | 24 285 | 19 541 | +14.5 % | +15.3 % | +7.9 % | +6.6 % |
| merge | 94 815 | 86 227 | 17 059 | 15 390 | +31.3 % | +21.2 % | +5.0 % | +5.3 % |
| delete | 129 955 | 115 407 | 21 020 | 17 285 | +9.9 % | +3.3 % | +6.6 % | +5.4 % |
| batch update (20) | 11 295 | 12 996 | 5 747 | 5 793 | +7.9 % | +7.2 % | +4.6 % | +14.9 % |
| batch create (20) | 7 076 | 8 126 | 6 969 | 6 797 | +17.2 % | +14.3 % | +3.6 % | +5.8 % |
| batch delete (20) | 24 818 | 33 430 | 8 633 | 8 543 | +3.8 % | +4.4 % | +3.2 % | +2.8 % |
| PATCH, 1 subscriber | 35 766 | 35 787 | 9 738 | 9 332 | +60.4 % | -17.1 % | +16.7 % | +13.5 % |
| PATCH, ~210 subscriptions | 32 430 | 32 445 | 9 489 | 8 904 | +56.4 % | -13.7 % | +19.2 % | +12.8 % |
| PATCH, 10 subscribers (10 notifications a PATCH) | 5 807 | 5 818 | 3 069 | 2 903 | +90.6 % | -15.9 % | -11.9 % | -12.8 % |

**Every scenario without notifications is 2 - 17 % faster than on 12-12** on every build (merge on corDB +21 - 31 %),
the work merged in between - 0.11.0's code. **The notifications changed path**: since 2026-12-14 a notification is
sent by the notification sender (`--notifyThreads`: one thread here) on both HTTP
servers - before, libmicrohttpd sent it
on its I/O thread, holding up every connection on it, and the built-in server from its own coroutine loop. On one
core the two servers now notify at the same rate: libmicrohttpd +56 - 91 % on corDB, the built-in server -14 - 17 %;
on mongoc +13 - 19 % with one subscriber and -12 - 13 % with ten.

**On one core the built-in server notifies faster without the sender**: the sender's thread shares the core with
the event loop, and each notification crosses from one to the other. `--notifyThreads` -1 (the default: one
thread here) against 0 (the loop's thread sends), the built-in server, `--httpLoops 1`, `corDB` with `--dbDir`,
the build and placement of the table above, runs -1, 0, 0, -1 (2026-12-24, coraine `fde4a1ea`):

| One core, `corHttp` + `corDB` | `-1`: requests/s | `0`: requests/s | 0 vs -1 | p99, -1 | p99, 0 |
|---|---:|---:|---:|---:|---:|
| PATCH, 1 subscriber | 36 491 / 35 860 | 45 621 / 45 050 | +25.3 % | 2 291 / 2 336 µs | 1 196 / 1 228 µs |
| PATCH, ~210 subscriptions | 32 963 / 32 401 | 39 874 / 38 979 | +20.6 % | 2 081 / 2 088 µs | 1 352 / 1 396 µs |
| PATCH, 10 subscribers | 5 784 / 5 739 | 7 233 / 7 057 | +24.0 % | 9 047 / 8 779 µs | 7 634 / 8 212 µs |
| PATCH, no subscription | 94 167 / 94 823 | 95 851 / 95 502 | +1.3 % | 623 / 601 µs | 566 / 573 µs |
| retrieve | 106 862 / 107 402 | 107 090 / 103 532 | -1.7 % | 516 / 505 µs | 523 / 521 µs |
| query, 20 entities | 23 365 / 23 653 | 23 669 / 23 720 | +0.8 % | 2 105 / 2 099 µs | 2 082 / 2 076 µs |

The -14 - 17 % of the table above is this hand-off: without it the built-in server notifies 45 300 times a second
with one subscriber, against 43 200 on 12-12 (from the table above). On more than one core it has not been measured;
with a receiver that is slow to answer the sender keeps the writes going ([Subscriptions](#subscriptions)).

| | |
|---|---|
| Source | coraine `41325a93` (`main` `518da9a1`, 0.11.0+dev, with perf-script and doc changes only) and the libraries' `main` |
| Builds | `make pgo PGO_RESTORE_DEBUG=0` + `make install_pgo`, once with libmicrohttpd and once with `COR_HTTP_SERVER=builtin`, each trained by `pgoTrain.sh`; no `COR_T_ON` marker in the broker or its plugins |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states **deep**; no browser running |
| Load | `perfRun.sh`, `PERF_BROKER_CORES=1` (the broker on CPU 0), 5 s x 3 per scenario, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` (those scenarios not reported); `--httpLoops 1` on `corHttp` |
| Store | `corDB` on disk (`--dbDir`, the default `--dbSync`, emptied before every run, in a directory the desktop's file indexer skips), the load generator on CPUs 1-15; `mongoc` against MongoDB 9.0 (`mongo:9.0`, standalone - MongoDB's default write concern: a write acknowledged once in the journal's buffer, synced every 100 ms) in a container on the host network, `--cpuset-cpus 1-7`, `PERF_RESERVED_CORES=7`, the load generator on CPUs 8-15 |
| Runs | 2026-12-16 21:45-23:23 libmicrohttpd (`corDB`, then `mongoc`), 2026-12-17 03:58-05:32 `corHttp` (the same); each run waited for the load average to drop below 1.5 |

Measured again 2026-12-27: `mongoc` (coraine `f19f6a26`) within -4.2 - +3.7 % on both servers (with `--dbCoroutines`:
[mongoc coroutines](#mongoc-coroutines)); `corDB` (coraine `6a803a44`, `wrk` on CPUs 1-15 as here) -4.4 - +5.1 % on
libmicrohttpd and -0.4 - +9.3 % on `corHttp`, whose notifying `PATCH`es are 21 - 31 % faster (its sender is on the HTTP loop
since 2026-12-25): [every figure](history/performance.md#2026-12-27---cordbs-lower-rates-the-load-generators-place).

**Core scaling** (`coreScale.sh`: `limit=20` queries on its own fixture, libmicrohttpd, `ramDB`,
2026-12-16): 24 442 requests/s on one physical core, 46 645 on two, 81 063 on four,
141 870 on eight - 5.8 times one core's rate on eight.

### Profile-guided: `make pgo`

A release build compiled twice: once instrumented (`-fprofile-generate`), run through the work it is
measured on (`test/perf/pgoTrain.sh`: perfRun's request shapes, a write that notifies, the three-broker
chain in all three modes), then again with the profile (`-fprofile-use`) - the compiler lays out the
hot paths together and the cold ones out of the way, and inlines and unrolls where the profile says
it pays. Every library is in it, and the broker's own code: since #307 (2026-10-09) the profile flags
reach the broker's sources too (`COR_C_FLAGS_RELEASE`); before it CMake's `CMAKE_C_FLAGS_RELEASE`
replaced them and only the libraries were profile-guided.

**2026-10-09/10, the broker's own code profile-guided since #307.** Against the same source and flags
without the profile:

| | |
|---|---|
| Source | coraine `e289dc6c` (`main`); [corBase](https://github.com/SEAMWARE-cor/corBase) `d6fcc0a`, [corLog](https://github.com/SEAMWARE-cor/corLog) `339e2f3`, [corAlloc](https://github.com/SEAMWARE-cor/corAlloc) `c328237`, [corArgs](https://github.com/SEAMWARE-cor/corArgs) `48e963b`, [corHash](https://github.com/SEAMWARE-cor/corHash) `d25d65b`, corTree `9d63d52`, [corJson](https://github.com/SEAMWARE-cor/corJson) `bd0c7b4`, [corProm](https://github.com/SEAMWARE-cor/corProm) `f20d9ab`, corHttp `cfc49f2`, [corBridge](https://github.com/SEAMWARE-cor/corBridge) `1a57ea7`, [corPlugin](https://github.com/SEAMWARE-cor/corPlugin) `86d0726`, [corRest](https://github.com/SEAMWARE-cor/corRest) `27944dc`, [corJsonld](https://github.com/SEAMWARE-cor/corJsonld) `c7bfcde`, [corNgsild](https://github.com/SEAMWARE-cor/corNgsild) `5cfed34`, corDB `9ae7c0d` - every one at its `main` |
| Builds | **without**: `make release`; **PGO**: `make pgo PGO_RESTORE_DEBUG=0` (as the Docker image), trained by `pgoTrain.sh` with every step completing. Each with `COR_HTTP_SERVER=builtin` and with libmicrohttpd (the default, as the Docker image and the packages); every library release, the libraries rebuilt from clean for each `make release`. The broker's 21 targets compiled with `-fprofile-use`, 154 profile files (`.gcda`) for the broker's own sources, `.text.hot` sections in 25 of its objects (none in the build without) |
| Machine | AMD Ryzen 9 8940HX (16 cores / 32 threads), 60 GiB, Linux 7.0, glibc 2.43, gcc 15.2.0; governor `powersave` (amd-pstate-epp, `balance_performance`), boost on, idle states **deep** - as the machine ships (not changed: it needs root) |
| Load | `test/perf/perfRun.sh corDB`, `PERF_BROKER_CORES=1` (the broker on CPU 0, wrk on CPUs 1-15), 5 s x 3 per scenario (perfRun's defaults), a run's figure the median of its three; `--httpLoops 1` on the built-in server; the delete scenarios' wrk ceiling cut from 60 s to 3 s as in "The request arena's sizes" (the rate is `Consumed/sec`, the same either way); perfRun's rare-type and larger-store scenarios with `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000` and not reported |
| Store | `corDB` in RAM (no `--dbDir`), as the table of 2026-10-02 below; the libmicrohttpd PGO build also with `--dbDir` on the local NVMe disk (ext4 on LUKS), `--dbSync interval` (the default) - the durable configuration |
| Runs | three per build, interleaved (without, PGO, without, ...): built-in server 2026-10-09 22:50-23:38, libmicrohttpd 23:38-00:25, libmicrohttpd PGO `--dbDir` 00:25-00:50; every run started with no browser running, no other broker, test or load generator, and the load average below 1 |

Requests/s: the median of the three runs, ± half the spread of the three:

| One core, built-in server, `corDB` in RAM | without | **PGO** | | p99 ms, without / PGO |
|---|---:|---:|---:|---:|
| query, 1 entity | 75 408 (±1.3 %) | **80 457** (±1.5 %) | +6.7 % | 0.71 / 0.66 |
| query, 20 entities | 11 597 (±1.6 %) | **12 310** (±1.2 %) | +6.1 % | 4.22 / 3.95 |
| query, 100 entities | 2 510 (±1.3 %) | **2 737** (±0.9 %) | +9.0 % | 19.27 / 17.65 |
| query, 20 entities, 200 connections | 11 580 (±1.5 %) | **12 350** (±0.9 %) | +6.6 % | 17.70 / 16.48 |
| retrieve | 84 276 (±0.7 %) | **88 391** (±1.2 %) | +4.9 % | 0.65 / 0.62 |
| PATCH, 50 connections | 99 371 (±0.9 %) | **105 918** (±0.6 %) | +6.6 % | 0.55 / 0.52 |
| create | 64 129 (±0.5 %) | **68 981** (±1.2 %) | +7.6 % | 0.87 / 0.81 |
| merge | 76 901 (±0.9 %) | **80 386** (±0.8 %) | +4.5 % | 0.69 / 0.66 |
| delete | 110 834 (±2.6 %) | **116 330** (±2.9 %) | +5.0 % | 0.48 / 0.48 |
| batch update (20) | 12 445 (±2.0 %) | **13 649** (±1.4 %) | +9.7 % | 4.01 / 3.58 |
| batch create (20) | 8 884 (±1.1 %) | **9 801** (±1.7 %) | +10.3 % | 5.59 / 5.12 |
| batch delete (20) | 29 635 (±1.1 %) | **30 399** (±1.2 %) | +2.6 % | 1.70 / 1.65 |
| PATCH, 1 subscriber | 40 046 (±1.6 %) | **43 168** (±3.4 %) | +7.8 % | 1.36 / 1.25 |
| PATCH, ~210 subscriptions | 37 188 (±1.8 %) | **39 599** (±3.4 %) | +6.5 % | 1.40 / 1.31 |

| One core, libmicrohttpd, `corDB` | without, in RAM | **PGO**, in RAM | | **PGO**, `--dbDir` | `--dbDir` vs in RAM | p99 ms, without / PGO / PGO `--dbDir` |
|---|---:|---:|---:|---:|---:|---:|
| query, 1 entity | 77 951 (±0.5 %) | **81 083** (±0.9 %) | +4.0 % | **82 672** (±0.6 %) | +2.0 % | 0.69 / 0.65 / 0.66 |
| query, 20 entities | 11 596 (±0.4 %) | **12 536** (±0.5 %) | +8.1 % | **12 577** (±1.0 %) | +0.3 % | 4.20 / 3.88 / 3.91 |
| query, 100 entities | 2 540 (±0.4 %) | **2 742** (±9.4 %) | +8.0 % | **2 750** (±9.9 %) | +0.3 % | 19.01 / 18.00 / 17.56 |
| query, 20 entities, 200 connections | 11 544 (±0.3 %) | **12 477** (±0.8 %) | +8.1 % | **12 477** (±0.7 %) | +0.0 % | 19.01 / 16.50 / 16.54 |
| retrieve | 87 834 (±1.2 %) | **91 141** (±0.3 %) | +3.8 % | **90 916** (±0.4 %) | -0.2 % | 0.60 / 0.58 / 0.58 |
| PATCH, 50 connections | 109 111 (±0.6 %) | **115 173** (±0.2 %) | +5.6 % | **104 400** (±0.5 %) | -9.4 % | 0.52 / 0.48 / 0.54 |
| create | 66 137 (±0.1 %) | **69 936** (±1.0 %) | +5.7 % | **54 707** (±0.9 %) | -21.8 % | 0.82 / 0.77 / 4.37 |
| merge | 80 911 (±0.8 %) | **84 160** (±1.5 %) | +4.0 % | **78 548** (±0.7 %) | -6.7 % | 0.65 / 0.63 / 0.69 |
| delete | 127 055 (±1.0 %) | **128 309** (±1.0 %) | +1.0 % | **126 714** (±2.4 %) | -1.2 % | 0.44 / 0.43 / 0.44 |
| batch update (20) | 11 250 (±2.0 %) | **12 038** (±0.9 %) | +7.0 % | **10 022** (±1.0 %) | -16.7 % | 4.46 / 4.22 / 5.45 |
| batch create (20) | 7 869 (±0.5 %) | **8 470** (±0.6 %) | +7.6 % | **5 873** (±0.8 %) | -30.7 % | 6.34 / 5.99 / 21.61 |
| batch delete (20) | 24 850 (±0.6 %) | **25 325** (±0.9 %) | +1.9 % | **23 814** (±0.2 %) | -6.0 % | 3.06 / 2.93 / 3.26 |
| PATCH, 1 subscriber | 21 868 (±1.3 %) | **22 670** (±1.7 %) | +3.7 % | **22 043** (±0.9 %) | -2.8 % | 2.72 / 2.28 / 2.97 |
| PATCH, ~210 subscriptions | 20 800 (±2.6 %) | **21 741** (±0.9 %) | +4.5 % | **21 416** (±1.7 %) | -1.5 % | 2.52 / 2.39 / 2.66 |

- **PGO, built-in server: +2.6 % (batch delete) to +10.3 % (batch create)**, every scenario.
  The three runs of the two builds do not overlap on any scenario.
- **PGO, libmicrohttpd: +1.0 % (delete) to +8.1 % (query, 20 entities)**.
- **Query, 100 entities, libmicrohttpd PGO**: one of the three runs of each store low (2 245 in RAM,
  2 216 on disk; the other two 2 742-2 762), which is the ±9.4 % and ±9.9 %; without it the spread
  is ±0.3 %.
- **Against the 2026-10-02 table below** (another day, other sources): the builds without the profile
  within -5.3 % (query, 1 entity) to +3.5 % (create); PGO lower on reads (query, 20 entities 12 310
  against 12 702; retrieve 88 391 against 90 200) and higher on writes (`PATCH`, 50 connections 105 918
  against 100 851; create 68 981 against 64 417).
- **`--dbDir` against RAM, the same PGO build: reads within -0.2 % to +2.0 %; writes -1.2 % (delete) to
  -30.7 % (batch create)**, the store growing and snapshotting the most there ("corDB on disk: what
  persistence costs").

**2026-10-02, the libraries only** (before #307 the broker's own code was compiled without the profile -
the flags did not reach it). One core, `corDB` in RAM, built-in server:

| One core | without | **PGO** | |
|---|---:|---:|---:|
| query, 1 entity | 79 657 | **83 452** | +4.8 % |
| query, 20 entities | 11 574 | **12 702** | +9.7 % |
| query, 100 entities | 2 566 | **2 780** | +8.3 % |
| retrieve | 86 546 | **90 200** | +4.2 % |
| PATCH, 50 connections | 98 453 | **100 851** | +2.4 % |
| create | 61 965 | **64 417** | +4.0 % |
| merge | 80 039 | **83 557** | +4.4 % |
| delete | 115 624 | **117 100** | +1.3 % |
| batches of 20 (update / create / delete) | | | +3.2 / +5.3 / +1.8 % |

The Docker image and the nightly performance job are built this way.

Every library the broker links is built in the broker's flavour: `make release`, `make pgo` and
`make tune` build all of them as release (the foundation libraries corBase, corLog, corAlloc,
corArgs, corHash, corTree, corJson, corProm and corHttp included), `make di` as debug, and a release
build fails if the broker or a plugin carries code compiled with `COR_T_ON` (traces). The nightly
performance job has linked release foundation libraries since 2026-10-03 (`make pgo`); before that
(`make i`) they were the debug ones `bootstrap.sh` builds, traces compiled in.

2026-10-02, the libraries only: user-space instructions per request: retrieve -4.5 %, PATCH -3.5 %, a 20-entity query -6.4 %. The
three-broker chain, 16 callers, cor:// end to end: +4 % (small entity), +10-15 % (20 attributes); one
caller, HTTP in front and cor:// between: p50 95 -> 69 µs. Nothing slower.

### The request arena's sizes

Every request allocates in its own arena: it starts in an inline buffer inside the request state
(`CorRestState.kallocBuffer`, 8 KiB) and grows in chunks (`allocSize`, 256 KiB, the 4th argument of
`corAllocBufferInit` in corRest's `corRestStateInit.c`); everything is freed at once when the request
ends. Swept on 2026-10-08: the chunk at 16, 32, 64, 128, 256 KiB and 1 MiB with the inline buffer at
8 KiB, and the inline buffer at 4, 8, 16 and 32 KiB with the chunk at 256 KiB.

Every configuration was measured the same way, only the two sizes in corRest's source differing:

| | |
|---|---|
| Machine | AMD Ryzen 9 8940HX (16 cores / 32 threads), 60 GiB, Linux 7.0, glibc 2.43, gcc 15.2.0; governor `powersave`, idle states **deep** |
| Build | `make i`: every library and the broker `-O2` release (the libraries under corRest included, rebuilt `BUILD=release`; `corDB.so` from `obj/release`), **no PGO**, libmicrohttpd, coraine `21b18c1c`, corRest `9e2dfac` + the two sizes |
| Store | `--database corDB --dbDir` on the local NVMe disk (ext4), `--dbSync interval` (the default) - the durable configuration; `--troe none` |
| Load | `test/perf/perfRun.sh corDB`, `PERF_BROKER_CORES=2` (the broker on CPUs 0-1, wrk on 2-15), `PERF_DURATION=4s`, `PERF_REPEATS=3` (the median), `PERF_ENTITIES=100` |
| Counters | after each perfRun, a broker started the same way with perfRun's 100-entity fixture: `perf stat -e instructions,cycles -p` over a 4 s wrk run per scenario (c50), divided by the requests wrk counted - whole process, every thread; then a second broker started under `strace -f --seccomp-bpf` for `mmap`, `munmap`, `brk` and `mremap` per request over 2 s windows |
| Noise | the default 256 KiB / 8 KiB measured three times: A before the sweep, B and C after it |

The three default runs differ in one thing: perfRun's two delete scenarios give wrk `-d60s` as a
ceiling and read `Consumed/sec` over the real span, and wrk sleeps the whole ceiling regardless - so
for B, C and every other configuration a `wrk` wrapper on `PATH` cut that one argument to `-d3s`
(the 40 000-entity pool is gone in under a second). A ran with 60 s; its delete rates are within the
spread of B and C.

Requests/s, the change against the mean of A, B and C; for the default, ± half the spread of the
three runs:

| chunk | 16 KiB | 32 KiB | 64 KiB | 128 KiB | **256 KiB** (A / B / C) | 1 MiB |
|---|---:|---:|---:|---:|---:|---:|
| `GET /entities/{id}`, c50 | 161 349 (-4.3 %) | 164 620 (-2.3 %) | 170 187 (+1.0 %) | 166 705 (-1.1 %) | **168 512** (±0.6 %) | 167 426 (-0.6 %) |
| query `limit=1`, c50 | 145 694 (-4.3 %) | 150 904 (-0.9 %) | 151 345 (-0.6 %) | 150 652 (-1.0 %) | **152 238** (±0.2 %) | 152 762 (+0.3 %) |
| query `limit=20`, c50 | 21 786 (-3.1 %) | 21 795 (-3.0 %) | 22 198 (-1.2 %) | 21 772 (-3.1 %) | **22 476** (±1.7 %) | 22 009 (-2.1 %) |
| query `limit=20`, c200 | 21 258 (-3.2 %) | 21 942 (-0.1 %) | 22 152 (+0.9 %) | 22 022 (+0.3 %) | **21 960** (±0.8 %) | 22 035 (+0.3 %) |
| query `limit=100`, c50 | 4 340 (-13.3 %) | 4 578 (-8.5 %) | 5 007 (+0.0 %) | 4 998 (-0.2 %) | **5 006** (±0.3 %) | 5 009 (+0.1 %) |
| `PATCH .../attrs`, c50 | 171 898 (-2.5 %) | 175 669 (-0.3 %) | 176 942 (+0.4 %) | 176 157 (-0.1 %) | **176 274** (±0.8 %) | 177 998 (+1.0 %) |
| merge, c50 | 122 721 (-3.6 %) | 125 831 (-1.1 %) | 127 716 (+0.3 %) | 126 234 (-0.8 %) | **127 275** (±0.9 %) | 130 518 (+2.5 %) |
| batch update (20), c50 | 15 147 (-3.8 %) | 15 521 (-1.4 %) | 15 259 (-3.1 %) | 15 701 (-0.3 %) | **15 745** (±0.6 %) | 15 791 (+0.3 %) |
| create, c50 | 85 573 (-2.5 %) | 89 462 (+1.9 %) | 88 097 (+0.3 %) | 89 027 (+1.4 %) | **87 800** (±1.1 %) | 88 663 (+1.0 %) |
| batch create (20), c50 | 9 108 (-9.2 %) | 9 710 (-3.3 %) | 9 830 (-2.1 %) | 9 713 (-3.2 %) | **10 036** (±0.7 %) | 10 122 (+0.9 %) |
| `DELETE`, c50 | 201 699 (-2.9 %) | 210 871 (+1.5 %) | 206 300 (-0.7 %) | 204 922 (-1.3 %) | **207 661** (±3.3 %) | 209 816 (+1.0 %) |
| batch delete (20), c50 | 36 110 (-3.2 %) | 37 943 (+1.7 %) | 38 686 (+3.7 %) | 38 126 (+2.2 %) | **37 311** (±0.8 %) | 36 795 (-1.4 %) |
| `PATCH`, 1 subscriber, c50 | 40 585 (-2.4 %) | 41 210 (-0.9 %) | 40 952 (-1.5 %) | 40 881 (-1.6 %) | **41 564** (±2.0 %) | 40 634 (-2.2 %) |
| `PATCH`, ~210 subscriptions, c50 | 37 878 (-2.2 %) | 38 628 (-0.2 %) | 38 429 (-0.7 %) | 38 292 (-1.1 %) | **38 711** (±2.1 %) | 37 932 (-2.0 %) |

p99 (ms), the same runs:

| chunk | 16 KiB | 32 KiB | 64 KiB | 128 KiB | **256 KiB** (A / B / C) | 1 MiB |
|---|---:|---:|---:|---:|---:|---:|
| `GET /entities/{id}`, c50 | 0.42 | 0.35 | 0.32 | 0.35 | 0.34 / 0.36 / 0.38 | 0.34 |
| query `limit=1`, c50 | 0.61 | 0.36 | 0.38 | 0.39 | 0.61 / 0.40 / 0.43 | 0.36 |
| query `limit=20`, c50 | 2.64 | 2.65 | 2.41 | 3.44 | 2.54 / 3.86 / 2.67 | 2.35 |
| query `limit=20`, c200 | 12.22 | 10.66 | 9.46 | 10.18 | 10.09 / 9.69 / 10.67 | 9.55 |
| query `limit=100`, c50 | 11.76 | 11.49 | 11.49 | 11.80 | 10.79 / 9.75 / 11.17 | 10.06 |
| `PATCH .../attrs`, c50 | 0.55 | 0.73 | 0.97 | 0.80 | 0.41 / 1.81 / 0.72 | 0.66 |
| `PATCH .../attrs`, c1 | 0.03 | 0.04 | 0.03 | 0.04 | 0.04 / 0.03 / 0.03 | 0.03 |
| merge, c50 | 1.93 | 0.89 | 1.01 | 0.94 | 0.88 / 0.81 / 0.51 | 1.12 |
| batch update (20), c50 | 5.98 | 5.11 | 6.04 | 7.11 | 6.21 / 5.50 / 5.66 | 5.48 |
| create, c50 | 5.00 | 4.75 | 4.44 | 4.04 | 4.04 / 3.67 / 4.06 | 4.11 |
| create, c1 | 1.09 | 1.00 | 1.17 | 1.14 | 1.03 / 1.03 / 1.16 | 0.98 |
| batch create (20), c50 | 12.09 | 12.25 | 12.48 | 13.22 | 12.29 / 12.01 / 11.69 | 11.03 |
| `DELETE`, c50 | 0.29 | 0.32 | 0.32 | 0.33 | 0.32 / 0.29 / 0.32 | 0.28 |
| batch delete (20), c50 | 1.87 | 3.87 | 2.15 | 2.58 | 3.41 / 2.02 / 3.08 | 5.61 |
| `PATCH`, 1 subscriber, c50 | 1.77 | 1.54 | 1.59 | 1.58 | 1.61 / 1.81 / 1.54 | 1.53 |
| `PATCH`, ~210 subscriptions, c50 | 2.00 | 1.51 | 1.63 | 1.85 | 1.73 / 1.49 / 1.71 | 1.58 |

Per request (the counters below) and memory:

| chunk | 16 KiB | 32 KiB | 64 KiB | 128 KiB | **256 KiB** (A / B / C) | 1 MiB |
|---|---:|---:|---:|---:|---:|---:|
| retrieve, instructions | 108 628 | 108 866 | 108 492 | 108 566 | 108 767 / 108 501 / 108 976 | 108 574 |
| retrieve, cycles | 57 721 | 57 485 | 57 864 | 57 901 | 57 802 / 57 458 / 58 083 | 57 727 |
| query `limit=20`, instructions | 1 502 188 | 1 500 899 | 1 499 467 | 1 500 744 | 1 500 962 / 1 500 710 / 1 500 002 | 1 500 511 |
| query `limit=20`, cycles | 447 945 | 445 174 | 448 050 | 449 382 | 448 803 / 451 230 / 449 843 | 452 306 |
| query `limit=100`, instructions | 7 553 039 | 7 560 024 | 7 646 750 | 7 639 317 | 7 457 505 / 7 458 261 / 7 688 447 | 7 292 726 |
| query `limit=100`, cycles | 2 376 829 | 2 388 772 | 2 496 427 | 2 502 009 | 2 277 955 / 2 289 715 / 2 548 295 | 2 074 937 |
| `PATCH`, instructions | 81 185 | 81 353 | 80 940 | 81 328 | 81 020 / 81 133 / 81 319 | 81 210 |
| `PATCH`, cycles | 54 691 | 54 468 | 54 182 | 55 162 | 54 894 / 55 157 / 54 733 | 55 729 |
| batch update (20), instructions | 1 456 912 | 1 461 523 | 1 454 823 | 1 471 748 | 1 459 899 / 1 461 565 / 1 461 419 | 1 458 893 |
| batch update (20), cycles | 613 331 | 616 309 | 608 025 | 634 713 | 614 476 / 619 026 / 611 005 | 616 403 |
| RSS after the counters' load, MiB | 64 | 68 | 65 | 38 | 49 / 62 / 56 | 51 |
| peak RSS during perfRun, MiB | 1911 | 2049 | 2064 | 2057 | 2073 / 2122 / 2141 | 2161 |


| inline | 4 KiB | **8 KiB** (A / B / C) | 16 KiB | 32 KiB |
|---|---:|---:|---:|---:|
| `GET /entities/{id}`, c50 | 172 896 (+2.6 %) | **168 512** (±0.6 %) | 171 524 (+1.8 %) | 168 731 (+0.1 %) |
| query `limit=1`, c50 | 154 464 (+1.5 %) | **152 238** (±0.2 %) | 153 346 (+0.7 %) | 153 531 (+0.8 %) |
| query `limit=20`, c50 | 22 152 (-1.4 %) | **22 476** (±1.7 %) | 22 200 (-1.2 %) | 22 129 (-1.5 %) |
| query `limit=20`, c200 | 22 077 (+0.5 %) | **21 960** (±0.8 %) | 21 850 (-0.5 %) | 22 185 (+1.0 %) |
| query `limit=100`, c50 | 4 978 (-0.6 %) | **5 006** (±0.3 %) | 4 984 (-0.4 %) | 5 032 (+0.5 %) |
| `PATCH .../attrs`, c50 | 176 369 (+0.1 %) | **176 274** (±0.8 %) | 176 126 (-0.1 %) | 176 095 (-0.1 %) |
| merge, c50 | 131 288 (+3.2 %) | **127 275** (±0.9 %) | 128 971 (+1.3 %) | 128 734 (+1.1 %) |
| batch update (20), c50 | 15 968 (+1.4 %) | **15 745** (±0.6 %) | 15 649 (-0.6 %) | 15 920 (+1.1 %) |
| create, c50 | 90 609 (+3.2 %) | **87 800** (±1.1 %) | 89 407 (+1.8 %) | 88 981 (+1.3 %) |
| batch create (20), c50 | 10 104 (+0.7 %) | **10 036** (±0.7 %) | 10 210 (+1.7 %) | 9 917 (-1.2 %) |
| `DELETE`, c50 | 205 726 (-0.9 %) | **207 661** (±3.3 %) | 222 069 (+6.9 %) | 194 246 (-6.5 %) |
| batch delete (20), c50 | 37 583 (+0.7 %) | **37 311** (±0.8 %) | 37 829 (+1.4 %) | 36 777 (-1.4 %) |
| `PATCH`, 1 subscriber, c50 | 41 167 (-1.0 %) | **41 564** (±2.0 %) | 41 568 (+0.0 %) | 41 247 (-0.8 %) |
| `PATCH`, ~210 subscriptions, c50 | 38 557 (-0.4 %) | **38 711** (±2.1 %) | 38 808 (+0.3 %) | 38 291 (-1.1 %) |

p99 (ms), the same runs:

| inline | 4 KiB | **8 KiB** (A / B / C) | 16 KiB | 32 KiB |
|---|---:|---:|---:|---:|
| `GET /entities/{id}`, c50 | 0.32 | 0.34 / 0.36 / 0.38 | 0.34 | 0.32 |
| query `limit=1`, c50 | 0.41 | 0.61 / 0.40 / 0.43 | 0.36 | 0.42 |
| query `limit=20`, c50 | 2.70 | 2.54 / 3.86 / 2.67 | 2.52 | 2.31 |
| query `limit=20`, c200 | 9.56 | 10.09 / 9.69 / 10.67 | 9.43 | 9.36 |
| query `limit=100`, c50 | 11.04 | 10.79 / 9.75 / 11.17 | 11.13 | 10.41 |
| `PATCH .../attrs`, c50 | 0.39 | 0.41 / 1.81 / 0.72 | 0.77 | 0.51 |
| `PATCH .../attrs`, c1 | 0.03 | 0.04 / 0.03 / 0.03 | 0.03 | 0.03 |
| merge, c50 | 0.57 | 0.88 / 0.81 / 0.51 | 0.78 | 0.72 |
| batch update (20), c50 | 5.82 | 6.21 / 5.50 / 5.66 | 6.44 | 4.85 |
| create, c50 | 3.96 | 4.04 / 3.67 / 4.06 | 4.20 | 4.58 |
| create, c1 | 1.00 | 1.03 / 1.03 / 1.16 | 1.07 | 1.05 |
| batch create (20), c50 | 13.29 | 12.29 / 12.01 / 11.69 | 12.51 | 11.84 |
| `DELETE`, c50 | 0.29 | 0.32 / 0.29 / 0.32 | 0.30 | 0.32 |
| batch delete (20), c50 | 2.02 | 3.41 / 2.02 / 3.08 | 2.03 | 2.73 |
| `PATCH`, 1 subscriber, c50 | 1.59 | 1.61 / 1.81 / 1.54 | 1.61 | 1.50 |
| `PATCH`, ~210 subscriptions, c50 | 1.64 | 1.73 / 1.49 / 1.71 | 1.60 | 1.53 |

Per request (the counters below) and memory:

| inline | 4 KiB | **8 KiB** (A / B / C) | 16 KiB | 32 KiB |
|---|---:|---:|---:|---:|
| retrieve, instructions | 108 774 | 108 767 / 108 501 / 108 976 | 108 612 | 108 748 |
| retrieve, cycles | 58 417 | 57 802 / 57 458 / 58 083 | 58 476 | 57 791 |
| query `limit=20`, instructions | 1 500 893 | 1 500 962 / 1 500 710 / 1 500 002 | 1 499 687 | 1 500 072 |
| query `limit=20`, cycles | 446 900 | 448 803 / 451 230 / 449 843 | 451 681 | 448 846 |
| query `limit=100`, instructions | 7 667 982 | 7 457 505 / 7 458 261 / 7 688 447 | 7 677 462 | 7 460 278 |
| query `limit=100`, cycles | 2 537 446 | 2 277 955 / 2 289 715 / 2 548 295 | 2 545 081 | 2 277 983 |
| `PATCH`, instructions | 81 594 | 81 020 / 81 133 / 81 319 | 81 079 | 81 177 |
| `PATCH`, cycles | 55 903 | 54 894 / 55 157 / 54 733 | 54 997 | 54 947 |
| batch update (20), instructions | 1 455 258 | 1 459 899 / 1 461 565 / 1 461 419 | 1 452 539 | 1 455 459 |
| batch update (20), cycles | 610 346 | 614 476 / 619 026 / 611 005 | 607 655 | 606 221 |
| RSS after the counters' load, MiB | 42 | 49 / 62 / 56 | 53 | 44 |
| peak RSS during perfRun, MiB | 2111 | 2073 / 2122 / 2141 | 2130 | 2075 |


**What it shows:**

- **A chunk below 64 KiB is slower.** 16 KiB: query `limit=100` −13 %, batch create −9 %, retrieve and
  query `limit=1` −4 %, almost every scenario below the default. 32 KiB: query `limit=100` −8.5 %,
  retrieve −2.3 %. A 100-entity response is ~55 KB, more than one chunk of either.
- **64 KiB to 1 MiB: every c50 scenario within ~3 % of the default.** Query `limit=20` is below the
  default's mean in every other configuration, the three inline sizes at 256 KiB included (−1.2 to
  −1.5 %) - it does not follow the chunk.
- **`PATCH` with one connection: the instructions are the same; the cycles are not.** A broker on each size with
  one wrk connection (`wrk -t1 -c1`, `patchAttr.lua`, 4 s, `perf stat -p`):

  | `PATCH .../attrs`, c1, a request | 64 KiB | 256 KiB |
  |---|---:|---:|
  | instructions | 90 773 | 90 316 |
  | cycles | 70 257 | 80 881 |
  | cache misses (`cache-misses`) | 337 | 420 |
  | L1d load misses | 2 471 | 2 508 |
  | dTLB load misses | 4.0 | 3.4 |
  | page faults | 0.006 | 0.008 |
  | `mmap` / `munmap` / `brk` / `madvise` | 0 | 0 |
- **The inline buffer: no clear winner.** 4 KiB is up to +3.2 % (retrieve +2.6 %, merge and create
  +3.2 %) - above the default's spread for those three, measured once; 16 and 32 KiB within ~2 % but
  for `DELETE` (+6.9 % at 16 KiB, −6.5 % at 32 KiB), the scenario whose three default runs spread 6.6 %.
- **No size makes the allocator call the kernel.** `mmap`, `munmap`, `brk` and `mremap` per request in
  the steady state: 0.0000 (four decimals) for every configuration and scenario, 1 MiB included -
  glibc's mmap threshold is dynamic: the first freed mmapped block raises it to that block's size,
  and from then on the chunks come from the heap.
- **Memory does not follow the sizes.** RSS after the counters' load is 38-68 MiB for every
  configuration, the three default runs alone 49-62; the peak during perfRun (1.9-2.2 GiB) is the
  store - the 40 000-entity delete pool.
- **The per-request counters of query `limit=100` vary from run to run**: 7.29-7.69 M instructions
  and 2.07-2.55 M cycles across the configurations, 7.46-7.69 M and 2.28-2.55 M across the three runs
  of the default alone - no size is told apart by them. For retrieve, query `limit=20`, `PATCH` and
  batch update the configurations sit within 1-5 % of each other.

**The confirmation** (the same day, 17:25-17:49): 256 KiB and 64 KiB twice each, interleaved, the
conditions above unchanged (coraine `9849dfb6`; the build of run 4 also carried an uncommitted 14-line
change to `haInit.c`, HA start-up, made in the checkout meanwhile). Per request for `PATCH` with one
connection (`wrk -t1 -c1`, 4 s, `perf stat -p` on a broker of its own), then requests/s:

| run | chunk | cycles | instructions | cache misses |
|---|---|---:|---:|---:|
| 1 | 256 KiB | 80 962 | 89 931 | 302 |
| 2 | 64 KiB | 81 814 | 90 095 | 319 |
| 3 | 256 KiB | 81 712 | 90 348 | 407 |
| 4 | 64 KiB | 71 680 | 90 005 | 321 |

| run, chunk | retrieve | query `limit=1` | `limit=20` | `limit=20` c200 | `limit=100` | `PATCH` c50 | merge | batch update | create | batch create | `DELETE` | batch delete | `PATCH` 1 sub | `PATCH` ~210 subs |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1, 256 KiB | 161 620 | 146 583 | 21 488 | 21 398 | 4 912 | 171 879 | 124 263 | 15 348 | 87 367 | 9 757 | 185 118 | 35 972 | 38 864 | 37 092 |
| 2, 64 KiB | 154 434 | 140 365 | 21 338 | 20 799 | 4 895 | 170 489 | 127 258 | 14 899 | 87 861 | 9 751 | 203 492 | 34 839 | 40 000 | 36 569 |
| 3, 256 KiB | 158 022 | 139 949 | 21 558 | 21 441 | 4 730 | 166 078 | 125 331 | 15 494 | 86 784 | 9 826 | 196 201 | 36 363 | 38 848 | 36 116 |
| 4, 64 KiB | 162 468 | 146 956 | 21 322 | 21 529 | 4 939 | 171 656 | 125 571 | 15 068 | 86 559 | 9 547 | 215 166 | 35 448 | 40 396 | 37 938 |

- **Single-connection `PATCH` has two levels, ~81 000 and ~71 000 cycles a request (the instructions
  the same), and the chunk does not pick the level**: 64 KiB was on the ~81 000 one in run 2 and on the
  ~71 000 one in run 4.
- **Every other scenario: 64 KiB against 256 KiB within −2.8 % to +3.5 % on the means of two runs**, the
  same order as the run-to-run spread of each size (`DELETE` +9.8 % against a spread of ~6 %). Every
  rate here is a few percent below the sweep's: a different day's state of the machine; the runs are
  compared only with each other.

**Conclusion:** no size wins beyond the noise. 16 and 32 KiB chunks lose (query `limit=100` −13 % and
−8.5 %); 64 KiB to 1 MiB and every inline size from 4 to 32 KiB are equal within it. **The defaults
stay: chunk 256 KiB, inline 8 KiB.** The single-connection write's two levels are a property of the
process or the machine, not of the arena, and are open.

### What the response byte budget costs

`--maxResponseSize` (0 = none; without it 1/16 of the memory budget, [Response size](installation.md#response-size)) makes
an entity query count the size of each entity it fetches: corDB the bytes its copy takes in the request's memory,
counted while the copy is made (corDB#76), mongoc the BSON length. Measured 2026-12-25 with one release binary,
only the flag differing: **A** `--maxResponseSize 0` (no budget), **B** `--maxResponseSize 32` (32 MiB: the budget of a pod
of about 600 MiB), interleaved A, B, A, B.

| | |
|---|---|
| Build | coraine `fde4a1ea` (0.11.0+dev) with the libraries' `main` and corAlloc#12 + corDB#76, `make pgo` + `make install_pgo`, libmicrohttpd; no `COR_T_ON` marker in the broker or its plugins |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states deep; no browser running |
| Load | `test/perf/perfRun.sh`, `PERF_BROKER_CORES=2` (broker on CPUs 0-1, wrk on 2-15), `PERF_DURATION=4s`, `PERF_REPEATS=3`, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000`, the flag through `PERF_BROKER_ARGS` |
| corDB | `--dbDir` on the local NVMe disk (ext4), in a directory the desktop's file indexer skips, `--dbSync interval` - the durable configuration; 2026-12-25 11:12-12:08 |
| mongoc | MongoDB 9.0 in a container on the host network, not pinned; one pair A, B, 2026-12-24 22:54-23:28 (mongoc counts as it did) |

**corDB**, requests/s; A-A and B-B are the run-to-run spread of the same flag:

| scenario | A1 | B1 | A2 | B2 | A-A | B-B | B vs A | p99 A1 / B1 / A2 / B2 (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| query `limit=1`, c50 | 196 981 | 193 717 | 190 174 | 188 922 | 3.5 % | 2.5 % | -1.2 % | 0.29 / 0.31 / 0.31 / 0.31 |
| query `limit=20`, c50 | 48 280 | 47 295 | 46 086 | 46 091 | 4.6 % | 2.6 % | -1.0 % | 1.07 / 1.30 / 1.15 / 1.29 |
| query `limit=20`, c200 | 47 379 | 45 986 | 45 044 | 44 987 | 5.1 % | 2.2 % | -1.6 % | 4.70 / 4.64 / 4.89 / 5.03 |
| query `limit=100`, c50 | 11 142 | 11 280 | 10 614 | 10 750 | 4.9 % | 4.8 % | +1.3 % | 4.77 / 4.98 / 4.81 / 5.74 |
| query `type=R1&limit=20` (1 % of 1 000), c50 | 78 248 | 78 503 | 76 409 | 79 559 | 2.4 % | 1.3 % | +2.2 % | 0.66 / 0.71 / 0.67 / 0.76 |
| `GET /entities/{id}`, c50 | 223 228 | 219 903 | 217 545 | 216 550 | 2.6 % | 1.5 % | -1.0 % | 0.24 / 0.26 / 0.29 / 0.26 |
| `PATCH .../attrs`, c50 | 197 902 | 197 168 | 193 183 | 195 855 | 2.4 % | 0.7 % | +0.5 % | 0.36 / 0.38 / 0.36 / 0.41 |
| merge, c50 | 171 713 | 171 855 | 173 602 | 167 774 | 1.1 % | 2.4 % | -1.6 % | 0.54 / 0.52 / 0.44 / 0.63 |
| batch update (20), c50 | 20 434 | 20 315 | 20 117 | 20 125 | 1.6 % | 0.9 % | -0.3 % | 4.88 / 4.56 / 4.61 / 4.74 |
| create, c50 | 115 286 | 114 658 | 110 699 | 113 059 | 4.1 % | 1.4 % | +0.8 % | 2.91 / 2.84 / 2.50 / 2.94 |
| batch create (20), c50 | 12 395 | 11 855 | 12 241 | 11 977 | 1.3 % | 1.0 % | -3.3 % | 8.43 / 8.95 / 8.68 / 8.81 |
| `DELETE`, c50 | 222 376 | 209 754 | 220 887 | 202 856 | 0.7 % | 3.3 % | -6.9 % | 0.27 / 0.28 / 0.27 / 0.30 |
| batch delete (20), c50 | 45 724 | 47 912 | 46 906 | 46 076 | 2.6 % | 3.9 % | +1.5 % | 4.98 / 4.01 / 5.98 / 1.52 |
| `PATCH`, 1 subscriber, c50 | 67 879 | 67 246 | 67 350 | 68 464 | 0.8 % | 1.8 % | +0.4 % | 3.65 / 3.64 / 3.73 / 3.68 |
| `PATCH`, ~210 subscriptions, c50 | 61 160 | 61 485 | 60 968 | 60 683 | 0.3 % | 1.3 % | +0.0 % | 3.62 / 3.60 / 3.57 / 3.58 |

**mongoc**, requests/s, one run each:

| scenario | A | B | B vs A | p99 A / B (ms) |
|---|---:|---:|---:|---:|
| query `limit=1`, c50 | 29 141 | 30 861 | +5.9 % | 3.12 / 3.02 |
| query `limit=20`, c50 | 16 957 | 17 351 | +2.3 % | 5.07 / 4.81 |
| query `limit=20`, c200 | 16 515 | 17 061 | +3.3 % | 14.20 / 13.79 |
| query `limit=100`, c50 | 3 777 | 3 805 | +0.7 % | 25.44 / 24.00 |
| query `type=R1&limit=20` (1 % of 1 000), c50 | 23 291 | 22 923 | -1.6 % | 3.62 / 3.62 |
| `GET /entities/{id}`, c50 | 45 786 | 46 498 | +1.6 % | 2.78 / 2.78 |
| `PATCH .../attrs`, c50 | 22 774 | 22 514 | -1.1 % | 2.99 / 3.07 |
| merge, c50 | 27 417 | 27 577 | +0.6 % | 2.89 / 2.81 |
| batch update (20), c50 | 3 423 | 3 554 | +3.8 % | 19.72 / 18.91 |
| create, c50 | 38 486 | 38 808 | +0.8 % | 3.99 / 3.64 |
| batch create (20), c50 | 9 401 | 9 181 | -2.3 % | 16.39 / 43.89 |
| `DELETE`, c50 | 30 445 | 31 113 | +2.2 % | 3.25 / 3.71 |
| batch delete (20), c50 | 4 041 | 4 000 | -1.0 % | 17.95 / 17.59 |
| `PATCH`, 1 subscriber, c50 | 16 347 | 16 216 | -0.8 % | 8.03 / 8.24 |
| `PATCH`, ~210 subscriptions, c50 | 15 814 | 15 628 | -1.2 % | 8.46 / 8.88 |

- **corDB: every query within the spread of its flag** - B against A −1.6 % to +2.2 %, the A-A and B-B spreads up to
  5.1 %.
- **The writes and a retrieve do not use the budget**: within their spread but `DELETE`, −6.9 % (−8.1 % and −0.8 % in
  the two sittings before): not looked into - a DELETE does not fetch a page.
- **mongoc: queries and retrieve within −1.6 % to +5.9 %**, one pair, no spread of its own: the BSON length is
  known without a walk.

Until corDB#76 corDB counted an entity by walking it (`corJsonFastRenderSize`) before the copy, and the budget cost its
queries 8-16 % ([history](history/performance.md#2026-12-25---the-response-byte-budget-counted-on-the-copy)).

### How many sender threads

The notification sender has one thread per two CPUs ([`--notifyThreads`](options.md#--notifythreads)), each with up to 128
notifications on their way ([`--notifyInFlight`](options.md#--notifyinflight)). Measured 2027-01-01, notifications/s, the mean of two
runs; in **bold** the default's number of threads:

| CPUs | situation | 1 thread | 2 | 3 | 4 | 6 | 8 |
|---:|---|---:|---:|---:|---:|---:|---:|
| 4 | libmicrohttpd, corDB: 1 subscription an entity, 1 receiver | 114 720 | **119 219** | 102 700 | 96 293 |  |  |
| 4 | the same, 100 receivers | 112 976 | **118 756** | 101 404 | 94 458 |  |  |
| 4 | 10 subscriptions an entity, 1 receiver | 122 462 | **215 173** | 222 651 | 227 511 |  |  |
| 4 | the same, 100 receivers | 95 890 | **156 696** | 159 422 | 160 198 |  |  |
| 4 | batch update (20) | 117 227 | **185 224** | 185 896 | 183 898 |  |  |
| 4 | mongoc, 1 subscription an entity | 14 193 | **14 138** | 13 956 | 14 060 |  |  |
| 4 | 1 connection | 37 110 | **36 554** | 36 692 | 36 554 |  |  |
| 4 | receivers that answer after 10 ms, 64 on their way a thread | 6 310 | **12 678** | 19 016 | 25 357 |  |  |
| 4 | the same, 256 on their way in all | 25 292 | **25 342** | 25 252 | 25 356 |  |  |
| 4 | after 100 ms, 64 a thread | 638 | **1 276** | 1 915 | 2 554 |  |  |
| 4 | the same, 256 in all | 2 555 | **2 554** | 2 545 | 2 555 |  |  |
| 4 | built-in server, 1 subscription an entity (*) | 112 876 | **113 344** | 99 476 | 92 403 |  |  |
| 4 | built-in server, 10 an entity (*) | 121 538 | **203 048** | 229 106 | 220 221 |  |  |
| 4 | `https://` receiver, 1 an entity (*) | 77 449 | **87 220** | 80 149 | 73 858 |  |  |
| 4 | `https://` receiver, 10 an entity (*) | 81 014 | **124 938** | 125 926 | 123 638 |  |  |
| 2 | 1 subscription an entity | **68 815** | 60 932 |  |  |  |  |
| 2 | 10 an entity | **130 742** | 135 328 |  |  |  |  |
| 2 | built-in server, 1 an entity (*) | **58 918** | 57 686 |  |  |  |  |
| 8 | 1 subscription an entity | 87 990 | 132 348 | 119 681 | **113 838** | 112 310 | 110 556 |
| 8 | 10 an entity, 1 receiver | 83 106 | 151 373 | 206 726 | **223 989** | 226 264 | 205 376 |
| 8 | the same, 100 receivers | 70 079 | 122 834 | 147 858 | **168 451** | 169 894 | 165 504 |
| 8 | built-in server, 1 an entity (*) | 91 314 | 148 694 | 144 650 | **145 500** | 138 773 | 136 157 |
| 8 | built-in server, 10 an entity (*) | 88 666 | 167 604 | 223 889 | **232 757** | 327 802 | 211 873 |

| | |
|---|---|
| Build | 0.12.2's code and corRest's hash that spreads the subscriptions evenly over the threads; the release Dockerfile (PGO), libmicrohttpd. (*): a build without PGO, with both HTTP servers - to be compared along the row only |
| Machine | AMD Ryzen 9 8940HX, idle states deep, no browser; the broker on the first CPUs, the receiver on the next four, `wrk` on the rest up to CPU 15 |
| Load | `patchAttr.lua` (the batch: `batchUpdate.lua`), 50 connections, 100 on eight CPUs, 5 s after a warm-up (8 s with the slow receivers); 100 entities, 1000 with the slow receivers; one broker a run, the numbers of threads forwards, then backwards |

Every subscription above is on one entity. One on a type gets the notifications of every write to it, sent one at a time, and
a few such subscriptions are most of the work. Measured 2027-01-01 with corRest's sender that shares the subscriptions evenly over its
threads, four CPUs, libmicrohttpd, corDB, 1 receiver, `PATCH`/s, the mean of four runs of 6 s (the other rows: notifications/s, of
two runs of 5 s):

| situation | 2 threads | 3 | 4 |
|---|---:|---:|---:|
| `PATCH` that notifies ten: nine subscriptions on the type, one on the entity | **18 998** |  | 22 853 |
| 1 subscription an entity | **122 912** | 106 720 | 96 423 |
| the same, 100 receivers | **121 933** | 102 399 | 96 828 |
| 10 subscriptions an entity | **194 419** | 206 734 | 188 909 |
| batch update (20), 1 an entity | **184 579** | 189 040 | 183 872 |

- **With a subscription or ten an entity, one per two CPUs is the fastest, or within 14 % of it, but for one row**: eight CPUs, the
  built-in server and ten subscriptions an entity, where six threads send 41 % more than four. Against one per CPU it is up to 27 % faster,
  and at most 8 % slower (four CPUs, the built-in server, ten an entity).
- **With a few subscriptions that get every write, one per CPU sends 20 % more**: two threads are both full then.
- **Too many threads cost wake-ups**: the notifications are spread over all of them, and each is woken for one or two.
- **Too few are a limit** when a write notifies many: one thread sends 80 000 - 120 000 a second.
- **Slow receivers** depend on how many notifications are on their way in all, not on the threads: the rate is that number divided by
  the receivers' answer time. Hence 128 a thread: with half the threads, as many in all as one per CPU with 64.

### The notification sender on the HTTP loop, one core

On a broker that may run on one CPU only, with the built-in server on one loop, the default `--notifyThreads` (`-1`)
runs the notification sender as a coroutine of the HTTP loop, not as a thread of its own
([`--notifyThreads`](options.md#--notifythreads)). Measured 2026-12-25 with one release binary, only the flag differing:
**A** `--notifyThreads 1` (a sender thread), **B** the default (the sender on the loop), A, B, B, A.

| | |
|---|---|
| Build | coraine `f9dc7699` (0.11.1+dev) with the libraries' `main` (corBase#27, corHttp#22, corRest#87 + #88), `make pgo COR_HTTP_SERVER=builtin` + `make install_pgo`; no `COR_T_ON` marker in the broker or its plugins |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states deep; no browser running |
| Load | `test/perf/perfRun.sh`, `PERF_BROKER_CORES=1` (the broker on CPU 0: its CPU count 1, wrk on 1-15), `PERF_DURATION=5s`, `PERF_REPEATS=3`, `PERF_RARE_ENTITIES=100 PERF_BIG_ENTITIES=1000`, `PERF_BROKER_ARGS="--httpLoops 1"` (+ `--notifyThreads 1` for A) |
| Store | corDB, `--dbDir` on the local NVMe disk (ext4), `--dbSync interval`; 2026-12-25 16:35-17:34 |

requests/s; A-A and B-B are the run-to-run spread of the same flag:

| scenario | A1 | B1 | B2 | A2 | A-A | B-B | B vs A | p99 A1 / B1 / B2 / A2 (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| PATCH, 1 subscriber, c50 | 35 829 | 44 326 | 44 419 | 35 653 | 0.5 % | 0.2 % | +24.2 % | 2.24 / 1.22 / 1.27 / 2.26 |
| PATCH, ~210 subscriptions, 1 notified, c50 | 32 832 | 38 864 | 38 742 | 32 615 | 0.7 % | 0.3 % | +18.6 % | 1.98 / 1.39 / 1.37 / 2.10 |
| PATCH, 10 subscribers notified, c50 | 5 779 | 7 557 | 7 469 | 5 745 | 0.6 % | 1.2 % | +30.4 % | 8.76 / 6.94 / 7.14 / 8.80 |
| `PATCH .../attrs`, no subscription, c50 | 97 643 | 96 005 | 97 808 | 97 129 | 0.5 % | 1.9 % | -0.5 % | 0.56 / 0.57 / 0.58 / 0.57 |
| `PATCH .../attrs`, c1 | 44 214 | 49 578 | 48 930 | 47 627 | 7.4 % | 1.3 % | +7.3 % | 0.06 / 0.02 / 0.03 / 0.03 |
| create, c50 | 63 873 | 61 125 | 62 949 | 63 877 | 0.0 % | 2.9 % | -2.9 % | 3.81 / 3.76 / 3.73 / 3.72 |
| `GET /entities/{id}`, c50 | 110 941 | 106 605 | 105 741 | 107 005 | 3.6 % | 0.8 % | -2.6 % | 0.50 / 0.52 / 0.50 / 0.50 |
| query `limit=20`, c50 | 23 845 | 23 415 | 23 145 | 23 347 | 2.1 % | 1.2 % | -1.3 % | 2.06 / 2.12 / 2.12 / 2.10 |

- **The writes that notify: +18.6 % to +30.4 %**, p99 down by 19 % to 45 %. A notification no longer passes from the
  loop's thread to the sender's on the same CPU. With 10 subscribers notified, each PATCH waits for room in the
  sender (`--notifyQueue`, full): on the loop, the waiting writes get room in the order they came.
- **Everything else is within spread**: the other 24 scenarios lie between −2.9 % and +7.3 %. The +7.3 % of
  `PATCH .../attrs` c1 is A1's slow first run, 7.4 % below A2. The broker's RSS with the larger store is
  13.4 MiB both ways.
- **Every notification is delivered**: 10.2-10.3 a PATCH with 10 subscribers, both ways.
- **Memory with the sender full**: the PATCH with 10 subscribers, 50 connections, for 10 s (debug build, the
  sender on the loop): the broker's peak RSS is 44 MB. A held connection's write is a parked coroutine with its
  stack.

Before corRest#88 a freed place in the full sender went to whichever write asked next, and this scenario's p99
was 130-558 ms ([history](history/performance.md#2026-12-25---the-notification-sender-on-the-http-loop)).

### Measured and not used

Link-time optimisation (`-flto`) is noise for the broker - three quarters of a small request's cycles
are in the kernel.

What else was tried and left out, and why, is in [the history](history/performance.md).

### Service Execution

Services (synchronous: `POST /entities/{id}/services/{name}` → 200, the output) and actions
(asynchronous → 202; then executing, progress 50 %, completed), a second a core. Four setups:

| | brokers | the executor |
|---|---|---|
| **1** | one | its own loopback bridge (`loopback://inline`: executing with progress 50 %, then completed - no transport, no executor time) |
| **2** | A and B, A's services executed by B over **cor://** | B's loopback bridge, as in 1 |
| **3** | as 2, both on **MongoDB + TimescaleDB** | as 2 |
| **4** | as 2 and 3, over **HTTP** | as 2 |

Between A and B the requests of an HTTP executor ([Another broker as the executor](service-execution.md#another-broker-as-the-executor)):
A hands the execution to B's executor route, B runs it and - an action - reports every change to A
(`PATCH /ngsi-ld/v1/services/{id}`), A stores it. **An action counts once it is completed on A**: the rate
is the actions over wrk's run plus the time until A had none executing any more (the drain).

**Every broker on one physical core of its own**; TRoE on everywhere (`--troe corDB`, or TimescaleDB);
corDB on disk (`--dbDir`); 100 entities, a random one per request. **Per core** = the calls / the
CPU-seconds the brokers used (A and B together, from `/proc/<pid>/stat`, until the last action completed) -
not wall time × cores. The database servers' CPU is not in it, and is given beside it.

**Setup 1 - one broker, one core:**

| one core | corDB | | | MongoDB + TimescaleDB | | |
|---|---:|---:|---:|---:|---:|---:|
| | **per core** | p50 | p99 | rate | p50 | p99 |
| **service**, 16 clients | **71 000 /s** | 0.21 ms | 1.4 ms | 6 640 /s | 2.4 ms | 4.5 ms |
| service, 64 | 70 800 /s | 0.86 ms | 2.3 ms | 6 500 /s | 9.7 ms | 15.7 ms |
| service, 256 | 69 800 /s | 3.5 ms | 7.4 ms | 6 440 /s | 39.5 ms | 46.7 ms |
| **action**, 16 clients | **52 700 /s** | 0.28 ms | 1.8 ms | 2 750 /s | 5.7 ms | 7.9 ms |
| action, 64 | 52 900 /s | 1.1 ms | 3.0 ms | ~2 700 /s | 23.4 ms | 31.0 ms |
| action, 256 | 52 500 /s | 4.6 ms | 10.5 ms | ~2 670 /s | 93.9 ms | 113 ms |

On MongoDB the broker does not fill its core (0.65-0.94 of it): MongoDB and TimescaleDB set the pace, and
their CPU is not counted here (setups 3 and 4 count it).

**Setups 2-4 - two brokers, one core each.** Rate, and per core of the pair:

| | **2** corDB, cor:// | | **4** corDB, HTTP | | **4** corDB, HTTP, A with 8 workers | | **3** MongoDB, cor:// | | **4** MongoDB, HTTP | |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| | rate | per core | rate | per core | rate | per core | rate | per core | rate | per core |
| **service**, 16 clients | **24 380 /s** | 18 720 | 19 330 /s | 13 710 | **28 710 /s** | 15 310 | 4 870 /s | 2 920 | 4 790 /s | 2 760 |
| service, 64 | 24 280 /s | 18 320 | 18 750 /s | 13 640 | 32 160 /s | 17 090 | 4 940 /s | 2 900 | 4 780 /s | 2 720 |
| service, 256 | 24 160 /s | 18 170 | 18 460 /s | 13 370 | 33 820 /s | 17 770 | 4 750 /s | 2 880 | 4 670 /s | 2 670 |
| **action**, 16 clients | **14 110 /s** | 8 590 | 6 720 /s | 5 490 | **14 670 /s** | 8 700 | 2 130 /s | 1 490 | 2 090 /s | 1 400 |
| action, 64 | 13 980 /s | 8 510 | 5 060 /s | 4 320 | 12 900 /s | 8 210 | 2 070 /s | 1 490 | 1 300 /s | 1 260 |
| action, 256 | 14 040 /s | 8 450 | 4 770 /s | 4 090 | 12 690 /s | 8 120 | 2 050 /s | 1 450 | 1 270 /s | 1 230 |

| latency (p50 / p99) | 2 corDB, cor:// | 4 corDB, HTTP | 4 HTTP, 8 workers | 3 MongoDB, cor:// | 4 MongoDB, HTTP |
|---|---|---|---|---|---|
| service, 16 clients | 0.63 / 3.4 ms | 0.80 / 3.5 ms | 0.52 / 2.2 ms | 3.1 / 6.0 ms | 3.3 / 6.4 ms |
| action (the 202), 16 clients | 1.1 / 4.6 ms | 0.94 / 67 ms | 0.64 / 112 ms | 7.4 / 10.7 ms | 7.5 / 10.9 ms |
| the drain after a 10 s run, actions, 16 / 256 clients | 0.01 / 0.01 s | 13.3 / 25.8 s | 5.3 / 10.5 s | 0.02 / 0.3 s | 0.02 / 8.4 s |
| the database servers' CPU (cores), service / action | - | - | - | 4.2 / 2.8 | 4.0 / 2.8 |

- **cor:// is the faster link, and keeps up**: an action is completed on A as fast as A accepts it (the
  drain stays at milliseconds). Over HTTP the reports fall behind: A accepts the actions faster than B's
  reports come in, and they complete up to 26 s after the last one was accepted - the rate above counts the
  completions, not the 202s.
- **Over HTTP A needs workers.** corDB on one core gives a broker one worker (`--connectionPoolSize 0`: a
  store that never waits); A's invocations wait for B, and B's reports wait for A's one worker. With 8
  (`--connectionPoolSize 8`) HTTP passes cor:// for services (28 710-33 820/s against 24 160-24 380/s - on the HTTP
  client side many requests are in flight at once, on cor:// one connection carries them) and comes close to it for
  actions (12 690-14 670/s against 13 980-14 110/s), the drain still seconds long.
- **Two brokers cost** a quarter of setup 1 per core for services (18 720 against 71 000) and a sixth for
  actions (8 590 against 52 700): each call crosses a transport twice, and an action's reports a third time.
- **On MongoDB the database is the bottleneck**: four of the machine's cores in mongod and the TimescaleDB
  server for 4 900 services a second - more than both brokers together.

*(2026-12-17 03:03-03:43, coraine `41325a93` (0.11.0+dev), profile-guided, libmicrohttpd 1.0.10 as corLibs builds it;
MongoDB 9.0.8 (`mongo:9.0`, standalone, in a container on the host network) and PostgreSQL 18.7 + TimescaleDB 2.25.1
on the same machine (not pinned - on the load generator's cores); A on CPU 0, B on CPU 1, wrk (8 threads) on 2-15;
medians of 3 runs of 10 s, each from empty stores (corDB's `--dbDir` in `/tmp`); `test/perf/sePerf.sh` (setup 1) and
`test/perf/sePerf2.sh` (2-4). Machine as in "Profile-guided". Setup 1's actions on MongoDB at 64 and 256
clients: some still executing when a run ended.)*

**Two fixes behind them.** corDB found a document of its document store by walking the collection, and every
execution is a document written three or four times: 2 840 services/s over 3 s fell to 1 710/s averaged over
20 s as executions piled up - corDB#52 gives each collection an id index, as the entities have. And every
5 s the broker copied every stored execution to look for the ones to expire, holding up requests: p99 0.8 s
after 20 s. Ended executions are now kept at most `--executionMaxEnded` (1000) per tenant and
`--executionRetention` (an hour) - the store stays small, and p99 is 1.4 ms.

### A subscription with split entities

What a notification costs the broker when a Subscription has split entities (`splitEntities` true, or
[`--subSplitEntities`](options.md#--subsplitentities)), against one without. Three brokers on corDB on disk:
CB, CP1, CP2. Room `urn:R1` in parts - temperature on CP1, humidity on CP2, floor on CB. Two subscriptions on
CB, fanned out to CP1 and CP2: **split** (`q=temperature>20;floor==3`) and **no split** (no `q`). wrk POSTs CP2's
notification of humidity straight to CB's `/ngsi-ld/ex/v1/notifications/<subscription>` - CB's own cost of one
notification:

- **no split**: the notification compacted and POSTed to the receiver;
- **split**: the local part read, a `GET` to CP1 for its part, the merge (§ 8.5.3), the `q`, the notification
  rendered as the subscription's own, the POST to the receiver.

CB on one physical core, CP1, the receiver (`corTestClient --discard`) and wrk on the others. PGO release build
(libmicrohttpd), coraine `41325a93` (0.11.0+dev), 2026-12-17, AMD Ryzen 9 8940HX, CPU idle states deep; 3 runs of
10 s each, all shown. Every request notified (2,443,899 notifications at the receiver, the requests sent); no
answer other than 2xx. `test/perf/splitNotifyPerf.sh`.

| | connections | notifications/s | p50 µs | p95 µs | p99 µs |
|---|---:|---:|---:|---:|---:|
| no split | 1 | 18,091 / 18,387 / 18,799 | 52 / 52 / 52 | 79 / 58 / 55 | 84 / 70 / 60 |
| split | 1 | 13,759 / 13,838 / 13,796 | 73 / 72 / 73 | 81 / 80 / 80 | 86 / 85 / 85 |
| no split | 16 | 35,665 / 32,486 / 31,317 | 426 / 461 / 486 | 799 / 851 / 930 | 966 / 1,054 / 1,184 |
| split | 16 | 16,152 / 15,879 / 15,785 | 1,000 / 1,014 / 1,020 | 2,732 / 2,771 / 2,784 | 3,578 / 3,631 / 3,653 |

With 16 connections CB's core is saturated: about 31 µs of CB's CPU per notification without split, 63 µs
with it - **32 µs more per notification**, for one other source and one entity, over HTTP (keep-alive, loopback).
That is CB's CPU only: CP1's, answering the `GET`, is not in it. One connection: the median
notification takes 21 µs longer. Each further source registered for the entity is one more `GET`, and each
further entity in a notification one more round of them (the parts are fetched per entity).

## Exact geo-queries on MongoDB

[`--dbGeoExact`](options.md#--dbgeoexact) on the mongoc store (2026-12-28, release build of the branch that adds it): 20 000
entities with a Point in one degree by one degree, a reference polygon of 20 by 20 km (1 113 matches), a `near` of 11 km
(1 084). The broker on 4 CPUs, `wrk` on 8 others, 16 connections, pages of 20 entities, idle states `deep`; two runs of 2
seconds each, in the order off, on, on, off - differences under 10 % are within the runs' own spread.

| req/s | off | on |
|---|---|---|
| `within`, a page | 3 586 | 586 |
| `within`, a page and the count | 767 | 721 |
| `disjoint`, a page | 23 750 | 12 969 |
| `disjoint`, a page and the count | 73 | 61 |
| `near` from a Point, a page | 2 070 | 1 989 |
| `near` from a Point, a page and the count | 279 | 232 |

A page alone costs the most: every candidate is brought to the broker, to be put in order, where MongoDB sends 20. A count
reads them all anyway. One of the 20 000 Points got another answer: `within` 1 113 matches for 1 112, `disjoint` 18 887 for
18 888.

## In a container

Every rate above is the broker running **natively**. In a container, the same
build on the same core loses nothing - or up to 17% - depending on how the
container is networked:

| One core, 50 clients unless noted | `--net=host` | `-p 1026:1026` (port mapping) |
|---|---:|---:|
| `corDB`, queries and single-entity writes | -0.1% to +11% (no loss) | **+3% to -14%** |
| `corDB`, batch requests | ±2% | -2% to -4% |
| `mongoc`, queries and writes | ±5% | -5% to -17% |
| `mongoc`, batch requests | ±4% | 0% to -5% |

A port mapping puts Docker's address translation (and, depending on the daemon's
configuration, its userland proxy) between the client and the broker: one more
hop per request. Fifty concurrent clients overlap it. With `--net=host` there is
no such hop, and nothing else about the container costs measurable throughput.

*(2026-09-30, the same release build as a native binary and as an image, broker on
one physical core via `taskset` / `--cpuset-cpus`, load generator on the others.)*

> ⚠️ Pin both sides when measuring this. Unpinned, the load generator and a
> containerized broker compete for the same CPUs, and the container - in a
> different cgroup - loses that contest: large query responses looked 40% slower in
> a container than natively. With both pinned the difference is gone. `perfRun.sh`
> pins a containerized broker with `--cpuset-cpus {CPUS}` in `PERF_BROKER_CMD`.

## NGSIv2: coraine against Orion

The NGSIv2 API plugin ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2), `--apiPlugins ngsiv2`) on coraine, on
MongoDB and on corDB, against Orion: reads, writes, and writes that notify 10 and 100 subscriptions. Measured
2026-12-17 with `test/perf/v2Compare.sh`, every case in one run, 16 connections (the run of 2026-12-13 ran 4 wrk
threads: [history](history/performance.md#2026-12-16---the-ngsiv2-comparison-measured-again-a-wrk-thread-a-connection)). Throughput and latency count the same
here: every table gives the requests a second, the p50 and the p99 of each broker, and coraine against Orion for all
three.

- **Orion with its default, `-reqMutexPolicy all`**: one request at a time. With `none`, two concurrent updates of one
  entity can each read the entity before the other writes it, and one of the updates is lost - a broker that loses
  writes is not compared. coraine serializes the writes of one entity in its store, and runs the rest concurrently.
- **The cores**: every stack - a broker and its database - shares the same five cores (CPUs 0-4); the clients and the
  notification receivers are on the other 11; CPU idle states `deep`.
- **The brokers**, each in a container of its own, `--network host`, pinned to those five cores:
  - `orion`: Orion 4.3.0 (`telefonicaiot/fiware-orion:4.3.0`), its defaults;
  - `orion-pool`, in the subscription cases only: the same with `-notificationMode threadpool:10000:16` (a queue of
    10 000, 16 sender threads). Orion's default, `transient`, sends each notification from a thread of its own;
  - `coraine-mongo` (`--database mongoc`), `coraine-corDB` (`--database corDB`, on disk): the release image (`make
    docker`: `-O2`, PGO) of coraine `41325a93` (0.11.0+dev) with the libraries' main (corNgsild `e7e408d`, corDB
    `389c6c3`), the plugin (corNgsiV2 `f6a10e9`) compiled in its builder stage (`test/perf/v2Compare.Dockerfile`); `--troe none`,
    `--httpLoops 5`.
- **MongoDB** 9.0.8 as a one-member replica set, a container pinned to the same five cores, started for the run: one
  server for the Orions and coraine-mongo, each in a database of its own. corDB is inside its broker.
- **Writing to MongoDB**: both with the server's default write concern, `w: majority`, journaled - Orion's
  `-writeConcern 1` is `MONGOC_WRITE_CONCERN_W_DEFAULT`. A write is on disk when it is answered, on both.
- **The same indexes**, created before the data: coraine-mongo creates its own - the entity id (`_id`),
  `{type, createdAt, _id}`, `{createdAt, _id}`, a 2dsphere on location - and the script gives the Orions the
  counterparts: `{_id.id}`, `{_id.type, creDate, _id.id}`, `{creDate, _id.id}` (Orion's `_id` is
  `{id, type, servicePath}`, which a query on `_id.id` cannot use). The script prints every index and MongoDB's plan of
  each request on both (the profiler): every request is an index scan.
- **Empty stores**, a new MongoDB and new brokers each run, each broker's entity count checked to be 0. **The data**:
  1 000 Rooms (temperature, humidity, name, location), created through NGSIv2 in Orion and through NGSI-LD in coraine.
  Every request answers the same status and body on all brokers, checked first.
- **The clients**: wrk over HTTP (a thread a connection, each from its own place in the entities), `corRequest` (load mode, a release build, a thread a connection) over
  cor://. 10 s a point, the median of three, the brokers interleaved. The reads run first, over
  both protocols, then the writes: a write changes what a read finds. Every write's value is one no other write of
  the run writes, so every write changes its entity - Orion skips the database write of an unchanged value, and an
  NGSIv2 subscription is not notified of one.

### Reads

| case | request |
|---|---|
| `byId` | `GET /v2/entities/urn:ngsi-ld:Room:R500` |
| `byIdKv` | the same, `?options=keyValues` |
| `attr` | `GET /v2/entities/urn:ngsi-ld:Room:R500/attrs/temperature` |
| `type` | `GET /v2/entities?type=Room` - a page of 20 |
| `q` | `GET /v2/entities?type=Room&q=temperature>98` - the 10 Rooms of 1 000 that match |

Requests a second, p50 and p99, over HTTP - the reads measured again 2026-12-24 with the same image and script, the
reads alone ([history](history/performance.md#2026-12-24---ngsiv2-reads-on-cordb-type-measured-again-a-disturbed-run-not-the-code)):

| | Orion req/s | p50 | p99 | coraine-mongo req/s | p50 | p99 | coraine-corDB req/s | p50 | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `byId` | 2 791 | 5 704 µs | 6 282 µs | 47 256 | 321 µs | 750 µs | 356 623 | 41 µs | 82 µs |
| `byIdKv` | 2 824 | 5 630 µs | 6 113 µs | 47 520 | 320 µs | 725 µs | 362 509 | 44 µs | 74 µs |
| `attr` | 2 773 | 5 722 µs | 6 523 µs | 48 595 | 313 µs | 700 µs | 408 132 | 38 µs | 90 µs |
| `type` | 1 687 | 9 440 µs | 10.2 ms | 21 231 | 715 µs | 1 585 µs | 115 818 | 126 µs | 240 µs |
| `q` | 770 | 20.7 ms | 21.8 ms | 5 267 | 2 988 µs | 5 773 µs | 27 056 | 551 µs | 803 µs |

coraine against Orion: its requests a second as a multiple of Orion's, and Orion's p50 and p99 divided by coraine's
(how many times shorter coraine's latency is):

| | coraine-mongo req/s × | p50 ÷ | p99 ÷ | coraine-corDB req/s × | p50 ÷ | p99 ÷ |
|---|---:|---:|---:|---:|---:|---:|
| `byId` | 16.9 | 17.8 | 8.4 | 128 | 139 | 76.6 |
| `byIdKv` | 16.8 | 17.6 | 8.4 | 128 | 128 | 82.6 |
| `attr` | 17.5 | 18.3 | 9.3 | 147 | 151 | 72.5 |
| `type` | 12.6 | 13.2 | 6.5 | 68.7 | 74.9 | 42.7 |
| `q` | 6.8 | 6.9 | 3.8 | 35.1 | 37.6 | 27.1 |

coraine over cor:// and over HTTP, the same requests in the same run:

| | coraine-mongo HTTP req/s | p50 | p99 | cor:// req/s | p50 | p99 | coraine-corDB HTTP req/s | p50 | p99 | cor:// req/s | p50 | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `byId` | 47 256 | 321 µs | 750 µs | 64 274 | 243 µs | 460 µs | 356 623 | 41 µs | 82 µs | 420 952 | 35 µs | 77 µs |
| `byIdKv` | 47 520 | 320 µs | 725 µs | 64 548 | 242 µs | 456 µs | 362 509 | 44 µs | 74 µs | 434 964 | 34 µs | 75 µs |
| `attr` | 48 595 | 313 µs | 700 µs | 65 330 | 240 µs | 449 µs | 408 132 | 38 µs | 90 µs | 450 087 | 32 µs | 73 µs |
| `type` | 21 231 | 715 µs | 1 585 µs | 23 898 | 653 µs | 1 279 µs | 115 818 | 126 µs | 240 µs | 122 820 | 121 µs | 246 µs |
| `q` | 5 267 | 2 988 µs | 5 773 µs | 5 369 | 2 868 µs | 5 670 µs | 27 056 | 551 µs | 803 µs | 27 821 | 546 µs | 1 106 µs |

- **Orion answers one request at a time** (below, [Why Orion is slower](#why-orion-is-slower)): 16 connections give
  it ~2 800 reads a second by id and a p50 of 5.6-5.7 ms - each request waits for the 15 ahead of it. coraine-mongo
  reads 17 times as many, with a p50 of 0.31-0.32 ms and a p99 8-9 times shorter; coraine-corDB 128-147 times as
  many, with a p50 of 38-44 µs and a p99 of 74-90 µs.
- **`q` is MongoDB's work on both**: every Room of the type is read to find the 10 that match (1 000 keys and
  documents examined, on Orion and on coraine-mongo alike). coraine-mongo is 7 times Orion; corDB 35 times.
- **cor://** on MongoDB: 1.34-1.36 times HTTP by id, its p99 a third shorter; a page 1.13 times, `q` 1.02 (MongoDB's
  share of the work larger). On corDB 1.03-1.20 times, the p99 the same or shorter but for `q` (1.1 ms against 0.8).

#### The p99 of a load generator

wrk with several connections on a thread adds a tail of its own to the fastest reads. Measured 2026-12-16, the same
coraine-corDB (image `coraine:perf-v2`, 1 000 Rooms, five cores) and the same requests, 16 connections, four clients,
10 s a point, twice in opposite orders:

| client | `byId` p99 | `attr` p99 | `byId` req/s |
|---|---:|---:|---:|
| wrk, 4 threads (4 connections each) | 2 330 - 2 590 µs | 1 620 - 2 170 µs | 408 069 - 410 880 |
| wrk, 16 threads (one connection each) | 83 - 86 µs | 79 - 81 µs | 363 921 - 370 197 |
| corRequest over HTTP (a thread a connection) | 73 - 81 µs | 71 - 78 µs | 362 334 - 398 172 |
| corRequest over cor:// | 82 - 83 µs | 76 - 78 µs | 404 750 - 410 549 |

The broker's p99 over HTTP is the one over cor://; the p99 of 0.6-2.6 ms measured before with 4 wrk threads was
wrk's. `test/perf/v2Compare.sh` runs a wrk thread a connection.

#### MongoDB's journal: a fast and a slow mode

A durable MongoDB write (`w: majority`, one-member replica set) waits for the journal's `fdatasync`; under load the
journal syncs ~85 % of each second, ~8.5 writes a sync over 16 connections, and the write rate is the sync rate times
that. On this machine (Micron 2500 NVMe, LUKS, LVM, ext4) a sync takes either 0.65 - 0.69 ms or 1.22 ms - and the
write rate of every MongoDB-bound write follows: coraine-mongo's `create` at ~10 600 a second in the fast mode,
~5 900 in the slow one, NGSIv2 and NGSI-LD alike. Which mode a 10 s point runs in is luck: the mode holds while the
load goes on and changes after a pause or a burst of other disk writes - seen at a `mongod`'s first point (2 of 3
starts) and after corDB's `create` (2 of 3). The writes a sync and MongoDB's CPU a write are the same in both modes.

Not the cause (measured 2026-12-16): WiredTiger checkpoints, eviction by application threads, flow control (none in a
slow point); CPU and NVMe temperature and the CPU clock (the same in both modes); the kernel's write-back of dirty
pages (6 GiB written: one slow second); CPU idle states (`fdatasync` 0.70 - 0.88 ms with `deep` and `shallow`); a busy
CPU 0, where dm-crypt's writer thread runs (no effect). Not found yet: below the filesystem - the SSD or dm-crypt.

Over a long load the slow mode costs nothing measurable: one hour of NGSI-LD PATCH on coraine-mongo (16
connections, 343 points of 10 s, 2026-12-16) ran every point in the fast mode - 0.66 - 0.74 ms a sync, 10 327
PATCHes a second on average, no point under 10 000. The slow mode shows at the edges of a load - a `mongod`'s first
seconds, right after another process's burst of disk writes - and short benchmark points are made of such edges.

`test/perf/v2Compare.sh` keeps the slow mode out of its figures. MongoDB counts its journal syncs and their time
(`serverStatus().wiredTiger.log`), so each write point on a MongoDB target has its own time a sync - not the request
rate, which is what is measured. A sync's time depends on what is written, so each case on each target has its own
fast mode (2026-12-16, fast against slow): coraine-mongo's single-entity writes 0.65 - 0.72 ms against 1.22 - 1.29,
its batches of 10 0.80 - 0.85 against 1.33 - 1.36, its PATCHes under 10 and 100 subscriptions (a lower rate) 0.47 -
0.61; Orion's writes 0.46 - 0.55 against 1.03 - 1.04. A case's first point on a target is measured twice, with 20 s of
idle between, and the faster time a sync is the case's fastest; a later point over 1.4 times it is discarded and,
after 20 s of idle, measured again (up to three tries; a kept slow point is marked). The fast points of a case spread
~10 %, a slow one takes 1.6 - 2.2 times as long a sync, and every value is a mean over thousands of syncs.

Without that check a median of three 10 s points can fall in either mode, and by bad luck a figure is almost half
of what the same write does in the fast mode.

### Writes

| case | request | |
|---|---|---|
| `patch` | `PATCH /v2/entities/{id}/attrs` | temperature |
| `postAttrs` | `POST /v2/entities/{id}/attrs` | temperature and humidity |
| `putValue` | `PUT /v2/entities/{id}/attrs/temperature/value` | a number, `text/plain` |
| `opUpdate` | `POST /v2/op/update`, `actionType` `update` | 10 entities, temperature each |
| `opAppend` | `POST /v2/op/update`, `actionType` `append` | 10 entities, temperature each |
| `create` | `POST /v2/entities` | a new Room, its id new in the run |

Each request changes the next entity of the 1 000 (each wrk thread from its own place), a value no other write
writes; every answer 204 (`create` 201), no other status in any point. Requests a second, p50 and p99 (every
Orion and coraine-mongo figure in the fast one of [the journal's two modes](#mongodbs-journal-a-fast-and-a-slow-mode)):

| | Orion req/s | p50 | p99 | coraine-mongo req/s | p50 | p99 | coraine-corDB req/s | p50 | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `patch` | 648 | 26.9 ms | 32.1 ms | 10 487 | 1 481 µs | 4 958 µs | 161 590 | 91 µs | 488 µs |
| `postAttrs` | 614 | 28.8 ms | 32.1 ms | 10 347 | 1 490 µs | 3 608 µs | 131 503 | 117 µs | 374 µs |
| `putValue` | 963 | 16.3 ms | 20.8 ms | 9 474 | 1 563 µs | 4 524 µs | 148 329 | 97 µs | 656 µs |
| `opUpdate` | 63.1 | 297.0 ms | 320.9 ms | 5 211 | 2 822 µs | 10.1 ms | 61 155 | 235 µs | 950 µs |
| `opAppend` | 55.1 | 294.9 ms | 315.9 ms | 4 900 | 2 916 µs | 10.3 ms | 60 488 | 238 µs | 926 µs |
| `create` | 821 | 20.0 ms | 22.9 ms | 10 952 | 1 421 µs | 4 498 µs | 202 988 | 66 µs | 390 µs |

Orion's `putValue` ran at two rates in the three points (547, 963, 974 a second; MongoDB's journal in its fast mode
in all three): not explained.

coraine against Orion, as for the reads:

| | coraine-mongo req/s × | p50 ÷ | p99 ÷ | coraine-corDB req/s × | p50 ÷ | p99 ÷ |
|---|---:|---:|---:|---:|---:|---:|
| `patch` | 16.2 | 18.2 | 6.5 | 250 | 296 | 65.8 |
| `postAttrs` | 16.8 | 19.3 | 8.9 | 214 | 246 | 85.9 |
| `putValue` | 9.8 | 10.4 | 4.6 | 154 | 168 | 31.8 |
| `opUpdate` | 82.6 | 105 | 31.7 | 970 | 1264 | 338 |
| `opAppend` | 89.0 | 101 | 30.8 | 1099 | 1239 | 341 |
| `create` | 13.3 | 14.1 | 5.1 | 247 | 303 | 58.6 |

An `opUpdate` or `opAppend` request writes 10 entities: entities a second are ten times the request rate.

- **Both write durably** (`w: majority`, above). Orion writes one entity at a time, and waits for MongoDB's journal
  holding its semaphore: 614-963 single-entity writes a second, a p50 of 16-29 ms. coraine-mongo writes 10-17 times
  as many, with p50s 10-19 times shorter; coraine-corDB 154-250 times as many, with a p50 of 66-117 µs.
- **Batches**: Orion runs `/v2/op/update` entity by entity, each with its own read, update and journal wait - 55-63
  requests a second, 550-630 entities, a p50 of 0.30 s. coraine-mongo reads the 10 in one request and writes
  them in one bulk write (NGSI-LD's Batch Entity Update, or Upsert for `append`): 83-89 times Orion; corDB 970-1 099
  times.


### Updates that keep metadata

An NGSIv2 update keeps the metadata it does not name: the plugin reads the attribute's sub-attributes from the store
and writes them back with the new value. They are written back with their times as stored, to the nanosecond, so a
sub-attribute's times that are the entity's `createdAt` stay out of the document
([one system timestamp per entity](cor-protocol-details.md#410a-system-timestamps---one-per-created-entity)). A document is the same size after any number of updates.

`test/perf/v2KeptMetadata.sh` (2026-12-23; release builds, coraine `77f10422`, corNgsild `3b9f361`, corNgsiV2
`bbfa050`; mongoc on MongoDB 9.0, a one-member replica set, not pinned; the broker on 4 physical cores, wrk on 4
others, 32 connections; idle states deep, Chrome closed). 1 000 entities of 5 attributes with 3 metadata each; a
request changes 2 values of a random entity. Three consecutive 10 s windows per broker start, two starts:

| | window 1 | window 2 | window 3 | document after (average, largest) | broker RSS |
|---|---:|---:|---:|---:|---:|
| `PATCH /v2/entities/{id}/attrs` | 17 223 - 17 514 | 17 111 - 17 556 | 16 791 - 16 793 req/s | 1 478 B, 1 478 B | 36 MB |
| `PATCH /ngsi-ld/v1/entities/{id}/attrs` | 15 000 - 15 723 | 14 629 - 14 633 | 14 344 - 14 675 req/s | 1 124 B, 1 124 B | 36 MB |

NGSI-LD's PATCH replaces each attribute whole: the two attributes it writes lose their metadata at the first request
(the smaller document). That the NGSIv2 update, which reads the entity first, is the faster of the two: not explained.

### Subscriptions

PATCH as above (a value no other write writes, so each update changes it and notifies), while 10 or 100 NGSIv2
subscriptions (`POST /v2/subscriptions`) match every update: each for the Rooms (`idPattern` `.*`), condition attrs
temperature, notification attrs temperature, to an HTTP receiver. The subscriptions are created on every broker before
the case and deleted after it. The receivers: four for each broker, the subscriptions spread over them
(`corTestClient --discard`, counting, on the clients' cores) - one takes ~130 000 notifications a second, and a
notification a receiver cannot take fails (`timesFailed`). Received: the
notifications counted once the count stops growing, against the updates times the subscriptions; the updates still in
flight when wrk stops notify too, so a full count is a little above 100 %. Every point received 100.0-101.0 %, and no
subscription on any broker recorded a failed notification.

| | target | req/s | p50 | p99 | notifications/s | received of expected (each repeat) |
|---|---|---:|---:|---:|---:|---:|
| `subs10` | orion | 678 | 22.6 ms | 44.5 ms | 6 802 | 100.2 % / 100.2 % / 100.2 % |
| `subs10` | orion-pool | 567 | 29.0 ms | 34.7 ms | 5 738 | 100.3 % / 100.3 % / 100.3 % |
| `subs10` | coraine-mongo | 7 934 | 1 968 µs | 4 619 µs | 79 416 | 100.0 % / 100.0 % / 100.0 % |
| `subs10` | coraine-corDB | 17 241 | 909 µs | 2 496 µs | 173 179 | 100.0 % / 100.0 % / 100.0 % |
| `subs100` | orion | 189 | 83.4 ms | 118.2 ms | 18 971 | 100.8 % / 100.8 % / 100.8 % |
| `subs100` | orion-pool | 443 | 35.4 ms | 50.2 ms | 44 425 | 100.4 % / 100.4 % / 100.4 % |
| `subs100` | coraine-mongo | 2 319 | 6 129 µs | 20.0 ms | 231 383 | 100.1 % / 100.1 % / 100.1 % |
| `subs100` | coraine-corDB | 2 931 | 5 179 µs | 15.7 ms | 292 657 | 100.0 % / 100.0 % / 100.0 % |

- **10 subscriptions**: coraine-mongo 7 934 updates a second and 79 400 notifications; coraine-corDB 17 241 and
  173 200; Orion 678 and 6 800 (567 and 5 700 with its thread pool). coraine-mongo's p50 is 11 times shorter than
  Orion's, corDB's 25 times.
- **100 subscriptions**: 100 notifications an update. coraine-mongo sends 231 000 a second (2 319 updates), corDB
  293 000 (2 931); Orion 19 000 (189) by default, 44 400 (443) with the pool. Orion's default received 100.8 %
  here, and 91.6-92.6 % in two of three repeats in each of two runs of 2026-12-13, with no failure recorded.
- **coraine-corDB sends the most at 100 subscriptions**: 293 000 notifications a second against coraine-mongo's
  231 000, with the notification sender (below, 0.11.0) - a write hands its notifications over and does not wait.
  Until then a notification went out on the thread that served the write, and corDB's five such threads sent fewer
  than coraine-mongo's 32 (the image of 2026-12-13: corDB 1 146 updates a second at 100 subscriptions, coraine-mongo
  1 488 - [history](history/performance.md#2026-12-17---every-documented-current-figure-measured-again-one-night)).
- **The notification sender** ([`--notifyThreads`](options.md#--notifythreads)) takes the notifications off the
  thread that served the write: it sends them from threads of its own, each with many on their way at once, a
  subscription's in order. The default is one thread per CPU the broker may run on - 5 here. NGSI-LD PATCH of one
  attribute (`test/perf/v2Compare.sh`, cases `ldPatch`, `ldSubs10`, `ldSubs100`), the receivers as above, one image
  (`coraine:perf-async-v2`, 2026-12-13) with `--notifyThreads` 0 (no sender: the thread that served the write sends
  them), 1 and 5; 16 connections (wrk with 4 threads of 4 connections), the median of nine 10 s points (six for 5),
  updates a second and notifications a second:

  | | target | 0: req/s | p99 | notif/s | 1: req/s | p99 | notif/s | 5: req/s | p99 | notif/s | 5 ÷ 0 |
  |---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
  | PATCH, no subscription | coraine-mongo | 10 022 | 5.4 ms | - | 10 028 | 5.0 ms | - | | | | |
  | PATCH, no subscription | coraine-corDB | 229 513 | 219 µs | - | 229 426 | 202 µs | - | | | | |
  | PATCH, 10 subscriptions | coraine-mongo | 5 991 | 5.7 ms | 60 521 | 7 129 | 6.0 ms | 71 330 | 7 091 | 5.4 ms | 70 943 | 1.18 |
  | PATCH, 10 subscriptions | coraine-corDB | 10 355 | 3.0 ms | 104 597 | 8 239 | 3.8 ms | 82 392 | 17 160 | 2.2 ms | 171 526 | 1.66 |
  | PATCH, 100 subscriptions | coraine-mongo | 1 360 | 28.0 ms | 136 319 | 784 | 47.3 ms | 77 663 | 2 076 | 19.8 ms | 206 933 | 1.53 |
  | PATCH, 100 subscriptions | coraine-corDB | 1 078 | 26.7 ms | 108 070 | 817 | 36.0 ms | 80 936 | 2 611 | 17.4 ms | 261 708 | 2.42 |

  A write that notifies nobody costs the same with and without the sender. One sender thread sends ~80 000
  notifications a second - fewer than the five threads that serve the writes send without it; five send 206 000-262 000.
  coraine-mongo at 10 subscriptions is held by its MongoDB writes (7 100 a second with 1 or 5 threads).

  A slow receiver: each of the four answers after 10 ms (`PERF_RECEIVER_DELAY=10`, `PERF_RECEIVER_THREADS=256`), the
  same image and cases, `--notifyThreads` 0 against 5, ABBA, the median of six 10 s points (2026-12-13):

  | | target | 0: req/s | p50 | notif/s | 5: req/s | p50 | notif/s |
  |---|---|---:|---:|---:|---:|---:|---:|
  | PATCH, 10 subscriptions | coraine-mongo | 98 | 106 ms | 978 | 390 | 51 ms | 981 |
  | PATCH, 10 subscriptions | coraine-corDB | 49 | 309 ms | 487 | 322 | 57 ms | 977 |
  | PATCH, 100 subscriptions | coraine-mongo | 12.5 | 1.02 s | 1 226 | 136 | 115 ms | 9 900 |
  | PATCH, 100 subscriptions | coraine-corDB | 5.0 | 1.03 s | 486 | 140 | 122 ms | 9 905 |

  Without the sender a notification holds the thread that served the write for the receiver's 10 ms: corDB's five
  threads send 487 a second, coraine-mongo's 32 (`--connectionPoolSize`) ~1 000-1 200. With it a subscription sends one
  notification per round trip of its receiver - its order kept - so 100 a second each: 980 for 10 subscriptions, 9 900
  for 100. The writes in a 10 s point are more than those notifications carry: the sender holds the rest
  (`--notifyQueue`, 10 000 a thread); once it is full a write waits for room, and the writes go at the pace of the
  notifications - here 100 a second, each notifying every subscription.
- **The memory** at the end of the run (`docker stats`): Orion 19 MiB (with the pool 17 MiB), coraine-mongo 88 MiB,
  coraine-corDB 8.6 GiB (corDB: the 1 000 Rooms and the ~14.4 million entities `create` and `ldCreate` made), MongoDB
  4.3 GiB.

### Why Orion is slower

Where a request's time goes, measured with `test/perf/v2Costs.sh` (2026-12-13; the same images and cores, 16
connections, one point of 10 s each): the CPU time the broker's container and MongoDB's container used, per request,
and MongoDB's operations per request (`serverStatus().opcounters`). Orion with `-reqMutexPolicy none` is in the table
to show what the semaphore costs - it is not a configuration to run (it can lose one of two concurrent updates of an
entity):

| | req/s | p50 | broker CPU a request | MongoDB CPU a request | cores used, broker + MongoDB | MongoDB operations a request |
|---|---:|---:|---:|---:|---:|---|
| `byId`, Orion | 2 721 | 5.81 ms | 162 µs | 274 µs | 0.44 + 0.75 | 2 reads |
| `byId`, Orion `-reqMutexPolicy none` | 8 610 | 1.80 ms | 217 µs | 366 µs | 1.86 + 3.15 | 2 reads |
| `byId`, coraine-mongo | 44 982 | 341 µs | 66 µs | 43 µs | 2.98 + 1.93 | 1 read |
| `patch`, Orion | 697 | 24.9 ms | 220 µs | 563 µs | 0.15 + 0.39 | 1 read, 1 update |
| `patch`, Orion `-reqMutexPolicy none` | 5 069 | 3.00 ms | 234 µs | 526 µs | 1.19 + 2.66 | 1 read, 1 update |
| `patch`, coraine-mongo | 10 436 | 1.47 ms | 108 µs | 175 µs | 1.13 + 1.83 | 1 read, 1 update |
| `subs10`, Orion | 673 | 23.4 ms | 1 922 µs | 533 µs | 1.29 + 0.36 | 1 read, 1 update |
| `subs10`, coraine-mongo | 6 439 | 2.41 ms | 361 µs | 259 µs | 2.32 + 1.67 | 2 reads, 1 update |

- **One request at a time.** `-reqMutexPolicy all` takes a semaphore around each request's work with MongoDB
  (`reqSemTake`, `src/lib/common/sem.cpp` in Orion 4.3.0): 2 721 reads a second by id is 368 µs each, one after the
  other, and a request waits for the 15 ahead of it - the p50 of 5.8 ms. Orion and its MongoDB use 1.2 of their five
  cores. coraine runs the 16 requests at once.
- **Two MongoDB requests for one read.** Orion counts the matching entities before it reads them (it answers 409 when
  an id exists with more than one type), then reads: two operations a read by id, coraine one. Orion's entity `_id` is
  a document - `{id, type, servicePath}` - so a read by id goes through a secondary index on `_id.id` and MongoDB's
  query planner; coraine's `_id` is the entity id, which MongoDB answers on its express path (`EXPRESS_IXSCAN`).
  MongoDB's CPU a read: 274 µs for Orion, 43 µs for coraine. Without the semaphore Orion reads 3.2 times as many by
  id, and MongoDB then uses 3.15 of the five cores: the two requests are its limit.
- **A write waits for the journal, holding the semaphore.** Both brokers write with `w: majority`, journaled (Orion's
  `-writeConcern 1` is the server's default, `MONGOC_WRITE_CONCERN_W_DEFAULT`). An Orion PATCH takes 1.43 ms, 0.78 ms
  of it CPU (220 µs Orion, 563 µs MongoDB); the rest is the wait for MongoDB's journal, and no other request runs
  meanwhile: Orion and MongoDB use 0.54 of their five cores. coraine-mongo's 16 writes wait together, and MongoDB
  commits the journal for many of them at once. Without the semaphore Orion writes 7.3 times as many.
- **A batch entity by entity.** `/v2/op/update` runs its 10 entities one after the other under the semaphore, each
  with its own read, update and journal wait. coraine-mongo reads the 10 in one request (`_id` `$in`) and writes them
  in one bulk write, one journal wait for the batch.
- **An unchanged value costs Orion no write**: when no value changed, Orion does not update MongoDB
  (`MongoCommonUpdate.cpp`). Every write measured here changes its entity.
- **A thread and a TCP connection for every notification.** In its default notification mode, `transient`, Orion
  starts a thread for each notification (`Notifier.cpp`) and opens a new connection to the receiver: the host opened
  67 467 TCP connections during Orion's `subs10` point, for 67 440 notifications. That is ~170 µs of Orion's CPU a
  notification (1 922 µs an update with 10 subscriptions, 220 µs without). coraine keeps its connections to a receiver
  open (the host opened 12 049 during coraine-mongo's point, for 711 454 notifications) and spends ~25 µs a
  notification. Orion's thread pool (`-notificationMode threadpool`, the `orion-pool` rows above) takes the threads
  away; the semaphore stays.

### NGSI-LD against NGSIv2: what the NGSIv2 layer costs

The same requests through coraine's NGSI-LD API, in the same run as the NGSIv2 ones on the same brokers and data
(`test/perf/v2Compare.sh`, the `ld*` cases; 2026-12-17, HTTP, 16 connections, the median of three 10 s points, every
MongoDB point in the journal's fast mode). The `ld*` reads run after the NGSIv2 reads; the `ld*` writes after the
NGSIv2 writes and subscriptions - on corDB after NGSIv2's `create` made ~6.1 million entities, on MongoDB ~330 000. An NGSIv2 request is parsed as NGSIv2, turned into the NGSI-LD tree, run by the same NGSI-LD
service routine, and rendered back as NGSIv2. Neither API sends a `Link` header: both expand and compact with the
same @context. NGSI-LD's requests a second ÷ NGSIv2's:

| | coraine-mongo | coraine-corDB |
|---|---:|---:|
| read by id, `keyValues`, one attribute | 1.01, 0.98, 0.99 | 1.03, 0.95, 0.99 |
| `type`, `q` | 1.01, 0.87 | 1.24, 1.07 |
| PATCH `/attrs` | 0.96 | 1.39 |
| POST `/attrs` (two attributes) | 0.95 | 1.31 |
| create | 0.91 | 1.37 |
| batch update, batch upsert (10 entities) | 0.92, 0.92 | 0.95, 0.96 |
| NGSIv2 PUT `/attrs/temperature/value` - NGSI-LD PATCH `/attrs/temperature` | 1.06 | 1.66 |
| 10, 100 subscriptions (updates a second) | 0.89, 0.93 | 0.98, 0.96 |

- **Reads cost the same** on both APIs, on both stores.
- **On corDB a single-entity write costs 31 - 39 % more through NGSIv2** (PATCH, POST `/attrs`, create; NGSIv2's PUT
  of a plain value 66 % more than NGSI-LD's PATCH of the attribute), and NGSI-LD's p99 is up to 3.4 times lower
  (PATCH 145 µs against 488, create 149 against 390): the store's work is a few µs, and the NGSIv2 conversion of the
  request is a large part of it. On MongoDB the journal wait hides it: 0.91 - 1.06. NGSI-LD's create there is 0.91:
  its journal syncs took 0.71 ms against NGSIv2's 0.66 (both the fast mode), on the collection NGSIv2's `create` had
  grown by ~330 000 documents (an earlier run, with the two creates' medians in
  [the journal's two modes](#mongodbs-journal-a-fast-and-a-slow-mode), gave 0.60 - history).
  The batches (0.92 - 0.96) ran on the larger stores, after NGSIv2's `create`.
- **NGSI-LD's `q` on MongoDB is 13 % slower** (4 617 against 5 326 a second). The NGSI-LD filter
  matches a value on any instance of the attribute - a datasetId instance too (clause 7): the pre-filter
  `{ $or: [ <attr>.@none.value > 98, <attr>.@datasetIds: true ] }` and then the `$expr` over the attribute's instances.
  MongoDB evaluates the `$expr` on the documents the pre-filter lets through only - here the 10 that match; the cost is
  the `$or`'s second condition, on every document the type index gives. Measured 2026-12-16 in mongosh, MongoDB
  9.0.8, the same 1 000 Rooms, `type=Room&q=temperature>98`, 300 queries a filter, three rounds:

  | filter | ms a query |
  |---|---:|
  | NGSIv2's: `<attr>.@none.value > 98` | 0.68 - 0.69 |
  | NGSI-LD's: the pre-filter, then the `$expr` | 0.91 - 0.93 |
  | the default instance only, exact (plain conditions with NGSI-LD's type checks, no `$expr`) | 0.94 - 0.98 |
  | no `q` (the 1 000 Rooms) | 2.36 - 2.62 |

  The pre-filter is as fast as exact plain conditions with no `$expr` at all; what NGSIv2 saves is the mark's
  condition. (Plain conditions for the attributes without the mark and the `$expr` for the marked ones were tried
  and are slower - [history](history/performance.md#2026-12-16---q-on-mongodb-the-expr-for-the-marked-attributes-only-dropped).)
- **NGSI-LD's PATCH of one attribute (Partial Attribute Update)** was measured in this run on an image where corDB
  validated the geometry of every GeoProperty of the entity - here its `location` - on every such write of it: 0.92
  of NGSIv2's PUT. corDB validates the GeoProperties a write changed only, now
  ([below](#a-write-validates-the-geoproperties-it-changed)): 245 186 a second against 140 904.

### A write validates the GeoProperties it changed

corDB checks a GeoProperty's geometry with GEOS (a degenerate or self-intersecting polygon is refused with 400, as a
MongoDB 2dsphere index refuses it). A write that corDB applies to the entity as a whole - NGSI-LD's PATCH of one
attribute (Partial Attribute Update) - validates the GeoProperties it changed, before the write lock; the entity's
other GeoProperties are as valid as when they were written. Measured 2026-12-13, corDB, 1 000 Rooms with a `location`
(a Point) and three Properties, 16 connections, ABBA of 10 s points, the median of four; A: every GeoProperty of the
entity validated on every such write, under the write lock (coraine `abf601f2`, corDB `821cd55`); B: coraine
`c64a2cd6`, corDB `bea8d42`:

| | A req/s | p50 | p99 | B req/s | p50 | p99 | B ÷ A |
|---|---:|---:|---:|---:|---:|---:|---:|
| PATCH `/attrs/temperature` | 140 904 | 111 µs | 238 µs | 245 186 | 56 µs | 216 µs | 1.74 |
| PATCH `/attrs` (unchanged path) | 223 219 | 60 µs | 224 µs | 222 320 | 63 µs | 176 µs | 1.00 |
| read by id | 336 362 | 36 µs | 1 114 µs | 333 542 | 36 µs | 1 017 µs | 0.99 |
| create, with a location | 189 755 | 74 µs | 654 µs | 191 797 | 70 µs | 724 µs | 1.01 |

## What the database costs

Every figure above pins the *broker* to one core and lets the database have the
rest of the machine. That is the right way to measure a broker core, and it
quietly assumes a database that is never the limit. Here is the price of that
assumption.

**Cores of *deployment* behind one saturated broker core** — the CPU both processes used, measured
(`perfRun.sh` with `PERF_CPU_LOG`: the broker's from `/proc`, mongod's from its container's cgroup),
not assumed:

| | `corDB` | `mongoc` | of which mongod |
|---|---:|---:|---:|
| query, `limit=20` | **1.00** | 1.79 | 0.79 |
| `GET /entities/{id}` | **1.00** | 1.73 | 0.73 |
| `PATCH` | **1.00** | 2.75 | 1.75 |
| merge | **1.00** | 2.67 | 1.67 |
| batch update (20) | **1.00** | 4.28 | 3.29 |

*(The one-core `mongoc` runs of ["Every scenario, 2026-12-17"](#every-scenario-2026-12-17), libmicrohttpd, MongoDB
9.0 (standalone) with seven cores of its own; the median of three runs. The broker's core was busy 99.6-99.8 % in
every one.)*

**And the sweep that answers "how much does MongoDB need in order not to be the
bottleneck?"** — broker fixed at one core, mongod's core budget narrowed with
the container's cpuset (`docker update --cpuset-cpus`), requests/s and the cores mongod used:

| mongod cores | query | `GET /entities/{id}` | `PATCH` | batch update (20) | mongod busy: query / PATCH / batch |
|---:|---:|---:|---:|---:|---:|
| 1 | 9 597 | 24 663 | 12 301 | 2 981 | 0.62 / 1.00 / 1.00 |
| 2 | 9 450 | 26 151 | 14 153 | 4 594 | 0.69 / 1.48 / 2.00 |
| 3 | 9 299 | 25 981 | 14 539 | 5 912 | 0.72 / 1.57 / 2.93 |
| 4 | 9 573 | 26 237 | 14 741 | 5 865 | 0.76 / 1.61 / 3.12 |
| 5 | 9 514 | 25 585 | 14 678 | 5 727 | 0.76 / 1.71 / 3.25 |
| 6 | 9 362 | 26 235 | 14 823 | 5 900 | 0.78 / 1.71 / 3.26 |
| 7 | 9 116 | 25 245 | 14 707 | 5 747 | 0.79 / 1.75 / 3.29 |

*(2026-12-16 23:32 - 2026-12-17 01:21, one run per row; the row of 7 is the median of the three one-core runs above.)*

**Reads need less than one mongod core. Writes need two to three** - a PATCH gets 12 301 a second with one,
14 150-14 820 with two or more; a batch update 2 981 with one, 4 594 with two,
5 730-5 910 with three or more.

### One machine, eight cores, shared by everything

**Requests/s:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 49 190 | 26 819 | 149 852 | 94 052 | 220 814 | 6 286 | 4 947 |
| batch create (20) | 12 742 | 2 476 | 24 400 | 8 369 | 53 819 | 3 603 | 1 689 |
| merge | 31 410 | 22 084 | 107 512 | 77 809 | 128 721 | 6 214 | 5 149 |
| `PATCH` | 25 676 | 16 133 | 159 755 | 126 354 | 204 416 | 6 171 | 5 159 |
| batch update (20) | 6 878 | 5 471 | 40 390 | 22 001 | 48 990 | 2 450 | 2 162 |
| `DELETE` | 34 689 | 27 440 | 217 492 | 198 640 | 233 468 | 19 748 | 9 721 |
| batch delete (20) | 7 937 | 6 759 | 88 806 | 58 765 | 115 915 | 3 149 | 2 647 |
| `GET /entities/{id}` | 67 989 | 68 492 | 520 687 | 507 618 | 501 335 | 32 438 | 32 210 |
| query, `limit=20` | 28 840 | 28 700 | 134 254 | 132 258 | 133 428 | 5 555 | 5 547 |

**Latency, p50 / p95 / p99, ms:**

| | coraine + MongoDB | coraine + MongoDB + TimescaleDB | coraine, corDB on disk | coraine, corDB on disk + history | coraine, ramDB | Orion-LD + MongoDB | Orion-LD + MongoDB + PostgreSQL |
|---|---:|---:|---:|---:|---:|---:|---:|
| create | 0.95 / 1.42 / 1.91 | 1.45 / 17.3 / 32.0 | 0.26 / 1.64 / 2.03 | 0.45 / 2.05 / 17.3 | 0.21 / 0.36 / 0.54 | 7.16 / 14.0 / 18.2 | 9.62 / 19.3 / 26.0 |
| create, 1 connection | 0.10 / 0.14 / 0.18 | 0.11 / 0.15 / 0.17 | 0.03 / 0.04 / 0.71 | 0.04 / 0.06 / 0.83 | 0.03 / 0.03 / 0.04 | 0.20 / 0.29 / 0.32 | 0.86 / 1.10 / 1.18 |
| batch create (20) | 3.48 / 7.92 / 17.7 | 17.0 / 66.0 / 97.3 | 1.91 / 4.26 / 5.91 | 4.07 / 12.1 / 70.6 | 0.80 / 1.62 / 2.68 | 12.9 / 24.3 / 32.0 | 28.2 / 51.1 / 69.4 |
| merge | 1.52 / 1.95 / 2.28 | 2.13 / 3.48 / 4.13 | 0.40 / 0.77 / 0.90 | 0.61 / 1.17 / 1.39 | 0.35 / 0.68 / 0.80 | 7.55 / 12.0 / 14.7 | 9.27 / 17.2 / 23.4 |
| `PATCH` | 1.86 / 2.29 / 2.60 | 2.89 / 4.85 / 5.67 | 0.28 / 0.53 / 0.67 | 0.36 / 0.76 / 0.97 | 0.21 / 0.46 / 0.62 | 7.58 / 12.5 / 15.9 | 9.16 / 17.7 / 24.6 |
| batch update (20) | 6.79 / 9.81 / 11.9 | 8.46 / 13.4 / 16.6 | 1.12 / 1.71 / 2.18 | 2.06 / 3.15 / 3.94 | 0.96 / 1.12 / 1.25 | 19.0 / 32.2 / 39.5 | 21.0 / 38.6 / 47.6 |
| `DELETE` | 1.36 / 1.73 / 2.25 | 1.72 / 2.92 / 3.62 | 0.17 / 0.43 / 0.54 | 0.23 / 0.34 / 0.41 | 0.17 / 0.33 / 0.40 | 2.34 / 3.80 / 5.16 | 4.88 / 8.14 / 9.39 |
| batch delete (20) | 5.71 / 9.07 / 11.2 | 6.68 / 12.3 / 15.7 | 0.51 / 0.62 / 0.69 | 0.78 / 0.97 / 1.06 | 0.35 / 0.52 / 0.66 | 14.3 / 26.4 / 32.5 | 16.2 / 36.4 / 48.5 |
| `GET /entities/{id}` | 0.67 / 1.30 / 1.68 | 0.65 / 1.29 / 1.67 | 0.09 / 0.14 / 1.26 | 0.09 / 0.16 / 1.57 | 0.09 / 0.14 / 0.66 | 1.44 / 2.63 / 3.76 | 1.46 / 2.64 / 3.77 |
| query, `limit=20` | 1.61 / 2.61 / 3.15 | 1.61 / 2.63 / 3.21 | 0.36 / 0.48 / 0.50 | 0.30 / 0.78 / 0.82 | 0.39 / 0.49 / 0.51 | 8.17 / 15.1 / 18.8 | 8.19 / 15.4 / 19.3 |

Eight physical cores for the whole deployment - the broker, and the databases it needs (mongod 9.0.8 and
PostgreSQL 16.14 + TimescaleDB 2.29.2 as containers on the host network - no port mapping - pinned to the
same cores); the load generator on the other eight, standing in for clients. 50 connections unless said,
median of 3 × 5 s, `test/perf/perfRun.sh`, AMD Ryzen 9 8940HX, 2026-12-12 02:14-04:15, one run per
column, in the order of the columns, every database emptied before its run. coraine `f120306c` - `main` `20cc36cc` with `perf/no-attr-times` and `feat/v2-on-io-thread` - and the libraries on the branches of their open PRs (corBase#24, corAlloc#10, corHash#6, corTree#22, corJson#19, corRest#79 + #80, corJsonld#36, corDB#65 + #66), a PGO
release with libmicrohttpd; the history in TimescaleDB written by 8 writers (`--troeWriters 8`); corDB on disk
with `--dbDir` in a directory the desktop's file indexer skips ([A desktop's file indexer reads corDB's
snapshots](#a-desktops-file-indexer-reads-cordbs-snapshots)), its log memory-mapped: a write's record is in the
kernel before the response, so a broker that dies loses nothing it acknowledged, and a machine that dies at most
the last 100 ms - MongoDB's default. Orion-LD 1.15.0-next (`5665658a`), its release build (`-O3`), `-mongocOnly`,
against the same mongod; with `-troe`, against the same PostgreSQL. The scenarios that wrote history wrote it:
2 391 824 rows in coraine's TimescaleDB database after its last scenario, 510 078 in Orion-LD's.

**Where the eight cores went**, coraine + MongoDB, broker + mongod, in cores: query, `limit=20` 4.7 + 3.3; `GET /entities/{id}` 4.6 + 3.2; `PATCH` 3.3 + 4.7; batch update (20) 1.7 + 6.2 - on the
writes MongoDB takes more of the machine than the broker.

- **History is where it shows.** In a database server it costs a write 15-81 % (coraine +
  MongoDB + TimescaleDB: create 49 190 → 26 819, batch create (20)
  12 742 → 2 476; Orion-LD + PostgreSQL 12-53 %); in corDB
  6-66 %, and coraine with corDB and its history outruns MongoDB without any on every write but batch create (20) - and
  MongoDB + TimescaleDB 3.4-8.7×.
- **Against Orion-LD with its history**: coraine with corDB and its history is 5.0-34× on every row,
  reads included.
- **Persistence costs little:** ramDB, no disk at all, is 1.0-1.5× corDB on disk; 2.2× on batch
  create, which grows the store fastest and so snapshots most.
- **Reads** do not touch history in any configuration. corDB answers a retrieve
  7.7× MongoDB's rate, 520 687 a second at a p99 of 1.26 ms;
  a page of 20, 134 254 a second, 4.7× MongoDB's.
- **The tails of a write** follow the throughput: p99 of a batch update 3.94 ms (corDB + history)
  against 16.6 ms (MongoDB + TimescaleDB).

### TimescaleDB: the write path

The history of a write as the timescale plugin writes it ([TimescaleDB history](installation.md#timescaledb-history---troe-timescale)),
the same release broker, only `timescale.so` swapped. Requests/s **counted until the last history row
is in the database**: the run's requests over the time from its start until `troe_attrs` stopped
growing for a second - a write that is queued is not done.

| | before (a statement per row) | now | |
|---|---:|---:|---:|
| create | 4 446 | 24 025 | 5.4× |
| batch create (20) | 372 | 2 321 | 6.2× |
| create, `--troeSync` | 4 336 | 12 725 | 2.9× |
| batch create (20), `--troeSync` | 248 | 813 | 3.3× |

Where the cores went, create, 50 connections (eight shared): before - broker 1.0, mongod 0.5,
PostgreSQL 4.6, 22 300 history rows/s; now - broker 2.3, mongod 2.6, PostgreSQL 2.5, 120 000 rows/s.
The eight cores are spent: the broker without history, on the same eight, creates 43 666/s on 3.6
cores (82 µs a create; 97 µs with the history). The `--troeSync` rows of this section are a
`--troeSync` whose response waited for the commit, for each event it recorded: a batch create of 20,
20 in a row. It no longer waits ([below](#--troesync-handed-over-before-the-response)).

Step by step - each an A/B against the step before, ABBA, the mean of the two runs of each:

| Step | create | batch create (20) |
|---|---:|---:|
| a statement per row (before) | 4 427 | 370 |
| the rows of a request in one `INSERT` per table | 6 152 | 1 056 |
| writers (8): the rows of many requests in one transaction | 17 765 | 1 172 |
| a column an array, unnested, instead of a `VALUES` list | 23 343 (17 853) | 1 691 (1 242) |
| a waiting `--troeSync` request woken by its own condition | - | - |
| another writer only when none writes, or 8 requests wait | 23 003 (22 553) | 1 715 (1 706) |
| a batch up to 1 MiB (was 4) | 22 939 (22 646) | 1 837 (1 706) |
| the optional indexes off by default (`--troeSqlIndexes none`) | see the first table | |
| a row's timestamps from integers, not `%.6f` | 24 670 (24 782) | 2 170 (2 237) |

(in parentheses: the step before, in the same ABBA - runs differ by a few per cent from one to the
next.) The waiting request's own condition is a `--troeSync` step: create 10 892 → 11 306, batch
create 712 → 760 - and the broker's cores on that batch create 1.10 → 0.65. With `--troeSync`, the
writers against the request's own transaction: create 6 094 → 10 356, batch create 341 → 671;
unnesting: 10 429 → 10 742, 685 → 709; the writer wake-up: 11 103 → 11 777, 754 → 759.

**The broker's share:** the history work after a create's response was 99 960 instructions
(callgrind, c1), more than half of it glibc's multi-precision float printer on the two epoch-second
timestamps of each row; from integers, 47 450. The requests/s did not move - the broker's cores on
batch create did, 0.88 → 0.75. A create costs the broker 82 µs without history, 97 µs with.

**Unnesting:** one `INSERT` of 1000 rows into `troe_attrs` took 55 ms as a `VALUES` list - 25
executing, 9 planning, the rest parsing its 16 000 expressions - and 22 ms as `INSERT ... SELECT
... FROM unnest(<an array per column>)`; prepared, the same 22.

### `--troeSync`: handed over before the response

`--troeSync` hands a request's history to the writers once its service routine is done, before the
response, instead of after it; the response does not wait for the commit. Against the default, one
PGO build, eight cores shared by the broker, mongod 8.2 and PostgreSQL 16 + TimescaleDB, `perfRun.sh`,
ABBA - A the default, B handed over before the response:

| requests/s | A | A | B | B | A, run to run | B against A |
|---|---:|---:|---:|---:|---:|---:|
| create | 25 657 | 26 132 | 25 291 | 25 772 | 1.8 % | -1.4 % |
| batch create (20) | 2 406 | 2 393 | 2 383 | 2 363 | 0.5 % | -1.1 % |
| merge | 19 163 | 19 364 | 18 944 | 18 901 | 1.0 % | -1.8 % |
| `PATCH` | 13 273 | 12 969 | 12 843 | 12 832 | 2.3 % | -2.2 % |
| batch update (20) | 2 217 | 2 077 | 2 058 | 2 052 | 6.5 % | -4.3 % |
| `DELETE` | 23 725 | 24 362 | 23 710 | 22 905 | 2.6 % | -3.1 % |
| batch delete (20) | 6 224 | 6 241 | 6 178 | 6 132 | 0.3 % | -1.2 % |
| `PATCH`, subscriptions | 12 936 | 12 914 | 12 938 | 12 902 | 0.2 % | 0.0 % |
| `GET /entities/{id}` | 52 268 | 52 203 | 52 045 | 52 045 | 0.1 % | -0.4 % |

With one connection the work after the response overlaps the client's round trip; before it, it is
added to each request's latency - about 6 µs a create. With 50 connections the cores are spent
either way. The same writes with the commit waited for (the nightly run of 2026-10-21, the same
deployment): create 13 558, batch create 876, `PATCH` 12 028, batch update 611, batch delete 1 572.

A fifth run, a second B, is left out: it ran on battery, the lid closed - 15-20 % lower on every
test, the reads too. The B in the table is the one run again on mains.

**The number of writers** (before unnesting, one run each; the queue up to 64 MiB then, 8 since):

| `--troeWriters` | 2 | 4 | 8 | 16 |
|---|---:|---:|---:|---:|
| create | 10 029 | 14 260 | 17 244 | 16 335 |
| batch create (20) | 531 | 850 | 1 223 | 1 094 |

With the 1 MiB batches, batch create (20): 4 writers 1 639, 8 1 892, 16 1 543.

**The indexes** (each index updated for every row). Dropped one after another, writers, a `VALUES`
list: batch create (20) 1 221 with all; without `time` and `troe_entities_id_modified`, the same;
then without `attrObserved` +10 %, without `geo` +11 %, without (`entity_id`, `attr_name`,
`observed_at`) +5 % - one of the basic ones, kept. After unnesting, batch create (20) / create:
all 1 671 / 23 092; without the `entity_type` GINs 1 898 / 23 073; without `time`, `attrObserved`,
`geo` and (`entity_id`, `attr_name`, `observed_at`) 2 252 / 25 906; without those and the GINs
2 545 / 26 850. What each serves, and what a query costs without it:
[the indexes of the history](installation.md#the-indexes-of-the-history).

Not the write path: PostgreSQL wrote 7.5 WAL records and 1 415 bytes per history row, 0.01 full-page
images - no checkpoint pressure.

Eight physical cores shared by the broker, mongod 8.2 and PostgreSQL 16 + TimescaleDB (containers, host
network, `synchronous_commit` on - every commit on the disk); the load (wrk) on the other eight. 50
connections unless said, 5 s after a 2 s warm-up, both databases emptied before each measure; AMD
Ryzen 9 8940HX, 2026-10-21.

### corDB on disk: what persistence costs

`--dbDir` makes corDB survive a restart: every write appends its effect to a log - memory-mapped, so
the record is in the kernel's page cache before the response - synced every 100 ms (`--dbSync
interval`, the default), with snapshots as the log grows
([corDB's persistence](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md)).
`test/perf/perfRun.sh corDB`, PGO release (coraine `fde4a1ea`, 0.11.0+dev, libmicrohttpd), one tenant, the log on
an NVMe disk (ext4), AMD Ryzen 9 8940HX (32 threads, nothing pinned), one run each, 2026-12-24 - requests/s, against
the same broker without `--dbDir`:

| scenario | in RAM | `--dbDir` | change | `--dbSync request` | change |
|---|---:|---:|---:|---:|---:|
| query, `limit=20`, c50 | 213 273 | 224 149 | +5 % | 223 717 | +5 % |
| `GET /entities/{id}`, c50 | 674 416 | 696 495 | +3 % | 685 004 | +2 % |
| `PATCH`, c50 | 117 977 | 117 762 | 0 % | 15 403 | −87 % |
| merge, c50 | 119 057 | 122 633 | +3 % | 15 435 | −87 % |
| `DELETE`, c50 | 153 511 | 151 795 | −1 % | 12 944 | −92 % |
| batch update (20), c50 | 29 823 | 29 126 | −2 % | 14 598 | −51 % |
| batch delete (20), c50 | 64 783 | 63 144 | −3 % | 11 189 | −83 % |
| create, c50 | 99 267 | 103 554 | +4 % | 15 495 | −84 % |
| batch create (20), c50 | 28 895 | 31 391 | +9 % | 12 542 | −57 % |

The `--dbDir` of these two runs was not in a directory the desktop's file indexer skips ([the indexer](#a-desktops-file-indexer-reads-cordbs-snapshots)).

- **Reads cost nothing.** A query or a retrieve never touches the log.
- **With the default `--dbSync interval`, the writes run at the rate of the store in RAM**: −3 % to +9 %, one run
  each. The encoding of a record and its copy into the mapped log are not measurable beside the rest of a write; a
  write that updates attributes logs those attributes, not the entity (corDB's design, § 3).
- **Snapshots do not hold up the creates**: a growing store snapshots, and batch create runs at +9 %, its p99
  6.3 ms against 31.1 ms in RAM (one run; on 2026-10-05 −66 %, p99 23.6 ms against 2.06 ms -
  [history](history/performance.md#2026-12-24---six-sections-measured-again)).
- **`--dbSync request` is the disk's speed**: a write answers when its record is synced, and fifty
  connections share each sync (group commit) for ~11 000-15 500 writes a second, 12 500-14 600 batches of 20.
- **`--dbCompress` costs the writers that grow the store** (zstd on the snapshot thread): on eight
  cores every scenario within the noise of the same build without it (-2.3 % to +2.9 %), but batch
  create with history, the scenario that snapshots the most: -7.4 %, p99 92 ms against 79. What it
  saves is in "What the data takes on disk".
- **A store that pauses** when its log cannot be written ([the pause](installation.md#a-store-that-cannot-write-its-log))
  costs a write one atomic load: every single-entity scenario within ±2.5 % of the same broker without
  it (2026-10-27, the conditions of "Threads building trees at once").
- **Recovery is not a pause worth planning for**: 100 000 entities (38 MB of log or of snapshot) are
  back in **0.19 s** after `kill -9` (the log replayed) or a clean stop (the snapshot loaded) -
  measured 2026-10-04, the format unchanged since.

What was tried on the way to these numbers, including what did not help, is in
[the history](history/performance.md) and in corDB's
[persistence history](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/history/persistence.md).

### Writes that notify, and which writer the lock lets in first

A deployment that **subscribes** writes far more than it reads: devices report values (`PATCH`) and
every change goes out as a notification. `test/perf/perfRun.sh` measures it as `patch_subs_c50`:
perfRun's 100-entity fixture, **one subscription per entity** (`watchedAttributes: speed`), so each
`PATCH` of `patchAttr.lua` notifies exactly one subscriber - the write, the match and the
notification's HTTP POST all in the number. The receiver is `corTestClient --discard` (counts, keeps
nothing), pinned with the load generator.

Release builds (not PGO), corDB with `--dbDir`, broker pinned to 8 cores of an AMD Ryzen 9 8940HX,
`PATCH` at 50 connections, median of three 5 s runs, three runs per build, 2026-10-07 - requests/s:

| build | `PATCH` | `PATCH`, 100 notifying subscriptions | notifications counted (2 s warm-up + 3 × 5 s) |
|---|---:|---:|---:|
| corDB's store lock as glibc makes it (readers first) | 152 743 | 83 445 | 1.45 M |
| + an attribute's type kept in the node (`CorNode.kind`) | 152 279 | 83 830 | 1.46 M |
| writers first (`PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP`) | 158 303 | 80 810 | 1.41 M |
| writers first + the type in the node | 156 026 | 79 893 | 1.39 M |

- **A notifying `PATCH` costs about half the throughput** of a bare one. With a subscription in the
  tenant, the entity is read back after the write and matched, and the notification is sent - an HTTP
  request of its own per `PATCH`.
- **Which writer the store lock lets in first decides nothing alone.** Writers first: a bare `PATCH`
  +2-4 %, a notifying one -3-4 % - the match and the notification read the entity, and a
  writer-preferring lock is slower for readers.

The whole of `perfRun` on the same four builds (the two lock policies two runs each, the default
four) - requests/s, and each against its column's neighbour:

| scenario | readers first | + type in the node | | writers first | + type in the node | |
|---|---:|---:|---:|---:|---:|---:|
| query, `limit=20`, c50 | 71 521 | 72 647 | +1.6 % | 68 940 | 71 660 | +3.9 % |
| query, `limit=20`, c200 | 69 712 | 69 808 | +0.1 % | 66 394 | 68 868 | +3.7 % |
| query, `limit=1`, c50 | 413 490 | 415 226 | +0.4 % | 394 222 | 406 893 | +3.2 % |
| query, `limit=100`, c50 | 15 677 | 15 565 | -0.7 % | 15 470 | 15 388 | -0.5 % |
| `GET /entities/{id}`, c50 | 464 742 | 463 201 | -0.3 % | 438 124 | 457 563 | +4.4 % |
| `PATCH`, c50 | 154 582 | 157 579 | +1.9 % | 154 342 | 157 838 | +2.3 % |
| batch update (20), c50 | 33 542 | 33 974 | +1.3 % | 33 517 | 34 624 | +3.3 % |
| create, c50 | 125 216 | 115 573 | **-7.7 %** | 131 588 | 142 928 | **+8.6 %** |
| batch create (20), c50 | 15 572 | 16 189 | +4.0 % | 17 894 | 19 028 | +6.3 % |
| merge, c50 | 101 830 | 104 852 | +3.0 % | 109 454 | 116 412 | +6.4 % |
| `DELETE`, c50 | 213 926 | 223 656 | +4.5 % | 204 095 | 207 649 | +1.7 % |
| batch delete (20), c50 | 71 361 | 74 339 | +4.2 % | 69 270 | 72 991 | +5.4 % |

- **Writers first** against readers first (same type form): concurrent creates +5 %, batch creates
  +15 %, merges +7.5 %; queries and retrieves -4-6 %, deletes -4.6 %.
- **Concurrent creates on a durable store, the type in the node: -7.7 %** (readers first) - glibc's
  allocator, not the work. With snapshots off (`--dbSnapshotEvery 65536`) the gap stays (-6.5 %);
  the profile has it in malloc and free (`_int_free_merge_chunk` ×3.8, `_int_free_chunk` ×3): one
  long-lived node less per attribute changes how the short-lived allocations of a request coalesce
  among them. In RAM the two are within 1.5 %; under jemalloc they are equal (181 358 / 181 343), under
  tcmalloc within 2.2 % - and both allocators are faster than glibc's on either form (`create`, c50,
  `--dbDir`, snapshots off: glibc 163 160, jemalloc 181 358, tcmalloc 192 518 - `LD_PRELOAD`, no
  rebuild; the other scenarios not yet measured).
- So the right lock policy is the workload's. corDB keeps readers first by default.

### Which subscriptions a write is matched against

A write is matched only against the subscriptions that **can** match its entity: those that name
its id, those that name one of its types (for a type expression, the first type of each of its OR
groups), and those that select by neither (no `entities`, an `idPattern` alone, type `*`). The
subscription cache keeps them in an index by id and by type (`ldSubCacheCandidates`, corNgsild); the
full match - trigger, entities, watched attributes, scope, q, geoQ - runs on those alone. And an
**Update Attributes** (`PATCH /entities/{id}/attrs`) reads the entity back for a notification only
when a subscription may match it, judged on what the update itself tells: the entity's id, its type
and the attributes it changed (`ldSubscriptionUpdateMayMatch`).

`PATCH` at 50 connections, corDB, release builds, broker on 8 cores of an AMD Ryzen 9 8940HX, the
same day. `make tune`'s runner (`test/perf/tune/tuneRun.sh`): 10 000 Vehicles, 30 s measured after
5 s, median of three - requests/s:

| subscriptions | no index (`main`) | the read-back only on a possible match, no index | **the index** | p99, `main` → index |
|---|---:|---:|---:|---:|
| none | 132 712 | 127 527 | 131 478 (-0.9 %) | 1.41 → 1.45 ms |
| 100, one entity each (1 % of the writes notify) | 119 822 | 118 978 | **125 778 (+5.0 %)** | 1.44 → 1.44 ms |
| 1 000, one entity each (10 % notify) | 91 957 | 104 202 | **121 005 (+31.6 %)** | 1.61 → 1.48 ms |
| 100 entities, a subscription each (every write notifies) | 83 827 | 75 914 | **86 752 (+3.5 %)** | 1.24 → 1.15 ms |

(The middle column was measured on another run of the same evening, its `main` at 127 330 / 115 023 /
84 586 / 79 098: -4.0 % where every write notifies - the subscriptions walked twice, once to decide,
once to match.)

`perfRun.sh` - `patch_manysubs_c50` is new: on top of `patch_subs_c50`'s subscription per entity,
100 subscriptions to 100 other types with `q=temp>25` (the type rejects them) and 10 to `Vehicle`
with `q=speed>200` (the type matches, the q - on the entity - does not). Median of three 5 s runs:

| scenario | corDB `main` | corDB index | | p99 | mongoc `main` | mongoc index | |
|---|---:|---:|---:|---:|---:|---:|---:|
| `PATCH`, no subscriptions | 196 746 | 199 412 | +1.4 % | 0.57 → 0.46 ms | 20 214 | 20 138 | -0.4 % |
| `patch_subs_c50` | 90 124 | 93 571 | **+3.8 %** | 1.38 → **0.83** ms | 16 148 | 16 138 | -0.1 % |
| `patch_manysubs_c50` | 83 234 | 89 084 | **+7.0 %** | 1.39 → **0.89** ms | 15 691 | 15 772 | +0.5 % |

Every other scenario of `perfRun.sh` within -3.5 .. +3.2 % (corDB) and -2.1 .. +1.6 % (mongoc), each
on both sides of zero.

- **What the subscriptions cost is the walk over them, not their number.** Without the index a write
  is matched against every subscription of the tenant; 1 000 of them cost 31 % of the throughput, 110
  more on top of 100 cost 7.6 % (`patch_manysubs_c50` against `patch_subs_c50`, corDB `main`). With
  it, 1 000 subscriptions leave 92 % of the no-subscription rate.
- **Reading the entity back only on a possible match** pays where most writes notify nobody (+23 % at
  1 000, against its own run's `main`) and costs where every write notifies (-4 %) - unless the index makes the deciding cheap.
- **mongoc does not move**: the database round trip is the cost there, not the matching.

### The default order and its index on mongoc

An entity query without `orderBy` returns its entities in creation order - `{createdAt: 1, _id: 1}` in
mongoc, backed by the index `{createdAt, _id}`. Until 2026-10-08 a query by type had an index on
`{type}` alone beside it; now it has `{type, createdAt, _id}`, and the broker drops the old `type_1`
from an existing database at start.

What MongoDB reads for one page of `type=X` in that order - `explain("executionStats")`, MongoDB 8.2.12,
a scratch collection of 100 000 documents (~450 bytes) with types at 10 %, 1 % and 0.1 % of them:

| type's share | page | `{type}` - documents read | plan | `{type, createdAt, _id}` - documents read (keys) |
|---|---|---:|---|---:|
| 10 % | `limit=20` | 191 | the `{createdAt,_id}` index, filtered by type | 20 (20) |
| 10 % | `limit=100` | 991 | the same | 100 (100) |
| 10 % | `limit=20`, skip 50 | 691 | the same | 20 (70) |
| 1 % | any of the three | 1 000 | every entity of the type through `{type}`, sorted in memory | 20 / 100 / 20 (20 / 100 / 70) |
| 0.1 % | any of the three | 100 | the same | 20 / 100 / 20 (20 / 100 / 70) |

With `{type}` alone a page reads either (page / the type's share) documents or every entity of the type
plus an in-memory sort - whichever the planner picks; a type of millions of entities on the second plan
meets MongoDB's in-memory sort limit. With the type first in the order's index a page reads the page.

**Measured** with `test/perf/perfRun.sh mongoc`, which has a scenario for it since this change: the store
emptied, 100 000 of perfRun's ~550-byte entities created, one in a hundred of type `Rare` (1 000, spread
evenly through creation order), the rest `Common`, plus the 100-entity fixture - then `type=Rare` with
`limit=20`, `limit=100` and `limit=20&offset=500`, 50 connections. explain() on that store after each
run: A read 1 000 documents (`type_1` and an in-memory sort) for each of the three; B read 20, 100 and
20 (520 keys for the offset) through `type_1_createdAt_1__id_1`.

| | |
|---|---|
| Builds | A = `main` `04785a2c`, B = `perf/mongoc-type-created-index` (the same plus this change); both `make release`, every library release (no `COR_T_ON` marker in the broker or `mongoc.so`), no PGO, libmicrohttpd |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states deep; MongoDB 8.2.12 in a container (`mongo:8.2`) through a port mapping (`-p 27017:27017`), not pinned |
| Load | `PERF_BROKER_CORES=2` (broker on CPUs 0-1, wrk on 2-15), `PERF_DURATION=4s`, `PERF_REPEATS=3`; the delete scenarios' wrk ceiling cut from 60 s to 3 s as in "The request arena's sizes"; interleaved A, B, A, B, 2026-10-08 22:18-22:43 |

Requests/s; A-A and B-B are the run-to-run spread of the same build:

| scenario | A1 | B1 | A2 | B2 | A-A | B-B | B vs A | p99 ms, A1 / B1 / A2 / B2 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Rare, `limit=20` | 558 | 11 126 | 589 | 11 422 | 5.4 % | 2.6 % | **×19.7** | 163.06 / 7.20 / 167.05 / 6.94 |
| Rare, `limit=100` | 506 | 3 122 | 517 | 3 005 | 2.2 % | 3.8 % | **×6.0** | 125.08 / 29.06 / 131.95 / 38.52 |
| Rare, `limit=20&offset=500` | 513 | 3 697 | 526 | 3 861 | 2.5 % | 4.3 % | **×7.3** | 119.77 / 20.41 / 117.61 / 20.06 |
| query `limit=1`, c50 | 28 239 | 27 454 | 29 107 | 27 044 | 3.0 % | 1.5 % | -5.0 % | 3.93 / 3.82 / 3.72 / 3.82 |
| query `limit=20`, c50 | 11 348 | 10 885 | 11 399 | 11 364 | 0.4 % | 4.3 % | -2.2 % | 7.00 / 7.29 / 7.21 / 7.04 |
| query `limit=20`, c200 | 10 888 | 10 941 | 11 158 | 11 269 | 2.4 % | 3.0 % | +0.7 % | 21.66 / 22.25 / 23.09 / 20.80 |
| query `limit=100`, c50 | 3 067 | 3 137 | 3 133 | 3 092 | 2.1 % | 1.4 % | +0.5 % | 30.47 / 30.68 / 30.15 / 31.29 |
| `GET /entities/{id}`, c50 | 33 677 | 33 608 | 35 180 | 34 325 | 4.4 % | 2.1 % | -1.3 % | 3.20 / 3.52 / 3.40 / 3.69 |
| `PATCH .../attrs`, c50 | 16 771 | 17 395 | 18 004 | 17 316 | 7.1 % | 0.5 % | -0.2 % | 4.31 / 4.29 / 3.96 / 4.11 |
| merge, c50 | 21 813 | 21 909 | 22 862 | 23 138 | 4.7 % | 5.5 % | +0.8 % | 3.60 / 4.52 / 3.85 / 3.47 |
| batch update (20), c50 | 1 545 | 1 634 | 1 648 | 1 618 | 6.5 % | 1.0 % | +1.8 % | 37.03 / 35.34 / 34.44 / 34.76 |
| create, c50 | 31 105 | 31 603 | 32 300 | 32 552 | 3.8 % | 3.0 % | +1.2 % | 4.27 / 4.08 / 4.83 / 3.95 |
| batch create (20), c50 | 7 176 | 6 822 | 6 967 | 7 295 | 3.0 % | 6.7 % | -0.2 % | 41.46 / 30.48 / 17.21 / 31.33 |
| `DELETE`, c50 | 24 088 | 23 188 | 25 808 | 26 241 | 6.9 % | 12.4 % | -0.9 % | 6.15 / 6.59 / 4.81 / 4.26 |
| batch delete (20), c50 | 3 245 | 3 210 | 3 347 | 3 150 | 3.1 % | 1.9 % | -3.5 % | 25.52 / 23.96 / 23.84 / 25.11 |
| `PATCH`, 1 subscriber, c50 | 10 684 | 11 703 | 11 165 | 11 810 | 4.4 % | 0.9 % | +7.6 % | 8.80 / 7.74 / 8.73 / 8.03 |
| `PATCH`, ~210 subscriptions, c50 | 10 588 | 11 299 | 11 064 | 11 308 | 4.4 % | 0.1 % | +4.4 % | 9.22 / 8.60 / 8.31 / 8.51 |

- **A rare type's page: 19.7x the requests/s for `limit=20`** (573 -> 11 274), 6.0x for `limit=100`, 7.3x
  for `offset=500`; p99 from 163-167 ms to 7 ms for `limit=20`.
- **The writes do not pay for the wider index entry**: create, batch create, merge, `PATCH` within -0.2 %
  to +1.2 %, inside their spreads (3-7 %); the old `{type}` index is gone, so a write still updates the
  same number of indexes.
- **The other queries** (perfRun's fixture, one type): `limit=20`, `limit=20` c200, `limit=100` within
  -2.2 % to +0.7 %; `limit=1` -5.0 % against spreads of 3.0 % (A) and 1.5 % (B).

**Conclusion:** the index is the change - a query by type reads only the page it returns, whatever the
type's share of the store, at no measurable cost to writes.

**In a larger store**, measured again on `main` after the merge (2026-10-08 23:21 - 2026-10-09 00:08).
`perfRun.sh` has a second rare-type scenario since: the store emptied, 300 000 entities, one in a hundred
of type R1 (3 000, 1 %) and one in a thousand of type R01 (300, 0.1 %), the rest `Common` - a first page
and a deep page of each. explain() on that store after each run:

| `type=`, page of 20 | before (`{type}`): documents read, plan | `main`: documents read (keys) |
|---|---|---:|
| R1 (1 %), first page | 2 100, the `{createdAt,_id}` index filtered by type | 20 (20) |
| R1 (1 %), `offset=1000` | 3 000, every R1 through `type_1`, sorted in memory | 20 (1 020) |
| R01 (0.1 %), first page | 300, every R01 through `type_1`, sorted in memory | 20 (20) |
| R01 (0.1 %), `offset=200` | 300, the same | 20 (220) |

The plan for a 1 % type is the order-index walk in this store and the whole-type sort in the 100 000-entity
one: the planner picks by trial, and the store's size moves the trial's outcome.

Before = `65be8c03` (the commit before the merge of this change, #292), `main` = `6493d6c2`; both `make
release`, every library release, no `COR_T_ON` marker; the conditions of the table above (two broker
cores, 4 s x 3, the delete cap) and the same `perfRun.sh` (`main`'s) for both. Run in the order main,
before, main, before, main. Requests/s:

| scenario | before #292, runs 1 / 2 | `main`, runs 1 / 2 / 3 | change of the means | p99 ms, before / main (means) |
|---|---:|---:|---:|---:|
| 100 000 entities, 1 % type: `limit=20` | 636 / 592 | 11 377 / 11 369 / 11 499 | **×18.6** | 150.15 / 6.98 |
| 100 000, 1 %: `limit=100` | 526 / 523 | 3 157 / 3 177 / 3 200 | **×6.1** | 126.66 / 30.40 |
| 100 000, 1 %: `limit=20&offset=500` | 526 / 526 | 3 653 / 3 928 / 3 910 | **×7.3** | 125.48 / 20.12 |
| 300 000 entities, 1 % type: `limit=20` | 559 / 564 | 11 383 / 11 495 / 11 426 | **×20.4** | 111.03 / 7.25 |
| 300 000, 1 %: `limit=20&offset=1000` | 170 / 171 | 1 953 / 1 960 / 1 750 | **×11.1** | 460.51 / 35.41 |
| 300 000, 0.1 % type: `limit=20` | 1 685 / 1 686 | 11 219 / 11 491 / 11 265 | **×6.7** | 38.40 / 7.00 |
| 300 000, 0.1 %: `limit=20&offset=200` | 1 653 / 1 653 | 6 649 / 7 022 / 6 801 | **×4.1** | 39.20 / 10.97 |

- **Every rare-type page is 4-20x faster**: a first page of 20 is ~11 400 requests/s whatever the type's
  share or the store's size (1 % or 0.1 %, 100 000 or 300 000 entities); before, 559-1 686.
- **The deep page of the 1 % type in the larger store: 170 -> 1 956 requests/s (11x), p99 461 -> 35 ms.**
  `main` still reads the keys before the page (1 020 for `offset=1000`) but not the documents.

The rest of perfRun in the same session:

| scenario | before #292, runs 1 / 2 | `main`, runs 1 / 2 / 3 | change of the means | p99 ms, before / main (means) |
|---|---:|---:|---:|---:|
| query `limit=1`, c50 | 29 423 / 29 272 | 27 106 / 28 446 / 29 033 | -3.9 % | 3.74 / 3.51 |
| query `limit=20`, c50 | 11 707 / 11 720 | 11 264 / 11 416 / 11 438 | -2.9 % | 6.72 / 7.12 |
| query `limit=20`, c200 | 11 225 / 11 610 | 10 822 / 11 353 / 11 405 | -2.0 % | 21.10 / 21.34 |
| query `limit=100`, c50 | 3 135 / 3 176 | 3 088 / 3 193 / 3 230 | +0.5 % | 28.93 / 32.93 |
| `GET /entities/{id}`, c50 | 36 188 / 34 880 | 33 741 / 35 531 / 35 721 | -1.5 % | 3.26 / 3.36 |
| `PATCH .../attrs`, c50 | 17 896 / 18 274 | 17 266 / 18 335 / 18 199 | -0.8 % | 3.94 / 3.95 |
| merge, c50 | 23 167 / 23 264 | 21 426 / 22 665 / 22 987 | -3.7 % | 3.72 / 3.79 |
| batch update (20), c50 | 1 728 / 1 713 | 1 551 / 1 649 / 1 707 | -4.9 % | 32.60 / 37.12 |
| create, c50 | 33 649 / 33 750 | 30 825 / 33 287 / 33 651 | -3.3 % | 3.88 / 3.98 |
| batch create (20), c50 | 7 257 / 7 063 | 6 005 / 6 222 / 6 682 | -12.0 % | 32.01 / 40.14 |
| `DELETE`, c50 | 25 809 / 26 003 | 23 421 / 25 563 / 26 005 | -3.5 % | 5.37 / 5.22 |
| batch delete (20), c50 | 3 447 / 3 428 | 3 091 / 3 165 / 3 251 | -7.8 % | 23.94 / 25.44 |
| `PATCH`, 1 subscriber, c50 | 11 725 / 11 652 | 11 051 / 11 721 / 11 873 | -1.2 % | 8.03 / 8.48 |
| `PATCH`, ~210 subscriptions, c50 | 11 228 / 11 202 | 10 871 / 11 277 / 11 357 | -0.4 % | 8.43 / 8.30 |

- **The batch writes are lower on `main` in this session**: batch create −12.0 %, batch delete −7.8 %, batch
  update −4.9 % - each of the three `main` runs below both runs before; the interleaved session above (A, B, A, B)
  showed −0.2 %, −3.5 % and +1.8 %. Measured to the bottom in "The new index and writes" below: the index costs a
  batch create or delete 1-4.5 %, and this session's −12 % was contention. The other scenarios: −3.9 % to +0.5 %.

### The new index and writes

Does `{type, createdAt, _id}` in place of `{type}` cost a write, and how much? Measured 2026-10-09 00:16-06:05,
three ways, each with the other variable held still.

**Conditions, all of them.** Builds: A = `65be8c03` (the commit before #292, index `{type}`), B = `main` `6493d6c2`,
both release (every library release, no `COR_T_ON` marker), built from clean checkouts of every library's
`main`; **B-old** = the B binary with the old indexes put back by hand after every broker start (`type_1_createdAt_1__id_1`
dropped, `{type}` created) - the index without the rest of the binary. MongoDB 8.2.12 in its container (`mongo:8.2`,
port mapping), its cpuset set per view with `docker update --cpuset-cpus`; wrk on CPUs 2-7 in every view; a fresh
database and broker before every scenario (perfRun's resets: before every repeat for the creates and the batch
delete, whose pool is 100 000 entities). perfRun's entity, fixture and Lua scripts, 10 s x 5 repeats per scenario;
a run's figure is the median of its repeats. CPU: governor `powersave` (amd-pstate-epp, `balance_performance`), idle
states deep - not changed (it needs root). Interleaved A, B, B-old, A, ... in every view.

The three views:

- **broker-isolated** - broker on CPUs 0-1, MongoDB on 8 physical cores of its own (8-15 and their siblings).
- **mongo-bound** - broker on CPUs 0-1, MongoDB on 2 physical cores (8-9 and siblings): the database limits.
- **shared-8** - broker AND MongoDB on the same 8 physical cores (8-15 and siblings), not pinned against each other:
  what one machine of 8 cores does with both. With it, for reference, `corDB` on the same 8 cores (B, `--dbDir`
  on the local NVMe disk).

**MongoDB alone** - `mongosh`, the stored form of perfRun's entity, 100 000 documents preloaded, 50 000 inserted,
updated (`$set` of a value and `modifiedAt`) and deleted in batches, old and new index sets alternating, 7 repeats
each, one client. Documents/s:

| | old (`{type}`) | new (`{type,createdAt,_id}`) | new vs old, 95 % |
|---|---:|---:|---:|
| insert, batches of 20 | 37 207 | 37 286 | +0.2 % ± 1.7 |
| update, batches of 20 | 31 398 | 31 570 | +0.5 % ± 1.2 |
| delete, batches of 20 | 43 758 | 43 060 | -1.6 % ± 1.0 |
| insert, batches of 100 | 53 952 | 52 845 | -2.1 % ± 1.8 |
| update, batches of 100 | 41 570 | 41 448 | -0.3 % ± 0.9 |
| delete, batches of 100 | 75 011 | 73 177 | -2.4 % ± 1.6 |

The `{type}` index of 100 000 entities of one type is 40-48 KiB (one key, prefix-compressed); the new one 256 KiB.

**Throughput, requests/s** (mean of the runs ± their sd; the interval is 95 %, Welch with a t for the small n):

*shared-8* (three runs each; `corDB` two):

| requests/s | A | B | Bold | BcorDB | B vs A | B-old vs A |
|---|---:|---:|---:|---:|---:|---:|
| batch create (20) | 12 066 ± 0.1 % | 11 519 ± 0.5 % | 11 967 ± 0.3 % | 19 884 ± 0.1 % | -4.5 % ± 0.8 | -0.8 % ± 0.5 |
| batch update (20) | 2 898 ± 0.1 % | 2 891 ± 0.2 % | 2 901 ± 0.6 % | 38 828 ± 0.1 % | -0.2 % ± 0.4 | +0.1 % ± 1.0 |
| batch delete (20) | 7 161 ± 0.5 % | 6 881 ± 0.4 % | 7 153 ± 0.4 % | 67 829 ± 7.8 % | -3.9 % ± 1.0 | -0.1 % ± 1.0 |
| create, c50 | 57 173 ± 0.4 % | 56 687 ± 0.4 % | 56 998 ± 0.5 % | 93 304 ± 0.2 % | -0.8 % ± 0.9 | -0.3 % ± 1.0 |
| `PATCH`, c50 (control) | 25 464 ± 0.3 % | 25 407 ± 0.4 % | 25 498 ± 0.4 % | 137 386 ± 1.6 % | -0.2 % ± 0.9 | +0.1 % ± 0.8 |
| query, 1 % type of 100 000, `limit=20` | 1 110 ± 0.0 % | 26 228 ± 0.4 % | 1 110 ± 0.1 % | 57 850 ± 0.0 % | ×23.6 | ×1.0 |
| query `limit=20` | 25 755 ± 0.1 % | 26 512 ± 0.1 % | 25 836 ± 0.2 % | 85 261 ± 0.3 % | +2.9 % ± 0.3 | +0.3 % ± 0.4 |
| `GET /entities/{id}` | 72 390 ± 0.4 % | 72 328 ± 0.2 % | 71 970 ± 0.4 % | 497 354 ± 0.2 % | -0.1 % ± 0.7 | -0.6 % ± 0.9 |

*mongo-bound* (three runs each):

| requests/s | A | B | Bold | B vs A | B-old vs A |
|---|---:|---:|---:|---:|---:|
| batch create (20) | 9 142 ± 0.3 % | 8 851 ± 0.2 % | 9 098 ± 0.3 % | -3.2 % ± 0.5 | -0.5 % ± 0.6 |
| batch update (20) | 1 867 ± 0.0 % | 1 868 ± 0.1 % | 1 867 ± 0.2 % | +0.1 % ± 0.2 | +0.0 % ± 0.3 |
| batch delete (20) | 4 299 ± 0.2 % | 4 249 ± 0.2 % | 4 287 ± 0.7 % | -1.2 % ± 0.4 | -0.3 % ± 1.2 |
| create, c50 | 38 246 ± 0.5 % | 37 982 ± 0.3 % | 37 873 ± 0.2 % | -0.7 % ± 1.0 | -1.0 % ± 0.9 |
| `PATCH`, c50 (control) | 17 243 ± 0.4 % | 17 276 ± 0.2 % | 17 284 ± 0.4 % | +0.2 % ± 0.8 | +0.2 % ± 1.0 |
| query, 1 % type of 100 000, `limit=20` | 1 675 ± 0.1 % | 12 173 ± 0.6 % | 1 678 ± 0.1 % | ×7.3 | ×1.0 |
| query `limit=20` | 12 097 ± 0.7 % | 12 144 ± 1.1 % | 12 194 ± 0.8 % | +0.4 % ± 2.1 | +0.8 % ± 1.7 |
| `GET /entities/{id}` | 41 699 ± 1.4 % | 42 013 ± 0.3 % | 42 067 ± 0.2 % | +0.8 % ± 2.3 | +0.9 % ± 2.2 |

*broker-isolated* (two runs each in this series - and three each, write scenarios only, in a first series the same
night, 00:23-01:29):

| requests/s | A | B | Bold | B vs A | B-old vs A |
|---|---:|---:|---:|---:|---:|
| batch create (20) | 10 854 ± 2.6 % | 10 728 ± 3.4 % | 10 975 ± 0.4 % | -1.2 % ± 12.8 | +1.1 % ± 8.1 |
| batch update (20) | 3 232 ± 2.1 % | 3 191 ± 5.7 % | 3 296 ± 0.4 % | -1.3 % ± 18.3 | +2.0 % ± 6.5 |
| batch delete (20) | 6 932 ± 2.4 % | 6 879 ± 0.4 % | 6 979 ± 1.2 % | -0.8 % ± 7.3 | +0.7 % ± 8.1 |
| create, c50 | 36 472 ± 3.3 % | 36 472 ± 3.4 % | 37 234 ± 1.1 % | +0.0 % ± 14.4 | +2.1 % ± 10.7 |
| `PATCH`, c50 (control) | 21 485 ± 1.8 % | 21 445 ± 2.5 % | 21 640 ± 0.3 % | -0.2 % ± 9.4 | +0.7 % ± 5.6 |
| query, 1 % type of 100 000, `limit=20` | 1 698 ± 1.3 % | 11 798 ± 0.1 % | 1 710 ± 0.1 % | ×6.9 | ×1.0 |
| query `limit=20` | 11 756 ± 2.4 % | 11 912 ± 0.1 % | 11 870 ± 0.8 % | +1.3 % ± 7.3 | +1.0 % ± 7.8 |
| `GET /entities/{id}` | 39 086 ± 3.6 % | 39 982 ± 1.2 % | 39 848 ± 0.4 % | +2.3 % ± 11.7 | +1.9 % ± 11.1 |

| scenario | A (before #292) | B (`main`) | B + old indexes | B vs A | B+old vs A | B vs B+old |
|---|---:|---:|---:|---:|---:|---:|
| batch create (20), c50 | 10 935 ± 0.5 % (10 894, 10 990, 10 920) | 10 735 ± 0.4 % (10 680, 10 764, 10 761) | 10 702 ± 4.1 % (11 077, 10 810, 10 220) | -1.8 % ± 1.0 | -2.1 % ± 6.5 | +0.3 % ± 6.6 |
| batch update (20), c50 | 3 222 ± 2.8 % (3 128, 3 311, 3 227) | 3 227 ± 1.4 % (3 278, 3 213, 3 189) | 3 265 ± 3.4 % (3 347, 3 308, 3 141) | +0.1 % ± 5.1 | +1.3 % ± 7.1 | -1.2 % ± 5.8 |
| batch delete (20), c50 | 6 938 ± 0.9 % (6 991, 6 870, 6 952) | 6 810 ± 0.2 % (6 801, 6 827, 6 803) | 6 951 ± 2.1 % (7 104, 6 931, 6 818) | -1.8 % ± 1.5 | +0.2 % ± 3.6 | -2.0 % ± 3.3 |
| create, c50 | 36 891 ± 1.3 % (36 358, 37 250, 37 066) | 36 817 ± 1.0 % (37 165, 36 435, 36 850) | 36 170 ± 4.1 % (37 547, 36 345, 34 619) | -0.2 % ± 2.6 | -2.0 % ± 6.7 | +1.8 % ± 6.7 |
| `PATCH .../attrs`, c50 (control) | 21 395 ± 2.4 % (20 883, 21 905, 21 397) | 21 603 ± 0.9 % (21 660, 21 378, 21 770) | 21 499 ± 2.0 % (21 721, 21 781, 20 994) | +1.0 % ± 4.1 | +0.5 % ± 5.0 | +0.5 % ± 3.6 |

**MongoDB CPU per written entity** (reads: per request) - the container's cgroup `cpu.stat` `usage_usec` before and
after every measured repeat, divided by the entities the repeat wrote (requests x batch size; the batch delete: its
pool). Mean ± sd over all repeats:

*shared-8*:

| MongoDB CPU, µs per entity (reads: per request) | A | B | Bold | B vs A | B vs B-old |
|---|---:|---:|---:|---:|---:|
| batch create (20) | 39.0 ± 0.4 | 41.9 ± 0.4 | 39.3 ± 0.6 | +7.4 % | +6.6 % |
| batch update (20) | 175.6 ± 0.6 | 176.2 ± 1.2 | 176.0 ± 1.7 | +0.4 % | +0.1 % |
| batch delete (20) | 89.2 ± 4.2 | 93.4 ± 3.8 | 89.0 ± 3.8 | +4.7 % | +4.9 % |
| create, c50 | 140.3 ± 1.7 | 142.0 ± 2.0 | 140.6 ± 1.6 | +1.2 % | +1.0 % |
| create, c1 | 71.1 ± 7.3 | 71.5 ± 7.0 | 71.6 ± 9.3 | +0.6 % | -0.2 % |
| `PATCH`, c50 (control) | 351.5 ± 1.7 | 352.4 ± 2.0 | 351.3 ± 2.7 | +0.3 % | +0.3 % |
| query, 1 % type of 100 000, `limit=20` | 13766.9 ± 90.2 | 234.3 ± 2.5 | 13788.0 ± 70.6 | -98.3 % | -98.3 % |
| query `limit=20` | 245.4 ± 3.8 | 230.5 ± 4.0 | 245.4 ± 4.3 | -6.1 % | -6.0 % |
| `GET /entities/{id}` | 97.2 ± 0.8 | 97.2 ± 0.5 | 97.5 ± 0.6 | +0.1 % | -0.3 % |

*mongo-bound*:

| MongoDB CPU, µs per entity (reads: per request) | A | B | Bold | B vs A | B vs B-old |
|---|---:|---:|---:|---:|---:|
| batch create (20) | 21.6 ± 0.4 | 22.2 ± 0.2 | 21.7 ± 0.4 | +2.8 % | +2.3 % |
| batch update (20) | 107.2 ± 0.3 | 107.1 ± 0.3 | 107.2 ± 0.3 | -0.1 % | -0.0 % |
| batch delete (20) | 46.1 ± 0.3 | 47.0 ± 0.4 | 47.5 ± 2.8 | +2.0 % | -1.1 % |
| create, c50 | 92.8 ± 1.9 | 93.8 ± 1.6 | 93.5 ± 2.0 | +1.1 % | +0.3 % |
| create, c1 | 59.3 ± 4.8 | 59.9 ± 6.0 | 58.6 ± 4.7 | +0.9 % | +2.3 % |
| `PATCH`, c50 (control) | 231.5 ± 1.1 | 231.3 ± 1.1 | 231.1 ± 1.4 | -0.1 % | +0.1 % |
| query, 1 % type of 100 000, `limit=20` | 2388.8 ± 5.9 | 145.6 ± 1.3 | 2385.0 ± 7.2 | -93.9 % | -93.9 % |
| query `limit=20` | 145.4 ± 3.0 | 140.5 ± 1.0 | 143.9 ± 1.5 | -3.4 % | -2.4 % |
| `GET /entities/{id}` | 61.7 ± 0.4 | 61.2 ± 0.3 | 61.4 ± 0.3 | -0.8 % | -0.4 % |

*broker-isolated*:

| MongoDB CPU, µs per entity (reads: per request) | A | B | Bold | B vs A | B vs B-old |
|---|---:|---:|---:|---:|---:|
| batch create (20) | 21.7 ± 0.7 | 24.0 ± 1.0 | 21.4 ± 0.5 | +10.6 % | +12.3 % |
| batch update (20) | 137.2 ± 1.9 | 137.1 ± 1.6 | 133.6 ± 1.2 | -0.1 % | +2.7 % |
| batch delete (20) | 88.9 ± 2.8 | 95.8 ± 3.4 | 85.3 ± 5.0 | +7.8 % | +12.3 % |
| create, c50 | 91.5 ± 2.9 | 93.2 ± 1.8 | 90.6 ± 2.3 | +2.0 % | +2.9 % |
| create, c1 | 60.6 ± 6.5 | 60.0 ± 5.6 | 59.5 ± 3.1 | -1.0 % | +0.7 % |
| `PATCH`, c50 (control) | 256.1 ± 3.1 | 258.9 ± 5.5 | 254.0 ± 0.6 | +1.1 % | +1.9 % |
| query, 1 % type of 100 000, `limit=20` | 3913.0 ± 49.9 | 145.2 ± 1.2 | 3886.3 ± 18.8 | -96.3 % | -96.3 % |
| query `limit=20` | 144.7 ± 1.2 | 141.2 ± 1.3 | 144.2 ± 2.2 | -2.4 % | -2.1 % |
| `GET /entities/{id}` | 62.4 ± 1.1 | 61.1 ± 0.3 | 60.9 ± 0.2 | -2.1 % | +0.3 % |

The broker's own CPU per entity does not move with the index in any view (tables in the run logs; batch create
9.0 / 9.1 / 8.9 µs per entity for A / B / B-old, broker-isolated).

**What it shows:**

- **The index costs batch create and batch delete, nothing else.** Throughput, B against A: batch create −4.5 % ±
  0.8 (shared-8), −3.2 % ± 0.5 (mongo-bound), −1.2 % / −1.8 % ± 1.0 (broker-isolated, the two series); batch delete
  −3.9 % ± 1.0, −1.2 % ± 0.4, −0.8 %. B-old against A in the same views: −0.8 %, −0.5 %, +1.1 % (batch create) and
  −0.1 %, −0.3 %, +0.7 % (batch delete) - the old indexes on the new binary give the old numbers back, so the cost
  is the index. Batch update, create (c50) and the `PATCH` control: within ±1.5 % in every view.
- **In MongoDB's CPU**: +2.9 µs per batch-created entity (39.0 -> 41.9, +7.4 %, shared-8; +2.8 % mongo-bound,
  +10.6 % broker-isolated) and +4 µs per batch-deleted one (+4.7 %, +2.0 %, +7.8 %); a single create +1-2 %, an update
  nothing - an update does not change an indexed field.
- **The reads, the same runs**: a page of a 1 % type ×6.9 (broker-isolated), ×7.3 (mongo-bound), **×23.6
  (shared-8: 1 110 -> 26 228 requests/s)**; MongoDB CPU for that page 13 767 -> 234 µs (shared-8). A query of the
  fixture's one type (`limit=20`): +2.9 % ± 0.3 (shared-8), MongoDB CPU −6 % per request. Retrieve: no change.
- **One rare-type page saves the MongoDB CPU of ~4 700 batch-created entities** (13 533 µs against 2.9 µs, shared-8).
- **The session that showed batch create −12 %** (`perfRun.sh` unchanged, MongoDB unpinned, wrk on 14 cores beside
  it) measured contention, not the index: its three `main` runs alone spread 10.7 %, and no view here - each with
  MongoDB, the broker and wrk on cores of their own - shows more than −4.5 % ± 0.8.

**Conclusion:** the index costs a batch write 1-4.5 % of throughput (the most where broker and database share the
cores) and 3-4 µs of MongoDB CPU per entity, and nothing on single-entity writes, updates and reads; it makes a page
of a rare type 7-24x faster and an ordinary query by type up to 3 % faster. It stays.

`corDB` on the same 8 cores, for reference: batch create 19 884 requests/s against 11 519 (mongoc, B), batch update
38 828 against 2 891, `PATCH` 137 386 against 25 407, retrieve 497 354 against 72 328 (wrk on six cores - for the
largest `corDB` rates the load generator may be the limit).

### The q pre-filter and declared indexes on mongoc

A `q` value term on `mongoc` is a `$expr` over every instance of the attribute, and no index serves it. The
pre-filter (`COR_FEATURE_Q_PREFILTER`) adds a condition in front of it that an index can serve
([q and the mongoc indexes](installation.md#q-and-the-mongoc-indexes)). A declared index provides that index
([Declared indexes](installation.md#declared-indexes)).

**Reads.** Measured in mongosh, 2026-10-22, MongoDB 8.2.12: 200 000 documents in the shape mongoc writes, the
filter mongoc builds for `q=speed>=995`, 1 200 matches:

| filter | time |
|---|---:|
| `$expr` only (before the pre-filter) | 258.8 ms |
| pre-filter + `$expr`, no index | 73.4 ms |
| pre-filter + `$expr`, the two indexes of a declaration | 3.4 ms - 1 200 documents examined |

The broker's own query, read from MongoDB's profiler, with `--dbValueIndexes` and `/admin/indexes`
(`db_indexes_mongoc.test`): `type=T&q=temp>190` over 201 entities uses both indexes of `temp` and examines the
6 entities it returns. A query whose type a declaration narrowed to another type does not use them.

**Writes: what the mark costs.** Every write of an attribute checks whether it has an instance of a datasetId,
to write the mark. A/B, 2026-10-22 10:43-11:47: release build of `main` `3197d718`; A = its `mongoc.so`, B =
`mongoc.so` from the same source with `-DCOR_FEATURE_Q_PREFILTER=OFF`, only the plugin swapped between runs. perfRun
with its defaults (5 s x 3 repeats, 8 threads, no pinning), MongoDB 8.2.12 local, the perf database dropped
before each run. Order ON, OFF, OFF, ON; the figure is the mean of the two runs of each:

| scenario | ON / OFF |
|---|---:|
| create, 50 connections | +1.0 % |
| batch create of 20, 50 connections | +0.1 % |
| PATCH, 50 connections | -0.1 % |
| merge, 50 connections | -1.0 % |
| big entity PATCH / create, 50 connections | +1.3 % / +1.0 % |

The reads, whose code is the same in A and B, moved by -1.8 to +2.7 % in the same runs: the writes are within the
noise. perfRun's entities have no instance of a datasetId, so no mark is written - this is the check every write
pays. A marked attribute writes 18 bytes more (`"@datasetIds": true`).

**Through the broker**, the harness of [corDB's declared indexes](#cordbs-declared-indexes) (the same
100 000 entities, wrk, 8 threads, 50 connections, off / on / on / off), `mongoc` release build `e3fef490`,
MongoDB 8.2.12 local, the database dropped before each run; the create rows a run of their own:

| scenario | off | on | on / off | µs a request, off -> on |
|---|---:|---:|---:|---:|
| `q=speed==1234` (10 matches), `limit=20` | 6 | 5 515 | x919 | 166 667 -> 181 |
| `q=speed>9990` (90 matches), `limit=20` | 24.5 | 1 827 | x75 | 40 816 -> 547 |
| `q=speed>9900` (990 matches, 1 %), `limit=20` | 81 | 224.5 | x2.8 | 12 346 -> 4 454 |
| `q=speed>5000` (50 %), `limit=20` | 163 | 161.5 | -0.9 % | |
| `q=speed>5000`, `count=true&limit=0` | under 1 | under 1 | | |
| `q=other==1234` (not declared), `limit=20` | 6 | 6 | | |
| no `q`, `limit=20` | 17 851 | 17 526 | -1.8 % | 56.0 -> 57.1 |
| `PATCH` of `other` | 20 391 | 20 261 | -0.6 % | 49.04 -> 49.36 (+0.31) |
| `PATCH` of `speed` | 20 447 | 19 436 | -4.9 % | 48.91 -> 51.45 (+2.54) |
| create, with `speed` | 58 874 | 56 426 | -4.2 % | 16.99 -> 17.72 (+0.74) |

The p50 of `q=speed==1234`: 3.85 s -> 8.6 ms.

### What automatic EntityMaps cost

Since #298 (roadmap § 13) a local `GET /ngsi-ld/v1/entities` whose first page (`offset` 0, no `orderBy`) has more
matches than `limit` also scans the ids of every match and stores them as an EntityMap (`--entityMapMemory`,
default 64 MiB, least recently used first out); the pages after it are served from the map
([EntityMaps](installation.md#entitymaps)). Measured 2026-10-09 12:09-13:21.

| | |
|---|---|
| Builds | A = `2fcadbb3` (`main` before #298) with corNgsild `078215d`, corDB `41e9232`; B = `f73ee184` (#298) with corNgsild `e86fb5b`, corDB `51d0cd3`; every other library at its `main`. Release, every library release, no `COR_T_ON` marker; the release `admin.so` loaded in both (for `/metrics`) |
| Machine | AMD Ryzen 9 8940HX, governor `powersave`, idle states deep |
| Placement | broker on CPUs 0-1, wrk on 2-7, MongoDB 8.2.12 (container, port mapping) pinned to 8-15 and their siblings - the broker-isolated view of "The new index and writes" |
| Stores | perfRun's: the 100-entity fixture; 100 000 entities, 1 % type `Rare`; 300 000 entities, 1 % type R1 and 0.1 % type R01. A fresh database per store, a fresh broker before every scenario (no map carried over). corDB with `--dbDir` on the local NVMe disk |
| Load | perfRun's request shapes, 50 connections unless noted, 10 s x 5 per scenario, a run's figure the median of its repeats |
| Runs | mongoc A, mongoc B, corDB A, corDB B, mongoc A (stopped there: the differences are many times the spread) |

wrk asks every request at `offset` 0 again - the first page, many times, which is what an application polling
a query does. Nothing asks for page two, so on B every one of those requests made a map that nobody used.

**mongoc**, requests/s (A: mean of two runs ± their sd; B: one run), p99, CPU per request:

| requests/s | A (before #298) | B (`main`, automatic EntityMaps) | B vs A | p99 ms, A / B | broker CPU µs/request, A / B | MongoDB CPU µs/request, A / B |
|---|---:|---:|---:|---:|---:|---:|
| query `limit=1` | 33 882 ± 3.2 % | 3 152 | -90.7 % | 2.98 / 42.03 | 59 / 413 | 148 / 287 |
| query `limit=20` | 11 652 ± 0.3 % | 2 954 | -74.6 % | 6.85 / 46.58 | 171 / 519 | 142 / 303 |
| query `limit=20`, c200 | 11 754 ± 2.5 % | 2 921 | -75.1 % | 19.98 / 98.56 | 170 / 529 | 143 / 304 |
| query `limit=100` (one page: no map) | 3 194 ± 3.9 % | 3 239 | +1.4 % | 32.47 / 29.59 | 626 / 617 | 256 / 255 |
| `GET /entities/{id}` | 39 610 ± 2.8 % | 40 247 | +1.6 % | 2.95 / 2.86 | 51 / 49 | 61 / 61 |
| `PATCH`, c50 (control) | 21 400 ± 1.9 % | 21 536 | +0.6 % | 3.24 / 3.19 | 94 / 93 | 258 / 252 |
| 100 000, 1 % type: `limit=20` | 11 695 ± 1.2 % | 2 225 | -81.0 % | 6.75 / 28.01 | 171 / 378 | 148 / 3531 |
| 100 000, 1 %: `limit=100` | 3 292 ± 1.8 % | 2 099 | -36.2 % | 30.08 / 29.22 | 608 / 889 | 276 / 3726 |
| 100 000, 1 %: `offset=500` (no map) | 7 328 ± 5.5 % | 7 601 | +3.7 % | 9.88 / 9.55 | 197 / 190 | 1157 / 1053 |
| 100 000, 1 %: `offset=500` - B through the first page's map | 7 326 ± 5.6 % | 3 843 | -47.5 % | 9.89 / 16.65 | 192 / 521 | 1160 / 1350 |
| 300 000, 1 % type: `limit=20` | 11 894 ± 2.0 % | 574 | -95.2 % | 6.68 / 106.07 | 168 / 580 | 148 / 22590 |
| 300 000, 1 %: `offset=1000` (no map) | 3 964 ± 0.4 % | 3 123 | -21.2 % | 17.73 / 20.09 | 186 / 181 | 2135 / 5097 |
| 300 000, 0.1 % type: `limit=20` | 11 908 ± 2.2 % | 5 113 | -57.1 % | 6.70 / 14.88 | 168 / 376 | 151 / 1892 |
| 300 000, 0.1 %: `offset=200` (no map) | 11 396 ± 0.9 % | 11 460 | +0.6 % | 6.84 / 6.75 | 175 / 174 | 346 / 343 |

**corDB** (`--dbDir`), one run each:

| requests/s | A (before #298) | B (`main`, automatic EntityMaps) | B vs A | p99 ms, A / B | broker CPU µs/request, A / B |
|---|---:|---:|---:|---:|---:|
| query `limit=1` | 153 855 | 9 070 | -94.1 % | 0.38 / 6.51 | 13 / 138 |
| query `limit=20` | 22 656 | 4 001 | -82.3 % | 2.53 / 14.48 | 88 / 348 |
| query `limit=20`, c200 | 22 498 | 4 067 | -81.9 % | 9.42 / 55.74 | 89 / 345 |
| query `limit=100` (one page: no map) | 5 075 | 5 102 | +0.5 % | 10.36 / 11.06 | 394 / 392 |
| `GET /entities/{id}` | 169 745 | 173 549 | +2.2 % | 0.32 / 0.31 | 12 / 12 |
| `PATCH`, c50 (control) | 182 338 | 180 195 | -1.2 % | 0.47 / 0.44 | 11 / 11 |
| 100 000, 1 % type: `limit=20` | 16 181 | 232 | -98.6 % | 3.31 / 284.44 | 123 / 8541 |
| 100 000, 1 %: `limit=100` | 3 617 | 221 | -93.9 % | 14.49 / 299.00 | 553 / 8977 |
| 100 000, 1 %: `offset=500` (no map) | 932 | 920 | -1.3 % | 62.48 / 67.42 | 2139 / 2253 |
| 100 000, 1 %: `offset=500` - B through the first page's map | 869 | 21 832 | +2412.3 % | 65.70 / 2.59 | 2308 / 91 |
| 300 000, 1 % type: `limit=20` | 16 372 | 66 | -99.6 % | 3.25 / 1298.46 | 122 / 30082 |
| 300 000, 1 %: `offset=1000` (no map) | 236 | 241 | +2.1 % | 287.12 / 268.39 | 8530 / 8306 |
| 300 000, 0.1 % type: `limit=20` | 4 975 | 66 | -98.7 % | 10.64 / 1299.22 | 402 / 30360 |
| 300 000, 0.1 %: `offset=200` (no map) | 107 | 108 | +0.9 % | 739.82 / 735.77 | 18585 / 18535 |

The deep page "through the first page's map": on B, the first page's `Link: rel="next"` (`?entityMap=<id>&...`) with
its `offset` set to 500, asked repeatedly - a page served from the map; on A (no map) the plain `offset=500` query.

**The EntityMap store after each scenario** (B; `ngsild_entity_map_store_size` and `ngsild_entity_map_bytes` from
`/metrics`) and the broker's RSS, mongoc:

| after | ngsild_entity_map_store_size | ngsild_entity_map_bytes | RSS A, MiB | RSS B, MiB |
|---|---:|---:|---:|---:|
| query `limit=1` | 8 995 | 67 102 700 | 49 | 114 |
| query `limit=20` | 8 993 | 67 087 780 | 54 | 128 |
| query `limit=20`, c200 | 8 994 | 67 100 511 | 78 | 134 |
| query `limit=100` (one page: no map) | 0 | 0 | 77 | 71 |
| `GET /entities/{id}` | 0 | 0 | 49 | 48 |
| 100 000, 1 % type: `limit=20` | 903 | 67 052 265 | 56 | 142 |
| 100 000, 1 %: `limit=100` | 903 | 67 052 516 | 89 | 175 |
| 100 000, 1 %: `offset=500` (no map) | 0 | 0 | 55 | 55 |
| 100 000, 1 %: `offset=500` - B through the first page's map | 1 | 74 255 | 55 | 52 |
| 300 000, 1 % type: `limit=20` | 299 | 67 051 049 | 60 | 162 |
| 300 000, 1 %: `offset=1000` (no map) | 0 | 0 | 53 | 52 |
| 300 000, 0.1 % type: `limit=20` | 2 950 | 67 106 600 | 57 | 147 |
| 300 000, 0.1 %: `offset=200` (no map) | 0 | 0 | 57 | 57 |

corDB:

| after | ngsild_entity_map_store_size | ngsild_entity_map_bytes | RSS A, MiB | RSS B, MiB |
|---|---:|---:|---:|---:|
| query `limit=1` | 8 995 | 67 102 700 | 17 | 77 |
| query `limit=20` | 8 995 | 67 102 700 | 18 | 76 |
| query `limit=20`, c200 | 8 995 | 67 102 700 | 22 | 81 |
| query `limit=100` (one page: no map) | 0 | 0 | 18 | 18 |
| `GET /entities/{id}` | 0 | 0 | 17 | 17 |
| 100 000, 1 % type: `limit=20` | 902 | 66 978 010 | 208 | 284 |
| 100 000, 1 %: `limit=100` | 903 | 67 052 265 | 209 | 284 |
| 100 000, 1 %: `offset=500` (no map) | 0 | 0 | 209 | 209 |
| 100 000, 1 %: `offset=500` - B through the first page's map | 1 | 74 255 | 209 | 208 |
| 300 000, 1 % type: `limit=20` | 299 | 67 051 049 | 590 | 670 |
| 300 000, 1 %: `offset=1000` (no map) | 0 | 0 | 591 | 591 |
| 300 000, 0.1 % type: `limit=20` | 2 949 | 67 083 852 | 590 | 677 |
| 300 000, 0.1 %: `offset=200` (no map) | 0 | 0 | 591 | 591 |

- **Every first page with more matches than `limit` costs 36-99.6 %** of its throughput: mongoc `limit=1` 33 882 ->
  3 152, `limit=20` 11 652 -> 2 954; the 1 % type of the 300 000-entity store 11 894 -> 574; corDB `limit=1` 153 855
  -> 9 070, `limit=20` 22 656 -> 4 001, the 1 % type of 300 000 16 372 -> 66 (p99 3.3 ms -> 1.3 s, 30 ms of broker
  CPU per request). The scan of every match is paid on every first page; the map store stays at its 64 MiB cap
  (~9 000 maps of ~7.5 KB for 100 matches, ~900 of ~74 KB for 1 000, ~300 of ~224 KB for 3 000), and the broker's RSS
  grows by 60-90 MiB.
- **Unchanged** where no map is made: a query of one page (`limit=100` over 100 matches), retrieve, `PATCH` (the
  control), and a query starting at another `offset` - within ±4 % on both stores, but one: mongoc, the 1 % type of
  300 000 at `offset=1000`, −21.2 % (3 964 -> 3 123), MongoDB CPU per request 2 135 -> 5 097 µs. Not B's: A and B send
  MongoDB the same command for it, and on one store they answer it at the same rate - each run here built its own
  store, and the same query's cost differs from one such store to the next by that much (see the next section).
- **A page through the map**: corDB ×25 (869 -> 21 832 requests/s for `offset=500` of the 1 % type) - corDB's own
  deep `offset` is a scan, the map is a slice; mongoc −47.5 % (7 326 -> 3 843) - the page fetched its 20 entities
  with 20 queries, one after the other (broker CPU 192 -> 521 µs, MongoDB CPU 1 160 -> 1 350 µs per request).

**Conclusion:** as merged, automatic EntityMaps cost every first page of a query with more matches than `limit`
36-99.6 % of its throughput, on both stores, and pay off only for a client that pages deep on corDB.

### What automatic EntityMaps cost - and the fix

The fix (branch `fix/entitymap-cost`):

- **No automatic map for a local query** by default: `--autoEntityMaps none|distributed|all` (default
  `distributed` - a distributed query has no correct second page without one); `entityMap=true` and
  `/entityMaps` as before ([EntityMaps](installation.md#entitymaps)).
- **A page of a map fetches its entities one call per source**: the local ones in one call to the store
  (`db.entityBulkRetrieve` - MongoDB one `{_id: {$in: [...]}}` query, corDB the id index under one read lock), each
  Context Source's in one `GET /entities?type=..&id=a,b,c` (all sources in parallel) - not one fetch per entity.
- **A local query pages by position** ([Pagination](installation.md#pagination)): its links name the page's last /
  first entity (`pageAfter` / `pageBefore` = `<createdAt>,<id>`), and the store reads from there - MongoDB an index
  range on `{type, createdAt, _id}` (`explain()`: no `SKIP`, no `SORT`, 22 keys and 22 documents for a page of 20 at
  depth 1 000 of the 1 % type of 300 000), corDB the walk from that entity (the id index).

Measured 2026-10-09 15:26-16:40.

| | |
|---|---|
| Builds | A = `2fcadbb3` and B = `f73ee184` as above; C = `fix/entitymap-cost` `260e3e27` with corNgsild `72b8894`, corDB `cb3a3e1`, every other library as B. Release, every library release; the release `admin.so` loaded (for `/metrics`) |
| Machine, placement | as above: broker on CPUs 0-1, wrk on 2-7, MongoDB 8.2.12 pinned to 8-15 and their siblings |
| Stores | the same three, corDB with `--dbDir` on the local NVMe disk - but **each store created once** (by A) and every variant measured on it, scenario by scenario, the order of A / B / C rotating from one scenario to the next. The runs above built a store per variant, and the cost of the same MongoDB query differs from one freshly built store to the next by more than the differences looked for here (below) |
| Load | 10 s x 5 per scenario and variant, a fresh broker before each, a run's figure the median of its repeats; 50 connections |
| Runs | mongoc twice (the mean, ± half the spread of the two), corDB once |
| Deep pages | by `offset` (A, B, C - C pages a client's own `offset` as A does); through a map the client asked for (`entityMap=true`, then the map's page at `offset=500` - not A: its requested map froze `limit` + 1 ids); by position (C: the first page's `next` followed 25 / 50 times, then that page asked repeatedly) |

**mongoc**

| requests/s | A (before #298) | B (#298) | C (the fix) | C vs A | p99 ms A / B / C | broker CPU µs/request A / B / C | MongoDB CPU µs/request A / B / C |
|---|---:|---:|---:|---:|---:|---:|---:|
| query `limit=1` (100 entities) | 30 920 ± 2.2 % | 3 042 ± 2.3 % | 30 164 ± 3.1 % | -2.4 % | 3.51 / 42.51 / 3.31 | 65 / 430 / 66 | 216 / 353 / 211 |
| query `limit=20` (100 entities) | 11 354 ± 2.0 % | 2 802 ± 1.0 % | 11 192 ± 3.1 % | -1.4 % | 7.06 / 49.23 / 7.23 | 176 / 537 / 179 | 185 / 372 / 184 |
| 100 000, 1 % type: first page `limit=20` | 11 440 ± 1.7 % | 2 032 ± 4.8 % | 11 381 ± 1.6 % | -0.5 % | 7.09 / 30.55 / 6.92 | 175 / 395 / 176 | 192 / 4269 / 191 |
| 100 000, 1 %: `offset=500` | 6 914 ± 4.5 % | 6 498 ± 5.0 % | 6 143 ± 10.8 % | -11.2 % | 10.39 / 10.98 / 11.81 | 199 / 203 / 205 | 1284 / 1509 / 1852 |
| 100 000, 1 %: depth 500 through a requested map (`entityMap=true`, then its page at `offset=500`) | - | 3 098 ± 1.9 % | 11 056 ± 1.2 % | +59.9 % vs A at `offset` | - / 20.22 / 7.43 | - / 646 / 181 | - / 2630 / 213 |
| 100 000, 1 %: depth 500 by position (`next` followed 25 times: `pageAfter`) | - | - | 10 972 ± 0.4 % | ×1.6 vs A at `offset` | - / - / 7.31 | - / - / 182 | - / - / 251 |
| 300 000, 1 % type: first page `limit=20` | 11 340 ± 0.4 % | 558 ± 0.6 % | 11 393 ± 1.0 % | +0.5 % | 7.14 / 109.59 / 6.99 | 176 / 594 / 176 | 195 / 28458 / 190 |
| 300 000, 1 %: `offset=1000` | 3 396 ± 0.1 % | 3 546 ± 0.8 % | 3 485 ± 2.8 % | +2.6 % | 20.27 / 19.51 / 19.85 | 192 / 194 / 194 | 3178 / 2783 / 2965 |
| 300 000, 1 %: depth 1 000 by position (`pageAfter`) | - | - | 11 301 ± 0.2 % | ×3.3 vs A at `offset` | - / - / 7.02 | - / - / 177 | - / - / 250 |

**corDB**

| requests/s | A (before #298) | B (#298) | C (the fix) | C vs A | p99 ms A / B / C | broker CPU µs/request A / B / C |
|---|---:|---:|---:|---:|---:|---:|
| query `limit=1` (100 entities) | 149 804 | 8 854 | 142 819 | -4.7 % | 0.39 / 7.26 / 0.39 | 13 / 140 / 14 |
| query `limit=20` (100 entities) | 21 776 | 3 992 | 21 582 | -0.9 % | 2.28 / 16.54 / 2.37 | 92 / 352 / 93 |
| 100 000, 1 % type: first page `limit=20` | 15 498 | 226 | 15 562 | +0.4 % | 3.70 / 288.38 / 3.44 | 129 / 8752 / 129 |
| 100 000, 1 %: `offset=500` | 837 | 907 | 921 | +10.0 % | 73.75 / 64.53 / 65.92 | 2390 / 2207 / 2172 |
| 100 000, 1 %: depth 500 through a requested map (`entityMap=true`, then its page at `offset=500`) | - | 21 576 | 21 380 | +2454.4 % vs A at `offset` | - / 2.46 / 2.48 | - / 92 / 93 |
| 100 000, 1 %: depth 500 by position (`next` followed 25 times: `pageAfter`) | - | - | 15 549 | ×18.6 vs A at `offset` | - / - / 3.33 | - / - / 129 |
| 300 000, 1 % type: first page `limit=20` | 16 222 | 69 | 16 018 | -1.3 % | 3.52 / 1242.84 / 3.31 | 123 / 29116 / 125 |
| 300 000, 1 %: `offset=1000` | 247 | 240 | 243 | -1.6 % | 256.63 / 274.23 / 269.83 | 8099 / 8349 / 8236 |
| 300 000, 1 %: depth 1 000 by position (`pageAfter`) | - | - | 15 958 | ×64.6 vs A at `offset` | - / - / 3.45 | - / - / 125 |

The 100-entity first pages again (17:00-17:15), after the links stopped copying a value that has nothing to encode
(corNgsild `605255d`; C = coraine `ba00921a`, which also fetches a map page's remote entities per source), two runs
of each store, the store again shared by A, B and C:

| requests/s | A | B | C | C vs A | broker CPU µs/request A / B / C |
|---|---:|---:|---:|---:|---:|
| mongoc, query `limit=1` | 31 808 ± 0.8 % | 3 098 ± 0.6 % | 31 058 ± 0.6 % | -2.4 % | 63 / 423 / 64 |
| mongoc, query `limit=20` | 11 538 ± 0.0 % | 2 840 ± 0.5 % | 11 406 ± 0.6 % | -1.1 % | 173 / 531 / 175 |
| corDB, query `limit=1` | 154 156 ± 0.9 % | 8 470 ± 29.2 % | 151 214 ± 1.1 % | -1.9 % | 13 / 156 / 13 |
| corDB, query `limit=20` | 22 636 ± 0.1 % | 4 263 ± 10.8 % | 22 497 ± 0.0 % | -0.6 % | 88 / 336 / 89 |

What is left on `limit=1` (-2 %, ~0.3 µs of a 13 µs request on corDB) is the position link: the page's last
entity's `createdAt` and id, and the link built from them.

The maps: B holds 64 MiB of them after every first-page scenario (~9 000, ~900 and ~300 maps) and its RSS is
60-105 MiB above A's; C makes none (`ngsild_entity_map_store_size` 0, RSS as A's), but the one a client asks for.

- **Every first page is back at A**: mongoc within -2.4 % ... +0.5 % (the spread of the two runs is 1-3 %), corDB
  within -1.9 % ... +0.4 % (`limit=1` -4.7 % in the one full run, -1.9 % in the two runs after it).
  B: -75 % to -95 % on mongoc, -82 % to -99.6 % on corDB.
- **A deep page by position costs what the first page costs**: mongoc 10 972 (depth 500) and 11 301 requests/s
  (depth 1 000) against 6 914 and 3 396 by `offset` (×1.6, ×3.3; MongoDB CPU 250 µs per request against 1 284 and
  3 178); corDB 15 549 and 15 958 against 837 and 247 (×18.6, ×64.6) - corDB's `offset` walks every match before
  the page, the position starts at the page.
- **A page through a requested map**: mongoc 3 098 -> 11 056 requests/s (MongoDB CPU 2 630 -> 213 µs per request:
  one query for the page's 20 entities instead of 20) - now faster than the same page by `offset` (6 914); corDB
  unchanged (21 576 / 21 380 - its retrieves by id were already one hash each).
- **`offset` itself is unchanged**: C sends MongoDB the same command for an `offset` page as A. The 100 000 store's
  `offset=500` on mongoc reads -11.2 % ± 10.8 % for C - MongoDB's CPU per request for it ranged over 1 284-1 852 µs
  across the runs and variants here, all sending that one command. That is the variance behind the "-21 %" above:
  with the profiler on (level 2) A and B send the identical `find` for the 300 000 store's `offset=1000` (filter
  `{type: {$in: [R1]}}`, sort `{createdAt: 1, _id: 1}`, skip 1 000, limit 21; plan `IXSCAN {type, createdAt, _id}`,
  1 021 keys, 21 documents, ~0.95 ms of CPU), and on ONE store they ran it at 3 644 and 3 645 requests/s (MongoDB CPU
  2 702 / 2 695 µs per request) - while across three stores built the same way the same query ran at 3 100-3 650.
- **The ids-only scan** (an automatic map with `--autoEntityMaps all`, or `entityMap=true`) reads the index alone:
  `explain()` of the 1 % type of 300 000 - `PROJECTION_COVERED` over `IXSCAN {type, createdAt, _id}`, 3 000 keys, 0
  documents. What it costs is the scan of every match, on every first page; an entity whose `type` is an array makes
  the index multikey, and then every match is read whole.
- **A map page's remote entities**, one request per Context Source: not measured (perfRun has no distributed
  scenario); `entitymap_page_per_source` counts the sources' requests - one entity query per source per page, where
  a page of 10 cost 6 + 3 entity retrieves before.

### What the data takes on disk

perfRun's fixture entity (five attributes, ~550 bytes of JSON), created with batch creates of 500;
for the history, every entity's `speed` then updated ten times (batch updates). Bytes on disk, the
databases in containers on the host network, 2026-10-05:

**Current state:**

| | 1 000 entities | 100 000 entities | per entity |
|---|---:|---:|---:|
| corDB, `--dbDir` (the log, and the snapshot of a clean stop: the same size) | 740 172 | 74 418 601 | 744 |
| corDB, `--dbDir --dbCompress` (the snapshot of a clean stop) | 12 282 | 1 360 203 | 14 |
| MongoDB 8.2, the documents (`dataSize`, BSON) | 1 067 786 | 107 177 790 | 1 072 |
| MongoDB 8.2, on disk (`storageSize` + `indexSize`) | 196 608 | 11 329 536 | 113 |

**History, ten updates of every entity:**

| | 1 000 entities | 100 000 entities |
|---|---:|---:|
| corDB, `--troe corDB` (`hist-*.cor`) | 4 225 466 | 425 960 175 |
| corDB, `--troe corDB --dbCompress` | 4 225 466 ¹ | 52 081 577 ² |
| TimescaleDB (PostgreSQL 16), `--troe timescale` (the database's growth) | 28 088 840 | 1 727 322 632 |

¹ all of it in the open segment (under 64 MiB), which `--dbCompress` never compresses
² six finished segments compressed, the open one not

- **History: corDB takes a quarter to a sixth** of TimescaleDB's room - with `--dbCompress` a
  thirty-third, once its segments are finished. TimescaleDB's own compression (a policy per
  hypertable) is off, as coraine creates the tables.
- **Current state: without `--dbCompress`, MongoDB takes a sixth of corDB's room; with it, corDB
  takes an eighth of MongoDB's.** corDB's records are a third smaller than MongoDB's documents, but
  MongoDB compresses its files (WiredTiger, snappy) and corDB only with the option. This fixture
  favours a compressor - every entity carries the same 200-character description and the same
  names. And a corDB record decodes on its own, so each one carries its attributes' expanded IRIs
  (`https://uri.etsi.org/ngsi-ld/default-context/speed`) again: most of its 744 bytes.

### A store of one and ten million entities

perfRun's larger store at `PERF_BIG_ENTITIES=1000000` and `10000000`: perfRun's fixture entity (five
attributes, ~550 bytes of JSON), 1 % of type `R1`, 0.1 % of type `R01`, the rest `Common`. The store is
filled with batch creates of 500, one after the other from one client. Then, on random entities of the
whole store:

- `big_retrieve`: GET by id.
- `big_patch`: PATCH of one attribute.
- `big_create`: POST of new entities, measured last because it grows the store.

| | |
|---|---|
| Machine | AMD Ryzen 9 8940HX, 16 cores / 32 threads, 60 GiB; laptop, mains power, nothing else running |
| Broker | coraine 0.6.0-dev release build (main, b23e42f0), libmicrohttpd, not pinned to cores |
| Load | `test/perf/perfRun.sh <db>` with `PERF_BIG_ENTITIES`, its defaults otherwise (5 s x 3 per scenario, the median of the three, 50 connections) |
| mongoc | MongoDB 8.2 in a container (`mongo:8.2`) on the host network |
| corDB | `--dbDir` (`PERF_DB_DIR`) on the local NVMe, the durable configuration |
| Date | 2026-10-19 |

**Requests a second, c50 (p50 in µs):**

| Scenario | mongoc 1M | mongoc 10M | corDB 1M | corDB 10M |
|---|---:|---:|---:|---:|
| `big_retrieve` | 59 815 (756) | 59 167 (765) | 483 327 (84) | 496 014 (82) |
| `big_patch` | 18 880 (2 481) | 17 561 (2 670) | 91 261 (532) | 95 810 (442) |
| `big_create` | 48 215 (935) | 48 469 (924) | 84 597 (510) | 101 186 (451) |
| `big_r1_l20`, first page of a 1 % type | 16 670 (2 837) | 17 188 (2 750) | 78 832 (517) | 83 418 (522) |
| `big_r1_l20_o1000`, `offset=1000` | 1 409 (33 837) | 1 424 (33 418) | 2 093 (20 072) | 1 942 (19 584) |
| `big_r01_l20`, first page of a 0.1 % type | 16 474 (2 845) | 16 551 (2 834) | 22 462 (1 709) | 25 042 (1 556) |
| `big_r01_l20_o200`, `offset=200` | 5 300 (8 967) | 5 321 (8 922) | 814 (62 021) | 852 (41 815) |

The same requests on the same run's 100-entity fixture (`retrieve_c50`, `patch_c50`, `create_c50`):

| | mongoc 1M | mongoc 10M | corDB 1M | corDB 10M |
|---|---:|---:|---:|---:|
| `retrieve_c50` | 61 845 | 61 642 | 588 953 | 603 266 |
| `patch_c50` | 18 879 | 18 892 | 104 697 | 106 284 |
| `create_c50` | 50 505 | 49 525 | 87 405 | 88 313 |

**What holding the store costs**, read right after the fill:

| | mongoc 1M | mongoc 10M | corDB 1M | corDB 10M |
|---|---:|---:|---:|---:|
| Fill, seconds | 244.2 | 2 429.7 | 237.0 | 2 358.7 |
| Broker RSS | 125 MiB | 125 MiB | 2.04 GiB | 19.5 GiB |
| mongod RSS | 1.25 GiB | 1.77 GiB | — | — |
| MongoDB documents (`dataSize`) | 768 MiB | 7.5 GiB | — | — |
| MongoDB on disk (`storageSize` + `indexSize`, after `fsync`) | 128 MiB | 1.27 GiB | — | — |
| corDB `--dbDir` (`du`) | — | — | 602 MiB | 5.9 GiB |

- **Ten times the store, the same rates.** From 1M to 10M, every scenario moved by 6 % or less, with four
  exceptions. Dropped: mongoc's PATCH (-7 %) and corDB's R1 deep page (-7 %). Rose: corDB's create (+20 %)
  and its first R01 page (+11 %).
- **Against the 100-entity fixture, at 10M:** mongoc is 2-7 % slower. corDB's retrieve is 18 % slower,
  its PATCH 10 % slower, and its create 15 % faster.
- **mongoc: the broker does not grow with the store.** It holds 125 MiB at one million and at ten.
  mongod's RSS grows by half a GiB.
- **corDB: an entity is RAM, ~2.0 KiB of it** at one and ten million (2.14 and 2.05 KiB a resident
  entity). That is less than the [RAM](#ram) section's 3.5 KiB at 100 000. On disk an entity takes ~630
  bytes, in either size.
- **The fill time is the client's.** One `curl` per batch of 500, one after the other, takes the same
  ~240 µs an entity on both databases. It grows linearly with the store and does not measure the broker.
- **corDB's deep page of a rare type is slow.** `big_r01_l20_o200` runs at 814 / 852 a second, against
  mongoc's 5 300. The rate does not depend on the store's size, 1M or 10M, but on the offset into the
  type. Its first page, and the deep page of the 1 % type, are faster than mongoc's. With
  [corDB's type index](#cordbs-type-index) it runs at 103 560.

### corDB's type index

corDB keeps a list of each type's entities, in the store's order, and a query by one type (or one AND
group of types) walks that list instead of the store - corDB's README, "Queries by type - the type index".
Built with it (`COR_FEATURE_TYPE_INDEX=1`, the default) and without it, the same broker otherwise
(b23e42f0), on the machine and configuration of the section above, corDB with `--dbDir`, 2026-10-20.

**The larger store at one million entities**, one run each (without: the 1M run above):

| Scenario | without | with | |
|---|---:|---:|---:|
| `big_r01_l20_o200`, deep page of a 0.1 % type | 814 (62 021) | 103 560 (420) | x127 |
| `big_r1_l20_o1000`, deep page of a 1 % type | 2 093 (20 072) | 83 929 (525) | x40 |
| `big_r01_l20`, first page of a 0.1 % type | 22 462 (1 709) | 110 862 (398) | x4.9 |
| `big_r1_l20`, first page of a 1 % type | 78 832 (517) | 115 900 (361) | +47 % |
| `big_retrieve` | 483 327 | 488 477 | +1.1 % |
| `big_patch` | 91 261 | 90 128 | -1.2 % |
| `big_create` | 84 597 | 72 850 | -13.9 % |
| Broker RSS after the fill | 2.04 GiB | 2.09 GiB | +2.4 %, 51 bytes an entity |
| `--dbDir` | 602 MiB | 602 MiB | the index is not on disk |

**Every scenario, ABBA** (with, without, without, with), `PERF_BIG_ENTITIES=1000`, the mean of the two
runs of each build, requests a second at c50 unless named:

| Scenario | without | with | |
|---|---:|---:|---:|
| `rare_l20_o500`, deep page of a 1 % type in 100 100 entities | 4 679 | 96 866 | x21 |
| `rare_l20` / `rare_l100` | 81 158 / 18 662 | 115 104 / 26 779 | +42 % / +43 % |
| `query_c50` / `query_l100_c50` (a type that is the whole store) | 113 293 / 25 898 | 113 188 / 25 347 | -0.1 % / -2.1 % |
| `retrieve_c50` | 597 581 | 579 777 | -3.0 % |
| `patch_c50` | 107 049 | 102 148 | -4.6 % |
| `merge_c50` | 71 509 | 69 797 | -2.4 % |
| `create_c50` | 86 523 | 82 521 | -4.6 % |
| `batch20create_c50` | 24 796 | 16 740 | -32.5 % |
| `batch20_c50` (batch update) | 28 122 | 26 254 | -6.6 % |
| `delete_c50` / `batch20delete_c50` | 161 930 / 53 091 | 152 548 / 50 298 | -5.8 % / -5.3 % |
| `patch_subs_c50` / `patch_10subs_c50` | 79 902 / 11 895 | 83 076 / 11 836 | +4.0 % / -0.5 % |

- **A deep page of a rare type costs about what its first page costs**: `rare_l20_o500` 96 866 against
  `rare_l20` 115 104, `big_r01_l20_o200` 103 560 against `big_r01_l20` 110 862.
- **A created entity costs ~0.2 µs more under the store's write lock**: its place at the end of its
  type's list, and in the map from an entity to that place. Where creates are bound by that lock it
  shows: a batch create of 20 at c50 without `--dbDir`, ABBA, 10 s a run, 62 707 -> 51 350 batches a
  second (-18 %), 0.80 -> 0.97 µs a created entity.
- **A batch create of 20 at c50 with `--dbDir` ran at one of two rates** in those 10 s runs: ~18 800 or
  ~14 000 batches a second. Without the index, nine runs gave 18 351 to 18 933. With it, 13 215 to
  17 917. With a busy loop of 150 cycles for each entity in the index's place (no memory touched),
  17 456 and 13 352: the write lock held a little longer put it on the lower rate. The cause was the
  snapshots, and corDB lets the writers in between a snapshot's slices now - next section. With that,
  the index costs a batch create what its time under the lock is: -9 %.
- **The other writes: -6.6 % to -2.4 %.** The other reads: -3.0 % to +1.1 %.

### Writers during a snapshot

A snapshot encodes the store in slices of 0.1 ms, each under the store's READ lock (1 000 entities, about a
millisecond, in the 2026-10-20 measurements below), and writers take the write lock between two slices. glibc's rwlock prefers readers: with
a fixed pause of 50 µs between two slices, the writers had the lock ~5 % of the time a snapshot lasted.
A store that grows is snapshotted most of the time - one is due each time the log since the last one is
as big as that snapshot - and a batch create in a growing store was bound by those pauses: two or three
batches of 20 in each.

corDB counts the writers that wait for the write lock, and between two slices a snapshot waits until
none waits, for at most three times as long as its slice took: writers have three quarters of the lock
or more while a snapshot lasts. With no writer waiting, the snapshot goes on at once.

Batch create of 20, c50, `--dbDir`, 10 s runs from an empty store (~4 M entities created in each run,
several snapshots), `wrk` with `test/perf/batchCreate.lua`, a write lock held ~20 µs a batch without the
type index and ~23 µs with it (measured with a probe around the lock), 2026-10-20:

| Batch create, batches a second | without the type index | with it | with vs without |
|---|---:|---:|---:|
| A pause of 50 µs between two slices (before) | 17 220 - 19 459 | 13 521 - 16 153 | -14 % to -28 %, at one of two rates |
| The writers waiting let in, for up to the slice's time | 22 303 / 22 455 | 19 495 / 19 644 | -12.6 % |
| The writers waiting let in, for up to three times the slice's time | 29 267 / 31 110 | 27 313 / 27 673 | -9 % |
| No snapshot in the run (`--dbSnapshotEvery 65536`), before | 37 057 / 37 557 | 33 393 / 34 521 | -8.5 % |
| `--dbLockPrefer writes`, before | 36 766 / 36 876 | 32 875 / 34 752 | -8.2 % |

- **Before, with the 50 µs pause, the write lock was held ~38 % of a run**, the broker used ~5 of 32
  hardware threads, and a writer waited 1.5 - 2.1 ms for the lock on average: the writers were bound by
  the pauses, not by the lock nor the CPU. Without a snapshot in the run the lock was held ~77 %.
- **Three times the slice's time, not once**: once gave the writers half the lock and 22 000 batches a
  second; three times, three quarters and 30 000. A snapshot under a steady stream of writers takes
  up to four times as long as with none.

**The disk, and the log beside the snapshot** (2026-12-28). The snapshot is written and synced 4 MiB at a time, 200 MB/s at most,
and the disk is left to the log for as long as each piece took; the log is allocated ahead by what the write rate asks for.
Single creates, c50, 18 s, into a store of 300 000 entities that grows to three million, `--dbDir` on an SSD, libmicrohttpd, broker on
4 cores, four brokers of each build in turns:

| | longest wait, ms | creates a second |
|---|---:|---:|
| a snapshot written at once, synced at its end (before) | 20 / 135 / 860 / 1 164 | 90 000 - 143 000 |
| 4 MiB at a time | 20 / 143 / 151 / 162 | 147 000 - 157 000 |

In the small stores of `perfRun.sh` (one 3 s run per scenario, before, after, after, before): batch create of 20 18 800 -> 25 300
batches a second (+35 %), a create's p99 2.8 -> 1.0 ms and its rate -2.7 %. The other scenarios are within -3 % to +7 %, but for PATCH with
10 subscriptions, +20 % with runs that differ as much. What froze the writers, and what was tried:
[corDB's history](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/history/persistence.md).

**Every scenario, ABBA** (before, after, after, before: corDB 7592926 and dd826a1), the type index in both, `PERF_BIG_ENTITIES=1000`,
the mean of the two runs of each build, requests a second at c50 unless named:

| Scenario | before | after | | p99 µs before / after |
|---|---:|---:|---:|---:|
| `batch20create_c50` | 15 190 | 30 040 | +97.8 % | 16 936 / 6 258 |
| `create_c50` | 84 498 | 81 206 | -3.9 % | 19 396 / 3 071 |
| `big_create_c50` | 77 750 | 79 451 | +2.2 % | 24 671 / 3 361 |
| `retrieve_c50` | 597 706 | 611 715 | +2.3 % | |
| `patch_c50` | 104 932 | 103 779 | -1.1 % | |
| `batch20delete_c50` | 51 361 | 50 011 | -2.6 % | |
| `patch_10subs_c50` | 11 560 | 11 927 | +3.2 % | |

- **The p99 of a create is a sixth to a seventh of what it was** (`create_c50`, `big_create_c50`), of a
  batch create under half.
- **The other scenarios: -1.8 % to +1.0 %.**

### corDB's declared indexes

A declared attribute (`--dbValueIndexes`, `/admin/indexes` - [Declared indexes](installation.md#declared-indexes))
is a value index in corDB's store, and a `q` term on it takes its candidates from the index instead of
walking the store - corDB's README, "Queries by value - declared indexes".

**The setup.** 2026-10-22, the release build of coraine (`main` after #444, and this section's changes) with
corDB `83b3323` (corDB#36: only the entities with a declared value in the index), corDB on disk (`--dbDir`, a
new directory each run), `--troe none`, the machine of [Profile-guided](#profile-guided-make-pgo). 100 000
entities of type `T`: `speed` = i mod 10 000 (ten entities a value), `other` = i mod 7 919; 20 000 more without
`speed` (`urn:F<i>`, for the `PUT`s); one query on `speed` after them (it builds the index). The same binary
with `--dbValueIndexes speed` (on) and without (off). wrk, 8 threads, 50 connections, 5 s x 3 a scenario (the
median); the runs in the order off, on, on, off, and the figure is the mean of the two runs of each. **µs a
request** is 1 / the rate: what one request takes of the broker at full load - a cost a request more or less
adds or saves.

| scenario | off | on | on / off | µs a request, off -> on |
|---|---:|---:|---:|---:|
| `q=speed==1234` (10 matches), `limit=20` | 900 | 374 775 | x416 | 1 111 -> 2.7 |
| `q=speed>9990` (90 matches), `limit=20` | 3 200 | 236 234 | x74 | 312.5 -> 4.2 |
| `q=speed>9900` (990 matches, 1 %), `limit=20` | 9 467 | 166 934 | x17.6 | 105.6 -> 6.0 |
| `q=speed>5000` (49 990 matches, 50 %), `limit=20` | 17 918 | 17 662 | -1.4 % | 55.8 -> 56.6 |
| `q=speed>5000`, `count=true&limit=0` | 702 | 1 136 | +62 % | 1 423 -> 880 |
| `q=other==1234` (not declared), `limit=20` | 651 | 645 | -0.9 % | 1 536 -> 1 550 |
| no `q`, `limit=20` | 268 577 | 262 305 | -2.3 % | 3.72 -> 3.81 |
| `PATCH` of `other` | 101 004 | 99 653 | -1.3 % | 9.90 -> 10.03 (+0.13) |
| `PATCH` of `speed` | 96 419 | 75 753 | -21.4 % | 10.37 -> 13.20 (+2.83) |
| create, with `speed` | 258 598 | 135 146 | -47.7 % | 3.87 -> 7.40 (+3.53) |
| `PUT` of an entity without `speed` | 140 888 | 145 326 | +3.1 % | 7.10 -> 6.88 |
| create, without `speed` (after the creates with it) | 324 030 | 292 666 | -9.7 % | 3.09 -> 3.42 (+0.33) |
| create, without `speed` (alone, a new broker each run) | 287 252 | 278 716 | -3.0 % | 3.48 -> 3.59 (+0.11) |

Each run, off / on / on / off: `q=speed==1234` 917 / 386 142 / 363 408 / 883; `PATCH` of `other` 101 127 /
99 933 / 99 373 / 100 881; `PATCH` of `speed` 96 067 / 75 412 / 76 094 / 96 771; create with `speed` 251 042 /
132 000 / 138 293 / 266 154; `PUT` without 133 094 / 145 713 / 144 938 / 148 682; create without, alone 292 422
/ 278 069 / 279 363 / 282 082. The p50 at 50 connections: `q=speed==1234` 38 ms -> 98 µs, `PATCH` of `speed`
470 -> 590 µs, create with `speed` 138 -> 333 µs.

- **A `q` on the attribute**: the fewer entities it matches, the larger the gain - x416 for 10 matches,
  x17.6 for 1 % of the store.
- **A page of a `q` that half the store matches** comes from the walk, not from the index: the walk stops at
  the page, the index gathers and sorts every candidate. corDB takes the index for a page when its
  candidates are at most `sqrt(page x entities)`, 64 at least. Without that limit (the index for every `q` it
  serves), corDB in RAM: 17 000 -> 5 500 a second.
- **A write of the declared attribute: +2.8 µs** (`PATCH`) - its entries out of and into the index, under the
  store's write lock. A create with it +3.5 µs: the index's entries and the entity's place in it.
- **An entity without a declared value is not in the index.** A write of another attribute: the names the
  write changed compared with the declared ones, +0.13 µs. A create or `PUT` of an entity without the
  attribute: a check of its declared attributes. In instructions (callgrind, 2 000 requests into 20 000
  entities): a `PATCH` of `other` 60 498 -> 60 906 (+408, +0.7 %), a create without `speed` 55 621 -> 56 267
  (+646, +1.2 %).
- **The creates without `speed` right after the creates with it: -9.7 %**; alone, -3.0 %, and the two runs
  without the index alone differ by 3.6 %. The creates with `speed` before them leave about 2 million entries
  in the index.
- **Queries that the index does not serve: within the noise** (-2.3 % to -0.9 %).
- The creates grow the store by about 1.2 million entities a run of 3 x 5 s, the index with it.

**corDB `9eb1354`**, where every entity was in the index, the same setup without the 20 000: `PATCH` of `other`
102 288 -> 100 584 (-1.7 %, +0.17 µs), of `speed` 97 887 -> 76 610 (-21.7 %), create with `speed` 255 664 ->
149 855 (-41.4 %); `q=speed==1234` 1 054 -> 374 813 (x356). With the 20 000, alone: create without `speed`
275 937 -> 247 034 (-10.5 %, +0.42 µs), `PUT` without it 140 940 -> 134 064 (-4.9 %, +0.36 µs).

**corDB `0096e48`**, where every write compared the entity's declared values with its entries, the same
setup: `PATCH` of `other` 101 896 -> 94 732 (-7.0 %, +0.74 µs), of `speed` 99 282 -> 76 274 (-23.2 %), create
251 645 -> 142 892 (-43.2 %); `q=speed==1234` 950 -> 344 265 (x362), 1 % 9 399 -> 165 266 (x17.6).

**corDB in RAM**, corDB `0096e48` without `--dbDir`: `q=speed==1234`
1 069 -> 375 893, 1 % 9 607 -> 168 878, 50 % with `limit=20` 18 240 -> 17 692, its count 813 -> 1 219, `q`
on `other` 757 -> 729, no `q` 270 679 -> 265 843; `PATCH` of `other` 133 752 -> 122 809 (-8.2 %), of `speed`
126 593 -> 90 113 (-28.8 %, +3.2 µs), create 389 127 -> 179 871 (-53.8 %, +3.0 µs). Creates alone
(`create` only, a new store each run): 390 000 off; on, 165 000 to 200 000 with `speed` in the entity, 330 000
to 385 000 without it.

### Building a declared index

What a change of the declarations costs on a running broker ([Declared indexes](installation.md#declared-indexes)).
2026-10-22, the release build of coraine `bbfb0db0` with corDB `2e8a455`, one tenant, 1 000 000 entities of type
`V`, each with `speed` (i mod 1 000) and `temp` (i mod 50), created in batches of 1 000; `--dbValueIndexes speed`,
then `POST /admin/indexes {"attribute": "temp"}` and its `DELETE`. Times are the request's (curl
`time_total`), on an idle broker.

| step | corDB (`--dbDir`, 3 runs) | mongoc (MongoDB 8.2 local, 3 runs) |
|---|---|---|
| the first `q=speed==5`: builds the store's index | 0.512 / 0.530 / 0.494 s | - (built at the tenant's setup) |
| the same `q`, built | 0.4 - 0.6 ms | - |
| `POST` `temp`: corDB builds both declarations' entries, mongoc creates `temp`'s two indexes | 0.862 / 0.869 / 0.887 s | 2.057 / 1.138 / 1.144 s |
| `DELETE` `temp`: corDB drops the store's index, mongoc `temp`'s two | 0.111 / 0.107 / 0.111 s | 0.0011 / 0.0009 / 0.0008 s |
| the next `q=speed==5`: corDB builds `speed`'s entries again | 0.483 / 0.432 / 0.511 s | - |

- **corDB keeps one index a store for all the declarations** (the entities, their order, an entry per
  value and declaration): a change of the declarations drops it, and builds it again - at once for a `POST`,
  by the next query that can use it after a `DELETE`. Its counters (`accesses`, `updates`) start from 0.
  The build reads the store under its read lock: the store's writes wait.
- **About 0.5 µs an entity and declaration** (one: 0.5 s, two: 0.87 s for 1 000 000), in every tenant's store
  a declaration covers.
- **mongoc**: a change creates or drops that declaration's MongoDB indexes only (the first `POST` of the
  three, 2.1 s, on a collection just loaded).

### Declared indexes of the TimescaleDB history

A declared attribute of the history (`--troeValueIndexes`, `/admin/troeIndexes` -
[TimescaleDB (the history)](installation.md#timescaledb-the-history)) is three partial indexes of `troe_attrs`
(the third, since 2026-12-02, holds the rows whose value is an array: an `==` takes those entities as
candidates as well). A
temporal query with a `q` term on it selects its entities from the index ("candidates"):
`FROM troe_entities WHERE entity_id IN (SELECT entity_id FROM troe_attrs WHERE <the term> AND <the window>)`
inside the selector's `DISTINCT ON (entity_id)`. Without such a term, it selects as before: the latest row of
every entity, each checked by `q` (`EXISTS`).

**The queries.** 2026-10-22, PostgreSQL 16.14 with TimescaleDB 2.29.2 (the `timescale/timescaledb-ha:pg16`
image), a history of 100 000 entities, 2 900 010 rows of `troe_attrs`. The entity selector's SQL as the broker
sends it, its execution time (`EXPLAIN ANALYZE`), two runs each, ms. The index: `(v_number) WHERE attr_name =
'<speed>'`. Both forms give the same entities.

| entities that match `q` | today, no index | today's SQL, the index | candidates, no index | candidates, the index |
|---|---:|---:|---:|---:|
| none, page of 20 / `count=true` | 618 / 618 | | | 0.1 / 0.1 |
| 10, page of 20 | 626 | 42 | | 1.2 |
| 10, `count=true` | 617 | 42 | | 1.1 |
| 1 000 (1 %), page of 20 | 15 | | 240 | 17 |
| 1 000 (1 %), `count=true` | 618 | 618 | | 45 |
| half, `count=true` | 490 | | | 357 |

- **The index needs the candidates form.** With the index and today's SQL, 10 matches take 42 ms, and 1 000
  take as long as without the index.
- **The candidates form needs the index.** Without it, the 1 % page takes 240 ms instead of 15 ms: the broker
  uses the candidates form only for a term an index serves (`pg_indexes`, read by the broker).
- **A page that matches early gains nothing**: today's selector walks the entities in `entity_id` order and
  stops at the page's end, so the 1 % page finds its 20 at once.
- The times are the SQL's. A request also reads the history of every entity on its page.

**The requests.** 2026-10-22, the same history; the release build of coraine (main after #448, built by
`coraine-build --source ~/git --release`), corDB in memory for the current state, `--troe timescale`. A temporal
query `GET /ngsi-ld/v1/temporal/entities?type=V&timerel=after&timeAt=2000-01-01T00:00:00Z&timeproperty=modifiedAt`
with the `q` and the page below; wrk, 4 threads, 8 connections, 15 s a query after 3 requests to warm. The runs
in the order off, on, on, off (two ABBA sets: the 10-match queries in their own); on: `--troeValueIndexes` on
`speed`, its two indexes made at the broker's start; off: no index of `speed` in the database (dropped before
the run - the broker would find it). Requests/s of the two runs of each, the median time of one request.

| `q`, matches | off: requests/s | p50 | on: requests/s | p50 | on / off |
|---|---|---:|---|---:|---:|
| `speed==5000`, 10, page of 20 | 9.92 / 10.52 | 774 ms | 638.4 / 637.6 | 12.3 ms | x62 |
| `speed==5000`, 10, `count=true` | 5.13 / 4.93 | 1.52 s | 606.3 / 604.8 | 13.0 ms | x120 |
| `speed==99999`, none | 10.72 / 10.52 | 757 ms | 11 358 / 11 209 | 0.7 ms | x1 062 |
| `speed==3`, 1 000 (1 %), page of 20 | 251.8 / 253.2 | 31.3 ms | 252.4 / 249.7 | 31.3 ms | 1.00 |
| `speed==3`, 1 000 (1 %), `count=true` | 9.99 / 9.92 | 800 ms | 161.6 / 161.0 | 49.5 ms | x16.2 |
| `speed<500`, half, `count=true` | 12.92 / 12.92 | 609 ms | 13.45 / 12.92 | 589 ms | +2.1 % |

- **A page of 10 matches: x62, the SQL's x520.** With the index, the request reads the history of its 10
  entities (12 ms), the selector 1.2 ms of it.
- `count=true` without the index runs the selector twice (the page and the count): 1.5 s.
- The half-match count gains nothing at request level (the SQL's 490 -> 357 ms is within the request's
  other work and the runs' spread).

**The writes.** 2026-10-22, the release build of coraine (`feat/troe-db-indexes`), corDB on disk (`--dbDir`, a
new directory each run) for the current state, `--troe timescale` on the same PostgreSQL (a new database each
run). 10 000 entities of type `V` with `speed` and `temp`, created in batches of 1 000. wrk, 8 threads, 50
connections, 10 s a scenario: a `PATCH` of `speed`, a `PATCH` of `temp`, a batch create of 20 new entities. The
runs in the order off, on, on, off; on: the two indexes of a declaration of `speed`, created after the broker's
start. **History rows/s**: the rows of `troe_attrs` the scenario wrote, divided by the time until the writers
had written them all; the figure is the mean of the two runs of each.

| scenario | requests/s off / on | history rows/s off | on | on / off |
|---|---|---:|---:|---:|
| `PATCH` of `speed` | 97 174 / 95 497 | 95 396 | 93 910 | -1.6 % |
| `PATCH` of `temp` | 92 198 / 89 916 | 90 081 | 87 979 | -2.3 % |
| batch create of 20 | 5 324 / 5 086 | 181 029 | 173 291 | -4.3 % |

Each run, off / on / on / off, history rows/s: `PATCH` of `speed` 97 444 / 95 375 / 92 444 / 93 348; `PATCH` of
`temp` 91 451 / 88 699 / 87 258 / 88 710; batch create 184 049 / 179 536 / 167 046 / 178 009. The first run is
the fastest in all three scenarios, and the `PATCH` of `temp`, whose rows the indexes do not hold, loses more than
the `PATCH` of `speed`: a difference of this size is within what the runs vary.

### The q pre-filter and declared indexes of the MongoDB history

`--troe mongoc` hands a temporal query's `q` value terms to MongoDB as a pre-filter: the entities whose history
of the attribute holds a matching value, by the value fields `vn` (a number), `vs` (a string) and `va` / `v`
(an array, by an element), one `$or` branch each. `q` then checks the entities the pre-filter returned. A
declared attribute (`--troeValueIndexes`, [the option](options.md#--troevalueindexes-1)) adds three partial
indexes on those fields. MongoDB keeps a time-series collection in buckets of an entity's instances of one
attribute, and an index on a measurement field holds each bucket's lowest and highest value. So the index
skips a bucket only when the value lies outside the bucket's range.

2026-12-02, MongoDB 8.2.12 (container `mongo:8.2`, host network), the release build of coraine, `--database
corDB --troe mongoc`; 5 000 entities of type `V`, 40 instances of `speed` each (one bucket an entity), written
through `POST /ngsi-ld/v1/temporal/entities`. Each variant uses its own database, loaded with the same data
(seeded random). The request: `GET /ngsi-ld/v1/temporal/entities?type=V&q=<q>&timerel=after&timeAt=
2000-01-01T00:00:00Z&lastN=1&limit=100`, one kept-alive connection, 5 requests to warm and then 50 timed, the
median in ms. The runs in the order A B C C B A, each the mean of its two runs (they differ by less than 3 %).
A: main before the pre-filter (`4ca66e00`); B: with it (#654, `9510b605`); C: B and `--troeValueIndexes` on
`speed`.

**Each entity's values spread over the whole range**: 40 random integers 0..999. Every bucket's range covers
any value, so the index narrows nothing.

| `q` | A: no pre-filter | B: pre-filter | C: pre-filter + index | B / A | C / B |
|---|---:|---:|---:|---:|---:|
| `speed==517` (100 of 204 entities) | 442.4 | 212.4 | 228.9 | x0.48 | +7.8 % |
| `speed==500..504` (100) | 421.1 | 220.9 | 235.1 | x0.52 | +6.4 % |
| `speed>900` (100) | 364.7 | 205.8 | 218.2 | x0.56 | +6.0 % |

**Each entity's values steady**: `e % 1000 ± 3` for entity `e`, so a bucket's range is 7 wide. B and C only,
in the order B C C B.

| `q` | B: pre-filter | C: pre-filter + index | C / B |
|---|---:|---:|---:|
| `speed==517` (35 entities) | 61.9 | 59.2 | -4.4 % |
| `speed==500..504` (55) | 76.8 | 74.1 | -3.5 % |
| `speed>900` (100) | 128.3 | 129.2 | +0.7 % |

**The pre-filter alone** (`distinct("meta.e", <its $or>)` in mongosh, 50 times after 5, `speed==517`):

| values | B: no index | C: the index |
|---|---|---|
| spread | 47.0 ms, 5 000 buckets read | 48.5 ms, 5 000 buckets and 5 000 index keys |
| steady | 5.7 ms, 5 000 buckets | 1.9 ms, 35 buckets, 550 index keys |

- **The pre-filter halves the request** (x0.48-x0.56) for each `q`. Before it, the broker read the history of
  every entity of the type and checked `q` on it.
- **The index's gain is in the pre-filter, 5.7 -> 1.9 ms**, when each entity's values stay in a narrow
  range. The rest of the request (the history of the 100 entities on the page, 55-125 ms here) does not change.
- **When each bucket's range covers the value, the index costs** an index key per bucket: 6-8 % of the request.
- Its cost on the writes is not measured here.

### Aggregated values computed by MongoDB

`--troe mongoc` computes a multi-entity query's `format=aggregatedValues` in MongoDB when its answer is the
broker's ([MongoDB history](installation.md#mongodb-history---troe-mongoc)). There is one `$group` per entity,
attribute and bucket for the page, and one read of the page's entity events and last writes. Without it, every
instance of the page's entities in the window goes to the broker, which aggregates them, and each entity's
events and last write are read one entity at a time.

2026-12-02, MongoDB 8.2.12 (container `mongo:8.2`, host network), release builds of coraine, `--database corDB
--troe mongoc`. 5 000 entities of type `V`, 40 instances of `speed` each (random integers, one a minute), written
through `POST /ngsi-ld/v1/temporal/entities`, one database for every variant. The request is
`GET /ngsi-ld/v1/temporal/entities?type=V&timerel=between&timeAt=2020-07-01T00:00:00Z&endTimeAt=2020-07-01T01:00:00Z&format=aggregatedValues`
with the methods, period and `limit` below, on one kept-alive connection: 5 requests to warm, then 30 timed,
the median in ms. The runs went in the order A B C C B A, and each figure is the mean of its two runs:
- A: main before it (`68e0099f`);
- B: the `$group` alone, with each entity's events and last write still read one at a time;
- C: B with the page's events and last writes read at once (`b700a25c`).

The three variants gave byte-identical answers.

| query | A | B | C | C / A |
|---|---:|---:|---:|---:|
| `avg,max`, `PT10M` (6 buckets), `limit=100` | 103.6 | 84.4 | 49.1 | x0.47 |
| `avg,max`, `PT10M`, `limit=1000` | 703.1 | 515.4 | 141.7 | x0.20 |
| all 8 methods, one bucket, `limit=1000` | 704.3 | 501.3 | 128.1 | x0.18 |

- **The `$group` alone (B) saves 20-29 %.** What it saves is the 40 instances per entity that are no longer sent
  and aggregated by the broker.
- **Most of the rest was round trips.** Two reads per entity, 2 000 for a page of 1 000, took 374 ms of
  B's 515. Read for the page at once, they take a few ms.
- What remains is the `$group` itself and building the answer: about 0.13 ms an entity.

### A temporal query's page, 100 entities at a time (MongoDB history)

`--troe mongoc` reads the history of a temporal query's page 100 entities at a time. Per chunk, one read each
of their entity events, their last writes and their instances in the window. Before, each entity took three
round trips: its events, its last write and its instances.

2026-12-02, the history, machine and method of [Aggregated values computed by MongoDB](#aggregated-values-computed-by-mongodb):
5 000 entities × 40 instances, release builds, one kept-alive connection, 5 requests to warm and 30 timed,
the median in ms. The runs went E D D E, and each figure is the mean of its two runs. E is the base
(`2560aec3`); D reads 100 entities at a time (`5fba0188`). The two gave byte-identical answers. The request is
`GET /ngsi-ld/v1/temporal/entities?type=V&timerel=between&timeAt=2020-07-01T00:00:00Z&endTimeAt=2020-07-01T01:00:00Z`
with:

| query | E | D | D / E |
|---|---:|---:|---:|
| `limit=100` (4 000 instances, 555 KiB) | 103.6 | 48.3 | x0.47 |
| `limit=1000` (40 000 instances, 5.4 MiB) | 714.7 | 154.4 | x0.22 |
| `lastN=1`, `limit=1000` | 663.1 | 106.8 | x0.16 |

- **The round trips were most of a page:** 3 000 of them for 1 000 entities, about 0.18 ms each.
- **What remains grows with the instances,** not the entities: the 40 000 instances of the 1 000-entity page
  add 48 ms over `lastN=1`.
- A page cut short by `--maxResponseSize` has read at most the rest of its chunk of 100 for nothing.

### The MongoDB history's two indexes of the attributes

The `attrs` collection of `--troe mongoc` has two indexes. The plugin creates `e_a_t` on `meta.e`, `meta.a`,
`t`, and every read uses it: an entity's history, a page's (`meta.e $in`), the aggregations' `$match`, the
timepoint's. MongoDB adds `meta_1_t_1` on `meta`, `t` when it creates a time-series collection. No read of the
plugin uses it (an `explain` of each read's filter shape picks `e_a_t`). MongoDB uses it to **reopen a bucket**:
to go on filling a series' existing bucket when no bucket of that series is open, e.g. after the server
restarts. `e_a_t`, on `meta`'s fields and not on `meta`, does not serve that. The plugin drops `meta_1_t_1`
when it sets up a tenant's history, in a collection it makes and in one an earlier coraine made; MongoDB does
not create it again.

2026-12-02, MongoDB 8.2.12 (container `mongo:8.2`, host network), the history of the timing runs above: 5 000
entities × 40 instances of `speed`, 200 000 documents, written through the broker. A time-series index holds one
entry per bucket, not per document: one bucket per entity here (5 000).

| index | bytes | per bucket |
|---|---:|---:|
| `meta_1_t_1` | 196 608 | 39 |
| `e_a_t` | 266 240 | 53 |

**Writes.** The same 200 000 documents were inserted into new collections with the plugin's options
(granularity `minutes`), `e_a_t`, and `meta_1_t_1` kept or dropped. The inserts were unordered `insertMany`s of
512 documents (a writer's batch) from `mongosh` in the server's container. Each figure is the mean of three
runs in the order A B B A A B, in ms:

| order of the documents | with `meta_1_t_1` | without | without / with |
|---|---:|---:|---:|
| an entity's 40 at once (as the load wrote them) | 1 858 | 1 131 | x0.61 |
| by `t` (when written) | 2 774 | 2 004 | x0.72 |

**A restart.** A steady stream instead: `t` set to each instance's observedAt, so that every entity has one
instance a minute and the entities interleave. Minutes 0-19 were written, the server was restarted, then
minutes 20-39 were written, one run each:

| | with `meta_1_t_1` | without |
|---|---:|---:|
| minutes 0-19 written | 5 592 ms | 4 576 ms |
| minutes 20-39 written, after the restart | 6 574 ms | 4 614 ms |
| buckets reopened | 5 000 | 0 |
| buckets at the end | 5 000 | 10 000 |
| a read of 100 entities × 40 instances, median of 30 | 12 ms, 100 buckets | 12 ms, 200 buckets |

- **Without `meta_1_t_1`, MongoDB's inserts take 18-39 % less time.** A broker that writes the history with
  `--troeWriters` does not wait for them; they bound how much history a server takes.
- **Without it, a restart starts a new bucket for every series written after it**, one per (entity, attribute).
  The buckets of a series are what a read of it goes through: twice as many here, at the same read time. MongoDB
  also closes open buckets on its own, under memory pressure; that was not measured here.
- The plugin drops `meta_1_t_1`: the inserts' time against a new bucket per series after a server restart.

### The MongoDB history's reads by its time index

`--troe mongoc` bounds a window on the observedAt (NGSI-LD's default `timeproperty`) on `t`, the time field, which
holds the observedAt (layout 2, [options](options.md#plugin-mongoc-troe-loaded-by-troe-mongoc)): the `e_a_t` index then reads the buckets of
the window, not every bucket of the series. The timepoint and the lookup of an instance by its id (a UUID v7 whose
time is the instance's `t`) are bounded the same way. A temporal read no longer reads the entity's last write -
the max modifiedAt over its whole history - except with `sysAttrs` or `orderBy`, and `lastN` is read newest first
through the index ([below](#lastn-in-the-mongodb-history-newest-first-through-the-index)), or selected by MongoDB
(`$topN` per entity, attribute and datasetId).

2026-12-03, AMD Ryzen 9 8940HX, MongoDB 8.2.12 (container `mongo:8.2`, host network), release builds of `3c55871a`
(before) and `2eef964a` (after), CPU idle states `deep`. One history, 30 days in the plugin's format, written with
`mongosh` (4 176 000 instances, granularity `minutes`): type Fast, 10 entities updated every 10 s (259 200 instances
per series); Medium, 100 entities every 5 minutes (8 640); Slow, 1 000 entities every hour (720). The broker on
port 4040; each run a fresh broker that first read one whole Fast series, then each read warmed once and timed
with `wrk -t1 -c1 -d5s`. The runs went before, after, after, before; each figure is the mean of its two runs (they
differed by at most 10 %). Milliseconds a read (one read at a time; the speed-up as a multiple):

| read | before | after | before / after |
|---|---:|---:|---:|
| `Fast:3` speed, 1 hour (360 instances) | 3.97 | 1.47 | x2.70 |
| `Fast:3` speed, 1 day (8 640) | 20.8 | 17.6 | x1.18 |
| `Fast:3` speed, 1 hour, `timeproperty=modifiedAt` | 3.86 | 2.53 | x1.53 |
| `Fast:3` speed, `lastN=10` | 455 | 312 | x1.45 |
| `Medium:42` temperature, 30 days (8 640) | 17.6 | 17.4 | x1.01 |
| `type=Medium`, `q=temperature>29.5`, 7 days, `limit=20` | 250 | 238 | x1.05 |
| `Slow:500` battery, 30 days (720) | 2.25 | 2.00 | x1.12 |
| `type=Slow`, 1 day, `limit=20` | 33.9 | 16.6 | x2.04 |
| timepoint of `Slow:500` | 0.95 | 0.94 | x1.01 |
| timepoint of `type=Slow`, `limit=20` | 5 000 | 5 000 | x1.00 |

Modify Attribute instance on `Fast:3` speed, 30 instances per run (60 per build, each a different one, all 204):
median 5.13 ms before, 2.52 ms after (p90 6.64 / 3.03 ms).

The buckets MongoDB reads for one hour of `Fast:3` speed (`explain`, executionStats), by how the window filters:

| bucket span | instances | `o` and `t` (after) | `o` only (before) |
|---|---:|---:|---:|
| granularity `seconds` | 360 | 3 | 1 027 |
| granularity `minutes` (the plugin's) | 360 | 3 | 1 061 |
| granularity `hours` | 360 | 19 | 1 102 |
| `bucketMaxSpanSeconds` 604 800 | 360 | 20 | 1 144 |

- **A window on the observedAt reads its own buckets**: 3 instead of 1 061 for one hour, the read 2.7 times as
  fast. A window covering the whole series reads every bucket either way (`Medium:42`, 30 days).
- **`timeproperty=modifiedAt` is not bounded on `t`** in a history of layout 2 and reads every bucket; it is faster
  by the last write not read.
- **`lastN=10` here grouped every instance in MongoDB**: `$topN` over the whole window (259 200 instances): 306 ms -
  read newest first through the index since ([below](#lastn-in-the-mongodb-history-newest-first-through-the-index)).
- **The timepoint of a type was 3 s for 1 000 entities**: it built every entity of the history at T before it paged.
  Since 2026-12-04 it rebuilds only those of the types asked for, and stops once the page is full: 19 ms
  ([below](#a-timepoint-querys-page-the-mongodb-history)).
- **A broker's first big answers are slower** until its memory pools have grown: `Medium:42`, 30 days, at 26.0
  ms a read on a fresh broker (debug build), 21.2 after one 37 MB answer. Every run above read one first.
- Tried and dropped: the timepoint's latest instance per attribute in a MongoDB `$group` - 20 % slower than
  taking the instances to the broker.

**The bucket span.** The same 30 days written with `mongosh` (`insertMany` of 10 000, time order) into a
collection of each span, the mean of the two runs' writes:

| bucket span | instances/s | buckets | per bucket | data MiB | indexes MiB |
|---|---:|---:|---:|---:|---:|
| granularity `seconds` | 69 500 | 803 000 | 5 | 62 | 58-85 |
| granularity `minutes` (the plugin's) | 91 000 | 45 600 | 92 | 24.5 | 3.7 |
| granularity `hours` | 92 600 | 20 200 | 207 | 22.7 | 1.6 |
| `bucketMaxSpanSeconds` 604 800 | 93 700 | 22 000 | 190 | 22.2 | 1.6 |

A bucket closes at 1 000 measurements or MongoDB's size limit as well as at its span: the series updated every
10 s fills a `minutes` bucket (1 hour) with 360, an `hours` bucket (24 hours) with 1 000. Beyond `hours` a longer
span changes little.

### lastN in the MongoDB history, newest first through the index

`?lastN` reads each series (entity, attribute) newest first on `t` - a find sorted on `t` descending, limited to
offsetN + lastN + 1, which MongoDB answers with its bounded sort: it opens the newest buckets of the series and
stops. The instances sharing the last one's `t` (milliseconds) are read too, and on the observedAt axis, outside a
window on it, those without an observedAt after the others when these are not enough. Before every read of a
window: one find of an instance with a datasetId (MongoDB answers it from the buckets' bounds - 2 ms over a
1 257-bucket series), and for a query by type or without `?attrs` one `$group` of the series on the buckets' meta.
With a datasetId, q, a geo-query or an axis other than the one `t` holds, MongoDB selects them with `$topN` over the
whole window.

Buckets MongoDB opens for `Fast:3` speed, `lastN=10`, no window (`explain`): 32 newest first, 1 257 by `$topN`
(321 ms in MongoDB).

2026-12-04, the machine, MongoDB, dataset and method of the section above (release builds, a fresh broker per run
that first read one whole `Fast` series, each read warmed once and timed with `wrk -t1 -c1 -d5s`, runs main
branch branch main - they differed by at most 9 %). Main `2d5d68ee`, the branch `1d172eec`. Milliseconds a read (one read
at a time; the speed-up as a multiple):

| read | `$topN` | newest first | `$topN` / newest first |
|---|---:|---:|---:|
| `Fast:3` speed, `lastN=10` (259 200 instances) | 312 | 11.3 | x27.6 |
| `type=Fast` speed, `lastN=5`, `limit=10` | 5 000 | 263 | x19.0 |
| `Medium:42` temperature, `lastN=10` (8 640) | 10.8 | 1.52 | x7.11 |
| `Fast:3` speed, `lastN=10`, the last day | 14.3 | 10.5 | x1.37 |
| `type=Slow` battery, `lastN=1`, `limit=20` | 161 | 135 | x1.19 |
| `Slow:500` battery, `lastN=10` (720) | 1.46 | 1.33 | x1.10 |

- **`Fast:3`, `lastN=10`: 298 ms to 11 ms.** MongoDB's part is under 1 ms; the rest is the read of the entity and
  its answer.
- **The short series gains least** (720 instances, about 2 buckets): `$topN` opened few buckets there too.
- **Dropped: a first run** of the same comparison, with the series' `$group` for every read, a tie read on `t` as
  the broker computes it, and a read of the instances without an observedAt inside a window on it. Its data had
  90 instances of `Fast:3` whose `t` was not their observedAt (written by a build of layout 1 into this history of
  layout 2): the tie read found none of them, and the read without an observedAt opened all 1 257 buckets - 164 ms
  for `Fast:3`, `lastN=10`; `Slow:500` was x0.82 (the extra reads). Its type reads lacked `timerel` (400). The
  code now ties on the stored `t`, does not read those without an observedAt in a window on it, and takes the
  series of one entity read with `?attrs` from `?attrs`.

### A timepoint query's page, the MongoDB history

A timepoint query of a type (`/temporal/timepoint/entities?type=...`) rebuilds at T only the entities of the types
asked for, in the result's order, until the page has offset + limit matches and one more (the broker asks for
limit + 1: is there a next page?). Before, it rebuilt every entity of the history for every page, then matched and
paged. A count (`count=true`), a `georel=near` and a distance order still rebuild every candidate.

2026-12-04, AMD Ryzen 9 8940HX, MongoDB 9.0.8 (container, host network), release builds of `af959510` (before) and
`c9fbfe4a` (after), CPU idle states `deep`. The history of [The MongoDB history's reads by its time index](#the-mongodb-historys-reads-by-its-time-index),
generated again on 9.0: 30 days, 1 110 entities: Fast 10, Medium 100, Slow 1 000. T is the middle of the 30 days. Each run a fresh broker;
each query once to warm, then 10 timed with `curl`; the median. The runs went before, after, after, before; each
figure is the mean of its two runs (they differed by at most 4 %). Milliseconds:

| query | before | after | |
|---|---:|---:|---:|
| `type=Slow`, `limit=20` | 2 662 | 19.2 | **x139** |
| `type=Slow`, `limit=20`, `offset=20` | 2 621 | 34.6 | **x76** |
| `type=Slow`, `limit=20`, `offset=980` (the last page) | 2 619 | 762 | x3.4 |
| `type=Slow`, `limit=20`, `count=true` | 2 499 | 761 | x3.3 |
| `type=Medium`, `limit=20` | 2 481 | 87.0 | **x28.5** |
| `type=Fast`, `limit=20` | 2 502 | 1 391 | x1.8 |

- **A page costs what its entities cost**, about 0.76 ms an entity of Slow (720 instances in 30 days), 4 ms of
  Medium (8 640): page 2 rebuilds 41, the last page 1 000.
- **Another type costs nothing**: the last page and the count of `type=Slow` rebuild the 1 000 Slow entities only, a
  third of the time before - the 110 Fast and Medium entities were the rest of it.
- **A dense series is expensive to rebuild: 139 ms an entity of Fast** (259 200 instances, 129 600 of them before
  T). Rebuilding an entity at T reads every instance of the entity up to T and keeps the latest per attribute and
  datasetId in the broker.

### MongoDB 9.0 against 8.2

The same release build of coraine (`42cbf2c9`), two fresh MongoDB containers started alike
(`--wiredTigerCacheSizeGB 1`, `--ulimit nofile=64000:64000`) - `mongo:8.2` (8.2.12) and `mongo:9.0` (9.0.8) -
on the same machine, CPU idle states deep; 2026-12-04 13:44-14:58, ABBA order (8.2, 9.0, 9.0, 8.2). Each pass:
`perfRun.sh mongoc` (the broker not pinned, 3 runs of 5 s, the median), then the history's storage benchmark
(`troeBench`: one million instances written to MongoDB through mongo-c-driver, then read, modified and deleted).
The mean of the two passes of each; both 9.0 passes are above both 8.2 passes on every row but two.

The broker, requests/s:

| requests/s | 8.2 | 9.0 | |
|---|---:|---:|---:|
| `query_c50` | 16 587 | 20 888 | **+26 %** |
| `query_c200` | 16 281 | 20 694 | **+27 %** |
| `query_l1_c50` | 22 158 | 21 827 | -1.5 % (the passes overlap) |
| `query_l100_c50` | 8 183 | 10 107 | **+24 %** |
| `rare_l20_c50` | 18 736 | 21 976 | +17 % |
| `big_r01_l20_c50` (300 000 entities) | 16 251 | 20 436 | **+26 %** |
| `big_r01_l20_o200_c50` | 5 198 | 6 553 | **+26 %** |
| `retrieve_c50` | 62 035 | 67 026 | +8 % |
| `patch_c50` | 18 913 | 20 376 | +8 % |
| `batch20_c50` | 1 514 | 1 644 | +9 % |
| `create_c50` | 49 272 | 52 246 | +6 % |
| `batch20create_c50` | 5 434 | 7 136 | **+31 %** |
| `merge_c50` | 23 475 | 24 804 | +6 % |
| `delete_c50` | 29 614 | 31 367 | +6 % |
| `patch_subs_c50` | 15 460 | 16 149 | +4 % |
| `patch_10subs_c50` | 8 214 | 8 202 | 0 |

The p99 latencies move with the rates (`query_c50` 4.2 -> 3.5 ms, `batch20create_c50` 26.3 -> 18.2 ms). The
broker's RSS (110 MiB), mongod's (77 MiB) and the store on disk (24 MiB data, 14 MiB indexes, 300 000 entities)
are the same on both; the 300 000 entities are written in 73 s on both.

The history (`--troe mongoc` keeps a time-series collection, the `timeseries` rows), median ms or instances/s:

| | 8.2 | 9.0 | |
|---|---:|---:|---:|
| write, time-series collection | 14 017/s | 17 469/s | **+25 %** |
| write, plain collection | 109 040/s | 119 244/s | +9 % |
| R1 whole history of an entity | 1.12 ms | 0.91 ms | -19 % |
| R2 lastN=10 per attribute | 2.65 ms | 2.18 ms | -18 % |
| R3 type, 10-minute window | 40.5 ms | 37.4 ms | -8 % |
| R4 type, 10-minute window, q | 5.06 ms | 4.42 ms | -13 % |
| R5 last before T, per attribute | 2.94 ms | 2.49 ms | -16 % |
| U1 modify an instance | 5.72 ms | 4.66 ms | -19 % |
| U2 delete an instance | 5.27 ms | 4.29 ms | -19 % |
| U3 delete an attribute | 0.17 ms | 0.14 ms | -17 % |
| U4 delete an entity | 0.33 ms | 0.35 ms | +3 % |

coraine's functional suite passes on 9.0.8 (965 of 965, the current state and the history both on it). From
2026-12-04 the stack's MongoDB is 9.0: the docker-compose files, CI and the nightly.

### mongo-c-driver 2.5.7 against 2.2.2

The same release build of coraine (`4ac22e50`), the driver swapped under the mongoc plugin (`LD_LIBRARY_PATH`;
2.5.7 built from source with zstd and SASL, as the image builds it), MongoDB 8.2.12 in a container,
`perfRun.sh mongoc` with the broker on one physical core (`PERF_BROKER_CORES=1`), AMD Ryzen 9 8940HX;
2026-10-29 18:54-20:00, ABBA order (2.2.2, 2.5.7, 2.5.7, 2.2.2). Requests/s, the mean of the two runs of each:

| requests/s | 2.2.2 | 2.5.7 | |
|---|---:|---:|---:|
| `query_c50` | 6 548 | 6 462 | -1.3 % |
| `query_c200` | 6 622 | 6 529 | -1.4 % |
| `query_l1_c50` | 18 058 | 18 478 | +2.3 % |
| `query_l100_c50` | 1 406 | 1 398 | -0.5 % |
| `retrieve_c50` | 23 892 | 23 457 | -1.8 % |
| `patch_c50` | 12 360 | 11 833 | -4.3 % |
| `batch20_c50` | 1 806 | 1 759 | -2.6 % |
| `create_c50` | 23 032 | 22 670 | -1.6 % |
| `batch20create_c50` | 6 296 | 6 242 | -0.9 % |
| `merge_c50` | 15 526 | 15 256 | -1.7 % |
| `delete_c50` | 18 074 | 17 634 | -2.4 % |
| `batch20delete_c50` | 3 706 | 3 956 | +6.8 % |
| `patch_subs_c50` | 7 722 | 7 620 | -1.3 % |
| `patch_manysubs_c50` | 7 266 | 7 304 | +0.5 % |
| `patch_10subs_c50` | 3 454 | 3 540 | +2.5 % |
| `rare_l20_c50` | 6 780 | 6 698 | -1.2 % |
| `rare_l100_c50` | 1 736 | 1 716 | -1.2 % |
| `rare_l20_o500_c50` | 4 518 | 4 478 | -0.9 % |
| `big_r1_l20_c50` | 6 870 | 6 644 | -3.3 % |
| `big_r1_l20_o1000_c50` | 2 008 | 1 990 | -0.9 % |
| `big_r01_l20_c50` | 6 562 | 6 622 | +0.9 % |
| `big_r01_l20_o200_c50` | 6 418 | 6 349 | -1.1 % |
| `big_retrieve_c50` | 22 401 | 21 833 | -2.5 % |
| `big_patch_c50` | 11 798 | 11 474 | -2.7 % |
| `big_create_c50` | 20 956 | 20 148 | -3.9 % |

The larger store (300 000 entities) fills in 72 s with both; broker RSS 129 / 130 MB, data, storage and indexes
the same. Each run, 2.2.2 / 2.5.7 / 2.5.7 / 2.2.2: `patch_c50` 12 409 / 11 671 / 11 995 / 12 311;
`big_create_c50` 20 882 / 20 169 / 20 128 / 21 029; `batch20delete_c50` 3 707 / 3 882 / 4 031 / 3 704.

Instructions per request in the broker (`perf stat -e instructions:u,instructions:k`, 5 s of `wrk -t8 -c50`,
100 entities, broker on one core; the same ABBA order, one broker start each, 2026-10-29 20:20):

| per request | 2.2.2 | 2.5.7 | |
|---|---|---|---:|
| query, `limit=20`, user | 841 257 / 841 181 | 841 983 / 842 192 | +870 (+0.1 %) |
| retrieve, user | 90 166 / 89 360 | 91 372 / 91 039 | +1 440 (+1.6 %) |
| `PATCH` of `speed`, user | 175 261 / 175 629 | 180 497 / 179 756 | +4 680 (+2.7 %) |
| create, user | 139 964 / 139 608 | 141 463 / 141 008 | +1 450 (+1.0 %) |
| kernel, all four | 75 983-137 940 | 79 339-139 644 | within the starts' spread |

- **2.5.7 runs ~1 400 more user instructions per database operation**: a retrieve (one find) and a create (one
  insert) +1 440 / +1 450, a `PATCH` - more than one operation - +4 680. The kernel's share is unchanged.
- That is +2.7 % of a `PATCH`'s instructions and 1-2 % of a retrieve's and a create's; `patch_c50` -4.3 %,
  `big_create_c50` -3.9 % in requests/s, both 2.5.7 runs below both 2.2.2 runs.
- `batch20delete_c50` +6.8 %, both 2.5.7 runs above both 2.2.2 runs.
- 2.5.7 is what the fixes of 2.3-2.5 are in (JSON and BSON parsing, SCRAM and SASL, OCSP, name validation), and
  2.5 is the driver MongoDB names for server 9.0.

### The stack's patches to mongo-c-driver 2.5.7

The image, the CI and the `.deb` packages that bundle the driver build it with five patches
(corLibs' `tools/mongoc/patches/2.5.7`, each saying what it changes and keeps): `0001` a command's retry state
made at its first retry, `0002` retryReads / retryWrites read from the URI once per client, `0003` a reply's
error fields found in one pass, `0004` an implicit session without the transaction state it cannot use, `0005` a
cancel of the server monitor's awaitable hello wakes its poll at once. (`0006` only marks the changed files.)

`0005` is about stopping, not requests: the server monitor polls for the awaitable hello in 500 ms slices and saw a
cancel only between them, so `mongoc_client_pool_destroy()` - every broker stop on `mongoc` - waited 0-500 ms for
the next slice. With `0005` the cancel shuts the monitor's socket down and the poll returns at once. Broker stop
(SIGTERM to exit, `--database mongoc`, MongoDB 9.0 replica set on the same host, a random 1-2 s after the broker
was ready; 10 stops each, 2026-12-16): 23-447 ms, mean 250 ms, without `0005`; 7-8 ms with it.

The request counts below are for `0001` - `0004`; `0005` touches no request path.

Instructions per request in the broker, user space (`perf stat -e instructions:u`, 5 s of `wrk -t8 -c50`, 100
entities, broker on one core, MongoDB 8.2.12, the same release build of coraine; the mean of 2-4 broker starts,
each patch on top of the ones before it, 2026-10-29 20:20-21:05):

| per request, user | 2.5.7 | + `0001` | + `0002` | + `0003` | + `0004` | |
|---|---:|---:|---:|---:|---:|---:|
| query, `limit=20` | 841 911 | 841 444 | 838 942 | 836 403 | 835 662 | -6 249 (-0.7 %) |
| retrieve | 91 312 | 90 558 | 88 506 | 85 326 | 84 552 | -6 760 (-7.4 %) |
| `PATCH` of `speed` | 180 126 | 178 182 | 172 468 | 164 799 | 162 970 | -17 156 (-9.5 %) |
| create | 141 034 | 141 371 | 139 315 | 137 983 | 137 068 | -3 966 (-2.8 %) |

`0001` - `0004` together below 2.2.2's own count (the section above): a retrieve 84 552 against 89 763, a `PATCH`
162 970 against 175 445.

Requests/s, `perfRun.sh mongoc`, broker on one physical core, AMD Ryzen 9 8940HX; 2026-10-29 21:12-22:18, ABBA
(2.5.7, patched, patched, 2.5.7), the mean of the two runs of each, and how far apart the two 2.5.7 runs were:

| requests/s | 2.5.7 | patched | | 2.5.7 runs |
|---|---:|---:|---:|---:|
| `query_c50` | 6 538 | 6 462 | -1.1 % | 1.9 % apart |
| `query_c200` | 6 562 | 6 678 | +1.8 % | 3.3 % apart |
| `query_l1_c50` | 18 758 | 18 834 | +0.4 % | 0.5 % apart |
| `query_l100_c50` | 1 410 | 1 400 | -0.7 % | 2.1 % apart |
| `retrieve_c50` | 23 770 | 23 247 | -2.2 % | 1.1 % apart |
| `patch_c50` | 12 174 | 12 025 | -1.2 % | 2.4 % apart |
| `batch20_c50` | 1 796 | 1 791 | -0.3 % | 2.4 % apart |
| `create_c50` | 23 111 | 22 454 | -2.8 % | 5.6 % apart |
| `batch20create_c50` | 6 307 | 6 202 | -1.7 % | 2.3 % apart |
| `merge_c50` | 15 193 | 15 404 | +1.4 % | 3.9 % apart |
| `delete_c50` | 17 629 | 18 171 | +3.1 % | 4.0 % apart |
| `batch20delete_c50` | 4 115 | 3 686 | -10.4 % | 18.0 % apart |
| `patch_subs_c50` | 7 643 | 7 766 | +1.6 % | 0.1 % apart |
| `patch_manysubs_c50` | 7 078 | 7 294 | +3.1 % | 6.0 % apart |
| `patch_10subs_c50` | 3 542 | 3 574 | +0.9 % | 2.8 % apart |
| `rare_l20_c50` | 6 803 | 6 664 | -2.0 % | 4.5 % apart |
| `rare_l100_c50` | 1 736 | 1 707 | -1.6 % | 3.5 % apart |
| `rare_l20_o500_c50` | 4 164 | 4 166 | +0.0 % | 19.7 % apart |
| `big_r1_l20_c50` | 6 808 | 6 760 | -0.7 % | 1.1 % apart |
| `big_r1_l20_o1000_c50` | 1 954 | 2 002 | +2.4 % | 3.7 % apart |
| `big_r01_l20_c50` | 6 657 | 6 642 | -0.2 % | 0.6 % apart |
| `big_r01_l20_o200_c50` | 6 344 | 6 407 | +1.0 % | 1.6 % apart |
| `big_retrieve_c50` | 22 071 | 22 242 | +0.8 % | 2.3 % apart |
| `big_patch_c50` | 11 416 | 11 682 | +2.3 % | 0.1 % apart |
| `big_create_c50` | 20 498 | 20 676 | +0.9 % | 3.2 % apart |

- **No scenario is faster by more than its runs' spread.** The broker's instructions per request fall 7-10 % on a
  retrieve and a `PATCH`; a request's time is mostly MongoDB's and the kernel's, and requests/s do not show it.
- `retrieve_c50` -2.2 %: both patched runs (23 253 / 23 241) below both 2.5.7 runs (23 637 / 23 903).
- `batch20delete_c50` and `rare_l20_o500_c50`: the two 2.5.7 runs 18-20 % apart - no reading.
- The larger store (300 000 entities): filled in 72 s, broker RSS 130 MB, data, storage and indexes the same with
  both.
- The driver's own tests (`test-libmongoc`) of what the patches touch - retryable reads and writes, the retry
  backoff, sessions, transactions, client, cursor, collection, bulk, CRUD, command, cluster, RPC: 909 tests, the
  same result for each with and without the patches (672 pass, 184 skipped, 53 fail on both against a standalone
  MongoDB 8.2 - replica-set and TLS-log tests).

## The HTTP server

### libmicrohttpd 1.0.10 against 1.0.2

The same release build of coraine (`ef19b7e1`), libmicrohttpd swapped under it (`LD_LIBRARY_PATH`; both built by
[corLibs](https://github.com/SEAMWARE-cor/corLibs)' `tools/mhd/mhdBuild.sh`, the broker mapping `libmicrohttpd.so.12.62.2` / `.12.62.8`), corDB in RAM,
`perfRun.sh` with the broker on one physical core (`PERF_BROKER_CORES=1`), AMD Ryzen 9 8940HX; 2026-10-13
01:50-02:20, 1.0.2 first.

| requests/s | 1.0.2 | 1.0.10 | p99 µs 1.0.2 / 1.0.10 |
|---|---:|---:|---:|
| `query_c50` | 11 254 | 11 447 (+1.7 %) | 4614 / 4258 |
| `query_c200` | 11 234 | 11 470 (+2.1 %) | 19238 / 17675 |
| `query_l1_c50` | 74 173 | 76 885 (+3.7 %) | 735 / 704 |
| `query_l100_c50` | 2 514 | 2 528 (+0.6 %) | 19287 / 19082 |
| `retrieve_c50` | 83 912 | 88 548 (+5.5 %) | 644 / 603 |
| `patch_c50` | 108 766 | 110 459 (+1.6 %) | 523 / 482 |
| `batch20_c50` | 11 204 | 10 961 (-2.2 %) | 4435 / 4546 |
| `create_c50` | 65 923 | 65 854 (-0.1 %) | 832 / 836 |
| `batch20create_c50` | 8 089 | 7 796 (-3.6 %) | 6210 / 6899 |
| `merge_c50` | 81 833 | 77 961 (-4.7 %) | 610 / 710 |
| `delete_c50` | 124 293 | 125 860 (+1.3 %) | 433 / 445 |
| `batch20delete_c50` | 24 898 | 24 893 (-0.0 %) | 3523 / 3009 |
| `patch_subs_c50` | 22 020 | 21 942 (-0.4 %) | 2336 / 2384 |
| `patch_manysubs_c50` | 20 732 | 21 005 (+1.3 %) | 2526 / 2529 |
| `rare_l20_c50` | 8 103 | 8 000 (-1.3 %) | 6010 / 6052 |
| `rare_l100_c50` | 1 773 | 1 759 (-0.8 %) | 27210 / 27490 |
| `rare_l20_o500_c50` | 577 | 566 (-1.9 %) | 129394 / 89294 |
| `big_r1_l20_c50` | 8 150 | 8 091 (-0.7 %) | 5948 / 5968 |
| `big_r1_l20_o1000_c50` | 151 | 146 (-3.3 %) | 721278 / 757690 |
| `big_r01_l20_c50` | 2 438 | 2 423 (-0.6 %) | 19786 / 19903 |
| `big_r01_l20_o200_c50` | 52 | 51 (-1.9 %) | 1939536 / 1950114 |

The scenarios that moved by more than the run's spread, measured again (2026-10-13 02:45-03:20):

| | 1.0.2 | 1.0.10 |
|---|---|---|
| `merge_c50`, requests/s, three rounds, 1.0.2 first in each | 96 790 / 96 751 / 96 693 | 95 271 / 95 210 / 94 426 |
| `merge_c50`, requests/s, ABBA order (each version first and second) | 99 139 / 94 699 / 94 081 / 100 727 | 94 760 / 93 980 / 95 525 / 94 456 |
| `patch_c50`, the same ABBA runs | 109 449 / 106 147 / 107 303 / 110 470 | 108 205 / 106 461 / 107 670 / 107 714 |
| **user instructions per request** (`perf stat`, two broker starts each), merge | 63 815 / 63 708 | 64 054 / 64 161 |
| **user instructions per request**, PATCH | 44 988 / 44 891 | 45 284 / 45 460 |
| kernel instructions per request, both | 18 667-18 745 | 18 660-18 795 |

- **1.0.10 runs ~400 more instructions per request** - the same for a merge (+346) and a PATCH (+432), as the
  HTTP server's own work is: about 1 % of a PATCH's instructions, 0.5 % of a merge's, ~0.1 µs.
- **The requests/s differences are the broker start's, not the library's**: one start of the same build and
  library differs from the next by up to 6 % (`merge_c50` 94 081 ... 100 727 on 1.0.2) - a measurement that runs
  one version first in every round reads that as a difference (`merge_c50` -1.8 % in the first three rounds).
- **PATCH, retrieve, query, notifications**: within -1.4 ... +5.5 % in perfRun and the direct comparisons.
- 1.0.10 is what 1.0.4 / 1.0.5 (HTTP request smuggling, CWE-444) and 1.0.7-1.0.9 (security fixes) are in.

### The HTTP server's connection memory

libmicrohttpd keeps a memory pool per connection - the request's line and headers, its own header table, the
response's headers; a body passes through it in pieces - and **zeroes the whole pool at the end of every
request** (`MHD_pool_reset`), and the read buffer's unused tail on the switch from receiving to sending
(`MHD_pool_deallocate`). With its default 32 kB that `memset` was 4.3-4.7 % of every small request's cycles
(`perf record`, PATCH and retrieve at 50 connections, with and without `--auth`), nearly all of it on memory
never written. `--httpConnectionMemory` (kB, default 12) sets the pool - the zeroing stays.

The pool size alone, libmicrohttpd 1.0.10 built with each default (`MHD_POOL_SIZE_DEFAULT`), PATCH / retrieve at
50 connections, 10 s, broker on one core, the mean of three alternating rounds (2026-10-13 02:00):

| pool | PATCH | retrieve | headers up to | URL up to |
|---|---:|---:|---|---|
| 32 kB | 100 560 | 123 133 | more than 20 kB | more than 18 kB |
| 16 kB | 101 204 (+0.6 %) | 124 980 (+1.5 %) | 14 kB | 13 kB |
| **12 kB** | 102 891 (+2.3 %) | 127 133 (+3.2 %) | 11 kB | 9 kB |
| 8 kB | 103 583 (+3.0 %) | 127 192 (+3.3 %) | 7 kB | 6 kB |
| no zeroing at all (measurement only) | +2.6 ... +6.3 % | +4.9 ... +6.4 % | | |

The rounds spread by ±2 %: 12 kB and 8 kB are the same within it. A larger request than the limits is refused by
libmicrohttpd itself - 431 / 414 - and said in the broker's log ([Request size](installation.md#request-size)); a
1 000-entity response (477 kB) and 45 kB batch bodies pass at every size.

perfRun, `--httpConnectionMemory 32` and `12`, one run each, broker on one core, `corDB` in RAM (2026-12-24 23:28-23:57,
coraine `fde4a1ea`, `make pgo`, libmicrohttpd 1.0.10):

| requests/s | 32 kB | 12 kB |
|---|---:|---:|
| `query_c50` | 24 165 | 23 674 (-2.0 %) |
| `query_c200` | 23 979 | 23 434 (-2.3 %) |
| `query_l1_c50` | 96 525 | 99 970 (+3.6 %) |
| `query_l100_c50` | 5 731 | 5 593 (-2.4 %) |
| `retrieve_c50` | 111 349 | 112 697 (+1.2 %) |
| `patch_c50` | 102 812 | 104 052 (+1.2 %) |
| `batch20_c50` | 10 703 | 10 582 (-1.1 %) |
| `create_c50` | 62 607 | 63 117 (+0.8 %) |
| `batch20create_c50` | 6 730 | 6 659 (-1.1 %) |
| `merge_c50` | 88 223 | 91 177 (+3.3 %) |
| `delete_c50` | 124 420 | 126 459 (+1.6 %) |
| `batch20delete_c50` | 23 951 | 24 317 (+1.5 %) |
| `patch_subs_c50` | 35 143 | 36 957 (+5.2 %) |
| `patch_manysubs_c50` | 31 059 | 32 677 (+5.2 %) |
| `patch_10subs_c50` | 5 674 | 5 765 (+1.6 %) |

- **The two sizes are within ±5 % on every scenario**, 12 kB ahead on 10 of 15 - one run each, so no spread of its
  own; the 12 kB pool's gain is the pool-size table above.
  The 2026-10-13 comparison with libmicrohttpd 1.0.2, and its deep pages, are in
  [the history](history/performance.md#2026-12-24---six-sections-measured-again).

**Not done**: zeroing only what a request wrote. The pool's front is the read buffer and the write buffer, and
the write buffer's writers go past the offset they commit (`get_date_header()` writes `header[37] = 0`, and on
failure after a partial date; `MHD_uint16_to_str()` writes digits before it finds the buffer too small) - an exact
high-water mark would mean instrumenting libmicrohttpd's writers one by one. Offered upstream instead.

## What authorization costs

`--auth fdsc` ([Authorization](authorization.md)) against no `--auth`, every scenario of `perfRun.sh`, with
[`test/perf/authOverhead.sh`](https://github.com/SEAMWARE/coraine/blob/main/test/perf/authOverhead.sh).

### Security off and on, 1 to 20 policies - main, one sitting

Every configuration below in one sitting on one build, ten `perfRun.sh` runs in this order: none, `token`,
`p1`, `p10`, `p20`, none, `n2`, `n10`, `n20`, none. The three no-auth runs are the control for the 2.7 hours:
every percentage is against their median, and their spread is the third column.

| | |
|---|---|
| Build | coraine `fde4a1ea` (0.11.0+dev: `main` `c9d77d24` and the Purge Entities fix of coraine#827, which no scenario uses), profile-guided (`make pgo` + `make install_pgo`); libmicrohttpd 1.0.10 as corLibs builds it (`tools/mhd/mhdBuild.sh`, its patches applied: the header patch of [The token's size](#the-tokens-size) among them) |
| Machine, placement | AMD Ryzen 9 8940HX; the broker pinned to one physical core (`PERF_BROKER_CORES=1`), wrk and the notification receiver on the other fifteen; nothing else running |
| Store | corDB in RAM (`--troe none`); perfRun's fixture - 100 entities of type `Vehicle`, five attributes, ~550 bytes each - and its larger stores for the `rare_*` and `big_*` scenarios |
| Token | one RS256 access token as VCVerifier issues it - a `UserCredential`, 696 bytes (`test/funcTests/tools/ftJwt.py`) - on every request of every configuration but none |
| Runs | 2026-12-24 23:57 - 2026-12-25 02:37, 16 minutes per configuration; perfRun's 5 s x 3 per scenario, the median. Every answer of every run was a 2xx: `perfRun.sh` stops a run on the first that is not |

**The configurations.** "0 policies" is security off: with `--auth fdsc` and no policy, nothing is allowed
([How a decision is made](authorization.md#42-how-a-decision-is-made)) - there is no run "on, with 0 policies"
to make.

| | `--auth` | decided | the policies, in their order |
|---|---|---|---|
| none | - | - | - (no `Authorization` header either) |
| `token` | - | - | - : the token sent, never read - what receiving it costs |
| `p1` | `fdsc` | per request, as the Data Space Connector decides | `allowAll` |
| `p10`, `p20` | `fdsc` | per request | `other1` ... `other9` (`other19`), then `allowAll` |
| `n2` | `fdsc --fdscNgsild` | on each entity a request reads or writes, and each notification for its subscription's owner ([§ 6](authorization.md#6---fdscngsild---decided-on-the-entity)) | `endpoints`, `storeTypes` |
| `n10`, `n20` | `fdsc --fdscNgsild` | on each entity | `other1` ... `other8` (`other18`), then `endpoints`, `storeTypes` |

Every policy is an `odrl:use` permission (every method: the method mask skips none of them) for
`vc:any` (any holder of a token that verifies), on an `odrl:AssetCollection` - what it allows is its one
refinement:

- **`other<K>`** - `ngsi-ld:entityType` `odrl:eq` `"Other<K>"`, a type nothing in the store has. It never
  holds for a measured request: a set of N puts the allowing one last, so each request is checked against
  all N before one lets it in - the most N policies cost a request that is allowed. It is the per-type
  policy a data space deploys, one per entity type a consumer may use.
  ```json
  {"@context": {"odrl": "http://www.w3.org/ns/odrl/2/"}, "@type": "odrl:Policy", "odrl:uid": "urn:perf:policy:other1",
   "odrl:permission": {"odrl:assignee": {"@id": "vc:any"}, "odrl:action": {"@id": "odrl:use"},
     "odrl:target": {"@type": "odrl:AssetCollection",
       "odrl:refinement": [{"@type": "odrl:Constraint", "odrl:leftOperand": "ngsi-ld:entityType",
                            "odrl:operator": {"@id": "odrl:eq"}, "odrl:rightOperand": "Other1"}]}}}
  ```
- **`allowAll`** - `http:path` `odrl:regex` `"^/"`: every path, so every request.
  ```json
  "odrl:target": {"@type": "odrl:AssetCollection", "odrl:source": "urn:asset",
    "odrl:refinement": [{"@type": "odrl:Constraint", "odrl:leftOperand": "http:path",
                         "odrl:operator": {"@id": "odrl:regex"}, "odrl:rightOperand": "^/"}]}
  ```
- **`endpoints`** - `http:path` `odrl:regex` `"^/ngsi-ld/v1/(subscriptions|types)"`: the operations
  `--fdscNgsild` does not decide entity by entity - perfRun's subscriptions and its readiness probe
  (`GET /types`).
  ```json
  "odrl:refinement": [{"@type": "odrl:Constraint", "odrl:leftOperand": "http:path",
                       "odrl:operator": {"@id": "odrl:regex"}, "odrl:rightOperand": "^/ngsi-ld/v1/(subscriptions|types)"}]
  ```
- **`storeTypes`** - `ngsi-ld:entityType` `odrl:isAnyOf` `["Vehicle", "Common", "Rare", "R1", "R01"]`, the
  types of perfRun's stores: every entity, decided on its stored type (a create: the body's), expanded.
  ```json
  "odrl:refinement": [{"@type": "odrl:Constraint", "odrl:leftOperand": "ngsi-ld:entityType",
                       "odrl:operator": {"@id": "odrl:isAnyOf"}, "odrl:rightOperand": ["Vehicle", "Common", "Rare", "R1", "R01"]}]
  ```

There is no `n1`: without `endpoints` perfRun's subscriptions are refused, without `storeTypes` every entity.
`test/perf/authOverhead.sh` writes each set to `<outDir>/policies-<N>.json`.

**The scenarios** (`test/perf/perfRun.sh`; paths under `/ngsi-ld/v1`; `_c50` = 50 connections):

| scenario | each request |
|---|---|
| `query_c50`, `query_c200` | `GET /entities?type=Vehicle&limit=20` - a 20-entity page; 50 / 200 connections |
| `query_l1_c50`, `query_l100_c50` | the same, `limit=1` / `limit=100` |
| `retrieve_c50` | `GET /entities/urn:ngsi-ld:Vehicle:7` |
| `patch_c50` | `PATCH /entities/{id}/attrs`, one attribute |
| `batch20_c50` | `POST /entityOperations/update`, 20 entities |
| `create_c50` | `POST /entities` |
| `batch20create_c50` | `POST /entityOperations/create`, 20 entities |
| `merge_c50` | `PATCH /entities/{id}` |
| `delete_c50`, `batch20delete_c50` | `DELETE /entities/{id}` / `POST /entityOperations/delete` of 20, from a pool of 40 000 entities |
| `patch_subs_c50` | the PATCH, one subscription per entity: each PATCH notifies one subscriber |
| `patch_manysubs_c50` | the same past 110 more subscriptions that do not match (100 to other types, 10 to `Vehicle` whose `q` does not hold) |
| `patch_10subs_c50` | 9 more to `Vehicle`: ten notifications per PATCH (10.0-10.2 received in every run) |
| `rare_l20_c50`, `rare_l100_c50`, `rare_l20_o500_c50` | 100 000 entities, 1 % of type `Rare`: its first page of 20, of 100, and `offset=500` |
| `big_r1_*`, `big_r01_*` | 300 000 entities, 1 % `R1` and 0.1 % `R01`: a first page and a deep one (`offset=1000` / `offset=200`) |


**requests/s** - the median of the three no-auth runs, its spread, and each configuration against it:

| requests/s | none (median of 3) | the 3 none runs | `token` | `p1` | `p10` | `p20` | `n2` | `n10` | `n20` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `query_c50` | 23 447 | -0.8 .. +0.6 % | 23 374 (-0.3 %) | 23 347 (-0.4 %) | 22 867 (-2.5 %) | 22 852 (-2.5 %) | 20 444 (-12.8 %) | 19 947 (-14.9 %) | 19 126 (-18.4 %) |
| `query_c200` | 23 265 | -0.7 .. +0.9 % | 23 333 (+0.3 %) | 23 061 (-0.9 %) | 22 946 (-1.4 %) | 22 970 (-1.3 %) | 20 169 (-13.3 %) | 19 898 (-14.5 %) | 19 115 (-17.8 %) |
| `query_l1_c50` | 99 419 | -0.2 .. +0.1 % | 93 557 (-5.9 %) | 89 616 (-9.9 %) | 87 258 (-12.2 %) | 88 742 (-10.7 %) | 88 006 (-11.5 %) | 86 898 (-12.6 %) | 85 344 (-14.2 %) |
| `query_l100_c50` | 5 587 | -0.1 .. +0.2 % | 5 610 (+0.4 %) | 5 515 (-1.3 %) | 5 547 (-0.7 %) | 5 572 (-0.3 %) | 4 816 (-13.8 %) | 4 678 (-16.3 %) | 4 498 (-19.5 %) |
| `retrieve_c50` | 112 268 | -0.0 .. +1.0 % | 105 359 (-6.2 %) | 103 148 (-8.1 %) | 101 552 (-9.5 %) | 101 871 (-9.3 %) | 99 678 (-11.2 %) | 99 412 (-11.5 %) | 98 081 (-12.6 %) |
| `patch_c50` | 102 535 | -0.2 .. +2.6 % | 100 223 (-2.3 %) | 96 785 (-5.6 %) | 92 221 (-10.1 %) | 92 013 (-10.3 %) | 92 533 (-9.8 %) | 92 551 (-9.7 %) | 91 537 (-10.7 %) |
| `batch20_c50` | 10 573 | -2.6 .. +0.2 % | 10 603 (+0.3 %) | 10 531 (-0.4 %) | 10 103 (-4.4 %) | 10 179 (-3.7 %) | 9 583 (-9.4 %) | 9 414 (-11.0 %) | 9 297 (-12.1 %) |
| `create_c50` | 62 677 | -2.0 .. +0.5 % | 62 683 (+0.0 %) | 58 982 (-5.9 %) | 56 554 (-9.8 %) | 56 435 (-10.0 %) | 56 912 (-9.2 %) | 56 218 (-10.3 %) | 56 679 (-9.6 %) |
| `batch20create_c50` | 6 633 | -0.0 .. +0.1 % | 6 546 (-1.3 %) | 6 495 (-2.1 %) | 6 098 (-8.1 %) | 6 126 (-7.6 %) | 6 290 (-5.2 %) | 6 228 (-6.1 %) | 6 169 (-7.0 %) |
| `merge_c50` | 89 747 | -0.1 .. +2.1 % | 88 020 (-1.9 %) | 85 756 (-4.4 %) | 85 163 (-5.1 %) | 82 576 (-8.0 %) | 82 306 (-8.3 %) | 80 922 (-9.8 %) | 81 123 (-9.6 %) |
| `delete_c50` | 129 898 | -0.3 .. +2.2 % | 123 260 (-5.1 %) | 113 746 (-12.4 %) | 116 089 (-10.6 %) | 113 942 (-12.3 %) | 112 178 (-13.6 %) | 113 398 (-12.7 %) | 111 623 (-14.1 %) |
| `batch20delete_c50` | 24 358 | -2.4 .. +0.4 % | 24 013 (-1.4 %) | 24 108 (-1.0 %) | 24 118 (-1.0 %) | 23 119 (-5.1 %) | 20 978 (-13.9 %) | 20 690 (-15.1 %) | 20 219 (-17.0 %) |
| `patch_subs_c50` | 35 496 | -0.0 .. +2.3 % | 34 843 (-1.8 %) | 33 941 (-4.4 %) | 33 954 (-4.3 %) | 33 981 (-4.3 %) | 32 207 (-9.3 %) | 32 241 (-9.2 %) | 32 189 (-9.3 %) |
| `patch_manysubs_c50` | 32 215 | -0.1 .. +1.9 % | 31 902 (-1.0 %) | 30 699 (-4.7 %) | 30 565 (-5.1 %) | 30 702 (-4.7 %) | 29 321 (-9.0 %) | 28 696 (-10.9 %) | 28 914 (-10.2 %) |
| `patch_10subs_c50` | 5 702 | -0.3 .. +0.3 % | 5 725 (+0.4 %) | 5 676 (-0.5 %) | 5 646 (-1.0 %) | 5 647 (-1.0 %) | 5 623 (-1.4 %) | 5 593 (-1.9 %) | 5 635 (-1.2 %) |
| `rare_l20_c50` | 23 533 | -0.7 .. +0.2 % | 23 075 (-1.9 %) | 23 051 (-2.0 %) | 22 793 (-3.1 %) | 22 904 (-2.7 %) | 19 995 (-15.0 %) | 19 510 (-17.1 %) | 18 700 (-20.5 %) |
| `rare_l100_c50` | 5 477 | -0.7 .. +0.0 % | 5 426 (-0.9 %) | 5 424 (-1.0 %) | 5 421 (-1.0 %) | 5 392 (-1.6 %) | 4 658 (-15.0 %) | 4 452 (-18.7 %) | 4 297 (-21.5 %) |
| `rare_l20_o500_c50` | 18 623 | -0.9 .. +0.1 % | 18 478 (-0.8 %) | 18 245 (-2.0 %) | 18 091 (-2.9 %) | 18 163 (-2.5 %) | 16 907 (-9.2 %) | 16 942 (-9.0 %) | 16 553 (-11.1 %) |
| `big_r1_l20_c50` | 23 411 | -0.7 .. +0.4 % | 23 421 (+0.0 %) | 22 997 (-1.8 %) | 23 123 (-1.2 %) | 22 830 (-2.5 %) | 20 084 (-14.2 %) | 19 414 (-17.1 %) | 18 401 (-21.4 %) |
| `big_r1_l20_o1000_c50` | 13 298 | -0.9 .. +2.0 % | 13 111 (-1.4 %) | 13 131 (-1.3 %) | 13 097 (-1.5 %) | 12 977 (-2.4 %) | 12 496 (-6.0 %) | 12 425 (-6.6 %) | 12 112 (-8.9 %) |
| `big_r01_l20_c50` | 23 325 | -0.1 .. +1.6 % | 23 375 (+0.2 %) | 22 733 (-2.5 %) | 22 923 (-1.7 %) | 22 719 (-2.6 %) | 19 737 (-15.4 %) | 19 244 (-17.5 %) | 18 387 (-21.2 %) |
| `big_r01_l20_o200_c50` | 21 292 | -0.9 .. +1.0 % | 21 186 (-0.5 %) | 20 548 (-3.5 %) | 21 001 (-1.4 %) | 20 439 (-4.0 %) | 19 335 (-9.2 %) | 18 984 (-10.8 %) | 18 030 (-15.3 %) |

The broker's time per request on its one core (1 / requests/s), and what each configuration adds to it:

| µs per request, added to none's | none | `token` | `p1` | `p10` | `p20` | `n2` | `n10` | `n20` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `patch_c50` | 9.75 | +0.22 | +0.58 | +1.09 | +1.12 | +1.05 | +1.05 | +1.17 |
| `merge_c50` | 11.14 | +0.22 | +0.52 | +0.60 | +0.97 | +1.01 | +1.22 | +1.18 |
| `retrieve_c50` | 8.91 | +0.58 | +0.79 | +0.94 | +0.91 | +1.13 | +1.15 | +1.29 |
| `query_l1_c50` - 1 entity | 10.06 | +0.63 | +1.10 | +1.40 | +1.21 | +1.30 | +1.45 | +1.66 |
| `create_c50` | 15.95 | -0.00 | +1.00 | +1.73 | +1.76 | +1.62 | +1.83 | +1.69 |
| `query_c50` - 20 entities | 42.65 | +0.13 | +0.18 | +1.08 | +1.11 | +6.26 | +7.48 | +9.64 |
| `batch20_c50` - 20 entries | 94.58 | -0.27 | +0.38 | +4.40 | +3.66 | +9.77 | +11.64 | +12.98 |
| `query_l100_c50` - 100 entities | 178.99 | -0.73 | +2.34 | +1.29 | +0.48 | +28.65 | +34.78 | +43.33 |

- **Receiving the token**: +0.2-0.6 µs per request (`token`; `patch_c50` -2.3 %, `retrieve_c50` -6.2 %,
  `query_l1_c50` -5.9 %). On libmicrohttpd without the header patch it was ~1.0 µs (run 2 below: -10.2 %).
- **Per request (`pN`)**: +0.5-1.4 µs on a one-entity request at 1, 10 and 20 policies, the token's
  reception included - `patch_c50` -5.6 / -10.1 / -10.3 %, `retrieve_c50` -8.1 / -9.5 / -9.3 %, `merge_c50`
  -4.4 / -5.1 / -8.0 %, `query_l1_c50` -9.9 / -12.2 / -10.7 %; `create_c50` +1.0-1.8 µs (-5.9 / -9.8 / -10.0 %).
  From 10 policies to 20 adds nothing measurable: an `other<K>` is not evaluated for a request of another
  type. A request that carries more work - a 20-entity page, a batch, a deep page - pays the same per
  request: `query_c50` -0.4 to -2.5 %, `batch20_c50` -0.4 to -4.4 %.
- **On the entity (`nN`)**: +1.0-1.7 µs on a one-entity request (`patch_c50` -9.8 / -9.7 / -10.7 %,
  `retrieve_c50` -11.2 / -11.5 / -12.6 %, `merge_c50` -8.3 / -9.8 / -9.6 %), and **0.3-0.45 µs for each further
  entity**: a 20-entity page +6.3-9.6 µs (`query_c50` -12.8 to -18.4 %), 100 entities +29-43 µs
  (`query_l100_c50` -13.8 to -19.5 %), a 20-entry batch update +9.8-13.0 µs (`batch20_c50` -9.4 to -12.1 %) -
  each entry's stored types read before its write. `batch20delete_c50` -13.9 / -15.1 / -17.0 %. 2, 10 or 20
  policies: within 7.2 points of each other on every scenario.
- **Deletes**: `delete_c50` -12.4 / -10.6 / -12.3 % at `p1` / `p10` / `p20`, -13.6 / -12.7 / -14.1 % at `n2` /
  `n10` / `n20` - and -5.1 % with the token alone, more than any other scenario but the one-entity reads pays for
  receiving it. Not looked into.
- **Notifications**: per request, a notification is not decided - `patch_subs_c50` -4.4 / -4.3 / -4.3 %, the
  PATCH's own decision. On the entity each is decided for its subscription's owner: `patch_subs_c50` -9.2 to
  -9.3 %, `patch_manysubs_c50` -9.0 to -10.9 %, `patch_10subs_c50` (ten per PATCH) -1.2 to -1.9 %.
- **Latency**, `patch_c50` p50 / p99: none 447-459 / 649-674 µs, `token` 468 / 669 µs, `pN` 487-512 / 618-809
  µs, `nN` 507-515 / 603-756 µs.
- **The control**: the three no-auth runs are within -2.6 to +2.6 % of their median on every scenario.
- **Against the sections below** (the same harness, libmicrohttpd without the header patch, before the decision
  skips of [A decision skips what it already knows](#a-decision-skips-what-it-already-knows)): `patch_c50` at
  `p20` -14.0 % (run 2) -> -10.3 %, at `n20` -19.9 % ([the stored types alone](#the-stored-entitys-types-alone-dbdriverentitytypes)) -> -10.7 %.
- **Against 2026-12-06** (0.9.1, [history](history/performance.md#2026-12-24---six-sections-measured-again)):
  no-auth `query_c50` 13 783 -> 23 447 and `rare_l20_c50` 13 835 -> 23 533 (the speed work of 2026-12-11), `patch_c50`
  109 653 -> 102 535.

### Runs 1 and 2 - the token cache and the policy evaluation

| | |
|---|---|
| Builds | Release, libmicrohttpd 1.0.2, every library release (corRest `073a70c`, corNgsild `5839d84`, corDB `643933a`). Run 1: coraine `aab81efe` (main `6aa2eb79` + the harness). Run 2: `f4a59fdc` - the token cache and the policy evaluation below |
| Machine, placement | AMD Ryzen 9 8940HX (16 cores, 32 threads); the broker pinned to one physical core (`PERF_BROKER_CORES=1`), wrk and the notification receiver on the other fifteen; nothing else running |
| Store | corDB in RAM (`--troe none`), perfRun's fixture |
| Token | one RS256 access token as VCVerifier issues it (696 bytes; `test/funcTests/tools/ftJwt.py`), on every request |
| Policies | `pN`: N policies - N-1 `odrl:use` policies for an entity type no request has, and `allowAll` (an `http:path` regex) last: each request is checked against all N before one lets it in |
| `token` | no `--auth`, every request carrying the token anyway: what receiving it costs |
| Runs | run 1 2026-10-12 22:08-23:06, run 2 2026-10-12 23:20 - 2026-10-13 00:35; perfRun's 5 s x 3, the median |

| requests/s, run 1 (before) | none | p1 | p10 | p20 |
|---|---:|---:|---:|---:|
| `query_c50` | 11 649 | 11 398 (-2.2 %) | 11 236 (-3.5 %) | 11 136 (-4.4 %) |
| `query_c200` | 11 446 | 11 382 (-0.6 %) | 11 254 (-1.7 %) | 11 055 (-3.4 %) |
| `query_l1_c50` | 77 037 | 69 760 (-9.4 %) | 68 223 (-11.4 %) | 67 010 (-13.0 %) |
| `query_l100_c50` | 2 470 | 2 512 (+1.7 %) | 2 492 (+0.9 %) | 2 489 (+0.8 %) |
| `retrieve_c50` | 86 223 | 78 832 (-8.6 %) | 76 992 (-10.7 %) | 72 108 (-16.4 %) |
| `patch_c50` | 107 067 | 94 606 (-11.6 %) | 90 260 (-15.7 %) | 85 479 (-20.2 %) |
| `batch20_c50` | 11 205 | 10 913 (-2.6 %) | 10 444 (-6.8 %) | 10 385 (-7.3 %) |
| `create_c50` | 65 942 | 58 391 (-11.5 %) | 56 179 (-14.8 %) | 54 791 (-16.9 %) |
| `batch20create_c50` | 7 945 | 7 732 (-2.7 %) | 7 366 (-7.3 %) | 7 284 (-8.3 %) |
| `merge_c50` | 79 716 | 72 255 (-9.4 %) | 71 668 (-10.1 %) | 67 705 (-15.1 %) |
| `delete_c50` | 128 599 | 106 072 (-17.5 %) | 103 085 (-19.8 %) | 92 707 (-27.9 %) |
| `batch20delete_c50` | 24 914 | 23 809 (-4.4 %) | 23 398 (-6.1 %) | 22 904 (-8.1 %) |
| `patch_subs_c50` | 22 307 | 21 473 (-3.7 %) | 20 878 (-6.4 %) | 20 275 (-9.1 %) |
| `patch_manysubs_c50` | 20 932 | 20 176 (-3.6 %) | 19 740 (-5.7 %) | 18 743 (-10.5 %) |
| `rare_l20_c50` | 8 065 | 8 032 (-0.4 %) | 7 944 (-1.5 %) | 7 749 (-3.9 %) |
| `rare_l100_c50` | 1 788 | 1 789 (+0.1 %) | 1 782 (-0.3 %) | 1 716 (-4.0 %) |
| `rare_l20_o500_c50` | 584 | 586 (+0.3 %) | 529 (-9.4 %) | 457 (-21.7 %) |
| `big_r1_l20_c50` | 8 168 | 8 124 (-0.5 %) | 7 683 (-5.9 %) | 7 819 (-4.3 %) |
| `big_r1_l20_o1000_c50` | 152 | 150 (-1.3 %) | 144 (-5.3 %) | 121 (-20.4 %) |
| `big_r01_l20_c50` | 2 482 | 2 460 (-0.9 %) | 2 439 (-1.7 %) | 2 134 (-14.0 %) |
| `big_r01_l20_o200_c50` | 51 | 51 (+0.0 %) | 47 (-7.8 %) | 47 (-7.8 %) |

| requests/s, run 2 (after) | none | token | p1 | p10 | p20 |
|---|---:|---:|---:|---:|---:|
| `query_c50` | 11 532 | 11 213 (-2.8 %) | 11 330 (-1.8 %) | 11 307 (-2.0 %) | 11 275 (-2.2 %) |
| `query_c200` | 11 534 | 11 113 (-3.7 %) | 11 058 (-4.1 %) | 11 238 (-2.6 %) | 11 302 (-2.0 %) |
| `query_l1_c50` | 78 407 | 73 242 (-6.6 %) | 72 292 (-7.8 %) | 66 828 (-14.8 %) | 71 030 (-9.4 %) |
| `query_l100_c50` | 2 533 | 2 455 (-3.1 %) | 2 523 (-0.4 %) | 2 512 (-0.8 %) | 2 502 (-1.2 %) |
| `retrieve_c50` | 88 961 | 82 975 (-6.7 %) | 78 138 (-12.2 %) | 81 150 (-8.8 %) | 80 948 (-9.0 %) |
| `patch_c50` | 111 984 | 100 562 (-10.2 %) | 96 862 (-13.5 %) | 95 292 (-14.9 %) | 96 322 (-14.0 %) |
| `batch20_c50` | 11 131 | 11 146 (+0.1 %) | 11 027 (-0.9 %) | 10 970 (-1.4 %) | 10 958 (-1.6 %) |
| `create_c50` | 65 192 | 64 159 (-1.6 %) | 60 928 (-6.5 %) | 57 748 (-11.4 %) | 57 863 (-11.2 %) |
| `batch20create_c50` | 7 988 | 7 758 (-2.9 %) | 7 794 (-2.4 %) | 7 821 (-2.1 %) | 7 862 (-1.6 %) |
| `merge_c50` | 82 470 | 76 310 (-7.5 %) | 71 161 (-13.7 %) | 72 851 (-11.7 %) | 74 195 (-10.0 %) |
| `delete_c50` | 128 151 | 114 340 (-10.8 %) | 112 662 (-12.1 %) | 111 023 (-13.4 %) | 106 673 (-16.8 %) |
| `batch20delete_c50` | 24 337 | 23 961 (-1.5 %) | 23 892 (-1.8 %) | 24 372 (+0.1 %) | 23 534 (-3.3 %) |
| `patch_subs_c50` | 22 058 | 21 475 (-2.6 %) | 21 795 (-1.2 %) | 21 214 (-3.8 %) | 20 967 (-4.9 %) |
| `patch_manysubs_c50` | 20 979 | 19 962 (-4.8 %) | 19 128 (-8.8 %) | 19 776 (-5.7 %) | 19 591 (-6.6 %) |
| `patch_10subs_c50` | 3 014 | 2 851 (-5.4 %) | 2 819 (-6.5 %) | 2 966 (-1.6 %) | 2 978 (-1.2 %) |
| `rare_l20_c50` | 8 138 | 7 800 (-4.2 %) | 7 739 (-4.9 %) | 7 962 (-2.2 %) | 7 863 (-3.4 %) |
| `rare_l100_c50` | 1 783 | 1 753 (-1.7 %) | 1 732 (-2.9 %) | 1 782 (-0.1 %) | 1 765 (-1.0 %) |
| `rare_l20_o500_c50` | 577 | 568 (-1.6 %) | 550 (-4.7 %) | 580 (+0.5 %) | 561 (-2.8 %) |
| `big_r1_l20_c50` | 8 233 | 7 941 (-3.5 %) | 8 000 (-2.8 %) | 8 071 (-2.0 %) | 8 011 (-2.7 %) |
| `big_r1_l20_o1000_c50` | 151 | 141 (-6.6 %) | 153 (+1.3 %) | 154 (+2.0 %) | 153 (+1.3 %) |
| `big_r01_l20_c50` | 2 518 | 2 424 (-3.7 %) | 2 456 (-2.5 %) | 2 471 (-1.9 %) | 2 441 (-3.1 %) |
| `big_r01_l20_o200_c50` | 53 | 49 (-7.5 %) | 52 (-1.9 %) | 53 (+0.0 %) | 53 (+0.0 %) |


- **Receiving the token costs about as much as deciding with it.** Without any plugin, a request carrying the
  696-byte header is 0.8-1.0 µs slower: `patch_c50` -10.2 %, `retrieve_c50` -6.7 %, `query_l1_c50` -6.6 %. A
  connector in front of a broker (APISIX) receives the same header.
- **What the decision costs is now about 0.4 µs, whatever the number of policies.** Run 2 at 1, 10 and 20
  policies: `patch_c50` -13.5 / -14.9 / -14.0 %, `retrieve_c50` -12.2 / -8.8 / -9.0 % - within the spread of the
  run. Run 1 grew with the policies: `patch_c50` -11.6 / -15.7 / -20.2 %, `retrieve_c50` -8.6 / -10.7 / -16.4 %.
- **Notifications**: `patch_subs_c50` -4.9 % at 20 policies (run 1 -9.1 %), `patch_manysubs_c50` -6.6 %
  (-10.5 %). Without `--fdscNgsild` a notification is not checked; the PATCH that makes it is.
  `patch_10subs_c50` - each PATCH notifies ten subscribers, 10.1 notifications per PATCH received - -1.2 %.
- **Single connection**: the two builds' `fdsc.so` side by side on one broker setup (corDB, 100 entities,
  1 policy; wrk `-t1 -c1`, 10 s each, alternating, 2026-10-13 00:50): the whole layer costs ~1.3 µs on one
  connection, the token's reception ~1 µs of it.

**Where the time went** - `perf record` of the broker (20 policies, PATCH / retrieve / `limit=1` query, 10 s each
at 50 connections), the share of all the broker's cycles, a function with what it calls:

| | PATCH before | after | retrieve before | after | query `limit=1` before | after |
|---|---:|---:|---:|---:|---:|---:|
| `fdscAuthenticate` (the token cache lookup in it: 4.5 / 0.2 %) | 4.44 % | 0.33 % | 4.85 % | 0.43 % | 4.43 % | 0.42 % |
| the decision (`decide`) | 1.31 % | 0.80 % | 2.50 % | 1.75 % | 1.59 % | 1.68 % |
| requests/s while profiled | 79 307 | 86 959 | 85 884 | 96 664 | 79 310 | 83 056 |
| the same without `--auth` | 96 937 | | 111 687 | | 96 427 | |

- **The token cache's key** was an FNV-1a hash of the whole token, byte by byte: ~0.55 µs per request, three
  times the 20 policies. Its key is the token's last 32 bytes - its signature - and its length, 8 bytes at a
  time; `memcmp` of the whole token decides a hit, and only a token whose signature held is ever kept. 64
  locks instead of one: every request of every thread looks a token up.
- **A policy for one entity type** - a rule ANDed into it is `ngsi-ld:entityType odrl:eq "<type>"` - is not
  evaluated for a request of another type; the request's type is read once per decision; a body that is no
  object is not parsed for a `type` it cannot have.
- **The first policy that allows decides**, as OPA's early exit does (a parity fix -
  [How a decision is made](authorization.md#42-how-a-decision-is-made)).
- **What is left**: 4.3-4.7 % of every request - with or without `--auth` - is libmicrohttpd zeroing its 32 kB
  connection pool (`MHD_pool_reset`, `MHD_pool_deallocate`).

### With `--fdscNgsild`

`--fdscNgsild` decides on each entity a request reads or writes: every entity of a query page, every entry of
a batch, every notification, and the stored entity's types before a write. The same harness, configuration
`nN`.

| | |
|---|---|
| Builds | Release, libmicrohttpd 1.0.2. Before: main `a6e67e2f` + the harness. After: `c18b67a4` - the right operands and the type index below |
| Policies | `n20`: 18 `odrl:use` policies for an entity type no request has, an `http:path` policy for `^/ngsi-ld/v1/(subscriptions\|types)`, and last `ngsi-ld:entityType odrl:isAnyOf [Vehicle, Common, Rare, R1, R01]` - perfRun's types |
| Runs | before 2026-10-13 03:07-04:07 (none, `n20`, `p20`, none); after 04:17-05:02 (none, `n20`, none); the second `none` is the control for the position in the run |
| Machine, placement, store, token | as above |

| requests/s | before: none | `n20` | none again | after: none | `n20` | none again |
|---|---:|---:|---:|---:|---:|---:|
| `query_c50` | 11 489 | 6 234 (-45.7 %) | 11 507 (+0.2 %) | 11 527 | 9 831 (-14.7 %) | 11 418 (-0.9 %) |
| `query_c200` | 11 247 | 6 087 (-45.9 %) | 11 577 (+2.9 %) | 11 373 | 9 734 (-14.4 %) | 11 453 (+0.7 %) |
| `query_l1_c50` | 73 872 | 53 406 (-27.7 %) | 77 978 (+5.6 %) | 77 313 | 66 568 (-13.9 %) | 79 647 (+3.0 %) |
| `query_l100_c50` | 2 494 | 1 295 (-48.1 %) | 2 508 (+0.6 %) | 2 482 | 2 139 (-13.8 %) | 2 498 (+0.6 %) |
| `retrieve_c50` | 86 053 | 63 691 (-26.0 %) | 81 532 (-5.3 %) | 87 314 | 73 194 (-16.2 %) | 89 968 (+3.0 %) |
| `patch_c50` | 107 984 | 71 681 (-33.6 %) | 107 807 (-0.2 %) | 105 400 | 83 049 (-21.2 %) | 110 653 (+5.0 %) |
| `batch20_c50` | 11 062 | 4 075 (-63.2 %) | 11 292 (+2.1 %) | 11 029 | 8 397 (-23.9 %) | 10 942 (-0.8 %) |
| `create_c50` | 64 645 | 52 100 (-19.4 %) | 65 722 (+1.7 %) | 65 659 | 55 783 (-15.0 %) | 67 658 (+3.0 %) |
| `batch20create_c50` | 7 852 | 6 064 (-22.8 %) | 7 959 (+1.4 %) | 7 755 | 7 305 (-5.8 %) | 7 868 (+1.5 %) |
| `merge_c50` | 81 053 | 60 894 (-24.9 %) | 81 136 (+0.1 %) | 79 686 | 65 025 (-18.4 %) | 83 427 (+4.7 %) |
| `delete_c50` | 123 727 | 81 307 (-34.3 %) | 119 899 (-3.1 %) | 128 808 | 100 182 (-22.2 %) | 128 958 (+0.1 %) |
| `batch20delete_c50` | 25 059 | 10 857 (-56.7 %) | 24 116 (-3.8 %) | 24 694 | 15 683 (-36.5 %) | 24 612 (-0.3 %) |
| `patch_subs_c50` | 22 312 | 19 263 (-13.7 %) | 22 335 (+0.1 %) | 21 949 | 19 812 (-9.7 %) | 22 425 (+2.2 %) |
| `patch_manysubs_c50` | 20 913 | 18 019 (-13.8 %) | 21 081 (+0.8 %) | 20 610 | 18 665 (-9.4 %) | 21 391 (+3.8 %) |
| `patch_10subs_c50` | 3 007 | 2 748 (-8.6 %) | 3 006 (+0.0 %) | 2 899 | 2 831 (-2.3 %) | 3 007 (+3.7 %) |
| `rare_l20_c50` | 8 012 | 4 994 (-37.7 %) | 8 059 (+0.6 %) | 8 048 | 7 151 (-11.1 %) | 8 144 (+1.2 %) |
| `rare_l100_c50` | 1 688 | 1 062 (-37.1 %) | 1 781 (+5.5 %) | 1 741 | 1 569 (-9.9 %) | 1 781 (+2.3 %) |
| `rare_l20_o500_c50` | 570 | 457 (-19.8 %) | 573 (+0.5 %) | 480 | 479 (-0.2 %) | 581 (+21.0 %) |
| `big_r1_l20_c50` | 7 986 | 5 076 (-36.4 %) | 8 145 (+2.0 %) | 8 020 | 7 137 (-11.0 %) | 8 187 (+2.1 %) |
| `big_r1_l20_o1000_c50` | 121 | 120 (-0.8 %) | 151 (+24.8 %) | 121 | 121 (+0.0 %) | 153 (+26.4 %) |
| `big_r01_l20_c50` | 2 260 | 2 063 (-8.7 %) | 2 505 (+10.8 %) | 2 147 | 2 025 (-5.7 %) | 2 495 (+16.2 %) |
| `big_r01_l20_o200_c50` | 46 | 46 (+0.0 %) | 52 (+13.0 %) | 46 | 46 (+0.0 %) | 52 (+13.0 %) |

- **Per entity decided: ~3.7 µs before, ~0.6 µs after.** A 20-entity page (`query_c50`) -45.7 % -> -14.7 %, 100
  entities (`query_l100_c50`) -48.1 % -> -13.8 %, a 20-entry batch update (`batch20_c50`) -63.2 % -> -23.9 %.
- **The cause**: `perf record` of a 20-entity query showed the policies' own types expanded again for every
  entity (15 % of the broker's cycles), and every policy evaluated for every entity. Each rule's right operand
  is now expanded once per policy set, and a policy for other types is skipped on the entity's expanded types.
  Profiled, 20 policies: a 20-entity query 8 824 -> 23 552 requests/s, a batch update 5 107 -> 8 507.
- **Notifications**: `patch_subs_c50` -13.7 % -> -9.7 %, `patch_10subs_c50` (10.2 notifications per PATCH)
  -8.6 % -> -2.3 %.
- **The stored entity's types**: before a write the broker reads the stored entity's types - one per PATCH,
  merge or delete, one per batch entry. In these two runs it retrieved the whole entity for them (below:
  the types alone).
- **The control**: the second no-auth run of each is within -5.3 to +5.6 % of the first. The deep-offset queries
  (`*_o*`) and `big_r01_l20_c50` read 11-26 % higher in the second, the position effect of a long run: their
  `n20` column is not a cost.

### The entity cache (`--entityCache`)

Entities read by id kept in the broker's RAM, in front of MongoDB ([options](options.md#--entitycache)). A random one of
10 000 entities of five attributes, 50 connections, requests/s and p99:

| | no cache | p99 | `--entityCache 256`: every entity in it | p99 | |
|---|---:|---:|---:|---:|---:|
| **Built-in server, `--dbCoroutines`, 4 cores**: one attribute | 138 403 | 0.44 / 2.59 ms | **356 465** | 0.15 ms | x2.6 |
| the entity | 129 117 | 1.81 / 0.50 ms | **292 655** | 0.17 ms | x2.3 |
| one attribute, 10 % of the requests a `PATCH` | 105 263 | 3.3 / 3.5 ms | **171 853** | 3.9 / 17.3 ms | x1.6 |
| **the same, 1 core**: one attribute | 42 583 | 1.2 ms | **97 779** | 0.52 ms | x2.3 |
| the entity | 37 356 | 1.3 ms | **82 206** | 0.61 ms | x2.2 |
| one attribute, 10 % `PATCH` | 36 429 | 2.9 ms | **59 952** | 2.8 ms | x1.6 |
| **libmicrohttpd, 4 cores**: one attribute | 74 571 | 1.6 ms | **117 369** | 1.3 ms | x1.6 |
| the entity | 71 134 | 1.6 ms | **113 581** | 1.4 ms | x1.6 |
| one attribute, 10 % `PATCH` | 66 333 | 2.5 ms | **89 018** | 2.5 ms | x1.3 |

- **With libmicrohttpd a hit still crosses to a worker thread and back**: the gain is smaller.
- **Too small for the entities read**: 16 MiB, about half of them, 190 917 attribute reads/s on 4 cores (x1.4); 8 MiB, a quarter,
  153 203 (x1.1).
- **Memory**: the broker's resident set with the 10 000 entities in the cache is 58 MiB, 23 - 30 MiB without.
- **With `PATCH`es the broker sends MongoDB more of them** (17 000 a second against 10 500): MongoDB is the limit then, and the
  p99 is a `PATCH`'s.

| | |
|---|---|
| Build | Release, no PGO, `COR_HTTP_SERVER=both`; coraine `5e92f086` + the one-attribute read without a projection + the cache |
| Placement | The broker on CPUs 0 or 0-3, MongoDB 9.0.8 on 4-7 and their siblings, `wrk -t8 -c50` on 8-15 |
| Runs | 2026-12-27, 3 s each, without, with, with, without: the mean of the two; two p99s are the two runs' |

### One attribute read alone (`DbDriver.entityAttrRetrieve`)

`GET /entities/{id}/attrs/{attr}` and `.../value` take the entity's own members and that attribute from the store, not the
entity: `corDB` copies no other attribute, `mongoc` decodes no other attribute of the document. Requests/s, each value with
`observedAt`:

| | Attributes in the entity | the whole entity read | one attribute read | |
|---|---:|---:|---:|---:|
| `corDB`, libmicrohttpd, 1 core | 5 | 130 438 | **140 777** | +7.9 % |
| | 50 | 80 952 | **137 560** | +69.9 % |
| `mongoc --dbCoroutines`, 1 core | 5 | 42 968 | 44 189 | +2.8 % |
| | 50 | 27 015 | **39 706** | +47.0 % |
| `mongoc --dbCoroutines`, 4 cores | 5 | 132 501 | 136 826 | +3.3 % |
| | 50 | 92 053 | **122 621** | +33.2 % |

An expired attribute is deleted by a read that comes across it: a read of another attribute no longer does.

**`mongoc` uses no projection**: MongoDB (9.0.8) spends more CPU on a `find` by `_id` with one than on sending the whole document.
32 threads of the C driver, no broker, MongoDB on four cores:

| | 5 attributes: finds/s | mongod, µs a find | 50 attributes: finds/s | mongod, µs a find |
|---|---:|---:|---:|---:|
| the whole document | **167 726** | 47 | **150 009** | 53 |
| a projection to the attribute | 108 214 | 73 | 103 077 | 77 |
| a projection to it and the entity's five own members | 61 594 | 129 | 60 434 | 132 |

With that last projection, the broker on 4 cores read one attribute 57 230 times a second (5 attributes), against 136 826 without.
The stored entity's types (below) are taken from the whole document for the same reason.

| | |
|---|---|
| Builds | Release, no PGO. `corDB`: coraine `2504d43e` and the same + `DbDriver.entityAttrRetrieve`. `mongoc`: coraine `5e92f086` + this change, without and with the function; "with that last projection" is `5e92f086` |
| Runs | 2026-12-27; the mean of two broker starts of each build, A B B A. `corDB`: `wrk -t8 -c50`, the median of three 3 s runs, `unitCode` in every value. `mongoc`: 3 s, a random one of 1 000 entities |
| Placement | `corDB`: the broker on CPU 0, `wrk` on 1-15. `mongoc`: the broker on CPUs 0 or 0-3, MongoDB on 4-7, `wrk` on 8-15 |

### The stored entity's types alone (`DbDriver.entityTypes`)

The types of the stored entity, for the decision before a write, read alone: corDB clones the entity's
`type` node under the read lock, mongoc decodes only the document's `type` - no copy of the
attributes. (In the runs below mongoc's part was a projection.) The same harness and `n20`; two builds, run in the order none, `n20` (before) and `n20`, none
(after).

| | |
|---|---|
| Builds | Release, libmicrohttpd 1.0.10. Before: main `594222a3`, corDB `643933a`. After: the same + `DbDriver.entityTypes` (coraine `a7053a3f`, corDB `05c2ea5`) |
| Runs | 2026-10-13: before 11:41-12:10, after 12:10-12:40 |
| Machine, placement, store, token, policies | as above (`n20`) |

| requests/s | before: none | `n20` | after: `n20` | none | `n20`, after against before |
|---|---:|---:|---:|---:|---:|
| `query_c50` | 11 385 | 9 933 (-12.8 %) | 9 831 (-15.0 %) | 11 564 | -1.0 % |
| `query_c200` | 11 366 | 9 865 (-13.2 %) | 9 808 (-14.2 %) | 11 428 | -0.6 % |
| `query_l1_c50` | 78 812 | 66 298 (-15.9 %) | 66 657 (-14.6 %) | 78 075 | +0.5 % |
| `query_l100_c50` | 2 496 | 2 156 (-13.6 %) | 2 156 (-13.9 %) | 2 503 | +0.0 % |
| `retrieve_c50` | 88 480 | 73 290 (-17.2 %) | 75 587 (-13.5 %) | 87 403 | +3.1 % |
| `patch_c50` | 111 050 | 82 813 (-25.4 %) | 88 644 (-19.9 %) | 110 632 | +7.0 % |
| `batch20_c50` | 11 232 | 8 204 (-27.0 %) | 9 257 (-16.0 %) | 11 019 | +12.8 % |
| `create_c50` | 63 147 | 54 462 (-13.8 %) | 52 787 (-20.1 %) | 66 083 | -3.1 % |
| `batch20create_c50` | 7 824 | 6 092 (-22.1 %) | 6 077 (-21.7 %) | 7 761 | -0.2 % |
| `merge_c50` | 82 200 | 63 663 (-22.6 %) | 67 194 (-15.6 %) | 79 623 | +5.5 % |
| `delete_c50` | 127 502 | 97 650 (-23.4 %) | 100 200 (-24.5 %) | 132 702 | +2.6 % |
| `batch20delete_c50` | 24 990 | 16 323 (-34.7 %) | 19 446 (-22.4 %) | 25 052 | +19.1 % |
| `patch_subs_c50` | 22 166 | 20 376 (-8.1 %) | 20 173 (-8.5 %) | 22 054 | -1.0 % |
| `patch_manysubs_c50` | 21 277 | 19 473 (-8.5 %) | 19 113 (-6.9 %) | 20 519 | -1.8 % |
| `patch_10subs_c50` | 3 024 | 2 944 (-2.6 %) | 2 901 (-2.0 %) | 2 961 | -1.5 % |
| `rare_l20_c50` | 8 092 | 7 226 (-10.7 %) | 7 188 (-9.3 %) | 7 922 | -0.5 % |
| `rare_l100_c50` | 1 764 | 1 585 (-10.1 %) | 1 579 (-9.7 %) | 1 748 | -0.4 % |
| `rare_l20_o500_c50` | 554 | 557 (+0.5 %) | 555 (-1.1 %) | 561 | -0.4 % |
| `big_r1_l20_c50` | 8 099 | 7 181 (-11.3 %) | 7 215 (-10.5 %) | 8 065 | +0.5 % |
| `big_r1_l20_o1000_c50` | 148 | 147 (-0.7 %) | 144 (-0.7 %) | 145 | -2.0 % |
| `big_r01_l20_c50` | 2 416 | 2 325 (-3.8 %) | 2 368 (-1.1 %) | 2 395 | +1.8 % |
| `big_r01_l20_o200_c50` | 50 | 50 (+0.0 %) | 49 (-3.9 %) | 51 | -2.0 % |

- **Writes**: `patch_c50` -25.4 % -> -19.9 %, `merge_c50` -22.6 % -> -15.6 %, `batch20_c50` -27.0 % -> -16.0 %,
  `batch20delete_c50` -34.7 % -> -22.4 %. `delete_c50` -23.4 % -> -24.5 %: within the run-to-run spread.
- **Reads** decided on the stored entity: `retrieve_c50` -17.2 % -> -13.5 %.
- **Unchanged**, as nothing in them reads stored types: the queries, the creates, the notifications.
- **The control**: none after against none before is within -3.6 to +4.6 %.

**Where a PATCH's 3.1 µs go** (`patch_c50`, one core, 20 policies; before this change): no auth 9.0 µs; the
client's 696-byte token received, no plugin, +1.0 µs (`token`, above); the decision without `--fdscNgsild`
+0.4 µs (`p20` against `token`); `--fdscNgsild` +1.7 µs - the stored types (0.8 µs of it: 12.1 -> 11.3 µs with this change), the
entity's decision, the body's attribute names expanded for `ngsi-ld:attribute`. The token's share is the
client's: its size, sent with every request.

### A decision skips what it already knows

With `--fdscNgsild` a request is decided twice: once before it is run (authorize, the entity not yet known)
and then for each entity. Three policies are not evaluated where their answer is already known:

- **In authorize**, once one policy is pending on the entity, the other policies with an `ngsi-ld:entityType`
  rule are left to the entity's decision.
- **In the entity's decision**, a policy that did not hold in authorize, for the same action and the same
  policy set, is not evaluated again (the first 64 policies of a set).
- **A write of several attributes** is decided once for all of them when no policy of the set reads
  `ngsi-ld:attribute`.

A policy is skipped only where no conflict between policies is possible. The same harness and `n20`; main's
plugin (A) and this change's (C) run in the order none, A, C, C, A.

| | |
|---|---|
| Builds | Release, libmicrohttpd 1.0.10. A: main `caede0cd`. C: `d32a1490` - the plugin alone differs |
| Runs | 2026-10-13: none 15:32, A 15:47, C 16:02, C 16:17, A 16:32-16:47 |
| Machine, placement, store, token, policies | as above (`n20`) |

| requests/s | none | main: `n20` | `n20` | this change: `n20` | `n20` | this change against main |
|---|---:|---:|---:|---:|---:|---:|
| `query_c50` | 11 517 | 9 911 | 9 725 | 10 154 | 10 209 | +3.7 % |
| `query_c200` | 11 499 | 9 786 | 9 704 | 10 076 | 10 168 | +3.9 % |
| `query_l1_c50` | 78 887 | 66 732 | 66 357 | 68 574 | 68 393 | +2.9 % |
| `query_l100_c50` | 2 489 | 2 153 | 2 138 | 2 222 | 2 219 | +3.5 % |
| `retrieve_c50` | 89 821 | 76 187 | 76 290 | 78 490 | 78 139 | +2.7 % |
| `patch_c50` | 108 212 | 89 811 | 88 421 | 92 060 | 92 972 | +3.8 % |
| `batch20_c50` | 11 149 | 9 253 | 9 083 | 9 544 | 9 684 | +4.9 % |
| `create_c50` | 67 603 | 53 679 | 52 990 | 56 079 | 57 367 | +6.4 % |
| `batch20create_c50` | 7 891 | 6 075 | 6 063 | 7 053 | 7 099 | +16.6 % |
| `merge_c50` | 82 952 | 67 501 | 66 552 | 71 332 | 70 061 | +5.5 % |
| `delete_c50` | 130 050 | 101 862 | 101 117 | 105 227 | 97 895 | +0.1 % |
| `batch20delete_c50` | 25 453 | 19 406 | 19 598 | 20 434 | 20 027 | +3.7 % |
| `patch_subs_c50` | 22 030 | 20 467 | 20 511 | 20 629 | 20 768 | +1.0 % |
| `patch_manysubs_c50` | 20 704 | 19 499 | 19 481 | 19 164 | 19 640 | -0.5 % |
| `patch_10subs_c50` | 2 998 | 2 920 | 2 911 | 2 893 | 2 936 | -0.0 % |
| `rare_l20_c50` | 7 996 | 7 182 | 7 155 | 7 401 | 7 269 | +2.3 % |
| `rare_l100_c50` | 1 761 | 1 581 | 1 578 | 1 613 | 1 590 | +1.4 % |
| `rare_l20_o500_c50` | 559 | 555 | 324 | 545 | 547 | +24.2 % |
| `big_r1_l20_c50` | 8 091 | 7 173 | 7 266 | 7 335 | 7 370 | +1.8 % |
| `big_r1_l20_o1000_c50` | 146 | 144 | 147 | 147 | 145 | +0.3 % |
| `big_r01_l20_c50` | 2 439 | 2 325 | 2 340 | 2 368 | 2 371 | +1.6 % |
| `big_r01_l20_o200_c50` | 51 | 49 | 50 | 50 | 50 | +1.0 % |

- **Writes**: `patch_c50` +3.8 %, `merge_c50` +5.5 %, `create_c50` +6.4 %, `batch20_c50` +4.9 %,
  `batch20create_c50` +16.6 % (-23.1 % -> -10.3 % against none). In each, both C runs are above both A runs.
- **Reads**: the queries +2.9 to +3.9 %, `retrieve_c50` +2.7 %.
- **Notifications**: `patch_subs_c50` +1.0 %, `patch_manysubs_c50` -0.5 %, `patch_10subs_c50` -0.0 % - within
  the run-to-run spread.
- **Not a cost or a gain**: `rare_l20_o500_c50` +24.2 % comes from one A run (324 against 555 in the other);
  `delete_c50` +0.1 % has its C runs at 105 227 and 97 895.

### The token's size

Every request carries the client's access token, and the broker receives the whole header before anything
reads it. PATCH, 50 connections, the broker on one core, corDB, 100 entities, no `--auth`, 12 s per run, in
the order stock, patched, patched, stock (2026-10-13):

| requests/s | libmicrohttpd 1.0.10 | with `0001-header-value-fastpath.patch` |
|---|---:|---:|
| no `Authorization` header | 108 621 / 107 094 | 107 477 / 107 240 |
| a 696-byte token | 99 366 / 98 127 (-8.5 %, 0.86 µs) | 104 632 / 103 365 (-3.2 %, 0.31 µs) |

In the broker, per PATCH, a 703-byte token against none (`perf stat` on the broker's process, user space;
the kernel's share is the same with and without it), in the order none, token, token, none, 2026-10-13. HTTP:
wrk, `patchAttr.lua`, 8 s per run. cor://: corRequest, 50 connections, 6 s per run - corRequest's load mode
reaches about 15 000 requests/s with the broker's core 18 % busy, so for cor:// only the count per request is
a measure, not requests/s:

| per PATCH | no header: instructions / cycles | the token: instructions / cycles |
|---|---:|---:|
| HTTP, libmicrohttpd 1.0.10 | 51 434 / 21 620, 51 327 / 21 264 | 66 425 / 25 565, 66 548 / 26 077 (+15 100 / +4 380) |
| HTTP, with the patch | 51 084 / 21 874, 50 611 / 20 852 | 54 459 / 23 082, 54 430 / 22 778 (+3 600 / +1 570) |
| cor:// | 32 010 / 18 108, 32 147 / 18 235 | 33 010 / 18 286, 33 011 / 17 844 (+940 / -110) |

- **cor://**: the token is one length-prefixed string of the request's tree (corTree's binary codec); its
  per-connection tables hold names and the namespaces of IRIs, and a token is neither, so it travels whole with every
  request. Its decoding costs 940 instructions, its cycles are within the spread of the runs.

- **Where**: libmicrohttpd's header parser, `get_req_headers` - 2.0 % of the broker's cycles without the
  header, 9.2 % with it (`perf record`, 10 s). It reads a value one character at a time; corRest's copy of
  the header does not show.
- **The patch** (corLibs `tools/mhd/patches/1.0.10/`, applied by `mhdBuild.sh` in every build of the stack)
  skips a value's plain characters in a compare-only loop; line ends, folding, bare CR / LF and the client
  discipline levels take libmicrohttpd's path unchanged. libmicrohttpd's `make check`: 180 of 180.
- **The size is the client's**: VCVerifier's token for one `UserCredential` is 696 bytes; a credential with
  more claims makes it larger. With `--auth` the broker says so once, on a thread's first request or every
  1024th, when an `Authorization` header is over 512 bytes:

```
W: requests carry a 696-byte Authorization header - received with every request, its size is a cost of each (doc/performance.md, "The token's size")
```

## The decision in the broker, or in a gateway

The same access decision - the Data Space Connector's tokens and ODRL policies, 20 of them - made in four
places, and the throughput a client gets:

| configuration | where the decision is made |
|---|---|
| none | nowhere: the broker alone, no token |
| `--auth fdsc` | in the broker (`fdsc.so`) |
| APISIX | nowhere: APISIX 3.17.0 in front, no plugin - the cost of the hop alone |
| APISIX + OPA | the connector's chain today: `openid-connect` (the token), odrl-authorization 2.4.3's `opa` plugin, OPA 1.11.0 with the Rego [odrl-pap](https://github.com/SEAMWARE/odrl-pap) 1.7.1 makes of the policies |
| APISIX + ngsild-pep | in APISIX, by `fdsc.so`'s own code: the plugin `ngsild-pep` ([corApisixNgsild](https://github.com/SEAMWARE/corApisixNgsild)) - a Lua plugin calling, through LuaJIT's FFI, a library built from `fdsc.so`'s sources. On the 64 cases of `test/fdscDiff` at the coraine commit its CI pins (`7239cf37`) it decides as `--auth fdsc` does, case for case |

Behind every gateway the broker runs without `--auth`. The same token (RS256, a `UserCredential`) and the same
policies everywhere (`perfPolicies.py 20`: 19 that never match, then one that allows all).

**Placement** (`test/perf/gatewayCompare.sh`): the broker on physical core 0, APISIX - one nginx worker - on core
1, OPA - `GOMAXPROCS=1` - on core 2, and the load generator on cores 3-15, in **every** configuration
(`PERF_RESERVED_CORES=2`), so that the load is the same whether a gateway runs or not. APISIX's
`client_body_buffer_size` is `1m`: with the default (8 KiB) a larger body goes to a temporary file, and a
20-entity batch create (11.6 KB) takes 41 ms more. AMD Ryzen 9 8940HX, 16 cores / 32 threads; coraine
`41325a93` (0.11.0+dev, profile-guided, libmicrohttpd 1.0.10), corDB in RAM (`ramDB`), `--troe none`; 2026-12-17
01:22-03:00, the second run without security last; Chrome closed.

### Requests a second

`perfRun.sh`'s scenarios, the median of its repeats; the percentages against the mean of the two runs without
security (they differ by 4 % or less in 21 of the 22 scenarios; `delete_c50` by 5 %):

| scenario | none | `--auth fdsc` | APISIX | APISIX + OPA | APISIX + ngsild-pep | none again | fdsc | APISIX | ngsild-pep | OPA |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `query_c50` | 23 181 | 21 953 | 22 260 | 3 096 | 21 933 | 22 503 | -3.9 % | -2.5 % | -4.0 % | -86.4 % |
| `query_c200` | 23 303 | 22 186 | 22 224 | 2 890 | 21 943 | 22 486 | -3.1 % | -2.9 % | -4.2 % | -87.4 % |
| `query_l1_c50` | 91 003 | 77 322 | 39 542 | 3 118 | 34 172 | 87 947 | -13.6 % | -55.8 % | -61.8 % | -96.5 % |
| `query_l100_c50` | 5 574 | 5 389 | 5 430 | 3 001 | 5 479 | 5 457 | -2.3 % | -1.6 % | -0.7 % | -45.6 % |
| `retrieve_c50` | 109 416 | 92 714 | 38 644 | 3 131 | 35 250 | 111 095 | -15.9 % | -65.0 % | -68.0 % | -97.2 % |
| `patch_c50` | 114 471 | 102 106 | 39 819 | 2 087 | 33 383 | 115 029 | -11.0 % | -65.3 % | -70.9 % | -98.2 % |
| `batch20_c50` | 12 003 | 11 283 | 12 839 | 1 737 | 12 492 | 11 690 | -4.8 % | +8.4 % | +5.4 % | -85.3 % |
| `create_c50` | 69 078 | 59 210 | 38 891 | 2 845 | 31 016 | 67 409 | -13.2 % | -43.0 % | -54.6 % | -95.8 % |
| `batch20create_c50` | 9 604 | 8 528 | 9 534 | 1 219 | 9 471 | 9 600 | -11.2 % | -0.7 % | -1.4 % | -87.3 % |
| `merge_c50` | 100 832 | 85 693 | 39 587 | 2 961 | 34 651 | 100 656 | -14.9 % | -60.7 % | -65.6 % | -97.1 % |
| `delete_c50` | 120 776 | 106 938 | 36 966 | 3 132 | 33 020 | 114 858 | -9.2 % | -68.6 % | -72.0 % | -97.3 % |
| `batch20delete_c50` | 25 487 | 24 600 | 26 743 | 2 088 | 26 611 | 25 232 | -3.0 % | +5.5 % | +4.9 % | -91.8 % |
| `patch_subs_c50` | 35 094 | 33 576 | 35 653 | 2 163 | 33 424 | 35 426 | -4.8 % | +1.1 % | -5.2 % | -93.9 % |
| `patch_manysubs_c50` | 34 381 | 32 646 | 31 963 | 2 124 | 31 703 | 33 566 | -3.9 % | -5.9 % | -6.7 % | -93.7 % |
| `patch_10subs_c50` | 6 137 | 5 966 | 5 681 | 2 002 | 5 658 | 5 898 | -0.9 % | -5.6 % | -6.0 % | -66.7 % |
| `rare_l20_c50` | 22 573 | 21 721 | 22 267 | 3 048 | 21 681 | 22 275 | -3.1 % | -0.7 % | -3.3 % | -86.4 % |
| `rare_l100_c50` | 5 378 | 5 316 | 5 311 | 2 983 | 5 277 | 5 324 | -0.7 % | -0.7 % | -1.4 % | -44.3 % |
| `rare_l20_o500_c50` | 18 130 | 17 490 | 17 786 | 3 060 | 17 535 | 18 079 | -3.4 % | -1.8 % | -3.1 % | -83.1 % |
| `big_r1_l20_c50` | 22 490 | 21 539 | 22 121 | 3 112 | 22 074 | 22 544 | -4.3 % | -1.8 % | -2.0 % | -86.2 % |
| `big_r1_l20_o1000_c50` | 13 139 | 12 766 | 12 678 | 3 092 | 12 718 | 13 135 | -2.8 % | -3.5 % | -3.2 % | -76.5 % |
| `big_r01_l20_c50` | 22 670 | 21 364 | 22 115 | 3 123 | 21 718 | 22 519 | -5.4 % | -2.1 % | -3.9 % | -86.2 % |
| `big_r01_l20_o200_c50` | 20 670 | 19 444 | 20 229 | 3 088 | 20 152 | 20 614 | -5.8 % | -2.0 % | -2.4 % | -85.0 % |

### What a request costs each process

CPU time a request, in µs: 10 s of retrieve, then 10 s of PATCH, at 50 connections, each process's core read
from `/proc/stat` (busy ticks over requests; `<label>-cost.json`):

| configuration | retrieve: broker | APISIX | OPA | PATCH: broker | APISIX | OPA |
|---|---:|---:|---:|---:|---:|---:|
| none | 7.0 | - | - | 8.1 | - | - |
| `--auth fdsc` | 7.9 | - | - | 9.0 | - | - |
| APISIX | 6.8 | 23.9 | - | 7.1 | 24.8 | - |
| APISIX + OPA | 13.4 | 211.3 | 319.2 | 16.2 | 211.5 | 476.9 |
| APISIX + ngsild-pep | 4.4 | 29.3 | - | 6.0 | 29.5 | - |
| none again | 6.9 | - | - | 8.0 | - | - |

- **In the broker** the decision costs 1.0 µs on a retrieve and 0.9 µs on a PATCH: -9 % to -16 % of the
  requests a second on the one-entity scenarios, -1 % to -6 % on queries, -1 % on the notifications of
  `patch_10subs_c50`.
- **APISIX alone** takes 24-25 µs a request on its core: one nginx worker carries about 40 000 requests a
  second, so every scenario the broker serves faster than that (retrieve, PATCH, create, merge, delete, a page
  of one) is APISIX's number behind it, -43 % to -69 %. The scenarios slower than that (queries, batches,
  notifications) do not notice it.
- **ngsild-pep** adds 5 µs to APISIX's 24-25: the decision in the gateway costs more than in the broker - the
  request's way across the FFI line. Up to -20 % against APISIX alone where APISIX is the limit - the most on a
  create, whose body the plugin hands over; within the spread elsewhere.
- **APISIX + OPA** takes 211 µs in APISIX and 320-480 µs in OPA a request: about 3 100 requests a second at
  most, -44 % to -98 % where the broker is faster than that.
- The broker's own µs a request behind a gateway (4.4-16.2 µs) moves with the rate it is offered: at the
  lower rates a request finds it less warm.

### The connector's provider side, and coraine - memory, start, store

`test/perf/footprint/footprint.sh`: the Data Space Connector's provider side as its chart's examples deploy it
(data-space-connector 10.10.3: decentralized-iam 2.1.27), Scorpio as the NGSI-LD data service - which the
connector's provider guide places outside the connector, and in production on a broker of its own, one container each, the images its charts pin, the
settings their READMEs give - against one coraine with `--auth fdsc` (the same 20 policies) and the PAP's
`/policy` API (`--policyApiPort`), on its durable store (corDB `--dbDir`). Memory: each process's cgroup,
`memory.current` less `inactive_file` (what `docker stats` shows), 60 s after start, and 30 s after the same
10 000 entities (100 batch creates of 100, five attributes each) went in through the broker's own port.

| process | what it is | idle MiB | 10 000 entities MiB |
|---|---|---:|---:|
| Scorpio java-4.1.10 | the broker | 315 | 1 161 |
| PostGIS 16 | Scorpio's database | 96 | 216 |
| Trusted Issuers List 0.9.1 | which issuers may issue which credentials | 346 | 347 |
| Credentials Config Service 3.4.2 | which credentials each service takes | 365 | 366 |
| VCVerifier 6.23.1 | the token: a credential exchanged for a JWT | 30 | 30 |
| APISIX 3.17.0 (one worker) | the gateway | 32 | 31 |
| OPA 1.11.0 | the policy decision | 18 | 21 |
| odrl-pap 1.7.1 | the policies' API | 27 | 28 |
| PostgreSQL 16 | the TIL's, the CCS's and the PAP's database | 69 | 71 |
| **the connector's provider side** | 9 processes | **1 298** | **2 271** |
| **coraine** | the broker, `--auth fdsc`, `/policy` | **12** | **48** |

| | the connector's provider side | coraine |
|---|---:|---:|
| until the broker answers | 4.8 s (from `docker compose up`, images pulled) | 0.54 s |
| 10 000 entities in | 3.3 s | 0.2 s |
| the store on disk | 128 MiB (`pg_database_size`) | 12.8 MiB (`du` of `--dbDir`) |
| images, compressed (amd64) | Scorpio 281, APISIX 132, OPA 35, odrl-pap 44, VCVerifier 14, CCS 191, TIL 168, PostgreSQL 16-alpine 111, PostGIS 203 MiB | 71.5 MiB (`quay.io/seamware/coraine:0.9.0`) |

coraine does not do what the TIL, the CCS and VCVerifier do (rows 3-5), and the PostgreSQL of row 9 stays for
the TIL: the 12 and 48 MiB stand for the broker and its database, the gateway, OPA and the PAP, rows 1-2 and
6-8 (488 MiB idle, 1 457 MiB with the entities). Since data-space-connector 10.11.0 the CCS is disabled by
default and VCVerifier serves its API. APISIX's chart default is one nginx worker a core (`worker_processes: auto`); with one worker the
row is the smallest it can be.

*(2026-12-17 03:00-03:03, coraine `41325a93` (0.11.0+dev, profile-guided, libmicrohttpd 1.0.10); AMD Ryzen 9
8940HX; `test/perf/footprint/footprint.sh`. The images' sizes: 2026-12-05, coraine's of 0.9.0.)*

## An open question: `--connectionPoolSize`

On 2026-09-16, `corHttp` measured **slower than libmicrohttpd on one core**: 5 901 req/s
against 6 588 ([the 2026-09-16 numbers](history/performance.md)). The loop count is
not the cause — `--httpLoops` resolves to 1 on one core, which is correct, and
forcing 2 or 4 there makes it worse, as it should.

The suspect is `--connectionPoolSize` - 32 then, and 32 now for a store that may wait (0, the
default, is the number of cores only for one that never waits: [Configuration](installation.md#core-options)).
Swept on one core, built-in server, 2026-09-16:

| `--connectionPoolSize` | req/s | p99 |
|---:|---:|---:|
| 2 | 6 469 | **9.97 ms** |
| 4 | 6 459 | 20.2 ms |
| 8 | **6 905** | 36.2 ms |
| 16 | 5 082 | 50.8 ms |
| 32 (default) | 5 562 | 44.0 ms |
| 64 | 5 850 | 38.8 ms |

There is something real in the low end — 2 and 8 both beat the default, and 2
holds a tail four times shorter — but **this is not yet a number to act on**,
because 16 measured worse than both 8 and 32 and a genuine trend does not do
that. Either the run-to-run spread is larger than the effect, or something
non-monotonic is going on.

And the option cannot simply be re-defaulted, because it means three different
things at once:

| | libmicrohttpd | `corHttp` |
|---|---|---|
| `corRestBackendStart(poolSize)` | libmicrohttpd's **I/O thread count** | connection **slots**, `poolSize × 16` |
| `corRestWorkerPoolStart(poolSize)` | request **worker threads** | request **worker threads** |

So lowering it to 8 cuts libmicrohttpd's I/O threads fourfold — measured at 15%
of its throughput — while for `corHttp` it lowers workers *and* connection
capacity together, so the sweep above cannot say which of the two the gain came
from. One knob, three concepts, and a default that was sized on a 16-core
laptop.

Separating them is the work: a worker count that is its own option, sized per
CPU the way `--httpLoops` is, and a connection capacity that stays a capacity.
Tracked in [the roadmap, § 17](roadmap.md#17-two-performance-questions-the-2026-09-16-numbers-raised).

## Reproducing this

### On your own machine, from a published image

Don't take these numbers on trust. [`test/perf/reproduce.sh`](https://github.com/SEAMWARE/coraine/blob/main/test/perf/reproduce.sh)
produces them from nothing but a published image, Docker and `wrk`, and it is
written to be read before it is run: the load scripts are inside it.

```bash
curl -fsSLO https://raw.githubusercontent.com/SEAMWARE/coraine/main/test/perf/reproduce.sh
less reproduce.sh                                   # read it first
bash reproduce.sh quay.io/seamware/coraine:<version>
```

It pins the broker to 1 and then 4 **physical** cores (core 0 and the SMT
siblings left out, the topology read from `/sys`), runs `wrk` on other cores,
and reports the median of three runs per scenario: `POST /entities`, batch create
(20 per request), retrieve by id, and a 20-entity query. The store is corDB, in
memory and without persistence, and the report says so beside the figures.

A figure is printed only if it survives two checks: every response was a 2xx,
and, for the writes, the broker's own entity count afterwards matches what `wrk`
saw acknowledged. A batch answered 207 (some entities refused) passes the first
check and fails the second. The report names the image **by digest**, the CPU
and the kernel, so two people comparing results know they measured the same
thing. Linux only: the broker runs with `--network host`.

`CORES="1 2 4 8"`, `DURATION` and `REPEATS` change the sweep.

### From source

- **Throughput, writes, page sizes** — [`test/perf/perfRun.sh`](https://github.com/SEAMWARE/coraine/blob/main/test/perf/perfRun.sh)
  measures the fixed request shapes and prints one JSON object per run. Set
  `PERF_BROKER_CORES=n` to pin the broker to *n* physical cores and the load
  generator off them; `PERF_ENTITIES` sizes the store; `PERF_BROKER_ARGS` and
  `PERF_BROKER_CMD` say what to start, so a documented number names its flags.
- **The load from another machine** — the same script, `wrk` started there over ssh:

      PERF_BROKER_CORES=1 PERF_BROKER_FIRST_CPU=2 PERF_CPU_LOG=/tmp/cpu.log \
      PERF_LOAD_SSH=user@client PERF_LOAD_HOST=10.77.0.1 test/perf/perfRun.sh corDB

  `PERF_LOAD_SSH` needs a key (no password prompt) and `wrk` on that machine; `PERF_LOAD_HOST` is this machine's address
  as seen from there. `PERF_BROKER_FIRST_CPU` keeps the broker off the CPU that takes the network card's interrupts.
  `PERF_CPU_LOG` gets the cores the broker used in each scenario: well below one (~0.9), the client or the network was the
  limit, not the broker.
- **Core scaling** — [`test/perf/coreScale.sh`](https://github.com/SEAMWARE/coraine/blob/main/test/perf/coreScale.sh)
  reads the CPU topology rather than assuming it.
- **Forwarding** — [`test/perf/corChain.sh`](https://github.com/SEAMWARE/coraine/blob/main/test/perf/corChain.sh)
  `http|cor|cor-all`: three brokers, a GET on the first forwarded to the third.
- **Latency at a fixed rate** — corTools `corRequest --url http://host:port --path ... -c 16 --rate 20000`:
  each connection on a schedule, latency counted from when a request was due (as
  wrk2 does). Two builds compared at one rate, not each at the rate it reaches.
- **Size** — a stripped release build, plus the transitive `ldd` closure of the
  binary and the loaded plugins, minus everything a bare `ubuntu:26.04` already
  carries.
- **RAM** — `/proc/<pid>/smaps_rollup`, idle and with the store loaded.
- **Start-up** — `exec` to a served HTTP response.
- **What the database costs** — `/proc/<pid>/stat` utime+stime for both
  processes across a fixed run, and `docker update --cpuset-cpus` to narrow
  mongod's core budget.

The two build axes are `-DCOR_HTTP_SERVER=builtin|mhd` and `--database
corDB|mongoc`; the reference build is ICU-free
(`-DCOR_FEATURE_ICU_COLLATION=OFF`, and `COR_WITH_ICU=0` for `corNgsild`).
[Building from source, in detail](building-details.md) has the rest of the switches.
