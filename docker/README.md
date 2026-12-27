# coraine in Docker

The image runs the broker with no external service required (`--database corDB`, its own store, kept in
`/var/lib/coraine/db` inside the container - a volume there keeps it beyond the container; `--database ramDB`
for RAM only), or against MongoDB (`--database mongoc`, the default).

## Build

```sh
make docker                    # or: make docker DOCKER_TAG=coraine:mytag
make docker DOCKER_BUILD=debug # the debug flavour - see below
```

Two flavours of the same stack, chosen with `--build-arg BUILD=`:

| `BUILD` | Traces | For |
|---|---|---|
| `release` (default) | compiled out - `--traceLevels` turns on nothing, and says so | deploying |
| `debug` | compiled in | reproducing a crash report from a release image; running with `--traceLevels` |

A release broker that crashes writes a report of what it takes to reproduce it -
the request and its payload, the command line, the build id and the stack - to its
log. The debug image of the same tag is where that report is replayed.

That runs the two steps below. Doing them by hand works too, but the build
aborts with `run ./docker/vendor-libs.sh first` if the staging step is skipped —
the Dockerfile does NOT clone the Cor-Libs.

```sh
./docker/vendor-libs.sh        # exports each Cor-Lib's COMMITTED HEAD -> docker/vendor/
docker build -f docker/Dockerfile \
  --build-arg GIT_SHA=$(git rev-parse --short HEAD) \
  --build-arg BUILD_AT=$(date -u +%Y-%m-%dT%H:%M:%SZ) \
  -t coraine:local .
```

⚠️ `vendor-libs.sh` stages each Cor-Lib's **committed** state, so uncommitted
work in a sibling repo is not in the image. `make docker` warns when the coraine
working tree is dirty for the same reason.

`GIT_SHA` and `BUILD_AT` are stamped into the provenance the broker reports on
`/info/sourceIdentity`. They are passed in because `.git` is not part of the build
context.

## Run

```sh
# Its own store, nothing else needed - the volume keeps the data
docker run --rm -p 1026:1026 -v coraine-db:/var/lib/coraine/db coraine:local --database corDB --apiPlugins admin

# Against MongoDB
docker run --rm -p 1026:1026 coraine:local --database mongoc --dbHost mongo
```

The broker runs as the user `coraine`, **UID and GID 1026**, not root. It owns the three places the broker writes
to in the image: `/var/lib/coraine` (the corDB store, `--dbDir`), `/var/log/coraine` (`--logTo file`) and
`/opt/seamware/etc/dds-types` (the DDS bridge's types). A named volume mounted on one of them is the broker's
when it is new (Docker copies the image directory's owner into an empty volume); a bind mount keeps the host
directory's owner, which UID 1026 has to be able to write to (`sudo chown 1026:1026 <dir>`). A store the broker
cannot write is refused at start, with the file and `Permission denied`.

A volume written by an image of 0.11.1 or earlier, which ran as root, is root's. Hand it to the broker once:

```sh
docker run --rm -v coraine-db:/var/lib/coraine/db --user 0 --entrypoint chown <image> -R 1026:1026 /var/lib/coraine/db
```

The broker runs in the foreground and logs to stdout - its defaults, and what `docker logs` shows. No
`--daemon` in a container: the process that detaches is PID 1, and the container stops with it
([Running the broker](../doc/installation.md#running-the-broker-foreground-or-daemon-and-where-the-log-goes)).

## docker-compose

- `docker/docker-compose.yml` — broker + MongoDB.
- `docker/docker-compose-distops.yml` — several brokers, for distributed operations.

```sh
docker compose -f docker/docker-compose.yml up
```

## Configuration

Every option is a command-line argument; `coraine --usage` lists them all, including
the arguments contributed by whichever plugins are selected. Every option is also
an environment variable, `CORAINE_<OPTION>` (`--dbHost` = `CORAINE_DBHOST`; `coraine -U`
lists them), and a command-line argument overrides it. Two more variables move the
installation's directories: **`SEAMWARE_PLUGIN_DIR`**, where plugins are loaded from
(default `/opt/seamware/plugins`), and **`SEAMWARE_ETC_DIR`**, where `bridges.json` and
`contextSourceExtras.json` are looked for (default `/opt/seamware/etc`).

The port is not fixed in the image: pass `--port` and publish what you chose.

The bridge plugins in the image (`--bridges`, their configuration a `bridges.json` mounted over
`/opt/seamware/etc/bridges.json`): `mqtt`, `kafka`, `modbus`, `ckan`, `aas`, `cep`, and `dds` unless the image was
built with `DDS=off`. `opcua` only in an image built with `OPCUA=on` (`make docker OPCUA=on`, or
`--build-arg OPCUA=on`): it links open62541, which the image then carries too, with mbedTLS: 12 MB more (253 against 241 MB, 2026-11-26).

```sh
docker run --rm -p 1026:1026 -v $PWD/bridges.json:/opt/seamware/etc/bridges.json:ro coraine:local \
       --database corDB --bridges aas
```

HTTPS: mount the key and the certificate and pass `--https --key <file> --cert <file>`
([HTTPS](../doc/installation.md#https)):

```sh
docker run --rm -p 1026:1026 -v /etc/coraine/tls:/tls:ro coraine:local \
       --database corDB --https --key /tls/key.pem --cert /tls/cert.pem
```

## Tags

Published images are `quay.io/seamware/coraine:<version>-<date>-<sha>` - one
immutable tag per merge to main, never `latest` - and the same with `-debug`, the
debug flavour of that build. `<version>` is the tree's version with `+dev` as
`-post` (a tag cannot hold `+`): `0.8.0` for the release, `0.8.0-post-<date>-<sha>`
for a merge after it. A release (`.github/workflows/release.yml`) is also
`quay.io/seamware/coraine:<version>`, for linux/amd64 and linux/arm64. Versioned with SemVer.

Publishing runs from CI on merge to main - `.github/workflows/deploy.yml`, which
tests the merged tree before it builds anything, and then runs the image it just
pushed and requires `/admin/version` to answer before it goes green. To build one
locally instead, see above; [QUAY.md](QUAY.md) is the image's own description.

## FIWARE's clone

FIWARE keeps a copy of each release in its own registries - `fiware/coraine` on Docker Hub and
`quay.io/fiware/coraine` - as `<version>` and `latest`. `.github/fiware/image-clone.sh` makes it, run by the FIWARE
infrastructure when a release is tagged: `image-clone.sh docker quay` copies the newest release's image, both
architectures (`skopeo copy --multi-arch all`); with no argument it only says which. `.github/fiware/config.json`
describes the enabler to that infrastructure.
