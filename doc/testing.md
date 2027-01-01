# Testing

Everything here assumes a build — see [Building from source](building.md).

Functional tests run through `corTest` (installed by the `corLibs` umbrella into
`~/git/corLibs/bin/corTest`):

```sh
make test                    # whole suite (mongoc; corTest -db corDB for corDB, -db ramDB for corDB in RAM)
```

Tests live under `test/funcTests/`.

How it came about: [history](history/testing.md).

## How long the suite takes

The whole suite - 732 tests, a broker (or several) started and stopped for each -
takes **14.5 minutes** with `mongoc` (868 s, 2026-10-02, on the machine of
`doc/performance.md`). The fixed cost of a test:

| | |
|---|---:|
| stopping the broker | ~0.15 s with `mongoc` (its own close), ~0.01 s with `corDB` |
| waiting for its port at start-up | up to 0.02 s |
| dropping the database | ~0.008 s (`corMongoDrop`) |

- **Stopping.** On SIGTERM the broker wakes its periodic-work thread and joins it
  ([corNgsild](https://github.com/SEAMWARE-cor/corNgsild) #56); the helper watches the pid it started, 10 ms at a time,
  without forking (#208).
- **The port** is polled every 20 ms ([corTest](https://github.com/SEAMWARE-cor/corTest)#10).
- **The drop** is [corTools](https://github.com/SEAMWARE-cor/corTools)' `corMongoDrop`: one libmongoc connection and a
  command or two. `mongosh` is the fallback where `corMongoDrop` is not built (no
  libmongoc on that machine) - a JavaScript runtime, ~0.3 s a drop, and the suite
  drops 1 466 times.

Sending a cor:// request instead of an HTTP one saves nothing measurable - a
request is a process start either way (`COR_TRANSPORT=cor`, next).

## The functests over cor://

```sh
COR_TRANSPORT=cor ~/git/corLibs/bin/corTest -db mongoc
```

runs every test it can on the broker's binary API instead of HTTP: each broker
also listens on cor:// (its HTTP port + 1000), and `corCurl` sends the request
with `corRequest --curl` (corTools), which prints exactly what `corCurl` prints
for an HTTP request - so every expectation holds unchanged. What only HTTP can
carry stays on curl: a body that is not JSON, a text answer, HEAD, a POST without
a body (411), a method the broker does not have, a body over 1 MiB (413).
`COR_TRANSPORT_TRACE=<file>` logs which transport each request took. The whole
suite passes that way.


## corDB in the functests: persistent, as MongoDB

With `-db corDB` every broker has `--dbDir` (corDB's persistence): a directory per role under
`COR_DB_PERSIST_DIR` (default `/tmp/corTest-dbDir`). As with MongoDB, a (re)start keeps what is there
and `corDbDrop` empties it - the role's directory, or with `-tenant` that tenant's - so a test that
stops and starts its broker finds its data on either database, and every write of the suite goes
through corDB's log. A test that gives its broker a `--dbDir` of its own keeps it.


## Functional tests never read the log

A test waits on, and asserts on, what the **API** says — never on a trace line in
the broker's log. A trace is there only when the trace levels include it *and* the
code that writes it was built with its traces, so a test waiting on one times out
against a build without them (a perf build) while the broker works fine. So no test
sets `COR_TRACE_LEVELS`, and the suite passes with `-traceLevels ""`.

What a test waits on instead — the helpers are in `test/funcTests/corTestFunctions.sh`:

| Waiting for | Read from | Helper |
|---|---|---|
| a DDS endpoint to be discovered | the Channel's `endpointDiscovered` | `ddsServiceAwait`, `bridgeChannelAwait` |
| a counter — publishes, goals, cancels, requests | the Channel's counters ([§3.3b](bridge-channels-details.md#33b-what-crossed--discovery-and-counters)) | `bridgeChannelGet`, `bridgeChannelAtLeast`, `bridgeChannelsCount` |
| a sample the Bridge dropped | the Bridge's `samplesDropped` | `bridgeGet`, `bridgeAtLeast` |
| a goal to end | `GET /channels/{id}/goals/{goalId}`: 200 while in progress, 404 after | `bridgeGoalInProgress`, `bridgeGoalEndedAwait` |
| a member a bridge writes (`status`, `feedback`, `reply`, …) | the entity | `attrMemberAwait` |
| how a goal went, once its instance is gone | the attribute's temporal history (`--troe timescale --troeSync`) | `bridgeGoalHistory`, `bridgeGoalHistoryAwait` |

| how the broker did something - which plan a query took, which path a request went down | a probe: `GET /admin/probes` | - |

A **probe** is what the code decided, kept for the tests to read: a name and the last value the code set it to,
`PROBE_SET("timescale.entitySelector", "candidates")` (`src/lib/probe/probe.h`). Setting one is a single atomic
store, so a probe stays in a release build, where the traces are not. `GET /admin/probes` answers every probe set
since the start or the last `DELETE /admin/probes`, `GET /admin/probes/{name}` one of them (404 when it is not set);
a test unsets them before the request it is about (`troe_timescale_db_indexes.test`, `admin_probes.test`). A test
that reads a probe has `# REQUIRE_FEATURE: PROBES`. What a test would grep the log for is a probe.

| Probe | Set by | Value |
|---|---|---|
| `timescale.entitySelector` | a temporal query with `q`, `--troe timescale` | `candidates`: its entities taken from the rows of the indexes that serve a term of the `q` (`--troeValueIndexes`, `/admin/troeIndexes`); `every entity`: no index serves one |

A **warning** (`COR_W`) is different: no trace level and no build switches it off, and
a test may still check one was given.

To prove a test does not lean on a trace, run it with `-traceLevels ""` against a
`dds.so` built with `COR_T` compiled out (`nm -D /opt/seamware/plugins/bridge/dds.so |
grep corLogTraceLevels` then prints nothing).

## The broker on fewer CPUs

`COR_BROKER_CPUS=<list>` before `coraineStart` (or for a whole run) starts the broker under `taskset -c <list>`:
it sees those CPUs as all it has (its CPU count, its defaults by it). `COR_BROKER_CPUS=0` is a broker on one CPU -
`notify_sender_on_the_loop*.test` start theirs so, the notification sender on the HTTP loop being the default
there. For a whole run: `COR_BROKER_CPUS=0 CORAINE_HTTPSERVER=builtin ~/git/corLibs/bin/corTest --tags notification`
runs every notification test that way. (`-httpServer` picks the tests; `CORAINE_HTTPSERVER` picks the server a
broker built with both runs.)

## Tests that need something this machine may not have

A few tests cannot run everywhere, and none of them is a choice anyone should
have to remember on a command line — `corTest` DETECTS what is present and those
tests either apply or do not. They leave the run list rather than being reported
as skipped: nobody decided to pass on them.

| Needs | Detected as | Where it is not |
|---|---|---|
| a mongo **replica set** (the HA cache sync rides a change stream) | `-ha yes` | a standalone mongod |
| the **DDS bridge** and a **real ROS 2 publisher** | `-dds yes` | every CI job but the nightly's `functests dds` |

### The DDS tests

The `bridge_dds_*` tests marked `REQUIRE_DDS` have a real DDS system on the other side
of the bridge - ROS 2 nodes, and in one of them `ftClient`. They need two things:

```sh
make -C ~/git/corDdsBridge COR_BRIDGE_DDS=ON install   # needs the eProsima stack
docker pull eprosima/vulcanexus:jazzy-desktop          # 6.5 GiB, never pulled by a test
```

The nightly runs them (`functests dds`), and `.github/scripts/dds-functests.sh <dir>` does the same on a workstation:
`<dir>` holds fresh checkouts of coraine and corLibs, and the broker is built and run in a container of the CI image, on
docker's network. It leaves out `bridge_dds_service_ftclient_server`, which needs eProsima/DDS-Pipe#204 and
eProsima/DDS-Enabler#38, in no release yet.

On the host itself, a VPN's firewall can refuse DDS's multicast: then the broker and the nodes do not find each other, and
the broker's log says `a UDP send refused by this machine's firewall (EPERM)`. In a container it does not apply.

The ROS 2 demo talker in that image publishes `std_msgs/String` on `/chatter`,
which is DDS topic `rt/chatter`, and the demo listener is how a sample the
broker PUBLISHES is observed. Everything else about the bridge is tested through
the loopback, which cannot reach this: a DDS participant's topics are compiled
into it, so nobody subscribes to a topic the broker invents and two instances of
our own plugin cannot bootstrap each other. A publisher that is not ours is the
only way, and it reaches what the loopback cannot: the Enabler hands over an
envelope rather than the sample.

⚠ The containers are started with `--ipc=host` and **not** `--net=host`. Fast DDS
reaches a participant on the same machine over shared memory, so without the
first the broker discovers nothing at all and nothing is logged anywhere; with
both, discovery gets confused and the topics never surface either.

In GitHub Actions `COR_DDS_ROS2_IMAGE` names the image's mirror (below); on a
workstation it defaults to `eprosima/vulcanexus:jazzy-desktop`.

## Docker Hub mirrors

The workflows pull nothing from Docker Hub. Its anonymous pull limit is per IP,
GitHub's runners share their IPs, and a run of ~45 jobs was refused
(`toomanyrequests`) in most of them. Each Docker Hub image is pulled from a copy
in `quay.io/seamware/coraine-ci`, tagged `mirror-<name>-<tag>`: every
architecture, same digests.

| Docker Hub | Mirror (`quay.io/seamware/coraine-ci:`) | Used by |
|---|---|---|
| `timescale/timescaledb-ha:pg16` | `mirror-timescaledb-ha-pg16` | service container / `docker run`: ci, nightly, pre-release |
| `wistefan/context-server:0.2.0` | `mirror-context-server-0.2.0` | service container: ci, nightly, pre-release; the arm64 context server |
| `mongo:9.0` | `mirror-mongo-9.0` | nightly (ETSI, performance, arm64), pre-release (upgrade, soak) |
| `ubuntu:26.04` | `mirror-ubuntu-26.04` | packages; `docker/Dockerfile` in deploy, release, the nightly's DDS image (`BASE_IMAGE`) |
| `ubuntu:24.04` | `mirror-ubuntu-24.04` | packages |
| `debian:trixie` | `mirror-debian-trixie` | packages |
| `eclipse-temurin:11-jre` | `mirror-eclipse-temurin-11-jre` | the nightly's arm64 context server |
| `eprosima/vulcanexus:jazzy-desktop` | `mirror-vulcanexus-jazzy-desktop` | `COR_DDS_ROS2_IMAGE` in ci and the nightly |

`.github/workflows/mirror-images.yml` makes the copies: weekly (a new patch
release behind the same tag) and on dispatch, copying an image only when its
upstream digest differs from the mirror's. Its source is Docker Hub, or
`mirror.gcr.io` (Google's cache of Docker Hub, same digests) when Docker Hub
refuses. The copies are tags of `coraine-ci` because that repository is public
and the quay robot can push to it, while it cannot create a repository.

`docker/Dockerfile` keeps `ubuntu:26.04` as the default of its `BASE_IMAGE` arg,
so a build outside CI needs nothing from quay. The compose files and the test
helpers keep upstream names too.

To add an image: a line in `IMAGES` in `mirror-images.yml`, then
`gh workflow run mirror-images.yml`, then use
`quay.io/seamware/coraine-ci:mirror-<name>-<tag>` in the workflow.


## Coverage

```sh
make coverage                # mongoc  → coverage-mongoc/index.html
make coverage DB=corDB       # corDB   → coverage-corDB/index.html
make coverage-etsi           # ETSI TP suite → coverage-etsi/index.html
```

**The figures live in [`coverage.md`](coverage.md) and only there.** One number,
one place.

Branch coverage is the honest one of the three, and the one to move: a line is
covered if it ran once, so `if (a && b)` that only ever runs with both true is a
covered line and two uncovered branches — and the second case is where untested
behaviour hides.

[`coverage.md`](coverage.md) has the current figures, what the uncovered lines
actually are, the method behind that classification, and why the two DB runs are
separate measurements rather than two views of one.

The ETSI target instruments the broker **and** the NGSI-LD libs (whole-archived,
so they flush through the broker's gcov runtime) **and** the mongoc/timescale
plugin `.so`s.


## Static analysis

GitHub CodeQL analyses the broker's C (`.github/workflows/codeql.yml`), with the `security-extended` queries:
buffer overflows, format strings, use after free, integer overflow in allocation sizes, injection and the rest
of that class. It runs on every pull request that touches `src/`, `CMakeLists.txt` or the `makefile`, and on
every merge to main. The build it traces is `make di COR_HTTP_SERVER=both`, so both HTTP servers' code is in
it. The Cor-Libs are built before the analysis starts and are not analysed: their C is not coraine's
source tree, and the library repositories have no static analysis yet ([roadmap](roadmap.md#medium-term)).

The findings are code-scanning alerts: the repository's Security tab, and annotations on the pull request
that introduces one. A finding is fixed, or dismissed in the Security tab with the reason it does not apply.

The compiler is the first line: every target builds with `-Wall -Werror -Wundef`.

## Sanitizers

The functional suite with every Cor-Lib and the broker built with
`-fsanitize=address,undefined -fno-omit-frame-pointer -O1 -g` - AddressSanitizer,
LeakSanitizer and UndefinedBehaviorSanitizer. The tools are in `test/sanitizer/`:

| | |
|---|---|
| `sanSetup.sh <dir> [<bin dir>]` | writes `gcc-san` (the compiler), `sanPreload.so` (`dlclose()` a no-op, so a leak inside a plugin names its frames) and the wrappers `coraine` / `coraine-import`, which run the installed binaries with the sanitizer options |
| `sanReport.py <report dir>` | the reports, deduplicated by kind and first frames, with the tests that hit each; exit 1 if there is one |
| `lsan.supp` | LeakSanitizer suppressions - third-party stacks only, as `test/funcTests/valgrind.supp` |

The reports go to `$SAN_REPORT_DIR` (default `/tmp/san-reports`): `asan.<pid>`
(ASan, LSan) and `ubsan.<pid>`. With gcc, UBSan inside an ASan process ignores
`UBSAN_OPTIONS`' `log_path` and prints to stderr; `sanPreload.so` sets libubsan's
report path instead, so the broker's stdout and stderr are what they are in an
ordinary run. `pids` maps each pid to the test that started it.

A run, in a throwaway environment (it installs into `/usr/local` and
`/opt/seamware`), from the coraine checkout, the libs already built by
`bootstrap.sh`:

```sh
test/sanitizer/sanSetup.sh /opt/san
make libs-rebuild CC=/opt/san/gcc-san COR_HTTP_SERVER=mhd
CC=/opt/san/gcc-san make di CC=/opt/san/gcc-san COR_HTTP_SERVER=mhd
COR_BROKER=/opt/san/coraine COR_IMPORT=/opt/san/coraine-import corTest -db mongoc
test/sanitizer/sanReport.py /tmp/san-reports
```

`CC` on the make command line reaches every lib's make; `CC` in the environment
is what cmake reads for the broker and its plugins. corTest's own tools stay
unsanitized: they are linked before the rebuild.

## Soak

`test/soak/soak.py --db mongoc|corDB [--minutes 120] [--rate 40]` starts a
release broker and puts mixed load on it at a fixed, moderate rate: creates,
PATCHes, retrieves, queries, batch create / update / delete, deletes, a
subscription created and deleted, with three subscriptions on the entities
(`entityCreated`, `attributeUpdated`, `entityDeleted`) notifying a receiver the
script runs. Each worker owns its entities and caps them (`--maxEntities`), so the
store reaches a steady size.

It fails on: the broker exiting or not answering; a status other than the one
expected; a retrieve not returning the value last written; RssAnon growing after
the warm-up (the first 15 %, at least 5 minutes) by more than
`max(--rssMaxGrowthPct %, --rssMaxGrowthMiB)`; an `E` or `X` line in the broker's
log; a notification count other than the one expected; and a final read - every
live entity, its value, the entity count, the subscriptions - that differs from
what the script wrote. It measures no throughput and compares none.

corDB runs with `--dbDir` (the durable configuration); both run with `--troe none`.

## Performance in CI

The nightly's `performance` job (also in the pre-release campaign) builds the broker as the image is
built (`make pgo`), runs `test/perf/perfRun.sh` on corDB and mongoc, and compares every metric with the
median of the last 5 recorded runs **on the same CPU model** (`test/perf/perfCompare.py`). The runner's
CPU model is in the job log and the job summary. corDB is measured on disk, in a `--dbDir` perfRun.sh
makes under `/tmp`; its runs before 2026-12-06 were corDB in RAM (ramDB's store, today) and are not
compared with.

It **warns, it never fails**. GitHub hands out machines of different speed under one label, and of one
CPU model too: on 2026-11-03 the job reported a 66 % collapse on a commit that changed no code, with
every number 12-36 % faster than the run before it. A slowdown it flags is a `::warning::` annotation
and a table in the job summary, and it is then measured again locally, on one fixed machine, the
previous release against the candidate, alternating (A B B A):

```sh
DURATION=10 REPEATS=5 bash test/perf/reproduce.sh quay.io/seamware/coraine:<previous release>
DURATION=10 REPEATS=5 bash test/perf/reproduce.sh quay.io/seamware/coraine:<candidate image>
```

That run decides whether it is a regression.

## The pre-release campaign

Everything a release is checked with, in one run of `.github/workflows/prerelease.yml`:

```sh
gh workflow run prerelease.yml -f ref=main                       # soakMinutes=120, only=all
gh workflow run prerelease.yml -f ref=main -f only=soak -f soakMinutes=30
```

or Actions → Pre-release → Run workflow.

| part | what | jobs |
|---|---|---|
| `nightly` | `nightly.yml`, called: valgrind on both HTTP servers, ETSI (mhd/builtin × mongoc, mhd corDB; on mhd mongoc the temporal TPs again with `--troe mongoc`), coverage, performance, the DDS bridge image, the suite on arm64 | 17 |
| `packages` | `packages.yml`, called: the Debian packages built (pgo), then installed in clean containers | 20 |
| `sanitizers` | the whole suite under ASan + UBSan (above), {mhd, builtin} × {mongoc, corDB} - a sanitizer report or a failed test fails the job | 4 |
| `upgrade` | `test/upgrade/upgradeCheck.sh` from the image of the release before `ref` (the newest `v*` tag below its version - by version, not ancestry: a release is tagged on its release branch) to this build, mongoc + corDB; a failed check fails it, a downgrade difference is listed | 1 |
| `soak` | `test/soak/soak.py`, `soakMinutes` per database, mongoc and corDB | 2 |
| `summary` | every job of the run, green or red, in the run summary; red if any part is | 1 |

The performance job in `nightly` warns and never fails ([Performance in CI](#performance-in-ci)): the
release's performance is the local run against the previous release.

- Every part tests the sha `ref` names when the run starts, and the Cor-Libs at the commit their `main`
  had then: the `resolve` job records every library's commit, corLibs' and c³'s
  (`RESOLVE=1 bootstrap.sh`), and every part builds from that record (`COR_LIBS_PIN`), however much
  later it starts.
- The record is kept, as the run's artifact `campaign` (90 days), with coraine's commit and tree and the
  part that ran. **The release is built from it**: `release.yml` takes the newest green run of all parts
  (`only=all`) whose tree is the tag's - the tree, as the campaign runs on the release branch and the tag
  goes on its merge - builds the image and the packages from those library commits and tags them there.
  No such run, and the release stops before anything is published: run the campaign on the release
  commit first. A part that went red is re-run with *Re-run failed jobs*, which keeps the run and its
  record; a run with `only` records one part and is never taken.
- c³ and corCep are tagged by hand (both are in the SEAMWARE organisation, which the release's token
  does not reach; corCep is released with coraine, under its version). The release checks each one's
  `v<version>` against the record before it builds, and stops with the `git tag` to run when it is
  missing or another commit. corCep's tag starts corCep's own release (the `corcep` image and
  packages), which wants its `CORCEP_VERSION` to be that version.
- The campaign's tools - `test/sanitizer/`, `test/soak/`, `test/upgrade/` - come from the commit
  the workflow runs from (the branch it is dispatched on), the code and its suite from `ref`.
- Nothing is published: `nightly.yml` and `packages.yml` are called with `publish: false` -
  no coverage site, no perf-history line, no apt repository.
- `only` runs one part, for re-running the one that went red.
- About 45 jobs against the plan's 20 at a time: the run queues.
