# Building from source - in detail

The source layout, the features that compile out and what each one does, and the
choice of HTTP server. How to build and the make targets are in
[Building from source](building.md).

## Where things live

```
coraine/
├── src/
│   ├── app/coraine/        # main(), arg table, plugin wiring, NGSI-LD service map
│   ├── lib/
│   │   ├── plugin/          # pluginLoader.c + ApiPlugin.h  (the loader)
│   │   ├── db/              # DbDriver.h  (current-state plugin contract) + tenant
│   │   ├── troe/            # TroeDriver.h (temporal plugin contract) + dispatch
│   │   ├── serviceRoutines/ # NGSI-LD endpoint handlers
│   │   ├── linkedEntities/  # join / linked-entity support
│   │   ├── forwarding/      # distributed-ops (CSR) forwarding
│   │   └── metrics/         # Prometheus via corProm
│   └── plugins/
│       ├── currentState/    # mongoc   (DB plugins; corDB is its own repo, ../corDB)
│       ├── temporal/        # none, timescale  (TRoE plugins; corDB's in ../corDB/troe)
│       ├── api/admin/       # admin API plugin
│       └── shared/          # geoMatch.c etc. shared across plugins
├── test/funcTests/          # corTest functional tests
├── doc/                     # plugin architecture, functest coverage audit
├── CMakeLists.txt           # real build (feature flags, lib wiring)
└── makefile                 # convenience wrapper (release/debug/install/test/coverage)
```

## Compiling out what you don't need

`CMakeLists.txt` exposes `COR_FEATURE_*` options, toggled with `cmake -DCOR_FEATURE_X=OFF` (or
`coraine-build --features X=OFF`), in groups - a `# Group: <name> - <what>` line heads each, and
`coraine-build --list-features --json` reports every switch's group:

| group | switches |
|---|---|
| NGSI-LD API | `SUBSCRIPTIONS`, `REGISTRATIONS`, `AUTO_ENTITY_MAP`, `RESPONSE_BUDGET`, `TIMEPOINT`, `TEMPORAL_ENTITY_MAP`, `ICU_COLLATION` |
| Snapshots | `SNAPSHOT_WRITE`, `SNAPSHOT_SUBSCRIPTIONS` |
| JSON-LD @context | `CONTEXT_HOSTING` |
| Geo | `GEOQ`, `GEOPROPERTY_ANY` |
| Security | `AUTH`, `AUTH_OIDC`, `AUTH_METADATA`, `POLICY_API` |
| Beyond NGSI-LD | `SERVICE_EXECUTION`, `DATA_CHANNELS`, `ASSET_CHANNELS`, `ASSET_CHANNEL_SERVICES`, `CHANNEL_STATUS_IN`, `CHANNEL_CHECKS`, `CHANNEL_CRUD`, `BRIDGE_CRUD`, `ADMIN_CONFIG`, `BRIDGE_INVENTORY`, `CHANNEL_WRITE_BACK`, `BRIDGE_HTTP_LISTEN`, `TEMPORAL_PROPERTY` |
| Protocols | `COR_PROTOCOL`, `TRANSPORTS`, `HA_RUNS`, `HA_PEERS`, `SSE` |
| Operations | `ADMIN_API`, `METRICS`, `HEALTH` |
| Stores and tools | `MONGOC`, `CORDB`, `TROE_CORDB`, `TROE_TIMESCALE`, `TROE_MONGOC`, `Q_PREFILTER`, `DB_INDEXES`, `MIGRATE` |

All default ON except `ICU_COLLATION`. Thirteen are turned off
by what they need - `coraine-build --list-features --json` gives them as `requires` (each one is needed) and,
`CHANNEL_WRITE_BACK`'s, as `requiresAny` (one of them is enough):

| switch | off when | why |
|---|---|---|
| `SNAPSHOT_SUBSCRIPTIONS` | `SUBSCRIPTIONS` or `SNAPSHOT_WRITE` is off | a subscription, notified by a Snapshot's writes |
| `HA_RUNS` | `TRANSPORTS` is off | the runs' beats are there for the subscriptions of the WebSocket connections |
| `HA_PEERS` | `COR_PROTOCOL` or `MONGOC` is off | the brokers push to each other over cor://, and the group is kept in MongoDB |
| `SSE` | `SUBSCRIPTIONS` is off | a subscription made on its own event stream |
| `METRICS` | `ADMIN_API` is off | the admin API plugin serves them (`/admin/metrics`, `/metrics`), nothing else does |
| `ADMIN_CONFIG` | `ADMIN_API` is off | `GET /admin/config` is the admin API plugin's |
| `BRIDGE_INVENTORY` | `ADMIN_API` is off | `GET /admin/bridges/{bridge}/inventory` is the admin API plugin's |
| `CHANNEL_WRITE_BACK` | `DATA_CHANNELS` and `ASSET_CHANNELS` are off | write-back is a DataChannel's and an AssetChannel's |
| `ASSET_CHANNEL_SERVICES` | `ASSET_CHANNELS` or `SERVICE_EXECUTION` is off | an AssetChannel's operations, as Service Registrations |
| `AUTH_OIDC` | `AUTH` is off | `oidc.so` is an auth plugin |
| `AUTH_METADATA` | `AUTH` is off | the resource's metadata (`/.well-known/oauth-protected-resource`) is the auth plugins' |
| `TROE_CORDB` | `CORDB` is off | corDB's history is kept in the corDB store |
| `POLICY_API` | the HTTP server is the built-in one alone (`COR_HTTP_SERVER=builtin`; `HTTP_SERVER=mhd` in `requires`, which `both` meets) | its port is a second listener, which only libmicrohttpd has - a `both` build has it, and refuses `--policyApiPort` with `--httpServer builtin` |

The intent is a broker you can shrink to exactly the NGSI-LD you actually deploy —
no subscription engine on a read-only edge node, no geo, no Mongo. What each switch
removes is in the table below. Tenants, entity scope, `datasetId` and multi-type entities have no switch: they
are always in the broker, and compiled out each would save a few KiB.

`-DCOR_FEATURE_MONGOC=OFF` builds a Mongo-free tree (drop `libmongoc` from the
build host); the broker then runs corDB by default. `COR_WITH_CORDB=0` (`--features CORDB=OFF`) leaves corDB
out instead, and the broker runs mongoc. One of the two is built - CMake refuses neither:

    CMake Error at CMakeLists.txt:120 (message):
      MONGOC=OFF and CORDB=OFF: no current-state store - the broker keeps its
      entities in mongoc (MongoDB) or corDB; build at least one

`-DCOR_FEATURE_REGISTRATIONS=OFF` drops the Context Source Registration,
registration-subscription and EntityMap service routines, the forwarding
library, and both DB plugins' registration code — about 24 kB of `.text`.

`-DCOR_FEATURE_ICU_COLLATION=OFF` is the odd one out: it removes no routes and
no feature, it swaps the implementation behind one. `orderBy` on strings is
ordered by corBase's own collation (`corCollate`) instead of libicu — which
takes **three shared libraries and 39.2 MiB** off what the broker installs
(`libicudata` alone is 31.6 MiB, nine times the size of the broker, for a
collation table). Build `corNgsild` to match — `make -C ../corNgsild
COR_WITH_ICU=0 di` — or the broker links ICU against a library compiled for the
other path.

`corCollate` is the root order (§ 7.6.2.1) for ASCII, Latin-1 and Latin
Extended-A, three levels (letter, accent, case), and `collation=` with the
tailorings `sv` and `de-u-co-phonebk`, the numeric key `-u-kn` and the case-first
key `-u-kf` (`upper`, `lower`, `false`) - what the ETSI test suite asks for. It was checked against ICU 78 pair by pair: 41.7
million pairs over every letter of those ranges, in the five collations, give
the same order at all three levels; and 96 096 pairs of mixed-case words (`item2`
`Item2` `ITEM2`, `thorn` `þorn` `Thorn`) over 17 tags, `-u-kf` and `sv` among them,
give ICU 78's order too (2026-12-19). What ICU has and it has not: the other
locales' tailorings (any other tag is the root order), the other `-u-` keys,
and the order of other scripts - a Greek or Cyrillic letter sorts after the
Latin ones, by code point. `orderby_collation_own.test`,
`orderby_collation_case_first.test` and `orderby_collation_locale.test` run on
both builds.

