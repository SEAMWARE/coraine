# Coraine — NGSI-LD Context Broker

A lightweight NGSI-LD context broker written in C, **fully implementing ETSI GS CIM 009
v1.9.1** and passing the official ETSI NGSI-LD conformance test suite with a 100%
success rate.

The aim is to be current with the specification at all times, not current with the last
release of it: anything added to the next draft is implemented as it appears there,
rather than after it is published. A draft can change, and then it is implemented again —
that is the cost of being early, and it is a cost worth paying.

Plugin-driven: storage backends, temporal history and extra API surfaces are all `.so`
plugins chosen at startup.

© Seamware.

---

## Quick start — no external services

The broker ships with its own store (corDB: in memory, kept on disk in `/var/lib/coraine/db`), so a single
container is a complete, working NGSI-LD endpoint. Nothing to install, nothing to connect - the volume keeps
the data beyond the container:

```sh
docker run --rm -p 1026:1026 -v coraine-db:/var/lib/coraine/db quay.io/seamware/coraine:0.11.1 --database corDB
```

```sh
curl localhost:1026/ngsi-ld/v1/types

curl -X POST localhost:1026/ngsi-ld/v1/entities \
     -H 'Content-Type: application/json' \
     -d '{"id":"urn:ngsi-ld:Sensor:1","type":"Sensor",
          "temperature":{"type":"Property","value":21.5}}'

curl localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:Sensor:1
```

Data lives in memory only and is gone when the container stops — usually what you want for
interop testing, since every run starts from a clean state.

## With MongoDB — persistent storage

`mongoc` is the default backend. `--dbHost` defaults to `localhost`, which inside a
container means the container itself, so it has to be pointed at the database:

```sh
docker network create ngsild
docker run -d --name mongo --network ngsild mongo:9.0
docker run -d --name broker --network ngsild -p 1026:1026 \
    quay.io/seamware/coraine:0.11.1 \
        --database mongoc --dbHost mongo --dbName cor
```

## Common options

`--usage` lists everything, including the arguments of whichever plugins are loaded:

```sh
docker run --rm quay.io/seamware/coraine:0.11.1 \
    --database mongoc --apiPlugins admin --usage
```

- `--port` / `-p` — TCP listen port (default 1026)
- `--database` / `-db` — storage plugin: `mongoc` (default) or `corDB`
- `--troe` / `-troe` — temporal history plugin: `none` (default), `corDB`, `timescale`
- `--apiPlugins` / `-api` — extra API plugins, comma-separated; `admin` adds ops endpoints, `ngsiv2` the NGSIv2 API (`/v2/...`, beside NGSI-LD on the same port)
- `--pretty-print` / `-pp` — JSON indentation (0 = compact)
- `--distributed` / `-dist` — enable distributed operations (off by default; see below)
- `--defaultUserContext` / `-duc` — default `@context` URL
- `--corsOrigin` — enable CORS (`__ALL` for any origin)
- `--maxRequestSize` / `-mrs` — max body in MiB (0 = no cap)
- `--dbHost`, `--dbPort`, `--dbName`, `--dbUser`, `--dbPwd`, `--dbURI` — MongoDB connection

The broker runs in the foreground and logs to stdout by default - what the container runtime
collects (`docker logs`). Do not pass `--daemon`: the process that detaches is PID 1, and the
container exits with it.

## Distributed operations

Answering from *other* brokers (Context Source Registrations) is **off by default** —
switch it on with `--distributed`:

```sh
docker run -d --name b1 --network ngsild -p 1026:1026 \
    quay.io/seamware/coraine:0.11.1 --database corDB --distributed
```

Without it, registrations are still stored and discoverable, but nothing is ever
forwarded. Only the broker that forwards needs the flag; the one holding the data
does not.

Two things to know when a forward doesn't happen — federation failures are silent by
design, so a dropped forward looks like `200` with an empty result:

- **The registration's `endpoint` must be resolvable from the broker**, not from your
  shell. Inside a container, `localhost` is that container.

