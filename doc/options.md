# Command-line options

Every option of the broker, of each plugin that adds options, and of the two programs beside it -
`coraine-import` and `coraine-build`. `tools/optionsDocumented.sh` (test/funcTests, run by the functest
`options_documented.test`) fails when an option has no entry here, or an entry has no option.

**Reading an entry.** The heading is the long name; the line under it: the short name, the environment
variable, the type, the default, the values, and where the option comes from - `core` (the broker itself) or
a plugin. Then what it does, what it needs and excludes, and an example.

**Three ways to set an option**, the first found wins: the command line (`--port 1026` or `-p 1026`), the
environment variable (`CORAINE_PORT=1026` - every option has one, `CORAINE_` and the long name in capitals),
the default. A Bool environment variable is on for `true`, `True`, `TRUE`, `on`, `On` or `ON`, off for `false`,
`False`, `FALSE`, `off`, `Off` or `OFF`; any other value (`yes`, `1`, `tRuE`, an empty one) stops the start,
the variable named. A value of the environment that is refused does not keep `-u`/`-U` from printing the
list: `CORAINE_PORT=0 coraine -u` prints the usage. A password-like option (`--dbPwd`, `--troePwd`) is best
given as its variable: it then appears in no process list.

**A value in a file - `CORAINE_<OPTION>_FILE`.** Every option's variable has a `_FILE` twin naming a file whose
content is the value, the newlines at its end taken off: `CORAINE_DBPWD_FILE=/run/secrets/dbPwd` - a Docker or
Kubernetes secret, a systemd credential. The password is then in no environment variable either. The value is
checked as the option's own would be. The start stops, the variable named, when both `CORAINE_<OPTION>` and
`CORAINE_<OPTION>_FILE` are set, when the file cannot be read, or when it is larger than 64 KiB. A refused value
that came from a file, or that a secret option was given (`--dbPwd`, `--dbURI`, `--troePwd`, `--troeURI`), is not
shown in the error.

**What a broker runs with.** `coraine -u` lists the options with their descriptions, `coraine -U` with their
variable, type and default; a plugin's options are listed when the plugin is named on the same command line
(`coraine -u --database corDB --auth oidc`). A running broker answers `GET /admin/config` with every option
it runs with, a secret masked.

**A plugin's options are separate** - each plugin has a section of its own below, after the broker's own
options, and its options are also documented with the plugin.

## The broker