`-DCOR_FEATURE_SUBSCRIPTIONS=OFF` drops the subscription CRUD, the
distributed-subscription notification receiver, the subscription code in both DB
plugins and the admin plugin's `subStats/flush` — about 19 kB. The two are
independent switches: a build can carry a complete Context Source Registration
API and no subscriptions at all.

In each case the routes keep their entry in the service table and answer

```
HTTP/1.1 501 Not Implemented

{
  "type":   "https://coraine.readthedocs.io/errors/NotAvailableInThisDeployment",
  "title":  "Not Available In This Build",
  "status": 501,
  "detail": "'POST /ngsi-ld/v1/csourceRegistrations' is not included in this build of coraine"
}
```

deliberately **not** a 404. A 404 says the resource is not there and invites the
client to fix its URL; this says the deployment declined the feature and the
client's move is a different deployment. A plugin's own routes answer the same
way — the admin plugin's `subStats/flush` is compiled out with subscriptions and
returns the same 501. The type URI is ours rather than an
ETSI one because TS 104-176 § 6.3.2 registers no error type for a build-time
omission — the one 501 in that table, `NoMultiTenantSupport`, is reserved for a
single feature. See spec-doubt #124.

Ask a binary what it carries, without starting it:

```console
$ coraine --version
coraine 0.12.2
features: SUBSCRIPTIONS=1 REGISTRATIONS=0 GEOQ=1 ...
```

and ask a running one for the whole picture with **`GET /build`** — the features
compiled in, the plugins this build produced against the ones actually loaded,
and the run-time settings that change what a client gets:

```json
{
  "product": "coraine",
  "version": "0.12.2",
  "build":    { "gitSha": "...", "builtAt": "...", "type": "Debug", "compiler": "GNU 15.2.0" },
  "features": { "REGISTRATIONS": false, ... },
  "plugins":  { "directory": "/opt/seamware/plugins", "built": [...], "found": {...}, "loaded": {...} },
  "runtime":  { "distributed": false, "splitEntities": true, "httpEndpoint": "..." }
}
```