- **`--httpEndpoint`** is the address the broker advertises as its own. It is
  auto-detected from the interfaces, which is fine for loop detection (each container
  gets its own address), but the guess is container-internal — so set it whenever peers
  need to reach *this* broker at a routable address, i.e. for distributed subscriptions
  and the callbacks and `Link` headers it hands out.

Loop detection identifies a broker by its `contextSourceAlias`, derived from that
endpoint's authority. Two brokers that somehow end up with the *same* alias each take
the other for themselves and refuse to forward; `--csourceAlias` sets it explicitly.

To see why a registration was or wasn't forwarded to, run with `-t 227`:

```
urn:ngsi-ld:CSR:b2: MATCH
urn:ngsi-ld:CSR:b2: matched, but NOT forwarded to: loop — its alias 'broker:1026' is our own
```

## Which build am I running?

```sh
curl localhost:1026/ngsi-ld/v1/info/sourceIdentity
```

The response carries the version, the exact git commit and the build timestamp under
`contextSourceExtras` — quote the `gitSha` in any bug report.

## Ops endpoints

With `--apiPlugins admin`, Prometheus metrics are exposed:

```sh
curl localhost:1026/admin/metrics
```

## Healthcheck

The image healthchecks itself against `/ngsi-ld/v1/types`, which needs no parameters and no
data to answer. With the `mongoc` backend that endpoint reads the database, so the container
correctly reports unhealthy when its MongoDB is unreachable.

## Tags

Two kinds, and which you want depends on why you are pinning.

| Tag | Example | Published by |
|---|---|---|
| **Release** — the bare version | `0.4.0` | cutting a release, once per version |
| **Per-merge** — `<version>-<date>-<commit>` | `0.4.0-2026-08-28-f81859a` | every merge to `main` |
| **Debug** — either of the above + `-debug` | `0.4.0-debug`, `0.4.0-2026-08-28-f81859a-debug` | beside every release and per-merge image |

The plain tags are **release** builds: traces are compiled out, and
`--traceLevels` turns on nothing (the broker says so at start). A crash writes a
report to the log - the request and its payload, the command line, the build id
and the stack. The **`-debug`** image of the same tag is the same build with
traces compiled in: the one to reproduce that crash with, or to run with
`--traceLevels`.

**Use the release tag** unless you have a reason not to: it is the version the
[release notes](https://github.com/SEAMWARE/coraine/releases) describe, and it is
written once and never moved. The per-merge tags are for pinning something newer
than the last release, or for identifying exactly which build you ran.

There is deliberately **no `latest`** and no bare-commit tag. A tag that moves
under a running deployment is a version nobody can name afterwards, and a tag
that expires turns a working `docker run` in someone's notes into a
`manifest unknown` months later.

Whichever you pick, the broker can tell you what it is: `GET /version` reports
its own version *and* the resolved commit of every library linked into it, which
is most of the binary by volume.

## The DDS bridge

There is no `coraine-dds` image. There was one for a while, and the reason it
existed was build time rather than size: the eProsima stack is a from-source
build of Fast CDR, Fast DDS, ddspipe and the DDS Enabler, which is eight
minutes nobody should spend on the way to an image.

That build now happens in the **CI image** instead — once, deliberately, every
few months — and the broker image copies the result out of `/opt/dds`. So the
bridge ships in every `coraine`, costs about 21 MiB of libraries, and is loaded
only when a deployment says `--bridges dds`.

It was briefly 76 MB rather than 21 MiB, because `COPY --from=<stage>
/usr/local/lib/libfastdds.so*` dereferences symlinks and wrote each library
once per name. The nightly prints the image size for that reason.

Running it needs two things the image cannot supply for itself — the topic
mapping, which is the deployment's, and `ipc: host`, without which Fast DDS
cannot reach a participant on the same machine over shared memory. Both are in
`docker/docker-compose-dds.yml`.

## The rule engine

`cep.so`, [corCep](https://github.com/SEAMWARE/corCep)'s rules inside the broker, ships in every `coraine` too
(132 KB) and is loaded only on `--bridges cep`:

    docker run ... quay.io/seamware/coraine:<tag> --bridges cep --cep-tenant <tenant>

The image build loads it once, so an image whose plugin does not fit its broker is not published.