- [The program](#the-program) - 16
- [Listening](#listening) - 15
- [Limits and memory](#limits-and-memory) - 8
- [The HTTP server](#the-http-server) - 1
- [Built-in HTTP server (corHttp)](#built-in-http-server-corhttp) - 1
- [libmicrohttpd HTTP server (the default build)](#libmicrohttpd-http-server-the-default-build) - 1
- [@contexts](#contexts) - 2
- [Subscriptions and notifications](#subscriptions-and-notifications) - 6
- [Service Execution](#service-execution) - 2
- [Distributed operations](#distributed-operations) - 7
- [High availability](#high-availability) - 3
- [Bridges](#bridges) - 5
- [The database and the history - choosing the plugins](#the-database-and-the-history-choosing-the-plugins) - 5
- [Choosing the auth plugin](#choosing-the-auth-plugin) - 1

## The plugins

- [Plugin: mongoc - loaded by `--database mongoc` (the default)](#plugin-mongoc-loaded-by-database-mongoc-the-default) - 11
- [Plugin: corDB - loaded by `--database corDB`](#plugin-cordb-loaded-by-database-cordb) - 8
- [Plugin: timescale - loaded by `--troe timescale`](#plugin-timescale-loaded-by-troe-timescale) - 12
- [Plugin: mongoc-troe - loaded by `--troe mongoc`](#plugin-mongoc-troe-loaded-by-troe-mongoc) - 11
- [Plugin: oidc - loaded by `--auth oidc`](#plugin-oidc-loaded-by-auth-oidc) - 13
- [Plugin: fdsc - loaded by `--auth fdsc`](#plugin-fdsc-loaded-by-auth-fdsc) - 13

Each plugin's entries are also in the plugin's own doc, copied from here by `tools/pluginOptions.sh` - an
entry is changed here, and CI fails while a copy differs: mongoc's
[README](https://github.com/SEAMWARE/coraine/blob/main/src/plugins/currentState/mongoc/README.md), corDB's
[README](https://github.com/SEAMWARE-cor/corDB/blob/main/README.md#options) (written, not checked - another
repository), timescale's [README](https://github.com/SEAMWARE/coraine/blob/main/src/plugins/temporal/timescale/README.md), mongoc-troe's
[README](https://github.com/SEAMWARE/coraine/blob/main/src/plugins/temporal/mongoc/README.md), oidc's and fdsc's in
[Authorization](authorization.md) (§ 8.1, § 3.1).

## The programs beside the broker

- [coraine-import](#coraine-import) - 21
- [coraine-build](#coraine-build) - 18

---


## The program

What the binary says about itself, what it writes to its log, and the few switches that change how every
response is rendered. The log goes to standard output, one line per message, each line starting with its
class: `X` (fatal, the broker exits), `E` (error), `W` (warning), `I` (info), `V` (verbose), `T` (trace).
`E`, `W` and `X` lines are always written; the others only when switched on. Standard output is the
default; `--logTo` and `--logDir` put the log in a file instead, or as well.

### `--usage`

`-u` · no environment variable · Bool · default: `false` (off)
· values: a switch · plugin: core (the option library, [corArgs](https://github.com/SEAMWARE-cor/corArgs))

Prints every option, one per line as `[--long/-short <description>]`, and exits with 0. A Bool option
shows its description in `( )`, an option with a value in `< >`. The list includes the options of the
plugins named on the same command line (`--database`, `--troe`, `--apiPlugins`, `--bridges`, `--auth`),
each plugin's under a line of its own (`Database (corDB) plugin options:`), and ends with the plugin
directory. Without `--database` the list shows the options of the default store, `mongoc`.
For `--apiPlugins`, `--bridges` and `--auth` the description is the list of the plugins installed in
the plugin directory.

The other options are checked first: a value out of range ends the program with 1 and its error, not
with the list.

    coraine -u -db corDB      # the core options, then "Database (corDB) plugin options:" --dbDir, --dbSync, ...

### `--Usage`

`-U` · no environment variable · Bool · default: `false` (off)
· values: a switch · plugin: core (the option library, corArgs)

Prints every option as a table and exits with 0. The columns: the long name, the short name, the
environment variable, `Optional`, the type (`Bool`, `String`, `Int`, `UInt`, `UShort`), and the
default value (`-` for none) - the default, not the value given on the same command line. As with
`--usage`, the plugins named on the same command line add their options.

    coraine -U -db corDB      # ... --dbDir (-dbDir) CORAINE_DBDIR Optional String -
    coraine -U                # ... --port  (-p)     CORAINE_PORT  Optional UShort 1026

### `--version`

`-V` · `CORAINE_VERSION` · Bool · default: `false` (off)
· values: a switch · plugin: core

Prints six lines and exits with 0: the program and its version; `features:` with every
compile-time feature of this binary as `NAME=1` (in the build) or `NAME=0` (left out); `httpServer:`
with the HTTP server it would run with the options and environment given (`mhd` - libmicrohttpd, or
`builtin` - [corHttp](https://github.com/SEAMWARE-cor/corHttp); [`--httpServer`](#--httpserver)) and
`httpServers:` with the ones it is built with; `optimize:` with what its defaults spend RAM on (`speed`
or `size`, [COR_OPTIMIZE](building-details.md#cor_optimize)); and `plugins:` with the plugins it would find
and take, per kind, as its options name them, comma-separated - `db=` (`--database`), `troe=` (`--troe`; `corDB`
when `corDB.so` is there and the build has its history), `api=` (`--apiPlugins`), `auth=` (`--auth`), `bridges=`
(`--bridges`), `transports=` (`--transports`); a kind with none is its name and `=`, and a store the broker is
built without is not listed. The plugin directory is the one a start uses: `SEAMWARE_PLUGIN_DIR`, else
`/opt/seamware/plugins`. A running broker says the same in `GET /build`'s `plugins.found`.
It is answered before any plugin is loaded and before the other options are read - `--httpServer` and
`CORAINE_HTTPSERVER` alone are looked at, and the plugin directory is only listed - so it works on an
installation with a broken or missing plugin directory, and nothing else on the command line is checked.

It is read from the command line only: `CORAINE_VERSION` is listed by `-U`, and setting it does
nothing - the broker starts.

    coraine -V
    # coraine 0.12.2
    # features: SUBSCRIPTIONS=1 REGISTRATIONS=1 GEOQ=1 ... ICU_COLLATION=0 ...
    # httpServer: mhd
    # httpServers: mhd
    # optimize: speed
    # plugins: db=corDB,mongoc,ramDB troe=corDB,mongoc,none,ramDB,timescale api=admin auth=fdsc,oidc bridges=cep,loopback,modbus,mqtt transports=ws

### `--verbose`

`-v` · `CORAINE_VERBOSE` · Bool · default: `false` (off)
· values: a switch; the environment variable `true` or `on`, `false` or `off` ([three spellings each](#command-line-options)) · plugin: core (the option library, corArgs)

Turns on the `V` (verbose) and the `I` (info) lines of the log: the version at start, the advertised
HTTP endpoint and where it came from, the memory budget, the response-size budget, the EntityMap
memory, the plugins loaded, `coraine running on port <port>`, and one line per request
(`Request: GET /ngsi-ld/v1/entities/...`). Without it a broker that has no error to report writes
nothing. With the `admin` API plugin it can be switched at run time (`/admin/log`).

    coraine -v -db corDB
    # V: 000000.000: coraine.c[1856]: main: coraine  0.6.0
    # I: 000000.000: coraine.c[1857]: main: Advertised HTTP endpoint: http://192.168.1.138:1026 (auto-detected LAN IP)
    # ...
    # I: 000000.020: coraine.c[2280]: main: coraine running on port 1026

### `--traceLevels`

`-t` · `CORAINE_TRACELEVELS` · String · default: none - no trace line is written
· values: a comma-separated list of levels and ranges, `403`, `220-226,403`; levels 0-3199 · plugin: core

Turns on the `T` (trace) lines of the levels named. Each line ends with its level, `(T-403)`. A level
belongs to the code that writes it:

| Levels | Code | Defined in |
|---|---|---|
| 50-66 | the JSON parser and tree ([corJson](https://github.com/SEAMWARE-cor/corJson), [corTree](https://github.com/SEAMWARE-cor/corTree)) | `corJsonTraceLevels.h`, `corTreeTraceLevels.h` |
| 100-199 | the REST layer ([corRest](https://github.com/SEAMWARE-cor/corRest)) and the JSON-LD library ([corJsonld](https://github.com/SEAMWARE-cor/corJsonld), 150 on) | `corRestTraceLevels.h`, `corLdTraceLevels.h` |
| 200-240 | the NGSI-LD library ([corNgsild](https://github.com/SEAMWARE-cor/corNgsild)): validation (200-210), forwarding (220-226), registration matching (227), notifications (230-235), transient entities (240) | `ldTraceLevels.h` |
| 300-303 | the allocator ([corAlloc](https://github.com/SEAMWARE-cor/corAlloc)) | `CorAllocTraceLevel.h` |
| 400-404 | the broker: 400 forwarded requests, 401 cache sync between instances (`--high-availability`), 402 bridges, 403 Service Execution, 404 the SQL of a TRoE entity selector | `src/app/coraine/coraineTraceLevels.h` |

Traces exist in a debug build only. A release build has them compiled out: the option is accepted,
turns on nothing, and the broker says so at start
(`--traceLevels 403: this broker is a release build, its traces are compiled out - nothing to turn on`).
A trace level turns on the trace lines and nothing else - not the `V` and `I` lines of `--verbose`.
With the `admin` API plugin the levels can be changed at run time (`/admin/log`).
[Building](building-details.md) says which builds have traces.

    coraine -db corDB -t 403
    # T: 000000.000: seCoreTerms.c[72]: seCoreTermsAdd: 27 Service Execution terms added to the core context (T-403)

### `--foreground`

`-fg` · `CORAINE_FOREGROUND` · Bool · default: `false` (off)
· values: a switch; the environment variable `true` or `on`, `false` or `off` ([three spellings each](#command-line-options)) · removed: 0.8.0 - refused at start (deprecated through 0.7.x), not listed by `-u` · plugin: core

The broker runs in the foreground by default, and `--daemon` detaches it. A broker started with `-fg`,
or with `CORAINE_FOREGROUND=true`, does not start: it says why on stderr, before it opens its log, and
exits with 1. Drop it from scripts and units.

    coraine -fg -db corDB
    # coraine: -fg / --foreground was removed in 0.8.0: the broker runs in the foreground by default (--daemon detaches) - drop the option

### `--daemon`

`-bg` · `CORAINE_DAEMON` · Bool · default: `false` (the foreground)
· values: a switch; the environment variable `true` or `on`, `false` or `off` ([three spellings each](#command-line-options)) · needs: `--logTo file` · excludes: `--logTo stdout` (the default), `--logTo both` · plugin: core

Runs the broker in the background: it detaches from the terminal - `fork` (the command returns 0 at
once; the child is the broker), `setsid` (a session of its own, no controlling terminal), `chdir /`,
stdin, stdout and stderr on `/dev/null`. It happens after the options are checked and the log file is
opened, so a refused combination or a log file that cannot be opened is still said on the terminal;
a start-up error after it - a port in use, a store that cannot be opened - is in the log file only,
and the exit code 0 of the command meant detached, not serving. A relative path is relative to `/`
afterwards (`--dbDir db` is `/db`); `--logDir` is opened before.

There is no pid file. The log names the pid, on a line written with or without `--verbose`:
`I: 000000.000: coraine.c[<line>]: main: --daemon: detached, pid 236587`. SIGTERM or SIGINT stop it in
order, as in the foreground; SIGHUP is not handled and ends it without that.

With `--logTo stdout` or `both` it does not start, exit code 1:
`coraine: --daemon with --logTo stdout: a daemon's stdout is /dev/null - use --logTo file`.
Not for a container (the process that detaches is the container's main process) nor for a systemd
unit of `Type=simple` (the package's) - a unit of `Type=forking` runs it.
[Installation](installation.md#running-the-broker-foreground-or-daemon-and-where-the-log-goes) has the whole picture.

    mkdir -p ~/coraine/log ~/coraine/db && touch ~/coraine/.trackerignore   # see --dbDir: the file indexer
    coraine --daemon --logTo file --logDir ~/coraine/log --database corDB --dbDir ~/coraine/db
    grep -- '--daemon: detached' ~/coraine/log/coraine.log      # the pid

### `--logLines`

`-logLines` · `CORAINE_LOGLINES` · Int · default: `256` (KiB)
· values: 0-65536 · plugin: core · build: `COR_FEATURE_LOG_LINES`

How much of the recent log the broker keeps in memory, in KiB, for `GET /admin/log/lines` (the `admin` API
plugin, [Administration](installation.md#administration)) - whatever `--logTo` is, so the log can be read
through the API from a container or under systemd, where it goes to stdout. Each line is kept with its UTC
time first; when the space is full, the oldest lines go. 0: none kept, and `/admin/log/lines` answers 409.
The lines kept are the ones logged - `/admin/log` turns info, verbose and trace levels on and off.

    coraine -db corDB --apiPlugins admin --logLines 1024     # the last MiB of the log
    curl 'localhost:1026/admin/log/lines?types=EW&lines=20'  # the last 20 errors and warnings

### `--logTo`

`-logTo` · `CORAINE_LOGTO` · String · default: `stdout`
· values: `stdout`, `file`, `both` · plugin: core

Where the log goes: `stdout` - standard output, what a terminal, `docker logs` and the journal show;
`file` - the file `<logDir>/coraine.log` only (`--logDir`); `both` - each line in the file and on
stdout. Any other value is refused at start, exit code 1:
`coraine: --logTo 'syslog' is none of stdout, file, both`. With `--daemon` only `file` is accepted.

The broker reopens the file only for its own trim ([The log file kept in bounds](log-file.md), `--logTrimAt`) -
there is no SIGHUP handler; it is written in append mode, so logrotate's `copytruncate` rotates it.

    coraine -db corDB --logTo both --logDir .      # the log on the terminal and in ./coraine.log

### `--logDir`

`-logDir` · `CORAINE_LOGDIR` · String · default: `/var/log/coraine`
· values: a directory · needs: `--logTo file` or `both` (read only then) · plugin: core

The directory of the log file, `<logDir>/coraine.log`. It is not created: it must exist and be
writable by the broker's user, else the broker does not start - exit code 1, and on stderr
`Unable to open '/var/log/coraine/coraine.log' for writing: No such file or directory`. A
`coraine.log` already there is renamed `coraine.log.old` (an earlier `.old` is replaced), and the new
file starts empty. The file is created `0664` minus the umask (`-rw-r--r--` under umask 022).

    sudo install -d -o coraine -g coraine -m 0755 /var/log/coraine
    coraine -db corDB --logTo file      # the log in /var/log/coraine/coraine.log

### `--logTrimAt`

`-logTrimAt` · `CORAINE_LOGTRIMAT` · Int · default: `90` (%)
· values: 0-100 · needs: `--logTo file` or `both` (a file to trim) · plugin: core · build: `COR_FEATURE_LOG_TRIM`

How full the log file's disk may get, in percent, before the broker trims the log file: the oldest lines of least
importance are dropped (traces first, then verbose, FIXME, info and warnings; never errors, nor the newest
`--logTrimKeep` lines), repeated warnings and errors merged into one line, and what goes kept gzipped beside the log
(`--logTrimKeepFor`). The percentage is `df`'s `Use%` - the blocks a filesystem reserves for root are not counted as
free. A thread looks at the disk once a second. 0: never for the disk - only on request, `POST /admin/log/trim`. The
whole of it, and what changes it on a running broker (`PUT /admin/log?trimAt=`), in
[The log file kept in bounds](log-file.md).

    coraine --logTo file --logTrimAt 95     # trimmed when the disk is 95 % full

### `--logTrimTo`

`-logTrimTo` · `CORAINE_LOGTRIMTO` · Int · default: `85` (%)
· values: 1-99, under `--logTrimAt` · plugin: core · build: `COR_FEATURE_LOG_TRIM`

How far a trim for the disk goes: until the disk is under this percent full, or the log at half its size, whichever
comes first (a trim on request: half its size). One not under `--logTrimAt` (with `--logTrimAt` over 0) stops the
start, exit code 1: `X: ... main: --logTrimTo 60: must be under --logTrimAt 50`.

    coraine --logTo file --logTrimAt 95 --logTrimTo 80

### `--logTrimKeep`

`-logTrimKeep` · `CORAINE_LOGTRIMKEEP` · Int · default: `10000` (lines)
· values: 0-10000000 · plugin: core · build: `COR_FEATURE_LOG_TRIM`

The newest lines of the log file a trim always keeps, whatever their type - the recent past stays readable as it was
written.

    coraine --logTo file --logTrimKeep 100000

### `--logTrimKeepFor`

`-logTrimKeepFor` · `CORAINE_LOGTRIMKEEPFOR` · Int · default: `86400` (seconds - a day)
· values: 0-2592000 · plugin: core · build: `COR_FEATURE_LOG_TRIM`

How long the lines a trim drops are kept, gzipped, as `<logDir>/coraine.log.trimmed-<UTC time>.gz` - listed and
fetched through `GET /admin/log/trimmed`, deleted with `DELETE /admin/log/trimmed/{name}` or when this time has
passed. 0: nothing is kept.

    coraine --logTo file --logTrimKeepFor 604800    # a week

### `--pretty-print`

`-pp` · `CORAINE_PRETTY_PRINT` · UInt · default: `0` (compact JSON)
· values: 0-16 · plugin: core

The indentation, in spaces, of every JSON response body. 0 renders it on one line, with no
whitespace - the smallest and fastest. A request overrides it for its own response with the URL
parameter `?pretty=N` (`?pretty=0`: compact). A value over 16 is refused at start:
`coraine: value 17 for option '--pretty-print' exceeds its upper limit. Allowed range: 0-16`.

    coraine -db corDB -pp 2
    curl 'localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:T:1'            # indented by 2
    curl 'localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:T:1?pretty=0'   # {"id":"urn:ngsi-ld:T:1","type":"T",...}

### `--high-precision`

`-hp` · `CORAINE_HIGH_PRECISION` · Bool · default: `false` (6 fractional digits - microseconds)
· values: a switch · plugin: core

Renders the DateTime values `createdAt`, `modifiedAt`, `observedAt` and `expiresAt` with 9
fractional digits (nanoseconds) instead of 6 (microseconds). The broker keeps every timestamp to the
nanosecond either way; the option changes the rendering only, so it can be turned on or off on an
existing store. 6 digits is the precision NGSI-LD gives (§ 5.2.2.4). An `observedAt` a client sent
with 9 digits is answered with 6 without the option and as it was sent with it. Either way the
fraction's trailing zeros are left out (`.290` is answered as `.29`, `.000` not at all), and the
temporal API renders its times the same way. The history of `--troe timescale` keeps microseconds
(postgres' precision): with the option, a time sent with more than 6 digits has 6 there.

    coraine -db corDB -hp
    curl 'localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:T:1?options=sysAttrs'
    # ... "createdAt": "2026-10-25T19:46:07.644495761Z" ...   (without -hp: "2026-10-25T19:46:07.644495Z")

## Listening

The ports the broker listens on, and what it says about itself to others. The NGSI-LD API is on
`--port`; each of the other ports - cor://, the health probes, the policy API - is off until its
option gives it a port, and each serves only its own requests. A port that cannot be opened stops the
broker at start, with exit code 1.

### `--port`

`-p` · `CORAINE_PORT` · UShort · default: `1026`
· values: 1-65535 · plugin: core

The TCP port of the HTTP server: the NGSI-LD API, `/version`, the API plugins' paths (`/admin/...`),
and the WebSocket upgrade (`--transports ws`). It listens on every IPv4 address of the machine. 1026
is the port NGSI-LD brokers use by convention. A port another process holds stops the broker:
`X: ... main: corRestStart failed on port 1026` (libmicrohttpd's own line before it:
`corRestInit: MHD_start_daemon failed on port 1026`).

    coraine -db corDB -p 1027

### `--https`

`-https` · `CORAINE_HTTPS` · Bool · default: `false`
· values: `true`, `false` · plugin: core (the libmicrohttpd HTTP server)

The NGSI-LD API over HTTPS (TLS) instead of HTTP, on the same `--port` - the whole port, the API
plugins' paths (`/admin/...`) and `/version` with it. The server's
private key and certificate are `--key` and `--cert`, both required; they are read at start, and a file
that cannot be read, or holds no PEM block, stops the start with exit code 1 - as `--https` without them
does, and `--key` or `--cert` without `--https`. Plain HTTP on the port gets no answer.

The default of `--httpEndpoint` then begins with `https://`, so the URLs the broker hands out - its hosted
`@context` documents, the `Link` header of a forwarded request, the notification endpoint of a distributed
subscription - name the scheme it serves.

libmicrohttpd does the TLS (GnuTLS): a build with the built-in HTTP server (`coraine -V` says
`httpServer: builtin`) has none, and refuses `--https` at start. The other ports - cor://, the health
probes, the policy API, a bridge's own port - stay as they are.

    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 365 \
            -keyout key.pem -out cert.pem -subj /CN=broker.example.com
    coraine -db corDB --https --key key.pem --cert cert.pem
    curl --cacert cert.pem https://broker.example.com:1026/ngsi-ld/v1/types

### `--key`

`-key` · `CORAINE_KEY` · String · default: none
· values: a file, the private key in PEM · plugin: core (the libmicrohttpd HTTP server)

The HTTPS server's private key (`--https`), a PEM file - RSA or EC, not encrypted with a passphrase. It
is read once, at start; the broker keeps it in memory.

### `--cert`

`-cert` · `CORAINE_CERT` · String · default: none
· values: a file, the certificate in PEM · plugin: core (the libmicrohttpd HTTP server)

The HTTPS server's certificate (`--https`), a PEM file, matching `--key`. A certificate a CA issued goes
with its chain: the server's certificate first, then the intermediates, in the one file.

### `--httpEndpoint`

`-he` · `CORAINE_HTTPENDPOINT` · String · default: `http://<the LAN address found>:<port>`, else `http://localhost:<port>` - `https://` with `--https`
· values: a base URL, `http://broker.example.com:1026` · plugin: core

The base URL other hosts reach this broker at. It is not checked or parsed: it is written, as it is,
into what the broker hands out for others to call back - the `Link` header of a forwarded request, the
notification endpoint of the subscriptions it makes at Context Sources (distributed subscriptions,
§ 10.5.2.4), and the URLs of the `@context` documents it hosts (the default user context of
`--defaultUserContext` among them).

Without it the broker picks an IPv4 address of its own interfaces: an interface that is up, has a
carrier, is not loopback, not point-to-point (a VPN tunnel) and not a /32 address; preferring
physical-looking names (`en*`, `eth*`, `wl*`, `em*`) and private ranges (10/8, 172.16/12,
192.168/16), and taking container and virtual interfaces (`docker*`, `veth*`, `br-*`, `tun*`,
`wg*`, `tailscale*`, ...) only when there is nothing else. With no usable interface the endpoint is
`http://localhost:<port>`. Behind a proxy, a NAT or a Kubernetes Service, the detected address is
not the one peers reach: give the option. `-v` says which endpoint is in force and where it came
from.

The authority of the endpoint (`host:port`) is also the default of `--csourceAlias`, the name the
broker gives itself in `Via` headers.

    coraine -db corDB -v --httpEndpoint http://broker.example.com:1026
    # I: ... main: Advertised HTTP endpoint: http://broker.example.com:1026 (--httpEndpoint)

### `--corPort`

`-corPort` · `CORAINE_CORPORT` · UShort · default: `0` (off - no cor:// listener)
· values: 0-65535 · plugin: core · build: `COR_FEATURE_COR_PROTOCOL`

The TCP port of the cor:// listener: the same API as the HTTP port, in the binary cor format
([The cor format and cor://](cor-protocol.md)). It listens on every address, IPv6 and IPv4, and
opens after the HTTP port, once every service is registered. It runs `--httpLoops` event loops (at
least 1, at most 16), on either HTTP server build. A port that cannot be opened stops the broker:
`cor:// cannot listen on port 7000: Address already in use`, then
`cannot listen for cor:// on port 7000`.

In the build by default; `-DCOR_FEATURE_COR_PROTOCOL=OFF` leaves it out, and the option with it.

    coraine -db corDB -v --corPort 7000
    # V: ... corRestCorListen: cor:// listening on port 7000, 4 event loops

### `--transports`

`-transports` · `CORAINE_TRANSPORTS` · String · default: none - no transport plugin, `GET /ngsi-ld/ex/v1/ws` is not upgraded
· values: a comma-separated list of transport plugins, at most 4: `ws`; a short name or a path to the `.so` · plugin: core (loads `<plugin dir>/transport/<name>.so`) · build: `COR_FEATURE_TRANSPORTS`

Transport plugins carry the broker's API over another protocol. `ws` is the WebSocket: the HTTP port
upgrades `GET /ngsi-ld/ex/v1/ws` to a WebSocket, which takes every request the HTTP API takes, and the
subscriptions made over it notify on it ([WebSocket](websocket.md)). Both HTTP servers serve it.
A plugin that cannot be loaded or started stops the broker:
`transport plugin 'nope' (/opt/seamware/plugins/transport/nope.so): not found`.

In the build by default; `-DCOR_FEATURE_TRANSPORTS=OFF` leaves it out, and the option with it.

    coraine -db corDB --transports ws
    curl -i localhost:1026/ngsi-ld/ex/v1/ws -H 'Connection: Upgrade' -H 'Upgrade: websocket' \
         -H 'Sec-WebSocket-Version: 13' -H 'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ=='
    # HTTP/1.1 101 Switching Protocols, then {"metadata":{"connection":"urn:ngsi-ld:WebSocket:446715eee556c76b-1"}}

### `--sseStreams`

`-sseStreams` · `CORAINE_SSESTREAMS` · Int · default: `1000`
· values: 0-1000000 · plugin: core · build: `COR_FEATURE_SSE`

The most Server-Sent Events streams open at a time. A stream is a subscription made with
`notification.endpoint.uri` `urn:ngsi-ld:self`: its `201` is the stream, an open connection for as long
as the subscription lives ([Server-Sent Events](sse.md)). The create that would pass the cap is refused
with 503 `InternalError`, detail
`the broker serves as many event streams as it may (--sseStreams)`. 0 refuses every stream.
Each open stream is a connection the HTTP server holds; the cap keeps their number bounded.

In the build by default; `-DCOR_FEATURE_SSE=OFF` leaves event streams out, and the option with them.

    coraine -db corDB --sseStreams 0
    curl -i -X POST localhost:1026/ngsi-ld/v1/subscriptions -H 'Content-Type: application/json' \
         -d '{"type":"Subscription","entities":[{"type":"T"}],"notification":{"endpoint":{"uri":"urn:ngsi-ld:self"}}}'
    # HTTP/1.1 503 Service Unavailable

### `--corsOrigin`

`-corsOrigin` · `CORAINE_CORSORIGIN` · String · default: none - no CORS headers
· values: an origin, `https://app.example.com`, or `__ALL` for any origin (`*`) · plugin: core

Turns CORS on, for browsers calling the broker from a page of another origin. Every response then has
`Access-Control-Allow-Origin: <the origin>` (`*` for `__ALL`) and `Access-Control-Expose-Headers:
Location, NGSILD-Results-Count, Link, NGSILD-Tenant, NGSILD-Warning, Service-Execution`. A preflight
(`OPTIONS`, answered 204 on every path) also has `Access-Control-Allow-Methods` (the methods of the
path), `Access-Control-Allow-Headers: Content-Type, Accept, Link, NGSILD-Tenant, NGSILD-Path,
Authorization, Service-Execution` and `Access-Control-Max-Age` (`--corsMaxAge`). The value is one
origin; the request's `Origin` header is not compared with it.

The policy API port (`--policyApiPort`) sends the same headers.

    coraine -db corDB --corsOrigin __ALL --corsMaxAge 600
    curl -i -X OPTIONS localhost:1026/ngsi-ld/v1/entities -H 'Origin: http://a.example' -H 'Access-Control-Request-Method: POST'
    # HTTP/1.1 204 No Content
    # Access-Control-Allow-Origin: *
    # Access-Control-Allow-Methods: GET, POST, DELETE, HEAD, OPTIONS
    # Access-Control-Max-Age: 600

### `--corsMaxAge`

`-corsMaxAge` · `CORAINE_CORSMAXAGE` · Int · default: `86400` (one day)
· values: 0-864000 (seconds) · plugin: core

The `Access-Control-Max-Age` of a preflight answer: how many seconds a browser may reuse it before it
asks again. 0 leaves the header out (the browser's own default applies). It has no effect without
`--corsOrigin`.

### `--healthPort`

`-healthPort` · `CORAINE_HEALTHPORT` · UShort · default: `0` (off - no health port)
· values: 0-65535 · plugin: core · build: `COR_FEATURE_HEALTH`

A TCP port for the health probes, served by a thread of its own, outside the HTTP server - a probe
never waits behind the requests. `GET /live`: 200 while the broker makes progress, 503 when it is
stuck (`--healthStallTimeout`). `GET /ready`: 200 once the broker serves, 503 while the store loads,
when the store does not answer, over the memory budget, while the store is paused, stuck, or stopping. Every answer carries
a JSON report (store, TRoE, memory, requests). It listens on every address and opens before the
store is loaded, so `/live` answers during a long load. A port that cannot be opened stops the
broker: `cannot listen for the health probes on port 8080`. The probes and the report:
[Health port](installation.md#health-port); on Kubernetes: [Kubernetes](kubernetes.md#probes).

In the build by default; `-DCOR_FEATURE_HEALTH=OFF` leaves it out, and the option with it.

    coraine -db corDB --healthPort 8080
    curl localhost:8080/live
    # {"status":"ok","uptime":1,"store":{"plugin":"corDB","loaded":true,"reachable":true},...}

### `--healthStallTimeout`

`-healthStallTimeout` · `CORAINE_HEALTHSTALLTIMEOUT` · Int · default: `30`
· values: 1-3600 (seconds) · plugin: core · build: `COR_FEATURE_HEALTH`

How long a request may be in flight, with no request finishing in that time, before `GET /live` on the
health port answers 503 (and `/ready` with it). A broker with nothing to do is never stuck: it takes a
request in flight. Memory and the database never make `/live` fail. Set it above the longest request
the deployment expects - a large query, a forward to a slow Context Source (`--distOpTimeout`) - or
an orchestrator restarts a broker that is only busy. It has no effect without `--healthPort`.

    coraine -db corDB --healthPort 8080 --healthStallTimeout 120

### `--policyApiPort`

`-policyApiPort` · `CORAINE_POLICYAPIPORT` · UShort · default: `0` (off - no policy API)
· values: 0-65535 · plugin: core · build: `COR_FEATURE_POLICY_API`, libmicrohttpd builds only

A TCP port serving the ODRL-PAP's `/policy` API: `GET /policy` and `POST /policy`; `PUT`, `GET` and
`DELETE /policy/{id}`; `GET` and `DELETE /policy/odrl/{uid}`. The policies are documents of the default
tenant's collection `odrlPolicies` in the broker's store, and outlive the broker with a persistent
store. `fdsc.so` reads them as it reads the PAP's, with `--fdscPap http://127.0.0.1:<port>`
([Authorization § 7](authorization.md#7-the-policy-api---the-broker-as-its-own-pap)).

**The port has no authentication** - as the PAP has none - and the auth plugin is not asked for its
requests: whoever reaches it can change every policy. `--policyApiHost` keeps it to this machine by
default. The NGSI-LD API is not served on it, and `/policy` is not served on `--port`.

It needs a store that holds documents (corDB, ramDB, mongoc), else the broker stops:
`--policyApiPort: the store has no documents (DbDriver.doc*)`. A port that cannot be opened stops the
broker: `cannot serve the policy API on 127.0.0.1 port 8090`. It is a second HTTP listener, which only
libmicrohttpd has: a build with the built-in HTTP server leaves the policy API out, and the option
with it. `-DCOR_FEATURE_POLICY_API=OFF` leaves it out too.

    coraine -db corDB --policyApiPort 8090
    curl -i -X POST localhost:8090/policy -H 'Content-Type: application/json' \
         -d '{"odrl:uid":"https://example.org/p1","@type":"odrl:Policy"}'
    # HTTP/1.1 200 OK, Location: asgzhoiaoz
    curl localhost:8090/policy
    # [{"id":"asgzhoiaoz","odrl:uid":"https://example.org/p1","odrl":"{\"odrl:uid\":...}"}]

### `--policyApiHost`

`-policyApiHost` · `CORAINE_POLICYAPIHOST` · String · default: `127.0.0.1` (this machine only)
· values: an IP address or a host name (resolved at start) · plugin: core · build: `COR_FEATURE_POLICY_API`, libmicrohttpd builds only

The address the policy API (`--policyApiPort`) listens on. The default lets in only processes on the
same machine - the port has no authentication. In Kubernetes, where the writer of the policies
(contract management) is another pod, it is an address of the pod, with a Service of its own for the
port and a NetworkPolicy that lets in only that writer. A name that does not resolve stops the broker:
`corRestListen: 'no.such.host': Name or service not known`, then
`cannot serve the policy API on no.such.host port 8090`. It has no effect without `--policyApiPort`.

    coraine -db corDB --policyApiPort 8090 --policyApiHost 0.0.0.0

### `--apiPlugins`

`-api` · `CORAINE_APIPLUGINS` · String · default: none - no API plugin, no `/admin` paths
· values: a comma-separated list of API plugins, at most 16: `admin`; a short name or a path to the `.so` · plugin: core (loads `<plugin dir>/api/<name>.so`)

API plugins add HTTP paths of their own next to the NGSI-LD API, on `--port`. `admin` serves
`/admin/version`, `/admin/health`, `/admin/config` (every option with its value, its default and where
it came from, a secret masked), `/admin/log` (`--verbose`, `--traceLevels` at run time),
`/admin/metrics`, `/admin/tenants`, `/admin/plugins`, `/admin/subStats/flush`, `/admin/indexes`,
`/admin/troeIndexes`, `/admin/troe/dump` and `/admin/bridges/{bridge}/inventory`
([Plugin architecture](plugin-architecture.md)). A plugin that cannot be loaded stops the broker, with
the usage after the error: `API plugin 'nope' (/opt/seamware/plugins/api/nope.so): not found`. A short
name is looked for under the plugin directory (`/opt/seamware/plugins`, moved by
`SEAMWARE_PLUGIN_DIR`); a name with a `/` is a path.

    coraine -db corDB -api admin
    curl localhost:1026/admin/config
    # {"options":[{"name":"--verbose","short":"-v","type":"bool","value":false,"default":false,"from":"default",...},...]}

## Limits and memory

What a request may cost the broker, and how the broker shares its threads and memory among requests.
A limit reached answers the request that reached it - 413, 403 `TooManyResults` or 503 - and the
broker goes on serving the others.

### `--maxRequestSize`

`-mrs` · `CORAINE_MAXREQUESTSIZE` · Int · default: `2` (MiB)
· values: 0-4096 (MiB); 0: no cap · plugin: core

The largest request body, in MiB. A larger one is refused with 413 `RequestEntityTooLarge`
(NGSI-LD § 6.3.2), detail `request body of 1200081 bytes exceeds broker limit of 1048576 bytes`, before
it is parsed. 0 removes the cap. The URL and the headers are not part of it: they are bounded by the
HTTP server (`--httpConnectionMemory` with libmicrohttpd).
[Request size](installation.md#request-size).

    coraine -db corDB -mrs 1
    curl -i -X POST localhost:1026/ngsi-ld/v1/entities -H 'Content-Type: application/json' --data-binary @big.json
    # HTTP/1.1 413 Content Too Large

### `--maxResponseSize`

`-maxResponseSize` · `CORAINE_MAXRESPONSESIZE` · Int · default: `-1` (1/16 of the memory budget; none without a memory budget)
· values: -1 to 4096 (MiB); 0: no budget · plugin: core · build: `COR_FEATURE_RESPONSE_BUDGET`

The byte budget, in MiB, of an entity query: `GET /ngsi-ld/v1/entities`, `POST
/ngsi-ld/v1/entityOperations/query`, the temporal queries and what Context Sources answer to a forwarded
one. The store counts each entity as it fetches it and stops before the one that would pass the budget,
so a query's memory is bounded while it is fetched. The page then ends early, with `Link`
`rel="next"`; 403 `TooManyResults` when the first entity alone is larger than the budget, or when the
query needs every match at once (`orderBy`) and they are larger.

-1, the default, is 1/16 of the memory budget (`--memoryLimit`, or 85 % of the container's limit or of the
machine's RAM): a response holds more than its bytes, and several run at once. `-v` says which budget is in force.
[Response size](installation.md#response-size).

In the build by default; `-DCOR_FEATURE_RESPONSE_BUDGET=OFF` leaves it out, and the option with it.

    coraine -db corDB -v -mrs 4 --maxResponseSize 1
    # V: ... main: response size budget: 1 MiB (--maxResponseSize)
    curl -i 'localhost:1026/ngsi-ld/v1/entities?type=T&orderBy=id'    # with 1.2 MB of entities of type T
    # HTTP/1.1 403 Forbidden  {"type":"https://uri.etsi.org/ngsi-ld/errors/TooManyResults",...}

### `--memoryLimit`

`-memoryLimit` · `CORAINE_MEMORYLIMIT` · Int · default: `0` (85 % of the container's memory limit, or of the machine's RAM without one)
· values: 0-1048576 (MiB) · plugin: core

The memory budget, in MiB. Over 90 % of it the requests that grow memory (POST, PUT, PATCH) are
refused; over all of it everything is refused except deletes and monitoring (`/version`, `/metrics`,
`/admin/*`). A refused request gets 503, `Retry-After: 5` and the error type
`https://coraine.readthedocs.io/errors/MemoryBudgetExceeded`. The memory compared is the process's
anonymous and shared memory, measured every 100 ms; the executable, the libraries and corDB's
memory-mapped log are not counted.

0, the default, takes 85 % of the smallest cgroup memory limit the process lives under (the
container's, a Kubernetes pod's): the broker turns requests away before the kernel kills it at the
limit. Without such a limit, or with one above the machine's RAM, it takes 85 % of the machine's RAM.
What the other processes on the machine use is not part of the figure: beside a database, or a second
broker, give the broker its share. The budget is also the base of `--maxResponseSize`'s default. [Memory budget](installation.md#memory-budget).

    coraine -db corDB -v --memoryLimit 512
    # V: ... memoryBudgetInit: memory budget: 512 MiB (writes refused above 460 MiB)

    coraine -db corDB -v      # no container, a machine of 64 GB
    # V: ... memoryBudgetInit: memory budget: 53070 MiB (writes refused above 47763 MiB) - 85% of the machine's RAM

### `--entityCache`

`-ec` · `CORAINE_ENTITYCACHE` · Int · default: `0` (no cache)
· values: 0-1048576 (MiB) · plugin: core · feature: `ENTITY_CACHE`

RAM, in MiB, for the entities read by id, in front of a database outside the broker (`mongoc`). `GET /entities/{id}`,
`.../attrs/{attr}` and `.../attrs/{attr}/value` are served from it when the entity is there, and leave it there when it is not;
when the cache is full the entities read longest ago go out. An entity of five attributes takes about 3 KiB.

- **What is written is read**: a write - of an entity, an attribute, a batch - drops its entities from the cache before the
  database is written and after, and a read that overlaps it keeps nothing. No client is answered with an entity older than
  a write already answered.
- **For one broker on the database.** What another process writes - a second broker, `coraine-import`, a `mongosh` - is not
  seen: an entity in the cache is served as it was. The broker refuses to start with it and `--high-availability`.
- **Queries go to the database**, `GET /entities?id=...` included, and so does what a write reads first.
- `corDB` and `ramDB` hold every entity in RAM: the broker refuses the option with them.
- The cache is part of the [memory budget](#--memorylimit)'s figure; one of more than half the budget is warned about at the start.

Metrics: `ngsild_entity_cache_hits_total`, `ngsild_entity_cache_misses_total`, `ngsild_entity_cache_evictions_total`,
`ngsild_entity_cache_entities`, `ngsild_entity_cache_bytes`.
[What it gains](performance.md#the-entity-cache---entitycache): x2.3 - 2.6 when every entity read is in it, with `--dbCoroutines`.

    coraine --entityCache 256
    # I: ... entityCacheStart: --entityCache: up to 256 MiB of entities read by id kept in RAM

    coraine --database corDB --entityCache 256
    # X: ... --entityCache: corDB has every entity in RAM already

### `--connectionPoolSize`

`-cps` · `CORAINE_CONNECTIONPOOLSIZE` · Int · default: `0` (the CPUs the process may run on, for a store that never waits; 32 otherwise)
· values: 0-200 · plugin: core

The number of worker threads that run requests. With libmicrohttpd it is also the number of the
server's I/O threads (its thread pool); with the built-in server it sizes the connection pool, 16
connections per worker and at least 1024.

0 decides from the store: a request that waits - on MongoDB, on TimescaleDB, on a forwarded request -
holds its worker for the wait, so a store that waits gets 32. A store that never waits (`corDB` or
`ramDB`, with `--troe none` or `corDB`, and no `--distributed`) gets one worker per CPU the process may
run on (its CPU affinity and cgroup quota, not the host's count): more workers than CPUs only take
turns on them. The same in a `COR_OPTIMIZE=size` build ([COR_OPTIMIZE](building-details.md#cor_optimize)).
`/admin/config` shows the number in force.

Without the notification sender ([`--notifyThreads 0`](#--notifythreads)), and for the notifications it does not
send, a notification is sent after the response by the thread that served the request - with libmicrohttpd one
of its I/O threads, with the built-in server a worker or a coroutine - and the thread waits for the receiver's
answer, one notification after the other: with a store that never waits, the CPU count is also the number of
notifications on their way at once, and while a thread waits for a receiver the requests behind it wait too -
with libmicrohttpd every connection that I/O thread serves. A slow receiver holds the thread for as long as
it takes to answer. Measured with corDB on five cores,
16 connections, receivers that answer at once (2026-12-13, [the numbers](performance.md#subscriptions)): 32
workers against the default 5 run 40-42 % more writes a second that notify 10 and 100 subscriptions (13 132
against 9 250, 1 514 against 1 083), and 31 % fewer writes a second that notify nobody (114 334 against
166 875); reads by id within 3 %.

    coraine -db corDB -cps 4

### `--noInline`

`-noInline` · `CORAINE_NOINLINE` · Bool · default: `false` (inline dispatch on, where it applies)
· values: a switch · plugin: core

Hands every request to a worker thread. By default, with a store that never waits (`corDB` or `ramDB`,
with `--troe none` or `corDB`), a request of the `/ngsi-ld/v1/entities` family - or of an API plugin's route
declared `onIoThread`, as NGSIv2's `/v2/entities` routes are - that waits on nothing - no forward, no wait for a bridge service, its `@context` already cached - runs on the I/O thread that
read it, without the two thread switches of the hand-off: about twice the throughput for retrieves and
small queries ([Where a request runs](performance.md#where-a-request-runs)). With any other store
nothing runs inline, and the option changes nothing. It is there for measurements, and as a way out.
Metrics: `ngsild_requests_inline_total`, `ngsild_requests_worker_total`.

    coraine -db corDB -v --noInline
    # V: ... inlineDispatchInit: inline dispatch: off (--noInline) - every request is handed to a worker

### `--cooldownMillis`

`-cms` · `CORAINE_COOLDOWNMILLIS` · Int · default: `0` (none)
· values: 0-86400000 (milliseconds); 0: no default cooldown · plugin: core

After a notification to an endpoint fails, how long, in milliseconds, the subscription sends nothing
more to it: the notifications in that window are dropped, not sent and not queued. It is the default
for a subscription or a context source subscription that does not give `notification.endpoint.cooldown`
itself (TS 104-175 clause 5.2.6.6.1), and applies to change-driven and periodic notifications alike.
The default, 0, gives a subscription with no cooldown of its own none at all, as the specification has
it: `cooldown` is optional and has no default, so every notification is tried. A periodic subscription
cools down after its first failure too, as a change-driven one does. A PATCH of the subscription ends a
running cooldown, whatever it changes: the next notification is tried. A registration's forwards are not
affected: they cool down only by the registration's own `management.cooldown`, which a PATCH of the
registration ends the same way. A forward declined for a cooldown is not counted, and does not restart it.

    coraine -db corDB --cooldownMillis 30000
    # three changes, the endpoint down: timesSent 1, timesFailed 1 (with the default 0: 3 and 3)

### `--entityMapMemory`

`-entityMapMemory` · `CORAINE_ENTITYMAPMEMORY` · Int · default: `64` (MiB)
· values: 0-65536 (MiB); 0: no cap, and no automatic EntityMaps · plugin: core

The memory all EntityMaps may hold together, in MiB - an entity id and its sources, about 70 bytes plus
the id each. When a new map does not fit, the expired maps go first, then the automatic maps used
longest ago; a map a client asked for is never evicted. An automatic map that still does not fit is
not made (the query is paginated without one); a map a client asked for (`?entityMap=true`, `POST
/ngsi-ld/v1/entityMaps`) is refused with 403 `TooManyResults`. 0 removes the cap and turns the
automatic maps off. Metrics: `ngsild_entity_map_bytes`, `ngsild_entity_map_store_size`.
[EntityMaps](installation.md#entitymaps).

    coraine -db corDB -v --entityMapMemory 0
    # V: ... main: EntityMap memory: 0 MiB (no cap, no automatic EntityMaps)

## The HTTP server

### `--httpServer`

`-hs` · `CORAINE_HTTPSERVER` · String · default: `mhd` when the broker is built with libmicrohttpd, else
`builtin` · values: `mhd`, `builtin` - one the broker is built with · plugin: core

The HTTP server the broker runs: `mhd` (libmicrohttpd) or `builtin` (corHttp). A broker carries one of
them or both, as it was built (`cmake -DCOR_HTTP_SERVER=mhd|builtin|both`,
[Choosing the HTTP server](building-details.md#choosing-the-http-server)); `coraine -V` says
`httpServers: mhd builtin` for both, and `httpServer:` the one it would run with the options and environment
given. A running broker says the same on `GET /build` (`build.httpServer`, `build.httpServers`).

A server the broker is not built with stops the start with exit code 1. So do the options that need
libmicrohttpd with `--httpServer builtin` in a broker built with both: `--https` (TLS) and `--policyApiPort`
(a second port). A broker with one server needs no `--httpServer`; naming that server is accepted.

    coraine -db corDB --httpServer builtin
    CORAINE_HTTPSERVER=builtin coraine -db corDB
    coraine -V | grep ^httpServer
    # httpServer: mhd
    # httpServers: mhd builtin

## Built-in HTTP server (corHttp)

Options that act on a broker running the built-in HTTP server (`--httpServer builtin`, or a build with it
alone; `coraine -V` says `httpServer: builtin`). A broker running libmicrohttpd (`httpServer: mhd`) accepts
them, so a deployment does not have to know which server its binary carries
([Choosing the HTTP server](building-details.md#choosing-the-http-server)).

### `--httpLoops`

`-hl` · `CORAINE_HTTPLOOPS` · Int · default: `0` (one per CPU the process may run on, at most 4)
· values: 0-64 · plugin: core (acted on by the built-in HTTP server and by the cor:// listener)

The number of event loops sharing the HTTP port, each on a thread of its own. 0 takes one per CPU the
process may run on (its CPU affinity and cgroup quota), at most 4: four loops on eight cores scale
nearly linearly and keep the tail latency under half a millisecond, eight add 16 % throughput for seven
times the p99; more loops than CPUs is slower than one. A value given is used as it is, up to 64.

With libmicrohttpd the HTTP server has no loops of the broker's and ignores it. On either build, the
cor:// listener (`--corPort`) runs this many loops, at most 16. `/admin/config` shows the number in
force.

    coraine -db corDB -hl 1

## libmicrohttpd HTTP server (the default build)

Options that act on a broker running libmicrohttpd (a build with it - `cmake -DCOR_HTTP_SERVER=mhd`, the
default, or `both` - and `--httpServer mhd`, its default; `coraine -V` says `httpServer: mhd`). A broker
running the built-in HTTP server accepts them and ignores them.

### `--httpConnectionMemory`

`-hcm` · `CORAINE_HTTPCONNECTIONMEMORY` · Int · default: `12` (kB)
· values: 4-1024 (kB) · plugin: core (acted on by the libmicrohttpd HTTP server)

The memory libmicrohttpd gives each connection, in kB: a request's line and headers - the method, the
URL with its query, every header - must fit in it. At 12 kB that is headers up to about 11 kB and a URL
up to about 9 kB; at 32 kB (libmicrohttpd's own default) more than 20 kB. A request that does not fit is
refused by the server itself, before it reaches the broker, with its own short HTML body: 431 for its
headers, 414 for its URL. The log says so, at most once a second:
`a request was refused with 414 by the HTTP server: its URL exceeds the connection memory (4 kB, --httpConnectionMemory) - a long query fits in the body of POST /ngsi-ld/v1/entityOperations/query; or raise --httpConnectionMemory`.

The memory is cleared after every request, so it is a cost on every request: 12 kB instead of 32 kB is
worth 2-3 % of a core on small requests
([The HTTP server's connection memory](performance.md#the-http-servers-connection-memory)). A long
query fits in the body of `POST /ngsi-ld/v1/entityOperations/query`, which has no URL limit; a large
access token (1.5-4 kB) fits in 12 kB with the other headers. [Request size](installation.md#request-size).

    coraine -db corDB -hcm 4
    curl -i "localhost:1026/ngsi-ld/v1/entities?id=$(seq -f 'urn:ngsi-ld:T:%05g' -s, 1 300)"
    # HTTP/1.1 414 URI Too Long

## @contexts

The JSON-LD side of the broker's identity: the @context a request without one of its own is expanded
with, and the free-form JSON the broker adds to its own description on `/ngsi-ld/v1/info/sourceIdentity`.

### `--defaultUserContext`

`-duc` · `CORAINE_DEFAULTUSERCONTEXT` · String · no default - a request without a user @context is expanded with the core context alone
· values: a URL (`http://`, `https://`), a file path, or `file://<path>` · plugin: core

The @context used wherever no user @context is given: a request without a `Link` header (and, for
`application/ld+json`, without `@context` in the body), the bridge configuration read at startup, a
sample arriving on a bridge transport, the auth plugin's expansion of policy terms. The core context
still sits last in the chain and wins term by term, so the default context only adds terms.
A response to a request that brought no @context names it in its `Link` header.

A URL is kept as given and downloaded the first time it is needed, like any other @context - it is not
checked at start. A request that needs it while it cannot be downloaded is answered `504`
`LdContextNotAvailable` (`unable to retrieve @context from '<url>'`).

A file is read and parsed at start, then hosted by the broker as
`<advertised endpoint>/ngsi-ld/v1/jsonldContexts/defaultUserContext` (kind `Hosted`), and that URL is the
default. The advertised endpoint is `--httpEndpoint`, else the auto-detected LAN address. The file
must be a JSON object with an `@context` member that is an object or an array. Refused at start:

    X: ... main: --defaultUserContext: the file '<path>' cannot be read
    X: ... main: --defaultUserContext: '<path>' is not a JSON-LD @context document - a JSON object with "@context" (an object or an array)
    X: ... main: --defaultUserContext: the @context in '<path>' cannot be used

The DDS mapping tool's `dds-context.jsonld` is such a file ([DDS and ROS 2](dds.md)).

    coraine --database corDB --defaultUserContext my-context.jsonld
    curl localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:Room:1
    # Link: <http://192.168.1.138:1026/ngsi-ld/v1/jsonldContexts/defaultUserContext>; rel="http://www.w3.org/ns/json-ld#context"; ...

### `--contextSourceExtras`

`-csx` · `CORAINE_CONTEXTSOURCEEXTRAS` · String · default: `/opt/seamware/etc/contextSourceExtras.json` (`$SEAMWARE_ETC_DIR/contextSourceExtras.json` when `SEAMWARE_ETC_DIR` is set)
· values: the path of a JSON file, at most 1 MiB · plugin: core

A JSON file whose content `GET /ngsi-ld/v1/info/sourceIdentity` renders as `contextSourceExtras`
(NGSI-LD § 5.2.6.5.6), verbatim: it is never expanded as JSON-LD. Read once, at start. Any JSON value is
accepted.

The default file is the one the installation writes (version, git SHA and build time of the build);
when it is missing, nothing is rendered and there is no error. A file named with the option must be
there and valid - refused at start:

    X: ... contextSourceExtrasLoad: --contextSourceExtras: cannot open '<path>'
    X: ... contextSourceExtrasLoad: contextSourceExtras: '<path>' empty or too large (max 1 MiB)
    X: ... contextSourceExtrasLoad: contextSourceExtras: '<path>' is not valid JSON

(The size and JSON checks apply to the default file too.)

    echo '{"site":"plant-3","operator":"ops@example.org"}' > extras.json
    coraine --database corDB --contextSourceExtras extras.json
    curl localhost:1026/ngsi-ld/v1/info/sourceIdentity
    # {..., "contextSourceExtras":{"site":"plant-3","operator":"ops@example.org"}}

## Subscriptions and notifications

How notifications are filtered and delivered, and how often the delivery statistics of the
subscriptions are written to the database.

### `--notifyValueChangeOnly`

`-nvco` · `CORAINE_NOTIFYVALUECHANGEONLY` · Bool · default: `false`
· values: a flag · plugin: core

Suppresses the notification of an entity update that changed no attribute value. An update notifies
only when an attribute was created or deleted, or when the `value` of an attribute (of any of its
datasetId instances, or an instance added or removed) differs from what it was. A change to a
sub-attribute (`unitCode`, `observedAt`, ...) or to the timestamps alone does not notify. Creations
and deletions always notify. Off by default: NGSI-LD notifies every update that matches.

    coraine --database corDB --notifyValueChangeOnly
    # PATCH {"temperature":21} on a temperature of 21               -> no notification
    # PATCH {"temperature":{"value":21,"unitCode":"CEL"}}            -> no notification
    # PATCH {"temperature":22}                                       -> notification

### `--notifyThreads`

`-notifyThreads` · `CORAINE_NOTIFYTHREADS` · Int · default: `-1`
· values: -1 (one per two CPUs the process may run on, at most 64; on one CPU with the built-in server on one loop: on that loop), 0-64 · plugin: core · build: `COR_FEATURE_NOTIFY_ASYNC` (on)

The notification sender: threads of their own that send the HTTP notifications (`http://`, `https://`
endpoints). The thread that served a write matches the subscriptions and renders each notification - as
without the sender - and hands it over; it does not wait for the receiver. Each sender thread is an event
loop with many notifications on their way at once (`--notifyInFlight`): a connect, a TLS handshake, a
write, a wait for the answer all overlap, and a slow receiver holds up its own notifications, not the
writes, nor the notifications to other receivers. When the answer is there the subscription's
`timesSent`, `lastSuccess`, `lastFailure` and the rest are counted on the sender's thread - a GET of the
subscription right after the write may not show it yet.

- **Order per subscription**: the notifications of one subscription go out one at a time, each when the one
  before it is answered (or failed), in the order of the writes - an action goal's events, a service's value
  before its reply. Those of different subscriptions go out at once, in any order: one write notifying two
  subscriptions can reach their receivers in either order. A subscription notified faster than its receiver
  answers has its notifications wait for it, at most one round trip of that receiver each.
- **Nothing is dropped**: a write whose notification finds the sender holding `--notifyQueue` waits for
  room.
- **What is not sent by it**: MQTT (`mqtt://`, `mqtts://`) and WebSocket notifications, event streams,
  the notifications of a subscription on a Context Source registration, periodic notifications and
  those of a subscription on a Snapshot - each as before, by the thread that has it.

**On the HTTP loop**: the default (`-1`) on a broker that may run on one CPU only, with the built-in server
(`--httpServer builtin`) on one loop (`--httpLoops`, one on one CPU) and no cor:// listener (`--corPort`): the
sender is no thread of its own but a coroutine of that loop - a thread of its own would only share the CPU with
the loop, each notification handed from one to the other. The same rules as above: the order per subscription,
the limits (`--notifyInFlight`, `--notifyQueue`), nothing dropped. A notification of a write the loop served
goes out at once, with no hand-over; one from any other thread (a worker) waits in the sender's queue for the
loop. Full (`--notifyQueue`), the sender holds back the writes that bring more: a write whose notifications
find no room has been answered already, and its *connection* is not read again until they are handed over -
that client's next request waits, the other connections are served meanwhile (a sender thread, full, stops the
whole loop). The writes waiting for room get it in the order they came: a place an answered notification frees
goes to the first one waiting, never to a write that arrives meanwhile. At the stop the sender finishes what it holds on the loop before the HTTP server stops. `--notifyThreads 1`
asks for the thread instead. With the broker on one core, a PATCH that notifies one subscriber: the measurement is
in [performance](performance.md#the-notification-sender-on-the-http-loop-one-core).

`0` - no sender: each notification is sent by the thread that served the write, one after the other, and
the thread waits for each receiver's answer (with libmicrohttpd that thread is one of its I/O threads,
and every connection it serves waits with it - [`--connectionPoolSize`](#--connectionpoolsize)).

With subscriptions on single entities, one thread per two CPUs is the fastest, or within 14 % of it, in all but one of the
situations measured on two, four and eight cores. With nine subscriptions on a type, each notified of every write, one per CPU sends
20 % more on four cores: [performance](performance.md#how-many-sender-threads).

A subscription's notifications go out on one of the threads, the one with the fewest subscriptions that have any; while more wait, the
subscription moves to a thread with at least two fewer.

    coraine --database corDB                       # one sender thread per two CPUs
    coraine --database corDB --notifyThreads 2     # two, each with its own notifications on their way
    coraine --database corDB --notifyThreads 0     # no sender

### `--notifyInFlight`

`-notifyInFlight` · `CORAINE_NOTIFYINFLIGHT` · Int · default: `128`
· values: 1-10000 · plugin: core · build: `COR_FEATURE_NOTIFY_ASYNC` (on)

The notifications a sender thread has on their way at once - each on a connection of its own, so also the
connections to the receivers a sender thread opens at most. The client keeps `--notifyThreads` times this many
idle connections to a receiver for the next notifications (at least 4). Not used with `--notifyThreads 0`.

A connection is an open file, and so is each client's. The broker raises its limit on open files at start, to the hard
limit of its process (`ulimit -Hn`, at most 1048576), and the notifications of all the sender threads together get half
of it: where `--notifyThreads` times `--notifyInFlight` is more, fewer go out at once per thread, and a line in the log
says how many. The others wait in the queue.

    coraine --database corDB --notifyInFlight 256
    docker run --ulimit nofile=65536:65536 ...     # the limit, where the container's is lower

### `--notifyQueue`

`-notifyQueue` · `CORAINE_NOTIFYQUEUE` · Int · default: `20000`
· values: 1-10000000, at least `--notifyInFlight` · plugin: core · build: `COR_FEATURE_NOTIFY_ASYNC` (on)

The notifications a sender thread holds - waiting for a connection, and on their way. A write whose
notification finds its sender thread holding this many waits until one is answered: receivers slower than
the writes slow the writes down, and no notification is dropped. Each held notification is a copy of the
request - its URL, its headers, its body - in the heap. Not used with `--notifyThreads 0`.

    coraine --database corDB --notifyQueue 100000

### `--insecureNotif`

`-insecureNotif` · `CORAINE_INSECURENOTIF` · Bool · default: `false`
· values: a flag · plugin: core

Turns off the certificate verification of the broker's outgoing TLS connections, so an `https://`
endpoint with a self-signed (or otherwise unverifiable) certificate is accepted. By default the peer is
verified against the system CA store, and a notification to such an endpoint fails (the subscription's
`status` becomes `failed`). The setting is process-wide: it covers every outgoing HTTPS request of
the broker - notifications, requests forwarded to Context Sources, @context downloads - not
notifications alone. With `--bridges mqtt` it also accepts the certificate of an `mqtts://` endpoint
([The MQTT bridge](mqtt-bridge.md)), with `--bridges kafka` that of a Kafka server ([The Kafka bridge](kafka-bridge.md)). Meant for endpoints inside a trusted network.

    coraine --database corDB --insecureNotif

### `--subStatsFlushInterval`

`-ssfi` · `CORAINE_SUBSTATSFLUSHINTERVAL` · Int · default: `60`
· values: 0-86400 (seconds) · plugin: core

The delivery statistics of every subscription (`timesSent`, `timesFailed`, `lastNotification`,
`lastSuccess`, `lastFailure`) are counted in RAM and written to the database every this many seconds,
for every tenant - the regular subscriptions, the subscriptions on Context Source registrations, the
periodic ones, and the subscriptions on Snapshots. So are the counters of every Context Source
registration (`timesSent`, `timesFailed`, `lastSuccess`, `lastFailure`: the requests forwarded to it,
TS 104-175 clause 5.2.6.5.3), stored with the registration. `0` writes them only when asked:
`POST /admin/subStats/flush` (`--apiPlugins admin`) does it at any time. A graceful stop (`SIGTERM`,
`SIGINT`) always writes them, after the last notification and forward, so a restart loses none of
them; the interval decides how much a crash (`SIGKILL`, power loss) loses. A `GET` of a subscription
or a registration answers from RAM, so it is always current; a broker that starts goes on counting
from the stored values. With MongoDB the counts are added (`$inc`), not overwritten, so brokers that
share the database (HA) add theirs up.

    coraine --database corDB --subStatsFlushInterval 10

## Service Execution

How long ended [Service Executions](service-execution.md) are kept - whichever limit is reached first. Only
top-level executions count: a child of a combined or grouped execution goes with its parent, never
before it.

### `--executionRetention`

`-executionRetention` · `CORAINE_EXECUTIONRETENTION` · Int · default: `3600`
· values: 1-2592000 (seconds) · plugin: core

An ended execution is deleted this long after it ended, a combined or grouped one with its children. Checked
every 5 seconds. A running execution is never deleted - it fails at its registration's `executionTimeout`.

    coraine --database corDB --executionRetention 600

### `--executionMaxEnded`

`-executionMaxEnded` · `CORAINE_EXECUTIONMAXENDED` · Int · default: `1000`
· values: 0-10000000 · plugin: core

At most this many ended executions are kept per tenant: when one more ends, the one that ended first is
deleted (with its children). A broker restarted with a lower number cuts the store down to it at its first
check, 5 seconds after the start. `0`: no cap - only `--executionRetention`. Every execution is a document
of the database: a broker that runs thousands a second keeps its store - and its memory, with corDB - in
check with this.

    coraine --database corDB --executionMaxEnded 10000

## Distributed operations

Forwarding to the Context Sources registered with `POST /ngsi-ld/v1/csourceRegistrations`: whether it
happens, how long a source is waited for, how the broker names itself to other brokers, how the
parts of an entity held by several sources are put together, how such queries are paged, and whether they may be
ordered. See
[Response size - Distributed queries](installation.md#distributed-queries) and
[EntityMaps](installation.md#entitymaps).

### `--distributed`

`-dist` · `CORAINE_DISTRIBUTED` · Bool · default: `false`
· values: a flag · plugin: core

Turns forwarding on. With it, every entity operation is matched against the registrations and
forwarded to the Context Sources that match; `GET /types` and `/attributes` are forwarded too; a
subscription whose entities a registration covers is also created on that source (§ 10.5.2.4), with
this broker's advertised endpoint as the callback. These subordinate subscriptions follow the
registrations (§ 10.5.2.4): one is created when a matching registration is created, or PATCHed so
that it matches; PATCHed at the source when a registration's change narrows its entities differently;
deleted when the registration is deleted, or PATCHed so that it no longer matches - another type, or no
`createSubscription` in its operations; and deleted at the old endpoint and created at the new one when
a registration's endpoint or tenant changes. Without `--distributed` none is made.

Off by default: the matching costs a registration lookup on every entity operation, and most
deployments hold their data locally. Without it the Registry API (create, update, delete, query and
discover registrations, § 12) works the same, and nothing is forwarded - registrations can be made
before forwarding is turned on. With it, and at least one registration, a request to
`/ngsi-ld/v1/entities` always runs on a worker thread (never inline on the I/O thread).

    coraine --database corDB --distributed
    # a registration of type Room at http://localhost:19622, the Room there:
    # GET /ngsi-ld/v1/entities/urn:ngsi-ld:Room:7  -> 200 (without --distributed: 404)

### `--distOpTimeout`

`-dtmo` · `CORAINE_DISTOPTIMEOUT` · Int · default: `5000`
· values: 1-600000 (milliseconds) · plugin: core

How long the broker waits for the answer to a request it forwards to a Context Source whose
registration has no `timeout` of its own (§ 5.2.6.6.6 - a registration's `timeout` wins). The forwards of
one query run in parallel and wait together, for the longest `timeout` among their registrations, or
this value when none has one. A source that does not answer in time is left out of the answer, which
says so in an `NGSILD-Warning` header. It is also the default of any other outgoing HTTP request that
sets no timeout of its own. Not covered: notifications (10 s, or the subscription's
`endpoint.timeout`) and @context downloads (10 s). The time to connect is a separate 5 s.

    coraine --database corDB --distributed --distOpTimeout 1000
    # a source that takes 3 s: the query answers after 1 s with its local matches and
    # NGSILD-Warning: 199 127.0.0.1:19632 "No response was received from the registration endpoint within the timeout period"

### `--csourceAlias`

`-csourceAlias` · `CORAINE_CSOURCEALIAS` · String · no default - the authority (`host:port`) of the advertised endpoint: `--httpEndpoint`, else the auto-detected LAN address; `<program name>:<port>` when the endpoint has none
· values: a name, unique per broker · plugin: core

The broker's `contextSourceAlias` (§ 9.7): the name it adds to the `Via` header of every request it
forwards, and finds in the `Via` header of a request that has already passed through it. It is
also the `contextSourceAlias` on `GET /ngsi-ld/v1/info/sourceIdentity` and the end of its `id`
(`urn:ngsi-ld:ContextSource:<alias>`). With an `NGSILD-Tenant` it is `<alias>:<tenant>`.

Loop detection treats a registration whose source answers with this broker's alias as pointing back at
this broker, and does not forward to it. So the alias must differ between brokers that forward to each
other: two brokers with the same alias never forward to one another.

    coraine --database corDB --csourceAlias broker-a
    curl localhost:1026/ngsi-ld/v1/info/sourceIdentity -H 'NGSILD-Tenant: t1'
    # {"id":"urn:ngsi-ld:ContextSource:broker-a:t1", ..., "contextSourceAlias":"broker-a:t1", ...}

### `--noSplitEntities`

`-noSplitEntities` · `CORAINE_NOSPLITENTITIES` · Bool · default: `false`
· values: a flag · plugin: core

Changes how a distributed query treats an entity held by several sources. By default (split entities,
standard NGSI-LD) the broker collects the ids of the matches from every source, assembles each entity
from all its parts, and applies the query's filters to the assembled entity. With `--noSplitEntities`
each entity is taken as lying wholly at one source: the query is forwarded as it is, with its `offset`
and `limit`, the answers are merged, and an entity that comes from more than one place is kept once -
the first answer that has it, the local store first. The URL parameter `?splitEntities=true|false`
decides for one request. Needs `--distributed` to have any effect.

    coraine --database corDB --distributed --noSplitEntities
    # Room:7 with humidity here and temperature at the source:
    #   default:            [{"id":"urn:ngsi-ld:Room:7", "humidity":..., "temperature":...}]
    #   --noSplitEntities:  [{"id":"urn:ngsi-ld:Room:7", "humidity":...}]

### `--subSplitEntities`

`-sse` · `CORAINE_SUBSPLITENTITIES` · Bool · default: `false`
· values: a flag · plugin: core

The deployment's default of a Subscription's `splitEntities` (TS 104-175 § 5.2.6.5.2): with it, a Subscription
that has no `splitEntities` member has split entities - an entity may be held in parts, by this broker and its
Context Sources. A Subscription's own `splitEntities` always decides for it. A query's default is a different
setting, [`--noSplitEntities`](#--nosplitentities).

A Subscription with split entities, fanned out to the Context Sources (`--distributed`):

- its subordinate subscriptions get no `q`, `geoQ` or `scopeQ`, and no `notification.attributes`, `pick` or
  `omit` - a source holding a part of an entity cannot evaluate them. They notify `normalized`, with
  `sysAttrs` (what the merge of the parts needs), without `join`, `joinLevel`, `endpoint.accept` or the
  NGSIv2 renderings - those the broker applies when it notifies the subscriber.
- a source's notification is not passed on as it is: each entity in it is assembled from the part it
  notified, the local part and the parts of every other source registered for it (§ 8.5.3), one request per
  source and entity. The Subscription's `q`, `geoQ` and `scopeQ` decide on the assembled entity; what matches
  is notified as one of the Subscription's own notifications (its format, attributes, pick/omit, join). An
  entity an exclusive source fails to give is left out of the notification (a warning in the log).
- a PATCH that changes `splitEntities` deletes each subordinate and creates it again; a PATCH of `q`, `geoQ` or
  `scopeQ` alone sends the subordinates nothing.

Without split entities a subordinate carries the Subscription's filters, and the sources' notifications are
passed on as they arrive. Needs `--distributed` to have any effect. What a notification costs either way:
[Performance](performance.md#a-subscription-with-split-entities).

    coraine --database corDB --distributed --subSplitEntities
    # Room urn:R1: temperature at CP1, humidity at CP2, floor here; a Subscription on this broker with
    # q=temperature>20;humidity<50;floor==3 and no splitEntities. CP2's humidity goes to 40:
    #   --subSplitEntities:  notified - urn:R1 with temperature 25, humidity 40 and floor 3
    #   default:             not notified - CP2's subordinate has the q, and CP2 holds no temperature
    # (test/funcTests/cases/distsub_split_entities.test runs this case)

### `--orderDistributed`

`-od` · `CORAINE_ORDERDISTRIBUTED` · Bool · default: `false`
· values: a flag · plugin: core

Accepts `orderBy` on a query that is not limited to the local scope. By default, as TS 104-175 § 10.4.3.4
and § 11.3.3.4 have it, a query with `orderBy` and without `local=true` is refused with 400
BadRequestData, title "Ordering outside the local scope". With `--orderDistributed` it is accepted: with
`--distributed`, the local matches and the Context Sources' are merged and then ordered; without it, the
query is local anyway. Query Entities (`GET /entities`, `POST /entityOperations/query`) and Query Temporal
Evolution of Entities (`GET /temporal/entities`, `POST /temporal/entityOperations/query`). A query on a
Snapshot (`NGSILD-Snapshot`) forwards nothing and is ordered either way. See
[Ordering and the local scope](installation.md#ordering-and-the-local-scope).

    coraine --database corDB --distributed --orderDistributed
    curl 'localhost:1026/ngsi-ld/v1/entities?type=Room&orderBy=temperature'
    #   default:             400 {"title":"Ordering outside the local scope", ...}
    #   --orderDistributed:  200, the local and the sources' Rooms, by temperature

### `--autoEntityMaps`

`-autoEntityMaps` · `CORAINE_AUTOENTITYMAPS` · String · default: `distributed`
· values: `none`, `distributed`, `all` · plugin: core · build: `COR_FEATURE_AUTO_ENTITY_MAP`

Which `GET /ngsi-ld/v1/entities` queries get an EntityMap that the client did not ask for, when their
first page (`offset` 0) has more after it. The map's URI comes in `NGSILD-EntityMap`, and the
`Link` `rel="next"` pages through it.

- `distributed` - the distributed queries only: the sources are not asked for `offset` / `limit`, so
  without a map there is no correct second page.
- `all` - local queries too. A local query pages in the store already (`pageAfter`), and a map makes
  its first page cost much more ([performance.md](performance.md#what-automatic-entitymaps-cost)).
- `none` - a map only when the client asks for one (`?entityMap=true`).

`--entityMapMemory 0` turns automatic EntityMaps off whatever this says. Any other word is refused at
start:

    X: ... main: --autoEntityMaps: '<word>' is none of none, distributed, all

The details - what is not mapped, the headers, the sources' own maps - are in
[EntityMaps](installation.md#entitymaps). A build with `-DCOR_FEATURE_AUTO_ENTITY_MAP=OFF` accepts the
option and ignores it.

    coraine --database corDB --autoEntityMaps all
    # GET /ngsi-ld/v1/entities?type=Room&limit=2 with 3 Rooms:
    # NGSILD-EntityMap: /ngsi-ld/v1/entityMaps/urn:ngsi-ld:EntityMap:dd741ef40001

## High availability

Several broker instances behind a load balancer, sharing one database: each keeps its subscriptions,
registrations and @contexts cached in RAM, and this keeps those caches in step with what the other
instances write. Everything about the setup is in [High Availability](high-availability.md).

### `--high-availability`

`-ha` · `CORAINE_HIGH_AVAILABILITY` · String · no default - off: each instance knows only what it wrote itself and what it loaded at start
· values: `mongo`, `peers`, `mongo,peers` · plugin: core (both need the `mongoc` database plugin; `peers` also a cor:// port)

How the instances learn of each other's subscription, registration and @context changes. Snapshots are
not synchronised.

- `mongo`: the instance watches the whole MongoDB deployment with one change stream, opened at start
  before the caches are loaded, and applies every subscription, registration and @context change it
  reports. Needs a replica set. A client that writes on one instance and reads on another at once may
  not see its write there yet.
- `peers`: the instances push their changes to each other. The one that writes sends the id of what it
  wrote to every other one over cor://, in parallel, and answers its client once they have
  acknowledged, or after [`--haAckTimeout`](#--haacktimeout). Each re-reads the item from the shared
  database: a push carries no content. Any MongoDB, a replica set or not. A client that writes on one
  instance and reads on another at once sees its write. Each instance needs:
  - a [`--corPort`](#--corport) - the other ones reach it there;
  - its own [`--csourceAlias`](#--csourcealias) - its name in the group;
  - an address the others reach it at - its cor:// address is that host and the `--corPort`: the host of
    [`--haHost`](#--hahost), else the host of [`--httpEndpoint`](#--httpendpoint) (by default the LAN address
    the broker detects).

  The group is kept in the MongoDB collection `haMembers` of the [`--globalDb`](#--globaldb) database: each instance
  holds a 30 s lease there, renewed every 10 s. Entity writes are never pushed - they are not cached.
- `mongo,peers`: both. Each change arrives twice, and each arrival is a re-read of the same item.

Refused at start:

- a database plugin that cannot report another instance's writes (`corDB`, `ramDB`):

      X: ... haInit: -ha mongo needs a database plugin that can report what another broker instance wrote; the 'corDB' plugin cannot. Point the broker at a shared database
      X: ... haPeersInit: -ha peers keeps the group's members in the database the brokers share, and the 'corDB' plugin keeps none - use '--database mongoc'

- a temporal store inside the process (`--troe corDB`, `--troe ramDB`); `--troe timescale` and
  `--troe none` are accepted:

      X: ... haInit: -ha peers needs a temporal store shared by every broker instance; '--troe corDB' keeps the history inside each broker, ...

- `peers` without a `--corPort`:

      X: ... haPeersInit: -ha peers: the brokers of the group reach each other over cor:// - give this one a --corPort

- `peers` where another member of the group already has this instance's address - two instances with the same
  `--httpEndpoint` host (a Service URL) need a `--haHost` each:

      X: ... haPeersInit: -ha peers: 'b1' and this broker ('b2') have the same address, cor://coraine.example.com:2026 - each broker of the group needs its own (--haHost)

  or its `--csourceAlias` (refused by the others, and logged by both).
- for `mongo`: a MongoDB that is not a replica set, or a change stream that cannot be opened (the privileges -
  [High Availability - Requirements](high-availability.md#requirements)), then
  `X: ... main: unable to start the HA channel 'mongo'`.
- any other value:

      X: ... haInit: -ha 10.0.0.1:7000: '10.0.0.1:7000' is not an HA channel - 'mongo' (MongoDB change streams, a replica set), 'peers' (...), or both: 'mongo,peers'

Three instances on one host, sharing a MongoDB that is not a replica set:

    coraine --port 1026 --corPort 2026 --csourceAlias b1 --httpEndpoint http://10.0.0.5:1026 --high-availability peers
    coraine --port 1027 --corPort 2027 --csourceAlias b2 --httpEndpoint http://10.0.0.5:1027 --high-availability peers
    coraine --port 1028 --corPort 2028 --csourceAlias b3 --httpEndpoint http://10.0.0.5:1028 --high-availability peers

On a replica set, the change stream as the only channel:

    coraine --dbURI "mongodb://db1,db2,db3/?replicaSet=rs0" --high-availability mongo

### `--haHost`

`-haHost` · `CORAINE_HAHOST` · String · default: the host of `--httpEndpoint` · plugin: core
(with `--high-availability peers`; not in a build with `COR_FEATURE_HA_PEERS=OFF`)

The host - a name or an address, IPv4 or IPv6 (with or without brackets) - the other brokers of the `peers` group reach
this one at, on its [`--corPort`](#--corport). Needed where `--httpEndpoint` names what the clients use, the
same for every instance - a load balancer, a Kubernetes Service - rather than the instance itself: the
instances would all have one address, and the second to start is refused.

    coraine --httpEndpoint https://coraine.example.com --haHost 10.0.0.6 --corPort 2026 --csourceAlias b2 --high-availability peers

### `--haAckTimeout`

`-haAckTimeout` · `CORAINE_HAACKTIMEOUT` · Int (milliseconds) · default `100` · range 1-60000 · plugin: core
(with `--high-availability peers`; not in a build with `COR_FEATURE_HA_PEERS=OFF`)

How long an instance that wrote a subscription, registration or @context waits for the others to acknowledge
the change before it answers its client anyway. An instance that did not acknowledge in time is marked
down: what it misses from then on is kept for it (up to 1024 changes, past that a full resynchronisation)
and sent when it answers again - it is tried again after 1 s, 2 s, 4 s, then every 8 s.

The timeout is the most a write waits for a group member in trouble; a healthy group acknowledges in far
less. A short timeout keeps the writes fast while one instance is in trouble, and marks an instance down
sooner when it is only slow.

    coraine --corPort 2026 --csourceAlias b1 --high-availability peers --haAckTimeout 250

## Bridges

Bridges connect the broker to peers that do not speak NGSI-LD (DDS and ROS 2, MQTT, Kafka, Modbus, CKAN, ...),
each one a plugin. The options here load them, name their configuration file, and set how a write that
calls a service on the other side waits for its reply. The configuration file itself is documented
with each bridge: [DDS and ROS 2](dds.md), [The MQTT bridge](mqtt-bridge.md),
[The Kafka bridge](kafka-bridge.md), [The Modbus bridge](modbus-bridge.md), and the bridge repositories
([corDdsBridge](https://github.com/SEAMWARE-cor/corDdsBridge), [corMqttBridge](https://github.com/SEAMWARE-cor/corMqttBridge),
[corModbusBridge](https://github.com/SEAMWARE-cor/corModbusBridge), [corCkanBridge](https://github.com/SEAMWARE-cor/corCkanBridge)).

### `--bridges`

`-br` · `CORAINE_BRIDGES` · String · no default - no bridge is loaded
· values: a comma-separated list of bridge plugins, at most 8 - short names resolve to `/opt/seamware/plugins/bridge/<name>.so` (`$SEAMWARE_PLUGIN_DIR/bridge/<name>.so`), a name with a `/` is a path · plugin: core

Loads the bridge plugins. `coraine -u` lists the ones installed (the image: `aas`, `cep`, `ckan`, `dds`,
`loopback`, `modbus`, `mqtt`, and `opcua` when built with `OPCUA=on`; `loopback` has no transport and serves the tests; `cep` neither - it is corCep's rule engine, in process:
[The rule engine in the broker](cep-plugin.md)). A plugin's own options are added to the
command line and to `coraine -u` under `Bridge (<name>) plugin options:`. The transports are opened last
in the startup, once everything else is up. `GET /version` lists the loaded bridges under `bridges`.
With `mqtt`, subscriptions can notify `mqtt://` and `mqtts://` endpoints; with `cep`, `inproc://cep/...`
(corCep's own). Refused at start - a plugin
that is not there, or whose `init` fails:

    bridge plugin 'nosuch' (/opt/seamware/plugins/bridge/nosuch.so): not found
    X: ... bridgesInit: init failed for bridge plugin '<name>'

    coraine --database corDB --bridges dds,mqtt --bridgeConfig /etc/coraine/bridges.json

### `--bridgeConfig`

`-brc` · `CORAINE_BRIDGECONFIG` · String · default: `/opt/seamware/etc/bridges.json` if it exists (`$SEAMWARE_ETC_DIR/bridges.json` when `SEAMWARE_ETC_DIR` is set)
· values: the path of a JSON file, at most 4 MiB · plugin: core

The bridge configuration file: the Channels (which endpoint of which bridge maps to which entity
attribute) and each bridge's own settings. It is read at start, and its path is handed to every loaded
bridge. A file named with the option and missing stops the broker; the default file missing means no
Channels from a file, and no error. Without `--bridges` the option is not used at all - not even
checked. Refused at start:

    X: ... channelConfigLoad: --bridgeConfig: cannot read '<path>'
    X: ... channelConfigLoad: the bridge configuration '<path>' is empty or improbably large

    coraine --database corDB --bridges dds --bridgeConfig dds.json

### `--ddsSync`

`-ddsSync` · `CORAINE_DDSSYNC` · Bool · default: `false`
· values: a flag · plugin: core

Makes waiting for the reply the default of a write to a service attribute (an attribute that calls a
service on a bridge: a DDS or ROS 2 service, for one). A waiting write calls the service before the
value is stored, waits up to `--ddsSyncTimeout` for the reply, and stores value and reply together. A
reply that does not come in time: the value is stored, the answer is `202`, and the reply lands in the
attribute when it comes. Without waiting, the service is called after the write, the answer is the
write's own, and the reply lands later.

The URL parameter `?ddsSync=true` or `?ddsSync=false` decides for one request, whatever this option
says. Only the three entity PATCH forms act on it, and only for a PATCH of one attribute; every other
route accepts the parameter and ignores it. Any other value than `true` / `false` is `400`
(`'ddsSync' must be 'true' or 'false'`), when the broker has a Channel that writes out. Not DDS-only:
it applies to the services of every bridge. A waiting request holds a worker thread; `--ddsSyncWaitMax`
caps how many do. Action goals do not depend on it: they always wait (see `--ddsSyncTimeout`).

    coraine --database corDB --bridges dds --ddsSync
    # PATCH /ngsi-ld/v1/entities/{id}/attrs?ddsSync=false   - this one does not wait

### `--ddsSyncTimeout`

`-ddsSyncTimeout` · `CORAINE_DDSSYNCTIMEOUT` · Int · default: `0` - the bridge configuration's `syncTimeoutMs`, else 200
· values: 0-600000 (milliseconds) · plugin: core

How long a bridge request waits for the other side. A waiting write to a service attribute
(`--ddsSync`, `?ddsSync=true`) waits this long for the reply, then answers `202` and lets the reply land
when it comes. A write to an action attribute - on every route, with or without `ddsSync` - waits this
long for the goal to be accepted or rejected; not answered in time, nothing is written, the answer is
`504` (`goalNotAnswered`), and the goal is cancelled.

`0` (the default) takes the `syncTimeoutMs` of the bridge configuration file (the DDS bridge's
`dds.ngsild.syncTimeoutMs`, as Orion-LD reads it), and 200 when the file has none. A value given here
wins over the file. `GET /admin/config` shows the value in use: `200` by default.

    coraine --database corDB --bridges dds --ddsSyncTimeout 500

### `--ddsSyncWaitMax`

`-ddsSyncWaitMax` · `CORAINE_DDSSYNCWAITMAX` · Int · default: `-1` (a quarter of the workers, at least 1)
· values: -1-200 · plugin: core

The most requests that wait for a service's reply at the same time. A waiting request holds one of
the worker threads (`--connectionPoolSize`), so a slow or absent DDS network could otherwise take every
worker and stop the broker answering. When every slot is taken, the next request calls the service
without waiting and answers `202`. `0`: no request ever waits. The default, `-1`, is a quarter of the
workers, at least one: 8 of the 32 a store that waits gets, 1 of a 4-CPU corDB broker's 4.
`/admin/config` shows the number in force.

    coraine --database corDB --bridges dds --ddsSync --ddsSyncWaitMax 16

## The database and the history - choosing the plugins

Two plugins hold what the broker stores: the **current-state** plugin (`--database`) keeps the Entities,
Subscriptions, Registrations and Snapshots, and the **TRoE** plugin (`--troe`) keeps the temporal history.
Both are chosen at start and fixed for the life of the process. The options of the chosen plugins are
added to the command line only when the plugin is loaded: `coraine --database corDB -u` and
`coraine --troe timescale -u` list them. `coraine-import` takes the same store options, by the same names
([Migrating a database to coraine](migration.md)). Where plugins are found:
[Plugin architecture](plugin-architecture.md#where-plugins-are-loaded-from).

### `--database`

`-db` · `CORAINE_DATABASE` · String · default: `mongoc`; `corDB` in a broker built without mongoc
· values: `mongoc`, `corDB`, `ramDB` (the plugins installed in `<plugin dir>/db/currentState/` that the broker is built with), or a path to a `.so` · plugin: core

The current-state store. A short name is resolved to `<plugin dir>/db/currentState/<name>.so`; the plugin
dir is `/opt/seamware/plugins` unless `SEAMWARE_PLUGIN_DIR` says otherwise. An argument with a `/` in it is
taken as the path of the plugin itself. `coraine -u` lists the short names it finds in the plugin dir.

- `mongoc` - MongoDB ([Plugin: mongoc](#plugin-mongoc-loaded-by-database-mongoc-the-default)).
  The default, so a broker started without the option needs a MongoDB server - unless it is built without
  mongoc (`MONGOC=OFF`, [Store: corDB only](building-details.md#store-cordb-only)): its default is then `corDB`.
- `corDB` - the store in the broker's own memory, kept on disk in `--dbDir` (default `/var/lib/coraine/db`)
  ([Plugin: corDB](#plugin-cordb-loaded-by-database-cordb)).
- `ramDB` - corDB built without the disk: a restart starts empty
  ([ramDB](installation.md#ramdb-cordb-in-ram-only)).

A plugin that is not there stops the start, with the usage after the error:

    $ coraine --database bogus
    DB plugin 'bogus' (/opt/seamware/plugins/db/currentState/bogus.so): not found

So does a store the broker is built without, whatever `.so` of that name the plugin directory holds (one left
by another build), and `-u` does not offer it - corDB and ramDB in a broker built with `CORDB=OFF`, mongoc
with `MONGOC=OFF` ([Store: mongoc only](building-details.md#store-mongoc-only)):

    $ coraine --database corDB
    DB plugin 'corDB': this broker was built without corDB (COR_FEATURE_CORDB) - corDB and ramDB are its; --database mongoc
    $ coraine --database mongoc
    DB plugin 'mongoc': this broker was built without mongoc (COR_FEATURE_MONGOC); --database corDB

An option of another plugin is an unknown option: `coraine --database ramDB --dbDir /x` answers
`coraine: unrecognized option: --dbDir`.

    coraine --database corDB                      # no external service; on disk in /var/lib/coraine/db
    coraine --database corDB --dbDir /srv/coraine # on disk elsewhere
    coraine --database ramDB                      # in RAM only: a restart starts empty

### `--troe`

`-troe` · `CORAINE_TROE` · String · default: `none`
· values: `none`, `timescale`, `mongoc`, `corDB`, `ramDB`, or a path to a `.so` · plugin: core

The temporal history (TRoE - Temporal Representation of Entities): what the Temporal API
(`/ngsi-ld/v1/temporal/...`) reads. A short name is resolved to `<plugin dir>/troe/temporal/<name>.so`;
`corDB` is the exception.

- `none` - no history. The temporal API has nothing to answer from.
- `timescale` - PostgreSQL, with TimescaleDB when the extension is there, a database per tenant
  ([Plugin: timescale](#plugin-timescale-loaded-by-troe-timescale)). Works with any `--database`.
- `mongoc` - MongoDB, the attribute instances in a time-series collection, a database per tenant
  ([Plugin: mongoc-troe](#plugin-mongoc-troe-loaded-by-troe-mongoc)). Works with any `--database`; with
  `--database mongoc` it can be the same server, in databases of its own (`--troeName`).
- `corDB` - the history inside the corDB store: the same lock, the same log, on disk with `--dbDir`. It is
  not a plugin file of its own: it is the current-state plugin's, so it needs `--database corDB`. With
  another store the start is refused:

      $ coraine --database ramDB --troe corDB
      TRoE 'corDB' keeps the history inside the corDB store - it needs --database corDB (not 'ramDB')

- `ramDB` - a ring of the latest 256 TRoE events in RAM, read through `GET /admin/troe/dump`; a test
  instrument, not a history the Temporal API serves. The corDB repository builds it: a broker built without
  corDB (`CORDB=OFF`) refuses it, `TRoE 'ramDB': this broker was built without corDB (COR_FEATURE_CORDB) -
  ramDB is its; --troe none or timescale`, and has no `--troe corDB` either.

A plugin that is not there stops the start:
`TRoE plugin 'bogus' (/opt/seamware/plugins/troe/temporal/bogus.so): not found`.

    coraine --database corDB --troe corDB --dbDir /var/lib/coraine   # one process, state + history on disk
    coraine --database corDB --troe timescale --troeHost pg
    coraine --troe mongoc --troeHost mongo --dbHost mongo           # state and history on one MongoDB

### `--troeSync`

`-troeSync` · `CORAINE_TROESYNC` · Bool · default: `false`
· values: a flag · plugin: core

When a request's history is handed to the TRoE plugin. By default after the response is sent: the
response does not carry the cost, and a temporal read sent right after the response may not see the
write yet. With `--troeSync` the history is handed over before the response, once the service routine is
done, so a temporal read that follows the response sees it. The response still does not wait for the
database to commit: with `timescale` the rows are queued for the writers, and a temporal read of the
tenant waits for every row queued before it.

It changes nothing with `--troe corDB` (the store records the history at the write itself, under its
lock) or `--troe none`. Cost with `timescale`: 1-6 % fewer writes a second
([Performance](performance.md#--troesync-handed-over-before-the-response)).

    coraine --database corDB --troe timescale --troeSync

### `--asyncSnapshot`

`-asyncSnapshot` · `CORAINE_ASYNCSNAPSHOT` · Bool · default: `false`
· values: a flag · plugin: core

How `POST /ngsi-ld/v1/snapshots` runs a Snapshot's `snapshotQueries` and `snapshotTemporalQueries`.
By default inside the request: the `202 Accepted` comes once the capture is done, and the Snapshot's
`snapshotStatus` is final (`success`, `partial`, `empty` or `failure`). With `--asyncSnapshot` the capture
runs on a thread of its own (§ 16.2.4: "executed in the background"): the `202` comes at once, the
Snapshot reads `"snapshotStatus": "preparing"` until the capture is done, and the SnapshotNotification is
sent from that thread. The `202` has no body either way. Any `--database`.

    coraine --database corDB --asyncSnapshot

### `--reservedTenants`

`-reservedTenants` · `CORAINE_RESERVEDTENANTS` · String · default: none
· values: a comma-separated list of tenant names, at most 8 · plugin: core

Tenants kept apart from the data: corCep's rules tenant (`cep`) is one. A reserved tenant is reached as any
other - `NGSILD-Tenant: <name>`, the broker's access control - but its data is in a database of its own,
which no ordinary tenant's can be: mongoc's `<--dbName>_r-<name>` (an ordinary tenant's is
`<--dbName>-<name>`), corDB's directory `_r-<name>` under `--dbDir` (an ordinary tenant's directory never
holds a `_`). `GET /admin/tenants` does not list it. The rules corCep keeps there never show in an
ordinary tenant's queries, `/types` or `/attributes`.

A tenant's database is chosen when the tenant is created, so the names are reserved before the store
loads. A reserved tenant's database found at start reserves its name by itself: a restart without the
option keeps it apart. Ordinary data always wins, and the broker always starts: a name with an ORDINARY
tenant's data already in the store is not reserved - made a reserved tenant, that data would never be seen -
and stays an ordinary tenant, with a warning:
`corDB: 'home' is not reserved - '<dbDir>/home' holds an ordinary tenant's data under the name; move it, or reserve another name`
(mongoc: `the database '<dbName>-home' holds ...`). A reserved tenant's database beside an ordinary one of
the same name is left alone, logged as an error - nothing is deleted. A plugin that reserves a name
(corCep's `cep.so`, its rules tenant) is told no, and goes on with the ordinary tenant.

    coraine --database corDB --dbDir /var/lib/coraine/db --reservedTenants cep

## Choosing the auth plugin

Without an auth plugin every request is let in. `--auth` loads one, and from then on the plugin decides, for
every request, who sent it and whether it may: an HTTP request, a cor:// request, and each message of a
transport (WebSocket). Not asked: the health port (`--healthPort`), the policy API port (`--policyApiPort`),
an in-process forward and the broker's own requests. A plugin's own options exist only when it is loaded:
`coraine --auth oidc -u` and `coraine --auth fdsc -u` list them. Built with `COR_FEATURE_AUTH` (on by
default); off, `--auth` and both plugins are not in the build. Also documented in:
[Authorization](authorization.md).

### `--auth`

`-auth` · `CORAINE_AUTH` · String · default: no default - no plugin, every request is let in
· values: `oidc`, `fdsc` (the plugins in `<plugin dir>/auth/`), or a path to a `.so` · plugin: core · build: `COR_FEATURE_AUTH`

The auth plugin. A short name is resolved to `<plugin dir>/auth/<name>.so` (`/opt/seamware/plugins` unless
`SEAMWARE_PLUGIN_DIR` says otherwise); an argument with a `/` in it is the plugin's path. `coraine -u` lists
the names it finds there.

- `oidc` - the access tokens of an OpenID provider (Keycloak, Auth0, Entra ID, ...), and two roles in them
  ([Plugin: oidc](#plugin-oidc-loaded-by-auth-oidc)).
- `fdsc` - the FIWARE Data Space Connector's tokens and its ODRL policies
  ([Plugin: fdsc](#plugin-fdsc-loaded-by-auth-fdsc)).

The broker fails closed: a plugin that is not there, or whose options its start-up refuses, stops the broker
with exit code 1 - `--auth` asks for security, and a broker started without it would be open.

    $ coraine --auth none
    auth plugin 'none' (/opt/seamware/plugins/auth/none.so): not found
    $ coraine --database corDB --auth oidc
    E: ... authInit: auth plugin 'oidc': no provider: --oidcIssuer (a token's iss is always checked)
    the auth plugin did not start - see the log

There is no `none` value: leaving `--auth` out is what lets every request in. A plugin option without its
plugin is an unknown option: `coraine --oidcIssuer x` answers `coraine: unrecognized option: --oidcIssuer`.

While a plugin has no keys yet (and `fdsc`: no policies), it answers 503 rather than let a request in. A 401
carries `WWW-Authenticate: Bearer`, with `resource_metadata` pointing at
`GET /.well-known/oauth-protected-resource` - how a client gets a token the plugin takes
([Authorization](authorization.md), § 2.5).

    coraine --database corDB --auth oidc --oidcIssuer https://keycloak.example.org/realms/city
    coraine --database corDB --auth /opt/seamware/plugins/auth/oidc.so --oidcIssuer https://keycloak.example.org/realms/city

---

## Plugin: mongoc - loaded by `--database mongoc` (the default)

The current state in MongoDB, through the MongoDB C driver (libmongoc v2): a database per tenant,
`<--dbName>` for the default tenant and `<--dbName>-<tenant>` for each other one, found again at every
start. The hosted JSON-LD @contexts are kept apart, in `--globalDb`. Every option here is the mongoc
plugin's own; the options are added to the plain `coraine -u` because mongoc is the default.

Also documented in: [Installation & Administration](installation.md) - [Storage format](installation.md#storage-format),
[Declared indexes](installation.md#declared-indexes), and [High Availability](high-availability.md) for a replica set.

### `--dbHost`

`-dbHost` · `CORAINE_DBHOST` · String · default: `localhost`
· values: a host name or IP address · plugin: mongoc

The MongoDB server's host. With `--dbPort` it makes the URI `mongodb://<dbHost>:<dbPort>`. Not used when
`--dbURI` is given.

    coraine --dbHost mongo --dbPort 27018

### `--dbPort`

`-dbPort` · `CORAINE_DBPORT` · UShort · default: `27017`
· values: 1-65535 · plugin: mongoc

The MongoDB server's TCP port, MongoDB's own default. Not used when `--dbURI` is given.

### `--dbUser`

`-dbUser` · `CORAINE_DBUSER` · String · no default - no user: the connection is not authenticated
· values: a MongoDB user name · plugin: mongoc

The user the broker authenticates as. It is used only together with `--dbPwd`: both given, the URI is
`mongodb://<dbUser>:<dbPwd>@<dbHost>:<dbPort>`; a user without a password is ignored. MongoDB
authenticates it against the `admin` database (the driver's default); another authentication database
needs `--dbURI`. Not used when `--dbURI` is given.

The value goes into the URI as it is given, and the driver percent-decodes it: a user name or password with
any character outside `A-Z a-z 0-9 - . _ ~` is given percent-encoded (RFC 3986) - `@` as `%40`, `:` as
`%3A`, `/` as `%2F`, a space as `%20`, `%` itself as `%25`. The broker does not encode it: a value that
is already encoded would be encoded twice. A `:` or `/` left as it is stops the start (for a password: `mongoc: invalid
URI ...: Password must not have unescaped chars`); an `@` or a `%` left as it is gives the driver another
user, host or password than the one meant - a refused authentication, or a refused URI.

    # the password p@ss:/%
    coraine --dbHost mongo --dbUser coraine --dbPwd 'p%40ss%3A%2F%25'
    # encoding a password in the shell
    python3 -c 'import sys, urllib.parse; print(urllib.parse.quote(sys.argv[1], safe=""))' 'p@ss:/%'

### `--dbPwd`

`-dbPwd` · `CORAINE_DBPWD` · String · no default - no password: `--dbUser` is ignored
· values: the password · plugin: mongoc

The password of `--dbUser`. A secret: `GET /admin/config` shows its value as `"***"` and marks the option
`"secret": true` (not set, the value is `null`). Given as the environment variable `CORAINE_DBPWD`, it is
not on the command line, which any user of the machine can read (`ps`); a process's environment is
readable by its owner only. The broker's info log (`-v`) prints the connection URI with the password as `***`.

    CORAINE_DBUSER=coraine CORAINE_DBPWD="$(cat /run/secrets/mongo)" coraine --dbHost mongo

### `--dbURI`

`-dbURI` · `CORAINE_DBURI` · String · no default - the URI is built from `--dbHost`, `--dbPort`, `--dbUser`, `--dbPwd`
· values: a MongoDB connection string (`mongodb://...`, `mongodb+srv://...`) · plugin: mongoc

The whole connection string, passed to the driver as it is: several hosts, a replica set, TLS, an
authentication database, the driver's options. Given, `--dbHost`, `--dbPort`, `--dbUser` and `--dbPwd` are
not used. The database names still come from `--dbName` and `--globalDb`, not from the URI's path.
`--high-availability mongo` needs a replica set, so a `--dbURI` with `replicaSet=`
([High Availability](high-availability.md)). A secret, as a URI may carry a password: `GET /admin/config`
shows `"***"`, and the info log (`-v`) prints the URI with its password as `***`. An invalid URI stops the
start: `mongoc: invalid URI '<uri>': <the driver's reason>`.

    coraine --dbURI "mongodb://coraine:pw@m1,m2,m3/?replicaSet=rs0&authSource=admin" --high-availability mongo

### `--dbName`

`-dbName` · `CORAINE_DBNAME` · String · default: `cor`
· values: a MongoDB database name · plugin: mongoc

The database of the default tenant, and the prefix of the others: tenant `t1` is in `<dbName>-t1`. At
start the broker finds every database named `<dbName>-<something>` and sets each up as a tenant. Its length
sets the longest tenant name, 63 - 18 - the length of `--dbName` (42 with `cor`;
[Multi-tenancy](installation.md#multi-tenancy)); longer than 37 characters it leaves a tenant fewer than 8,
and the start is refused:

    $ coraine --database mongoc --dbName building_management_system_tenants_v2x
    E: ... mongoc: --dbName 'building_management_system_tenants_v2x' is too long - at most 37 characters, to leave a tenant's name room in a database name of 63 Two
brokers with different `--dbName` share one MongoDB without seeing each other's data. The value may not be
that of `--globalDb`; the start is refused:

    $ coraine --dbName coraine
    E: ... mongoc: 'coraine' is the reserved global database name (used for JSON-LD context persistence); pick another -dbName or change --globalDb

### `--globalDb`

`-globalDb` · `CORAINE_GLOBALDB` · String · default: `coraine`
· values: a MongoDB database name, not that of `--dbName` · plugin: mongoc

The database for what belongs to no tenant: the JSON-LD @contexts the broker hosts (§ 13, collection
`contexts`). Kept apart from `--dbName` so that it outlives tenants and is not taken for one. Brokers that
share one MongoDB and should not share their hosted @contexts each need their own.

### `--dbTimeout`

`-dbTimeout` · `CORAINE_DBTIMEOUT` · UShort · default: `30`
· values: 1-3600 (seconds) · plugin: mongoc

How long the driver looks for a server it can use - the server-selection timeout - before an operation
fails. At start the broker pings the server and does not start if no server is found within it, so a
broker started together with its MongoDB waits for it up to this long. The same bound applies to every
operation while it runs (a server gone, an election in a replica set).

    $ coraine --dbTimeout 1          # no MongoDB running
    E: ... mongoc: ping failed: No suitable servers found: `serverSelectionTimeoutMS` expired: [Failed to connect to target host: localhost:27017]. Topology type: Single

### `--dbGeoExact`

`-dbGeoExact` · `CORAINE_DBGEOEXACT` · Bool · default: `false` · plugin: mongoc · feature: `GEOQ`

The geo-queries as § 7.2.4 and OGC 06-103r4 define them, the answers `corDB` and `ramDB` give. MongoDB calculates on
the globe, OGC in the plane, and without the option MongoDB's answer is the broker's:

| | MongoDB | `--dbGeoExact` |
|---|---|---|
| a Point on the side or a corner of the reference polygon | may be `within` | never `within`; it `intersects` |
| two polygons that share a side | may be `disjoint` | they `intersect` |
| a side running east or west | a great circle: at 52 degrees north 2.5 m from the straight line for 10 km, 250 m for 100 km | the straight lon/lat line |
| `near;maxDistance==N` from a Point | the entity's nearest point is at most N metres away | all of its geometry is |

MongoDB then preselects, with the reference polygon 100 m larger, and the broker decides on each candidate: a page and a
count are taken of the matches, so all candidates are read. For an entity of its own sides over some 60 km long, MongoDB
may still leave it out. What it costs: [Performance](performance.md#exact-geo-queries-on-mongodb).

    $ coraine --database mongoc --dbGeoExact

### `--dbCoroutines`

`-dbCoroutines` · `CORAINE_DBCOROUTINES` · Bool · default: `false` · plugin: mongoc · feature: `DB_COROUTINES`

A request that waits for MongoDB runs as a **coroutine** of the HTTP loop that read it, not on a worker
thread. The pool's connections to MongoDB are the plugin's own stream (`mongocCoStream.c`): a non-blocking
socket whose every wait - connect, send, the reply - goes through corRest's `corRestWaitFd`, so a request
waiting for MongoDB yields and its loop serves the other connections meanwhile ([Coroutines](coroutines.md)
§ 1). Outside a request - libmongoc's server monitors, a worker - the same stream waits with `poll()`.

Every condition below must hold, else the requests keep the workers and a warning says which is missing:

- `--httpServer builtin` - coroutines are the built-in HTTP server's; libmicrohttpd keeps its workers
- `--troe none` or `--troe corDB` - a TRoE plugin that blocks its thread (`timescale`, `mongoc`) would stop the loop
- MongoDB over plain TCP - with TLS in the URI (`--dbURI ...?tls=true`) or a Unix socket, libmongoc keeps its own
  streams (`mongoc: coroutine stream: not with TLS - libmongoc's own streams, requests on workers`)

Measured on 4 cores (attribute GET, PATCH, wrk, 50 connections): see [Performance](performance.md#mongoc-coroutines).

    $ coraine --httpServer builtin --dbCoroutines -v
    I: ... mongocCoStreamInstall: mongoc: coroutine stream installed - every wait for MongoDB through corRestWaitFd
    I: ... inlineDispatchDbStarted: --dbCoroutines: a request that waits for the database runs as a coroutine of its HTTP loop

    $ coraine --dbCoroutines -v               # libmicrohttpd, the default server: the stream, still, waiting with poll()
    I: ... mongocCoStreamInstall: mongoc: coroutine stream installed - every wait for MongoDB through corRestWaitFd
    W: ... inlineDispatchDbStarted: --dbCoroutines: off - coroutines are the builtin HTTP server's (--httpServer builtin); requests keep the workers

### `--dbValueIndexes`

`-dbValueIndexes` · `CORAINE_DBVALUEINDEXES` · String · no default - no declared indexes (the admin API can add some)
· values: attribute IRIs, comma-separated, or a JSON array of `{ "attribute", "type"?, "tenant"? }`; at most 24 · plugin: mongoc

The attributes whose `q` value terms an index serves, declared at start. Each declaration is two indexes of
the `entities` collection - `cor_v_<id>` on `<attr>.@none.value` and `cor_d_<id>` on `<attr>.@datasetIds`,
partial on `type` when a type is declared - in every tenant it covers, a tenant set up later included. A
query uses them through the q pre-filter. An index named `cor_v_*` or `cor_d_*` that no declaration names
is dropped at a tenant's setup, so a declaration taken out of the option is gone at the next start.

The attributes and types are expanded (IRIs): the option has no @context. A short name stops the start,
naming the core @context's IRI of it: `mongoc: --dbValueIndexes: 'speed' is not an IRI - the option takes
attributes and entity types expanded (the core @context's: https://uri.etsi.org/ngsi-ld/default-context/speed)`.
Any other error in it stops the start too. Needs a build with `COR_FEATURE_DB_INDEXES` and
`COR_FEATURE_Q_PREFILTER` (both on by default); without them the option does not exist. What it gains and
costs, and `/admin/indexes`: [Declared indexes](installation.md#declared-indexes).

    coraine --dbValueIndexes https://example.org/speed
    coraine --dbValueIndexes '[{"attribute": "https://example.org/speed", "type": "https://example.org/Vehicle"}]'

## Plugin: corDB - loaded by `--database corDB`

The current state in the broker's own memory: one store per tenant, a tree of the Entities, Subscriptions
and Registrations with its indexes, behind a read-write lock. It is kept on disk, in `--dbDir`
(default `/var/lib/coraine/db`): every write also appends its effect to a memory-mapped log, synced
on a timer, with a snapshot as the log grows: a clean stop, `kill -9`, a crash or an OOM kill lose nothing
that was acknowledged, a machine that dies at most the last sync interval. With `--troe corDB` the same
store keeps the history. The plugin lives in the corDB library, which also builds **ramDB**
(`--database ramDB`): the same store without the disk, whose only options are `--dbLockPrefer` and
`--dbValueIndexes` - the disk options are unknown options there, and `--troe corDB` is refused.

Also documented in: corDB's [README](https://github.com/SEAMWARE-cor/corDB#readme) and
[persistence design](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md);
[corDB on disk](installation.md#cordb-on-disk) and its cost in [Performance](performance.md#cordb-on-disk-what-persistence-costs).

### `--dbDir`

`-dbDir` · `CORAINE_DBDIR` · String · default: `/var/lib/coraine/db`
· values: a directory path · plugin: corDB

The directory the store is kept in, created (with its parents) if missing. Inside: `_storageFormat` (the
[storage format](installation.md#storage-format), a number as text) and one directory per tenant, `_` for
the default one, each with its log segments (`log-<N>.cor`) and its latest snapshot (`snap-<N>.cor`). At
start every tenant directory is loaded - the snapshot, then the log after it. A store written by a newer
release (a storage format above this build's) stops the start and is left as it is. A directory that cannot
be created stops the start: `corDB: --dbDir '<dir>': <reason>` - the default too, for a user who cannot
write `/var/lib`: `corDB: --dbDir '/var/lib/coraine/db' (the default): Permission denied - give a --dbDir this
user can write to, or --database ramDB for a store in RAM only`. An empty `--dbDir` is refused (`corDB: --dbDir
'' - corDB keeps its store on disk; --database ramDB is the store in RAM only`): in RAM only is `ramDB`. One `--dbDir` is one process's: a second broker, or
`coraine-import` while a broker runs on it, does not start - `corDB: --dbDir '<dir>' is in use by another process
(a broker, or coraine-import) - one --dbDir is one process's`, exit code 1. With `--troe corDB` the history is kept here
too.

The default is outside `$HOME`. **A `--dbDir` of your own under `$HOME` on a desktop: put an empty
`.trackerignore` in a directory above it** (not in it). A desktop's file indexer (GNOME's `localsearch`) reads
every snapshot corDB writes under `$HOME`, on the broker's cores: batch update (20) on 8 cores 28 566 requests/s
at p99 9.04 ms watched, 38 287 at 2.34 ms with the marker. [corDB on disk](installation.md#cordb-on-disk) has
the details.

    coraine --database corDB                     # /var/lib/coraine/db
    coraine --database corDB --dbDir /var/lib/coraine
    # a POST, a stop, a start on the same directory: the Entity is back
    $ ls /var/lib/coraine /var/lib/coraine/_
    /var/lib/coraine:
    _  _storageFormat

    /var/lib/coraine/_:
    log-000001.cor  snap-000001.cor

### `--dbSync`

`-dbSync` · `CORAINE_DBSYNC` · String · default: `interval`
· values: `interval`, `request`, `none` · plugin: corDB

When a write reaches the disk. A write copies its record into the memory-mapped log - the kernel's page
cache - before its response; this option decides when that is `fdatasync`ed.

- `interval` - a flusher thread syncs every tenant's log every `--dbSyncInterval` ms. The response does not
  wait. A broker that dies loses nothing it acknowledged; a machine that dies, at most the last interval.
- `request` - the response waits for its record's sync. The writers that arrive during one sync share the
  next (group commit).
- `none` - the log is written, never synced: for tests, benchmarks, a RAM disk.

With any value, a log that cannot be written **pauses** the store: a segment that cannot be allocated
ahead (a full disk, a file-size limit), a record that cannot be put in the log, a failed `fdatasync`.
The flusher keeps room for the log allocated ahead of its records - 8 MiB, and more as the write rate asks for
(512 MiB and an eighth of the free space at most) - so a full disk is found before a write needs the room, unless
more than that is written between two of its runs. While paused, every write is
refused before it is parsed: 503 `PersistenceUnavailable`, `Retry-After: 5`, detail `writes are refused
until the broker can write its log again (paused for <N> s): <why>` - a write that reaches the store as
the pause begins is answered the same; reads are served
([A store that cannot write its log](installation.md#a-store-that-cannot-write-its-log)). A write already applied when the
log failed is answered 503 as well: `the write is in the broker's memory but not in its log ...` or `a sync
of the log to the disk failed, for this write's record or one before it ...` - with `request`, also the
writes whose records that sync was for; with `interval` those were answered before the sync, and the
broker's log says what they lose. The broker's log names the file and the error in each case.

The pause ends by itself: the snapshotter writes a snapshot of each tenant whose log failed, from memory,
once a second backing off to once every 16 s; a snapshot rolls the log and drops the files before it.
Once one succeeds for every such tenant the writes are served again - the writes answered 503 after
they were applied are in that snapshot. A failure of the history log (`--troe corDB`) is repaired too:
the history of each tenant whose history log failed is written anew from memory, as new segments that
replace the old ones ([corDB's persistence](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md) § 5).

An unknown value stops the start: `corDB: --dbSync 'sometimes': interval, request or none`.

    coraine --database corDB --dbDir /var/lib/coraine --dbSync request

### `--dbSyncInterval`

`-dbSyncInterval` · `CORAINE_DBSYNCINTERVAL` · Int · default: `100`
· values: 1-60000 (milliseconds) · plugin: corDB

The time between two rounds of the flusher, which writes and syncs every tenant's log. With
`--dbSync interval` it bounds what a machine that dies can lose; with `--dbSync request` a waiting write
starts a round at once, and the interval is the longest the log goes unsynced without one. A value out of
range stops the start: `coraine: value 0 for option '--dbSyncInterval' is inferior to its lower limit.
Allowed range: 1-60000`.

### `--dbSnapshotEvery`

`-dbSnapshotEvery` · `CORAINE_DBSNAPSHOTEVERY` · Int · default: `64`
· values: 1-65536 (MiB) · plugin: corDB

How much log a tenant writes before it is snapshotted: once it has written this many MiB of log **and** at
least as much log as its last snapshot was big, so that the snapshots of a growing store cost in proportion
to what is written. A snapshot is written on a thread of its own, in slices under the read lock, at 200 MB/s
at most while the broker takes writes; the log
before it is then deleted, and a start replays only the log after it. Every tenant is also snapshotted at a
clean stop (SIGTERM, SIGINT). Smaller: faster starts, more snapshot work while running.

### `--dbCompress`

`-dbCompress` · `CORAINE_DBCOMPRESS` · Bool · default: `false`
· values: a flag · plugin: corDB

Compresses the snapshots and the finished log and history segments with zstd (level 3), on the snapshot
thread; the open segment, which writes append to, never. With it a segment rolls at 64 MiB instead of
1 GiB, so a history - which no snapshot drops - is mostly compressed segments. A start reads a compressed
store with the option or without it, and a start with it compresses the finished segments a run without it
left. libzstd (`libzstd.so.1`) is loaded only then; missing, the start is refused: `corDB: --dbCompress needs
libzstd.so.1 (zstd) - not found`. On disk, 100 000 Entities: 74 MB plain, 1.4 MB
compressed ([persistence § 6a](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md#6a---dbcompress)).

    coraine --database corDB --dbDir /var/lib/coraine --dbCompress

### `--dbLockPrefer`

`-dbLockPrefer` · `CORAINE_DBLOCKPREFER` · String · default: `reads`
· values: `reads`, `writes` · plugin: corDB (and ramDB)

Whom a tenant's store lock lets in first when readers and writers both wait. `reads` is glibc's default
read-write lock; `writes` makes it writer-preferring. Measured: writers first, a bare `PATCH` +2-4 %, a
`PATCH` that notifies -3-4 % (the match and the notification read the Entity)
([Performance](performance.md#writes-that-notify-and-which-writer-the-lock-lets-in-first)). Another value
stops the start: `corDB: --dbLockPrefer 'both': reads or writes`.

    coraine --database corDB --dbLockPrefer writes

### `--dbValueIndexes`

`-dbValueIndexes` · `CORAINE_DBVALUEINDEXES` · String · no default - no declared indexes (the admin API can add some)
· values: attribute IRIs, comma-separated, or a JSON array of `{ "attribute", "type"?, "tenant"? }`; at most 64 · plugin: corDB (and ramDB)

The attributes whose `q` value terms an index serves, declared at start. Each declaration is a value index
in the store of every tenant it covers - the attribute's values, each with its Entity, in order - serving
`==`, a range, a list, `<`, `<=`, `>` and `>=`. Not on disk: built by the first query that can use it, again
after every start; a change of the declarations (the admin API) builds every index again. The format, the
expanded names, and the start refused for a short name (`corDB: --dbValueIndexes: 'speed' is not an IRI -
...`) are as for mongoc's option of the same name. Needs a build with `COR_FEATURE_DB_INDEXES` (on by
default). [Declared indexes](installation.md#declared-indexes),
[corDB's README](https://github.com/SEAMWARE-cor/corDB#queries-by-value---declared-indexes).

    coraine --database corDB --dbValueIndexes https://example.org/speed

### `--troeInstanceCap`

`-troeCap` · `CORAINE_TROEINSTANCECAP` · Int · default: `1000000`
· values: 1-1000000 · plugin: corDB, with `--troe corDB`

The most instances per Attribute a temporal retrieve or query returns when it has no `lastN` or `firstN`
(§ 6.4.7.3), oldest first. More there: the response is a `200` with the first page and a
`Link: <...?offsetN=<cap>>; rel="intervalafter"` header for the next. The default is a safety bound, not a
page size. Present only with `--troe corDB` (timescale has an option of the same name).

    $ coraine --database corDB --troe corDB --troeInstanceCap 2
    # an Entity created with speed 1, then PATCHed to 2, 3, 4
    $ curl -i localhost:1026/ngsi-ld/v1/temporal/entities/urn:ngsi-ld:T:capx1
    HTTP/1.1 200 OK
    Link: </ngsi-ld/v1/temporal/entities/urn:ngsi-ld:T:capx1?offsetN=2>;rel="intervalafter";type="application/json"

    {"id":"urn:ngsi-ld:T:capx1","type":"T","speed":[{"type":"Property","value":1,...},{"type":"Property","value":2,...}]}

## A tenant's history database name

Both history plugins, timescale and mongoc, keep a database per tenant, named `<--troeName>` for the default
tenant and `<--troeName>_<name>` (timescale) or `<--troeName>-<name>` (mongoc) for each other one. `<name>`
is one per tenant, made of `a-z`, `0-9` and `_` only:

| Tenant | `<name>` |
|--------|----------|
| `a-z` and `0-9` only, e.g. `t1` | the tenant's name as it is: `t1` |
| a `_`: each one `_x5f` | `_ab` -> `_x5fab`, `a_b` -> `a_x5fb` |
| a snapshot's own tenant | its tenant's `<name>`, then `_snap_<n>` (`t1_snap_3`; the default tenant's: `snap_3`) |
| longer than the 63 bytes a database name can hold | cut, then `_h` and 16 hex digits of a hash of the whole name |

Tenant names are letters, digits and `_`, lowercased ([Multi-tenancy](installation.md#multi-tenancy)). No two
tenants share a history database. `--troeName` is at most 44 characters - the start is refused otherwise.

## Plugin: timescale - loaded by `--troe timescale`

The temporal history in PostgreSQL, with TimescaleDB hypertables when the `timescaledb` extension is
installed (plain PostgreSQL otherwise), and PostGIS for geo-queries when it can be created. A database per
tenant: `<--troeName>` for the default tenant, `<--troeName>_<tenant>` for each other one (see [A tenant's
history database name](#a-tenants-history-database-name)), each created through the `postgres`
database the first time it is needed and migrated to the build's schema. The default tenant's is set up at
start, before the broker serves. A request's history is queued for the tenant's writer threads, which write
it in shared transactions; it can be held in memory (8 MiB) while the database is down. Works with any
`--database`.

Also documented in: [TimescaleDB history](installation.md#timescaledb-history-troe-timescale) and
[The database down](installation.md#the-database-down) in Installation & Administration; its cost in
[Performance](performance.md#timescaledb-the-write-path).

### `--troeHost`

`-troeHost` · `CORAINE_TROEHOST` · String · default: `localhost`
· values: a host name or IP address · plugin: timescale

The PostgreSQL server's host (libpq's `host=`).

    coraine --database corDB --troe timescale --troeHost pg --troeUser coraine

### `--troePort`

`-troePort` · `CORAINE_TROEPORT` · Int · default: `5432`
· values: 1-65535 · plugin: timescale

The PostgreSQL server's TCP port, PostgreSQL's own default.

### `--troeUser`

`-troeUser` · `CORAINE_TROEUSER` · String · default: `postgres`
· values: a PostgreSQL role · plugin: timescale

The role the broker connects as. It creates a database per tenant (`CREATE DATABASE`, through the `postgres`
database) and the tables and extensions in it, so the role needs those rights.

### `--troePwd`

`-troePwd` · `CORAINE_TROEPWD` · String · no default - no password in the connection string: libpq takes one from `PGPASSWORD` or `~/.pgpass`, if any
· values: the password · plugin: timescale

The password of `--troeUser`. A secret: `GET /admin/config` shows its value as `"***"` and marks the option
`"secret": true` (not set, the value is `null`). Given as the environment variable `CORAINE_TROEPWD`, it is
not on the command line, which any user of the machine can read (`ps`); a process's environment is
readable by its owner only. Leaving it out and giving libpq its own `PGPASSWORD` keeps it out of the
broker's options altogether. It is quoted in the connection string, as the user and `--troeName` are: a
space, a `'` or a `\` in it is passed as it is.

    $ CORAINE_TROEPWD="$(cat /run/secrets/pg)" coraine --database corDB --troe timescale --apiPlugins admin
    $ curl -s localhost:1026/admin/config     # the --troePwd entry:
    {"name": "--troePwd", "short": "-troePwd", "type": "string", "value": "***", "default": null, "from": "env", "env": "CORAINE_TROEPWD", "secret": true, ...}

### `--troeName`

`-troeName` · `CORAINE_TROENAME` · String · default: `corh`
· values: a PostgreSQL database name, at most 44 characters · plugin: timescale

The database of the default tenant's history, and the prefix of the others: tenant `t1` is in `corh_t1`
([A tenant's history database name](#a-tenants-history-database-name)). Two brokers with different names share
one PostgreSQL without sharing a history. Every broker that writes the same history - the instances of a
[High Availability](high-availability.md) set, `coraine-import` - uses the same name. Longer than 44 characters
it leaves a tenant's part no room in PostgreSQL's 63 bytes, and the start is refused:

    $ coraine --troe timescale --troeName history_of_the_building_management_system_v20
    E: ... timescale: --troeName 'history_of_the_building_management_system_v20' is too long - at most 44 characters, to leave a tenant's part of a database name room in 63

### `--troePoolSize`

`-troePoolSize` · `CORAINE_TROEPOOLSIZE` · Int · default: `10`
· values: 1-256 · plugin: timescale

The connections per tenant for the temporal reads and the Temporal API's writes (the writers have
connections of their own, `--troeWriters`). A request that finds none free waits for one, up to 10 s, and
then fails. A tenant can hold `--troePoolSize` + `--troeWriters` connections: PostgreSQL's
`max_connections` has to allow that times the tenants, times the brokers.

### `--troeWriters`

`-troeWriters` · `CORAINE_TROEWRITERS` · Int · default: `8`
· values: 0-64 · plugin: timescale

The writer threads per tenant, each on a connection of its own, opened the first time it writes. A writer
takes everything queued - up to 512 requests, 1 MiB - and writes it in one transaction; a second one starts
when none is writing, or when 8 requests wait. The queue holds 8 MiB; past it a request waits for room. `0`:
no writers - every request writes its own history, in a transaction of its own, after its response (before
it with `--troeSync`), and nothing is held while the database is down: a request whose history does not go
in loses it.

### `--troeConnectTimeout`

`-troeConnectTimeout` · `CORAINE_TROECONNECTTIMEOUT` · Int · default: `30`
· values: 0-3600 (seconds) · plugin: timescale

How long a start waits for the database, trying once a second; `0`: one try. A broker started together
with its PostgreSQL does not fail for starting first. Past it the broker does not start (exit code 1):

    $ coraine --database corDB --troe timescale --troePort 19659 --troeConnectTimeout 0
    E: ... timescale: connection to db 'postgres' failed: connection to server at "localhost" (127.0.0.1), port 19659 failed: Connection refused
    E: ... timescale: failed to initialise the default-tenant database (0 s, --troeConnectTimeout)

A password the server refuses - or none, when the server asks for one - is not retried: the start fails at
once, with the server's message. A server whose messages are not in English (`lc_messages`) is retried
until the timeout, as a server that is not up.

### `--troeDownExit`

`-troeDownExit` · `CORAINE_TROEDOWNEXIT` · Int · default: `0`
· values: 0-86400 (seconds) · plugin: timescale

What the broker does when the history database goes down while it serves. `0`: it keeps serving the current
state and its subscriptions; the history is held in memory, up to 8 MiB, retried, and written when the
database is back - past 8 MiB it is lost, and counted. With `<s>` the broker exits (code 1, at once, no
clean stop) after `<s>` seconds of the database down while history is held, or at the first row of history
that would be lost, whichever comes first. The history held is lost at the exit. A restarted broker waits
for the database (`--troeConnectTimeout`), so with an orchestrator that restarts it, an outage of the
history becomes an outage of the broker. With `--troeWriters 0` it exits at the first history lost.
[The database down](installation.md#the-database-down).

    coraine --database corDB --troe timescale --troeDownExit 30

### `--troeSqlIndexes`

`-troeSqlIndexes` · `CORAINE_TROESQLINDEXES` · String · default: `none`
· values: `none`, or a comma list of `attrObserved`, `geo`, `time` · plugin: timescale

Indexes of the history beyond the basic ones, for SQL that goes to PostgreSQL directly (a dashboard, a
report); the Temporal API's queries do not use them. `attrObserved`: `troe_attrs (attr_name, observed_at)`;
`geo`: GiST on the GeoProperty values; `time`: `troe_attrs (modified_at)`. Each costs every write. Applied
at start: a chosen one is created over every row there is, one not chosen is dropped - every broker on the
same database should run with the same choice. An unknown name stops the start:
`timescale: --troeSqlIndexes: unknown index 'foo' (the choice: attrObserved, geo, time)`.
[The indexes of the history](installation.md#the-indexes-of-the-history).

    coraine --database corDB --troe timescale --troeSqlIndexes attrObserved,time

### `--troeValueIndexes`

`-troeValueIndexes` · `CORAINE_TROEVALUEINDEXES` · String · no default - no declared indexes (the admin API can add some)
· values: attribute IRIs, comma-separated, or a JSON array of `{ "attribute", "type"?, "tenant"? }`; at most 32 · plugin: timescale

The attributes whose `q` value terms an index of the history serves, for temporal queries. Each declaration
is three partial indexes of `troe_attrs` (`cor_n_<id>` on `v_number`, `cor_t_<id>` on `v_text`, and
`cor_a_<id>` on `entity_id` for the rows whose value is an array, since an array matches `==` by an element;
each `WHERE attr_name` is the attribute, and the type when one is declared), in the database of every tenant
it covers, applied when a tenant's history is opened; an index `cor_n_*` / `cor_t_*` / `cor_a_*` that no
declaration names is dropped then. Each costs the writes of its attribute's history. The format and the rules are those of
`--dbValueIndexes`; a short name stops the start: `timescale: --troeValueIndexes: 'speed' is not an IRI -
...`. Needs `COR_FEATURE_DB_INDEXES` (on by default). `/admin/troeIndexes`, and indexes made in the database:
[TimescaleDB (the history)](installation.md#timescaledb-the-history).

    coraine --database corDB --troe timescale --troeValueIndexes https://example.org/speed

### `--troeInstanceCap`

`-troeCap` · `CORAINE_TROEINSTANCECAP` · Int · default: `1000000`
· values: 1-1000000 · plugin: timescale

The most instances per Attribute a temporal retrieve or query returns when it has no `lastN` or `firstN`
(§ 6.4.7.3), oldest first; more there, a `200` with the first page and a `Link: <...?offsetN=<cap>>;
rel="intervalafter"` header for the next - as corDB's option of the same name. The default is a safety
bound, not a page size.

    coraine --database corDB --troe timescale --troeInstanceCap 1000

## Plugin: mongoc-troe - loaded by `--troe mongoc`

The temporal history in MongoDB, through the MongoDB C driver (libmongoc v2) - `troe/temporal/mongoc.so`,
not the current-state plugin of the same name. A database per tenant: `<--troeName>` for the default
tenant, `<--troeName>-<tenant>` for each other one (see [A tenant's history database
name](#a-tenants-history-database-name)), created the
first time it is used. In each:

- `attrs` - a time-series collection, one document per attribute instance: time field `t` (the instance's
  observedAt - its modifiedAt when it has none or is a deletion, whose observedAt is not kept), meta field
  `{e, a}` (entity id, attribute name) - one series per attribute of an entity - granularity `minutes`; index
  `e_a_t` on `meta.e`, `meta.a`, `t`, which every read uses. A window on the observedAt - NGSI-LD's default
  `timeproperty` - and the timepoint's are bounded on `t` too, so the index reads the window, not the whole
  series; a window on the modifiedAt, createdAt or deletedAt reads the series' every bucket and keeps those the
  window takes. This is layout 2, recorded in the database's `metadata` (`{_id: "layout", v: 2}`). A history made
  before 2026-12-03 has no such document: its `t` is the modifiedAt (layout 1), and stays so - the reads bound
  `t` on the modifiedAt there. An instance's id (`urn:ngsi-ld:Instance:<UUID v7>`) carries its `t` in the UUID's
  time: a Modify or Delete of the instance reads the one bucket that holds it. An id the plugin did not make (an
  imported one, a UUID v4 of a history written before) and an instance whose `t` a Modify changed are looked up
  in the whole series. MongoDB adds an index of its own, `meta_1_t_1` on `meta`, `t`, and the plugin drops it: no read of the
  plugin uses it, and MongoDB uses it only to reopen a bucket - what it costs and saves: [Performance](performance.md#the-mongodb-historys-two-indexes-of-the-attributes). The value is
  kept by its kind: a number in `vn`, a string in `vs`, anything else in `v`, an array also marked `va: true`.
  MongoDB refuses to index a field of a time-series collection that holds an array, and once such an index is
  there it refuses every array written to that field - that instance is lost. `vn` and `vs` never hold one, so
  they can be indexed ([`--troeValueIndexes`](#--troevalueindexes-1)); an index made in the database on a
  field that may hold an array (`v`, a sub-attribute's) is reported in the log when a tenant's history is
  opened. A value may change its kind at every update: each instance is kept by its own.
- `entities` - one document per entity event (created, replaced, deleted) with the entity's types; index
  `e_at`.
- `metadata` - the layout (`{_id: "layout", v: 2}`, see `attrs`); in the default tenant's database also the
  value indexes made through the API.

A request's history goes to the tenant's writer threads (`--troeWriters`) - after its response, or before it
with `--troeSync`; neither waits for the write. A writer takes everything queued - up to 512 requests, 1 MiB -
and writes it with one unordered `insertMany` per collection; a second one starts when none is writing, or
when 8 requests wait. The queue holds 8 MiB; past it a request waits for room. A temporal read and a Temporal
API write wait for the history queued before them, so they find every write answered before them.

The server down - it cannot be reached within 2 s, or it shuts down, or it is no primary: the history is
held in memory, up to 8 MiB, and tried again (100 ms, twice as late each try, up to 5 s) until the server is
back; past 8 MiB it is lost, and counted - the health port's `troe.history`, and the log at most every 10 s.
With [`--troeDownExit`](#--troedownexit-1) the broker exits instead. A temporal read meanwhile is a `500`,
after 2 s: it does not wait for what is held. A document the server refuses for itself is lost alone, and
logged. A time-series collection takes no transaction: a batch cut off by the server going down in the
middle of its insert is written again once the server is back, and its instances already in are there twice
(its entity events are not written again) - written twice, never lost.

The query filters MongoDB
evaluates are the entity, the attributes, the time window and the operation, and of `q` what can be told by
one instance: for each attribute of a term `==`, `<`, `<=`, `>`, `>=` (a number, a string; `==` of a boolean,
a range, a list) or `~=`, MongoDB reads only the instances that may satisfy one - each term its own branch of
an `$or`, so an index of the attribute's values serves it. `q` itself, the geo-query, the per-attribute pages
(`lastN`, `firstN`, `offsetN`) and the response's byte budget are evaluated by the broker on what it reads. A temporal aggregation is computed by the broker. Modifying an instance
(`PATCH .../attrs/{attr}/{instanceId}`) writes it anew and deletes the old document after it - a time-series
collection does not update a document by a field outside its meta field; a failure in between leaves the
instance twice, never lost.

Works with any `--database`. Measured 2026-11-30 (MongoDB 8.2.12, one million instances, a benchmark of the
two document models, not of this plugin): the time-series collection takes 19 MiB of disk against 133-161
MiB for a plain collection of the same documents with its indexes (7x less), and is written 8x slower (11-12
k instances/s against 91 k/s); reads of a whole history the same (1.5 ms), `lastN` 2x slower (3.3 against 1.6
ms), a window of a type 4x slower (47 against 12 ms), with `q` faster (6.3 against 9.5 ms).

### `--troeHost`

`-troeHost` · `CORAINE_TROEHOST` · String · default: `localhost`
· values: a host name or IP address · plugin: mongoc-troe

The MongoDB server's host. With `--troePort` it makes the URI `mongodb://<troeHost>:<troePort>`. Not used
when `--troeURI` is given.

    coraine --troe mongoc --troeHost mongo-history

### `--troePort`

`-troePort` · `CORAINE_TROEPORT` · UShort · default: `27017`
· values: 1-65535 · plugin: mongoc-troe

The MongoDB server's TCP port, MongoDB's own default. Not used when `--troeURI` is given.

### `--troeUser`

`-troeUser` · `CORAINE_TROEUSER` · String · no default - no user: the connection is not authenticated
· values: a MongoDB user name · plugin: mongoc-troe

The user the broker authenticates as, used only together with `--troePwd`: both given, the URI is
`mongodb://<troeUser>:<troePwd>@<troeHost>:<troePort>`. Percent-encoded as [`--dbUser`](#--dbuser) is: the
broker passes it as it is. Not used when `--troeURI` is given.

### `--troePwd`

`-troePwd` · `CORAINE_TROEPWD` · String · no default - no password: `--troeUser` is ignored
· values: the password · plugin: mongoc-troe

The password of `--troeUser`, percent-encoded. A secret: `GET /admin/config` shows its value as `"***"`;
given as `CORAINE_TROEPWD` it is not on the command line.

    CORAINE_TROEUSER=coraine CORAINE_TROEPWD="$(cat /run/secrets/mongo)" coraine --troe mongoc --troeHost mongo

### `--troeURI`

`-troeURI` · `CORAINE_TROEURI` · String · no default - the URI is built from `--troeHost`, `--troePort`, `--troeUser`, `--troePwd`
· values: a MongoDB connection string (`mongodb://...`, `mongodb+srv://...`) · plugin: mongoc-troe

The whole connection string, passed to the driver as it is: several hosts, a replica set, TLS, an
authentication database. Given, `--troeHost`, `--troePort`, `--troeUser` and `--troePwd` are not used; the
database names still come from `--troeName`. A secret, as a URI may carry a password: `GET /admin/config`
shows `"***"`.

    coraine --troe mongoc --troeURI "mongodb+srv://coraine:pw@cluster0.example.net/"

### `--troeName`

`-troeName` · `CORAINE_TROENAME` · String · default: `corh`
· values: a MongoDB database name, at most 44 characters · plugin: mongoc-troe

The database of the default tenant's history, and the prefix of the others: tenant `t1` is in `corh-t1`
([A tenant's history database name](#a-tenants-history-database-name)). On the server of `--database mongoc`
it must differ from `--dbName` (default `cor`). Every broker that writes the same history - the instances of
a [High Availability](high-availability.md) set - uses the same name. Longer than 44 characters it leaves a
tenant's part no room in MongoDB's 63 bytes, and the start is refused (as timescale's `--troeName`).

### `--troeConnectTimeout`

`-troeConnectTimeout` · `CORAINE_TROECONNECTTIMEOUT` · Int · default: `30`
· values: 1-3600 (seconds) · plugin: mongoc-troe

How long a start waits for the server - it is tried every 2 s, the time a request waits for a server it cannot
reach. Past it the broker does not start (exit code 1):

    $ coraine --database corDB --troe mongoc --troePort 19999 --troeConnectTimeout 3
    W: ... troeMongocInit: mongoc TRoE: the history database cannot be reached - trying again every 2 s, for 3 s (--troeConnectTimeout)
    E: ... troeMongocInit: mongoc TRoE: failed to initialise the default-tenant database (3 s, --troeConnectTimeout) - mongodb://localhost:19999 cannot be reached: No suitable servers found: ...

### `--troeWriters`

`-troeWriters` · `CORAINE_TROEWRITERS` · Int · default: `8`
· values: 0-64 · plugin: mongoc-troe

The writer threads per tenant, each with a client of the pool while it writes - what they do: the plugin's
section above. `0`: no writers - every request writes its own history, after its response (before it with
`--troeSync`), and nothing is held while the server is down: a request whose history does not go in loses
it, counted.

### `--troeDownExit`

`-troeDownExit` · `CORAINE_TROEDOWNEXIT` · Int · default: `0`
· values: 0-86400 (seconds) · plugin: mongoc-troe

What the broker does when the history's server goes down while it serves. `0`: it keeps serving the current
state and its subscriptions; the history is held in memory, up to 8 MiB, retried, and written when the
server is back - past 8 MiB it is lost, and counted. With `<s>` the broker exits (code 1, at once, no clean
stop) after `<s>` seconds of the server down while history is held, or at the first document of history that
would be lost, whichever comes first. The history held is lost at the exit. With `--troeWriters 0` it exits
at the first history lost.

    coraine --database corDB --troe mongoc --troeDownExit 30

### `--troeInstanceCap`

`-troeCap` · `CORAINE_TROEINSTANCECAP` · Int · default: `1000000`
· values: 1-1000000 · plugin: mongoc-troe

The most instances per Attribute a temporal retrieve or query returns when it has no `lastN` or `firstN`
(§ 6.4.7.3); more there: a `200` with the first page and a `Link: <...?offsetN=<cap>>; rel="intervalafter"`
header for the next - as [`--troeInstanceCap`](#--troeinstancecap) of `--troe corDB`.

### `--troeValueIndexes`

`-troeValueIndexes` · `CORAINE_TROEVALUEINDEXES` · String · no default - no declared indexes (the admin API can add some)
· values: attribute IRIs, comma-separated, or a JSON array of `{ "attribute", "tenant"? }`; at most 20 · plugin: mongoc-troe

The attributes whose `q` value terms an index of the history serves, for temporal queries. Each declaration
is three partial indexes of `attrs`, partial on the attribute (`meta.a`): `cor_n_<id>` on `{meta.a, vn}` (a
number), `cor_t_<id>` on `{meta.a, vs}` (a string), `cor_a_<id>` on `{meta.a, va}` (an array - an array
matches `==`, a range and a list by an element, so those read the attribute's arrays too). In the history
database of every tenant it covers, applied when a tenant's history is opened; an index `cor_n_*` /
`cor_t_*` / `cor_a_*` that no declaration names is dropped then. No entity type: a history document holds
none - a declaration with one is refused (`409` from the admin API, the start stops for the option). Each
costs the writes of its attribute's history. The format and the other rules are those of
[`--dbValueIndexes`](#--dbvalueindexes); `/admin/troeIndexes` as for timescale
([TimescaleDB (the history)](installation.md#timescaledb-the-history)), its declarations kept in the default
tenant's history database (`metadata`, `_id: "troeIndexes"`). Needs `COR_FEATURE_DB_INDEXES` (on by default).

Measured 2026-12-02 (MongoDB 8.2.12, 20 000 instances of one attribute, one an array): `vn == 5` reads 10
buckets with the index, 10 000 without; a range 30; the array instances 1. The indexes take 248 KiB
(`cor_n_`) and 20 KiB (`cor_a_`).
An index holds a bucket's lowest and highest value, so it skips the buckets whose range misses the value:
with each entity's values in a narrow range the pre-filter takes 1.9 ms instead of 5.7 (5 000 entities); with
each spread over the whole range it skips none and costs 6-8 % of the request
([Performance](performance.md#the-q-pre-filter-and-declared-indexes-of-the-mongodb-history)).

    coraine --database corDB --troe mongoc --troeValueIndexes https://example.org/speed

## Plugin: oidc - loaded by `--auth oidc`

`oidc.so` takes the access tokens of an OpenID provider - a JWT the provider signed with RS256 or ES256 -
and decides each request at its admission, on its method and NGSI-LD operation and the token's roles and
tenants. Two roles: the read role reads (`GET`, `HEAD`, `OPTIONS` and the three query operations that are
POSTs), the write role reads and writes. No token, or one that does not hold: 401; a token without the role
or the tenant a request needs: 403. The provider's keys are fetched by a thread of the plugin; until there
are some, every request is a 503. Built with `COR_FEATURE_AUTH_OIDC` (on by default). Also documented in:
[Authorization](authorization.md#81-options).

### `--oidcIssuer`

`-oidcIssuer` · `CORAINE_OIDCISSUER` · String · default: no default - the broker does not start
· values: the provider's issuer URL · plugin: oidc

The provider's issuer: the `iss` every token must have, compared as a string. Without `--oidcDiscovery` or
`--oidcJwks` the keys are found through `<issuer>/.well-known/openid-configuration` (a trailing `/` of the
issuer is dropped first). Required - without it the broker stops at start:
`auth plugin 'oidc': no provider: --oidcIssuer (a token's iss is always checked)`.

A token of another issuer is a 401 with `error_description="wrong issuer"`. The issuer is what
`GET /.well-known/oauth-protected-resource` gives as `authorization_servers`.

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city

### `--oidcDiscovery`

`-oidcDiscovery` · `CORAINE_OIDCDISCOVERY` · String · default: no default - `<--oidcIssuer>/.well-known/openid-configuration`
· values: a URL (`http://`, `https://`), or a file (a path, or `file://`) · plugin: oidc

The provider's OpenID discovery document, for a broker that reaches the provider by another name than the
issuer's (inside a cluster: `http://keycloak:8080/...` while the tokens carry the public name). Its
`jwks_uri` gives the keys, and its `issuer` must be `--oidcIssuer` (OpenID Connect Discovery 1.0 § 4.3): a
document of another issuer is not used, the log says so
(`its issuer is '...', not --oidcIssuer's '...'`), and with no keys every request is a 503. The `jwks_uri`
in it must be one the broker can reach.

Not with `--oidcJwks`: the broker stops at start with
`auth plugin 'oidc': --oidcDiscovery and --oidcJwks: one or the other`.

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city \
            --oidcDiscovery http://keycloak:8080/realms/city/.well-known/openid-configuration

### `--oidcJwks`

`-oidcJwks` · `CORAINE_OIDCJWKS` · String · default: no default - the keys come from the discovery document
· values: a URL (`http://`, `https://`), or a file (a path, or `file://`) · plugin: oidc

The provider's JWK Set itself, instead of the discovery document: no discovery document is read.
`--oidcIssuer` is still required (the `iss` of a token is always checked). Not with `--oidcDiscovery`. A
JWK Set that cannot be read is in the log
(`oidc: the provider's keys (<where>): cannot open '<file>'`), and until it can every request is a 503
(`the provider's keys are not loaded yet`). A file is read again every `--oidcRefresh` seconds, as a URL is
fetched.

    coraine --database corDB --auth oidc --oidcIssuer https://idp.example.org/realms/city --oidcJwks /etc/coraine/jwks.json

### `--oidcAudience`

`-oidcAudience` · `CORAINE_OIDCAUDIENCE` · String · default: no default - `aud` is not checked
· values: an audience (a client id) · plugin: oidc

An audience the token's `aud` must hold (a string, or an array that has it). A token without it is a 401
with `error_description="wrong audience"`. Without the option every token the provider issued for any of
its clients is taken, and the broker says so at start
(`oidc: --oidcAudience not set - a token issued for any client of the provider is taken`). Keycloak puts a
client into `aud` only with an audience mapper on the client the applications log in with
([Authorization](authorization.md#82-with-keycloak)).

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcAudience coraine

### `--oidcLeeway`

`-oidcLeeway` · `CORAINE_OIDCLEEWAY` · Int · default: `60`
· values: 0-600 (seconds) · plugin: oidc

The clock skew allowed between the broker and the provider, in seconds: a token is taken until `exp` plus
the leeway, and from `nbf` minus it. A token outside it is a 401 with
`error_description="expired, or not yet valid"`. A token found in the token cache has its `exp` and `nbf`
checked again with the same leeway on every request. Out of range: the broker does not start
(`value 601 for option '--oidcLeeway' exceeds its upper limit. Allowed range: 0-600`).

    coraine --auth oidc --oidcIssuer https://idp.example.org/realms/city --oidcLeeway 0

### `--oidcRefresh`

`-oidcRefresh` · `CORAINE_OIDCREFRESH` · Int · default: `300`
· values: 1-86400 (seconds) · plugin: oidc

Seconds between two fetches of the provider's keys (the discovery document, then its `jwks_uri`; or
`--oidcJwks`). While there are no keys the fetch is repeated every second, whatever the option says - the
provider may start after the broker. A token signed with a key the set does not have (the provider rotated
its keys) is a 401 and has the keys fetched at once, at most once a second. A new key set empties the token
cache.

    coraine --auth oidc --oidcIssuer https://idp.example.org/realms/city --oidcRefresh 60

### `--oidcRolesClaim`

`-oidcRolesClaim` · `CORAINE_OIDCROLESCLAIM` · String · default: `realm_access.roles`
· values: a claim's path, dot-separated · plugin: oidc

Where in the token the roles are: a path of claim names separated by dots, each one an object member. The
claim is an array of strings, or a string of space-separated values (`scope`). The default is Keycloak's
realm roles; `resource_access.<client>.roles` is a Keycloak client's roles, `scope`, `roles` or `groups`
other providers'. A token whose claim does not hold `--oidcReadRole` or `--oidcWriteRole` may do nothing:
403 (`the token has neither role '...' nor '...' (claim '...')`). An empty value stops the broker at start
(`--oidcRolesClaim, --oidcReadRole, --oidcWriteRole, --oidcTenantsClaim: none may be empty`).

    coraine --auth oidc --oidcIssuer https://idp.example.org --oidcRolesClaim scope

### `--oidcReadRole`

`-oidcReadRole` · `CORAINE_OIDCREADROLE` · String · default: `ngsild-read`
· values: a role name · plugin: oidc

The role that reads: `GET`, `HEAD`, `OPTIONS`, and the queries that are POSTs -
`POST /ngsi-ld/v1/entityOperations/query`, `POST /ngsi-ld/v1/temporal/entityOperations/query` and
`POST /ngsi-ld/ex/v1/temporal/timepoint/entityOperations/query`. A token with only this role that writes gets a
403 (`a write needs the role 'ngsild-write' (claim 'realm_access.roles')`). Not empty (see
`--oidcRolesClaim`).

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcReadRole city-viewer

### `--oidcWriteRole`

`-oidcWriteRole` · `CORAINE_OIDCWRITEROLE` · String · default: `ngsild-write`
· values: a role name · plugin: oidc

The role that reads and writes: every request. Creating or updating a subscription is a write. Not empty
(see `--oidcRolesClaim`).

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcWriteRole city-editor

### `--oidcTenantsClaim`

`-oidcTenantsClaim` · `CORAINE_OIDCTENANTSCLAIM` · String · default: `tenants`
· values: a claim's path, dot-separated · plugin: oidc

Where in the token the tenants it may use are: a dot-separated path, as `--oidcRolesClaim`; an array of
strings, or a string of space-separated values. `default` is the default tenant (a request without
`NGSILD-Tenant`), `*` every tenant. A token without the claim may use the default tenant only; a token whose
claim names tenants may use those and no other - the default tenant only when `default` is among them. A
request in another tenant is a 403 (`the token may not use the tenant 't1' (claim 'tenants')`), decided
before the tenant is resolved, so a create in a tenant the token may not use makes no tenant. Not empty (see
`--oidcRolesClaim`). Not read with `--oidcAnyTenant`.

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcTenantsClaim org.tenants

### `--oidcAnyTenant`

`-oidcAnyTenant` · `CORAINE_OIDCANYTENANT` · Bool · default: `false`
· values: a flag · plugin: oidc

No tenant check: every token may use every tenant, and `--oidcTenantsClaim` is not read. The roles are
checked as without it. `GET /.well-known/oauth-protected-resource` then gives `"coraine_tenants": null`.

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcAnyTenant

### `--oidcAnonymousRead`

`-oidcAnonymousRead` · `CORAINE_OIDCANONYMOUSREAD` · Bool · default: `false`
· values: a flag · plugin: oidc

A read without a token (the reads of `--oidcReadRole`) is let in, in every tenant. A write without a token
is still a 401 (`no access token (Authorization: Bearer)`). A request that does send a token is decided on
the token, as without the option: a token that does not hold is a 401 even for a read.

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcAnonymousRead

### `--oidcOwnerMaxAge`

`-oidcOwnerMaxAge` · `CORAINE_OIDCOWNERMAXAGE` · Int · default: `86400` (a day)
· values: 1-31536000 (seconds) · plugin: oidc

A subscription's owner - the roles and tenants of the token that created it or last updated it - is kept
with the subscription and holds for this many seconds from that request. Each notification is sent only
while the owner holds, has a role that reads, and may use the subscription's tenant; after that none are
sent, until a request with a valid token updates the subscription and makes its sender the owner. This is
what bounds how long roles or tenants taken away at the provider still receive notifications: the token's
own `exp` is not used (a token lives minutes, a subscription months).

    coraine --auth oidc --oidcIssuer https://keycloak.example.org/realms/city --oidcOwnerMaxAge 3600

## Plugin: fdsc - loaded by `--auth fdsc`

`fdsc.so` takes what the FIWARE Data Space Connector's provider side has, unchanged: the access token
VCVerifier issues for a Verifiable Presentation (a JWT, checked as APISIX's `openid-connect` checks it), and
the ODRL policies of the ODRL-PAP, evaluated in the broker as OPA evaluates the Rego the PAP generates. No
token, or one that does not hold: 401; no policy that allows the request: 403
(`no policy allows the request`). Keys and policies are fetched by a thread of the plugin and replaced
whole; until the keys are there a request with a token is a 503, and until the policies are there every
request is. A source of keys (`--fdscDiscovery` or `--fdscJwks`) and a
source of policies (`--fdscPap` or `--fdscPolicies`) are required. The broker can also hold the policies
itself, on a port of its own - `--policyApiPort`, a core option
([Authorization](authorization.md#7-the-policy-api---the-broker-as-its-own-pap)). Also documented in:
[Authorization](authorization.md#31-options).

### `--fdscDiscovery`

`-fdscDiscovery` · `CORAINE_FDSCDISCOVERY` · String · default: no default - `--fdscJwks` is needed instead
· values: a URL (`http://`, `https://`), or a file (a path, or `file://`) · plugin: fdsc

The verifier's OpenID discovery document - the URL APISIX's `openid-connect` has as `discovery`
(`http://verifier:3000/services/<service>/.well-known/openid-configuration`). Its `jwks_uri` gives the keys,
its `issuer` the `iss` a token must have unless `--fdscIssuer` is given. A document without an `issuer`, and
no `--fdscIssuer`: every request with a token is a 503
(`the verifier's issuer is not known (its discovery document has none, and --fdscIssuer is not set)`).
Without it and without `--fdscJwks` the broker stops at start:
`auth plugin 'fdsc': no keys to check a token with: --fdscDiscovery or --fdscJwks`. With both,
`--fdscJwks` is used and the discovery document is not read.

    coraine --auth fdsc --fdscDiscovery http://verifier:3000/services/data-service/.well-known/openid-configuration \
            --fdscPap http://odrl-pap:8080

### `--fdscJwks`

`-fdscJwks` · `CORAINE_FDSCJWKS` · String · default: no default - the keys come from `--fdscDiscovery`
· values: a URL (`http://`, `https://`), or a file (a path, or `file://`) · plugin: fdsc

The verifier's JWK Set itself, instead of the discovery document. It needs `--fdscIssuer`: the broker stops
at start with `auth plugin 'fdsc': --fdscJwks needs --fdscIssuer: a token's iss is always checked`. A JWK
Set that cannot be read is in the log, and requests with a token are a 503 until it can
(`the verifier's keys are not loaded yet`).

    coraine --database corDB --auth fdsc --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org \
            --fdscPolicies /etc/coraine/policies.json

### `--fdscIssuer`

`-fdscIssuer` · `CORAINE_FDSCISSUER` · String · default: no default - the discovery document's `issuer`
· values: the verifier's issuer (a URL or a DID) · plugin: fdsc

The `iss` every token must have. Without it, the one the discovery document gives (re-read at every
refresh). Required with `--fdscJwks`. A token of another issuer is a 401 with
`error_description="wrong issuer"`. It is what `GET /.well-known/oauth-protected-resource` gives as
`authorization_servers`.

    coraine --auth fdsc --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org --fdscPap http://odrl-pap:8080

### `--fdscAudience`

`-fdscAudience` · `CORAINE_FDSCAUDIENCE` · String · default: no default - `aud` is not checked
· values: an audience - the verifier's service id · plugin: fdsc

An audience the token's `aud` must hold. VCVerifier sets `aud` to the service id. Without it a token the
verifier issued for another service is accepted - as APISIX accepts it; with it, such a token is a 401 with
`error_description="wrong audience"`. When given, `GET /.well-known/oauth-protected-resource` has it as
`fdsc_audience`.

    coraine --auth fdsc --fdscDiscovery http://verifier:3000/services/data-service/.well-known/openid-configuration \
            --fdscAudience data-service --fdscPap http://odrl-pap:8080

### `--fdscLeeway`

`-fdscLeeway` · `CORAINE_FDSCLEEWAY` · Int · default: `120`
· values: 0-600 (seconds) · plugin: fdsc

The clock skew allowed on a token's `exp` and `nbf`, in seconds: a token is taken until `exp` plus the
leeway, and from `nbf` minus it. 120 is what APISIX's `openid-connect` (lua-resty-openidc) allows. A token
outside it is a 401 with `error_description="expired, or not yet valid"`; a token from the token cache is
checked again on every request.

    coraine --auth fdsc --fdscDiscovery http://verifier:3000/services/data-service/.well-known/openid-configuration \
            --fdscPap http://odrl-pap:8080 --fdscLeeway 30

### `--fdscPap`

`-fdscPap` · `CORAINE_FDSCPAP` · String · default: no default - `--fdscPolicies` is needed instead
· values: the ODRL-PAP's base URL · plugin: fdsc

The ODRL-PAP whose policies decide (`http://odrl-pap:8080`). They are read from its `GET /policy`, page by
page (`?page=<n>&pageSize=100`) until a page is empty, and installed only when every page has been read: a
fetch that fails half-way keeps the policies in use. A policy that cannot be read is skipped and said in the
log. Without it and without `--fdscPolicies` the broker stops at start:
`auth plugin 'fdsc': no policies to decide with: --fdscPap or --fdscPolicies`. With both, `--fdscPolicies`
is used.

The broker's own policy API (`--policyApiPort`) is such a PAP: `--fdscPap http://127.0.0.1:<port>`.

    coraine --database corDB --policyApiPort 8081 --auth fdsc --fdscPap http://127.0.0.1:8081 \
            --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org

### `--fdscPolicies`

`-fdscPolicies` · `CORAINE_FDSCPOLICIES` · String · default: no default - `--fdscPap` is needed instead
· values: a URL (`http://`, `https://`), or a file (a path, or `file://`) · plugin: fdsc

The ODRL policies themselves, instead of a PAP: a JSON array - of ODRL policies, or the PAP's own listing
(`[{"id", "odrl:uid", "odrl": "<the policy as a string>"}]`) - a single policy object, or an object whose `@graph`
holds the policies. Read again every
`--fdscRefresh` seconds. A file that is not JSON leaves the policies in use (none at first: every request
is a 503, `the policies are not loaded yet`).

    coraine --database corDB --auth fdsc --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org \
            --fdscPolicies /etc/coraine/policies.json

### `--fdscOrganization`

`-fdscOrganization` · `CORAINE_FDSCORGANIZATION` · String · default: no default - the PAP's default DID, `urn:ngsi-ld:organization:0b03975e-7ded-4fbd-9c3b-a5d6550df7e2`
· values: a DID · plugin: fdsc

The provider's DID - the PAP's `GENERAL_ORGANIZATION_DID`. A policy's `vc:role` reads the roles the
credential's subject has for this organisation: the `names` of the entry of `credentialSubject.roles` whose
`target` is this DID. A credential whose roles are for another target holds no role here. Two entries for
the organisation with different names are OPA's `eval_conflict_error`: a 503. Set it to what the PAP has.

    coraine --auth fdsc --fdscDiscovery http://verifier:3000/services/data-service/.well-known/openid-configuration \
            --fdscPap http://odrl-pap:8080 --fdscOrganization did:web:provider.example.org

### `--fdscRefresh`

`-fdscRefresh` · `CORAINE_FDSCREFRESH` · Int · default: `30`
· values: 1-86400 (seconds) · plugin: fdsc

Seconds between two fetches of the keys and the policies. While either is missing, both are fetched every
second, whatever the option says - the verifier and the PAP may start after the broker. A token signed with
a key the set does not have (VCVerifier makes a new key at every start) is a 401 and has the keys fetched at
once, at most once a second. A policy written to the PAP is in use within this many seconds. A new key set
empties the token cache.

    coraine --auth fdsc --fdscDiscovery http://verifier:3000/services/data-service/.well-known/openid-configuration \
            --fdscPap http://odrl-pap:8080 --fdscRefresh 5

### `--fdscAnonymous`

`-fdscAnonymous` · `CORAINE_FDSCANONYMOUS` · Bool · default: `false`
· values: a flag · plugin: fdsc

A request without a token is not a 401: it is let in as no one, and the policies decide it - only a policy
whose assignee is `vc:any` can allow it anything; for the rest it is a 403. A request with a token that does
not hold is still a 401.

    coraine --database corDB --auth fdsc --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org \
            --fdscPolicies /etc/coraine/policies.json --fdscAnonymous

### `--fdscNgsild`

`-fdscNgsild` · `CORAINE_FDSCNGSILD` · Bool · default: `false`
· values: a flag · plugin: fdsc

Decide on the entity, as NGSI-LD has it, instead of as the Data Space Connector does - so decisions differ
from the connector's. `ngsi-ld:entityType` is then the entity's own types, expanded: the body's for a
create, the stored entity's for everything else; each entity of a batch on its own (a denied one is its 403
in the 207), each entity of a query on its own (the denied ones left out); the action is the NGSI-LD
operation, not the HTTP method. Without it, `ngsi-ld:entityType` is what the connector reads: the type part
of the id in the path, else `?type=` as one string, else the body's `type`.

Only with it: the words `ngsi-ld:tenant` and `ngsi-ld:attribute` (a policy that uses one is skipped without
it, and the log says why:
`policy '<uid>' skipped: 'ngsi-ld:tenant' is coraine's own word - only with --fdscNgsild`); and the
notifications - decided for the subscription's owner, entity by entity, the owner's credential kept with the
subscription (`--fdscOwnerMaxAge`). Without it a subscription notifies what matches, and no credential is
kept. Not available in the APISIX plugin: it needs the stored entity
([Authorization](authorization.md#6---fdscngsild---decided-on-the-entity)).

    coraine --database corDB --auth fdsc --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org \
            --fdscPolicies /etc/coraine/policies.json --fdscNgsild

### `--fdscOwnerMaxAge`

`-fdscOwnerMaxAge` · `CORAINE_FDSCOWNERMAXAGE` · Int · default: `0` (until the credential's own end)
· values: 0-31536000 (seconds) · plugin: fdsc

With `--fdscNgsild` only (without it no owner is kept, and the option changes nothing). A subscription's
owner - the credential of the token that made or last updated it, kept for its notifications - holds for
this many seconds from that request; after that its notifications go without entities, until the owner
updates the subscription. 0: until the credential's own `validUntil` (VC 1.1: `expirationDate`); a
credential past it no longer holds whatever this option says. A kept credential is never checked again for
revocation: this is what bounds how long a revoked one still receives notifications.

    coraine --database corDB --auth fdsc --fdscJwks /etc/coraine/jwks.json --fdscIssuer did:web:verifier.example.org \
            --fdscPolicies /etc/coraine/policies.json --fdscNgsild --fdscOwnerMaxAge 86400

### `--fdscStrippedPath`

`-fdscStrippedPath` · `CORAINE_FDSCSTRIPPEDPATH` · Bool · default: `false`
· values: a flag · plugin: fdsc

`http:path` reads the `x-stripped-path` header when the request has one, as the connector's Rego does;
without the option it reads the request's own path, and the header is ignored. Only behind a gateway that
sets the header and drops a client's: a client that can send it chooses the path an `http:isInPath` rule
sees ([Authorization](authorization.md#44-where-coraine-decides-otherwise-on-purpose)).

    coraine --auth fdsc --fdscDiscovery http://verifier:3000/services/data-service/.well-known/openid-configuration \
            --fdscPap http://odrl-pap:8080 --fdscStrippedPath

---

## coraine-import

`coraine-import` is the writer half of a migration: a program of its own beside the broker, not a broker
option. It reads a migration stream - one JSON record per line, expanded NGSI-LD - writes it into the stores
its options name, prints a report on stderr (its log is stdout) and exits: 0 when every record was imported,
1 when any was refused or the stores could not be opened. It loads the broker's store plugins and takes
their options by the broker's names, so what it writes is what a broker started with the same store
options reads; the broker must not run on those stores during the import. The options below are
coraine-import's: `coraine-import -u` lists them, with the options of the store plugins it loads
(`coraine-import --database corDB --troe corDB -u` lists corDB's). Its environment variables have the
broker's `CORAINE_` prefix and the same names as the broker's - a shell that sets `CORAINE_DATABASE` for a
broker sets it for the import too. Built with `COR_FEATURE_MIGRATE` (on by default). Also documented in:
[Migrating a database to coraine](migration.md#step-by-step).

### `--file`

`-f` · `CORAINE_FILE` · String · default: no default - required (see below)
· values: a path, or `-` for stdin · plugin: coraine-import

The migration stream: one JSON object per line, records of kind `header`, `entity`, `subscription`,
`registration`, `temporalEntity` and `temporalInstance`, every name expanded
([The stream](migration.md#the-stream)). Records are written in the order they come. A refused record is
named on stderr by its line in the stream and the reason, and the import goes on with the next:

    stream.ndjson:4: entity: entity type 'Room' is not expanded - the stream must hold expanded NGSI-LD (full IRIs, core terms short)

A record already in the target store is refused - an import never overwrites - so importing the same stream
again refuses everything that went in the first time
(`-:2: entity: 'urn:ngsi-ld:Room:1' already exists in the target`). A file that cannot be opened:
`coraine-import: cannot open '<path>'`, exit code 1.

The option is marked required, but a missing `--file` is not refused at start: the stores are opened first,
and with `--database corDB` the program then crashes (SIGSEGV). Always give it.

    coraine-import --database corDB --dbDir /var/lib/coraine --troe corDB --file stream.ndjson
    coraine-import -db corDB --dbDir /var/lib/coraine -f - < stream.ndjson

### `--database`

`-db` · `CORAINE_DATABASE` · String · default: `mongoc`; `corDB` in a build without mongoc
· values: `mongoc`, `corDB`, `ramDB` (the plugins in `<plugin dir>/db/currentState/` that it is built with), or a path to a `.so` · plugin: coraine-import

The current-state store the entities, subscriptions and registrations are written into - the broker's
`--database`, with the same plugins and the same resolution (`/opt/seamware/plugins`, or
`SEAMWARE_PLUGIN_DIR`). Its plugin's options are added to the command line: `--dbHost` ... for mongoc,
`--dbDir` ... for corDB ([Plugin: corDB](#plugin-cordb-loaded-by-database-cordb)). `ramDB` keeps
nothing after the import exits. A plugin that is not there stops the import with the usage
(`DB plugin 'bogus' (/opt/seamware/plugins/db/currentState/bogus.so): not found`, exit code 1); a store that
cannot be opened too (`corDB: --dbDir '/x': Permission denied` ... `main: dbStart failed`, exit code 1).

    coraine-import --database corDB --dbDir /var/lib/coraine --file stream.ndjson
    coraine-import --database mongoc --dbHost mongo --file stream.ndjson

### `--troe`

`-troe` · `CORAINE_TROE` · String · default: `none`
· values: `none`, `timescale`, `corDB`, `ramDB`, or a path to a `.so` · plugin: coraine-import

The temporal store the history (`temporalEntity` and `temporalInstance` records) is written into - the
broker's `--troe`, with the same plugins; its plugin's options are added (`--troeHost` ... for timescale).
The history is written in batches of 500 events, one transaction each. With `none` every history record is
refused (`temporalEntity: the importer runs without a TRoE store (--troe) - nowhere to put the history`),
and the exit code is 1. The current state is written as it is: a store that records history at its write
sites (`--troe corDB`) records none for the import's writes - the history is what the stream says.

    coraine-import --database corDB --dbDir /var/lib/coraine --troe corDB --file stream.ndjson
    coraine-import --database mongoc --dbHost mongo --troe timescale --troeHost pg --file stream.ndjson

### `--apiPlugins`

`-api` · `CORAINE_APIPLUGINS` · String · default: none - no API plugin
· values: a comma-separated list of API plugins: `ngsiv2`; a short name or a path to the `.so` · plugin: coraine-import

API plugins to load for what a record needs of them - the broker's `--apiPlugins`, with the same plugins and the
same resolution (`<plugin dir>/api/<name>.so`; a name with a `/` is a path). Their routes are not served and
their options not taken: the import uses only the hooks they install. A subscription whose `notification.format`
is one of NGSIv2's (`x-ngsiv2-*`, what the NGSIv2 reader writes for an Orion subscription,
[Subscriptions](migration.md#subscriptions)) needs the NGSIv2 API plugin, as on the broker; without it the
subscription is refused and the exit code is 1:

    stream.ndjson:5: subscription: 'urn:ngsi-ld:Subscription:65a1b2c3d4e5f6a7b8c9d0e1': 'notification.format' x-ngsiv2-normalized needs the NGSIv2 API plugin (--apiPlugins ngsiv2)

A plugin that is not there stops the import before anything is read, with the usage
(`API plugin 'nosuch' (/opt/seamware/plugins/api/nosuch.so): not found`, exit code 1). A plugin that needs
the broker itself does not load in the importer: `admin` is refused the same way, naming the symbol it lacks.

    coraine-import --database corDB --dbDir /var/lib/coraine --apiPlugins ngsiv2 --file stream.ndjson

### `--bridges`

`-br` · `CORAINE_BRIDGES` · String · default: none - no bridge
· values: a comma-separated list of bridge plugins: `mqtt`; a short name or a path to the `.so` · plugin: coraine-import

Bridge plugins to load for the notification schemes they bring - the broker's `--bridges`, with the same plugins
and the same resolution (`<plugin dir>/bridge/<name>.so`). Each is loaded only: no transport is brought up,
nothing is published, its options are not taken. A subscription that notifies over MQTT (`notification.endpoint.uri`
`mqtt://` or `mqtts://` - an Orion MQTT subscription, [Subscriptions](migration.md#subscriptions)) needs the MQTT
bridge, as on the broker; without it the subscription is refused and the exit code is 1:

    stream.ndjson:11: subscription: 'urn:ngsi-ld:Subscription:65a1b2c3d4e5f6a7b8c9d0e6': 'notification.endpoint.uri': no notification transport for this scheme is loaded

A plugin that is not there stops the import before anything is read, with the usage
(`bridge plugin 'nosuch' (/opt/seamware/plugins/bridge/nosuch.so): not found`, exit code 1).

    coraine-import --database corDB --dbDir /var/lib/coraine --apiPlugins ngsiv2 --bridges mqtt --file stream.ndjson

### `--verbose`

`-v` · `CORAINE_VERBOSE` · Bool · default: `false`
· values: a flag · plugin: coraine-import

The info and verbose lines of the log (`I:` and `V:`, stdout): the store plugins coming up, the tenants
created, the stores closed. The report on stderr is printed with or without it.

    coraine-import -v --database corDB --dbDir /var/lib/coraine --file stream.ndjson

### `--traceLevels`

`-t` · `CORAINE_TRACELEVELS` · String · default: no default - no trace levels
· values: trace levels - numbers and ranges, comma-separated (`0-255`) · plugin: coraine-import

The trace levels of the log, as the broker's `--traceLevels`. A release build has its traces compiled out:
a trace level then turns nothing on, and the log says so once
(`--traceLevels ...: this broker is a release build, its traces are compiled out - nothing to turn on`).
A build with traces: `coraine-build --debug`.

    coraine-import -t 0-255 --database corDB --dbDir /var/lib/coraine --file stream.ndjson

### `--version`

`-V` · `CORAINE_VERSION` · Bool · default: `false`
· values: a flag · plugin: coraine-import

Prints `coraine-import <version>` and exits 0, before anything else is read or loaded.

    $ coraine-import -V
    coraine-import 0.6.0

### `--usage`

`-u` · no environment variable · Bool · default: `false`
· values: a flag · plugin: coraine-import

Prints the options - those of the store plugins `--database` and `--troe` name included - and exits 0.
An unknown option prints the same after `coraine-import: unrecognized option: <option>`, and exits 1.

    coraine-import --database corDB --troe corDB -u

### `--Usage`

`-U` · no environment variable · Bool · default: `false`
· values: a flag · plugin: coraine-import

Prints the options as a table - long and short name, environment variable, required or optional, type, and
the default value - and exits 0.

    coraine-import -U

**The store plugins' options.** The options below are not coraine-import's: they are the mongoc plugin's, present because `--database`
defaults to `mongoc`, and they are the broker's options of the same names (owner: the mongoc plugin -
[Plugin: mongoc](#plugin-mongoc-loaded-by-database-mongoc-the-default)). With `--database corDB`
they are not there, and corDB's are; with `--troe timescale`, timescale's are added
([Plugin: timescale](#plugin-timescale-loaded-by-troe-timescale)). An import into mongoc was not run here
(it needs MongoDB).

### `--dbHost`

`-dbHost` · `CORAINE_DBHOST` · String · default: `localhost`
· values: a host name or address · plugin: mongoc

The MongoDB server's host, as the broker's `--dbHost`. Not used with `--dbURI`.

    coraine-import --database mongoc --dbHost mongo --file stream.ndjson

### `--dbPort`

`-dbPort` · `CORAINE_DBPORT` · UShort · default: `27017`
· values: 1-65535 · plugin: mongoc

The MongoDB server's port, as the broker's `--dbPort`.

    coraine-import --database mongoc --dbHost mongo --dbPort 27018 --file stream.ndjson

### `--dbName`

`-dbName` · `CORAINE_DBNAME` · String · default: `cor`
· values: a database name prefix · plugin: mongoc

The database name of the default tenant, and the prefix of every tenant's (`cor-t1`), as the broker's
`--dbName` - the import and the broker must use the same.

    coraine-import --database mongoc --dbHost mongo --dbName city --file stream.ndjson

### `--globalDb`

`-globalDb` · `CORAINE_GLOBALDB` · String · default: `coraine`
· values: a database name · plugin: mongoc

The database for the state of no tenant (the hosted JSON-LD contexts), as the broker's `--globalDb`.

    coraine-import --database mongoc --dbHost mongo --globalDb coraine --file stream.ndjson

### `--dbUser`

`-dbUser` · `CORAINE_DBUSER` · String · default: no default - no authentication
· values: a MongoDB user · plugin: mongoc

The MongoDB user, as the broker's `--dbUser` - used only when `--dbPwd` is given too, and not with `--dbURI`; percent-encoded, as there.

    coraine-import --database mongoc --dbHost mongo --dbUser coraine --dbPwd "$PW" --file stream.ndjson

### `--dbPwd`

`-dbPwd` · `CORAINE_DBPWD` · String · default: no default - no password
· values: a password · plugin: mongoc

The MongoDB user's password, as the broker's `--dbPwd` - used only with `--dbUser`, and not with `--dbURI`; percent-encoded, as there. `CORAINE_DBPWD` keeps it off the command line.

    CORAINE_DBPWD=... coraine-import --database mongoc --dbHost mongo --dbUser coraine --file stream.ndjson

### `--dbURI`

`-dbURI` · `CORAINE_DBURI` · String · default: no default - built from `--dbHost`, `--dbPort`, `--dbUser`, `--dbPwd`
· values: a MongoDB connection URI · plugin: mongoc

The whole connection URI (a replica set, TLS, options), as the broker's `--dbURI`: `--dbHost`, `--dbPort`, `--dbUser` and `--dbPwd` are then not used.

    coraine-import --database mongoc --dbURI 'mongodb://mongo-0,mongo-1/?replicaSet=rs0' --file stream.ndjson

### `--dbTimeout`

`-dbTimeout` · `CORAINE_DBTIMEOUT` · UShort · default: `30`
· values: 1-3600 (seconds) · plugin: mongoc

How long the connection to MongoDB is tried before the import gives up (`mongoc: ping failed: No suitable
servers found` ... `main: dbStart failed`, exit code 1), as the broker's `--dbTimeout`.

    coraine-import --database mongoc --dbHost mongo --dbTimeout 5 --file stream.ndjson

### `--dbGeoExact`

`-dbGeoExact` · `CORAINE_DBGEOEXACT` · Bool · default: `false` · plugin: mongoc · feature: `GEOQ`

The broker's `--dbGeoExact`, accepted because the mongoc plugin's options are this program's too - and it changes
nothing an import does: it is about queries.

### `--dbCoroutines`

`-dbCoroutines` · `CORAINE_DBCOROUTINES` · Bool · default: `false` · plugin: mongoc · feature: `DB_COROUTINES`

The broker's `--dbCoroutines`, accepted because the mongoc plugin's options are this program's too - and it
changes nothing an import does: coraine-import has no HTTP loop and runs no coroutine, so the plugin's stream
(installed, as in the broker) waits with `poll()`, as libmongoc's own does.

### `--dbValueIndexes`

`-dbValueIndexes` · `CORAINE_DBVALUEINDEXES` · String · default: no default - no declared indexes
· values: expanded attribute names, comma-separated, or a JSON array of `{attribute, type, tenant}` · plugin: mongoc

The declared indexes - the attributes whose `q` an index serves - as the broker's `--dbValueIndexes`.

    coraine-import --database mongoc --dbHost mongo --dbValueIndexes https://ex.org/temperature --file stream.ndjson

## coraine-build

`coraine-build` builds a coraine of your own - feature switches, HTTP server, bridges, profile-guided or
tuned - from the exact source of the installed packages (the `coraine-dev` package's tarball), or from a
directory of git clones. A shell script beside the broker (`packaging/deb/coraine-build` in the source), not
a broker option. Everything is written into the directory it is given; root is not needed. The result is in
`<dir>/install`: `bin/coraine` (or `--name`'s), `bin/coraine-import`, `plugins/...`,
`etc/contextSourceExtras.json`, with `--tune` `etc/tune.env`, with dds `etc/bridges.json` and
`etc/dds-types/`, and `env` - `. <dir>/install/env` puts `bin/` first on `PATH` and points the broker at
its own plugins and etc (`SEAMWARE_PLUGIN_DIR`, `SEAMWARE_ETC_DIR`, `CORAINE_CONTEXTSOURCEEXTRAS`). The
options below are coraine-build's; it reads no `CORAINE_*` variables. `<dir>`, its one argument, is a new
or empty directory, or one an earlier coraine-build unpacked into (the source is then reused:
`coraine-build: reusing the source already in <dir>`); any other directory is refused
(`<dir> is neither empty nor a coraine-build directory`). `<dir>/install` is emptied at every build. Without
`<dir>` (and without a list option) it prints the help and exits 1. An unknown option:
`coraine-build: unknown option '<option>' (--help)`, exit 1. Each phase is one line
(`coraine-build: phase build`, `install`, `bridges`, `check`, `done`; `tools`, `train` with `--pgo` /
`--tune`). Also documented in: [Building from source - in detail](building-details.md#every-choice-coraine-build-offers).

### `--release`

no short form · no environment variable · flag · default: the build mode when no other is given
· values: a flag · tool: coraine-build

Optimised, with the traces compiled out - what the coraine package holds before profile-guiding.
`--release`, `--debug`, `--pgo` and `--tune` are one choice: the last one given decides.

    coraine-build --source ~/git --bridges none /tmp/cb

### `--debug`

no short form · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

The traces compiled in, so `--traceLevels` turns them on - for reproducing a crash report. The bridges are
built in their debug flavour too.

    coraine-build --debug --source ~/git /tmp/cb

### `--pgo`

no short form · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

Profile-guided release: built instrumented, trained here on the measured request shapes, rebuilt with the
profile - what the coraine package and the image hold. A few minutes more than `--release`; needs `curl`,
`wrk` and `python3` (`coraine-build: --pgo needs wrk`). The training's tools (corTestClient, corRequest) are
built into `<dir>` first, and its output is kept in `<dir>/pgo.log`; a part of the training that fails
stops the build (the profile would lack it). With `--http-server mhd` or `builtin`, not `both`: the training
runs one server, so the other would be compiled as code never run
([Performance](performance.md#profile-guided-make-pgo)).

    coraine-build --pgo --source ~/git /tmp/cb

### `--tune`

no short form · no environment variable · String · default: no default - not tuned
· values: a workload file · tool: coraine-build

`--pgo` trained on your workload instead of the measured request shapes, and the knobs measured on it - the
best kept in `<dir>/install/etc/tune.env` (`TUNE_DBLOCKPREFER`, `TUNE_ALLOCATOR`: the `--dbLockPrefer` and
the allocator to preload). Needs what `--pgo` needs; a file that is not there:
`coraine-build: --tune: no workload file '<file>'`. Not with `--http-server both`
([Extreme performance](extreme-performance.md#the-workload-file)).

    coraine-build --tune workload.json --source ~/git /tmp/cb

### `--features`

no short form · no environment variable · String · default: no default - every switch at its default
(`--list-features`)
· values: comma-separated `NAME=ON|OFF` (also `on`/`off`, `1`/`0`), `NAME` with or without `COR_FEATURE_`; `--features=<list>` too · tool: coraine-build

The feature switches: what is compiled into the broker and its plugins, and what is left out - a route left
out answers 501 (`'GET /ngsi-ld/v1/csourceRegistrations' is not included in this build of coraine`). A name
that is not a switch: `coraine-build: --features: no feature 'FOO' (--list-features)`; a value that is not
ON or OFF is refused too. `MONGOC=OFF` builds without the mongo-c driver, which is otherwise needed (v2 -
`pkg-config mongoc2`, or the one `coraine-dev` bundles in `/opt/seamware`); `CORDB=OFF` without the corDB
repository - one of the two stays ON (`coraine-build: --features MONGOC=OFF,CORDB=OFF: no current-state store -
the broker keeps its entities in mongoc (MongoDB) or corDB; build at least one`), and `--pgo` / `--tune` refuse
`CORDB=OFF` (their training runs corDB); `ICU_COLLATION=ON` needs ICU
(`libicu-dev`). Switches that need another one are turned off without it (`--list-features --json` names
them, `requires`) ([Compiling out what you don't need](building-details.md#compiling-out-what-you-dont-need)).

    coraine-build --features REGISTRATIONS=OFF,SERVICE_EXECUTION=OFF,MONGOC=OFF --source ~/git /tmp/cb

### `--http-server`

no short form · no environment variable · String · default: `mhd`
· values: `mhd` (libmicrohttpd), `builtin` (corHttp, no external library), `both` (the two, the broker
running one: `--httpServer`); `--http-server=<s>` too · tool: coraine-build

The broker's HTTP server, or both. With `builtin` the switches that need libmicrohttpd are off -
`POLICY_API`, so the broker built has no `--policyApiPort`. With `both` they are in, and the broker refuses
to start one of them on the built-in server ([`--httpServer`](#--httpserver)). `--pgo` and `--tune` take
`mhd` or `builtin`: their training runs one server, so a `both` build's other one would be compiled as code
never run (`coraine-build: --http-server both: not with --pgo yet (its training runs one server - the other
would be compiled as code never run)`). Another value:
`coraine-build: --http-server: '<s>' - mhd, builtin or both`; `both` from a source without it:
`coraine-build: --http-server both: this source has no such build (coraine-build --list-http-servers)`
([Choosing the HTTP server](building-details.md#choosing-the-http-server)).

### `--optimize`

no short form · no environment variable · String · default: `speed`
· values: `speed`, `size`; `--optimize=<o>` too · tool: coraine-build

What the broker's defaults spend RAM on. `size` is for small hardware: one malloc arena for the process -
with mongoc, 198 MB after 100 000 entities created in batches of 1000 against 27 MB, on 4 CPUs, for 0-3 %
of the requests; with corDB 182 MB against 173 MB, for up to 17 % of the creates. `MALLOC_ARENA_MAX`, when
set, still decides. Another value: `coraine-build: --optimize: '<o>' - speed or size`
([COR_OPTIMIZE](building-details.md#cor_optimize)).

    coraine-build --optimize size --http-server builtin --source ~/git /tmp/cb

### `--bridges`

no short form · no environment variable · String · default: `mqtt,modbus,cep`
· values: comma-separated `mqtt`, `modbus`, `dds`, `ckan`, `opcua`, `aas`, `cep`, or `none`; `--bridges=<list>` too · tool: coraine-build

The bridge plugins to build beside the broker, each from its own repository in the source, into
`<dir>/install/plugins/bridge/` (the broker's own `loopback.so` is always built). A name that is not a bridge
stops the build (`coraine-build: --bridges: no bridge '<b>' (--list-bridges)`), and so does one that
cannot be built here, saying why (`--bridges: mqtt cannot be built here - libmosquitto's headers are not
installed (libmosquitto-dev)`) - before anything is compiled. With `dds`, `etc/bridges.json` is the image's
default DDS configuration (domain 0, no topics) with `etc/dds-types/`: the DDS bridge does not start without
one.

    coraine-build --bridges mqtt,dds --source ~/git /tmp/cb
    coraine-build --bridges none --source ~/git /tmp/cb

### `--list-bridges`

no short form · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

Prints every bridge - its name, whether it is a default, what it is, and, when it cannot be built here, why
not - and exits 0. With `--json`: a JSON array of `{name, default, description, available, why}`. No
`<dir>` is needed (a temporary one is used and removed); with `--source <dir of clones>` the clones are read
as they are checked out, nothing is exported.

    $ coraine-build --list-bridges --source ~/git
    coraine 0.6.0~git20261023.cf852586 - bridges (--bridges NAME,...):
      mqtt     default  MQTT - NGSI-LD over MQTT topics (mqtt.so, libmosquitto)
      modbus   default  Modbus TCP - values between Modbus registers and entities (modbus.so, no library)
      dds               DDS - topics, services and actions between DDS and entities (dds.so, eProsima Fast DDS and the DDS Enabler)
      ...

### `--list-http-servers`

no short form · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

Prints the `--http-server` values the source can build and exits 0 - the values its CMakeLists.txt offers
for `COR_HTTP_SERVER`; a source from before `both` offers `mhd` and `builtin`. With `--json`: a JSON array.
No `<dir>` is needed; `--source` and `--ref` as for `--list-bridges`.

    $ coraine-build --list-http-servers --json --source ~/git
    ["mhd", "builtin", "both"]

### `--list-features`

no short form · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

Prints every feature switch of the source - its name (without `COR_FEATURE_`), its default and what it
is - and exits 0. With `--json`: a JSON array of `{name, default, description, group, requires}`. No `<dir>`
is needed, as for `--list-bridges`.

    $ coraine-build --list-features --source ~/git
    coraine 0.6.0~git20261023.cf852586 - feature switches (--features NAME=ON|OFF):
      SUBSCRIPTIONS            ON   Enable Context Information Subscriptions + notifications
      REGISTRATIONS            ON   Enable Context Source Registration CRUD (§ 12)
      ...

### `--json`

no short form · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

With `--list-features` or `--list-bridges`: the list as a JSON array. For a feature, `group` is the
CMakeLists.txt group it is in (`# Group: <name> - ...`), and `requires` names the switches it is turned off
without, and a build setting as `NAME=value` (`"HTTP_SERVER=mhd"`: libmicrohttpd, not the built-in server).
Without a list option it changes nothing.

    $ coraine-build --list-features --json --source ~/git
    ...
      {"name": "POLICY_API", "default": true, "description": "...", "group": "Security", "requires": ["HTTP_SERVER=mhd"]},

### `--name`

no short form · no environment variable · String · default: `coraine`
· values: 1-64 of `A-Z a-z 0-9 . _ -`, starting with a letter or a digit; not `coraine-import`; `--name=<exe>` too · tool: coraine-build

The broker's executable: `<dir>/install/bin/<exe>` - a broker built for one role (a cor-agent, an edge
node) named after it. It reads the same `CORAINE_*` environment variables whatever it is called. Refused:
`coraine-build: --name coraine-import is the migration tool's`, and a name of other characters.

    coraine-build --name edge1 --bridges none --source ~/git /tmp/cb
    . /tmp/cb/install/env && edge1 --database corDB

### `--image`

no short form · `IMAGE_BASE`, `CONTAINER_ENGINE` · String, `[registry[:port]/]repository[:tag]` · default: none
· values: an image name, e.g. `localhost/coraine:mine` · tool: coraine-build

The build as a container image too, besides `<dir>/install`: this distribution's base image (`ID:VERSION_ID`
of `/etc/os-release` - `IMAGE_BASE` names another), the packages of the libraries the build links (named by
dpkg; a library under `/usr/local` or `/opt` copied to the same path), and `install/` laid out as the
published image's - the broker in `/usr/local/bin`, plugins and `etc` in `/opt/seamware`, its entrypoint
(`coraine-start`) and healthcheck (`coraine-health`). Built with docker, else podman (`CONTAINER_ENGINE` names
one); the image's context is `<dir>/image`. Debian and Ubuntu only. Checked before anything is compiled:
`coraine-build: --image: neither docker nor podman is installed`, `'docker info' fails - is its daemon running,
may this user use it?`, `the image's packages are named by dpkg - Debian and Ubuntu only`, and a name of other
characters (`[registry[:port]/]repository[:tag] - the repository lower-case a-z 0-9 . _ / -`).

    coraine-build --source ~/git --image localhost/coraine:mine /tmp/cb
    docker run --rm -p 1026:1026 localhost/coraine:mine --database corDB

### `--image-file`

no short form · no environment variable · Bool · default: off
· values: a flag · tool: coraine-build

`--image`'s image saved as a file too, for a machine without a registry: `<dir>/image.tar.gz` - the engine's
`save`, gzipped, the image's name and tag inside it. `docker load -i` and `podman load -i` read it as it is.
Written under a temporary name and renamed when complete, so a save that fails or is interrupted leaves no
`image.tar.gz`. The summary gives its path, its size and how to load it. Without `--image` it is refused before
anything is compiled: `coraine-build: --image-file needs --image (the image is saved under its name)`. Size:
**66 MiB** (69,292,705 bytes) for the default bridges - the image itself is 66 MiB too: this docker keeps its layers compressed already, and gzip takes 1.3 % off its `save` (release, 24 Nov 2026, Ubuntu 26.04) ([Output: Docker image](building-details.md#output-docker-image)).

    coraine-build --source ~/git --image localhost/coraine:mine --image-file /tmp/cb
    scp /tmp/cb/image.tar.gz edge:                    # then, on that machine:
    docker load -i image.tar.gz
    docker run --rm -p 1026:1026 localhost/coraine:mine --database corDB

### `--source`

no short form · `LIBS_REF` (with a directory; `--ref` per repository) · String · default: `/usr/share/coraine/src/coraine-src.tar.xz` (installed by `coraine-dev`)
· values: a source tarball, or a directory of git clones · tool: coraine-build

Where the source comes from.

- A file: the source tarball. Without `--source` and without `coraine-dev` installed, nothing can be built
  or listed: `coraine-build: no source tarball at /usr/share/coraine/src/coraine-src.tar.xz (is coraine-dev
  installed? --source names another, or a directory of clones)`.
- A directory: git clones of coraine and every Cor-Lib side by side, as `corLibs/bootstrap.sh` clones them
  (`~/git`). The tarball is exported from them as the packages' is (`coraine/packaging/deb/source.sh`):
  coraine at the commit checked out, each lib at `origin/main` - or, with `LIBS_REF=HEAD` in the
  environment, at the branch each clone has checked out. Committed trees only: uncommitted changes are not
  built. `coraine-dev` is not needed. A directory without a coraine clone:
  `coraine-build: --source <dir>: no coraine clone in it (coraine/packaging/deb/source.sh)`.

The source is unpacked into `<dir>` once; a later build in the same `<dir>` reuses it, whatever `--source`
then says.

    coraine-build --source ~/git /tmp/cb
    LIBS_REF=HEAD coraine-build --source ~/git /tmp/cb

### `--ref`

no short form · no environment variable · String, `<repo>=<ref>`, once per repository · default: none
· values: a repository of the `--source` directory and a git ref of its clone · tool: coraine-build

With `--source <dir>`: what of one clone goes into the build instead of the default (coraine: the commit
checked out; c3 and each lib: `origin/main`, or `LIBS_REF`'s) - a branch (`feat/x`), a remote's
(`origin/feat/x`), a tag, a commit, `HEAD`. Each ref is checked in its clone before anything is exported;
`MANIFEST.txt` in `<dir>` names the ref and commit of every repository that went in. `--list-features` and
`--list-bridges` read the clones at their refs too - a branch's switches are its own. Refused:
`coraine-build: --ref: only with --source <dir> - a tarball's source is what it is`, a repository named
twice, a ref the clone does not have (`coraine-build: --ref corNgsild=feat/y: /home/me/git/corNgsild has no
'feat/y'`), and a `<dir>` that already holds an unpacked source (the refs would not be in it).

    coraine-build --source ~/git --ref coraine=origin/main --ref corNgsild=feat/x /tmp/cb

### `--help`

`-h` · no environment variable · flag · default: off
· values: a flag · tool: coraine-build

Prints the help and exits 0.

    coraine-build --help
