# Building from source

Most people never need this page: the published image runs the broker without a
compiler anywhere in sight — see [Quick start](https://github.com/SEAMWARE/coraine#quick-start).
Build from source when you want to change coraine, to run it somewhere no image
suits, or to compile features out.

This page is how to build and the make targets. The source layout, every build
option - the features that compile out and the state of each, the HTTP server -
are in [the details](building-details.md). How it came about:
[history](history/building.md).

## Fastest path — bootstrap script

If you're starting from scratch, clone the `corLibs` umbrella and run its
`bootstrap.sh`: it clones every dependency as a sibling and
builds the whole lib stack. It works wherever you put it - the layout is derived
from the umbrella's own location, not from a fixed path.

```sh
git clone git@github.com:SEAMWARE-cor/corLibs.git
./corLibs/bootstrap.sh
```

Then:

```sh
cd ~/git/coraine
make di            # debug build + install (binary + plugins → /opt/seamware, /usr/local/bin)
```

## What it links against

coraine links a constellation of sibling repos (the Cor-Libs) plus several
system libraries. The repos must sit as **siblings** under one parent (default
`~/git`), because the build references `../<lib>/lib<lib>.a`.

## Dependency stack

- **Cor-Libs**: [corBase](https://github.com/SEAMWARE-cor/corBase), [corLog](https://github.com/SEAMWARE-cor/corLog), [corAlloc](https://github.com/SEAMWARE-cor/corAlloc), [corArgs](https://github.com/SEAMWARE-cor/corArgs), [corHash](https://github.com/SEAMWARE-cor/corHash), [corTree](https://github.com/SEAMWARE-cor/corTree), [corJson](https://github.com/SEAMWARE-cor/corJson), [corProm](https://github.com/SEAMWARE-cor/corProm), [corRest](https://github.com/SEAMWARE-cor/corRest), [corNgsild](https://github.com/SEAMWARE-cor/corNgsild), [corJsonld](https://github.com/SEAMWARE-cor/corJsonld), [corPlugin](https://github.com/SEAMWARE-cor/corPlugin)
- **umbrella / test runner**: [corLibs](https://github.com/SEAMWARE-cor/corLibs), [corTest](https://github.com/SEAMWARE-cor/corTest)

`make` auto-rebuilds `corRest`/`corNgsild`/`corJsonld` (the broker's `libs` target);
the other libs must already be built (the umbrella or bootstrap handles
that).

## System packages (Debian/Ubuntu)

| Need | Package |
|------|---------|
| HTTP server | `libmicrohttpd-dev` |
| TLS | `libssl-dev` |
| MQTT bridge plugin, `mqtt.so` ([corMqttBridge](https://github.com/SEAMWARE-cor/corMqttBridge)) | `libmosquitto-dev` |
| Kafka bridge plugin, `kafka.so` ([corKafkaBridge](https://github.com/SEAMWARE-cor/corKafkaBridge)), skipped without it | `librdkafka-dev` |
| Geo queries | `libgeos-dev` |
| MongoDB driver (mongoc plugin) | mongo-c **v2** (`mongoc2.pc` via pkg-config) |
| TimescaleDB plugin | `libpq-dev` |
| Toolchain | `cmake build-essential` |

> Don't need Mongo? Build without it: `cmake -DCOR_FEATURE_MONGOC=OFF` - the broker then runs corDB by
> default. Mongo only: `make release COR_WITH_CORDB=0`. The mongo-c v2 driver is the most common build snag.

## Make targets

| Target | Effect |
|--------|--------|
| `make` / `make release` | Release build (`BUILD_RELEASE/`) |
| `make debug` | Debug build (`BUILD_DEBUG/`) |
| `make pgo` | Profile-guided release build (`BUILD_PGO/`): instrumented, trained on `test/perf/pgoTrain.sh`, rebuilt - ~6 min, needs `curl` and `wrk` (and [corLibs](https://github.com/SEAMWARE-cor/corLibs)' `corRequest`, `corTestClient`); +1-10 % per core ([performance](performance.md)) |
| `make install_pgo` | install the `make pgo` / `make tune` build (`BUILD_PGO/`) as `make install` does, with the profile-guided `corDB.so` |
| `make tune WORKLOAD=<file.json>` | `make pgo` trained on your workload, then the allocator and `--dbLockPrefer` measured on it; the result in `tune-result.json` - needs what `make pgo` needs and `python3` ([Extreme performance](extreme-performance.md)) |
| `make i` / `make di` | release/debug **+ install** |
| `make ci` / `make cdi` | clean + the above |
| `make install` | copy broker + plugins → `/usr/local/bin`, `/opt/seamware/plugins`, `/opt/seamware/etc` |
| `make clean` | remove build trees |
| `make test` | run the functional test suite (`corTest`) |
| `make coverage` | coverage report per DB (`coverage-<db>/index.html`) |
| `make coverage-etsi` | full ETSI TP suite coverage (`coverage-etsi/index.html`) |

Install writes to `/opt/seamware/...` and `/usr/local/bin` — run with appropriate
permissions or pre-create the dirs.

Install with brokers running: each file is copied beside the installed one and renamed
over it, never written in place. A running broker keeps the files it started with and
loads the new ones at its next start. (A copy *onto* a plugin a broker has loaded
changes that broker's code under it - it dies of SIGSEGV within seconds.)
`test/install/installUnderRunningBroker.sh` checks it.

## Build options

| | |
|---|---|
| `cmake -DCOR_FEATURE_<X>=OFF` | compile a feature out - not every flag does what it says; [the details](building-details.md#compiling-out-what-you-dont-need) list the state of each |
| `cmake -DCOR_HTTP_SERVER=mhd\|builtin\|both` | the HTTP server: libmicrohttpd (the default), [corHttp](https://github.com/SEAMWARE-cor/corHttp) with no external HTTP dependency, or both - the broker running one, `--httpServer` ([details](building-details.md#choosing-the-http-server)) |
| `make release COR_OPTIMIZE=speed\|size` | what the defaults spend RAM on: throughput (the default), or RAM for small hardware - one malloc arena ([details](building-details.md#cor_optimize)) |
| `make di CMAKE_FEATURES=... BUILD_DEBUG=<dir>` | a reduced tree in a directory of its own, beside the ordinary one |

`coraine --version` and `GET /build` say what a binary carries; check them after any
reduced build rather than assuming the flag took.

## Next

Once it builds, [Testing](testing.md) covers running the suite and measuring
coverage.
