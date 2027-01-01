# coraine

[![FIWARE Core Context Management](https://fiware.github.io/catalogue/badges/chapters/core.svg)](https://www.fiware.org/developers/catalogue/)
[![License badge](https://img.shields.io/github/license/SEAMWARE/coraine.svg)](https://opensource.org/licenses/Apache-2.0)
[![Container badge](https://img.shields.io/badge/quay.io-seamware%2Fcoraine-grey?logo=red%20hat&labelColor=EE0000)](https://quay.io/repository/seamware/coraine)
[![Support badge](https://img.shields.io/badge/support-github%20issues-orange.svg?logo=github)](https://github.com/SEAMWARE/coraine/issues)
[![Stack Overflow badge](https://img.shields.io/badge/tag-fiware-orange.svg?logo=stackoverflow)](https://stackoverflow.com/questions/tagged/fiware)
[![NGSI-LD badge](https://img.shields.io/badge/NGSI-LD-red.svg)](https://www.etsi.org/technical-groups/data/)
<br/>
[![Release badge](https://img.shields.io/github/v/release/SEAMWARE/coraine?label=release)](https://github.com/SEAMWARE/coraine/releases)
[![CI badge](https://github.com/SEAMWARE/coraine/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/SEAMWARE/coraine/actions/workflows/ci.yml)
[![Nightly badge](https://github.com/SEAMWARE/coraine/actions/workflows/nightly.yml/badge.svg?branch=main)](https://github.com/SEAMWARE/coraine/actions/workflows/nightly.yml)
[![Documentation badge](https://img.shields.io/readthedocs/coraine.svg)](https://coraine.readthedocs.io/en/latest/?badge=latest)
[![OpenSSF Best Practices](https://www.bestpractices.dev/projects/18383/badge)](https://www.bestpractices.dev/projects/18383)
![Status](https://fiware.github.io/catalogue/badges/statuses/status-incubating.svg)

A lightweight **NGSI-LD Context Broker** written in C, **fully implementing ETSI GS
CIM 009 v1.9.1** and passing the official **ETSI NGSI-LD conformance test suite
with a 100% success rate**.<sup>\*</sup>

coraine is small, fast, and — most importantly — **plugin-driven**. Loaded at
startup as shared libraries:

- **storage backends** — where the current state lives
- **temporal history** — the temporal evolution of entities (TRoE)
- **extra API surfaces** — ops/admin endpoints beyond NGSI-LD
- **outbound transports** — REST/HTTP always, other protocols next (the *bridge* seam)

The core broker speaks NGSI-LD; the plugins decide *where data lives*, *what extra
endpoints exist* and *how the broker talks to the world*.

- **Product version:** 0.12 (0.12.2, 2027-01-01) — see the [release notes](https://github.com/SEAMWARE/coraine/releases)
  and the [changelog](CHANGELOG.md)
- **Spec:** ETSI GS CIM 009 v1.9.1 (NGSI-LD) — fully implemented
- **Language / build:** C, CMake (wrapped by a convenience `makefile`)
- **License:** [Apache License 2.0](LICENSE) — Copyright 2026 Seamware

This project is part of [FIWARE](https://www.fiware.org/). For more information check
the FIWARE Catalogue entry for
[Core Context Management](https://github.com/FIWARE/catalogue/tree/master/core).

Questions, bugs and feature requests all belong in
[GitHub issues](https://github.com/SEAMWARE/coraine/issues) — that is where the
maintainers are. General FIWARE questions also reach people under the
[`fiware`](https://stackoverflow.com/questions/tagged/fiware) tag on Stack
Overflow.

> <sup>\*</sup> **On that 100%:** the conformance runs use a *corrected fork* of
> the ETSI test suite. The changes are test-side fixes — the suite has bugs of its
> own and parts of it simply don't run as published — never relaxations of what
> the broker must do. The fixes are filed upstream with ETSI, as merge requests for
> the suite's maintainers to review. Until they are merged, the 100% is against the
> corrected suite, not the published one: 1106 of 1106 test cases, on MongoDB +
> TimescaleDB and on `corDB` (2026-10-07).

---

## Table of contents

- [Quick start](#quick-start) ← **start here**
  - [Install with apt](#install-with-apt) - Ubuntu and Debian, amd64 and arm64
- [c³ - the coraine Control Center](#c---the-coraine-control-center) - compile, connect, view, map
- [Footprint and speed](#footprint-and-speed)
- [Plugin architecture](#plugin-architecture)
- [Running](#running)
- [API walkthrough](#api-walkthrough)
- [Documentation](#documentation)
- [Roadmap](#roadmap)
- [Quality assurance](#quality-assurance)
- [Training](#training)
- [Contributing](#contributing)
- [License](#license)

---

## Quick start

A published image, its own store (corDB), no external services. One command, and the
broker answers NGSI-LD on port 1026 (or install the Debian package - [Install with apt](#install-with-apt)):

```sh
docker run --rm -p 1026:1026 -v coraine-db:/var/lib/coraine/db \
    quay.io/seamware/coraine:0.12.2 --database corDB
```

Then, from another terminal — create an entity and read it back:

```sh
curl -X POST localhost:1026/ngsi-ld/v1/entities \
     -H 'Content-Type: application/json' \
     -d '{
           "id":   "urn:ngsi-ld:Sensor:1",
           "type": "Sensor",
           "temperature": { "type": "Property", "value": 21.5 }
         }'
# 201 Created

curl localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:Sensor:1
# {"id":"urn:ngsi-ld:Sensor:1","type":"Sensor",
#  "temperature":{"type":"Property","value":21.5}}
```

That is the whole broker — `corDB` keeps entities in the broker's memory and on disk,
in `/var/lib/coraine/db` (the volume keeps them beyond the container), so nothing else
has to be installed or configured. `--database mongoc --dbHost <host>` puts them in
MongoDB instead; see [Running](#running).

Building it yourself instead — the dependency stack, the system packages, the make
targets — is [Building from source](doc/building.md).

**Images are at [quay.io/seamware/coraine](https://quay.io/repository/seamware/coraine)**,
tagged `<version>-<date>-<commit>` — one immutable tag per merge to `main`, never
expiring. There is deliberately **no `latest`**: a tag that moves under a running
deployment is a version nobody can name afterwards. Pick the newest from the tag
list, or pin the one you tested.

The one moving tag is **`testing`** (and `testing-debug`): the newest merge to `main`, for
test setups that pull again after a fix. It is not meant for a deployment.

The images are **multi-arch: linux/amd64 and linux/arm64** (from
`0.4.0-2026-10-08-e8bd0edc` on) — the same tag pulls the image for the machine it
runs on. `<tag>-amd64` and `<tag>-arm64` pin one architecture. The arm64 image is
built without the DDS bridge.

### Install with apt

Debian packages for **Ubuntu 26.04**, **Ubuntu 24.04 LTS** and **Debian 13 (trixie)**, on **amd64** and
**arm64**, from the signed apt repository **https://seamware.github.io/apt**:

```sh
curl -fsSL https://seamware.github.io/apt/coraine.gpg | sudo tee /usr/share/keyrings/coraine.gpg > /dev/null
echo "deb [signed-by=/usr/share/keyrings/coraine.gpg] https://seamware.github.io/apt $(. /etc/os-release; echo $VERSION_CODENAME) main" \
  | sudo tee /etc/apt/sources.list.d/coraine.list
sudo apt update && sudo apt install coraine        # or coraine-dev
```

- **`coraine`** - the broker (`/usr/bin/coraine`), `coraine-import`, every plugin but the DDS and CEP bridges, and
  the systemd unit `coraine.service` with its options in `/etc/default/coraine`. The service is installed
  but **not enabled and not started**: the broker listens on every interface and has no authentication of
  its own until it is configured.
- **`coraine-cep`** - corCep's rules engine as the bridge plugin `cep.so` (`coraine --bridges cep`); built
  with the broker of the same version, and `coraine` depends on exactly it - `apt install coraine` brings it.
- **`coraine-dev`** - `coraine-build`, the exact source of the same version and the toolchain to build it:
  a broker of your own, with the features you choose, as a binary or a container image (`--image`) - c³'s
  Compile drives it.

The component `main` holds the releases, `testing` the builds between them. The service, the options
file and installing a `.deb` without the repository are in
[Installation & Administration](doc/installation.md#install-with-apt).

---

## c³ - the coraine Control Center

![c³ Explore: Boston's bike stations and districts, live from a coraine broker, on the map](doc/images/c3-connect-map.jpg)

**c³** is one application for everything around a coraine broker - it runs on your machine and opens
in a browser window of its own:

- **Compile** - a broker built for a deployment: the features compiled in or out, the build's output
  followed live, the builds kept. It drives `coraine-build` from the `coraine-dev` package.
- **Run** - brokers started and stopped, natively or in a container, with the services they need:
  MongoDB, PostgreSQL/TimescaleDB, Mosquitto - and each broker's options and bridges set in a form.
- **Connect and view** - a live connection to a running broker: its entities as boxes and their
  Relationships as arrows (zoom, pan, entities dragged into place, an entity's linked entities and
  neighbourhood); the entities with a GeoProperty on a map - online, or from areas downloaded for use
  offline; and the values changing as they change, over the broker's [WebSocket](doc/websocket.md)
  transport.
- **The mapping tool** - a device's data model onto entities and attributes. For **OPC UA** today: the
  server's nodes browsed as the broker's bridge sees them, and a Variable made an attribute of an entity
  (a Channel) with one click. DDS topics, services and actions, and the CKAN and CSV columns, next.
- **AI assist** - coming soon.

**The complete documentation of c³ is its repository: [SEAMWARE/c3](https://github.com/SEAMWARE/c3).**

---

## Footprint and speed

A broker is an executable, but running one takes more than the executable. What
counts is everything that has to be on the machine before it can answer: the
binary, the plugins it loads, the libraries that were not there before it
arrived, and any other server it needs running. That is what is counted here. A
small `main` on top of large libraries is not a small broker, and quoting the
`main` would be the wrong number.

Four builds, the two axes that change what a coraine process is made of — the
HTTP server (`corHttp`, built in, or the external libmicrohttpd) and the
current-state DB (`corDB`, entities in this process's RAM, or `mongoc`, entities
in a MongoDB server). **Every rate is per core**: the broker is pinned to one
physical core and the load generator kept off it.

| Build | Disk added | RAM idle | RAM · 100 k entities | Start-up | req/s per core | entities/s per core |
|-------|-----------:|---------:|---------------------:|---------:|---------------:|--------------------:|
| `corHttp` + `corDB` | **4.8 MiB** | 17 MiB | 354 MiB | **6.7 ms** | 23 238 | 464 760 |
| `corHttp` + `mongoc` | 11.6 MiB | 24 MiB | 45 MiB *+ mongod* | 13.5 ms | 8 508 | 170 160 |
| libmicrohttpd + `corDB` | 12.6 MiB | **13 MiB** | 358 MiB | 8.2 ms | **23 589** | **471 780** |
| libmicrohttpd + `mongoc` | 19.3 MiB | 20 MiB | 68 MiB *+ mongod* | 15.4 ms | 9 116 | 182 320 |

<sub>AMD Ryzen 9 8940HX laptop, 16 physical cores, Ubuntu 26.04, release build,
`COR_FEATURE_ICU_COLLATION=OFF`. `GET /entities?type=Vehicle&limit=20`, 20
entities per response. **Disk added** counts only what a bare `ubuntu:26.04`
does not already carry (2026-10-21). `mongod` adds 1.02–1.15 GiB resident and cores of its
own; `corDB` adds nothing. Rates: all four 2026-12-16/17 (0.11.0+dev, PGO release, `corDB` on disk with
`--dbDir`, MongoDB 9.0 on the host network, the median of three runs -
[every scenario](doc/performance.md#every-scenario-2026-12-17)); start-up 2026-12-04/05, the RAM columns 2026-09-16. Measured **natively** - in a container see below.</sub>

Six things worth taking from that table:

- **A complete NGSI-LD broker, in-memory store included, is 4.8 MiB of files a
  machine did not already have — and two libraries, both GEOS.** Built with every
  feature switch off but three, it is 1.35 MiB and no library at all
  ([the smallest broker](doc/performance.md#the-smallest-broker)).
  1.66 MiB of the 4.8 is coraine, and the cor libraries are whole-archived into
  that binary, so it is not a `main` calling out to something else: `corNgsild`,
  `corRest`, `corJsonld`, `corTree`, `corAlloc` and the rest are *in* that binary.
- **`--database corDB --dbDir <dir> --troe corDB` needs no other service at all** —
  the store and its temporal history on disk, in the same process. On eight cores
  the history costs a write 6-65 % (PATCH: 123 859/s against 153 363 without it);
  in TimescaleDB it costs coraine + MongoDB 6-80 % (PATCH: 16 044/s against 25 570).
- **The page size is the claim.** 13 991 requests/s per core at `limit=20` is
  **279 820 entities/s per core**; at `limit=1` it is 80 191 of each; at
  `limit=100` it is **307 500 entities/s**. A requests/s figure without the
  response size beside it means nothing.
- **Batching is worth two to four times per entity.** A `PATCH` one at a time
  is 96 935 entities/s per core; twenty per request is 198 580. Creates:
  56 708 against 120 660. Deletes: 119 462 against **468 300** (`corDB` on
  disk, `--dbDir`, 2026-12-04).
- **In a container it depends on the network setup.** With `--net=host` there
  is no measurable difference. With a port mapping (`docker run -p`, the usual
  way) expect **5-15% less**, and up to **30% less for a single client** waiting
  on each answer - the mapped port is one more hop per request.
- **The database is the bill.** One broker core doing writes through MongoDB
  needs **two mongod cores behind it** before MongoDB stops being the limit —
  three cores of machine to do what `corDB` does on one, for a seventh of its
  PATCHes. On eight cores shared by everything a configuration needs, `corDB`
  on disk serves 153 363 PATCH/s and `mongoc` 25 570 (MongoDB 9.0, 2026-12-05).

📊 **[Performance and footprint](doc/performance.md)** has the rest: what is
inside the binary, the smallest build, the per-client latency curve, what MongoDB costs in cores
and RAM, why ICU is off, an open question about `--connectionPoolSize`, and how
every number was measured.

### Compiling out what you don't need

In principle the broker shrinks to exactly the NGSI-LD you deploy: no subscription
engine on a read-only edge node, no registrations, no `datasetId`, no geo, no
tenants, no Mongo. The switches are `COR_FEATURE_*` at build time, which means
**building it yourself** — a published image is compiled with everything on.

⚠ Be warned before planning around it: **the flags are declared, the work behind
them is partly done.** `-DCOR_FEATURE_MONGOC=OFF` and
`-DCOR_FEATURE_ICU_COLLATION=OFF` (the reference build above) genuinely work, and
the subscription and registration engines compile out; several of the
remaining flags are still declarations with no `#ifdef` behind them, and turning
one of those off changes nothing or fails the link.
[Building from source](doc/building-details.md#compiling-out-what-you-dont-need) has the
full list and the honest state of each.

---

## Plugin architecture

> **This is the heart of coraine.** The broker binary holds the NGSI-LD protocol
> logic, the REST layer, the JSON-LD engine and the subscription matcher — and
> **no storage code, no temporal code**. Those, plus any non-NGSI-LD admin/ops
> endpoints, are shared libraries loaded at startup. You pick them on the command
> line; you can write your own without touching the core.

| Category | Selected with | Active at a time | Bundled |
|----------|---------------|------------------|---------|
| **Current-state DB** | `--database` / `-db` | one | `mongoc` (default), `corDB` (on disk, `--dbDir`, default `/var/lib/coraine/db`), `ramDB` (corDB in RAM only - the fastest; a restart starts empty) |
| **History DB (TRoE)** | `--troe` | one | `none` (default), `corDB`, `timescale` |
| **API services** | `--apiPlugins` / `-api` | any number | `admin` |
| **Bridge** (a foreign transport) | `--bridges` | any number | `dds`, `mqtt`, `modbus`, `opcua`, `ckan` (their own repos); `cep` - corCep's rule engine, in process ([doc](doc/cep-plugin.md)); HTTP/HTTPS and `cor://` are built in, not bridges |
| **Transport** (the API over another protocol) | `--transports` | any number | `ws` - WebSocket: the API and its notifications over one connection ([doc](doc/websocket.md)) |
| **Auth** (who sent a request, and may it) | `--auth` | one, or none (every request let in) | `fdsc` - the FIWARE Data Space Connector's access tokens and ODRL policies, decided inside the broker ([doc](doc/authorization.md)) |

**Why that matters, beyond tidiness.** The broker never talks to a database. It talks
to a *driver interface* — `DbDriver.h` for current state, `TroeDriver.h` for history —
and those two headers are the entire contract, function by function, documented
semantics included. So bringing coraine to a store it has never seen is writing one
shared library against a documented header. It is not forking a broker, not patching
a query builder, and not learning NGSI-LD: the protocol, the JSON-LD engine and the
subscription matcher stay in the core, and the driver is only ever asked storage
questions.

Two properties make that practical rather than aspirational. A **NULL function
pointer means "unsupported"**, answered as `501 Not Implemented`, so a new backend can
ship the day it does entity CRUD and grow snapshots, registrations or context
persistence later — `corDB` gained its persistence (`--dbDir`) entirely inside the
plugin, with no change to the broker. And the choice is made **at startup, not at build time**: the same binary runs
on MongoDB in production, in RAM for a test, and on your own store in the field,
because `--database` takes a path as readily as a name.

The full story — where plugins are resolved from, how the loader works, the driver
interfaces, plugin-contributed CLI args, and how to write your own — is in
[`doc/plugin-architecture.md`](doc/plugin-architecture.md).

---

## Running

Default listen port is **1026**. Plugins default to `mongoc` (DB) + `none` (TRoE),
no API plugins.

```sh
# In RAM only (ramDB), pretty JSON, admin API on — zero external services:
coraine --database ramDB --troe none --apiPlugins admin -pp 2

# Default (Mongo) on a custom port:
coraine --port 1027 --database mongoc

# Full plugin help (includes the selected plugins' own args):
coraine --apiPlugins admin --database mongoc --usage
```

Selected common options (`--usage` for the full list):

| Option | Default | Meaning |
|--------|---------|---------|
| `--port` / `-p` | 1026 | TCP listen port |
| `--database` / `-db` | `mongoc` | DB plugin (short name or path) |
| `--troe` / `-troe` | `none` | TRoE plugin (`none` disables history) |
| `--apiPlugins` / `-api` | — | comma-separated API plugins |
| `--daemon` / `-bg` | off | run in the background (detached; needs `--logTo file`) - the broker runs in the foreground by default |
| `--logTo` / `--logDir` | `stdout` / `/var/log/coraine` | where the log goes: `stdout`, `file` (`<logDir>/coraine.log`) or `both` |
| `--pretty-print` / `-pp` | 0 | JSON indent (0 = compact) |
| `--localOnly` / `-local` | off | disable distributed operations |
| `--defaultUserContext` / `-duc` | — | default user `@context`: a URL, or a file - read at start and hosted |
| `--corsOrigin` | — | enable CORS (`__ALL` for any origin) |
| `--maxRequestSize` / `-mrs` | 2 | max body MiB (TS 104-176 § 6.3.2; 0 = no cap) |

---

## API walkthrough

coraine speaks NGSI-LD under `/ngsi-ld/v1`. Start a broker that needs nothing else,
create an entity, and read it back:

```sh
coraine --database ramDB --troe none --apiPlugins admin -pp 2 &

curl -X POST http://localhost:1026/ngsi-ld/v1/entities \
  -H 'Content-Type: application/json' \
  -d '{ "id": "urn:ngsi-ld:Vehicle:A100", "type": "Vehicle",
        "brand": { "type": "Property", "value": "Mercedes" },
        "speed": { "type": "Property", "value": 80 } }'

curl 'http://localhost:1026/ngsi-ld/v1/entities?type=Vehicle&q=speed>50'
```

Queries, the three representations (`normalized`, `concise`, `keyValues`), updates,
subscriptions and notifications are walked through in
[`doc/api-walkthrough.md`](doc/api-walkthrough.md).

### API specification

The API is not ours to define. coraine implements **ETSI GS CIM 009 v1.9.1**, and
the normative definition is the ETSI deliverable itself — restating it here would
only create a second copy to keep in sync, and the one that drifted would be ours.

The machine-readable form is published by ETSI ISG CIM, **and it currently lags
the specification**, which is worth knowing before generating a client from it:

- **OpenAPI 3.0.3, bundled and self-contained** —
  [`full_api.json`](https://forge.etsi.org/rep/cim/NGSI-LD/-/raw/master/spec/updated/generated/full_api.json)
  on ETSI Forge, publicly readable with no account. It declares its version as
  `latest` but was last updated in **April 2022**, so it describes roughly
  v1.7.1–1.8.1 rather than the v1.9.1 implemented here. An ETSI Specialist Task
  Force is producing a current one.
- **The same definition split by resource** —
  [`spec/updated`](https://forge.etsi.org/rep/cim/NGSI-LD/-/tree/master/spec/updated),
  with `ngsi-ld-spec-open-api.json` as the root document.
- **The companion deliverable** — ETSI GS CIM 047, *"Context Information
  Management (CIM); OpenAPI Specification for NGSI-LD API"*.

So for anything added since 1.8.1 — and that includes much of what this broker
implements — the specification document is the authority, not the OpenAPI file.

Where coraine deliberately differs from the specification, or where the
specification is ambiguous and we had to choose, it is written down rather than
left to be discovered: see [`doc/spec-coverage-gaps.md`](doc/spec-coverage-gaps.md).

---

## Documentation

**Rendered and searchable at [coraine.readthedocs.io](https://coraine.readthedocs.io)**,
rebuilt from `main` on every merge. The same pages live under `doc/` in this
repository, which is where to read them offline or alongside a checkout:

| Document | What it covers |
|----------|----------------|
| **Getting started** | |
| [Installation & Administration](doc/installation.md) | dependencies, build, install, every option, the admin API, tenants |
| [API walkthrough](doc/api-walkthrough.md) | the API by example, from create to subscribe |
| [Building from source](doc/building.md) | the dependency stack, system packages, make targets; the source layout and compiling features out in its detail page |
| **Transports** - how a client talks to the broker, besides HTTP | |
| ↳ [WebSocket](doc/websocket.md) | subscriptions and their notifications over one connection - for a web page (`--transports ws`) |
| ↳ [The cor format and cor://](doc/cor-protocol.md) | the binary API - between brokers, and for clients that want it |
| **Bridges** - how the broker reaches devices and other systems | |
| ↳ [Bridges and Channels](doc/bridge-channels.md) | the model: a Channel ties a foreign endpoint to one attribute |
| ↳ [DDS and ROS 2](doc/dds.md) | what coraine does with DDS, and where it differs from Orion-LD |
| ↳ [MQTT](doc/mqtt-bridge.md) | MQTT topics as Channels, and notifications to MQTT |
| ↳ [Kafka](doc/kafka-bridge.md) | Notifications to Kafka topics |
| ↳ [Rules (corCep)](doc/cep-plugin.md) | corCep's rule engine in the broker: its events in process (`inproc://`) |
| ↳ [Modbus](doc/modbus-bridge.md) | Modbus TCP registers as Channels |
| ↳ [OPC UA](https://github.com/SEAMWARE-cor/corOpcuaBridge) | OPC UA Variables as attributes, Methods as Service Executions, the server's node tree as the bridge's inventory (`--bridges opcua`) |
| ↳ [AAS](doc/aas.md) | an Asset Administration Shell server's shells and submodels as AssetChannels, Operations as Service Executions - a prototype ([corAasBridge](https://github.com/SEAMWARE-cor/corAasBridge), `--bridges aas`) |
| ↳ [CKAN](https://github.com/SEAMWARE-cor/corCkanBridge) | a CKAN portal's DataStore resources read into entities, as DataChannels (`--bridges ckan`) |
| ↳ [Speaking to devices directly](doc/device-protocols.md) | reaching devices without an IoT Agent tier, and what that needs |
| ↳ [FIWARE IoT Agents](doc/iot-agents.md) | what they do, how they integrate, and where the boundary sits |
| **Running it** | |
| [Plugin architecture](doc/plugin-architecture.md) | the plugin categories, the loader, the driver interfaces, writing your own |
| [Authorization](doc/authorization.md) | security inside the broker - the auth plugin contract, and `fdsc`: the Data Space Connector's tokens and policies, as the connector decides them (`--auth fdsc`) |
| ↳ [A Cor Data Space Connector](doc/cor-data-space-connector.md) | a proposal: an alternative provider side for the Data Space Connector, on coraine - what is built, what it would gain |
| [High Availability](doc/high-availability.md) | several instances behind a load balancer: requirements, MongoDB privileges, troubleshooting |
| [Scaling out corDB](doc/scaling-out.md) | how much one broker holds, and a broker per group of tenants when that is not enough |
| [100 million requests a second, and HA](doc/extreme-scale.md) | a design: shards on corDB, two brokers each, the routing - not built |
| [Migrating a database to coraine](doc/migration.md) | another broker's data - entities, subscriptions, registrations, history - with its ids and timestamps; Orion-LD today |
| [Performance and footprint](doc/performance.md) | what it costs on disk and in RAM, per-core throughput, and how each number was measured |
| [Coroutines](doc/coroutines.md) | how a request that waits runs without blocking the others |
| **Quality** | |
| [Testing](doc/testing.md) | running the suite, and measuring coverage |
| [Test coverage](doc/coverage.md) | what the suite covers, per DB, and what is left |
| [Functest coverage of the spec](doc/spec-coverage-gaps.md) | every spec statement, and whether a test asserts it |
| **Where it's going** | |
| [Roadmap](doc/roadmap.md) | where coraine is going - short, medium and long term |
| [Ideas](doc/ideas.md) | every idea, planned or only possible, with what there is to say about it |

The full API is the specification itself: **ETSI GS CIM 009 / TS 104 175**, which
coraine implements in full. Every command-line option is listed by
`coraine --usage`, including the options contributed by the plugins you selected.

---

## Roadmap

Next, in roughly this order - each in more detail in the [roadmap](doc/roadmap.md), and every idea,
planned or not, in [Ideas](doc/ideas.md):

- **Service Execution, following GR CIM-055 as it settles** - the status names, the query and discovery
  parameters.
- **Live public transport** - a GTFS-realtime bridge, and buses moving on c³'s map.
- **Finish conditional compilation** - the switches that are declared and remove nothing yet.
- **More build diversity, every night** - ASan + UBSan, clang, Alpine / musl.
- **corDB history: retention and a selector** - history kept for a time or a size, and only what it is
  told to record.
- **More bridges** - Kafka, WebSockets, OPC UA on the Bridge/Channel seam.

---

## Quality assurance

- **Conformance:** the official ETSI NGSI-LD conformance test suite passes, except two test purposes
  that coraine fails on purpose: they expect 404 when an existing entity has none of the attributes
  asked for, and coraine answers 200 (the attributes are a projection, the Entity ID selects the entity).
  They are listed, with the reason, in [`test/etsi/deviations.txt`](test/etsi/deviations.txt).
  See also the note at the top of this file.
- **Functional tests:** 736 tests against MongoDB, 681 against `corDB` (2026-10-02),
  run through `corTest`. A change in behaviour is not finished until a test pins it.
- **Coverage:** measured per DB, run as described in [`doc/testing.md`](doc/testing.md)
  and published in [`doc/coverage.md`](doc/coverage.md),
  along with an estimate of how much of what is left can only be reached by making
  the environment fail.
- **Memory safety:** the harness can run the whole suite with the broker under
  valgrind (`corTest -vt`), failing on definite or indirect leaks and on valgrind
  errors.

The FIWARE GE ratings badges (documentation completeness, responsiveness, FIWARE
testing) are published from the Catalogue once the entry exists; they will be added
here at that point.

---

## Training

| [Documentation](https://coraine.readthedocs.io/) | [FIWARE Academy](https://fiware-academy.readthedocs.io/) | [NGSI-LD Tutorials](https://ngsi-ld-tutorials.readthedocs.io/) | [FIWARE Catalogue](https://www.fiware.org/developers/catalogue/) |
| --- | --- | --- | --- |

The NGSI-LD tutorials apply to coraine unchanged — it implements the same API. The
[step-by-step guide](doc/api-walkthrough.md) in this repository is the shortest path
from a running broker to a working subscription.

---

## Contributing

Contributions are welcome. [`CONTRIBUTING.md`](CONTRIBUTING.md) describes the terms —
including the Individual Contributor License Agreement that every pull request must
carry — how to build and test, and what a good bug report contains. Participation is
governed by the [Code of Conduct](CODE_OF_CONDUCT.md).

C style for the whole stack is one document:
[`STYLE_GUIDE.md`](https://github.com/SEAMWARE-cor/corLibs/blob/main/STYLE_GUIDE.md) in
the `corLibs` umbrella.

The roadmap and the backlog are one page, [`doc/roadmap.md`](doc/roadmap.md): what is next, what is not
built yet, and what is deferred by design.

---

## License

coraine is licensed under the [Apache License 2.0](LICENSE) — Copyright 2026 Seamware.
Every source file carries an `SPDX-License-Identifier`. The people and projects it is
built on are named in [CREDITS.md](CREDITS.md).
