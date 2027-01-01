# Ideas

Every idea for coraine in one place - what is planned and what is only possible. None of it is a
commitment; [the roadmap](roadmap.md) says which of these are next. The day-to-day backlog is
[the second half of it](roadmap.md#the-backlog-in-detail).

Each idea: one line, then what there is to say about it, and where more lives.

## Storage

### corDB persistence - cheaper writes

corDB persists with `--dbDir` (a log and snapshots - [corDB's design](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md));
what it costs is in [Performance](performance.md), "corDB on disk": nothing on reads, 6-24 % on
writes that change the store, more while the store grows fast. A PATCH or merge already logs only the
attributes it touched (`ATTRS_PUT`); what is left is a cheaper encode of a record - the per-request cost
is the encode.

### corDB history: retention and a selector

`--troe corDB` keeps the temporal history in the corDB store itself - captured where corDB writes,
on disk with the store, the whole temporal API on it, no second plugin and no PostgreSQL. In-process
history costs nothing measured on eight shared cores; the same history in PostgreSQL costs corDB 91 % of
its write rate. Two things it does not have yet: **retention** - history only grows; kept for a time or
a size, whole old chunks dropped - and a **selector**: what history records, configurable and
subscription-shaped (entities, attributes, include or exclude), where today every write to every
attribute is recorded. Not built either, and not needed for those two: the persistence log as the
history itself (history is segments of its own today).

### The Entity as it was at time T

A current-state Entity at an instant in the past - not the temporal representation (every value with
its timestamps), the Entity as a retrieve would have answered at T. Discussed at ETSI, not in the
specification yet; implemented when it is. With corDB's log it is nearly free by system time (the
newest snapshot at or before T plus the log up to T); by `observedAt` it needs the temporal index per
attribute - and a late sample can change the answer later. [The roadmap, § 15](roadmap.md#15-persistence-one-log-and-history-as-a-retention-policy-on-it).

### corsh - the corDB shell

A maintenance tool (a general broker shell is for later), part of corDB's own repository once corDB
leaves this one: `stats`, `backup` (consistent while the broker runs - a snapshot,
then hard links), `compact`, `purge` by type or `q`, `drop` a tenant, `index add/drop/list`, and on a
stopped broker's files `verify`, `dump`, `export`/`import`. Live data goes through the broker (cor://
to the `admin` plugin); files only when no broker runs. Design: [corDB's design](https://github.com/SEAMWARE-cor/corDB/blob/main/doc/persistence.md) § 10.

### corDB indexes

corDB indexes the entity id (a hash) and keeps entities in creation order - the default query order,
as with `mongoc`. A query by type, a `q` and a geo-query walk the tenant. A **type** index in creation
order (with persistence), **attribute-value** indexes for `q`, an **R-tree** for `georel` - each a
declaration kept with the tenant's data, rebuilt at load, measured before it stays.

### corDB standalone - not planned

corDB as a process of its own, beside the brokers, a database they share as they share MongoDB: not planned
(2026-12-24). Every request would pay what linked corDB never pays - the broker renders the request, sends it,
the server receives and parses it, and only then stores it; the answer goes the same way back. That is most of
corDB's lead over MongoDB. corDB stays a library linked into the broker, and HA with corDB is
[two brokers per shard](#extreme-availability-two-cordb-brokers-per-shard), each with its own corDB, the pair
replicated by shipping corDB's log. Backups do not need a server either: [corsh](#corsh---the-cordb-shell)
`backup`.

### A smaller CorNode

A prefix layout for the tree node: smaller nodes, less corDB memory, fewer cache misses walking a
tree. To be measured with `perf stat` cache-misses on the GET scenarios.

## Protocols and transports

### cor:// - what the format does not do yet

Packed numeric arrays and timestamps as integers (`cor-protocol-details.md` § 4.9, § 4.10); the wire
size of broker-to-broker traffic, with its expanded names, measured; Unix-domain sockets for brokers
on one host.

### Transports as plugins

HTTP and cor:// as protocol plugins, loaded like the database, TRoE and bridge plugins - and with that
an NGSIv2 API plugin, and NGSI-LD itself perhaps a plugin. No hurry.

### Coroutines - open questions

The cap (1024 per loop) and the stack size (256 KiB) as options; libmicrohttpd's own
`MHD_suspend/resume_connection` for coroutines, or the built-in server as the default; a yielding
mongoc stream (`mongoc_client_set_stream_initiator`) so `mongoc` requests can be coroutines too.
[Coroutines](coroutines.md) § 6.

## Bridges and devices

### More bridges

Kafka, on the Bridge/Channel seam that carries DDS, MQTT, Modbus, OPC UA and CKAN: one standard
binding across the brokers that support it. The protocol names the endpoint and the endpoint decides
the transport; HTTP stays inline rather than a plugin, because it is also the NGSI-LD API.

OPC UA is a bridge of its own ([corOpcuaBridge](https://github.com/SEAMWARE-cor/corOpcuaBridge)); the
notifications to consumers that cannot be HTTP servers - behind NAT, a firewall, a browser - go over
the WebSocket transport ([WebSocket](websocket.md)) and Server-Sent Events ([Server-Sent Events](sse.md)),
not a bridge.

### Bridges and Channels over the API

Channels, DataChannels and AssetChannels are created, changed and deleted over the API, and stored
([bridge-channels.md](bridge-channels.md#creating-changing-and-deleting-channels)). Bridges come from the
configuration file and are read over `GET`; the same for them,
stored, and the configuration file's Channels stored in the database too - the design is in
`bridge-channels-details.md` (not published while the concept is in front of ETSI).

### Aligning Bridges and Channels with ETSI

Expected in 2027, on whatever TC DATA standardises after the Athens face-to-face of October 2026.
Adaptation work rather than new capability: the objects, the endpoint-scheme convention and the codec
seam are likely to move, the transports carried over them are not. coraine's Bridge and Channel are
not standard NGSI-LD.

### Service Execution

Actuation as a first-class citizen of the API, beyond the suggested workflows of TS 104 175 Annex G.
DDS services and actions reach the broker today through Channels and a provisional convention (a
write to an attribute, goals as its instances); the broker still needs a way to say "do this" that is
not a write to an attribute.

### The IoT Agents as cor-agent plugins

Parity with the FIWARE IoT Agents - UltraLight, JSON, LWM2M, LoRaWAN, Sigfox, OPC UA, ISOXML - as
plugins on the bridge contract instead of separate processes. The same source compiles to a reduced
**cor-agent** configuration, so agent-then-broker becomes a deployment choice: a small edge build
beside a central broker, or one binary doing both (on a Raspberry Pi, for one). More of them as
deployments ask, not to complete a matrix. [Speaking to devices directly](device-protocols.md),
[FIWARE IoT Agents](iot-agents.md).

### A CKAN bridge and a CSV bridge

CKAN is the data portal behind many city and government open-data sites. FIWARE reads nothing from
it: its CKAN components (the Cygnus and Draco CKAN sinks, `ckanext-harvest-ngsild`) all go the other
way and store a broker's data in CKAN. Reading from CKAN is new.

Both are **bridges** on the Bridge/Channel seam, like DDS, MQTT and Modbus - the bridge knows nothing
about entities; it speaks `(endpoint, json, time)`:

- **CKAN** - the endpoint is a dataset's resource; each row read through CKAN's API
  (`datastore_search`, rows as JSON) is one message, timed by a column of the row or by when it was
  read.
- **CSV** - the same for a CSV file: a local one, one at a URL, or a CKAN dataset whose data is an
  uploaded CSV file rather than a DataStore table.

CKAN pushes nothing - no event stream, no change feed for rows - so how a Channel follows its
resource is a **mode**, set per Channel:

- **once** - read the resource at start-up, then stop. Most open data, and the [c³](https://github.com/SEAMWARE/c3) demo.
- **poll** - watch the dataset's activity stream (`package_activity_list`, "resource updated"); on a
  change, read only the new rows (`_id` above the last one seen - DataStore rows get increasing
  integer ids) when the table only grows, or the whole resource again when it was replaced. A row
  changed in place keeps its `_id`; it is seen only through a timestamp column. The broker's upsert
  writes only what changed.
- **push** - where the portal has a webhooks extension installed (`ckanext-webhooks`): a dataset
  change is pushed, then read as in poll.

Most open data is not an append stream: a dataset is replaced whole, often nightly - a fresh CSV or a
rewritten table. Poll treats that as a re-read, not a tail.

The **Channel** does the NGSI-LD side, as for every bridge: which column is the entity id, a column
holding a place becomes the `location` GeoProperty, a column naming another row becomes a
Relationship - made in c³'s mapping tool, as for DDS and OPC UA. The other direction comes with the seam:
a Channel the other way stores a broker's entities in CKAN - what the Cygnus and Draco sinks do today,
without a separate process.

As a demo in c³: a dropdown of datasets from a portal, a preview of the first rows, the mapping, then
the ingest - and the entities are on the map and in the graph in Connect. Real data to play with.

### A smaller DDS stack for the DDS bridge

The DDS bridge runs on a full DDS stack, the largest part of a coraine installation (about five times
the broker) - so the arm64 image and the Debian packages ship without the bridge, and a device agent on
a small board could not carry it. What the bridge needs is a subset: discovery (SPDP/SEDP), reliable
and best-effort readers and writers, fragmentation and CDR serialisation - no content filters, no DDS
Security. Two ways, the cheaper first: a DDS implementation written in C, built behind the same plugin;
or that subset of the wire protocol (RTPS) on its own. Interoperability with DDS and ROS 2 nodes is a
property of the wire protocol and stays as it is; the work is in testing it against each of them.

### Modbus - beyond v1

Contiguous registers read together, RTU, read on demand through a registration, a way back for a
write's outcome. [The Modbus bridge](modbus-bridge.md).

### A registration that names a bridge

A value the broker does not hold, fetched from a device when read (a battery level that polling would
drain): a registration whose endpoint is a bridge scheme, served by the bridge.

## The API and the specification

### Advertising the user @context and the core version

The `;v1.9` parameter on the core context's Link header, and § 13.4's `?core=`.

### Problem Details and error reporting - proposals to ETSI

Machine-readable errors and per-item outcomes that NGSI-LD does not define yet - taken to the ETSI
TC DATA face-to-face in Athens; not implemented. The drafts are not public.

### Array reduction in corJsonld

One JSON-LD normalisation applied once at the input boundary rather than at each call site.

### One MIME-type handling

The media types parsed, negotiated and rendered in one place instead of several.

## Operations and availability

### Migrating from Orion-LD

A deployment of Orion-LD moves to coraine with its data: entities, subscriptions, registrations.
First a converter - an executable that reads an Orion-LD database and writes coraine's (MongoDB for
`mongoc`, corDB's files). Then, the general way: ETSI TC DATA has agreed that a
broker should be able to save its data in a **neutral format** (possibly a set of CSV files; nothing
about it is decided yet). With that format, any broker's export is coraine's import, and the
converter becomes "export, import". To be taken further at the Athens face-to-face, October 2026.

### Scaling out: sharding by tenant and by entity type

A standalone corDB, reached over the network by every broker, costs most of what makes corDB fast.
Scaling out instead keeps corDB linked into each broker and splits the data between brokers:

**By tenant works today, with any proxy: [Scaling out corDB](scaling-out.md).** So does a broker per entity type, behind an
ordinary coraine. What follows is the whole design.

- **By tenant.** Every request names its tenant (`NGSILD-Tenant`) and tenants share nothing - no
  query, subscription or join crosses them. APISIX routes on the header to the broker that owns the
  tenant; corDB already keeps a store per tenant. No router of our own.
- **By entity type.** The type is often not in the request (by id alone, queries without `type`,
  batches mixing types, subscriptions over several types), so routing needs NGSI-LD itself:
  **routing coraines** - a reduced build without a store, behind APISIX, as many as the load needs -
  with a redirect registration per type pointing at the shard that owns it. Forwarding, merging,
  paging across sources (EntityMaps), splitting batches and distributed subscriptions are the
  distributed operations coraine already has; router to shard over cor://. What is new: an
  id -> shard directory for requests by id alone (or the type enforced in the entity id), and
  moving a type between shards.
- **One type too big for one broker** - split it by id range or hash, several registrations for the
  same type with an `idPattern` each.

Sharding is scale; availability is separate - a shard on linked corDB is one process, and HA needs
a second broker holding the same data ([below](#extreme-availability-two-cordb-brokers-per-shard)). The routing
build's feature set is decided together with the rest of conditional compilation. First
measurement: the router-to-shard hop over cor://.

### Extreme availability: two corDB brokers per shard

For loads no deployment has today - 100 million requests a second, the whole picture in
[100 million requests a second, and HA](extreme-scale.md) - sharded by type over brokers with corDB linked in:
corDB's speed, and HA from a second broker per shard. HA means a shared
database, so the two brokers of a shard must hold the same data. Two ways to get there.

**Log shipping.** The broker that writes streams corDB's append log - the persistence log it already
writes - to the other one over cor://, which applies it. The write is answered once the other has
acknowledged it: no data lost on a failover, at a LAN round trip per write. The log is streamed in
batches, many writes to an acknowledgement, so the round trip costs latency, not throughput.

**Shared files.** Both brokers' corDB on the same files: the shared log on the disk is the shared
database.

- corDB's state is in RAM; the files are its log and snapshots. Each broker reads what the other
  appends and applies it - the way HA applies a change: a re-read, never a notification. On a local
  disk inotify says when the log grew: no polling.
- A write takes a lock (fcntl) over the whole of it - apply the log up to its end, decide, append,
  release - or a PATCH decided on RAM the other broker has just made stale loses an update. Writes
  from the two brokers are serialised; reads stay local, at corDB speed.
- Snapshots and log truncation: by one broker, under the lock; the other reloads.
- One host, one local disk: locks of microseconds, inotify - but a host failure takes both brokers.
  HA across hosts needs shared storage, and there it is hard: fcntl locks over NFS are unreliable and
  inotify does not see a remote append; a broker hung with the lock held needs fencing, or both
  write (split brain). A clustered file system (GFS2, OCFS2) and its lock manager solve it, at
  milliseconds a lock and the operation of such a file system.

Both ways are one design: each broker keeps corDB linked, reads from its own RAM, and applies the other's
log. They differ only in how the log travels - over the network, or through a shared disk. Shared files
are the one-host case of it; log shipping is the one for HA across hosts.

**The pair, in detail (log shipping).**

- **One writer.** Of the two brokers, one takes the writes; the other forwards the writes it receives to
  it over cor:// (or the load balancer sends writes there itself). With one writer the order of the log
  is the order of the writes and no two writes conflict - no lock between the brokers, no merging of two
  logs. Both serve reads.
- **The partner applies the log.** The log records are what corDB already writes for its persistence,
  each with its sequence number: entities (whole, attributes touched, deleted), subscriptions,
  registrations, and documents - hosted @contexts among them - and batches replayed all or nothing. The
  partner applies them to its RAM, and appends them to its own log, its persistence as on any corDB
  broker.
- **The caches follow the log.** A subscription, registration or @context record, applied, updates the
  partner's cache of it: in a pair the log is the cache channel, and the HA peer mesh has nothing to do.
- **Acknowledged when applied.** The writer answers the client once the partner has applied the write:
  no write acknowledged and lost on a failover, and a read on the partner right after the answer sees the
  write. Acknowledgements are per batch of records, as fsync is (group commit): a LAN round trip of
  latency on writes, not a round trip a write.
- **Notifications** are sent by the writer, as by the broker that took a write under `-ha mongo`; a
  partner applying the log notifies nothing. A subscription's notification state (`lastNotification`,
  `timesSent`, failures) is written by the writer and shipped as any other record.
- **Failover.** The partner takes the writes when the writer is gone. Fencing: a writer cut off from its
  partner must stop answering writes before the partner starts, or both write (split brain) - a lease
  the partner renews, or a third party (the load balancer's health check) deciding which one writes.
  A write in flight when the writer died was never answered: the partner has applied it or not, and
  the client's retry finds out which (a repeated create answers 409).
- **Coming back.** A returning broker asks for the log from the last sequence number it applied; if the
  writer's log no longer reaches back that far (compacted), it loads a snapshot first, then the log from
  the snapshot's sequence number - the recovery corDB already does at start, from the partner instead of
  the disk. It answers requests once it has caught up.

To be measured first, against one corDB broker and against MongoDB: the throughput kept and the latency a
write gains. If the round trip eats corDB's lead over MongoDB, the rest is not worth building.

Routing is the [sharding](#scaling-out-sharding-by-tenant-and-by-entity-type) item's: the load balancer
alone cannot tell a type from a request by id, routing coraines can.

## Build, distribution and footprint

<a id="c-the-coraine-control-center"></a>

### c³ - the coraine Control Center

One application for everything around a broker, its parts named by what is done in them:

- **Compile** - build a broker for a deployment: which features are compiled in, the profile
  training (PGO) and `make tune` on a workload, the target hardware; the result as a binary, a
  container image or a Debian package. It drives `coraine-build` from the `coraine-dev` package, so
  it needs no toolchain of its own.
- **Operate** - brokers started and stopped, natively or in a container, their logs, configuration
  and metrics; and the mapping tools, beside the broker they map for (and from Compile's Bridges):
  DDS topics, services and actions to NGSI-LD entities and attributes (the mapping file the DDS
  bridge reads), and the same for OPC UA variables, monitored items and methods.
- **Explore** - a live connection to a running broker: its entities as boxes and their
  Relationships as arrows between them - zoom, move the view, drag entities into place - the
  entities with a GeoProperty on a map, and their values as they change.

**A web application**, not a native one: the build often runs on a server without a screen, reached
from a laptop, a Mac or a tablet; the best graph libraries are web libraries; and the broker already
speaks HTTP and WebSocket. A small backend in C on the build machine serves the pages and runs what
Compile and Operate need (`coraine-build`, the mapping files). Explore can also come with the
broker itself, as an API plugin serving the page: connecting to a broker is then opening its URL.

**Starting it** - one command, `c3`: it starts the backend on a local port and opens the
application. With Chrome or Chromium installed it opens as an application window of its own
(`--app=<url>`, no tabs or address bar), full-screen (`--start-fullscreen`); otherwise a tab in the
default browser (`xdg-open`, `open` on macOS). A page cannot make itself full-screen without a click
(the browser's rule), so full-screen is the launcher's job. On a machine without a screen, `c3`
prints the URL to open from a laptop (through `ssh -L` when the port is not reachable). The first
thing shown is a **splash screen** while the backend gets ready - each step as it really completes
(the `coraine-dev` version, `coraine-build --list-features`, the brokers and bridges found), not a
timer - then Compile.

**Connect over the WebSocket transport** ([WebSocket](websocket.md)): the initial state by queries,
then a subscription on the same socket and the notifications it pushes - no polling. A browser cannot
set HTTP headers on a WebSocket, which the transport already allows for: every message carries its
headers (`NGSILD-Tenant`, `Link`) in its own `metadata`. Two things to settle with the broker's
authorisation, not after it: how a browser presents a token on the socket (in a message's metadata,
or a cookie), and an `Origin` check for a page not served by the broker itself (as `--corsOrigin`
does for HTTP).

### Finish conditional compilation

Per-feature `#ifdef`s so a deployment compiles only the NGSI-LD it uses. `REGISTRATIONS` and
`SUBSCRIPTIONS` compile out and the HTTP server is a build choice, but most declared feature flags do
not reach the code they name - [Building from source, in detail](building-details.md) says which.

### Release libraries, all of them

`make release` builds [corRest](https://github.com/SEAMWARE-cor/corRest), [corJsonld](https://github.com/SEAMWARE-cor/corJsonld) and corNgsild as release; the libraries under them come in
as the last build, usually debug. Each needs an archive per flavour first (`doc/performance.md`).

### Embedded deployment

The broker adds 4.8 MiB to a machine (1.35 MiB with every switch off), holds 17 MiB resident and answers 12 ms after `exec`; constrained
hardware is a build-configuration question, not a redesign - conditional compilation is what makes
that true.

### A more diverse nightly

Nightly builds with the sanitizers (ASan, UBSan), clang and musl - each finds bugs the others hide.
`unsigned char` (ARM's `char`) passes the whole suite already, and the arm64 images are built and
tested on ARM runners every night.

## Quality

### Continuous ETSI conformance

The official test suite kept at 100 % as the specification evolves, test-side corrections fed
upstream.

### Broader performance regression coverage

More scenarios measured nightly and recorded, so a regression is noticed by CI, not by a user.

### `--connectionPoolSize` on one core

Why `corHttp` is slower than libmicrohttpd on one core, and whether the pool size is the cause -
[Performance](performance.md), "An open question".

## Live public transport: GTFS-realtime

A demo with a real graph and real movement, on standard data any city publishes.

-   **Static GTFS** - a zip of CSV files: `routes.txt`, `stops.txt`, `trips.txt`, `stop_times.txt`,
    `shapes.txt`, `calendar.txt`, linked by id columns. Routes, stops and trips become entities with
    their relationships; a route's path is the rows of `shapes.txt` collected in order into one
    `LineString`. Loaded once, when the broker starts.
-   **GTFS-realtime** - Protocol Buffers over HTTP, polled every few seconds; three feeds:
    -   *VehiclePosition* - the vehicle (id, label), its trip (trip, route, direction, start time), its
        position (latitude, longitude, bearing, speed), its progress (the stop, `INCOMING_AT` /
        `STOPPED_AT` / `IN_TRANSIT_TO`), its timestamp, often its occupancy;
    -   *TripUpdate* - predicted arrivals and departures, delays;
    -   *Alert* - cause, effect, the routes and stops affected, the text for passengers.
-   **The bridge** - each VehiclePosition updates one `Bus` entity: `location`, `bearing`, `speed`,
    `status`, Relationships to its `Trip`, `Route` and next `Stop`; the measurement time is `observedAt`.
    Needs a protobuf decoder (protobuf-c). The MBTA's own JSON API (V3) serves the same data as JSON,
    with filters and a stream of changes - the simpler start for Boston; GTFS-realtime is what every
    city has.
-   **c³** - subscribes to `Bus` (`watchedAttributes=location`) over its WebSocket; each notification
    moves a marker, turned to the bearing and animated between positions, over the route's `LineString`.
    The history holds every position: a trip can be replayed.
-   **Invented data** - what no feed has (drivers, shifts, depots) generated, with `Bus → drivenBy →
    Driver`.
-   **Models** - Smart Data Models' GTFS-based models (UrbanMobility) for the entity types.