Three kinds of fact, kept apart because they change at three different moments —
a feature is fixed when the source was compiled, `loaded` is decided at startup
from a directory the binary does not own, and `runtime` changes with a restart.
`built` is what the cmake run that produced the binary also produced; `found` is what the plugin directory holds
now that this broker would take, per kind, as its options name them - `db` (`--database`), `troe` (`--troe`,
`corDB` when `corDB.so` is there and the build has its history), `api` (`--apiPlugins`), `auth` (`--auth`),
`bridges` (`--bridges`), `transports` (`--transports`) - less a store it is built without. The same as
[`coraine -V`](options.md#--version)'s `plugins:` line, which answers before a broker is started.
That last one earns its place: a broker with `REGISTRATIONS` compiled **in** and
`--distributed` off accepts registrations and forwards nothing, and this is the
only place both switches are visible at once.

It is not under `/admin` on purpose — the admin API is itself a compile-time
feature, and the endpoint that reports what a build contains must not be one of
the things a build can leave out. `GET /version` is unchanged: product, version
and the linked-library commits. "What am I talking to" and "what can it do" are
different questions.

The functional suite asks the same question, of the `--version` line. A test that
needs a feature carries `# REQUIRE_FEATURE: <NAME>` and leaves the run set on a
build without it — 184 of the cases need `REGISTRATIONS` and 149 need
`SUBSCRIPTIONS` — and `# SKIP_FEATURE: <NAME>` marks the ones that can only run
on a build **without** it, which is how the 501s above are tested - every night, on the
nightly's switch builds (`test/funcTests/tools/notInThisBuild.sh`, 8 tests, 2026-12-09). Both markers
take a list, and `REQUIRE_FEATURE` means ALL of them: a registration
subscription needs `REGISTRATIONS SUBSCRIPTIONS`.

To build a reduced tree without turning your ordinary one into it:

```console
make di CMAKE_FEATURES=-DCOR_FEATURE_REGISTRATIONS=OFF BUILD_DEBUG=BUILD_DEBUG_MINIMAL
```

⚠️ CMake **caches** what it is given, per build directory. Re-running that
command with a different feature keeps the previous one off as well, which is
easy to miss because the build succeeds — check `coraine --version` (or
`GET /build`) rather than assuming. Give each combination its own directory.

### Every choice `coraine-build` offers

One heading per choice, as [c³](https://github.com/SEAMWARE/c3)'s Compile page shows them; the bridges are `coraine-build --bridges` (`--list-bridges`). **Size** is what the choice changes in what a
build installs: the stripped programs and plugins (`coraine`, `coraine-import`, `plugins/`), and the
libraries they load that a bare `ubuntu:26.04` does not have
([Size on disk](performance.md#size-on-disk--what-installing-coraine-adds)). Measured 2026-10-13 on main
`c44d4b4e`, release builds, one switch turned from its default at a time against the default build. A
stripped file grows and shrinks in 4 KiB pages: a switch whose code is under a page reads 0 or 4 KiB.

#### Build mode: Release

`-O2`, traces compiled out (`--traceLevels` is accepted and turns on nothing; the broker says so at start), no training. `coraine-build`'s default
(`--release`).

#### Build mode: Profile-guided

`--pgo`. Built instrumented, trained on
[`test/perf/pgoTrain.sh`](https://github.com/SEAMWARE/coraine/blob/main/test/perf/pgoTrain.sh) - perfRun's
request shapes on corDB on disk, without and with history, a write that notifies, the three-broker
forwarding chain over HTTP and cor:// - and rebuilt with the profile, the libraries with it. +1-10 % per
core against Release ([Profile-guided](performance.md#profile-guided-make-pgo)). The training needs `curl`
and `wrk`; `coraine-build --pgo` checks for `python3` too, which only `--tune` runs. libmicrohttpd only.
Size: none.

#### Build mode: Tuned for a workload

`--tune <workload.json>`. Profile-guided, trained on **your** workload instead of the general mix, and two
more knobs measured on it - the ones that depend on the workload, not on the deployment:

- **the profile** - the code laid out for the paths your workload runs;
- **the memory allocator** - glibc's `malloc`, jemalloc or tcmalloc (`LD_PRELOAD`, no rebuild); on
  concurrent creates into a durable corDB jemalloc is +11 %, tcmalloc +18 %;
- **whom corDB's store lock lets in first** (`--dbLockPrefer reads|writes`) - writers first: creates +5 %,
  batch creates +15 %, merges +7.5 %, reads and notifying PATCHes -3-6 %.

The workload file says where the entities live, what a typical entity looks like and how many there are,
who is notified, and what the broker is asked and how hard
([The workload file](extreme-performance.md#the-workload-file)). The best of each knob goes to
`etc/tune.env` in the install (`TUNE_DBLOCKPREFER`, `TUNE_ALLOCATOR` - applied by the image's entry point and by c³'s Operate). ~15 minutes; needs what Profile-guided
needs, and jemalloc and tcmalloc to compare them (`libjemalloc2`, `libtcmalloc-minimal4`; a missing one
is left out). [Extreme performance](extreme-performance.md).

#### Build mode: Debug

`--debug`. `-g`, not optimised, traces compiled in: `--traceLevels` works. For reproducing a problem
report, not for production.

#### HTTP server: libmicrohttpd

`--http-server mhd`, the default. A broker needs one HTTP server, and libmicrohttpd is the one that serves
everything: HTTPS (`--https`), the policy API on a port of its own (`POLICY_API`), and the Profile-guided and
Tuned builds, which train with it alone. corHttp has none of these yet, so libmicrohttpd is left out only when
corHttp replaces it on purpose (`--http-server builtin`); with `--http-server both` it is in, beside corHttp, and
the broker runs either - a both build is not Profile-guided or Tuned. libmicrohttpd 1.0.10, and GnuTLS behind it:
nine libraries, 7.29 MiB. [Choosing the HTTP server](#choosing-the-http-server).

#### HTTP server: corHttp

`--http-server builtin`. The broker's own epoll server, no external library. Size: **-7.3 MiB** - nine
libraries less than libmicrohttpd, for 12 KiB of [corHttp](https://github.com/SEAMWARE-cor/corHttp). One listener: `POLICY_API` (a port of its own) is not built. [Choosing the HTTP server](#choosing-the-http-server).

#### Store: corDB only

`--features MONGOC=OFF`. Entities in the broker's own memory, on disk with `--dbDir`. `mongoc.so` is not
built and its libraries not loaded; `--database` defaults to `corDB`, and `--database mongoc` is refused whatever
`mongoc.so` the plugin directory holds (`DB plugin 'mongoc': this broker was built without mongoc
(COR_FEATURE_MONGOC); --database corDB`). Size: **-6.8 MiB** - `mongoc.so` 145 KiB, libmongoc 5.59 MiB, libbson
1.08 MiB; libsasl2 (0.10 MiB) goes too when `timescale.so` is not installed (libpq needs it).

#### Store: mongoc only

`--features CORDB=OFF` (the makefile's `COR_WITH_CORDB=0`). Entities in a MongoDB. The corDB repository is not
built: no `corDB.so`, no `ramDB.so` (corDB in RAM only) and no `--troe ramDB`; `TROE_CORDB` is off with it. The
broker refuses `--database corDB`, `--database ramDB` and `--troe ramDB` whatever `.so` of that name the plugin
directory holds - `DB plugin 'corDB': this broker was built without corDB (COR_FEATURE_CORDB) - corDB and ramDB
are its; --database mongoc` - and does not offer them in its usage. Not with Profile-guided or Tuned: their
training runs the broker on corDB. Size: **-2.1 MiB** - `corDB.so` 1,122 KiB, `ramDB.so` 1,017 KiB, the TRoE
`ramDB.so` 39 KiB, the broker 760 bytes (release build); no library is loaded by corDB alone.

#### Store: corDB + mongoc

The default: both stores, `--database mongoc` by default, entities in a MongoDB.

#### Temporal: corDB

`--features TROE_CORDB=ON`, the default. corDB's own temporal history: `--troe corDB` with `--database corDB` -
the history in the same store, under the same lock, in the same log. Off: `corDB.so` is built without it
(corDB's `COR_WITH_TROE_CORDB=0`), keeps no history, and the broker does not offer `--troe corDB`.
Size: **20 KiB** - `corDB.so` 16 KiB, the broker 4 KiB; what turning it off saves.

#### Temporal: TimescaleDB

`--features TROE_TIMESCALE=ON`, the default. `timescale.so`: the temporal history in PostgreSQL with
TimescaleDB (`--troe timescale`), through libpq. Off: not built, the broker does not offer `--troe timescale`.
Size: **2.3 MiB** - `timescale.so` 137 KiB, the broker 4 KiB, and the libraries only it loads: libpq
0.37 MiB, and Kerberos and LDAP behind it (libkrb5, libgssapi_krb5, libldap, libk5crypto, liblber,
libkrb5support, libkeyutils) 1.81 MiB; what turning it off saves. Measured 2026-11-23, release builds.

#### Temporal: MongoDB

`--features TROE_MONGOC=ON`, the default. The TRoE `mongoc.so`: the temporal history in MongoDB, the attribute
instances in a time-series collection (`--troe mongoc`), through libmongoc. Off: not built, the broker does not
offer `--troe mongoc`. Size: **92 KiB** - the plugin 94,336 bytes stripped, the broker the same either way; it
loads no library the current-state `mongoc.so` does not (libmongoc, libbson). Measured 2026-12-02, release
builds.

With none of them, the broker keeps no history of its own (`--troe none`, its default): a subscription carries it
to wherever it is kept - QuantumLeap, Cygnus, Kafnus.

#### Bridge: MQTT

`--bridges mqtt` (default on). `mqtt.so`: NGSI-LD over MQTT topics - a Channel maps a topic to an entity's
attributes, both ways ([Bridges and Channels](bridge-channels.md)). Needs libmosquitto (`libmosquitto-dev` to build). Size:
**+0.13 MiB** - the plugin 27 KiB, libmosquitto 0.10 MiB.

#### Bridge: Kafka

`--bridges kafka` (default off). `kafka.so`: notifications to Kafka topics ([The Kafka bridge](kafka-bridge.md)). Needs
librdkafka (`librdkafka-dev` to build). The plugin is 26 KiB.

#### Bridge: Modbus

`--bridges modbus` (default on). `modbus.so`: values between Modbus TCP registers and entities. No library.
Size: **+0.03 MiB**.

#### Bridge: DDS

`--bridges dds`. `dds.so`: topics, services and actions between DDS and entities ([DDS](dds.md)). Needs
eProsima Fast DDS and the DDS Enabler installed; without them `coraine-build` says so and does not build.
Size: **+23.6 MiB** - the plugin 123 KiB, and twelve libraries (Fast DDS, Fast CDR, the DDS Enabler and DDS
Pipe, yaml-cpp, tinyxml2, foonathan memory) 23.5 MiB: five times the broker.

#### Bridge: CKAN

`--bridges ckan`. `ckan.so`: an open data portal's datasets (CKAN's API), discovered and read into
entities, through DataChannels (`DATA_CHANNELS`). No library. Only when the source carries it. Size:
**+0.03 MiB**.

#### Bridge: OPC UA

`--bridges opcua`. `opcua.so`: an OPC UA server's Variables as Channels, its Objects as AssetChannels
(`ASSET_CHANNELS`, [AssetChannels](asset-channels.md)) - from
[corOpcuaBridge](https://github.com/SEAMWARE-cor/corOpcuaBridge). Needs open62541 1.4 (`libopen62541-1.4-dev`
to build: Ubuntu 26.04, Debian 13 - Ubuntu 24.04 has none, and no OPC UA bridge). Size: **+9.1 MiB** - the
plugin 45 KiB, open62541 8.4 MiB, mbedTLS 0.66 MiB.

#### Bridge: AAS

`--bridges aas`. `aas.so`: an Asset Administration Shell server's shells and submodels as AssetChannels
(`ASSET_CHANNELS`, [AssetChannels](asset-channels.md), [AAS](aas.md)), a written attribute as the element's new
value (`CHANNEL_WRITE_BACK`), its Operations as services (`SERVICE_EXECUTION`) - from
[corAasBridge](https://github.com/SEAMWARE-cor/corAasBridge), a prototype. Needs OpenSSL (`libssl-dev` to build),
which the broker links already. Size: **+0.07 MiB** - the plugin (release, stripped, 22 Nov 2026).

#### Output: Docker image

`--image <name>` (`localhost/coraine:mine`, `myreg:5000/team/coraine:1`): after the build, a container image of it.
On this distribution's base image (`ubuntu:26.04` on Ubuntu 26.04; `IMAGE_BASE` names another), the packages of the
libraries the build links, and the ones built from source (libmicrohttpd, mongoc - under `/usr/local` or `/opt`)
copied to the same path. Laid out as the published image: the broker in `/usr/local/bin`, plugins and etc in
`/opt/seamware`, the same entrypoint (`coraine-start` - what `--tune` chose is applied) and healthcheck - a drop-in
for it, in compose files and in c³'s Operate. Its default command: `--database mongoc --troe none --apiPlugins
admin` when the build has them, else `--database corDB`. With docker, else podman (`CONTAINER_ENGINE`); Debian and
Ubuntu only. Size: **67 MiB** for the default bridges, of which 39.7 MiB is the base image (release, 22 Nov 2026,
Ubuntu 26.04); the context it was built from stays in `<dir>/image`.

`--image-file` saves it as a file too, for a machine without a registry: `<dir>/image.tar.gz`, the engine's `save`
gzipped, with the image's name and tag inside - `docker load -i image.tar.gz` (or `podman load -i`) on the other
machine, then `docker run` that name. Written under a temporary name and renamed when complete: a failed or
interrupted save leaves no `image.tar.gz`. Needs `--image`. Size: **66 MiB** (69,292,705 bytes) for the default bridges - the image itself is 66 MiB too: this docker keeps its layers compressed already, and gzip takes 1.3 % off its `save` (release, 24 Nov 2026, Ubuntu 26.04).

#### `SUBSCRIPTIONS`

Subscriptions and their notifications. Off: the 7 subscription routes answer 501, the
subscription code leaves both store plugins, `SNAPSHOT_SUBSCRIPTIONS` goes with it. Size: -64 KiB.

#### `REGISTRATIONS`

Context Source Registrations and what they drive: distributed operations (forwarding), registration
subscriptions, EntityMaps. Off: 15 routes answer 501, the forwarding library and both
store plugins' registration code go. Size: -72 KiB.

#### `AUTO_ENTITY_MAP`

Automatic EntityMaps: a query of more than one page freezes its set of matches and serves its pages from
it - distributed queries by default, local ones too with `--autoEntityMaps all`. Off: no
`--autoEntityMaps`; pages by `offset` / `limit`; a map only when a client asks for one. Size: -4 KiB.
[EntityMaps](installation.md#entitymaps).

#### `RESPONSE_BUDGET`

The byte budget of a query (`--maxResponseSize`): a shorter page, or 403 TooManyResults. Off: no budget.
Size: -12 KiB. [Response size](installation.md#response-size).

#### `TIMEPOINT`

The timepoint resources: an entity, and a query, as they were at `timeAt` (`/ngsi-ld/ex/v1/temporal/timepoint/...`,
read from the TRoE's history - [Timepoint](timepoint.md)). Off: the three routes are not built, nor the
MongoDB history's timepoint retrieve and query. Size: about 2.4 KB of the broker, and 10,996 bytes of
`mongoc.so` (the TRoE plugin, release build, text and data).

#### `TEMPORAL_ENTITY_MAP`

`GET`, `HEAD` and `POST /ngsi-ld/v1/temporal/entityMaps`: the EntityMap of a temporal query (TS 104-176 § 11.3),
and `entityMap` on Query Temporal - a map made, a page of one served
([EntityMaps](installation.md#the-entitymap-of-a-temporal-query)). Off: the two routes are not built and Query
Temporal refuses `entityMap` and `splitEntities` (400). Size: 11,392 bytes.

#### `ICU_COLLATION`

Off by default. On: `orderBy` on strings by ICU's collator - root (§ 7.6.2.1), and `collation=` for every
locale ICU knows. Off: corBase's `corCollate` - the root order for ASCII, Latin-1 and Latin Extended-A, and
`collation=` `sv`, `de-u-co-phonebk`, `-u-kn` and `-u-kf`; any other tag is the root order, and other scripts sort
after Latin by code point. Size, on: **+39.2 MiB**, three libraries (`libicudata` 31.6 MiB). Needs
`libicu-dev` to build.

#### `SNAPSHOT_WRITE`

Writes on a Snapshot (`NGSILD-Snapshot` on an entity or temporal write, § 7.9.2). Off: such a write answers
422 - Snapshots are read-only. Size: under a page (568 bytes of code).

#### `SNAPSHOT_SUBSCRIPTIONS`

Subscriptions on a Snapshot, notified by its writes. Off: a subscription write naming a Snapshot answers
422. Off by itself when `SUBSCRIPTIONS` or `SNAPSHOT_WRITE` is. Size: under a page (1 491 bytes).

#### `CONTEXT_HOSTING`

The `/jsonldContexts` API and its store. Off: its 4 routes answer 501; an inline @context and the core
context work as before. Size: -20 KiB.

#### `GEOQ`

Geo-queries (`georel`, `geometry`, `coordinates`, and `geoQ` in a query body, a subscription or a Service
Execution object). Off (`COR_WITH_GEOQ=0` - `coraine-build` maps the switch to it, `CMAKE_FEATURES` refuses it):
the geo matcher (`shared/geoMatch.c`) is built without GEOS in `mongoc.so` and in `corDB.so`, neither links
libgeos_c, and a request asking for a geo-query is answered **501** "not in this build" - not as if nothing
matched. GeoProperty data is stored, served and queried as before. corDB no longer refuses a degenerate or
self-intersecting polygon (the check that mirrors a 2dsphere index is GEOS's). Size: **-3.19 MiB** - GEOS
(`libgeos_c` 1.20.5 and `libgeos` 3.14.1, 3.17 MiB) no longer loaded, `mongoc.so` -16 KiB, `corDB.so`
-12 KiB, `ramDB.so` -4 KiB; the broker +8 KiB, its 501s (measured 2026-10-14).

#### `GEOPROPERTY_ANY`

`geoproperty=*`: a geo-query on any GeoProperty of an entity, not one named ([Geo-queries on any
GeoProperty](geo-queries.md)). Off: `geoproperty=*` in a query and `"geoproperty": "*"` in a subscription's
`geoQ` are answered **501** "not in this build"; mongoc.so is built without its `$or` of every GeoProperty. The
matcher corDB.so, ramDB.so and the subscriptions share (`shared/geoMatch.c`) has the few lines either way - corDB
builds that file with switches of its own.

#### `AUTH`

Auth plugins: who sent a request and whether it may (`--auth`; `fdsc.so`, the FIWARE Data Space
Connector's tokens and policies). Off: no `--auth`, every request let in, `fdsc.so` not built. Size:
-113 KiB. [Authorization](authorization.md).

#### `AUTH_OIDC`

`oidc.so`: an OpenID provider's access tokens (Keycloak, ...), their roles reading or writing (`--auth oidc`).
Off: `oidc.so` is not built - the broker is the same either way. Off by itself when `AUTH` is.
[Authorization](authorization.md).

#### `AUTH_METADATA`

The resource's metadata (RFC 9728): `GET /.well-known/oauth-protected-resource` - how a client gets a token the
auth plugin takes - and `resource_metadata` in every 401. Off: neither. Off by itself when `AUTH` is. Size:
about 1 KB. [Authorization](authorization.md).

#### `POLICY_API`

The ODRL PAP's `/policy` API on a port of its own (`--policyApiPort`) - the policies `fdsc.so` reads,
held by the broker. Off: no `--policyApiPort`. Needs libmicrohttpd. Size: -9 KiB.
[Authorization § 7](authorization.md#7-the-policy-api---the-broker-as-its-own-pap).

#### `SERVICE_EXECUTION`

Service registrations, executions and executors (ETSI GR CIM-055). Off: 17 routes answer 501. Size:
-169 KiB.

#### `DATA_CHANNELS`

DataChannels: a bridge endpoint whose samples are records (a CKAN row), each made into entities by a mapping
([DataChannels](bridge-channels.md#datachannels)). Off: a `dataChannels` section is warned about and
ignored, `GET /ngsi-ld/ex/v1/dataChannels` answers 501, and the CKAN bridge is not offered. Size: -14,720 bytes.

#### `ASSET_CHANNELS`

AssetChannels: a bridge endpoint whose data is a model (OPC UA objects, an AAS shell and its submodels), made
into a graph of entities by its mapping ([AssetChannels](asset-channels.md)). Off: an `assetChannels` section
is warned about and ignored, and `GET /ngsi-ld/ex/v1/assetChannels` answers 501. Size: -22,063 bytes.

#### `ASSET_CHANNEL_SERVICES`

An AssetChannel's operations as services: each operation of the model a Service Registration of the entity it
is in, kept as the model changes ([AssetChannels § 4](asset-channels.md#4-operations-and-methods-service-execution)).
Off: an operation makes nothing - its Service Registration is made by hand, if at all. Size: -7,751 bytes
(release build, 22 Nov 2026).

#### `CHANNEL_STATUS_IN`

`BridgeBroker.channelStatusIn` (bridge ABI 12): a bridge plugin says, at any time, whether a Channel carries,
and why not - `status` and `statusReason` on `GET /ngsi-ld/ex/v1/channels`, a dormant one a warning in the log.
Off: the slot is NULL, and a Channel the plugin refuses shows the broker's own reason. Size: -576 bytes.

#### `CHANNEL_CHECKS`

`BridgeDriver.payloadCheck` (bridge ABI 13): a bridge plugin may refuse what a client writes to an attribute
one of its Channels, DataChannels or AssetChannels maps, before anything is sent or stored
([the payload check](bridge-channels.md#the-payload-check)). Off: no write is checked, and
`payloadsRefused` is not shown. Size: -5,821 bytes (with AssetChannels: the attributes a model made are recorded for it).

#### `CHANNEL_CRUD`

`POST`, `PATCH` and `DELETE /ngsi-ld/ex/v1/channels`, `/ngsi-ld/ex/v1/dataChannels` and
`/ngsi-ld/ex/v1/assetChannels`: Channels, DataChannels and AssetChannels created over the API, stored in the
database (collections `channels`, `dataChannels` and `assetChannels`, per tenant) and loaded at every start
([creating, changing and deleting Channels](bridge-channels.md#creating-changing-and-deleting-channels),
[DataChannels](bridge-channels.md#creating-changing-and-deleting-datachannels),
[AssetChannels](bridge-channels.md#creating-changing-and-deleting-assetchannels)). Off: the nine routes answer
501, only the configuration file makes them, and with no `--bridges` the Channel cache is not made. Size:
-45,056 bytes (release, stripped, 14 Dec 2026).

#### `BRIDGE_CRUD`

`POST`, `PATCH` and `DELETE /ngsi-ld/ex/v1/bridges`: more Bridges of a loaded plugin, each another transport
instance (`BridgeDriver.bridgeAdd`, bridge ABI 17), stored in the default tenant's database (collection
`bridges`) and brought up at every start; a `DELETE` takes the Bridge's stored channels with it
([creating, changing and deleting Bridges](bridge-channels.md#creating-changing-and-deleting-bridges)). Needs
`CHANNEL_CRUD` (off with it). Off: the three routes answer 501, and each plugin has its own Bridge only. Size:
-16,384 bytes (release, stripped, 14 Dec 2026).

#### `CHANNEL_WRITE_BACK`

DataChannel and AssetChannel write-back: `"channelDirection": "both"` - a client's write to an attribute the
DataChannel maps, or an AssetChannel's model made from a node, is published to the bridge first (a record
fragment, the node's value) and stored only when the bridge takes it
([DataChannels](bridge-channels.md#datachannels), [AssetChannels](asset-channels.md)). Off: `"both"` is
warned about and the channel skipped. Size: -25,048 bytes.

#### `ADMIN_CONFIG`

`GET /admin/config` (the `admin` API plugin): every option the broker runs with - value, default, where it came
from, a secret masked - for c³'s Operate. Off: the route answers 501. Size: -1,528 bytes.

#### `PROBES`

`GET /admin/probes` (the `admin` API plugin) and `PROBE_SET` (`src/lib/probe/probe.h`): what the code decided -
which plan a query took - for the functional tests, in a release build too
([Functional tests never read the log](testing.md#functional-tests-never-read-the-log)). Off: `PROBE_SET` is
nothing and the routes answer 501. Size: 368 bytes of the broker, 1,650 of `admin.so`, 219 of `timescale.so`.

#### `BRIDGE_INVENTORY`

`GET /admin/bridges/{bridge}/inventory` (the `admin` API plugin, bridge ABI 14 `BridgeDriver.inventory`): what
a bridge's source can carry - the OPC UA bridge: the server's node tree - for a mapping tool to choose
Channels and AssetChannels from. Off: the route answers 501. Size: -1,361 bytes.

#### `BRIDGE_HTTP_LISTEN`

`BridgeBroker.httpListen` (bridge ABI 16): a port the broker serves for a bridge plugin, where a device is the
client - an IoT Agent's southbound port (`7896`), a webhook a cloud calls back. Each port is a corHttp server
of its own, one event loop on its own thread, every request handed to the plugin; no NGSI-LD route and no
auth plugin on it. In either HTTP server build - the libmicrohttpd one links corHttp for it, and `GET
/version` then lists corHttp in `stack`. Off: the slot is NULL, and a plugin that needs a port says so in the
log. Size: -43,616 bytes (release build, libmicrohttpd - corHttp with it).

#### `TEMPORAL_PROPERTY`

The user-defined TemporalProperty: an Attribute whose value is a time under one of three keys - `dateTimeValue`,
`dateValue`, `timeValue` - kept as an int64 of nanoseconds, compared as a time by `q` and ordered as one by `orderBy`
([TemporalProperty](temporal-property.md)). Agreed in ETSI, not in TS 104-175 yet. Off: the broker does not add
the three keys and the type to the core terms at startup - `"type": "TemporalProperty"` is answered 400 (no
NGSI-LD Attribute type, as a ServiceDescription without `SERVICE_EXECUTION`), and a concise `{"dateTimeValue": ...}`
is a Property whose value is that object. Size: +56 bytes on the broker, the plugins equal to 8 bytes - the code
is in corNgsild, the same in either build (release build, C17, 2026-12-09).

#### `COR_PROTOCOL`

cor://, the binary NGSI-LD protocol: a listener next to HTTP (`--corPort`), and forwarding to a
registration whose endpoint is `cor://` ([cor-protocol.md](cor-protocol.md)). Off: no `--corPort`; a cor://
registration is not forwarded to (`NGSILD-Warning: 299`, the scheme not supported); [corRest](https://github.com/SEAMWARE-cor/corRest) is built
without its cor:// server and client. The cor format stays - corDB's log is written in it. Set with
`COR_WITH_COR_PROTOCOL=0` (`make`) or `--features COR_PROTOCOL=OFF` (`coraine-build`), not as a cmake `-D`
alone. Size: -24 KiB.

#### `TRANSPORTS`

Transport plugins - the API over another protocol (`--transports`; `ws.so`, WebSocket). Off: no
`--transports`, `ws.so` not built. Size: -38 KiB.

#### `HA_RUNS`

Under `--high-availability` (any channel), the beat of each instance's run in the shared database every 10 s, and
the WebSocket subscriptions of a run with no beat for 60 s deleted by the instances alive
([High Availability](high-availability.md#websocket-subscriptions-of-an-instance-gone)). Off: no beats; the
WebSocket subscriptions of an instance killed stay. Off by itself when `TRANSPORTS` is. Size: -3,545 bytes
(release build).

#### `HA_PEERS`

`--high-availability peers`: the broker that writes a subscription, registration or @context pushes it to
the other brokers of the group over cor:// and answers once they have it; the group in the MongoDB
collection `haMembers` ([High Availability](high-availability.md#the-peers-channel)). Off: `-ha peers` is
refused ("not in this build"), no `--haAckTimeout`, the routes `/ngsi-ld/ex/v1/ha/*` answer 501;
`-ha mongo` stays. Off by itself when `COR_PROTOCOL` or `MONGOC` is. Size: -17,873 bytes of `.text` and
-38,048 of `.bss` (the group's table) in the broker, -3,897 bytes in `mongoc.so` (release build, 2026-12-22).

#### `SSE`

Server-Sent Events - a subscription on the endpoint `urn:ngsi-ld:self` made on its own event stream, the
`201` to its `POST` ([Server-Sent Events](sse.md)). Off: no `--sseStreams`; a subscription on `urn:ngsi-ld:self`
is a 400 ("this broker serves no event streams"). Size: -9,505 bytes (release build); corRest's response stream and [corNgsild](https://github.com/SEAMWARE-cor/corNgsild)'s
endpoint stay - their own `COR_WITH_STREAM` and `COR_WITH_EVENT_STREAM`, about 1.7 KiB each.

#### `ADMIN_API`

The admin API plugin (`admin.so`). Off: not built; `METRICS` goes with it. Size: -40 KiB.

#### `METRICS`

Prometheus metrics (`/admin/metrics`, `/metrics`). Off: none. Size: -17 KiB.

#### `HEALTH`

The health port (`--healthPort`): `/live`, `/ready` and a report, on a thread of its own, and the store
plugins' `ping`. Off: no `--healthPort`. Size: -8 KiB.

#### `MONGOC`

The mongoc store plugin: as [Store: corDB only](#store-cordb-only).

#### `CORDB`

The corDB store plugins, `corDB.so` and `ramDB.so`, and `--troe ramDB`: as [Store: mongoc only](#store-mongoc-only).
Off: no `--database corDB` or `ramDB`, no `--troe ramDB` or `corDB`. Size: **-2178 KiB**.

#### `Q_PREFILTER`

The `mongoc` plugin's `q` pre-filter: a value term is served by an index on `<attr>.@none.value`, the
attributes with an instance of a datasetId marked in their documents - storage format 2
([q and the mongoc indexes](installation.md#q-and-the-mongoc-indexes)). Off: every `q` value term reads
the collection; no mark is written, and the plugin writes storage format 1 and refuses a database in
format 2. Size: 3,976 bytes of `mongoc.so` (release build); the broker itself is the same.

#### `DB_INDEXES`

Declared indexes: the store plugin's `--dbValueIndexes` (`mongoc`, `corDB`) and the admin API's `/admin/indexes`
([Declared indexes](installation.md#declared-indexes)). Off: no `--dbValueIndexes`; `/admin/indexes` answers 501. `mongoc`'s
are left out when `Q_PREFILTER` is. Size: 16,029 bytes of `mongoc.so` and 4,300 of `admin.so` (release build); the
broker itself is the same. `corDB.so`, built in its own repository
(`make COR_FEATURE_DB_INDEXES=0`): 23,616 bytes.

#### `MIGRATE`

`coraine-import`: another broker's database written into coraine's stores
([migration.md](migration.md)). Off: not built; the broker carries no import code either way. Size:
-1.3 MiB.

### ⚠️ Building a stripped-down broker is at your own risk

Every `COR_FEATURE_*` option can be set to `OFF` and most of them will build.
That is not the same as most of them working. Below is what each one actually
does today, measured by building the broker fourteen times with one feature off
at a time and comparing the result against a full build.

**These remove code from the broker and are covered by the test suite:**

| flag | `.text` removed | endpoints affected |
|---|---|---|
| `COR_FEATURE_REGISTRATIONS=OFF` | 23,936 bytes | 15 routes answer 501 |
| `COR_FEATURE_SUBSCRIPTIONS=OFF` | 18,880 bytes | 7 routes answer 501 |
| `COR_FEATURE_TRANSPORTS=OFF` | 11,348 bytes, and `ws.so` is not built | no `--transports`; `GET /ngsi-ld/ex/v1/ws` is no upgrade |
| `COR_FEATURE_HA_RUNS=OFF` | 3,545 bytes (release build) | no beats under `--high-availability`: the WebSocket subscriptions of an instance killed stay |
| `COR_FEATURE_HA_PEERS=OFF` | 17,873 bytes, and 3,897 in `mongoc.so` (release build) | no `--high-availability peers`, no `--haAckTimeout`; `/ngsi-ld/ex/v1/ha/*` answer 501 |
| `COR_FEATURE_AUTH=OFF` | 6,313 bytes (release build), and `fdsc.so` is not built | no `--auth` - every request is let in ([Authorization](authorization.md)) |
| `COR_FEATURE_POLICY_API=OFF` | 6,528 bytes (release build) | no `--policyApiPort` - the broker serves no `/policy` API ([Authorization § 7](authorization.md#7-the-policy-api---the-broker-as-its-own-pap)) |
| `COR_FEATURE_SERVICE_EXECUTION=OFF` | 77,410 bytes | 17 routes answer 501 |
| `COR_FEATURE_SNAPSHOT_WRITE=OFF` | 568 bytes | a write naming a Snapshot (`NGSILD-Snapshot`) answers 422 - snapshots are read-only |
| `COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS=OFF` | 1,491 bytes | `/subscriptions` naming a Snapshot (`NGSILD-Snapshot`) answers 422 for a write; a read lists the live tenant's. Off by itself when `SUBSCRIPTIONS` or `SNAPSHOT_WRITE` is |
| `COR_FEATURE_HEALTH=OFF` | 5,312 bytes (and 432 from `mongoc.so`, 782 from `timescale.so`) | no `--healthPort` - the health port, its pingers and the `ping` of the `mongoc` and `timescale` plugins are not built |
| `COR_FEATURE_RESPONSE_BUDGET=OFF` | 5,056 bytes (and 256 from `mongoc.so`, 1,472 from `timescale.so`; release build. `corDB.so`, built in its own repository, keeps its counting, which nothing then turns on) | no `--maxResponseSize` - no byte budget on an entity query, a temporal query or the forwarded part of a distributed one ([Response size](installation.md#response-size)) |
| `COR_FEATURE_Q_PREFILTER=OFF` | 3,976 bytes of `mongoc.so` (release build); the broker 0 | no `q` pre-filter - a `q` value term reads the whole collection; storage format 1 ([q and the mongoc indexes](installation.md#q-and-the-mongoc-indexes)) |
| `COR_FEATURE_DB_INDEXES=OFF` | 16,029 bytes of `mongoc.so`, 4,300 of `admin.so`, 23,616 of `corDB.so` (release build); the broker 0 | no declared indexes - no `--dbValueIndexes`, `/admin/indexes` answers 501 ([Declared indexes](installation.md#declared-indexes)) |
| `COR_FEATURE_AUTO_ENTITY_MAP=OFF` | 3,680 bytes (release build) | no automatic EntityMaps and no `--autoEntityMaps` - a query paginated past its first page is paged by `offset` / `limit`, locally and forwarded; a map only when a client asks for one (`--entityMapMemory` still caps those) ([EntityMaps](installation.md#entitymaps)) |
| `COR_FEATURE_TEMPORAL_ENTITY_MAP=OFF` | 11,392 bytes (release build) | no `/ngsi-ld/v1/temporal/entityMaps` - the routes are not built; Query Temporal refuses `entityMap` and `splitEntities` ([EntityMaps](installation.md#the-entitymap-of-a-temporal-query)) |
| `COR_WITH_GEOQ=0` (`GEOQ`) | in `mongoc.so`, `corDB.so` and `ramDB.so` 33 KiB stripped, and GEOS: libgeos_c and libgeos are not loaded (3.17 MiB); the broker grows 8 KiB (its refusals) | no geo-queries - `georel`, a `geoQ` in a query body, a subscription or a Service Execution object, ordering by distance are answered 501; corDB accepts any polygon |
| `COR_FEATURE_DATA_CHANNELS=OFF` | 14,720 bytes (release build) | no DataChannels - a bridge's `dataChannels` section in `--bridgeConfig` is warned about and ignored, `GET /ngsi-ld/ex/v1/dataChannels` answers 501 ([DataChannels](bridge-channels.md#datachannels)) |
| `COR_FEATURE_ASSET_CHANNELS=OFF` | 22,063 bytes (release build) | no AssetChannels - a bridge's `assetChannels` section in `--bridgeConfig` is warned about and ignored, `GET /ngsi-ld/ex/v1/assetChannels` answers 501 ([AssetChannels](asset-channels.md)) |
| `COR_FEATURE_ASSET_CHANNEL_SERVICES=OFF` | 7,751 bytes (release build) | an AssetChannel's operations are not registered as services - a Service Registration of one is made by hand ([AssetChannels § 4](asset-channels.md#4-operations-and-methods-service-execution)) |
| `COR_FEATURE_CHANNEL_STATUS_IN=OFF` | 576 bytes (release build) | `BridgeBroker.channelStatusIn` is NULL: a bridge plugin cannot set a Channel's status and statusReason after `channelAddInfo`; a refused Channel shows the broker's own reason |
| `COR_FEATURE_CHANNEL_WRITE_BACK=OFF` | 25,048 bytes (release build) | no write-back - a DataChannel or an AssetChannel with `"channelDirection": "both"` is warned about and skipped |
| `COR_FEATURE_ADMIN_CONFIG=OFF` | 1,528 bytes (release build) | `GET /admin/config` answers 501 |
| `COR_FEATURE_LOG_LINES=OFF` | `adminLogLines.c` is not built (`admin.so`), and the broker has no `--logLines`; corLog's ring stays, unused | no log kept in memory - `/admin/log/lines` answers 501 |
| `COR_FEATURE_LOG_TRIM=OFF` | `src/lib/logTrim` and `adminLogTrim.c` (`admin.so`) are not built, zlib is not linked, and the broker has no `--logTrimAt`, `--logTrimTo`, `--logTrimKeep`, `--logTrimKeepFor` | the log file is never trimmed - `/admin/log` has no `"file"` and `"trim"`, its trim parameters, `/admin/log/trim` and `/admin/log/trimmed` answer 501 |
| `COR_FEATURE_PROBES=OFF` | 368 bytes of the broker, 1,650 of `admin.so`, 219 of `timescale.so` (release build) | no probes - `PROBE_SET` is nothing, `/admin/probes` answers 501; a test that reads one is not run (`REQUIRE_FEATURE: PROBES`) |
| `COR_FEATURE_BRIDGE_INVENTORY=OFF` | 1,361 bytes (release build) | `GET /admin/bridges/{bridge}/inventory` answers 501; a bridge's `inventory` is never called |
| `COR_FEATURE_BRIDGE_HTTP_LISTEN=OFF` | 43,616 bytes (release build, libmicrohttpd: corHttp is not linked) | `BridgeBroker.httpListen` is NULL: the broker serves no port for a bridge plugin |
| `COR_FEATURE_CHANNEL_CHECKS=OFF` | 5,821 bytes (release build, AssetChannels on) | no payload check - a bridge's `payloadCheck` is never called, every client write to a mapped attribute goes on to the transport and the store as before ([the payload check](bridge-channels.md#the-payload-check)) |
| `COR_FEATURE_CHANNEL_CRUD=OFF` | 45,056 bytes (release build, stripped) | no Channel, DataChannel and AssetChannel CRUD - `POST`, `PATCH` and `DELETE /ngsi-ld/ex/v1/channels`, `/dataChannels` and `/assetChannels` answer 501, no stored Channel, DataChannel or AssetChannel is loaded at start ([creating, changing and deleting Channels](bridge-channels.md#creating-changing-and-deleting-channels)) |
| `COR_FEATURE_BRIDGE_CRUD=OFF` | 16,384 bytes (release build, stripped) | no Bridge CRUD - `POST`, `PATCH` and `DELETE /ngsi-ld/ex/v1/bridges` answer 501, no stored Bridge is loaded at start, each plugin has its own Bridge only ([creating, changing and deleting Bridges](bridge-channels.md#creating-changing-and-deleting-bridges)) |
| `COR_FEATURE_TROE_CORDB=OFF` | 20,664 bytes - 16,568 from `corDB.so`, built without its TRoE part (`COR_WITH_TROE_CORDB=0`), 4,096 from the broker (release build) | no `--troe corDB` - corDB keeps no history ([Temporal: corDB](#temporal-cordb)) |
| `COR_FEATURE_TROE_TIMESCALE=OFF` | 143,832 bytes, and the 2.18 MiB of libraries only `timescale.so` loads (libpq, Kerberos, LDAP) | `timescale.so` is not built: no `--troe timescale` ([Temporal: TimescaleDB](#temporal-timescaledb)) |
| `COR_FEATURE_TROE_MONGOC=OFF` | 94,336 bytes (release build, stripped), no library | the TRoE `mongoc.so` is not built: no `--troe mongoc` ([Temporal: MongoDB](#temporal-mongodb)) |

**These drop a plugin**, which is nearly the whole of their effect — the broker is a plugin loader and it
simply has fewer to load; a store left out also changes the broker's `--database` default and what it
refuses:

| flag | effect |
|---|---|
| `COR_FEATURE_MONGOC=OFF` | `mongoc.so` is not built; the broker runs `--database corDB` by default, and refuses `--database mongoc` |
| `COR_WITH_CORDB=0` (`COR_FEATURE_CORDB=OFF`) | `corDB.so`, `ramDB.so` and the TRoE `ramDB.so` are not built (the corDB repository is left out); the broker refuses `--database corDB`, `ramDB` and `--troe ramDB` ([Store: mongoc only](#store-mongoc-only)) |
| `COR_FEATURE_ADMIN_API=OFF` | `admin.so` is not built |

**This one leaves the broker unchanged and drops a program:**

| flag | effect |
|---|---|
| `COR_FEATURE_MIGRATE=OFF` | `coraine-import` is not built ([migration.md](migration.md)) - the broker carries no import code either way |

**Every switch builds**, turned from its default alone: the nightly's `switches` job builds each
(`.github/scripts/every-switch.sh`) and checks that `--version` says so, then runs each test marked
`SKIP_FEATURE` on the tree of its switch (`test/funcTests/tools/notInThisBuild.sh`; a test of two switches gets a tree
of its own). `CONTEXT_HOSTING=OFF`: its 4 routes answer 501
(`jsonld_contexts_not_in_this_build`); `METRICS=OFF`: no `/admin/metrics`, `/metrics`.

**What to check.** After any reduced build, ask the binary what it thinks it is
rather than assuming the flag took:

```console
$ coraine --version          # before it even starts
$ curl localhost:1026/build  # features, plugins built vs loaded, runtime
```

and remember that a `false` in that list means *the flag was set*, not
*the code is gone* — for the nine above they are different statements.

**If you hit trouble**, please open an issue at
[github.com/SEAMWARE/coraine/issues](https://github.com/SEAMWARE/coraine/issues)
saying which flags you set and what happened, and paste the `GET /build`
output. Reduced builds are a direction this project is committed to, and the
combinations nobody has tried are exactly the ones worth hearing about.

### Choosing the HTTP server

```console
cmake -DCOR_HTTP_SERVER=mhd        # libmicrohttpd (the default)
cmake -DCOR_HTTP_SERVER=builtin    # corHttp, no external HTTP dependency
cmake -DCOR_HTTP_SERVER=both       # the two, the broker running one: --httpServer mhd|builtin
```

From a package: `coraine-build --http-server builtin|both` (`--pgo` / `--tune` not with `both`: their
training runs one server). With `builtin`, `POLICY_API` is off: its port is a second listener, and
corHttp has one.

**Both** (`COR_HTTP_SERVER=both`): the broker carries the two and runs the one `--httpServer` names
(`CORAINE_HTTPSERVER`), libmicrohttpd by default ([The HTTP server](installation.md#the-http-server)). It
links libmicrohttpd and corHttp. In corRest each backend file then defines its functions under its own
suffix (`corRestBackendStartMhd`, `corRestBackendStartBuiltin`) and fills a table of them; corRest and the
broker call through the table `corRestBackendSelect` chose at start (`corRestBackendTable.h`) - one
indirect call per request phase. A build with one server calls its functions directly. The switches that
need libmicrohttpd (`POLICY_API`) are in a `both` build, and the broker refuses to start one of them, or
`--https`, on the built-in server.

Not a `COR_FEATURE_*` boolean, because those answer "is this feature in the
build" and the HTTP server is always in it — what varies is which one. The value
reaches CMake **and** corRest's own make (the HTTP server lives in corRest,
which builds with plain make and knows nothing of CMake options), and it decides
whether `libmicrohttpd` is on the link line at all, so `ldd coraine` is the
check that it took. A running broker reports the one it runs as `build.httpServer` on
`GET /build`, and the ones it is built with as `build.httpServers`.

`builtin` selects **corHttp**, a sibling repo: an HTTP/1.1 server on
edge-triggered epoll loops, depending on nothing but [corAlloc](https://github.com/SEAMWARE-cor/corAlloc) and libc. A request
runs on the loop that read it - inline, or as a coroutine when it can wait
([Coroutines](coroutines.md)) - and the wire format it emits is byte-for-byte the
one libmicrohttpd produced, because several hundred functional tests compare
captured responses line by line.

It runs **several loops sharing one port**: loop 0 accepts every connection and
deals them out in turn, through each loop's own queue (`corHttpAcceptShare`) - the
kernel's own `SO_REUSEPORT` hash splits a handful of connections unevenly.
`--httpLoops` sets how many; the default, `0`, means one per core capped at four. Capped, because
past four the box saturates and the extra throughput is paid for in tail latency
— on 8 cores, eight loops bought 16% over four and made p99 seven times worse.
Per-core, because four loops on a single core are four loops competing for it,
which measures slower than one. `--httpLoops` is accepted on a libmicrohttpd
build too, and ignored there: that server has a thread per connection and no
loop of ours to multiply, and a deployment should not have to know which server
its binary carries in order to write a command line.

Two things it does not do, and both are deliberate rather than pending:

- **No TLS server.** The broker never serves HTTPS (it is put behind a proxy
  that does), so this costs exactly one thing: the test notification receiver
  `corTestClient` cannot serve HTTPS either, and the one functional test that needs
  that carries `REQUIRE_HTTPSERVER: mhd`.
- **No HTTP pipelining.** A second request arriving in the same packet as the
  first is dropped rather than answered. No client in use here pipelines — curl
  does not, and neither browsers nor the ETSI suite's HTTP library do — and
  supporting it properly means driving the event loop from the response side.

**Both servers are tested, but not in the same place.** A pull request builds and
tests one of them — `mhd`, the default, and `builtin` on the corDB shards — because doubling a two-minute check to
answer a question that changes once a month is the wrong trade; a `both` build runs the `httpserver`-tagged
tests on every pull request (the `http-both` shard). The **nightly**
crosses its valgrind matrix and its ETSI job with `COR_HTTP_SERVER`, so `builtin`
gets the whole functional suite under valgrind and the whole conformance suite,
every night that something merged.

Why bother: `libmicrohttpd` is ~180 kB of mapped code, about 21% on top of the
broker's own, for a library coraine uses 32 of the 81 exported symbols of — and
it is the last third-party runtime dependency besides libc and OpenSSL once the
optional features are compiled out. It is also a tarball fetched from
ftp.gnu.org and built from source.

**Which libmicrohttpd.** The images and CI build **1.0.10** with [corLibs](https://github.com/SEAMWARE-cor/corLibs)'
`tools/mhd/mhdBuild.sh` - the CI image, the published image (`docker/vendor-libs.sh`
stages the directory) and the bare runners (`.github/scripts/ci-env.sh`). It
accepts a release tarball only with the SHA-256 pinned in the script (each pin
taken from a tarball whose GPG signature was checked), and applies the patches in
`tools/mhd/patches/<version>/`. On a workstation:

```console
~/git/corLibs/tools/mhd/mhdBuild.sh --sudo                 # /usr/local, with TLS (the https tests need it)
~/git/corLibs/tools/mhd/mhdBuild.sh --sudo -- --disable-https
```

A distribution's `libmicrohttpd-dev` builds and runs coraine as well; 1.0.4 and
1.0.5 fixed HTTP request smuggling (CWE-444), so a release before 1.0.5 is not one
to put behind a gateway.

### `COR_OPTIMIZE`

```console
make release COR_OPTIMIZE=speed    # the default
make release COR_OPTIMIZE=size     # RAM before throughput: small hardware, low request rates
```

From a package: `coraine-build --optimize size`. One or the other; `coraine --version` prints
`optimize: speed|size`, and a running broker reports it as `build.optimize` on `GET /build`. A size build
changes one default:

| | speed | size |
|---|---|---|
| malloc arenas | glibc's default: one per thread, up to 8 per CPU | one for the process (`MALLOC_ARENA_MAX`, when set, still decides) |

The worker pool (`--connectionPoolSize 0`) is the same in both: one worker per CPU for a store that never
waits, 32 otherwise.

**What it saves.** glibc gives each thread an arena of its own, and an arena keeps the peak of the
largest request its thread ran: about 5.5 MB after a 1000-entity batch create. With mongoc and 32 workers
(each with a libmicrohttpd thread beside it: 69 threads) that is 32 such peaks. The RSS of the broker
alone - the store is another process - on 4 cores (`taskset -c 0-3`: four physical cores, one thread of each), release build, 100 000 entities
created in batches of 1000, then 100 pages of 1000 entities read:

| mongoc | idle | 1 000 | 10 000 | 100 000 | after the reads |
|---|---|---|---|---|---|
| speed | 21 MB | 23 MB | 65 MB | 198 MB | 198 MB |
| size | 21 MB | 22 MB | 27 MB | 27 MB | 28 MB |
| size, `--connectionPoolSize 4` | 20 MB | 21 MB | 26 MB | 26 MB | 26 MB |

The speed figure levels off rather than growing with the entities: another 100 000 added 1.5 MB. With
corDB the entities are in the broker's own memory:

| corDB | idle | 1 000 | 10 000 | 100 000 | after the reads |
|---|---|---|---|---|---|
| speed | 13 MB | 15 MB | 40 MB | 182 MB | 189 MB |
| size | 13 MB | 15 MB | 32 MB | 173 MB | 175 MB |

Of a size build's 21 MB idle with mongoc, 16 MB is shared libraries: libcrypto and libssl 5 MB, libc 2 MB,
the broker 1.5 MB, libstdc++ 1.5 MB and GEOS 1.1 MB (`COR_WITH_GEOQ=0` removes both), the GnuTLS libraries
libmicrohttpd links about 3 MB (`COR_HTTP_SERVER=builtin`, or libmicrohttpd built `--disable-https`),
libmongoc 1 MB and the Kerberos / SASL libraries it links 1.2 MB.

**What it costs.** One arena is one lock for every thread's malloc. `test/perf/perfRun.sh`, release build,
the broker on 4 cores (`PERF_BROKER_CORES=4`), MongoDB 8.2 on the same host; two runs of each build in the
order speed, size, size, speed, requests per second, the mean of the two:

| | mongoc speed | mongoc size | | corDB speed | corDB size | |
|---|---|---|---|---|---|---|
| query_c50 | 19 576 | 19 106 | -2.4 % | 41 566 | 41 380 | -0.4 % |
| query_l100_c50 | 4 637 | 5 812 | +25.4 % | 9 218 | 9 147 | -0.8 % |
| retrieve_c50 | 56 108 | 56 460 | +0.6 % | 316 745 | 310 627 | -1.9 % |
| patch_c50 | 21 038 | 21 044 | 0.0 % | 235 942 | 234 350 | -0.7 % |
| patch_c1 | 3 529 | 3 632 | +2.9 % | 39 126 | 39 210 | +0.2 % |
| create_c50 | 49 886 | 48 686 | -2.4 % | 203 090 | 168 364 | -17.1 % |
| create_c1 | 7 580 | 7 324 | -3.4 % | 32 092 | 32 024 | -0.2 % |
| merge_c50 | 26 272 | 26 028 | -0.9 % | 136 962 | 136 967 | 0.0 % |
| delete_c50 | 31 765 | 31 386 | -1.2 % | 275 404 | 269 690 | -2.1 % |
| batch20_c50 | 1 634 | 1 632 | -0.2 % | 33 087 | 29 965 | -9.4 % |
| batch20create_c50 | 6 072 | 6 024 | -0.8 % | 31 830 | 30 696 | -3.6 % |
| batch20delete_c50 | 3 187 | 3 190 | +0.1 % | 89 170 | 61 073 | -31.5 % |
| patch_subs_c50 | 17 539 | 17 586 | +0.3 % | 70 016 | 64 413 | -8.0 % |
| patch_manysubs_c50 | 16 836 | 16 822 | -0.1 % | 65 412 | 64 718 | -1.1 % |
| patch_10subs_c50 | 8 738 | 8 847 | +1.2 % | 9 954 | 10 142 | +1.9 % |
| big_r1_l20_o1000_c50 | 1 466 | 1 481 | +1.0 % | 29 412 | 29 299 | -0.4 % |
| big_create_c50 | 47 260 | 46 936 | -0.7 % | 196 640 | 162 808 | -17.2 % |

The two runs of a build differ by up to 8 % (query_c50 and the 20-entity queries on the larger store) and
mostly by less than 3 %.

**A worker per CPU too.** With mongoc, `--connectionPoolSize 4` on the 4 cores saves another 1.5 MB after
100 000 entities (the third mongoc row above), and each request at 50 connections then waits for one of 4
workers while MongoDB answers: query_c50 11 531, retrieve_c50 37 166, patch_c50 12 098, create_c50
29 609, delete_c50 17 788 (-34 to -46 % against speed); at one connection no difference (patch_c1 3 551,
create_c1 7 684). The broker-heavy requests gain from fewer threads on the 4 cores: big_r1_l20_o1000_c50
4 130 (+182 %), rare_l20_o500_c50 6 191 (+87 %), batch20delete_c50 4 806 (+51 %), batch20create_c50 7 976
(+31 %).

### The optional runtime dependencies

MQTT notifications are the `mqtt.so` bridge plugin: a broker started without
`--bridges mqtt` never maps libmosquitto.
