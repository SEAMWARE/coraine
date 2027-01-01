# Changelog

Notable changes per release. The entry for a version is what its
[GitHub release](https://github.com/SEAMWARE/coraine/releases) page shows, so it is
written for someone deciding whether to upgrade — not a copy of the git log.

Versions follow [semantic versioning](https://semver.org/). Below 1.0.0 a minor
bump may still change behaviour; the entry says so where it does.

Until a release is cut, its newer entries are files in [`changelog.d/`](changelog.d/README.md),
one per pull request; `tools/changelog.sh` prints the coming release's section with them.

---

## 0.12.2 — 2027-01-01

A release of fixes, for everyone who runs 0.12.1 or earlier. Requests, and answers of Context Sources, that are not what they
should be are refused or left out - some of them ended the broker - and large ones cost what they should: batches, long value
lists in `q`, EntityMaps. A write with the database gone is a 500, never a success.

**Upgrading:** the data of 0.12 is used as it is. A temporal write with an Attribute instance that is not valid is refused (400); it
was stored before. An Entity whose Attribute was stored under a name like `ngsi-ldspeed` (an `@context` array with the core first) keeps that name.

### Faster

- Batch update, merge, upsert and delete on MongoDB: the time followed the cube of the batch's length. 2,000 entities: 2.9 s before, 0.14 s now (the new time with a debug build).
- Batch create with thousands of entities, an attribute with thousands of instances, and an entity with thousands of attributes and `--troe corDB`: each id is looked up in a hash table, not compared with all of them.

### Changed behaviour

- `DELETE /entities` with a `drop` or a `keep` that is not a name is refused (400) and purges nothing. A `keep` that was no name kept nothing: every attribute was deleted.
- `q`: a path of more than 100 names is refused (400): no Entity is deeper than that.
- Temporal writes (`POST /temporal/entities`, `POST` and `PATCH` of its `attrs`): an Attribute instance that is not valid is refused
  (400). It was stored as it came.
- Stop (SIGTERM): the notifications still queued get 5 seconds together, then they have failed.

### Fixed

- Batch update, merge, upsert and delete of many thousand entities, with registrations that match them: the lists of a batch are in the request's memory. On the stack, 15,000 entities and three registrations ended the broker.
- `q` with a long value list on MongoDB: the memory a list needs follows its length. It followed the square of it: 8,000 values took 5 GB.
- Service Execution: a request for a service whose name is not a name (`/services/1`) is answered: 404. With a service registered, it ended the broker.
- Distributed subscriptions: the broker no longer hangs when a request needs the registrations or the subscriptions while a subscription is being forwarded to a Context Source.
- `GET /services` with a `serviceName` that is not a name: the 400 has a body that says why.
- `make -j di` and `make -j i` install the build they made, not the one before it.
- Distributed operations: a Context Source's answer that is no Entity (`"x"`, `7`), or has a member that is not what it is called (`"createdAt": {}`, `"datasetId": 1`), is as if that part had not come. It ended the broker.
- A user `@context` that gives an Attribute's name the IRI of a core term (`"b": "Property"`): the Attribute is seen as what its IRI says, at once.
- `limit=2147483647` with an EntityMap (`?entityMap=true`, or the page of a map): the whole set. It ended the broker. Without a map corDB answered `[]`.
- `--troe timescale`: an Entity whose type names together pass 1,000 bytes: the history has them all. It ended the broker.
- `--troe timescale`: a `q` of many terms ANDed (`a;b;c...`): 256 terms take 0.04 seconds - were 26, and PostgreSQL ran out of memory at 512. A long `attrs` is no longer cut in the middle of the SQL (500).
- `--troe timescale`, `--troe mongoc`: the types a `POST /temporal/entities` brings for an entity whose history is there already are added to it (TS 104-175 § 11.2.2.4) - they were with `--troe corDB` only.
- Stop (SIGTERM) with notifications queued for a receiver that never answers: what is queued gets 5 seconds, then it has failed, and the broker ends in order. It took 10 seconds (the notification's timeout) for each of them.
- A notification relayed from a Context Source, and a Service Execution's: the `Link` header of an `@context` whose URL is long is whole. It was cut after 511 and 599 bytes; an executor's URL and a `reportTo` after 2,047.
- Split entities: a notification with an Attribute whose `datasetId` is not a string (`1`): what is wrong is left out, the rest is notified. It ended the broker.
- `--corPort`, Stop (SIGTERM): the requests over `cor://` are finished first, and no more are taken. One still running used what the broker was freeing.
- libmicrohttpd server: a page of a query whose URL is long (3.8 kB and up, by default) is answered: 414, and why - its `Link` header repeats the URL and does not fit in the connection's memory (`--httpConnectionMemory`). The connection was closed without an answer.
- `@context` arrays with the core `@context` before the user's (`[ core, { "speed": "ngsi-ld:speed" } ]`): a definition that refers to a term or a prefix of the core gives the IRI it gives with the core last. The Attribute was stored as `ngsi-ldspeed`. An Entity stored with
  such a name keeps it: what is written from now on gets the right one.
- A Snapshot read by another request (`NGSILD-Snapshot`) while it is being created is not there yet: 404. A temporal GET ended the broker, with `--troe corDB`.
- `--distributed`: the creation, update or deletion of a registration no longer makes the tenant's other distributed requests wait until its Context Source has answered the subscriptions forwarded to it.
- The database not reachable: the creation, update or deletion of a Snapshot, of a registration subscription, of a hosted `@context`, and a purge of entities were answered as done; an update of an entity's attributes, of a subscription or of a registration, and batch update and delete, with 404. All are 500 now (in a batch, per entity), and nothing of them is done in memory only.
- The Attribute instances of a temporal write (`POST /temporal/entities`, `POST` and `PATCH` of its `attrs`) are checked as those of an entity: 400 if not valid. They were stored as they came, and a `datasetId` that is no string ended the broker, with `--troe corDB`.
- A number for a text parameter (`idPattern`) in the body of `POST /entityMaps`: the text was read after its memory had been used for something else.

---

## 0.12.1 — 2026-12-31

A release of fixes. The broker no longer runs out of open files, and stops accepting clients, when many notifications
are on their way at once: it raises its limit and keeps half of it out of their reach. Service Execution through a bridge ends
cleanly past its timeout, and no longer holds up other requests. Geo-queries follow OGC 06-103r4 - on MongoDB to the letter
with the new `--dbGeoExact` - and look at every instance of a GeoProperty.

**Upgrading:** `georel=near` with a `maxDistance` matches a line or a polygon only when all of it is within the
distance; one that only reaches into it matched before (on `mongoc`, from a Point: with `--dbGeoExact` only). `aggregatedValues`
of an attribute with several `datasetId`s is an array, one aggregation for each. A `201 Created` that makes an EntityMap
has a `Location` header.

### New

- `--dbGeoExact` (mongoc, default off): geo-queries as § 7.2.4 and OGC 06-103r4 define them, the answers `corDB` gives.
  Without it MongoDB's answer is the broker's: on the globe, not in the plane, so an entity on a polygon's boundary may be on
  either side of it, and a `near;maxDistance` from a Point matches a line or a polygon that only reaches into the distance.
  What it costs: doc/performance.md.

### Changed behaviour

- `georel=near` with a `maxDistance` matches the entities whose geometry is **within** the buffer around the reference
  geometry, all of it, as § 7.2.4 has it (and OGC 06-103r4, which it refers to). A LineString or a Polygon that only
  reaches into the buffer matched before. Nothing changes for Points. In queries, temporal queries and subscriptions; on
  `mongoc`, a query from a Point only with `--dbGeoExact`.
- A response that answers `201 Created` by (re)creating an EntityMap now also returns a `Location` header
  with the URI of the new map, beside the `NGSILD-EntityMap` header it already sends - naming the created
  resource as every other creation does. One rule in the render path covers every route that makes a map:
  a creating `GET`, `POST` or `HEAD` on `/entityMaps` or `/temporal/entityMaps`; Query Entities, Retrieve
  Entity, Retrieve Attribute and its value with `entityMap=true`; the temporal query forms; and a map
  (re)created because the one the client named had expired.

### Fixed

- **Kafka notifications: servers that cannot be used are given up after a second with every version of librdkafka** - it took
  10 seconds with 2.3.0 (Ubuntu 24.04's) and with 2.16.0, and with a server listed twice. With 2.16.0, a host name
  that does not resolve also cost more than a CPU core as long as the notification was tried. The log says why when a
  server closes the connection at once.
- `georel=near` from a reference geometry other than a Point (a LineString, a Polygon, a MultiPoint, ...) was answered with
  a 500 on `mongoc`, and with `geoproperty=*` its first coordinate was taken for a Point.
- `near` with only a `minDistance` in a temporal query on `timescale` asked for a maximum distance of -1.
- The discovery of registrations with `near` did not look at `minDistance`.
- The distance between two geometries of which one is not a Point was taken between the points nearest each other in degrees:
  too long by up to a quarter at 60 degrees north, for a line that runs neither north-south nor east-west.
- `near` with `geoproperty=*` on `mongoc`: a line or a polygon partly in the buffer no longer matches `minDistance`; an
  EntityMap has its entities nearest first; and a page that `--maxResponseSize` ends is the nearest entities, not the
  first ones created.
- `overlaps`, `contains`, `equals`, and `within` a geometry that is not a polygon, on `mongoc`: an entity that touches the
  reference only where MongoDB's great circles miss it was left out.
- A geo-query matches an entity when any instance of the GeoProperty does (TS 104 175 § 10.4.3.4), in queries on every store
  and in subscriptions. Only the default instance was looked at, so an entity whose instance with a `datasetId` was the one
  near was left out. On `mongoc`, a `near` on a GeoProperty with more than one instance somewhere in the database is no longer
  MongoDB's `$geoNear`: every match is read, and ordered by the broker.
- A synchronous service executed by a bridge no longer holds up other requests while the broker waits for its
  outcome. With a store that never waits (`corDB`, `ramDB`), the requests of every connection on the same I/O
  thread waited with it, up to the service's `executionTimeout`.
  ([Service execution](doc/service-execution.md), [coroutines](doc/coroutines.md))
- `aggregatedValues` of an attribute with several `datasetId`s: one aggregation per `datasetId`, an array of them (TS 104-175 § 5.3.2.7) - they were aggregated together. With TimescaleDB and MongoDB as history store, a temporal query's `distinctCount` stopped at 64, and `stddev` lost its digits for large values close to each other
- `GET /metrics` while a counter gained a digit and outgrew the render buffer: the last metrics were cut or garbled - it is rendered again into a buffer grown to fit
- MongoDB: a `scopeQ` pattern of more than ~500 characters was truncated (a fixed 512-byte buffer) and matched only to there; the scope regex is now sized to the pattern and matched whole, however long
- Service Execution through a bridge: past its `executionTimeout` the bridge is asked to cancel the execution, a report that still comes is refused as for any ended execution, and the broker keeps nothing of it; an outcome reported before the bridge's `serviceExecute` has returned ends the execution cleanly (it was freed by a thread that still used it)
- The broker raises its limit on open files to the hard limit (`ulimit -Hn`), and has at most half of it in notifications on their way: with the 1024 that a container without a `--ulimit` has, about 900 notifications at once failed the rest, and the broker accepted no client any more
- Idle connections to receivers are closed in time also when no notification follows
- A `q` value-path inequality (`q=a[b.c]!=X`, and `!~=`) no longer matches an Entity whose Attribute
  `a` has an array value in which no element carries the `b.c` value-path. The path is absent, so the
  Entity is not a match (§ 7.2.3.2 / § 7.2.3.3) - as the in-broker matcher and the corDB backend already
  answered; only the mongoc backend counted the empty array the path resolved to as "present".

---

## 0.12.0 — 2026-12-28

Notifications to Kafka topics, NGSI-LD and NGSIv2, and the migration of an Orion database's Kafka subscriptions.
For MongoDB: requests that wait for it run as coroutines (`--dbCoroutines`), entities read by id come from the
broker's RAM (`--entityCache`), and brokers on one database push their changes to each other
(`--high-availability peers`). The container image serves NGSIv2 with `--apiPlugins admin,ngsiv2`. corDB no longer
stands still, up to 1.5 s, while it writes the snapshot of a large store. Batch operations are forwarded to a Context Source that
offers only the single-entity ones.

**Upgrading:** the image runs the broker as the user `coraine` (UID 1026), not root - a volume an earlier image wrote
needs one `chown -R 1026:1026` ([docker/README.md](docker/README.md)). `--cooldownMillis` defaults to 0: after a
failed notification the next change is notified again, not only after 30 seconds. An expired Entity or Attribute
that the broker removes is reported as a deletion. An API plugin built for an earlier broker is refused: build it
again. `--high-availability <ip:port>` is refused.

### New

- `CORAINE_<OPTION>_FILE`: an option's value read from a file, the newlines at its end taken off - a Docker or
  Kubernetes secret, a systemd credential (`CORAINE_DBPWD_FILE=/run/secrets/dbPwd`), so that a password is in no
  environment variable and on no command line. Every option, the plugins' too. Both `CORAINE_<OPTION>` and its
  `_FILE` set, a file that cannot be read or larger than 64 KiB: the start stops, the variable named.
- `.github/fiware/image-clone.sh` and `.github/fiware/config.json` (FIWARE's contribution requirements): the FIWARE
  infrastructure copies each release's image, both architectures, to `fiware/coraine` on Docker Hub and
  `quay.io/fiware/coraine`.
- A context source registration's read-only members of TS 104-175 clause 5.2.6.5.3 - `status`, `timesSent`,
  `timesFailed`, `lastSuccess`, `lastFailure` - are in its GET (one, or a query), each once it has a value; a PATCH
  keeps them
- A context source registration's counters (TS 104-175 clause 5.2.6.5.3: `timesSent`, `timesFailed`,
  `lastSuccess`, `lastFailure`, and `status` from them) survive a restart, as a subscription's do: written with the
  registration every `--subStatsFlushInterval` seconds, on `POST /admin/subStats/flush` and at a graceful stop
  (MongoDB: `$inc`, so brokers sharing the database add theirs up; corDB too), and loaded with it at the start
- The container image (quay.io/seamware/coraine) carries the NGSIv2 API plugin, `ngsiv2.so`: `--apiPlugins admin,ngsiv2`
  serves the NGSIv2 API (`/v2/...`) beside NGSI-LD on the same port. It is built in the image against the broker it
  ships with, and the image is not published unless `/v2/entities` answers. The image's default `--apiPlugins` is still
  `admin`.
- `--high-availability peers`: the broker instances of a deployment push their subscription, registration and
  `@context` changes to each other over cor://, and the one that writes answers its client once the others have
  the change - a write is there on every instance for the next request. Any MongoDB, a replica set or not;
  each instance needs a `--corPort` and its own `--csourceAlias`. An instance that does not acknowledge
  within `--haAckTimeout` (100 ms by default) gets what it missed when it answers again, and an instance
  started again makes the others resynchronise. `mongo,peers` runs both channels. `--haHost` gives the
  address the others reach an instance at, where `--httpEndpoint` names a load balancer or a Kubernetes Service.
  [High Availability](doc/high-availability.md#the-peers-channel).
- The history of an entity's `expiresAt` in its temporal representation: the member `expiresAtHistory`, an
  instance per value `expiresAt` had (its value the DateTime, `observedAt` the time of the write) and a
  `urn:ngsi-ld:null` instance with `deletedAt` for its removal - on every TRoE store (timescale, corDB, mongoc),
  with or without `options=sysAttrs`, not in `format=aggregatedValues`. A timepoint entity has the `expiresAt`
  it had at `timeAt`.
  ([expiresAtHistory](doc/expiresat-history.md))
- `--dbCoroutines` (mongoc): a request that waits for MongoDB runs as a coroutine of the built-in HTTP server's loop
  instead of on a worker thread - the plugin's own MongoDB stream waits through the loop. With `--httpServer builtin`,
  TRoE `none` or `corDB`, MongoDB over plain TCP; otherwise the broker says which is missing and keeps the workers.
  ([Command-line options](doc/options.md#--dbcoroutines), [Coroutines](doc/coroutines.md))
- **[`--entityCache <MiB>`](doc/options.md#--entitycache)**: entities read by id kept in the broker's RAM, in front of MongoDB - for
  one broker on the database, off by default. A write drops its entities: no answer is older than a write already answered. Hits,
  misses and size in `/metrics`. [x2.3 - 2.6 on reads by id](doc/performance.md#the-entity-cache---entitycache) with
  `--dbCoroutines` when the entities fit.
- **[Notifications to Kafka topics](doc/kafka-bridge.md)** (`--bridges kafka`): a Subscription's endpoint is
  `kafka://host:port/topic`; key, user, password, SASL mechanism and security protocol are in `notifierInfo`. The message is the
  Notification, with Kafka headers, sent when every in-sync replica has it.
- **NGSIv2's `kafka` and `kafkaCustom`** on `/v2/subscriptions`, as Orion has them, and the
  [migration](doc/migration.md) of an Orion database's Kafka subscriptions.

### Faster

- corDB: with the response byte budget on (`--maxResponseSize`, on by default) an entity query no longer walks each
  entity of its page a second time to count it: the entity's copy is counted while it is made (corDB#76,
  corAlloc#12). The budget cost corDB's queries 8-16 %; now within the run-to-run spread. The budget counts the bytes
  the copy takes in the request's memory, no longer the length of the JSON rendering.
- The notification sender on the HTTP loop: on a broker that may run on one CPU only, with the built-in server
  on one loop and no cor:// listener, the default `--notifyThreads` (`-1`) no longer starts a sender thread - the
  sender runs as a coroutine of the HTTP loop, a notification of a write that loop served sent with no hand-over
  from one thread to another: on one core the writes that notify are 18-30 % faster, their p99 19-45 % lower
  ([performance](doc/performance.md#the-notification-sender-on-the-http-loop-one-core)). The order per subscription, `--notifyInFlight` and `--notifyQueue` are kept;
  `--notifyThreads 1` asks for the thread. Full, it holds the connection of a write whose notifications find no
  room until they are handed over - the other clients are served meanwhile, and the writes waiting for room get it
  in the order they came.
- `mongoc` with `--dbCoroutines`, against the default (libmicrohttpd, 32 workers): attribute GET +74 % on 4 cores
  (77 000 -> 134 500 requests/s, p99 1.5 -> 0.42 ms) and +68 % on one; PATCH +27 % and +40 %.
  ([Performance](doc/performance.md#mongoc-coroutines))
- The built-in HTTP server: a request that runs as a coroutine keeps its connection in the loop's epoll - two
  `epoll_ctl` calls a request fewer, and none at all on a kept-alive connection with nothing to report meanwhile.
- **[GET of one attribute](doc/performance.md#one-attribute-read-alone-dbdriverentityattrretrieve)** takes that attribute from the
  store, not the whole entity: on an entity of 50 attributes +70 % requests/s with `corDB`, +33 - 47 % with `mongoc`.
- **`mongoc`: the types of the stored entity**, read before a write when an auth plugin decides on it, without a projection: it cost
  MongoDB more CPU than the whole document.

### Changed behaviour

- The image runs the broker as the user `coraine`, UID and GID 1026, not root (FIWARE's Docker guidelines;
  Kubernetes' `runAsNonRoot`). It owns `/var/lib/coraine` (the corDB store), `/var/log/coraine` and the DDS
  bridge's types directory. A volume written by an earlier image, as root, is the broker's after one
  `chown -R 1026:1026` - docker/README.md has the command; a bind-mounted directory has to be writable by UID
  1026. The Kubernetes examples set `runAsUser`, `runAsGroup` and `fsGroup` 1026.
- A subscription that does not give `notification.endpoint.cooldown` has no cooldown: after a failed
  notification, the next change is notified again, as TS 104-175 clause 5.2.6.6.1 has it (the member is optional
  and has no default). `--cooldownMillis` defaulted to 30000, so a receiver that failed once - restarting, say -
  lost every notification of the next 30 seconds, even when it was back. The default is 0 now; `--cooldownMillis`
  still gives such subscriptions a cooldown, and a subscription's own `cooldown` is honoured as before.
  ([Command-line options](doc/options.md#--cooldownmillis))
- A PATCH of a subscription ends its running cooldown (`notification.endpoint.cooldown`, or `--cooldownMillis`):
  whatever the PATCH changes, the next notification is tried
- A PATCH of a registration ends its running `management.cooldown`, as for a subscription's
- `--high-availability <ip:port>` is refused as "not an HA channel"; it was refused as the address of a
  haaux server not implemented yet.
- An expired Entity that the broker removes is reported as a deletion: subscribers get the `entityDeleted` notification and its history records the deletion. An expired Attribute instance is reported as a Delete Attribute of that instance (`attributeDeleted`, with its datasetId). Both carry the time of the read that found them expired. The removal used to be silent.

### Fixed

- A notification relayed from a Context Source for a distributed subscription is compacted with the
  subscription's `jsonldContext` (TS 104-175 § 10.5.2.4), as its local notifications are. It came with the
  user's terms expanded and a `Link` to the core context.
- A subscription made with a `Link` to an `@context` document that holds an array (a vocabulary plus the
  core context) gets that URL as its `jsonldContext`. It got the core context, and its notifications lost
  the client's terms. The subordinate subscription on a Context Source gets the same URL (it got the
  array's first element).
- A subscription is forwarded to the Context Source of a registration with `"operations": ["federationOps"]`,
  `["associationOps"]` or no `operations` (TS 104-175 § 9.2: both groups include the subscription operations,
  and federationOps is the default), and its update and delete follow. Only a registration naming
  `createSubscription` itself got one.
- A page of a temporal EntityMap (`/temporal/entities?entityMap=<id>`) is filled to `limit`, as a page of
  `/entities` is (TS 104-175 § 7.4.2.4): an entity with no history left in the map's window, or that the
  map's `scopeQ` no longer matches, is removed from the map and the next entities take its place.
  `NGSILD-Results-Count` is what the map still holds. An entity of a map made by `/entityMaps` with no
  history in the page's own window stays in the map, and the page takes the next entities.
- A deletion notification of a subscription with `notification.sysAttrs` gives the system timestamps as every
  other response does: `createdAt`, `modifiedAt` and `deletedAt` of an Entity's deletion, and of the Attributes
  it deleted, had 3 fractional digits instead of 6 (9 with high precision), so they did not equal the ones a
  GET had given.
- The notification of an Attribute's deletion (`DELETE /entities/{id}/attrs/{attr}`) with
  `notification.sysAttrs` gives the deleted Attribute's `createdAt` and `modifiedAt` beside its `deletedAt`
  (TS 104-175 clause 10.5.7) - it gave `deletedAt` alone.
- A periodic subscription started its cooldown only after three failures in a row, trying the 2nd and the 3rd
  inside it; it now starts at the first failure, as TS 104-175 clause 5.2.6.6.1 has it and as a change-driven
  subscription does
- A forward declined because the registration was in its cooldown was counted as a failed one and set
  `lastFailure`: every declined request restarted the cooldown, so a busy registration never left it
- An API plugin built against other headers than the broker's was loaded: an `ngsiv2.so` built before
  `CorNgsild` grew set its hooks at other offsets, and every NGSIv2 PATCH of attributes on a tenant crashed
  the broker. API plugins now carry an interface stamp, as the DB and TRoE plugins do
  (`tools/dbAbiStamp.sh --api`): the broker refuses a plugin built against other headers, the plugin a
  broker older than the check, each with a message saying which and how to fix it, exit 1
- The counters of TS 104-175 clause 5.2.6.5.3 in a registration's create or PATCH body are ignored, as the spec has
  it ("shall ignore them"); they were stored with the registration
- A cor:// call whose answer had arrived in time was reported as timed out when its caller came to wait for it
  late - several calls started and then awaited one by one, one of the starts slow (a connect to an address that
  does not answer). The wait now reads what has arrived before it gives up (corRest).
- The Scope's temporal evolution (TS 104-175 § 5.3.2.5), every TRoE store:
  - `--troe mongoc` and `--troe timescale` lost it: the Scope set at create was not recorded, a change was recorded
    as an instance without a value, and a Scope deleted by a merge-patch (`"scope": "urn:ngsi-ld:null"`) left no
    deleted instance. Each Scope is now an instance with its value, and a deleted one an instance with
    `urn:ngsi-ld:null` and `deletedAt`.
  - Each Scope instance has an `observedAt`, a copy of its `modifiedAt`, as § 5.3.2.5 has it: `format=temporalValues`
    gave the Scope's pairs a `null` time, and a temporal query with `timerel` (on `observedAt`, the default) left
    the Scope out. `--troe corDB` gives it to the instances its history already holds as well. A deleted instance
    has none, as any deleted instance.
  - `format=aggregatedValues` showed the Scope's instances in the aggregated answer, without a `timerel`; the
    aggregated representation (§ 5.3.2.7) has no Scope.
  - The time-point routes on `--troe mongoc` (`/ngsi-ld/ex/v1/temporal/timepoint/...`) give an entity its Scope as it
    was at `timeAt`, and `scopeQ` matches it, as on corDB: the MongoDB history kept none.
- NGSIv2 updates (the `ngsiv2` API plugin) no longer grow the entity with every update. The metadata an update does
  not name is kept, and each kept item got one more `createdAt`/`modifiedAt` pair per update: repeated JSON keys with
  `options=sysAttrs`, in the TRoE history too, and documents growing without bound (on MongoDB, after 230 updates of
  an entity with 5 × 3 metadata, 79 KB where 1.5 KB stays now, and 4 800 updates a second where 17 000 stay now).
  The times are kept as stored, to the nanosecond, and repeated pairs already stored are dropped at the attribute's
  next NGSIv2 update. corNgsild#206, corNgsiV2#61.
- A build without cor:// (`-DCOR_FEATURE_COR_PROTOCOL=OFF`) compiles again. The default that puts the notification
  sender on the HTTP loop when there is one CPU asked whether cor:// listens, and that variable does not exist in
  such a build.
- With `--troe corDB`, an entity's deletion time in its history is the same instant as the `deletedAt` of its deletion notification (single, batch and NGSIv2 delete). The history used to record a second, slightly later clock read.
- Two reads that find the same expired Attribute instance at the same moment remove it, and report it, once. The removal is written only while the entity is still as that read saw it (unchanged modifiedAt). The other read writes nothing and reports nothing.
- TRoE on timescale and mongoc: a Replace (`PUT /entities/{id}`, and a batch upsert in replace mode) records the Scope it set, changed or removed. A changed Scope is an instance and a removed one is a deletion, as a merge records them and as corDB already did.
- TRoE on timescale and mongoc: the entity's `expiresAt` makes no instance in the temporal history. Before, create, PATCH and PUT stored a value-less instance named `expiresAt`, which also showed up in `aggregatedValues`.
- `?pick=expiresAt` (and an `omit` that leaves only `expiresAt`) returns the `expiresAt` on retrieve and temporal retrieve. It used to answer 404 "Nothing left to return", because `expiresAt` was counted as a system attribute. It is set by the user and always rendered.
- mongoc: a PATCH or merge whose write MongoDB refused (a GeoProperty name held as another type, a geometry
  S2 will not take, any other update error) no longer leaks the 1 KiB reply document of the failed update.
- A temporal query with `timeproperty=createdAt`, `modifiedAt` or `deletedAt` answers the entities whose own
  creation, replacement or deletion is in the window, with no attribute instance there too (TS 104-175 § 7.2.6:
  an Entity's own Temporal Properties are tested): an entity whose only change in a `between` window was its
  deletion, or an entity created with no attribute, was missing from the answer. Every TRoE store (timescale,
  corDB, mongoc).
- Tests: a time taken with `date +%3N` / `%6N` is cut from `%N` instead: uutils `date` drops the leading zeros
  of `%3N` / `%6N` (`.098` came out `.987`), a window built from one was out of order about one time in ten.
- Distributed Purge Entities (`DELETE /ngsi-ld/v1/entities?...`) asks each Context Source for no more than its registration covers. Each part of a registration gets its own forward, with its own types and only the request's ids it covers, or its own idPattern. A request that names no covered id sends no forward to that registration. Before, every matching registration got the request's whole URL: `id=A,B` reached a source registered for `A` only, and a failed forward reported errors for both. A forward's errors and successes now name only the ids that registration was asked to purge. A request idPattern beside a registration part's own idPattern is not forwarded, since one query string carries one idPattern: that part answers an OperationNotSupported error with the registration.
- The coroutines' event loop (corBase corCoLoopExpire) resumed, in the same round, waits armed during that round:
  a coroutine that armed a short timer again and again, or two that woke each other, could keep the loop from
  its epoll_wait for good. Each round now resumes only what was due, or woken, when it started.
- Purge Entities and Batch Delete, forwarded to a Context Source: a source's "not found" (a 404 answer, or a 404
  for one entity in its 207) is no longer reported as an error. An entity deleted locally is listed only under
  `success`, and an entity found nowhere gets a single 404 - the local one - instead of one per source. Any other
  error of a source is still reported, with its registration.
- Batch Update and Batch Merge, forwarded to Context Sources: an entity is "not found" only where nobody has it. An
  entity updated locally or by a source is no longer listed under `errors` with the other side's 404 (a source's
  "not found", or the broker's own for an entity held only by a source), and an entity found nowhere gets one 404
  instead of one from the broker and one from each source.
- Batch Entity Delete, forwarded: a registration that offers Delete Entity but not Batch Entity Delete gets a Delete
  Entity per Entity, as TS 104-175 § 10.3.6.4 says - before, it got nothing (inclusive) or a 409 (exclusive,
  redirect). Only a registration with neither operation still gets the 409, its detail naming both.
- Batch Entity Update, forwarded: a registration that offers Update Attributes but not Batch Entity Update gets an
  Update Attributes per Entity - with `noOverwrite`, an Append Attributes per Entity, when it offers that - as
  TS 104-175 § 10.3.4.4 says. Before, it got nothing (inclusive) or a 409 (exclusive, redirect). The fragments of
  one Entity go in one request; Attributes the source reports as not updated are an error beside the Entity's
  success. Only a registration with neither operation still gets the 409, its detail naming both.
- Batch Entity Merge, forwarded: a registration that offers Merge Entity but not Batch Entity Merge gets a Merge
  Entity per Entity, as TS 104-175 § 10.3.5.4 says. Before, it got nothing (inclusive) or a 409 (exclusive,
  redirect). The fragments of one Entity go in one request, an Attribute named twice keeping the earlier one's
  members the later one lacks; Attributes the source reports as not merged are an error beside the Entity's
  success. Only a registration with neither operation still gets the 409, its detail naming both.
- Batch Entity Creation, forwarded: a registration that offers Create Entity but not Batch Entity Creation gets a
  Create Entity per Entity, as TS 104-175 § 10.3.2.4 says. Before, it got nothing (inclusive) or a 409 (exclusive,
  redirect). The source's errors (an AlreadyExists, say) come back as they are, with the registration. Only a
  registration with neither operation still gets the 409, its detail naming both.
- Batch Entity Upsert, forwarded: a registration without Batch Entity Upsert gets, per Entity, what TS 104-175
  § 10.3.3.4 says - a Create Entity, and when the Entity already exists there a Replace Entity (replace mode) or an
  Update Attributes (`?options=update`), when it offers that, an OperationNotSupported error otherwise; without
  Create Entity, the Replace Entity or the Update Attributes directly. Before, it got nothing (inclusive) or a 409
  (exclusive, redirect). One request per Entity: its last fragment for a replace, its fragments joined (the later
  Attribute winning) for an update. Only a registration with none of these operations still gets the 409, its
  detail naming them.
- `count=true&limit=0` (the count alone, TS 104-176 § 6.4.6) no longer carries a `rel="next"` or `rel="prev"`
  Link. The links kept `limit=0` and named the request itself, so a client following "next" asked it forever.
  This hit subscriptions, context source subscriptions, context source registrations, temporal entities and
  EntityMap pages. A page of an EntityMap and `GET /csourceRegistrations` also returned elements for
  `limit=0` (20 entities, or every matching registration); they now return an empty array, with the count.
- Geo-queries: `within` takes any reference geometry but a GeometryCollection (TS 104-175 § 7.2.4), so a line
  can be within a line and a point within a MultiPoint. Before, every reference but a Polygon or MultiPolygon
  was a 400. On mongoc, `overlaps` with a non-areal reference was a 500.
- mongoc: `within` (any reference but a Polygon or MultiPolygon), `overlaps`, `contains` and `equals` are exact,
  as on corDB. Before, `contains` also returned the entities that only intersect the reference, `overlaps` returned
  the ones that contain it, and `equals` missed the same geometry written differently. MongoDB has no operator for
  them: it is asked for the entities that intersect the reference, and GEOS decides. Paging and
  `NGSILD-Results-Count` are of the matches.
- The distance of `near` is a positive number (§ 7.2.4): `maxDistance==0`, `==10m` or `==nan` is a 400.
- A periodic Subscription's MQTT notifications ignored `notifierInfo`: they were published with QoS 0 and MQTT 5, whatever
  `MQTT-QoS` and `MQTT-Version` said.
- corDB: a broker that took writes at full speed into a store of millions of entities stood still for up to 1.5 s while a snapshot was written, and a write could wait 5 s or more for room in the log. A snapshot is now written and synced 4 MiB at a time, with the disk left to the log in between, and the room kept ahead in the log follows the write rate: 0.16 s at most in the same test, at a higher and steadier rate ([Writers during a snapshot](doc/performance.md#writers-during-a-snapshot)).
- Migration from Orion: the attributes of an `ngsi` custom notification template were exported with Orion's internal `mdNames`, and notified with it.
- NGSIv2: a migrated subscription's attribute names are shown short in `GET /v2/subscriptions`, not expanded; Kafka notifications have the header `Fiware-Servicepath`, spelled as Orion spells it.

### Documentation

- The README shows the OpenSSF Best Practices badge: coraine is "passing" (https://www.bestpractices.dev/projects/18383).
- The FIWARE GE checklist has an Adoption section: the FIWARE components that use coraine (the
  MCP-Server tutorial, the TM Forum API), the issues others filed, Orion-LD users moving to it, and
  GitHub's numbers. Rows brought up to date: the Catalogue entry, the Entity CLA (what the
  requirement asks for), the CI-green rule (a required check), the test counts.
- The contributor license agreements, filled in for coraine: `CLA-individual.md` and, new,
  `CLA-entity.md` for a company contributing on its own behalf - FIWARE's harmonized CLAs, the other
  party Seamless Middleware Technologies, S.L. (Seamware). `CONTRIBUTING.md` links both, and says how
  to contribute work you do not own.
- `doc/fiware-ge-checklist.md`: the FIWARE Docker Hub row names `.github/fiware/image-clone.sh` and the non-root image; the Stack Overflow tag is `fiware` (also in `.github/fiware/config.json`, and a README badge).
- `doc/fiware-ge-checklist.md`: every MUST on coraine's side is met; what remains follows acceptance, and the two development-lifecycle requirements are stated as met.
- `doc/fiware-ge-checklist.md`: the #2007 quote is from the author of Antares, an NGSI-LD broker in Rust.
- `doc/fiware-ge-checklist.md`: Adoption names the migration from Orion (NGSIv2) beside Orion-LD.
- `doc/fiware-ge-checklist.md`: the FIWARE Foundation, FF for short.
- `doc/fiware-ge-checklist.md`: Full GE, not Mature GE.
- Every NGSI-LD clause the code, the tests and the docs cite is now in TS 104-175 / TS 104-176 numbering (TS 104-243
  for the MQTT binding), not the old GS CIM 009 one; error details and `--help` texts that name a clause too
- `--subStatsFlushInterval`: a graceful stop writes the counters (the help and doc said it did not); the
  interval only bounds what a crash loses
- The roadmap's high availability: HA is a shared database (`mongo`, `peers`); the haaux cache-sync server is
  gone, and two corDB brokers per shard (log shipping, or shared files under a lock) are the design kept for
  loads beyond MongoDB.
- [100 million requests a second, and HA](doc/extreme-scale.md): a design - shards on linked corDB, two brokers
  each with corDB replicated between them, the routing, and the arithmetic from the measured per-core rates.
- `doc/performance.md`, "Updates that keep metadata", and `test/perf/v2KeptMetadata.sh`, which measures them: two builds,
  NGSIv2 and NGSI-LD PATCH, three windows per start; the before and after in `doc/history/performance.md`.
- Roadmap and ideas: HA with corDB is two brokers per shard, each with corDB linked in, one writing and shipping corDB's log to the other; the pair described in detail (one writer, caches following the log, acknowledgement when applied, notifications, failover, catching up). A standalone corDB server is not planned.
- Performance: the NGSIv2 reads, `--noInline` on both HTTP servers, corDB on disk, the response byte budget (8-16 %
  of a corDB query then - see Faster), the HTTP server's connection memory and authorization measured again (2026-12-24/25);
  the built-in server's notifications with and without the notification sender on one core; what the sender's
  threads cost an idle broker. The figures they replace are in the performance history.
- The ETSI numbers in the FIWARE GE checklist and the installation guide are those of the 2026-12-27 nightly: 1,780
  test cases, all pass, the deviations list empty; the 243 temporal test purposes all pass with the history in MongoDB.
- **[Performance](doc/performance.md#the-load-generator-is-on-the-same-machine):** what running the load generator on the
  broker's machine costs, and how much of it is the CPU die it runs on; the same requests from another machine over a cable; and
  [the history](doc/history/performance.md) of `corDB`'s lower rates of 2026-12-26: the load generator was on other CPUs.
- `test/perf/perfRun.sh` measures the broker with the load generator on another machine (`PERF_LOAD_SSH`,
  `PERF_LOAD_HOST`), and with the broker on CPUs of choice (`PERF_BROKER_FIRST_CPU`):
  [Performance](doc/performance.md#from-source).

---

## 0.11.1 — 2026-12-19

A security release: upgrade from 0.11.0 and earlier. GHSA-jrw5-v9fr-pfx6 (critical) - an SQL injection through a
temporal query's q with `--troe timescale`, and buffer overflows from long q paths with `--database mongoc` and
`--troe timescale` (see Fixed). It also carries the fixes of CodeQL's first analysis of the code.

**Upgrading:** a page of an EntityMap is now filled to `limit` (TS 104-175 § 7.4.2.4), and an entity that no longer
matches is removed from the map - `NGSILD-Results-Count` can go down while paging (see Changed behaviour). The auth
plugins refuse RSA keys under 2048 bits. A retrieve through a loop of exclusive or redirect registrations answers
508 Loop Detected, not 404 (see Fixed).

### New

- Serve `@context` with `core` (TS 104 175 § 13.4): `GET /ngsi-ld/v1/jsonldContexts/{id}?core=<major.minor>` answers
  `{"@context": [<URL>, <core URL>]}` - the URL of the `@context` asked for (Hosted: where the broker serves it;
  Cached: where it was downloaded from, its body itself still refused) and the core `@context` URL of that version. A
  `core` not in the form major.minor, or given with `details`, answers 400 BadRequestData. The core is named as asked:
  a core `@context` of another version in an `@context` is recognised and skipped, so the array expands with the
  broker's own core.

### Faster

- Stopping a broker on `mongoc`: 7-8 ms, from 23-447 ms (mean 250 ms). The image, the CI and the `.deb` packages build
  the MongoDB C driver 2.5.7 with a fifth patch of ours (corLibs#48, CI base image `2026-12-16-785ab35`): a cancel of
  the server monitor's awaitable hello wakes its poll at once, where it waited for the next 500 ms slice - every
  `mongoc_client_pool_destroy()` paid it.

### Changed behaviour

- The auth plugins (fdsc.so, oidc.so) no longer use an RSA key under 2048 bits from the provider's JWK Set (RFC 7518 § 3.3: "A key of size 2048 bits or larger MUST be used"). A token signed by one is a 401, and the broker logs a warning naming the key's kid and size. A 2048-bit or larger RSA key and EC P-256 keys work as before.
- A page of an EntityMap is filled to `limit` (TS 104-175 § 7.4.2.4): an entity that is gone, or no
  longer matches the query, is removed from the map and the page takes the map's next entities in its
  place. Before, it was only left out of the page, which was then shorter than `limit`.
  `NGSILD-Results-Count` is the number of entities the map still holds, and the next page starts at
  `offset` + the entities on this one. An entity whose Context Source does not answer stays in the map.

### Fixed

- Query Context Source Registrations with `pick`: the Entity members it names (`id`, `type`, `scope`) are no longer
  matched as Attribute names. `pick=id` dropped every registration whose RegistrationInfo lists Attributes, and
  `pick=id` alone passed as a list of Attribute names; it is now a too-wide query (400 BadRequestData), as with no
  filter at all (TS 104 175 § 12.3.3.4, TS 104 176 § 9.2.3.1).
- `orderBy` with `collation=...-u-kf-upper` now sorts uppercase first (`ITEM2 Item2 item2`), and `-u-kf-lower` compares the case before the other third-level differences, as ICU does - on Query Entities, Query Temporal Evolution and snapshots, in the build without ICU (ETSI 021_29_03).
- `collation=sv` puts þ between t and T (`thorn þorn Thorn Þorn`, CLDR `&t<<<þ`); it sorted after T.
- A fatal error (`COR_X`) now always ends the broker. It could carry on when the log mutex could not be taken, and the
  compiler did not know a fatal error ends its path (corLog: `corLogOutExit`, declared noreturn).
- Text built piece by piece with `snprintf` (the health report, plugin lists, forwarded query strings, the log-trim
  line, the OIDC identity cache and more) can no longer run past its buffer once a piece is cut: it uses corBase's
  bounded `corStrAppendf`.
- A distributed temporal query over an EntityMap no longer cuts an entity id longer than 8 KB in the forwarded
  request.
- The bridge configuration file is opened once, without a separate `access()` check before it.
- Security (GHSA-jrw5-v9fr-pfx6, critical): with `--troe timescale`, a `'` in a member name of a q value path
  (`attr[member]`) ended the SQL literal it was written into - SQL injection through the temporal query. Every
  member name is now an SQL literal of its own.
- Security (GHSA-jrw5-v9fr-pfx6): with `--database mongoc`, a q attribute path longer than about 2 KB overflowed a
  stack buffer and crashed the broker; with `--troe timescale`, the same for about 1 KB, and a `georel=near`
  distance such as `1e308` overflowed a heap buffer. Every path and clause is now sized from the request - no
  length limit.
- With `--database mongoc`, a `"` in a q path name broke the generated `$expr` (wrong results): the names are
  JSON-escaped.
- Long q names and values were cut to fixed lengths in the TRoE SQL (wrong results), and the MongoDB plugin cut a
  key with dots longer than about 340 characters: both are now whole.
- With split entities, an EntityMap listed `"@none"` for every entity a Context Source holds, as if the
  broker held a part of each one. `"@none"` is an entity held locally (TS 104-175 § 5.2.6.5.5): the
  candidates of the sources are now looked up locally by id, and only those found get `"@none"`.
- A retrieve of an entity held by an exclusive or redirect registration that loops back to the broker answers
  508 Loop Detected (TS 104-176 § 6.3, TS 104-175 § 9.7), on `GET /entities/{id}` and
  `GET /temporal/entities/{id}`. It answered 404: the broker that found itself in `Via` answered from its own,
  empty store, and that 404 went back along the loop.

### Documentation

- The p99 of the fastest corDB reads over HTTP (1.6 - 2.6 ms at a p50 of ~30 µs, "not explained yet") was wrk's: the
  NGSIv2 benchmark (`test/perf/v2Compare.sh`) ran four connections on each wrk thread. With one thread a connection,
  or with corRequest over HTTP, the same broker answers with a p99 of 71 - 86 µs, as over cor://. The script runs a
  wrk thread a connection now, and every NGSIv2 case (reads, writes, subscriptions, NGSI-LD against NGSIv2) is
  measured again in one run; `test/perf/corChain.sh` runs a thread a connection too.
- NGSI-LD's `q` on MongoDB against NGSIv2's: the cost is the pre-filter's datasetId mark condition, not the `$expr`
  (which runs on the documents the pre-filter lets through only). The roadmap item "without the `$expr` for the
  common case" is removed: tried, and slower (doc/history/performance.md).
- `test/perf/v2Compare.sh` discards a MongoDB write point that ran in the journal's slow mode (each point's time a
  sync from MongoDB, against the target's fastest) and measures it again; performance.md explains the two modes and
  what the slow one costs a long load (nothing measurable over an hour).
- Every figure of doc/performance.md that a script on `main` reproduces measured again on 0.11.0+dev (2026-12-16/17):
  every scenario on the four builds, core scaling, forwarding, the database's cost and the mongod sweep, authorization
  in the broker or a gateway, the provider-side footprint, Service Execution, split entities, the NGSIv2 comparison on
  an image of today's code; the
  copies in README.md, cor-protocol.md, cor-protocol-details.md and cor-data-space-connector.md with them. What moved:
  doc/history/performance.md.

---

## 0.11.0 — 2026-12-15

NGSIv2 on coraine: the NGSIv2 API plugin serves Orion's routes, and `tools/migrate/orionExport.py`
migrates an Orion database - entities, subscriptions with their custom notifications, formats and filters -
into coraine. Channels, DataChannels, AssetChannels and Bridges are created, changed and deleted over the API,
under `/ngsi-ld/ex/v1`. Notifications are sent by their own threads, after the write's response. New in
NGSI-LD: `geoproperty=*`, TemporalProperty, oneshot and split-entity subscriptions. **Upgrading:** the
resources outside the NGSI-LD API (Bridges, Channels, DataChannels, AssetChannels, timepoint, the WebSocket
upgrade) move to `/ngsi-ld/ex/v1`; `/ngsi-ld/v1` still answers them, with an `NGSILD-Warning` on every
response - move clients to `/ngsi-ld/ex/v1`. A tenant's name is letters, digits and `_`, at most 42 characters;
the history of a tenant with a `_` in its name starts in a new database. An http(s) endpoint with
`user:password@` is refused - the credentials go in `receiverInfo` as an `Authorization` header. A short name
with a `.` or a `-`, `?via=` and `options=audit` answer 400. A temporal query orders by `id` only.

### New

- `geoproperty=*`: a geo-query on any GeoProperty of an entity, not one named - an entity matches when one of its
  GeoProperties does, whatever its name. In `GET /entities`, a query body's and a subscription's `geoQ`, and
  registration discovery (`location`, `observationSpace` or `operationSpace`); a temporal query answers 400.
  mongoc asks MongoDB for an `$or` over every GeoProperty the database has had, `near` as circles. Build switch
  `COR_FEATURE_GEOPROPERTY_ANY` (off: 501). [Geo-queries on any GeoProperty](doc/geo-queries.md).
- **TemporalProperty** - an Attribute whose value is a time, under one of three keys: `dateTimeValue`, `dateValue`,
  `timeValue` (core terms). Kept as an int64 of nanoseconds, rendered in UTC as observedAt is; `q` compares it as a
  time (an unquoted DateTime, Date or Time literal, or a quoted DateTime) and `orderBy` orders by it, on every
  store, in subscriptions and in temporal queries on every history store. normalized
  `{"type": "TemporalProperty", "dateTimeValue": ...}`, concise and simplified `{"dateTimeValue": ...}`; showChanges
  gives `previousDateTimeValue` / `previousDateValue` / `previousTimeValue`; temporalValues `dateTimeValues` / `dateValues` / `timeValues`.
  Beyond TS 104-175 (agreed in ETSI); `COR_FEATURE_TEMPORAL_PROPERTY`, on by default
  ([doc](doc/temporal-property.md)).
- Migrating from Orion (NGSIv2): `tools/migrate/orionExport.py` reads an Orion MongoDB and writes the migration
  stream `coraine-import` imports - the entities, every name expanded with the user's `@context` (the one the NGSIv2
  API plugin then serves them with), the ids made URIs by an id rule the data owner picks (`--idRule`, refused when
  two entities would share one), the service path as scope, NGSIv2 attribute types kept as `valueType` where the
  NGSIv2 API would not give them back, DateTime as TemporalProperty, `ref*` attributes as Relationships on request,
  the system timestamps as they were. `--scan` reports what the export needs from the user first (long names,
  the id rule's collisions, the subscriptions' features); subscriptions and registrations are not migrated yet.
  ([Migrating a database to coraine](doc/migration.md#reading-an-orion-ngsiv2-database))
- A subscription notifies as NGSIv2 notifies when its `notification.format` is one of NGSIv2's attrsFormats prefixed
  `x-ngsiv2-` (`x-ngsiv2-normalized`, `-keyValues`, `-values`, `-simplifiedNormalized`, `-simplifiedKeyValues`),
  with the NGSIv2 API plugin loaded (`--apiPlugins ngsiv2`): the entities as `GET /v2` gives them, the headers
  `Ngsiv2-AttrsFormat`, `Fiware-Service` and `Fiware-ServicePath`. The first step of NGSIv2 subscriptions - in the
  NGSI-LD API, for receivers of NGSIv2 notifications.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#notifications-in-ngsiv2s-formats))
- NGSIv2's custom notifications on an NGSI-LD Subscription: the endpoint member `x-ngsiv2-httpCustom` (with an
  `x-ngsiv2-*` format and the NGSIv2 API plugin), a template filled in for each entity notified - `url`, `qs`,
  `headers`, `method`, `timeout`, and the body: `payload` (a text; `null` for none), `json` or `ngsi` (patched
  over the entity). Macros `${id}`, `${type}`, `${service}`, `${servicePath}`, `${<attribute>}`. Kept as it was
  sent: its names are never expanded.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#custom-notifications))
- NGSIv2's `typePattern` on an NGSI-LD Subscription: the `entities[]` member `x-ngsiv2-typePattern`, a regular
  expression on the entity type, in place of `type`. It matches the type as the subscription's `jsonldContext` names
  it, and, like `idPattern`, is not anchored. On-change and periodic subscriptions both honour it; a selector with it
  is not forwarded to Context Sources. `type` and `x-ngsiv2-typePattern` together are a 400.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#type-patterns))
- NGSIv2 migration (`tools/migrate/orionExport.py`): `--rename` renames entity types, attribute names and metadata
  names, from a JSON file keyed as the scan is. A name that is no NGSI-LD name (TS 104 175 5.2.2.3: a letter, then
  letters, digits, `_` - NGSIv2 allows `temp-in`, `a.b`, ...) must be renamed, or its entities are left out, each
  name said on stderr. The scan gives every such name `validName` and `renamedTo`; doc/migration.md.
- The migration readers rename tenants: `--rename`'s `"tenants": {old: new}` (`orionExport.py`, and now
  `orionldExport.py`). A tenant coraine cannot take and not renamed is left out and said on stderr;
  `orionExport.py --scan` gives each service's `tenantName` (`valid`, `renamedTo`); `--tenantMax` gives the
  target's longest tenant name (42 by default).
- `orionldExport.py --scan`: the tenants of an Orion-LD deployment, each with its entity count and its
  `tenantName`. See [doc/migration.md](doc/migration.md).
- The migration readers, `orionExport.py` and `orionldExport.py`, with the core `@context` they use, are installed in
  `/opt/seamware/tools/migrate/` by the `coraine` .deb and in the container image, beside `coraine-import`. The .deb
  Recommends `python3`, `python3-pymongo` and `python3-psycopg`; the image holds no Python - the readers run outside
  it. See [doc/migration.md](doc/migration.md).
- NGSIv2's `alterationTypes` `entityChange` on an NGSI-LD Subscription: the member `x-ngsiv2-notifyOn`. `"change"`:
  an update notifies only when it changed an attribute's value, its type or a sub-attribute (`entityChange` with
  `notifyOnMetadataChange` true); `"valueChange"`: only when it changed a value (`notifyOnMetadataChange` false).
  `createdAt` and `modifiedAt` are no change; an attribute created or deleted is a value change; with
  `watchedAttributes` the change must be one of a watched attribute. Creates and deletes are not filtered.
  Anything but those two strings is a 400. ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#which-updates-notify))
- NGSIv2's `covered` on an NGSI-LD Subscription: the notification member `x-ngsiv2-covered` (boolean). In an NGSIv2
  format, each attribute of `notification.attributes` the entity has not is in the notification all the same, null
  (`{"type": "None", "value": null, "metadata": {}}`; keyValues `null`). True needs an `x-ngsiv2-*` format and
  `notification.attributes`, and refuses `x-ngsiv2-onlyChangedAttrs`; anything but a boolean is a 400.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#covered-attributes))
- NGSIv2's `onlyChangedAttrs` on an NGSI-LD Subscription: the notification member `x-ngsiv2-onlyChangedAttrs`
  (boolean). An update's notification carries only the attributes the update wrote, within `notification.attributes`;
  with `x-ngsiv2-notifyOn`, only those whose change reached its level. Every notification format; a create, a delete
  and a throttled notification carry the whole entity. Anything but a boolean is a 400.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#only-the-changed-attributes))
- NGSIv2's `maxFailsLimit` on an NGSI-LD Subscription: the member `x-ngsiv2-maxFailsLimit`. So many failed
  notifications in a row stop the subscription: `isActive` false and `status` `"stopped"` (not `"paused"`: the broker
  stopped it), stored, not notified until a PATCH sets `isActive` true. A delivered notification starts the count
  again; a restart starts it at 0. An integer greater than 0; not with `timeInterval`, not on a Context Source
  subscription, else a 400. ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#stopped-after-failed-notifications))
- The NGSIv2 reader (`tools/migrate/orionExport.py`) migrates Orion's subscriptions: each becomes an NGSI-LD
  Subscription that notifies as it did, in NGSIv2's formats - the entity selectors by the id rule (type patterns,
  no type: `*`), the service path as `scopeQ` (`/`: the entities with no Scope), `q` and `mq` as one NGSI-LD `q`
  and the geo-query as a `geoQ`, translated as the NGSIv2 API translates them (`tools/migrate/v2Q.py`), the
  alterationTypes, `onlyChangedAttrs`, `covered`, `maxFailsLimit`, custom notifications, throttling, expiration,
  status and the counters; its NGSIv2 notifications carry Orion's id (the hex) as `subscriptionId`. A subscription that cannot notify as it did (NGSIv1, JEXL, `exceptAttrs`, a `metadata`
  list, `oneshot`, MQTT, Kafka) is left out, each with its reason, on stderr and in the scan (`notMigrated`). New
  option `--contextUrl`, the `@context`'s URL for a subscription with a type pattern.
  ([migration](doc/migration.md#subscriptions))
- `coraine-import --apiPlugins`, the broker's option: loads API plugins for what a record needs of them -
  `ngsiv2` for subscriptions in NGSIv2's formats, which an import without it refuses.
  ([migration](doc/migration.md#step-by-step))
- `temporalQ` in a Context Source Registration Subscription: matched against the registration's
  `observationInterval` or `managementInterval`, as discovery matches it (TS 104 175 § 5.2.12, § 5.10.2.4). On an
  Entity Subscription `temporalQ` is a 400 (the spec has it for Context Source Registration Subscriptions only).
- A temporal POST query (`/temporal/entityOperations/query`) and a timepoint POST query
  (`/temporal/timepoint/entityOperations/query`) of several EntitySelectors: the entities one of the selectors
  matches, on every history store (`--troe timescale`, `corDB`, `mongoc`). It was a 501.
- Migration from Orion: a subscription with `exceptAttrs` (`blacklist`) is migrated, as `notification.omit` - every
  attribute but those; it was left out.
- Migration from Orion: an MQTT subscription is migrated - the endpoint `mqtt[s]://[user[:passwd]@]host:port/<topic>`,
  `MQTT-QoS` from its `qos` - and publishes as Orion did, the NGSIv2 notification alone. One with `retain` or a custom
  MQTT notification is still left out, with its reason.
- `coraine-import --bridges`: the broker's bridge plugins, loaded for the notification schemes they bring - a
  subscription that notifies over MQTT needs the MQTT bridge, on the importer as on the broker; it was refused.
- Service Execution: a Service Registration's `receiverInfo` - `[ { key, value } ]`, headers on every request to its
  http(s) or cor:// executor (the invocation and the cancel), the executor's credentials (`Authorization`) say. This
  broker's name; GR CIM-055 has no member for it yet. And `notification.endpoint.receiverInfo` - a registration's
  notification, an execution's own - headers on the execution's notifications. A header the broker sets
  (`Service-Execution`, `Content-Type`, `Link`, `NGSILD-Tenant`) or HTTP's own is refused, 400.
- A Subscription with `"oneshot": true` notifies once, then is paused (`isActive` false, `status` `"paused"`) and
  stored so, until a PATCH sets `isActive` true - NGSIv2's `status` `"oneshot"`. Of matching updates at the same time,
  one notifies. The Orion reader migrates such a subscription (`tools/migrate/orionExport.py`) - it left it out.
  ([API walkthrough](doc/api-walkthrough.md#5-subscribe), [Migration](doc/migration.md#reading-an-orion-ngsiv2-database))
- A Subscription in an NGSIv2 format chooses the metadata its notifications show with `notification.x-ngsiv2-metadata`
  (NGSIv2's `notification.metadata`): by name, `*` every one; the builtin ones by name only - `dateCreated`,
  `dateModified`, `previousValue` (the value before the change) and `actionType` (`append`, `update`, `delete`). The
  Orion reader migrates a subscription with a `metadata` list (`tools/migrate/orionExport.py`) - it left it out.
  ([Migration](doc/migration.md#reading-an-orion-ngsiv2-database))
- Subscriptions with split entities (TS 104-175 § 5.2.12 `splitEntities`, § 10.5): an entity held in parts by
  the broker and its Context Sources is assembled before a Subscription's `q`, `geoQ` and `scopeQ` decide on
  it. The subordinate subscriptions on the sources get none of those filters (nor `notification.attributes`,
  `pick`, `omit`) and notify normalized with `sysAttrs`; each entity a source notifies is merged with the local
  part and the other sources' parts, filtered, and notified as one of the Subscription's own notifications.
  A PATCH that changes `splitEntities` recreates the subordinates. The deployment's default is
  `--subSplitEntities` (default: not split) - separate from a query's, `--noSplitEntities`.
  ([Command-line options](doc/options.md#--subsplitentities))
- NGSIv2 API plugin: `contextReferences` in custom notifications (`httpCustom`, `mqttCustom`) - the entities a
  subscription's template names are read when a notification is built, and its macros see them
  (`${contextReferences[0].temperature}`). The broker registers its local entity read with corNgsild
  (`ldNotifyEntityReadSet`), shared with the throttling flush.
- The NGSIv2 (Orion) migration (`tools/migrate/orionExport.py`) migrates the subscriptions it refused: a
  `jexlExpression` (`x-ngsiv2-jexlExpression`, evaluated by the NGSIv2 API plugin), JEXL in a custom template's macros,
  `contextReferences` (a literal id by `--idRule`), `mqttCustom` (`x-ngsiv2-mqttCustom`) and MQTT `retain`
  (`MQTT-Retain`). Still refused, and said: a JEXL naming an attribute or metadata that `--rename` renames.
- The notification sender (`--notifyThreads`, default one per CPU; `--notifyInFlight`, `--notifyQueue`; build switch
  `COR_FEATURE_NOTIFY_ASYNC`): HTTP notifications are sent by threads of their own, each an event loop with many on
  their way at once - the thread that served the write (with libmicrohttpd one of its I/O threads) no longer waits
  for receivers, one after the other. A subscription's notifications go out in order, one at a time; those of
  different subscriptions at once. A full sender makes the write wait, none is dropped. `--notifyThreads 0`: as before.
- Channel CRUD: `POST /ngsi-ld/ex/v1/channels`, `PATCH` and `DELETE /ngsi-ld/ex/v1/channels/{channelId}`. A Channel
  created over the API is stored in the database of its tenant and brought up again at every start, beside the
  Channels of the configuration file (which the API does not change: 409). Its bridge is handed it before it is
  stored, and a bridge that will not carry it answers 400 with its own reason. A stored Channel whose bridge is not
  loaded is there, dormant. `COR_FEATURE_CHANNEL_CRUD`
  ([doc/bridge-channels.md](doc/bridge-channels.md#creating-changing-and-deleting-channels)).
- DataChannel CRUD: `POST /ngsi-ld/ex/v1/dataChannels`, `PATCH` and `DELETE /ngsi-ld/ex/v1/dataChannels/{id}`, as
  Channels have it. A DataChannel created over the API is stored in the database of its tenant and brought up again
  at every start, beside the configuration file's (which the API does not change: 409). The body is what `GET`
  shows, the mapping in `recordEntities`; its names are expanded with the request's `@context`. The id is made of the
  bridge and the endpoint, so a `PATCH` changes the mapping, `idEncoding`, `otherColumns`, `channelDirection` and
  `channelInfo`, not those. `COR_FEATURE_CHANNEL_CRUD`
  ([doc/bridge-channels.md](doc/bridge-channels.md#creating-changing-and-deleting-datachannels)).
- AssetChannel CRUD: `POST /ngsi-ld/ex/v1/assetChannels`, `PATCH` and `DELETE /ngsi-ld/ex/v1/assetChannels/{id}`, as
  Channels and DataChannels have it. An AssetChannel created over the API is stored in the database of its tenant
  and brought up again at every start, beside the configuration file's (which the API does not change: 409). The
  body is what `GET` shows, the mapping in `assetEntities`; its rules' entity types are expanded with the request's
  `@context`. A `PATCH` of the mapping maps the model the AssetChannel keeps before it answers - entities written,
  Service Registrations synced; what only the old mapping made is left alone. A `DELETE` deletes its Service
  Registrations at once and leaves its entities. `COR_FEATURE_CHANNEL_CRUD`
  ([doc/bridge-channels.md](doc/bridge-channels.md#creating-changing-and-deleting-assetchannels)).
- Bridge CRUD: `POST`, `PATCH` and `DELETE /ngsi-ld/ex/v1/bridges`. A Bridge created over the API is another
  transport instance of a loaded plugin - a second MQTT server, another OPC UA server - brought up by the
  plugin's `bridgeAdd` (bridge ABI 17), stored in the default tenant's database and up again at every start. A
  `PATCH` replaces its `bridgeOptions` (the plugin rebuilds the instance, `bridgeUpdate`, and every channel of
  the Bridge is handed to it again); a `DELETE` takes its stored Channels, DataChannels and AssetChannels with
  it. `GET /ngsi-ld/ex/v1/bridges` shows them with their `plugin` and `bridgeOptions`. Build flag
  `COR_FEATURE_BRIDGE_CRUD` (needs `CHANNEL_CRUD`). The loopback test plugin makes instances.
- A request on a port the broker serves for a bridge (`httpListen`) says whose port it came on:
  `BridgeHttpRequest.bridgeName` and `.port` (bridge ABI 17).
- MQTT: more Bridges over the API (`POST /ngsi-ld/ex/v1/bridges`, `"plugin": "mqtt"`) - each its own connection,
  to the server of its `bridgeOptions` (the file's `mqtt.server` member) (corMqttBridge, bridge ABI 17).
  [MQTT bridge §3](doc/mqtt-bridge.md#3-more-bridges---more-servers-more-clients)
- Modbus: more Bridges over the API (`POST /ngsi-ld/ex/v1/bridges`, `"plugin": "modbus"`) - each a device of its
  own, the server of its `bridgeOptions` (the file's `modbus.server` member), with its own connection and I/O
  thread (corModbusBridge, bridge ABI 17). [Modbus bridge §4.1](doc/modbus-bridge.md#41-more-devices---more-bridges)
- The image tag `testing` (and `testing-debug`) on quay.io/seamware/coraine: it moves to every new merge to `main`,
  for test setups that pull again after a fix. It is the one moving tag; the immutable `<version>-<date>-<sha>`
  tags are unchanged, and there is still no `latest`.

### Faster

- NGSIv2 (the `ngsiv2` API plugin) on `corDB` and `ramDB`: the `/v2/entities` reads run on the I/O thread that read
  them, as `/ngsi-ld/v1/entities` does, no worker - a route of an API plugin declares it (corRest's `onIoThread` route
  bit). One core, 16 connections: by id 90 000 - 98 000 requests a second (71 000 before), a page of 20 16 200 (13 000).
- A query's page on `corDB` (`GET /ngsi-ld/v1/entities`, `/v2/entities`) without `sysAttrs`: the store no longer puts back
  the attribute times it keeps inherited from the entity, which the response then stripped again
  (`DbQueryFilter.noAttrTimes`). Not with `sysAttrs`, a broker-side `orderBy`, a linked q, a `join`, or with a
  registration in the tenant. One core, a page of 20: 7 % fewer cycles a request.
- The image and CI build on the CI base image `2026-12-12-2021eb7` (corLibs#47): libmicrohttpd 1.0.10 with patch 0003 -
  a connection's pool memory is no longer zeroed after every request, nor on a free or a shrink. Measured (one core,
  corDB, 16 connections, ABBA): about 700 instructions a request fewer (-0.9 %); cycles a request within the run noise.
- Append Entity Attributes on MongoDB: one read of the entity, not two - the routine hands the entity it read to the
  driver's write (`corNgsild.entityReadP`), which merges into it instead of fetching it again.
- NGSIv2 updates (the NGSIv2 API plugin): Append Entity Attributes, Batch Entity Update and Batch Entity Upsert give
  an API plugin its word on each entity they read, before writing (`corNgsild.attrsAppendHook`) - an NGSIv2 update
  needs no read of its own, and `/v2/op/update` runs as one batch: one read and one write of all its entities.
- corDB: a write validates the geometry of the GeoProperties it changed only, and before the write lock - every
  GeoProperty of the entity was parsed on every write of it. A one-attribute PATCH (Partial Attribute Update) of an
  entity with a location: 140 900 → 245 200 a second (corDB, 16 connections, five cores).
- A graceful stop with `--healthPort` no longer waits out the store and TRoE pingers' sleep (up to a second): they
  wait on a condition the stop signals. With `--database mongoc` a stop took 0.85-1.25 s, now 0.14-0.5 s - the rest
  is the mongo C driver's server monitor, which checks for its shutdown every 500 ms (2026-12-15, 8 stops each). The
  subscription stats flush thread, joined at the stop, waits the same way: a stop on `--database ramDB` takes 6-7 ms.

### Changed behaviour

- A temporal query (`GET /temporal/entities`, `POST /temporal/entityOperations/query`) orders by `id` only:
  `orderBy` on anything else - `createdAt`, an attribute, a sub-attribute path, a list naming more than `id` -
  answers 400 BadRequestData, where it used to order by the most recent instance (TS 104 175 clause 11.3.3.4,
  TS 104 176 table 8.2.3.1-1; ETSI 021_40).
- A tenant's name is letters, digits and `_` (case-insensitive, as before), at most 42 characters with the
  default `--dbName` `cor` (63 bytes of a database name, less the `--dbName`, `_r-` and a snapshot's
  `-_snap_<8 hex>`). Any other name answers 400 BadRequestData, on every request, and fails its records in
  `coraine-import`; a store's database of such a name, made before, is loaded with a warning in the log, but no
  request reaches it. TS 104 175 7.8.2: how tenants are created is implementation-specific. See
  [Multi-tenancy](doc/installation.md#multi-tenancy).
- The broker refuses to start with a `--dbName` that leaves a tenant fewer than 8 characters, or a
  `--troeName` longer than 44 characters.
- The history database of a tenant whose name holds a `_` has a new name (tenant `a_b`: `corh_a_x5fb` in
  timescale, `corh-a_x5fb` in mongoc). History written before the upgrade stays in the old database, which may
  hold other tenants' history too, and is not read.
- A subscription whose `notification.endpoint.receiverInfo` names `Connection`, `Keep-Alive`, `Proxy-Connection`,
  `TE`, `Trailer` or `Upgrade` is refused with 400 BadRequestData, as `Content-Length`, `Host`, `Transfer-Encoding`
  and `Date` already were.
- `?via=` and `options=audit` are refused - 400 InvalidRequest, as any unknown URL parameter or `options` token -
  instead of accepted and ignored. Neither is NGSI-LD (`Via` is a header, and is answered as before).
- A notification in one of NGSIv2's formats (`x-ngsiv2-*`) over MQTT is the notification alone, as NGSIv2 publishes
  it; it was wrapped in the TS 104 243 envelope (`metadata`, `body`). NGSI-LD's formats keep the envelope.
- The password of an endpoint URI (`mqtt://user:pass@host/topic`, `http://user:pass@host`) is `***` in a response:
  a subscription's `notification.endpoint.uri`, a context source subscription's, a registration's `endpoint`. The
  broker keeps the password and uses it.
- An http(s) endpoint with user information (`http://user:password@host/...`) is refused, 400 BadRequestData, on
  create and PATCH of a subscription's `notification.endpoint.uri`, a csource subscription's and a registration's
  `endpoint`, and on a Service Registration's `endpoint` and `notification.endpoint.uri` and a Service Execution's
  `notification.endpoint.uri`. An http(s) URI has no user information (RFC 9110 4.2.4), and nothing sent it: every notification,
  forwarded request and service invocation to one failed. The credentials go in `receiverInfo` (a registration: `contextSourceInfo`)
  as an `Authorization` header. `mqtt://user:password@` is unchanged; an `@` in a path or a query is not user
  information.
- A credential header's value (`Authorization`, `Proxy-Authorization`, `Cookie`, `Set-Cookie`, `X-Auth-Token`,
  `Fiware-Token`, any case) is answered as `***`: a subscription's and a csource subscription's
  `notification.endpoint.receiverInfo` and `x-ngsiv2-httpCustom.headers`, a registration's `contextSourceInfo`, a
  Service Registration's `receiverInfo` and a Service Execution's `notification.endpoint.receiverInfo`. Stored and sent
  as given; it was answered as given. `x-ngsiv2-httpCustom.url`'s password is `***` too, as an endpoint URI's is.
- NGSIv2 `q` and `mq` (the NGSIv2 API plugin) see an attribute's default instance only, on every store: a value on a
  `datasetId` instance matches nothing, and an attribute with no default instance is not there. NGSI-LD's `q` is
  unchanged - any instance.
- The migration makes an attribute of NGSIv2 type `Relationship` a Relationship (a ListRelationship for an array)
  when its value names entities of the migration or URIs, as it does for the attributes `--relationships` names;
  one that names none stays a Property with `valueType` `Relationship`. Before, only `--relationships` made
  Relationships. The scan counts these attributes with the `ref*` ones.
- A request that creates an entity through an API plugin's route (NGSIv2's `POST /v2/entities`) creates the tenant
  `NGSILD-Tenant` names when it does not exist, as `POST /ngsi-ld/v1/entities` does: the broker reads the route's
  NGSI-LD operation (Create Entity, Batch Create, Batch Upsert), not only the URL.
- A name (entity type, attribute, sub-attribute) is checked in this order: a URI is a long name and is accepted,
  whatever its characters (`urn:ex:temp.in`, also in a URL path); else a short name must be a letter, then letters,
  digits or `_` (TS 104 175 § 5.2.2.3); else 400 BadRequestData. A short name with a `.` or a `-` was tolerated. A term
  the request's `@context` defines is the user's and is not checked: `"sensor.temp": "https://example.org/sensor.temp"`
  keeps the dot. A DataChannel record column with such a name is left out, as other invalid names are. The error
  detail says "name" instead of "attribute name" (it is an entity type too).
- The notifications of one write to several subscriptions reach their receivers in any order (`--notifyThreads 0`:
  one after the other, as before); those of one subscription still in order. A
  subscription's counters (`timesSent`, `lastSuccess`, ...) are counted when the answer is there, after the write's
  response.
- What the NGSI-LD API does not have is served under `/ngsi-ld/ex/v1`
  ([doc/ex-prefix.md](doc/ex-prefix.md)): the Bridges (`/ngsi-ld/ex/v1/bridges`), the Channels and their goals
  (`/ngsi-ld/ex/v1/channels`), the DataChannels, the AssetChannels, the timepoint resources
  (`/ngsi-ld/ex/v1/temporal/timepoint/...`) and the WebSocket upgrade (`/ngsi-ld/ex/v1/ws`). A goal's `Location` is
  under `/ngsi-ld/ex/v1`.
- **Deprecated**: the same resources under `/ngsi-ld/v1` - still answered, as before, every response with an
  `NGSILD-Warning: 299 coraine "/ngsi-ld/v1/<resource> is deprecated - use /ngsi-ld/ex/v1/<resource>"`. The release that stops
  answering them (with an error naming the `/ngsi-ld/ex/v1` path) is not decided yet; it is announced a release
  ahead.
- Modbus: a member of the configuration file's `modbus.server` of the wrong type or range, or not a member, is
  said in the log (it was left out without a word).

### Fixed

- Purge Entities (`DELETE /entities`) refuses a too wide query with 400 BadRequestData: it needs a type, `attrs`,
  `drop`, `keep`, `q`, a GeoQuery or `local=true` - entity ids, an `idPattern` or a `scopeQ` alone purged every
  match (TS 104 175 clause 10.2.12.4; ETSI 060_11).
- Purge Entities with `attrs` purges only the entities that have one of those attributes - `attrs` was ignored.
- Purge Entities over Context Sources: an error of a source names the entities in error (`entityId`), the ones
  the request names - it named the registration; a source's own BatchOperationResult is taken over (ETSI
  D017_02_02).
- PATCH, PUT and DELETE `/entities/{id}/attrs/{attrId}` with a failing Context Source answer an UpdateResult
  (`updated`, `notUpdated`), not a BatchOperationResult (TS 104 176 tables 7.5.3.2-7.5.3.4; ETSI D005_02,
  D006_03, D009_02).
- PATCH and DELETE `/entities/{id}/attrs/{attrId}` of an attribute held by one exclusive or redirect source that
  fails answer that source's error - 504 when it did not answer in time, 502 otherwise (TS 104 176 clause
  6.3.5) - not 404 from the broker's own copy, which never held the attribute; when several sources fail, 207
  where it used to be 409.
- PATCH, PUT and DELETE `/entities/{id}` (and of one attribute) served by one exclusive or redirect source that
  fails answer a ProblemDetails - 504, 502 or 409 - instead of a BatchOperationResult under that status: TS 104
  176 clause 6.3.5 "the following errors shall be returned", and a BatchOperationResult is the body of a 207.
- Transient Attributes (TS 104 175 clause 5.2.4): an Attribute instance past its own `expiresAt` was served, matched
  by `q` and kept forever - only an Entity's `expiresAt` was honoured. It is now left out of every read (GET of the
  Entity, of the Attribute, queries; per datasetId), not matched by `q`, and removed from storage after the response,
  as an expired Entity is.
- `GET /entities/{id}/attrs/{attrId}` (and its `/value`) served the Attributes of an Entity past its `expiresAt`;
  now 404, as `GET /entities/{id}`.
- The apt packages carry their own libmicrohttpd 1.0.10 (with the stack's patches, in `/opt/seamware/lib`)
  on every distribution, instead of the distribution's 1.0.0 (Ubuntu 24.04) or 1.0.1 (Ubuntu 26.04,
  Debian 13), which predate the HTTP request-smuggling fixes of 1.0.4 and 1.0.5. `coraine-dev` ships its
  header and `coraine-build` builds against it.
- `GET /ngsi-ld/v1/services?serviceName=...` (also `entityId`, `executionStatus`) answered 400 "incomplete
  geo-query": the broker's own URL parameters and NGSI-LD's shared one 64-bit space, and `serviceName`'s bit was the
  one NGSIv2's `coords` had just been given. The two now have separate spaces: NGSI-LD's parameters, and the broker's
  own plus every API plugin's. Two more overlaps went with it: `mq` was accepted on NGSI-LD's `GET /entities`, and
  `includeServices` on `GET /temporal/entities` - both 400 now, as any unknown parameter.
- The broker refuses to start when an API plugin registers a URL parameter on a bit another table already has (both
  names are printed), instead of mixing the two parameters up on every request.
- A subscription's `geoQ` without `geoproperty` notified nothing: its default was the literal IRI
  `https://uri.etsi.org/ngsi-ld/location`, a name no stored entity has. It is `location`, as for a query.
- `q` on an Entity's `expiresAt`, or an Attribute's (`q=promo.expiresAt>...`), matched nothing on mongoc, which
  keeps them as times, as it does `createdAt`; now compared as times, as corDB and ramDB do.
- An unquoted Date in `q` (`q=expiresAt>2031-01-01`, TS 104 175 § 7.2.3.2's `date`) compared as 1970-01-01 against
  the timestamps, so every later time matched it. A Date is now its first instant, midnight UTC.
- A range of times (`q=p.observedAt==2020-05-01..2020-05-06`, DateTimes or Dates) on `createdAt`, `modifiedAt`,
  `expiresAt` or `observedAt` matched nothing; now the times inside it, ends included, and `!=` those outside.
- `orderBy=expiresAt` did not order by the Entity's `expiresAt`, as `orderBy=createdAt` orders by its `createdAt`.
- An attribute named `json` or `vocab` (the name of a value key) was given with its `createdAt` and `modifiedAt`
  without `options=sysAttrs`.
- The tests of a feature compiled out (`*_not_in_this_build`, marked `SKIP_FEATURE`) run every night, each on a
  build without its feature (`test/funcTests/tools/notInThisBuild.sh`, the nightly's `switches` job). No job ran
  them before: every functest job runs the default build, where they are skipped. The first run found
  `registrations_not_in_this_build` expecting the "Empty Structure" 400 that an empty registration no longer gets
  (it gets "Missing Type", on every build).
- The temporal API answers `format` (or the deprecated `options`) `normalized`, `concise`, `simplified` or
  `keyValues` with a 400 InvalidRequest: its format "shall be one of temporalValues, aggregatedValues" (TS 104-176
  § 6.4.3), and those are Entity representations. It ran the Entity representation over the history instead - with
  `simplified`, each attribute's values without their times, under a `dataset` map of duplicate `@none` keys. No
  format is still Temporal Normalized; `format` takes precedence over `options`.
- `POST /entityOperations/query` with several EntitySelectors answers the entities one of them matches; it merged them
  into one, losing entities (`[{id A1, type T1}, {type T2}]` was A1 alone, a second `idPattern` was dropped). A
  selector's `id` may be an array, `id` takes precedence over `idPattern`, and `"type": "*"` is any type (it matched
  nothing). A temporal or timepoint query of several selectors is a 501 for now.
- `orderBy` on an attribute that is an integer in some entities and a decimal in others sorts by value; the integers
  came first (30 before 23.5).
- `q` compares a quoted Date or Time with a TemporalProperty by time, as an unquoted one (and a quoted DateTime) did:
  `day=="2021-02-28"` and `at<"01:00:00Z"` found no TemporalProperty. A quoted literal still compares as a string
  with a string-valued Property.
- `q` with a list of times finds the TemporalProperties: corDB and ramDB matched no list against one, and a list of
  Times (`at==00:30:00Z,08:00:00Z`) compared as strings only, on every store.
- corDB with a declared value index (`--dbValueIndexes`) on the attribute: a Time in `q` found no TemporalProperty.
- Temporal queries on timescale: a quoted DateTime or Date, and a Time, quoted or not, compared as strings only; a
  list of times found no Date or Time; a DateTime met the Times (`at<2000-01-01` matched them). On mongoc's history:
  a Time, and a list of quoted Dates or Times, found no TemporalProperty.
- Service Execution: an `AttributeSelector` path into a JSON value is q's (TS 104 175 clause 7, `ValuePath`): one
  bracket with the members dotted inside it, `config[mode.night]`, each member `%XX`-decoded (`config[a%2Eb]` is
  the member `a.b`). It took one bracket per member (`config[mode][night]`), which is no q path.
- The history stores (`--troe timescale`, `--troe mongoc`) gave tenants whose names differ only outside
  `a-z 0-9` one database between them: `ab`, `_ab` and `ab_`, or `a_b` and `a__b`, read and wrote each
  other's history; and PostgreSQL cut a history database name past 63 bytes, so two long tenant names could
  share one too. Every tenant now has a history database of its own, at most 63 bytes; a name of `a-z 0-9`
  only, and a snapshot's, keeps its database. See [A tenant's history database
  name](doc/options.md#a-tenants-history-database-name).
- A tenant whose name MongoDB cannot hold as a database name (`a.b`, `a/b`, `a b`) made the mongoc store
  answer 500 on its first creation. Such a name is now a 400 (below).
- A registration's `contextSourceInfo` naming one of HTTP's connection headers - `Connection`, `Keep-Alive`,
  `Proxy-Connection`, `Transfer-Encoding`, `TE`, `Trailer`, `Upgrade` - had it sent on every forwarded request:
  `Connection: close` cost the connection after each request, and `Transfer-Encoding` made the request unreadable
  to the context source. They are now ignored, as `Content-Length` and `Host` were (TS 104 175 § 9.5.1). The same
  for the notifications: a subscription's `receiverInfo` stored before this version, and an NGSIv2 subscription's
  `httpCustom.headers`.
- An HTTP/1.0 server's response without `Connection: keep-alive` left its connection in the client's pool; the next
  request to that server went out on it and, when the server had not closed it yet, timed out. Such a connection is
  now closed after its response (RFC 9112 § 9.3).
- An idle connection to a server was only closed when another request went to that same server: one never contacted
  again kept its connections, and their sockets, open for good. Now every connection idle for 60 seconds is closed
  at the broker's next outgoing request, to any server. See [The client's connections](doc/http-versions.md#today).
- A notification to a receiver that answers HTTP/1.0 with no `Content-Length` and closes the connection (Python's
  `http.server`, the ETSI suite's notification mock) counted as failed - the subscription's `notification.status`
  `failed`, and a context source registration subscription's next notifications held back by the cooldown - although
  the receiver had answered 200. Such a response ends where the connection does; it is now read to the end. Broken
  since #717 (HTTP/1.0 connections close after the response), not released.
- A PATCH of a Subscription or of a Context Source subscription no longer resets its notification counters
  (`timesSent`, `timesFailed`) to the last stored ones, nor its `lastNotification`, `lastSuccess`, `lastFailure`: the
  notifications since the last stats flush are carried over, as they were for a change from another broker.
- POST `/entityOperations/query` and POST `/temporal/entityOperations/query` with `attrs` and `pick` or `omit` in the
  Query: the 400 names the Query's members (`the Query's 'attrs' cannot be combined with its 'pick' or 'omit'`), not
  the URL parameters `?attrs=` and `?pick=` the request does not have.
- A Subscription's `localOnly` is honoured: the subscription is not fanned out to the registered Context Sources
  (a distributed broker made subordinate subscriptions for it); a PATCH to `true` deletes the subordinates it had.
- A Subscription with an invalid `csf` is refused (400); it was stored and answered 201 with an error body. `lang`,
  `localOnly` and `splitEntities` are checked too (a string, booleans).
- A temporal query with an AND group in its type (`type=(T1;T4)`) was refused as "Query Too Broad" (400); it answers
  the entities that have all the group's types.
- A subscription's `notification.pick` and `notification.omit` name attributes: they are stored expanded with the
  request's `@context` and answered compacted with the `@context` of the GET, as `notification.attributes` is. They
  were stored and answered as sent. The core `@context` gives their values no `@type: @vocab`, so JSON-LD does not
  do it; the broker does.
- `POST /ngsi-ld/v1/services` with a `notification` that has no `endpoint` (`"notification": {}`) crashed the broker;
  it is a 400.
- A distributed query with split entities (the default) kept one instance of an attribute that two Context Sources
  held with different `datasetId`s - every forwarded instance was taken as the default instance. Both are kept.
- `georel=near` with `geoproperty=*` on MongoDB comes nearest first (each entity at its nearest GeoProperty's
  distance), and `offset`/`limit` page that order - as on corDB and ramDB. It came in the order the entities were
  created.
- The Orion migration (`tools/migrate/orionExport.py`) wrote an NGSIv2 array of one as a Property's value: NGSI-LD
  gives that back as its element (`["a"]` reads `"a"`), so the attribute read back through NGSIv2 as `Text`. It is a
  JsonProperty now, its `json` the array, as a value holding an empty array is.
- The migration gave a ListRelationship the `valueType` `Relationship`, which NGSI-LD does not allow on a
  ListRelationship. The NGSIv2 API types a ListRelationship `Relationship` by itself (corNgsiV2), so none is written.
- Orion migration: an NGSIv2 metadata `unitCode` on an attribute NGSI-LD gives no `unitCode` member (a null value, a
  geo type, `DateTime`, a Relationship - anything but a Property or ListProperty), or whose value is not a string,
  is exported as the Sub-Attribute `https://uri.fiware.org/ns/v2#unitCode` instead of a `unitCode` member NGSI-LD
  forbids there; the NGSIv2 API plugin shows it as the metadata `unitCode` again.
- Service Execution: an AttributeSelector key inside a value (`config[a%2Eb]`) was checked as an attribute name;
  a value's keys are no names.
- `test/perf/v2Compare.sh`: wrk's threads each from their own place in the entities (they all shared one, and
  `create`'s ids collided: about three of four creates over 16 connections were refused, and counted); every write a
  change, with a value no other write of the run writes (entity k was written the value k again and again, and Orion
  skips the write of an unchanged value; two threads could write one value to one entity, and the second write
  notified nobody); the reads, over every protocol, before any write; the subscription cases `subs10` and `subs100`
  (four receivers a target, the notifications received against expected, the subscriptions with a failed
  notification); 16 connections by default; Orion only with `-reqMutexPolicy all`.
- `test/perf/v2Compare.sh`: the notification receivers start for any subscription case (with only `ldSubs10` /
  `ldSubs100` none started).
- `geoproperty` without a geo-query (`georel`, `geometry`, `coordinates`) is ignored, as TS 104 176 says, in Query
  Entities, Purge Entities and Query Context Source Registrations; it was answered 400 "Invalid geo-query".
- `GET /ngsi-ld/ex/v1/dataChannels` showed no `otherColumns`: a DataChannel that keeps the columns its mapping does
  not use (`"otherColumns": "property"`, its own or its bridge's) now says so.
- Two Channel requests at once (`POST`, `PATCH`, `DELETE /ngsi-ld/ex/v1/channels`) could each find an endpoint
  free and both take it; such requests, Channels' and DataChannels', now wait for one another.
- An AssetChannel rule whose entity type is an IRI made entity ids with the whole IRI in them
  (`urn:ngsi-ld:https://example.org/Press:Press17`); the id now has the type's last segment
  (`urn:ngsi-ld:Press:Press17`). Short type names make the ids they always did.
- An endpoint a bridge discovers (`endpointDiscoveredIn`) was handed to it with `channelAdd` only: a plugin
  with `channelTypedAdd` alone was never handed it. It now goes the way every channel does.
- At startup a plugin that has `channelTypedAdd` but neither `channelAdd` nor `channelAddInfo` was taken for
  one that carries no channel, and a channel it refused stayed `available`; it is now `dormant`, with the
  reason.
- A Channel made over the API (`POST /ngsi-ld/ex/v1/channels`) could lose its first sample: the bridge has it
  before its entity is pre-populated, and a bridge that samples at once (Modbus polls on the spot) found no entity
  to write - a change-only transport never sent that value again. Such a sample now pre-populates and is written.
- A graceful stop writes the subscriptions' delivery counters (`timesSent`, `timesFailed`, `lastNotification`, ...)
  gathered since the last periodic flush - before, up to `--subStatsFlushInterval` seconds of them (60 by
  default; all of them with 0) were lost at every stop. The flush thread is joined first, so none runs beside the
  final flush or after the database is closed.
- A registration's `management.localOnly` (TS 104 175 § 5.2.6.6.6, § 8.6) is applied: every request forwarded to
  that Context Source asks local scope (`local=true` on `/entities`, `/types`, `/attributes`, `/entityOperations`,
  `/temporal/*`, TS 104 176 § 6.4.11; `localOnly: true` in a forwarded subscription), so the source answers with
  its own data only. It was accepted and stored, but never sent (corNgsild#193).
- `lang` with a `q=0` range (TS 104 175 § 7.2.7, "not acceptable"): when no range matched, the default language
  (`@none`, then `en`, then the first key) could be the excluded one - `lang=en;q=0` answered `en`. The default now
  skips excluded languages (`nl;q=0` also excludes `nl-BE`); only when every language is excluded is one returned all
  the same, rather than no value (corNgsild#194).

### Documentation

- Building - details says where the `SKIP_FEATURE` tests run.
- Roadmap: NGSIv2 `/v2/types` with the attribute types and within a Fiware-ServicePath, from a store aggregation.
- Roadmap: a Kafka bridge - topics read into entities, notifications published to a topic (NGSIv2's Kafka
  subscriptions included), measured beside cor:// and HTTP for injection first. ([roadmap](doc/roadmap.md))
- Roadmap: GraphQL (long term) - a GraphQL API as an API plugin, its subscriptions as NGSI-LD Subscriptions; what it
  covers of NGSIv2's JEXL. ([roadmap](doc/roadmap.md))
- `doc/authorization.md` § 9: the credentials the broker sends on - kept, not answered.
- doc/performance.md, "NGSIv2: coraine against Orion": GET `/v2` with the NGSIv2 API plugin on MongoDB and on corDB
  against Orion 4.3.0, over HTTP and (coraine) over cor:// - `test/perf/v2Compare.sh`, every broker in a container.
- `doc/performance.md` measured again on the speed work of 2026-12-11: start-up, the per-core throughput of all four
  builds (every scenario), writes and batching, the three-broker chain, core scaling, what the database costs, the
  eight-core section with its Orion-LD columns, and NGSIv2 against Orion. One core, `corDB`: a page of 20 entities
  +62 %, of 100 +75 %, a retrieve +17 % against 2026-12-05. The tables replaced are in the history.
- `doc/performance.md`, NGSIv2 against Orion: HTTP against cor:// for coraine on MongoDB and on corDB, measured in one
  run with the faster cor:// encoder (corTree#23, corNgsild#177) - cor:// 1.04-1.39 times HTTP on MongoDB, 1.03-1.06
  on corDB. The encoder's before-and-after is in the history.
- doc/roadmap.md: NGSIv2 support as it stands - the plugin serves NGSIv2's routes, writes and `/v2/subscriptions`
  included; `/v2/types` with the attribute types and a service path is done (no store change); left: `jexlExpression`
  and Kafka notifications, and what the Orion reader does not migrate yet.
- doc/performance.md, "NGSIv2 writes: coraine against Orion": PATCH and POST `/attrs`, PUT `.../value`,
  `/v2/op/update` (update and append) and POST `/v2/entities`, on MongoDB and on corDB, against Orion 4.3.0 with
  `-reqMutexPolicy all` - `test/perf/v2Compare.sh` with its new write cases.
- doc/performance.md: no requests-per-second figure over one connection - a single client's rate measures its
  latency, not the broker's throughput. Those rows, columns and the text built on them are gone; their latencies,
  CPU and cycle counts stay, and the MongoDB history's one-at-a-time reads are given in milliseconds a read.
- doc/performance.md, "NGSIv2: coraine against Orion": one report of reads, writes and writes that notify 10 and 100
  subscriptions, against Orion 4.3.0 with `-reqMutexPolicy all` (and its notification thread pool), on MongoDB and on
  corDB - requests a second, p50 and p99 for every case, each compared with Orion - and why Orion is slower: its
  semaphore, two MongoDB requests a read, a journal wait under the semaphore a write, a thread and a connection a
  notification (`test/perf/v2Costs.sh`). The sections it replaces are in doc/history/performance.md, with the five
  faults the script had.
- doc/performance.md: NGSI-LD against NGSIv2 on coraine - what the NGSIv2 layer costs, per request (`v2Compare.sh`'s
  new `ld*` cases).
- doc/options.md `--connectionPoolSize`, doc/performance.md: with corDB the worker count is also the number of
  notifications on their way at once - 32 workers against the default 5, measured: notifications and writes.
- The `aas` bridge plugin carries several Bridges (bridge ABI 17, corAasBridge#15): it is in the list of plugins
  that take `POST /ngsi-ld/ex/v1/bridges`; one Bridge per AAS `server.url`, an Operation routed to the Bridge of
  its server.
- Performance: what the walks over a write's body cost (PATCH, create, a 5 KB create) and why they are not folded
  into fewer.

---

## 0.10.0 — 2026-12-06

corDB keeps its store on disk, always: `--dbDir` defaults to `/var/lib/coraine/db`, and the store in RAM
only is `--database ramDB`. **Upgrading:** a broker started with `--database corDB` and no `--dbDir` was
in RAM only - give it `--database ramDB` to keep it that way, or let it keep its store in
`/var/lib/coraine/db` (in a container: `-v coraine-db:/var/lib/coraine/db`). One `--dbDir` is now one
process's: a second broker, or `coraine-import` beside a running broker, is refused instead of
overwriting the store. Batch update and upsert read their entities in one call to the store.

### Faster

- Batch update and batch upsert (`?options=update`) read the entities of a batch in one call to the
  store - corDB: one read lock, the entities copied under it and their system times put back after it;
  MongoDB: one `{_id: {$in}}` query - where they read them one at a time. Batch update (20), corDB on
  disk, 8 cores, 50 connections (`perfRun.sh`): 35 258 → 38 292 requests/s, p99 3.09 → 2.26 ms; with
  history 20 940 → 21 638. ([Performance](doc/performance.md#one-machine-eight-cores-shared-by-everything))

### Changed behaviour

- **corDB is always on disk: `--dbDir` defaults to `/var/lib/coraine/db`.** `--database corDB` without
  `--dbDir` was in RAM only, and a restart started empty; it now keeps the store in `/var/lib/coraine/db`
  (the package's directory, outside `$HOME`). In RAM only is `--database ramDB` - the same store, built
  without the disk. A user who cannot write `/var/lib` gives a `--dbDir` of their own, or uses ramDB: the
  default is refused with the way out, `corDB: --dbDir '/var/lib/coraine/db' (the default): Permission
  denied - give a --dbDir this user can write to, or --database ramDB for a store in RAM only`. An empty
  `--dbDir` is refused. In a container the store is in the container: `-v coraine-db:/var/lib/coraine/db`
  keeps it. The disk options (`--dbSync`, `--dbSyncInterval`, `--dbSnapshotEvery`, `--dbCompress`) no
  longer need a `--dbDir` given. ([`--dbDir`](doc/options.md#--dbdir))
- `test/perf/perfRun.sh corDB` measures corDB on disk: without `PERF_DB_DIR` it gives the broker a `--dbDir`
  of its own under `/tmp`, emptied at every reset and removed at the end. The nightly's performance job
  compares corDB's runs only with those on disk, from 2026-12-06 on - the ones before measured corDB in RAM
  (`perfRun.sh ramDB`, today).

### Fixed

- A notification of a subscription with `notification.sysAttrs` and `notification.attributes` has the
  Entity's own `createdAt` and `modifiedAt` - the attribute projection removed them, and kept only `id`,
  `type` and `scope`.
- `test/perf/perfRun.sh` run from a copy not beside `corLibs` (with no `PERF_RECEIVER`) ended 11 minutes
  in, at the scenarios with subscriptions, with nothing printed and no JSON. It now looks for the
  notification receiver before measuring - beside the checkout, else `corTestClient` on the PATH - and
  says so when there is none.
- On MongoDB, a batch update, upsert or merge whose read of the entities failed answers 500 for them -
  it answered 404 "entity does not exist" for entities the database did not answer about.
- Two processes on one corDB `--dbDir` - a second broker, or `coraine-import` beside a running broker -
  wrote the same logs and snapshots over each other's: after a restart an acknowledged Entity could be
  gone. The second process is now refused at start, exit code 1:
  `corDB: --dbDir '<dir>' is in use by another process (a broker, or coraine-import) - one --dbDir is one process's`.
  ([`--dbDir`](doc/options.md#--dbdir))
- `notification.showChanges` on an Attribute with several instances (datasetIds): every instance a change
  wrote carries its own previous value. A `deleteAll`, or an update of one instance, notified none at all,
  and an Entity deletion's notification had a null marker for one instance only - now one per instance,
  each with its `datasetId` and its previous value (TS 104 175 clause 10.5.7; ETSI 046_22_15).

### Documentation

- The eight-core table's corDB-on-disk columns measured again with the `--dbDir` out of reach of the
  desktop's file indexer: batch update (20) 35 258 requests/s at p99 3.09 ms, 20 940 with history (they
  were 26 531 and 17 196 with the indexer reading every snapshot). A new section says why, and
  `test/perf/perfRun.sh` warns when `PERF_DB_DIR` is watched by the indexer.
  ([Performance](doc/performance.md#a-desktops-file-indexer-reads-cordbs-snapshots))
- A warning in [corDB on disk](doc/installation.md#cordb-on-disk) and at `--dbDir`: on a desktop, a
  `--dbDir` under `$HOME` has its snapshots read by the file indexer on the broker's cores (batch update
  (20), 8 cores: 28 566 requests/s at p99 9.04 ms against 38 287 at 2.34 ms) - keep it out of `$HOME` or
  put a `.trackerignore` above it. The daemon examples no longer put the `--dbDir` in a watched directory.
- Performance measured again on 0.9.0's code and 0.9.1: Service Execution (every setup), the one-sitting
  authorization run (none, a token, 1-20 policies per request and on the entity), the decision in the broker
  against APISIX, APISIX + OPA and APISIX + ngsild-pep, and the connector's footprint beside coraine's.
  ([Performance](doc/performance.md))

---

## 0.9.1 — 2026-12-05

Empty JSON structures, settled for a migration from Orion-LD: an empty object `{}` is a value - stored and
returned as sent, through the API and through `coraine-import` - and an empty array `[]` is refused by both,
as JSON null is. An entity imported with an empty object can now be written back unchanged.

### Changed behaviour

- An empty object `{}` is a value: in a Property's value, at any depth, it is stored and returned as sent
  (`"value": {}`, `{"a": {}}`), where it was refused with `400 Empty Structure`. As agreed in ETSI, on its way
  into the specification. An empty array `[]` is still refused, as JSON null is (a JsonProperty's `json`
  takes both). Where an empty object makes no sense - a whole body `{}`, `"notification": {}`, an entity
  selector `{}` - the field's own check refuses it, with its own reason (an entity without `id`, a
  notification without `endpoint`).

### Fixed

- `coraine-import` refuses an empty array in a record, as the API refuses it in a request body, with the
  API's reason. It stored it, so an imported entity could not be written back unchanged (#670)
  ([Migration](doc/migration.md#what-the-api-refuses-the-import-refuses)).

---

## 0.9.0 — 2026-12-05

The temporal history in MongoDB: `--troe mongoc` keeps the attribute instances in a MongoDB time-series
collection, with the whole Temporal API on it - retrieve, query, `q`, `lastN`, `aggregatedValues`, the
timepoint retrieve and query, Modify and Delete of an instance, declared value indexes - written by writer
threads as `--troe timescale` is. Its reads are done by MongoDB, not the broker: `q` pre-filters the
instances, aggregates are computed in the database, `lastN` reads each series newest first through the
index and stops, and a timepoint query rebuilds only the entities of its page (139 times as fast on a type
of 1 000 entities). **MongoDB 9.0 is the stack's MongoDB**, and coraine is faster on it than on 8.2:
queries 24-27 %, batch create 31 %, `PATCH` 23 %, history writes 25 %; the broker warns at start on a
MongoDB 8.0 server, which crashes on Linux 6.19 and later. Changes of behaviour to check before upgrading:
MongoDB 9.0 replaces 8.2 in the docker-compose files and the images' examples; `--troe mongoc` stores a
value by its kind (`vn`, `vs`, `v`), and its time field `t` is the observedAt in a history made from now on; a TRoE with the timepoint
retrieve serves it without the query. And 12 fixes.

### New

- `--troe mongoc` - the temporal history in MongoDB: the attribute instances in a time-series collection,
  the entity events beside them, a database per tenant. The whole Temporal API - retrieve, query (`q`,
  geo-queries, `lastN` / `firstN`, `timeproperty`, `datasetId`, pagination, count, EntityMaps), the
  aggregations, and the Temporal API's writes - passes the same functional tests as `--troe timescale`.
  Built with `COR_FEATURE_TROE_MONGOC` (on by default).
  ([Command-line options](doc/options.md#plugin-mongoc-troe-loaded-by-troe-mongoc),
  [Installation](doc/installation.md#mongodb-history-troe-mongoc))
- `--troe mongoc` writes the history with writer threads, as `--troe timescale` does: the history of
  concurrent requests in shared bulk inserts (`--troeWriters`, 8 per tenant), held in memory while MongoDB is
  down (up to 8 MiB) and written once it is back, past that lost and counted in the health report's
  `troe.history`; `--troeDownExit` exits instead. A batch cut off mid-insert by an outage may be written twice,
  never lost. ([Command-line options](doc/options.md#plugin-mongoc-troe-loaded-by-troe-mongoc),
  [The database down](doc/installation.md#the-database-down))
- The TRoE tests that read the store run on every store: the harness reads timescale's and MongoDB's history
  alike (`corTroeInstances`, `corTroeEvents`, `corTroeCount`, `corTroeChildDbs`), takes it away and gives it
  back (`corTroeDbBlock`, through a TCP proxy for MongoDB) and holds its writes up (`corTroeWriteLock`); the
  CI's troe-mongoc shard runs them on every PR.
- A declared value index of the TimescaleDB history (`--troeValueIndexes`, `/admin/troeIndexes`) is three partial
  indexes. The third, `cor_a_<id>`, holds the attribute's rows whose value is an array, so that an `==` served by
  the index keeps the entities matched through an array. With 1 000 arrays among 1 001 000 rows it takes 56 KB.
  ([TimescaleDB (the history)](doc/installation.md#timescaledb-the-history))
- `--troe mongoc` has declared value indexes, as `--troe timescale` does: `--troeValueIndexes` and
  `/admin/troeIndexes` (list, add, delete, with per-tenant `built`, `bytes`, `accesses`). Each declaration is
  three partial indexes of the time-series collection, on the number, the string and the array instances of
  its attribute. A temporal `q` on the attribute then reads only the matching instances: `==` on a number
  reads 10 buckets instead of 10 000 (MongoDB 8.2.12, 20 000 instances). No entity type: a history document
  holds none, so a declaration with one is refused.
  ([`--troeValueIndexes`](doc/options.md#--troevalueindexes-1))
- `--troe mongoc`: the timepoint retrieve, `GET /ngsi-ld/v1/temporal/timepoint/entities/{id}?timeAt=`, the
  entity as it was at `timeAt`, from the MongoDB history ([Timepoint](doc/timepoint.md#where-the-history-comes-from)).
- `--troe mongoc`: the timepoint query, `GET /ngsi-ld/v1/temporal/timepoint/entities?timeAt=` and
  `POST /ngsi-ld/v1/temporal/timepoint/entityOperations/query`, reads the MongoDB history. Every entity of the
  history that existed at `timeAt` is rebuilt as it was then, and corDB's query (its filters, order, page and
  count) is applied to them. With no Scope in the MongoDB history, a `scopeQ` matches nothing
  ([Timepoint](doc/timepoint.md#where-the-history-comes-from)).
- `--database mongoc`, `--troe mongoc`: the MongoDB server's version logged at start (an `I` line, `--verbose`), and
  a warning when it is 8.0 - on a Linux kernel 6.19 or newer, 8.0 up to 8.0.20 crashes about a minute after its
  start and later 8.0 releases may refuse to start (MongoDB SERVER-121912, SERVER-136848).

### Faster

- `--troe mongoc`: a temporal query with `q` reads, for each attribute of a pushable term, only the instances that
  can satisfy it (a MongoDB filter per term: `==`, the orderings, ranges, lists, `~=`); the broker still evaluates
  `q` exactly on them.
- `--troe mongoc`: a multi-entity temporal query with `format=aggregatedValues` is aggregated by MongoDB, with
  one `$group` per entity, attribute and bucket for the page, instead of every instance going to the broker.
  A page of 1 000 entities takes 142 ms instead of 703, a page of 100 49 ms instead of 104 (40 instances an
  entity). The answer is the same; anything MongoDB cannot aggregate the same way stays with the broker
  ([MongoDB history](doc/installation.md#mongodb-history---troe-mongoc),
  [Performance](doc/performance.md#aggregated-values-computed-by-mongodb)).
- `--troe mongoc`: a temporal query reads its page's history 100 entities at a time (their events, last writes
  and instances, one read each) instead of three round trips per entity. A page of 1 000 entities with 40
  instances each takes 154 ms instead of 715; with `lastN=1` 107 ms instead of 663; a page of 100 48 ms instead
  of 104 ([Performance](doc/performance.md#a-temporal-querys-page-100-entities-at-a-time-mongodb-history)).
- `--troe mongoc`: MongoDB's inserts of the history take 18-39 % less time. The plugin drops `meta_1_t_1`, the
  index MongoDB adds to a time-series collection, when it sets up a tenant's history - also in a history an
  earlier coraine made. No read uses it.
- `--troe mongoc`: a window on the observedAt - NGSI-LD's default `timeproperty` - reads the buckets of the window,
  not every bucket of the series: the time field `t` of a history made now is the instance's observedAt, and the
  window is bounded on it too (1 bucket instead of 89 for one hour of a 7-day series updated every 10 s). The
  timepoint and the old version of a modified instance are bounded the same way.
- `--troe mongoc`: Modify and Delete of an attribute instance read the one bucket that holds it, not the whole
  series: its instanceId is a UUID v7 whose time is the instance's `t` (was a UUID v4). An id the plugin did not
  make, and an instance whose `t` a Modify changed, are still found - in the whole series.
- `--troe mongoc`: a temporal retrieve or query no longer reads the whole history of each entity to find its last
  write, except with `sysAttrs` or `orderBy` - the only answers that show it.
- `--troe mongoc`: `lastN` is selected by MongoDB instead of the broker taking every instance of the window:
  `lastN=10` of a series updated every 10 s, 7 days, 106 -> 74 ms; every 5 minutes, 7.5 -> 3.3 ms.
- `--troe mongoc`: `?lastN` reads each series' newest instances through the time index and stops - a find sorted on
  `t`, limited to offsetN + lastN + 1 - instead of grouping the whole window in MongoDB (`$topN`): `lastN=10` of a
  259 200-instance series 298 ms -> 11 ms (x27.6), a page of 10 such entities x19, an 8 640-instance series x7.1.
  On the axis `t` holds (the observedAt in a history made now), without q or a geo-query, in a history without
  datasetIds; the rest keeps `$topN`.
- `--database mongoc`, `--troe mongoc`: **MongoDB 9.0 is now the stack's MongoDB**, and coraine is faster on it than
  on 8.2 - same build, same machine, ABBA ([Performance](doc/performance.md#mongodb-90-against-82)):
  - queries **+24-27 %** (`limit=20`: 16 587 -> 20 888 requests/s; `limit=100`, a store of 300 000 entities alike)
  - batch create **+31 %**, PATCH on one connection **+23 %**, retrieve, PATCH, create, merge, delete +6-9 %
  - the history (`--troe mongoc`): writes **+25 %** (14 017 -> 17 469 instances/s), reads 8-19 % faster, modifying
    or deleting an instance 19 % faster
  - nothing slower: `limit=1` queries and PATCH with 10 subscriptions unchanged; memory and disk use the same
- `--troe mongoc`: a timepoint query (`/temporal/timepoint/entities?type=...`) rebuilds only the entities its page
  needs. The types asked for go to MongoDB, so an entity of another type is not rebuilt at all; the others are
  rebuilt at the time asked for, in order, until the page is full (offset + limit, and one more to know whether
  there is a next page). Before, every entity of the history was rebuilt for every page. A count
  (`count=true`), a `georel=near` and a distance order still rebuild every candidate.

### Changed behaviour

- An index made in the database on one attribute's `v_number` or `v_text` serves the orderings of that attribute,
  and no longer an `==`, which also needs the attribute's array rows indexed (the form is in
  [TimescaleDB (the history)](doc/installation.md#timescaledb-the-history)). Without that index, the `==` is
  checked on every entity, which is slower but no longer misses an entity whose value is an array.
- `--troe mongoc` keeps an instance's value by its kind: a number in `vn`, a string in `vs`, anything else in
  `v`, with an array also marked `va: true`. MongoDB refuses to index a time-series field that holds an array,
  and once such an index exists it refuses every array written to that field, which loses that instance; `vn`
  and `vs` never hold one. An index made in the database on a field that may hold an array is reported in the
  log when a tenant's history is opened. (`--troe mongoc` is not in a release yet: no history to convert.)
- `coraine-build --pgo` and `--tune` take `--http-server builtin`. The training runs the broker the build made,
  on corHttp. Only `both` is refused: its training runs one server, so the other would be compiled as code that
  never ran.
- A TRoE with the timepoint retrieve and not the query serves the retrieve. Before, it needed both for either.
  The query resources' 422 now names "entities at a point in time".
- `--troe mongoc`: after a MongoDB server restart, each series written goes on in a new bucket instead of its
  open one (without `meta_1_t_1` MongoDB cannot reopen it): 5 000 -> 10 000 buckets in the measured case, the
  same read time ([Performance](doc/performance.md#the-mongodb-historys-two-indexes-of-the-attributes)).
- `--troe mongoc`: in a history made from now on, `t` is the instance's observedAt (its modifiedAt when it has none
  or is a deletion), and a deletion keeps no observedAt. A history made before keeps `t` as the modifiedAt, and is
  read as such; the database's `metadata` says which (`{_id: "layout", v: 2}`, none: the earlier one). A window on
  the modifiedAt is no longer bounded on `t` in a new history - it reads every bucket of the series.
- MongoDB 9.0 replaces 8.2 everywhere the stack names a MongoDB: the docker-compose files, the Docker Hub
  instructions, CI, the nightly and the pre-release jobs. 8.2 is a minor release, out of support since
  2026-07-31; 9.0 is supported until 2031-10-31. 8.2 still works.

### Fixed

- A type selection with an unclosed `(` (`?type=(Building;Vehicle`) crashed the broker or answered `200 []`;
  a misplaced `(` or `)` was taken as part of a type name. Both are now 400 BadRequestData.
- An empty `entities[].type` in a subscription or a query body is 400 BadRequestData - it was accepted.
- A query body's `entities[].type` expression (`"(A;B)|C"`) is expanded type by type, with the request's
  `@context` - it was expanded as one name and matched nothing.
- A batch upsert or update wrote a temporal-history instance for the entity's `type`, as if it were an
  Attribute.
- The MongoDB driver's own debug lines no longer reach the broker's stderr - a MongoDB server that could not
  be reached at start printed them after the broker's exit line. The driver's errors and warnings are the
  broker's `E` and `W` log lines.
- Temporal `q` on `--troe timescale` follows TS 104-175 § 7.2.3.3 / § 7.2.3.4, as the other stores do: an array
  value matches `==` (a value, a range, a list) by an element, and `~=` by a string element; `!=` holds for a value
  of another type (`q=s!=10` takes `s` = `"50"`); a Relationship's object answers `==` and `!=` only. Before, an
  array matched nothing, and `!=` skipped values of another type.
- Temporal `q`: a deleted attribute's instance has no value, so no comparison matches it (`q=s>"e"` selected an
  entity by its deletion, which is rendered as `"urn:ngsi-ld:null"`): `--troe corDB` (corDB#57) and
  `--troe mongoc`, as `--troe timescale` already did.
- The release build compiles again. At `-O2`, gcc's `-Wformat-truncation` (an error with `-Werror`) caught
  fixed buffers in the timescale `q` translator and in the `--troe mongoc` index statistics. The `q`
  translator now sizes each piece of its SQL from its parts, so a long attribute path or pattern can never
  be cut off into broken SQL.
- A temporal query with `format=aggregatedValues` and `datasetId` answered each entity without its aggregated
  attributes whenever the history store aggregated them (`--troe timescale`, now also `mongoc`). The response's
  datasetId filter, meant for stored entities, dropped them.
- `--database mongoc` on MongoDB 9: a GeoProperty that MongoDB's geo index refuses (a degenerate or self-intersecting
  polygon, or another type written under a geo-indexed Attribute name) answered 500 instead of 400 / 409. MongoDB 9
  words the refusal "Could not extract geo keys" (8.x: "Can't extract geo keys"); both are recognised.
- `null` inside a user `@context` (JSON-LD 1.1): a term that is null or has a null `@id` is decoupled from any IRI
  - never `@vocab`-expanded, and a member or entity type named by it is dropped, as JSON-LD expansion does. Was:
  stored under the bare short name. A null in an array of contexts clears the contexts before it - was: the whole
  user context ignored. `@base`, `@language`, `@direction` are no longer taken for terms. A term, `@id`, `@type`
  or `@vocab` that is a number, boolean or array is a 400 (was: the term mapped to itself).
- **The Debian packages and the MongoDB history.** `troe/temporal/mongoc.so` (`--troe mongoc`) links the
  bundled mongo-c driver like the current-state store, but only the store was pointed at it
  (`/opt/seamware/lib`): the package's install test failed with "a library is not found". Every plugin that
  links the driver gets its RUNPATH now, found by what it links, and the package build checks each one.

### Documentation

- `--troe mongoc`'s `q` pre-filter and value indexes, measured: the pre-filter halves a temporal query's time.
  An index narrows the pre-filter when an entity's values stay in a narrow range (5.7 -> 1.9 ms) and costs 6-8 %
  of the request when each entity's values cover the whole range ([Performance](doc/performance.md)).
- The image's bridges (`aas`, `ckan`), `coraine-build --bridges`' values and default (`mqtt,modbus,cep`), the
  image tag of a merge after a release (`<release>-post-<date>-<sha>`), and the MongoDB history on the roadmap.
- Where `format=aggregatedValues` is computed, and when, for `--troe timescale` and `--troe mongoc`.
- `--troe mongoc`: the two indexes of the history's attributes, measured. `meta_1_t_1`, which MongoDB adds
  itself, is used by no read and costs 18-39 % of MongoDB's insert time; MongoDB reopens buckets with it, and
  without it a restart starts a new bucket per series ([Performance](doc/performance.md#the-mongodb-historys-two-indexes-of-the-attributes)).
- The time field `t` of the history's attribute documents is the instance's modifiedAt. The documentation
  said observedAt.
- `--troe mongoc`: the ETSI test purposes of the temporal API give the same result on it as on corDB's history:
  184 of 185, the one failing on both a deviation ([MongoDB history](doc/installation.md#mongodb-history---troe-mongoc)).
- The conformance paragraph names the two ETSI test purposes coraine fails on purpose (a 404 expected for an
  existing entity that has none of the attributes asked for). The three scope ones it named pass since
  `DELETE .../attrs/scope` removes the scope again; they are off `test/etsi/deviations.txt` too.
- Performance: the MongoDB history's reads by its time index (#665) measured - an hour's window on the observedAt
  2.7 times as fast (3 buckets read instead of 1 061), a day's page of a type 2 times, Modify Attribute instance in
  half the time - and the bucket span: write rate, buckets, size and buckets read for `seconds`, `minutes`, `hours`
  and a 7-day span.
- Roadmap, medium term: HTTP/3 (QUIC) - where it pays (lossy and mobile links), how far it reaches today (the
  edge: a proxy in front speaks HTTP/3 outside and HTTP/1.1 to the broker), after HTTP/2.
- HTTP/2 and HTTP/3 (`doc/http-versions.md`): where coraine stands (HTTP/1.1; TLS on the libmicrohttpd server only),
  what each would bring, what a proxy in front gives today, and what building them takes. Roadmap, medium term:
  HTTP/2, before HTTP/3.
- Installation, MongoDB server: MongoDB 8.0 and Linux 6.19+ as a warning of its own - which 8.0 releases crash,
  which refuse to start and on which kernels, and that a host's kernel upgrade can stop a running `mongo:8.0`.
- Performance: the timepoint query of a type on `--troe mongoc`, before and after it rebuilt only its page - a page
  of 20 of 1 000 entities 2 662 -> 19 ms (MongoDB 9.0.8), and what a dense series still costs (139 ms an entity).
- Performance measured again for 0.9.0, on MongoDB 9.0: start-up, every `perfRun.sh` scenario on all four builds, the
  writes and batching, the three-broker chain, core scaling, the cores a deployment needs with `mongoc` (now measured,
  the broker's and mongod's CPU per scenario) and how many mongod needs (two for writes, from four), and the eight-core
  tables with Orion-LD. The tables they replace are in the history. `perfRun.sh`: `PERF_CPU_LOG` and
  `PERF_CPU_CONTAINER` log those CPU figures.

---

## 0.8.0 — 2026-11-27

The NGSI-LD API over HTTPS, and both HTTP servers in one broker: with the built-in one an idle broker is
8 MiB resident and answers its first request 3.4-4.5 ms after it is started. AssetChannels and the AAS bridge (a prototype),
coraine as another broker's Service Executor, corCep's rule engine inside the broker (the `coraine-cep`
package), EntityMaps on the temporal API and on a retrieve by id, ordering by distance from any geometry,
the recent log through the admin API, and a log file kept in bounds. Changes of behaviour to check before
upgrading: `-fg` is refused, as announced; a retrieve by id answers 200 for an existing entity whatever
`attrs` leaves; `orderBy` without `local=true` is 400 (`--orderDistributed` allows it); creating a Snapshot
answers 202, a HEAD on an EntityMap 201; a batch's `@context` error is that entity's (207); `[*]` in q
matches a LanguageProperty only; ProblemDetails titles say what failed; a 404 is logged as a warning; ended
Service Executions are kept an hour. And 56 fixes.

### New

- `coraine --https --key <file> --cert <file>`: the NGSI-LD API over HTTPS (TLS), on its `--port` - the
  server's private key and certificate are PEM files, read at start; the default `--httpEndpoint` then
  begins with `https://`. libmicrohttpd does the TLS: a build with the built-in HTTP server refuses
  `--https`.
  ([Command-line options](doc/options.md#--https))
- `GET`, `HEAD` and `POST /ngsi-ld/v1/temporal/entityMaps` - Create EntityMap for Query Temporal Evolution of
  Entities (TS 104-176 § 11.3, TS 104-175 § 14.6): the ids of the entities a temporal query selects, frozen
  in an EntityMap, with the maps of the Context Sources whose registrations list
  `createEntityMapQueryTemporal`. 201, the map and `NGSILD-EntityMap`, as `GET /entityMaps` answers.
  ([EntityMaps](doc/installation.md#the-entitymap-of-a-temporal-query))
- Query Temporal Evolution of Entities with an EntityMap (TS 104-176 table 8.2.3.1-1): `entityMap=true` on
  `GET /temporal/entities` and `POST /temporal/entityOperations/query` makes a map and answers its first page;
  `entityMap=<id>` (or the `NGSILD-EntityMap` request header) answers a page of a map - each entity's history
  from where the map says it is, a Context Source's by the registration the map recorded, in the map's time
  window and with its filters. A map made by `/temporal/entityMaps` is paged the same way.
  ([EntityMaps](doc/installation.md#the-entitymap-of-a-temporal-query))
- q takes a DateTime with or without quotes. TS 104-175 § 7.2.3 is unclear on quotes, and a quoted
  `q=p.observedAt>"2021-01-01T00:00:00Z"` compared as a string, matching nothing. A quoted full DateTime is now
  compared by time against a value stored as a time (`observedAt`, `createdAt`, `modifiedAt`), and as a string
  against a string, as before. Date and Time values (no `T`) stay strings. Entity queries on mongoc, corDB and
  ramDB, and subscriptions; TRoE's `observedAt` already did.
- Service Execution: coraine as another broker's Service Executor - `POST /ngsi-ld/ex/v1/executor/{serviceName}` and `DELETE /ngsi-ld/ex/v1/executor/{serviceName}/{id}` take the requests a broker sends an HTTP executor; the service is executed as an invocation on coraine's own entity, and an asynchronous execution's every change is reported to the broker that asked with `PATCH <reportTo>/ngsi-ld/v1/services/{id}` (`?reportTo=` in the endpoint). Two coraines chain their services this way (doc/service-execution.md, "Another broker as the executor").
- Service Execution: a registration's endpoint may be `cor://` - the executor's requests over the cor:// transport; and an execution's `notification.endpoint` may be `cor://`.
- A third Debian package, `coraine-cep`: corCep's rules engine as the bridge plugin `cep.so`
  (`coraine --bridges cep`). It is built with the broker of the same version, and `coraine` depends on exactly
  that version, so `apt install coraine` brings it. `coraine-build` builds the CEP bridge by default
  (`--bridges mqtt,modbus,cep`).
  ([Installation](doc/installation.md#install-with-apt))
- `--reservedTenants`: tenants kept apart from the data - corCep's rules tenant is one. Reached with
  `NGSILD-Tenant` as any other tenant, but stored in a database of its own (mongoc `<dbName>_r-<tenant>`,
  corDB `_r-<tenant>`), so the rules never show in an ordinary tenant's queries, `/types` or `/attributes`;
  not listed by `GET /admin/tenants`. Found again at start by its database. A name whose ordinary tenant
  already has data stays ordinary, with a warning - ordinary data always wins, and the broker always starts.
  ([Command-line options](doc/options.md#--reservedtenants))
- Plugins can reserve a tenant themselves (`tenantReserve`) and visit the data tenants - the default one and
  every ordinary tenant, the reserved ones left out (`tenantDataVisit`): corCep's `cep.so` runs its rules in
  each of them.
- `GET /admin/log/lines` - the broker's recent log through the admin API, whatever `--logTo` is (stdout in a
  container or under systemd included): the last lines, by type (`types=EW`), by text (`match=`), since a
  time (`since=`), each with its UTC time first. The broker keeps them in memory, `--logLines` KiB (256 by
  default; 0: none). Feature switch `COR_FEATURE_LOG_LINES`. Needs corLog#12.
- Retrieve Attribute (`GET /ngsi-ld/v1/entities/{id}/attrs/{attr}`) takes `join` and `joinLevel` (TS 104 176
  § 7.5.3.1): with `join=inline` a Relationship comes back with its linked entity nested as `entity`, down to
  `joinLevel` (1 by default). `join=@none` leaves it as it is, and `join=flat` is a 400 BadRequestData - an
  attribute has no flat form. Before, both parameters were refused as unknown.
- `coraine-build --bridges aas` builds the AAS bridge (`aas.so`, [corAasBridge](https://github.com/SEAMWARE-cor/corAasBridge) -
  a prototype): an Asset Administration Shell server's shells and submodels as AssetChannels. It needs
  OpenSSL's headers (libssl-dev); `--list-bridges` says so where they are missing. The source tarball carries it.
  ([AAS](doc/aas.md))
- `coraine-build --source <clones>` needs only the bridge clones `--bridges` names: a broker built without dds
  needs no `corDdsBridge` clone, nor `corCkanBridge`, `corOpcuaBridge`, `corAasBridge` or `corCep` when those
  are not built. `docker/vendor-libs.sh` exports the bridge repositories `VENDOR_BRIDGES` lists (unset: all
  seven - the image is unchanged); corLibs' makefile builds the bridge directories that are there.
- `docker/vendor-libs.sh --list` prints the repositories it would export (with `VENDOR_BRIDGES`), and
  `coraine-build --list-bridges --json` names each bridge's `repository` - what c³'s Compile checks a directory
  of clones against before a build.
- An AssetChannel's operations are services: each operation of the model (an AAS Operation) becomes a Service
  Registration of the entity it is in - `serviceName` its name, its input and output variables the
  `inputSchema` and `outputSchema` (an `xs:*` type a JSON type, a bounded integer its range), the endpoint the
  bridge gives - so `POST /ngsi-ld/v1/entities/{id}/services/{name}` invokes it. A new model creates, replaces
  and deletes them as its operations come, change and go; an AssetChannel configured away loses them; a
  client's own registration is never touched. `COR_FEATURE_ASSET_CHANNEL_SERVICES`.
  ([AssetChannels § 4](doc/asset-channels.md#4-operations-and-methods-service-execution))
- An AssetChannel operation's array variable (`"array": true` - an OPC UA method's array argument) is an array
  in its Service Registration's schema, `{ "type": "array", "items": ... }`, and a variable without a
  `valueType` takes any value - the input of an OPC UA method with an array argument is checked as the method
  takes it. ([AssetChannels § 4](doc/asset-channels.md#4-operations-and-methods-service-execution))
- `coraine-build --image <name>`: the build as a container image too - this distribution's base image, the packages
  of the libraries it links (the ones built from source copied), laid out as the published image (`/usr/local/bin`,
  `/opt/seamware`, `coraine-start`, `coraine-health`), so it runs where the published one does. 67 MiB with the
  default bridges on Ubuntu 26.04. docker or podman (`CONTAINER_ENGINE`); checked before anything is compiled.
- `coraine-build --ref <repo>=<ref>` (with `--source <dir>`): another branch, tag or commit of one clone goes
  into the build - once per repository, e.g. `--ref coraine=origin/main --ref corNgsild=feat/x`. Checked before
  anything is exported; MANIFEST.txt names each ref; `--list-features` and `--list-bridges` read the refs too.
- Build switches for the temporal history: `COR_FEATURE_TROE_CORDB` (corDB's own history, `--troe corDB`) and `COR_FEATURE_TROE_TIMESCALE` (`timescale.so`), both on by default - `coraine-build --features TROE_CORDB=OFF,TROE_TIMESCALE=OFF` builds a broker that keeps no history of its own (`--troe none`), for a deployment that keeps it elsewhere by subscription (QuantumLeap, Cygnus, Kafnus). A broker built without one does not offer it as a `--troe` value.
- Ordering by distance from any reference geometry: `orderGeometry=LineString`, `Polygon`, `MultiPoint`,
  `MultiLineString`, `MultiPolygon` beside `Point` (TS 104-175 § 7.6.2). An entity's `geoDistance` is the
  shortest distance between the reference and its GeoProperty - 0 when they meet.
- EntityMaps on Retrieve Entity, Retrieve Attribute and Retrieve Attribute value (TS 104-175 § 10.4.2.4,
  TS 104-176 tables 7.3.3.1-1, 7.5.3.1-1, 7.6.3.1-1). `?entityMap=true` makes a map of the entity, with the
  sources that answered with it, and answers 201 with the map in `NGSILD-EntityMap`. The `NGSILD-EntityMap`
  request header names a map to use: only the registrations its entry for the entity names are asked, each
  sent its own map (the linked map) in `NGSILD-EntityMap`, and the maps the sources used become the map's
  linked maps; 200, the map in `NGSILD-EntityMap`. A named map that is gone is made anew: 201.
- `entityMapLifetime` (an ISO 8601 duration) on Query Entities, Query Temporal Evolution of Entities and the
  three retrievals above, and in the Query of `POST /entityOperations/query` and
  `POST /temporal/entityOperations/query`: the lifetime of the map `entityMap=true` (`createEntityMap`) makes.
  Without it a map lives 5 minutes, as before.
- `--orderDistributed` (`CORAINE_ORDERDISTRIBUTED`): accepts `orderBy` without `local=true`, and orders the merged
  local and Context Source matches - what coraine did by default before.
  ([--orderDistributed](doc/options.md#--orderdistributed))
- **Both HTTP servers in one broker**: `cmake -DCOR_HTTP_SERVER=both` (`coraine-build --http-server both`) builds a
  broker with libmicrohttpd and the built-in server, and `--httpServer mhd|builtin` (`CORAINE_HTTPSERVER`) picks the
  one it runs - libmicrohttpd by default. `coraine -V` and `GET /build` say the one running (`httpServer`) and the ones
  built (`httpServers`). A server the broker is not built with, and `--https` or `--policyApiPort` on the built-in
  server, stop the start ([The HTTP server](doc/installation.md#the-http-server)).
- **`coraine-build --list-http-servers [--json]`**: the `--http-server` values the source can build.
- `COR_FEATURE_CORDB` (`make release COR_WITH_CORDB=0`, `coraine-build --features CORDB=OFF`): a broker without
  corDB - the corDB repository is not built (`corDB.so`, `ramDB.so`, the TRoE `ramDB.so`), `TROE_CORDB` is off
  with it (`--list-features --json`: `"requires": ["CORDB"]`). A build with neither `MONGOC` nor `CORDB` is
  refused. `--pgo` / `--tune` refuse `CORDB=OFF` (their training runs corDB).
- `--database` defaults to `corDB` in a broker built without mongoc (`MONGOC=OFF`); `coraine-import` the same.
- `coraine-build --image-file`: `--image`'s image saved as `<dir>/image.tar.gz` too (gzipped `docker save`, the
  name inside), for a machine without a registry - `docker load -i image.tar.gz` or `podman load -i`.
- `coraine -V` prints a sixth line, `plugins:`: the plugins the broker would find in its plugin directory and
  take, per kind, as its options name them - `db= troe= api= auth= bridges= transports=`. `GET /build` says the
  same of a running broker in `plugins.found`.
- AssetChannels: a reference to a node of another AssetChannel's model is a Relationship to the entity that
  node is or is in - an AAS ReferenceElement to a shell, a submodel or an element that another AssetChannel
  reads. A reference to a node in an entity (an AAS element), in its own model or another's, is a
  Relationship to that entity with a `targetNode` sub-Property, the node's id; several of one name a
  ListRelationship, `targetNode` a ListProperty, one per object. When another AssetChannel's next model changes
  what such a reference becomes (the node now there, moved, or gone), the AssetChannel with the reference is
  mapped and written again. Before, all of these were Properties, the target's id.
- The coraine image carries the AAS and CKAN bridges, `aas.so` and `ckan.so` (`--bridges aas`, `--bridges ckan`).
  The image build loads both once and fails if one is missing or does not load. The OPC UA bridge is not in
  the image: it links open62541. ([docker/README.md](docker/README.md))
- The coraine image can carry the OPC UA bridge, `opcua.so` (`--bridges opcua`): built with `OPCUA=on`
  (`make docker OPCUA=on`, `--build-arg OPCUA=on`), and only then - it brings open62541 (the image 12 MB bigger, with
  mbedTLS). The image build loads it once and fails if it does not load. ([docker/README.md](docker/README.md))
- The log file kept in bounds ([doc/log-file.md](doc/log-file.md)): when the disk holding `<logDir>/coraine.log` is
  full to `--logTrimAt` percent (90), the broker trims the file - repeated warnings and errors merged into one line
  `(<n> times, <first> - <last>)`, then the oldest lines of least importance dropped (traces, verbose, FIXME, info,
  warnings - never errors, nor the newest `--logTrimKeep` lines) until the disk is under `--logTrimTo` percent (85)
  or the log at half its size. What goes is kept gzipped for `--logTrimKeepFor` seconds (a day). Over the admin API:
  `POST /admin/log/trim` (trim now), `GET /admin/log/trimmed` and `GET`/`DELETE /admin/log/trimmed/{name}` (the kept
  files, Range supported), the limits in `GET /admin/log` and changed with `PUT /admin/log?trimAt=&trimTo=&trimKeep=&trimKeepFor=`.
  Each trim says what it did in an `I:` line starting `Log trimmed`, written whatever the log level.
  Compiled in with `COR_FEATURE_LOG_TRIM` (on); the broker now links zlib.

### Faster

- With the built-in HTTP server, coraine answers its first request 3.4-4.5 ms after it is started, from
  6.3-8.0 ms: the connection pool's slots are set up on first use, and the port opens only once the server
  can answer. Throughput is unchanged.
  ([Start-up](doc/performance.md#start-up))
- Service Execution keeps its pace: with an id index in corDB's document store (corDB#52) and a bounded store,
  58 800 services/s and 42 400 actions/s (with progress) on one core, the loopback executor, TRoE on - it was
  2 840 and 1 600, falling as executions piled up, and every 5 s the broker stalled for up to 0.8 s to sweep
  all of them. ([Performance](doc/performance.md#service-execution))

### Less memory

- With the built-in HTTP server, an idle coraine is 8.0 MiB resident, from 16.1 MiB: a connection slot
  becomes resident when a connection first uses it. Memory follows the most connections ever open at once.
  ([RAM](doc/performance.md#ram))

### Changed behaviour

- `POST /ngsi-ld/v1/snapshots` and `POST /ngsi-ld/v1/snapshots/{snapshotId}/clone` answer `202 Accepted`,
  as TS 104 176 § 13.2.3.1 and § 13.4.3.1 say - they answered `201 Created`. The `Location` header is
  unchanged.
  ([Command-line options](doc/options.md#--asyncsnapshot))
- A batch entity breaking the `@context` / Content-Type rule (TS 104 176 § 6.2.4) - no `@context` under
  `application/ld+json`, one under `application/json` - is that entity's BadRequestData in the batch's
  `errors[]` (207), and the other entities are processed. Was a 400 for the whole request. Decided at the ETSI
  NGSI-LD API call of 2026-11-10 (ETSI suite 003_06_01, 003_08_01). corNgsild#122.
- A q term with `[*]` (no natural language specified) matches a LanguageProperty only, as decided in the ETSI
  NGSI-LD API call of 2026-11-10. On a Property whose value is a JSON object, `description[*]=="pain"` used to
  match through the object's keys. Now `[*]` there does not resolve: `!description[*]` matches, and every other
  term does not. This holds for the entity query on mongoc and corDB, and for subscriptions.
- A HEAD on `/ngsi-ld/v1/entityMaps` or `/ngsi-ld/v1/temporal/entityMaps` creates an EntityMap as the GET
  does, and now answers 201 with the `NGSILD-EntityMap` header and no body. It used to answer 204. Decided in
  the ETSI NGSI-LD API call of 2026-11-10.
- Ended Service Executions are kept an hour, not 24, and at most 1000 per tenant - the oldest to end goes
  first; a combined or grouped execution counts as one and goes with its children. `--executionRetention`
  and `--executionMaxEnded` set them. ([Command-line options](doc/options.md#service-execution))
- Purge Snapshots (`DELETE /snapshots?q=...`) whose q matches no Snapshot answers 404 ResourceNotFound
  (TS 104-176 table 13.2.3.2-2); it answered 204.
- A request that makes an EntityMap in place of one that is gone (the `NGSILD-EntityMap` request header, or
  a page link's `entityMap=<id>`, naming an expired or deleted map) answers 201, as TS 104-176 table
  7.2.3.1-2 gives for a map "(re)created"; it answered 200.
- Query Temporal Evolution of Entities with `?entityMap=true` (GET, and `POST /temporal/entityOperations/query`)
  answers 201 (TS 104-176 table 8.2.3.1-2); it answered 200.
- `orderBy` on a query without `local=true` is 400 BadRequestData, title "Ordering outside the local scope"
  (TS 104-175 § 10.4.3.4, § 11.3.3.4): Query Entities and Query Temporal Evolution of Entities, GET and POST.
  A query on a Snapshot (`NGSILD-Snapshot`) forwards nothing and is ordered as before.
  ([Ordering and the local scope](doc/installation.md#ordering-and-the-local-scope))
- A ProblemDetails `title` now says what failed instead of repeating the HTTP status phrase: "Entity not
  found", "Snapshot not found", "Inside an exclusive registration", "Operation not supported by the
  registration", "Forward failed", "Not supported by the database", ... (about 200 sites; TS 104-175
  § 8.3.3 asks for "a short string summarizing the error"). `type`, `status` and `detail` are unchanged.
  An `about:blank` error (the policy API, authentication) keeps the status phrase, as RFC 9457 § 4.2.1
  asks, and so does a coraine type that names the phrase itself (MethodNotAllowed, NotImplemented).
- `orderBy` on strings without ICU (the default build) follows the root collation (TS 104-175 § 7.6.2.1)
  instead of an ASCII approximation: letters with accents sort beside their base letter (`äpple` beside
  `apple`), punctuation before digits, case only breaks ties. `collation=` now works without ICU for `sv`,
  `de-u-co-phonebk` and the numeric key `-u-kn` (`item2` < `item10`); any other tag is the root order. The
  order is ICU 78's for every Latin-1 and Latin Extended-A letter; other scripts sort after Latin, by code
  point. An ICU build (`make COR_WITH_ICU=1`) still uses ICU.
- AssetChannels: an attribute name's first word is lower-case with a leading acronym whole - `URIOfTheProduct`
  is `uriOfTheProduct`, `AASReference` `aasReference`, `PLC` `plc` (was `uRIOfTheProduct`, `aASReference`,
  `pLC`). Names that start with one capital are as they were.
- AssetChannels: a model in which two entity nodes have the same id (an AAS shell and a submodel given one id)
  is refused - nothing written, the AssetChannel dormant with the id in `statusReason`, `samplesRefused`
  counting it - and taken again with the source's next model of distinct ids. Before, the two were written as
  one entity of both types.
- A retrieve by id - `GET /entities/{id}` and `GET /temporal/entities/{id}` - answers 200 for an existing entity
  whatever `attrs`, `datasetId` and the time range leave: `attrs` is a projection, the Entity ID selects the entity
  (ts-104-175!42, ts-104-176!20). The entity with none of the attributes: `{ id, type }`; on the temporal API also
  each requested attribute the entity has, without instances - `[]`, or `{ "type", "values": [] }` (temporalValues),
  `{ "type", "<method>": [] }` (aggregatedValues). Was 404 ResourceNotFound. An entity the store (or, on the temporal
  API, the temporal database) does not have is still 404.
- A 404 answer is logged as a warning (`W:`), not an error (`E:`) - an entity, subscription or resource that is not
  there is an answer, not a failure. Unknown resources (`GET /ngsi-ld/v1/ws` without the WebSocket transport) too.
  `GET /admin/log/lines?types=E` no longer lists them; `types=W` does. Other 4xx answers are still `E:`.
- `-fg` / `--foreground` is removed, as announced: a broker started with it, or with `CORAINE_FOREGROUND=true`,
  does not start - it says why on stderr and exits with 1. The broker runs in the foreground by default, and
  `--daemon` detaches it. Through 0.7.x the option did nothing but write a warning line.

### Fixed

- A functional-test shard in CI that hangs is stopped by a limit of its own (25 minutes), under the job's,
  so the job still keeps the test outputs and logs, and records which test was running and what was still
  alive. At the job's limit GitHub ended the job before any of that ran, and the log was lost.
- `GET /entities/{id}/attrs/{attrId}/value` (the value only Attribute fragment): a JSON object value, and an
  object inside an array value, came back with its member names expanded
  (`"https://uri.etsi.org/ngsi-ld/default-context/streetAddress"`); they are compacted with the request's
  `@context`, as in `GET .../attrs/{attrId}`. `?lang` was ignored - a LanguageProperty gave its whole languageMap;
  it now gives the string in that language (§ 7.2.7). And the response had no Link header: a value only fragment
  cannot hold an `@context`, so it is in the Link header (TS 104-175 § 5.4.2). Found by the ETSI suite's 062_02.
- A ListRelationship follows TS 104-175 § 5.2.6.4.9: an `objectList` item is accepted as a URI or as
  `{"object": <URI>}`, and the normalized output (an entity, an attribute, a temporal evolution, a notification)
  gives every item as `{"object": <URI>}`, `previousObjectList` included. Concise and simplified keep the URIs.
  An `objectList` of `{"object": <URI>}` items was refused with 400.
- `["urn:ngsi-ld:null"]` as a `valueList` or an `objectList` is the NGSI-LD Null: the core `@context` declares both
  `"@container": "@list"`, so it deletes the attribute in an update, and is refused in a create. A notification
  gives a deleted ListProperty or ListRelationship as `["urn:ngsi-ld:null"]`.
- Linked entity retrieval (`join=inline`, `join=flat`, in a query and in a notification) follows a
  ListRelationship's targets: inline adds them as `entityList`, simplified gives the attribute as those entities.
- q on an attribute's members follows TS 104-175 § 7.2.3: `name.valueType`, `rel.objectType` and
  `temp.unitCode` compare the member itself. Only their existence test used to match.
- `valueType`, `objectType`, `vocab` and `previousVocab` values are expanded as the core `@context` says: a
  core term gets its IRI (`langString` is stored as `http://www.w3.org/1999/02/22-rdf-syntax-ns#langString`),
  and a q value on `valueType` or `objectType` is expanded the same way, so the short form and the IRI are
  one query. Responses still show the short form.
- An IRI expanded through a prefix of the request's `@context` (`ex:attr` with `"ex": "http://example.org/types/"`)
  is compacted back to that compact IRI when the response's `@context` has the prefix - an entity type, an
  attribute name, a `valueType` or `objectType` value. It was given as the full IRI. The core `@context`'s own
  prefixes are not used this way: an error type stays its IRI.
- Discovery (`/types`, `/types/{type}`, `/attributes`, `/attributes/{attrId}`) is never forwarded to an auxiliary
  Context Source: TS 104-175 § 4.3.6 limits auxiliary operations to context information consumption. A registration
  without `operations` was forwarded to. The types and attributes it declares are still listed.
- `DELETE /entities/{id}/attrs/scope` removes the scope again, with a `deletedAt` in the temporal history
  (TS 104-175 § 10.2.7.4: "If the target Attribute is scope, remove the scope Attribute from the target
  Entity"). 0.7.0 refused it with 400 BadRequestData. A term of the request's `@context` for `ngsi-ld:scope`
  works the same. `PATCH`, `PUT` and `PUT .../value` on `.../attrs/scope` still answer 400 (§ 10.2.5.4,
  § 10.2.6.4, § 10.2.11.4), and `DELETE .../attrs/id` and `.../attrs/type` still answer 400.
- Simplified temporal representation (`options=temporalValues`): a deleted ListProperty or ListRelationship
  gives `["urn:ngsi-ld:null"]` as the list of its `valueLists` / `objectLists` pair, as TS 104-175 § 5.3.2.6
  requires an array there. Before, it gave the bare string `"urn:ngsi-ld:null"`.
- A query forwarded to a Context Source asks only for what the source's registration covers
  (TS 104-175 § 4.3.6.2). Each element of the registration's `information[]` and each element of its
  `entities[]` is a part of its own: the forward carries the part's types, its ids or `idPattern`, and the
  attributes of that `information[]` element as `pick`. A registration whose parts differ gets one forward
  per part. Before, the client's whole type list went to every source, so a query for
  `type=OffStreetParking,Vehicle` returned the Vehicles of a source registered for OffStreetParking only;
  the attributes of the first matching `information[]` element (or of all of them, with split entities)
  went with every type; client ids outside the registration were passed on; and an auxiliary registration
  was asked for types it does not have. A client `id` list is narrowed to the registration's ids, and to
  the ids its `idPattern` matches; a client `idPattern` is applied to the answer.
- A forwarded write carries only what the registration part it goes to covers (TS 104-175 § 4.3.6.2). Each
  element of a registration's `information[]`, with each element of its `entities[]`, is a part of its own:
  an attribute reaches a source only through a part whose `entities[]` cover the entity - its type when the
  request gives one, its `id`, or its `idPattern` - and whose attributes include the attribute. Before, the
  type of a part was never checked (a Bus created with `a` and `b` sent `a` to a source registered for
  `a` of Cars only), batch upsert, update and merge handed every part's attributes to any entity the
  registration matched (`a`, pinned to `urn:T:A`, went with `urn:T:B`), and batch create took any part with an
  `idPattern` without matching it. A write that does not say the
  entity's type (`PATCH`/`PUT`/`DELETE .../attrs/{attr}`, `POST .../attrs`, a `PATCH` without `type`) takes it
  from the local copy - read only when a registration matched; without a local copy the type is not checked.
- With `--high-availability mongo`, a subscription created on a broker could end up in that broker's cache
  twice, and notify twice: the create writes the subscription to the database and then adds it to the cache,
  and the change event of that very write, applied by the broker's own HA sync in between, had already added
  it. About one create in 300, more on a slower machine (seen on arm64, `ha_ws_run_gone`). A create now
  replaces a cached copy of the same id, under the same lock hold - entity subscriptions, subscriptions to
  registrations and periodic subscriptions (corNgsild `ldPernotCacheItemAdd`) alike. Registrations were not
  affected: their create holds the cache lock across the database write.
- A Snapshot whose `id` is not a URI is not created (400 BadRequestData), nor a clone whose `id` is not
  one; `GET`, `PATCH`, `DELETE` and `clone` on `/ngsi-ld/v1/snapshots/{snapshotId}` with an id that is not
  a URI answer 400 - they created it, or answered 404.
- A Snapshot with a `temporalQ` in a Query of `snapshotQueries`, or a Query of `snapshotTemporalQueries`
  without one, is not created (400 BadRequestData, TS 104 175 § 5.2.6.5.4) - it was.
- A distributed Query Temporal Evolution of Entities sent as a POST (`/temporal/entityOperations/query`)
  reaches the Context Sources with its query: the entities, `temporalQ`, `attrs`, `q` and the geo-query
  of the body. Before, only the URL's parameters were forwarded, a source got none of the body's - and
  answered nothing, so the response held the local entities only.
- A CORS preflight (`OPTIONS`) of a URL with a query is answered (204, with the CORS headers): it was
  refused 400 "Unknown/unsupported URL parameter", and a browser never sent the request - a batch upsert
  with `?options=replace`, a `GET` with `?type=...` and a non-simple header. A preflight checks no URL
  parameter; the request itself checks its own (corRest).
- A `[*]` query on mongoc answered 500 when an Entity of the queried type had no such Attribute
  (`$anyElementTrue's argument must be an array, but is null`).
- The release and PGO builds (`make release`, `make pgo` - the published images) failed to compile the mongoc
  backend's `[*]` q code (`-Werror=format-truncation`): a buffer one suffix too small. The debug build did not
  warn. The images of #571's merge were not published.
- With an auth plugin (`--auth oidc`, `--auth fdsc`) and `--corsOrigin`, a browser's CORS preflight (`OPTIONS`
  with `Origin` and `Access-Control-Request-Method`) was a 401: a browser never sends credentials on a
  preflight, so no web app on another origin could reach the broker. A preflight is now answered without a
  token; the request itself still needs one. An `OPTIONS` that is no preflight is checked as before.
- A write to an entity that two write-back DataChannels' `id` templates both fit (two bridges each making
  `urn:ngsi-ld:Light:{@deviceId}`) goes to the DataChannel whose record made the entity - it went to the
  first that fits, whose bridge has no such device: 400.
  ([DataChannels](doc/bridge-channels.md#datachannels))
- A broker stopped with WebSocket connections open could crash on its way out (SIGSEGV): the HTTP server was
  stopped first, freeing the connections' handles, and each connection's thread then handed back a freed one.
  The connections are now closed first - the client gets a close frame `1001` (going away), which it did not
  before - and a WebSocket asked for during the stop is refused.
- mongoc: a list on a timestamp (`q=p.observedAt==2026-01-01T00:00:00Z,2026-09-01T00:00:00Z`, also
  `createdAt` / `modifiedAt`) matched nothing; a DateTime list item was compared as its text with the stored
  time.
- The deprecated `attrs` selects again on every page: an entity with one of the listed attributes was lost when
  it was not among the store's first page (20 by default) - the selection was made after the page was cut.
  `GET /entities?attrs=A` answered `[]` with `A` on the 25th entity, and `count=true` counted every entity
  of the page's query. The selection is now the store's (an existence test per attribute, in OR, with `q`),
  as `q=A`'s is. mongoc, corDB, ramDB.
- A context source registration subscription whose notification fails keeps its `status` (`active`, `paused`
  or `expired`, TS 104 175 § 5.2.6.5.2); the failure shows in `notification.status`, `"failed"`. A single GET
  answered the subscription's own `status` as `"failed"`, which is not one of its values; the list GET did not.
- A subscription whose notifications the auth plugin drops whole - its owner not kept, or no longer allowed
  (`--oidcOwnerMaxAge` run out, no read right, another tenant) - is said in the log: a warning naming the
  subscription, the reason and the remedy (a PATCH with a valid token), at most once an hour a subscription.
  Until now the drop was silent: no failure on the subscription, no log line.
- WebSocket: a client gone without a word - off the network, a proxy's stream dead - no longer keeps its
  connection and thread for good. A connection quiet for 30 s gets a ping; nothing from the client for three of
  them (90 s) closes it (1001). A browser answers pings by itself. The interval: `CORAINE_WS_PING` (seconds).
- A child of a combined or grouped execution cancelled because its parent ended (a cancel, a sequential
  child that failed) lost its parent: it was then deleted on its own, and could go before the parent did.
- Set Attribute Value (`PUT /entities/{entityId}/attrs/{attrId}/value`) takes `?datasetId`: the instance
  with that datasetId gets the value, keeping its own type, and the default instance is untouched. A
  datasetId the Attribute has no instance of is a 404 ResourceNotFound (TS 104-175 § 10.2.6.4). It was
  refused with 400 "Unknown/unsupported URL parameter" (ETSI test suite 063_04).
- Service Execution: once a service is executed over http(s):// or cor://, invoking a service (`POST /ngsi-ld/v1/entities/{id}/services/{name}`) no longer runs on the I/O thread that read it - it may wait for the network, and an executor that called back on that thread (an HTTP executor's PATCH report) waited for it until the call timed out. With bridge executors only, invocations still run inline.
- Service Execution: a cancel sent to an HTTP executor whose endpoint has a query puts the execution id in the path, before the query.
- `georel=near` with `count=true` counts what the query matches: `NGSILD-Results-Count` had neither the type nor
  `q` applied - every Entity near the point was counted, of any type. `type=Vehicle` near a point answered 15
  where 4 Vehicles were returned and 12 existed in all. The Entities returned were right. mongoc.
- A context source that answers a forwarded retrieve or query in plain JSON - no `Link` header, no
  `@context` in the body - is read in the `@context` the request was forwarded with, not the core context.
  Its attributes and type came back as `ngsi-ld:default-context/...` instead of the client's short names.
  A source registered with a `jsonldContext` (`contextSourceInfo`) is such a source.
- `?type` on the write operations of one Entity selects it: a type that names none of the Entity's types is a
  404 ResourceNotFound, as for an unknown id, and nothing is written. Set Attribute Value, Partial Attribute
  Update, Replace Attribute, Delete Attribute, Update Attributes, Append Attributes, Merge Entity, Replace
  Entity and Delete Entity took the parameter and ignored it - a `DELETE /ngsi-ld/v1/entities/{id}?type=Car`
  deleted a Vehicle.
- Set Attribute Value (`PUT /entities/{entityId}/attrs/{attrId}/value`) on a ListRelationship takes the
  normalized `objectList` form, `[{"object": <URI>}, ...]` (TS 104-175 § 5.2.6.4.9). It was refused with
  400 "'objectList' items must be URIs or {"object": <URI>}" (ETSI test suite 063_01_08).
- The nightly ETSI conformance job takes the suite's `@context` from the local context server again, not from
  forge.etsi.org: `test/etsi/etsiForgeFree.sh` rewrites the suite's forge URLs of any forge group - it knew only
  `rep/cim`, and the suite moved to `rep/data`, so nothing was rewritten and the run depended on forge being up.
  The job clones the suite from `rep/data`.
- An attribute name in the URL is one path segment (or a URL): `GET /ngsi-ld/v1/entities/{entityId}/attrs/a/b` is
  404 - it reached the attribute with the name `a/b`. A 404 for a path ending in `/attrs/{attrId}/value` names the
  whole path - it lost the `/value`.
- `coraine-build --source <clones>` takes a git worktree as a clone (its `.git` is a file): `source.sh` and
  `docker/vendor-libs.sh` refused it as "no clone".
- A Query Entities whose `orderFrom` held something that is not a number (`orderFrom=[13.4,invalid]`) never
  answered, on MongoDB: the broker parsed the coordinates forever. `orderFrom` is now checked as the
  coordinates of a geo-query are: not JSON, or not the coordinates of the `orderGeometry` (a single number for
  a Point, a position for a LineString) is 400 BadRequestData - on MongoDB it was a 500, on corDB a 200.
- A distance order beside a geo-query: with `georel=within` (and every georel but `near`) the order was
  ignored, and with `georel=near` the entities were ranked by their distance from the georel's point, not from
  `orderFrom`.
- corDB: `georel=near` and a distance order measured only Point GeoProperties - an entity whose GeoProperty
  is a LineString or a Polygon had no distance; it now has the distance to the nearest point of its geometry,
  as on MongoDB. A distance between two geometries that are not both Points is the haversine distance between
  their nearest points (it was the planar distance in degrees times 111320 m, which at 52° N made an east-west
  distance 60 % too long) - this also serves `near` against a registration's geometry.
- Update Snapshot Status (`PATCH /snapshots/{id}`) refused a body carrying an output only member
  (`snapshotStatus`, `snapshotQueriesDetails`, `snapshotTemporalQueriesDetails`, `createdAt`, `modifiedAt`,
  `expiresAt`, `lastUsedAt`) with 400 "Immutable Field"; these are now ignored, as TS 104-175 § 5.2.6.5.4
  requires, and the rest of the body is applied. Create Snapshot ignores a client's `snapshotQueriesDetails` and
  `snapshotTemporalQueriesDetails` too - it kept them. `id`, `type`, `snapshotQueries` and
  `snapshotTemporalQueries` are still refused in an update.
- Purge Snapshots with a q naming something that is not a member of the Snapshot data type
  (`q=temperature==20`) answered 204; it is 400 BadRequestData (TS 104-175 § 16.7.4).
- `entityMapLifetime` was refused as an unknown URL parameter (400) on every operation.
- `entityMap` with a value that is neither `true`, `false` nor the id of a map (a URI) was taken as the id of
  a map that does not exist - a new map was made and the query answered 200. It is 400 BadRequestData.
- `POST /entityOperations/query` with `"createEntityMap": true` was 400 "Invalid field for query": the v1.9
  core context has no term for it, so it came out of the expansion in the default vocabulary. It makes a map,
  201. The same for `firstN` and `offsetN` in the `temporalQ` of `POST /temporal/entityOperations/query`:
  they were ignored.
- Retrieve Entity with `join=flat` answers an array of Entities also when no linked entity is added (no
  Relationships, all targets in `containedBy`, a self-cycle); it was the bare Entity object. TS 104-175 § 7.7.3:
  a flat retrieval "shall always consist of an array of Entities".
- The `lang` filter takes a list of language ranges with quality values, as TS 104-175 § 7.2.7 (example 4)
  gives it: `lang=fr;q=0.5,nl;q=0.9` picks `nl`. Ranges are tried best q first (equal q in their order,
  `q=0` not acceptable). For each range, the key with that tag (case-insensitive) is picked, else a key the
  range is a prefix of (`de` picks `de-AT`). `*`, or no matching range, picks the default
  (`@none` > `en` > the first key). Before, `lang` was compared as one whole tag.
- A `collation` that is not a well-formed BCP 47 language tag (RFC 6067) is 400 BadRequestData
  (TS 104-175 § 10.4.3.4), in every build. Before, `collation=!invalid!` was accepted and the default
  order was used. A well-formed tag of an unknown language still falls back to the root order.
- `Preference-Applied` names the version major.minor, `ngsi-ld=1.9`, as TS 104-176 annex A.2.5.3 does.
  It was `ngsi-ld=1.9.1`.
- A `csf` syntax error is titled "Invalid csf parameter". It was "Invalid q parameter".
- `orderBy` on `POST /ngsi-ld/v1/entityOperations/query` and the temporal POST query: the attribute path
  was expanded twice, giving 400 "Invalid Attribute Name".
- A broker built without a store (`MONGOC=OFF`, `CORDB=OFF`) refuses it by name - `--database mongoc`,
  `corDB`, `ramDB`, `--troe ramDB` - and leaves it out of its usage: a `.so` left in the plugin directory by
  another build was loaded and run.
- `make install` of a build with `MONGOC`, `TROE_TIMESCALE`, `ADMIN_API` or `TRANSPORTS` off failed on the
  plugin it did not build.
- `GET /assetChannels/{id}` (and `/channels/{id}`, `/dataChannels/{id}`) finds a channel whose id carries a URL -
  `urn:ngsi-ld:AssetChannel:aas:https://acme.example/ids/aas/press-17`, its endpoint an AAS shell's id -
  percent-encoded or as it is. It answered 400 "empty path segment".

### Documentation

- [Performance](doc/performance.md#every-feature-in-geo-queries-out): the size of a broker with every
  feature but geo-queries - 1.76 MiB with `corDB`, no added library.
- [Roadmap](doc/roadmap.md): a broker that fits itself to its machine - the same build, shaped at start by
  its memory and CPU limits; short of memory, it adapts rather than refusing to start.
- doc/options.md: `coraine-build --image` has its entry (it had none; tools/optionsDocumented.sh found it).
- building-details.md, "HTTP server: libmicrohttpd": why it is the default and stays in a build - HTTPS, the
  policy API's port and the Profile-guided and Tuned builds are libmicrohttpd's alone.
- doc/aas.md: an AAS RelationshipElement is mapped (corAasBridge) - a Relationship on the entity its `first`
  is or is in, to what its `second` refers to, as a ReferenceElement's target.
- doc/aas.md: the AAS bridge's credentials - a fixed `Authorization` header, an OAuth2 client-credentials token
  (renewed before it expires and after a 401), mutual TLS (corAasBridge).
- doc/aas.md: the AAS bridge writes a SubmodelElementList whole, a PUT of the element, not by its `$value`.
- doc/aas.md: the AAS bridge can find a shell and its submodels through an AAS Registry; open question 3 narrowed.
- doc/aas.md: the AAS bridge can take BaSyx's and FA³ST's MQTT change events (push), polling underneath; open question 2 narrowed.
- doc/aas.md: the AAS bridge's push takes a protected MQTT broker - mqtts (a CA file, a client certificate),
  a user and password from the environment; only change events acted on; tested against BaSyx and FA³ST in CI.

---

## 0.7.0 — 2026-11-04

Three additions: a Subscription's `notification.geometryProperty` (the geometry of a GeoJSON
notification), `GET /admin/probes`, and the `COR_OPTIMIZE=size` build for small hardware. Two changes of
behaviour to check before upgrading: a HEAD request answers 204, and `DELETE /entities/{id}/attrs/scope`
is refused (400) - the scope is changed through the Entity. And bug fixes: a batch upsert on a new
tenant, a batch naming one Entity more than once in the temporal history, the temporal API's times, a
query with a filter over a registered Context Source, a broker ended by a peer that went away, a stop
that could hang on the built-in HTTP server, and the MongoDB C driver 2.5.7 with its security fixes. The
cor libraries moved to the GitHub organisation SEAMWARE-cor.

### New

- `notification.geometryProperty` in a Subscription: the GeoProperty whose value is the `geometry` of a GeoJSON
  notification (`"accept": "application/geo+json"`), as the `geometryProperty` URL parameter is for a query.
  Without it the geometry is `location`, as before; an entity positioned through another GeoProperty had
  `"geometry": null`. Only with a GeoJSON `accept` - otherwise 400 BadRequestData. Proposed for the spec in
  TS 104 175 issue #67. ([API walkthrough](doc/api-walkthrough.md#5-subscribe))
- `GET /admin/probes` (the admin API plugin): what the code decided - which plan a query took - kept for the
  functional tests to read, in a release build too, where the traces are compiled out. Each probe set since the
  start or the last `DELETE /admin/probes`, and its last value; `GET /admin/probes/{name}` one of them.
  The first probe: `timescale.entitySelector` - `candidates` when a temporal query's `q` has a term an index serves.
  `COR_FEATURE_PROBES` (on): 2,237 bytes.
- `COR_OPTIMIZE=speed|size` (`coraine-build --optimize`): a build that saves RAM at a cost in
  throughput, for small hardware at low request rates - one malloc arena for the process instead of glibc's
  one per thread; the worker pool is the same. With mongoc on 4 cores the broker holds 27 MB after 100 000
  entities created in batches of 1000, where the default build holds 198 MB. It costs 0-3 % of the requests
  with mongoc, and with corDB up to 17 % of the creates. `speed` stays the default; `coraine --version` and
  `GET /build` say which a binary is. ([COR_OPTIMIZE](doc/building-details.md#cor_optimize))

### Faster

- The image, the CI and the `.deb` packages that bundle the MongoDB C driver (Ubuntu 24.04, Debian 13) build
  2.5.7 with four patches of the stack's: a command's retry state made only when it is retried, retryReads /
  retryWrites read once per client, a reply's error fields found in one pass, an implicit session without
  transaction state. The broker runs 9.5 % fewer instructions per `PATCH` and 7.4 % per retrieve (mongoc);
  requests/s are within their runs' spread. The patches, and the driver's licence, ship with it
  (`/usr/local/share/doc/mongo-c-driver` in the image, `/usr/share/doc/coraine/mongo-c-driver` in a package).
  Ubuntu 26.04's driver is the distribution's.
  ([Performance](doc/performance.md#the-stacks-patches-to-mongo-c-driver-257))

### Less memory

- Every thread of the broker used 256 KiB of RAM for a bridge sample buffer that only a bridge plugin's
  threads need - 18 MB with mongoc's 69 threads, before a single request. The buffer is now allocated by
  a thread at its first sample.

### Changed behaviour

- The Debian packages can be built again for a release with a fix of c³'s, without a new release: a
  package revision, version `<X>+<dist>.<N>` (`0.6.1+debian13.1`), which `apt upgrade` installs over
  `<X>+<dist>` - the broker the same, c³ at a later commit (named in `MANIFEST.txt`). The `Packages`
  workflow, run by hand, takes `ref`, `c3_ref` and `revision` for it.
  ([Install with apt](doc/installation.md#install-with-apt))
- A release is built from the libraries its pre-release campaign tested, not from each library's `main`
  at tag time: the campaign records the commit of every library (corLibs and c³ too) once, every part of
  it builds from that record, and `release.yml` builds and tags the release from the newest green
  campaign of the tag's tree - with none, it stops before publishing anything. c³'s tag must be the
  commit in the record. 0.6.0 was one commit newer in the NGSI-LD library than its campaign.
  ([The pre-release campaign](doc/testing.md#the-pre-release-campaign))
- A HEAD request on the NGSI-LD API answers `204 No Content` when the GET would succeed, as TS 104-176 § 5
  requires ("The response code 204 No Content shall be used on success"). The GET's headers stay (`Link`,
  `NGSILD-Results-Count`, `Location`), and a 204 has no `Content-Length`. An error keeps the GET's status, with
  no body. Was `200 OK` with the GET's `Content-Length`. A HEAD on the broker's own endpoints (`/version`, ...)
  still answers what their GET does.
- `DELETE /entities/{id}/attrs/scope` answers 400 BadRequestData. Before, it removed the scope (§ 10.2.7.4).
  The scope is changed through the Entity only: Merge Entity, Update Attributes or Append with
  `"scope": "urn:ngsi-ld:null"` deletes it.
- The cor libraries, the bridges and the tools moved to the GitHub organisation
  [SEAMWARE-cor](https://github.com/SEAMWARE-cor): `github.com/SEAMWARE-cor/corNgsild`, ... coraine, c³ and
  corApisixNgsild stay in [SEAMWARE](https://github.com/SEAMWARE), as do the apt repository and the docs
  (`seamware.github.io/apt`, `seamware.github.io/docs`). The old URLs redirect, for git too. The c³ demos
  page is now `seamware-cor.github.io/c3-demos`.
- The nightly ETSI run accepts the test purposes listed in `test/etsi/deviations.txt`: a listed test that fails
  is named in the summary as a deliberate deviation and does not fail the job, and one that passes is named
  for removal from the list. The list holds the three test purposes that delete the scope with
  `DELETE /entities/{id}/attrs/scope` (013_04, 020_19_01, 020_20_01), which coraine refuses (400).
- The CI performance job (nightly and pre-release campaign) warns instead of failing: a slowdown against
  the recorded history is a warning annotation plus the job summary, and the runner's CPU model is printed.
  A flagged slowdown is measured again locally on one fixed machine, and that run decides
  (doc/testing.md, "Performance in CI").

### Fixed

- A build of a commit between releases (`0.6.1+git<date>.<sha>+<dist>`) published to the apt repository
  went into the component `main`, beside the releases, instead of `testing`.
  ([Install with apt](doc/installation.md#install-with-apt))
- On Ubuntu, a Debian package of a commit between releases sorted before the release it follows
  (`0.6.1+git<date>.<sha>+ubuntu24.04` < `0.6.1+ubuntu24.04`), so `apt upgrade` did not install it over the
  release. Its version is now `0.6.1+<dist>.<YYYYMMDD>.git<sha8>`: after the release and its package
  revisions, before the next release, on every distribution.
  ([Install with apt](doc/installation.md#install-with-apt))
- `POST /ngsi-ld/v1/entityOperations/upsert` on a tenant that does not exist yet creates the tenant, as
  Create Entity and Batch Create do - it answered 404 NonexistentTenant and wrote nothing. A query, an
  update, a PATCH or a DELETE on an unknown tenant is still a 404 NonexistentTenant.
  ([Multi-tenancy](doc/installation.md#multi-tenancy))
- A batch that names one Entity more than once - `POST /ngsi-ld/v1/entityOperations/upsert?options=update`,
  `/entityOperations/update` and `/entityOperations/merge` - records each entry in the temporal history with
  its own value and `observedAt`. Every instance carried the last entry's values, so a batch of monthly
  readings stored copies of the last one; Batch Merge's notification entries did the same. With
  `--troe corDB` only one instance was recorded, the replace-mode upsert's too.
- The temporal API renders its times as `/entities` does: to the microsecond (to the nanosecond with
  `--high-precision`, for `--troe corDB`), the fraction's trailing zeros left out. An `observedAt` sent as
  `.290` was `.29` in `/entities` and `.290` in `/temporal`; `--troe corDB` gave `observedAt` to the
  millisecond only, `--troe timescale` its `createdAt` and `modifiedAt` with all six digits (`.123000`),
  and rounded where `/entities` truncates - one microsecond apart for every other write.
  ([--high-precision](doc/options.md#--high-precision))
- A build of `main` after 0.6.1 said it was 0.6.1 (`GET /version`, the packages, the image tags) - it is
  `0.6.1+dev`, as between any two releases.
- A broker built with the built-in HTTP server (`COR_HTTP_SERVER=builtin`) could hang on SIGTERM / SIGINT that
  arrived right after it started serving: an HTTP event loop that had not started yet missed the stop and
  kept running, and the broker waited for it forever. (corHttp)
- A query with `q`, `scopeQ` or a geo-query over a registered Context Source holding a page or more of
  matching entities (20 by default) - the query an automatic EntityMap pages - counted and paged every entity
  of the type, whatever the filter said: `NGSILD-Results-Count` was the number of entities of the type, not
  of matches, and a page was cut before the filter, so `limit=1` with a match further on answered no rows.
  The rows were right. With split entities (the default) the sources cannot be given the filters; the
  broker now applies them to the entities it assembles when the EntityMap is created, so the map holds the
  matches only. ([EntityMaps](doc/installation.md#entitymaps))
- A GeoJSON notification whose `pick`, `omit` or `attributes` left out the geometry's GeoProperty (`location`
  or the `notification.geometryProperty`) had `"geometry": null`; with a `geometryProperty`, such a
  subscription was refused (400). The geometry is now taken before the projection, as for a query
  (§ 5.3.3.2); the GeoProperty is in `properties` only when the projection keeps it.
- The image, the CI and the `.deb` packages that bundle it (Ubuntu 24.04, Debian 13) are built with the MongoDB C
  driver 2.5.7 (was 2.2.2) - the fixes of its 2.3 to 2.5 releases, about 14 CVEs among them (JSON and BSON
  parsing, SCRAM and SASL, OCSP, name validation). Ubuntu 26.04's comes from the distribution, 2.2.2. 2.5 is the
  version MongoDB recommends for server 9.0.
- `troe_timescale_db_indexes.test` failed against a release build: it read a trace of the broker's SQL, compiled
  out of one. It reads the probe `timescale.entitySelector` instead.
- The image ships the MongoDB C driver's licence and third-party notices with the library (it had neither).
- coraine builds again with a compiler whose default C standard is older than C23 (gcc 13, Ubuntu
  24.04's): `src/lib/probe/probe.c` used `false` without `<stdbool.h>`, a keyword only from C23.
- A peer that goes away while the broker writes to it - an HTTP client, a WebSocket, a notification
  receiver - no longer ends the broker. The write raised SIGPIPE, whose default action ended the process:
  the broker now ignores SIGPIPE, and the write fails with EPIPE where it is made. Seen on a WebSocket
  closed while the broker sent its close frame at shutdown.
- `--ddsSyncWaitMax` defaults to a quarter of the worker threads, at least one - it was a fixed 8, meant
  as a quarter of 32 workers, so on a broker with 8 workers or fewer (corDB on a machine of 8 CPUs or
  fewer) the requests waiting for a slow or absent DDS service could take every worker and stop the
  broker answering. With 32 workers it is 8, as before.
  ([Command-line options](doc/options.md#--ddssyncwaitmax))
- The nightly's ETSI jobs passed `COR_OPTIMIZE=` empty (their matrix has no optimize), which CMake refuses: they would not have built. The makefile now refuses an empty `COR_OPTIMIZE` itself, and the valgrind size leg is gone - under valgrind malloc is valgrind's, so it ran the speed broker
- The `Allow` header of a 405 listed `HEAD` on a resource without a GET: `GET
  /temporal/entities/{id}/attrs/{attrId}` answered `Allow: DELETE, HEAD, OPTIONS`, now `DELETE, OPTIONS`.
- `GET /ngsi-ld/v1/entities/{entityId}/attrs/{attrId}` and `.../attrs/{attrId}/value` without `datasetId` return
  the default instance only (TS 104-175 § 10.4.4), and 404 when the attribute has no default instance - they
  returned every instance.
- `GET /ngsi-ld/v1/entities/{id}`, `.../attrs/{attrId}` and `.../attrs/{attrId}/value` honour `?type` on the local
  entity: a type that is none of the entity's types answers 404 ResourceNotFound (TS 104-175 § 10.4.2.4,
  § 10.4.4.4). `?type` only scoped the registrations a retrieve is forwarded to, and the local entity came back
  whatever its type.
- `GET /ngsi-ld/v1/entities/{id}?type=...` with a matching registration: a local copy of another type is no
  longer merged into the sources' Entity, and the assembled Entity must have a requested type (an auxiliary
  registration is matched by id only) - else 404. `?type=Vehicle` could answer a merged `Building`.
- A LanguageProperty whose `valueType` is not `langString` (or its IRI, `rdf:langString`) is rejected with 400
  BadRequestData on create and update (TS 104-175 § 5.2.6.4.6) - any string was accepted.
- A multi-attribute in concise format (`options=concise` - entities, queries, a single attribute,
  notifications) is an array of objects only: the default instance with nothing but its value is
  `{ "value": "Eiffel Tower" }`, no longer the bare `"Eiffel Tower"` beside the other instances' objects - as
  decided in the ETSI test-suite group (MR !304, 018_23_10). A GeoProperty instance is
  `{ "value": <geometry> }`. A bare value inside the array is still accepted on input.
- `PATCH`, `PUT`, `PUT .../value` and `DELETE` on `/entities/{id}/attrs/{id,type,scope}` answer 400
  BadRequestData, "'<name>' is an Entity member, not an Attribute". The same holds for a term of the
  request's `@context` that aliases `@id`, `@type` or `ngsi-ld:scope`. Before, PATCH and PUT on id/type gave a
  400 with a misleading detail, and `PUT .../value` gave a 404.
- A sub-attribute named `id` is refused (400 BadRequestData) on every route. Before, it was stored.
- `PATCH /entities/{id}/attrs/{attrId}` stores a concise sub-attribute (`"note": "x"`) as a Property, as
  Merge Entity does. Before, it was stored as a bare string.

---

## 0.6.1 — 2026-10-28

The same day as 0.6.0: 0.6.0 was built with an NGSI-LD library that accepts a Subscription's
`expandValues`, `jsonKeys` and `langProperties` as an array, which its broker did not read. 0.6.1 is
the broker that does, the lists as an array throughout, and `main`'s version between releases.

### New

- `expandValues`, `jsonKeys` and `langProperties` in a POST Query body and a Subscription, and `aggrMethods`
  in a temporal Query's `temporalQ`: a string, comma separated, or an array of strings with one name per
  item - an item holding a comma, an empty item or a non-string is a 400. A name is short or already
  expanded. A Subscription keeps the form it was sent in. The URL parameters stay comma separated lists.
  ([API walkthrough](doc/api-walkthrough.md#3-query))

### Changed behaviour

- Between releases, `main` reports the last release with `+dev` (`0.6.0+dev`), not the next one with
  `-dev`: the next release's number is decided when it is cut. Its Debian packages are
  `0.6.0+git<date>.<sha>` (after 0.6.0) and its images `0.6.0-post-<date>-<commit>`
  ([Installation](doc/installation.md), [Kubernetes](doc/kubernetes.md)).

### Fixed

- 0.6.0: a Subscription's `expandValues`, `jsonKeys` or `langProperties` sent as an array of strings was
  accepted and then ignored - 0.6.0's NGSI-LD library took the array, the broker read only a string. 0.6.1
  reads both forms.
  ([API walkthrough](doc/api-walkthrough.md#3-query))

---

## 0.6.0 — 2026-10-28

Two and a half weeks since 0.5.0: authorization inside the broker - the FIWARE Data Space Connector's
tokens and policies decided as the connector decides them -, Server-Sent Events, Timepoint, declared
indexes, bridges to OPC UA and CKAN and the FIWARE IoT Agents as bridge plugins, c³ - the control
center that builds, runs and shows a broker - and the stored trees in 14.5 % less RAM.

### New

- **Authorization in the broker** - `--auth`: auth plugins, and `fdsc.so`, the FIWARE Data Space Connector's
  access tokens and ODRL policies decided inside the broker as the connector decides them - 67 cases against
  a deployed connector, 0 differences; per entity, per attribute and per tenant with `--fdscNgsild`,
  notifications decided for the subscription's owner; OpenID Connect tokens (`oidc.so`); the ODRL-PAP's
  `/policy` API served by the broker (`--policyApiPort`).
  ([Authorization](doc/authorization.md))
- **An NGSI-LD plugin for APISIX** - `ngsild-pep` ([corApisixNgsild](https://github.com/SEAMWARE/corApisixNgsild)):
  `fdsc.so`'s decision in the gateway the Data Space Connector already uses, in front of any NGSI-LD broker.
- **Server-Sent Events** - a subscription on `urn:ngsi-ld:self` made on its own event stream: the `201` to its
  `POST` is `text/event-stream`, its notifications the events, and it lives as long as the stream. Over a
  WebSocket, `urn:ngsi-ld:self` is the connection.
  ([Server-Sent Events](doc/sse.md))
- **Timepoint (NGSI-LD v2.1)** - an entity, or a query's entities, as they were at a point in time, from the
  history inside corDB.
  ([Timepoint](doc/timepoint.md))
- **The OPC UA bridge** - Variables as attributes, Methods as Service Executions, the server's node tree as
  the bridge's inventory, SignAndEncrypt with certificates (`--bridges opcua`,
  [corOpcuaBridge](https://github.com/SEAMWARE/corOpcuaBridge)).
- **The CKAN bridge and DataChannels** - a CKAN portal's DataStore resources read into entities (`ckan.so`,
  [corCkanBridge](https://github.com/SEAMWARE/corCkanBridge)); a DataChannel makes each record into the entities its mapping names. A bridge reports a
  Channel's status, and why, at any time.
  ([DataChannels](doc/bridge-channels.md#datachannels))
- **The FIWARE IoT Agents as bridge plugins - prototypes** - JSON, UltraLight 2.0, LwM2M, LoRaWAN, Sigfox and
  ISOXML, each a public repository of its own (corIota*Bridge).
  ([FIWARE IoT Agents](doc/iot-agents.md))
- **What a running broker is** - `GET /admin/config` (every option it runs with, a secret masked), whether its
  build has traces (`/admin/log`), a bridge's inventory for a mapping tool
  (`/admin/bridges/{bridge}/inventory`).
- **c³, the coraine Control Center** - Compile: a broker built for a deployment from a web page (features,
  bridges, release/PGO/`make tune`/debug, on `coraine-dev`'s `coraine-build`); Operate: brokers started and
  stopped, natively or in a container, their logs, configuration and metrics, and the DDS mapping tool;
  Explore: a running broker's entities as a graph and on a map, live; the documentation, offline, and the
  same guides at [seamware.github.io/docs](https://seamware.github.io/docs/).
- c³, the control center, is in the `coraine` package (`/usr/bin/c3`); its Compile page builds brokers
  with `coraine-dev` installed. `coraine-build --source <dir>` builds from a directory of git clones
  instead of the `coraine-dev` tarball, and c³ built from clones builds from them.
  ([coraine-dev](doc/installation.md#coraine-dev-build-your-own))

- Declared indexes: the attributes whose `q` an index of the store serves - narrowed to an entity type or a
  tenant if so declared: `--dbValueIndexes` at start (the attributes' IRIs), `/admin/indexes` on a running broker; each declaration is
  an index in every tenant it covers, a tenant created later included. `mongoc`: two MongoDB indexes per
  declaration; `corDB`: a value index in the store, which a `q` on the attribute takes its candidates from,
  and `GET /admin/indexes` counts the `q` terms it served and the writes that changed it. A `q` on a declared
  attribute up to x416 (corDB) and x919 (mongoc) faster, a write of it +2.8 / +2.5 µs, a write of another
  attribute +0.13 / +0.3 µs; on corDB only the entities with a value of a declared attribute are in its index.
  Declare them at start: on corDB a change through the admin API builds every declaration's index again
  (1 000 000 entities: 0.87 s for two), the store's writes waiting.
  ([Declared indexes](doc/installation.md#declared-indexes))
- The declared indexes in `/admin/metrics`: `ngsild_index_built`, `_entries`, `_bytes`, `_accesses_total`,
  `_updates_total`, a series per declaration and tenant - what an index gains and costs on the workload, over
  time. ([In /admin/metrics](doc/installation.md#in-adminmetrics))
- Declared indexes of the TimescaleDB history: `--troeValueIndexes` at start (IRIs), `/admin/troeIndexes` on a running
  broker; each declaration is two partial indexes of `troe_attrs` (`v_number`, `v_text`) in every tenant it
  covers. The indexes made in the database that serve a `q` value term are found too (`pg_indexes`) and listed
  with `declaredBy: "database"`. A temporal query whose `q` has a term an index serves takes its entities from
  the index: a temporal query whose `q` 10 of 100 000 entities match x62 (10.2 -> 638 requests/s), a count of
  1 % of them x16; the history's writes -1.6 to -4.3 %. In `/admin/metrics`: `ngsild_troe_index_built`, `_bytes`,
  `_accesses_total`. Trace level 404 traces the selector's SQL.
  ([TimescaleDB (the history)](doc/installation.md#timescaledb-the-history))
- `--daemon` (`-bg`): the broker detaches from its terminal (fork, setsid, chdir /, stdin/stdout/stderr on
  /dev/null) and runs in the background; the command returns 0 at once. No pid file: the log names the pid,
  with or without `-v`. It needs `--logTo file` - with `--logTo stdout` or `both` the broker refuses to start.
  The foreground stays the default. ([Running the broker](doc/installation.md#running-the-broker-foreground-or-daemon-and-where-the-log-goes))
- `--logTo stdout|file|both` and `--logDir` (default `/var/log/coraine`): the log on stdout (the default, as
  before), in `<logDir>/coraine.log`, or both. The directory must exist; a log file that cannot be opened
  stops the broker at start. A `coraine.log` of an earlier start is renamed `coraine.log.old`. The file is
  written in append mode: logrotate's `copytruncate` rotates it; the broker does not reopen it (no SIGHUP).
  `CORAINE_DAEMON`, `CORAINE_LOGTO`, `CORAINE_LOGDIR`.
- corDB with `--dbDir`: a log that cannot be written - a full disk, a file-size limit, a failed `fdatasync` -
  pauses the store. Every request that writes is refused before anything is applied: 503
  `PersistenceUnavailable`, `Retry-After: 5`; GET and POST `entityOperations/query` are served. `/ready`
  answers 503 and the health report's `status` is `paused`, with a `paused` member; metrics
  `ngsild_store_paused` and `ngsild_requests_refused_store_paused_total`. The log is allocated 8 MiB ahead of
  its records, so a full disk pauses the store before a write needs the room. The broker repairs by itself -
  a snapshot of each tenant from memory, retried with a backoff up to 16 s - and the pause ends once the disk
  has room again. A failure of the history log (`--troe corDB`) is repaired too: the tenant's history is
  written anew from memory, as new segments that replace the old ones.
  ([A store that cannot write its log](doc/installation.md#a-store-that-cannot-write-its-log))
- A query with an `offset` at or past the end of its result set answers its last entity, as before, and now
  says so: `NGSILD-Warning: 199 coraine "offset 50 is past the result set (5 entities) - the last entity is
  returned"`.
  ([Pagination](doc/installation.md#an-offset-past-the-end))
- A registration PATCHed: the subordinate subscriptions of the matching subscriptions follow it (§ 10.5.2.4) -
  PATCHed at the Context Source when the registration's change narrows their entities differently, deleted when
  it no longer matches (another type, no `createSubscription`), deleted at the old endpoint and created at the new
  one when its endpoint or tenant changes, and created when it matches now. Creation and deletion of a
  registration were handled already.
  ([`--distributed`](doc/options.md#--distributed))
- Under `--high-availability mongo`, the WebSocket subscriptions of an instance that was killed or that
  crashed are deleted by the instances alive, also when it never comes back. Each instance writes the
  beat of its run in the shared database every 10 s; the subscriptions notifying a connection of a run
  with no beat for 60 s are deleted. An instance whose beat cannot be written for 60 s closes its
  WebSocket connections (status 1012). Build switch `COR_FEATURE_HA_RUNS`.
  ([High Availability](doc/high-availability.md#websocket-subscriptions-of-an-instance-gone))

### Faster

- corDB on disk: a write that updates attributes logs those attributes, not the entity - PATCH +11-13 %.
  ([Performance](doc/performance.md))
- The TimescaleDB history: TRoE writers and unnested rows, 5-11x the history write rate; the history
  database down without the current state going down (held, retried, then counted as lost); `--troeSync`
  for read-your-writes.
  ([Performance](doc/performance.md))
- `mongoc`: a `q` value term can be served by an index. It still finds a value on any instance of an
  attribute, as before; an index on `<attr>.@none.value` and one on `<attr>.@datasetIds` now serve it.
  ([q and the mongoc indexes](doc/installation.md#q-and-the-mongoc-indexes))
- Batch writes with many clients: the tree heap (corTree) keeps a cache of free blocks per thread and size,
  so threads writing the store no longer wait for each other on one mutex a size. With 50 clients on corDB
  (durable): batch update (20) +79 %, batch create (20) +186 %, batch delete (20) +225 %, merge +8 %;
  single-entity writes and reads unchanged, RSS unchanged.
  ([Threads building trees at once](doc/performance.md#threads-building-trees-at-once))

### Less memory

- The trees the broker keeps - corDB's entities, the subscription, registration and snapshot caches - take
  14.5 % less RAM: 100 000 entities of perfRun's larger store, 270 MiB → 231 MiB broker RSS. Their nodes are
  in a heap of their own, 8-byte aligned and without malloc's per-block header (−11 %), and a node that is
  not an object or an array is 32 bytes there instead of 40 (−3.6 %). On disk nothing changed: corDB's log
  and cor:// encode nodes one by one, whatever their layout in memory.
  ([The stored trees](doc/performance.md#the-stored-trees))

### Changed behaviour

- Plugins built for 0.5.x do not load in 0.6.0, of any kind: the tree node (`CorNode`) has a new layout, and
  every plugin reads nodes by their fields. The broker refuses such a plugin and exits 1, saying which and
  why; rebuild it against 0.6.0's Cor-Libs (`coraine-dev`). A plugin built for 0.6.0 is refused by a 0.5.x
  broker the same way (`undefined symbol: corNodeLayout2`).
  ([The CorNode layout](doc/plugin-architecture.md#the-cornode-layout))

- `mongoc` storage format 2: an attribute with an instance of a datasetId is marked in its document. A
  database is upgraded at the first start of 0.6.0, and 0.5.x then refuses it. Stop every broker on a
  database before starting 0.6.0 on it: a rolling upgrade from 0.5.x is not supported.
  ([Storage format](doc/installation.md#storage-format))

- `-fg` / `--foreground` is **deprecated**: the broker runs in the foreground by default, so it does
  nothing. Accepted through 0.7.x, with one warning line at start - `-fg: the broker runs in the foreground
  by default now - the option is refused from 0.8.0` - and **refused from 0.8.0**. It is no longer in
  `coraine -u`. The package's systemd unit, the Docker entry point and the scripts here no longer pass it;
  drop it from your own. `-fg` with `--daemon` is refused.
- No `--debug` / `-d` (`CORAINE_DEBUG`), for the broker and `coraine-import`: it turned on the `D` lines of
  the log, and nothing wrote one. A start with `-d` is refused as an unknown option. What shows more is the
  trace levels (`--traceLevels`). `/admin/log` has no `debug` either: `GET` no longer reports it, and
  `?debug=` is refused (400).
  ([Command-line options](doc/options.md#--tracelevels))
- A Bool option's environment variable is on for `true`, `True`, `TRUE`, `on`, `On` or `ON`, off for `false`,
  `False`, `FALSE`, `off`, `Off` or `OFF`. Any other value stops the start, the variable named
  (`coraine: CORAINE_VERBOSE=yes: not a Bool - ...`) - it was off without a word, `yes` and `1` included, and
  `on` was off too.
  ([Command-line options](doc/options.md#command-line-options))
- The core context is listed by `GET /ngsi-ld/v1/jsonldContexts` as kind `Cached`, not
  `ImplicitlyCreated` (§ 5.13.1 - a local copy of the `@context` at its external URL, compiled in instead
  of downloaded). As every `Cached` `@context`, its metadata is served (`?details=true`) and its body is not:
  `GET /ngsi-ld/v1/jsonldContexts/<core URL>` answers 422 `OperationNotSupported`.
- The transport plugin ABI is 2: a driver has a `drop` operation (every connection closed, with a status).
  A transport plugin built for ABI 1 is still loaded, without it.

### Fixed

- The image and the packages are built with libmicrohttpd 1.0.10 (was 1.0.2) - the fixes of its 1.0.3 to
  1.0.10 releases, request smuggling among them.
- A Context Source registered with a `cor://` endpoint: a forwarded query returned none of its entities
  (`[]`), and a forwarded batch took none of its per-entity answers - a batch create reported `201` for an
  entity the source refused. The same over `http://` was right, and so was a forwarded retrieve. The
  temporal query and retrieve and the other batch operations took the same path and are fixed with it.
- A default user `@context` (`--defaultUserContext`) that cannot be retrieved answers a query 504
  LdContextNotAvailable, as a create: `GET /entities?type=Room` answered 200 `[]` - `Room` expanded with the core
  context alone, in silence.
- TimescaleDB: `--troePwd`, `--troeUser` and `--troeName` go to PostgreSQL as written - each is quoted in the
  connection string. A password with a space, a `'` or a `\` was cut at its space and the rest taken as
  syntax: the start waited `--troeConnectTimeout` seconds for a database that was there, and failed.
- TimescaleDB: a password the server refuses (or none, where it asks for one) fails the start at once, with the
  server's message - it was taken for a database that cannot be reached, tried once a second for
  `--troeConnectTimeout` seconds (30). As the documentation said, and as MongoDB's (`--dbUser` / `--dbPwd`).
  ([The database down](doc/installation.md#the-database-down))
- `coraine-build --list-features` prints the switches' descriptions as they read - `"dataChannels"`, `"both"` were
  printed with CMake's backslashes, in the text list and in the `--json` one.
- A required option missing from the command line is named, the usage printed, exit 1: `coraine-import` without
  `--file` crashed (SIGSEGV; with `mongoc` after connecting). `-u` / `-U` print the option list whatever else the
  command line holds - `coraine -u -p 0` exited 1 with the range error of `--port`. The action options (`--usage`,
  `--Usage`, `--version`) have no environment variable: `-U` listed `CORAINE_VERSION`, which was never read.
- The start-up log says a size below 1 MiB in KiB: `--memoryLimit 1` logged "response size budget: 0 MiB" (it is
  64 KiB) and "writes refused above 0 MiB" (921 KiB); likewise the 403 of a response over its budget and the 503
  over the memory budget. `--healthPort` on a port that cannot be listened on says why ("Address already in use"),
  as `--corPort` does.
- `corDB`: `--dbSync`, `--dbSyncInterval`, `--dbSnapshotEvery` and `--dbCompress` without `--dbDir` were not
  looked at - `--dbSync sometimes` started, and `--dbSync request` promised a durability there was none of.
  Given without `--dbDir` they now refuse the start, each one named, as `ramDB` refuses `--dbDir`.
  ([corDB on disk](doc/installation.md#cordb-on-disk))
- Passwords and tokens no longer show in the log. They appear as `***` in mongoc's
  connection URI (`-v`, from `--dbUser`/`--dbPwd` or from `--dbURI`), in the notification and
  forwarding traces (the endpoint's `user:password` and the value of a credential header such as
  receiverInfo's `Authorization`), in the warnings that name an endpoint, in the auth plugins'
  discovery, keys and policies URLs, in the client proxy's error messages, and in a crash
  report's command line (the value after `--dbPwd`, `--dbURI` or `--troePwd`).
- `coraine -u` describes its options as [Command-line options](doc/options.md) does. Wrong before:
  `--auth` named a `none` value there is none of, `--distOpTimeout` claimed notifications and `@context`
  downloads (10 s each, not it), `--insecureNotif` only notifications and forwards (it is every outgoing
  HTTPS request, `mqtts://` too), `--httpLoops` "built-in server only" (the cor:// listener too),
  `--connectionPoolSize` "MHD thread pool" (the workers, on both servers), `--ddsSyncTimeout` left out the
  action goals' wait (504), `--asyncSnapshot` promised a status in the 201 (no body either way),
  `--fdscOrganization` showed no default (it has the PAP's); `--bridgeConfig`, `--contextSourceExtras`,
  `--subStatsFlushInterval`, `--cooldownMillis`, `--high-availability`, `--dbName`, `--dbUser`, `--dbPwd`,
  `--dbURI`, `--troeName`, `--fdscPolicies`, `--fdscOwnerMaxAge` and `--traceLevels` say their defaults
  and limits. The high-availability errors name the option as `-ha` (they said `--ha`, which is no option).
- A group of one-letter switches holding a letter that is not a switch's is an unknown option, the start
  stopped (exit 1): `coraine -vt` crashed - `-t` (`--traceLevels`) takes a value, and the group set it as
  a switch.
  ([Command-line options](doc/options.md#--tracelevels))
- `CORAINE_PORT=0 coraine -u` printed the port's range error, not the usage: a value of the environment that
  is refused is now said after the `-u`/`-U` check, as a bad value on the command line is.
  ([Command-line options](doc/options.md#command-line-options))
- The profile-guided build stops no more on gcc's fortify check (`null destination pointer`) in the metrics'
  text, which measured its length into a NULL buffer: the arm64 image is published again (none since
  2026-10-22), and the nightly's image builds (performance, the DDS bridge, the fdsc plugin vs the Data
  Space Connector) build again. It measures into a byte thrown away now; the TimescaleDB plugin's statement
  text the same.
- A Channel's `samplesIn` (`GET /ngsi-ld/v1/channels`) counts a sample before its value is written, not after
  its notifications and history: a client that saw the new value could read the count still without it.
- A request body nested deeper than 100 levels (arrays and objects) is refused with 400 `InvalidRequest`,
  detail `request body nested deeper than 100 levels`, and the broker serves the next request - a body of
  enough nested brackets, well under `--maxRequestSize`, stopped the broker.
  ([Request size](doc/installation.md#request-size))
- corDB with `--dbDir`: a write whose record cannot be put in the log - a full disk - is answered 503, with
  any `--dbSync`; it was answered as a success, and lost at the next start. After a failed `fdatasync`,
  every later write is answered 503 until the broker can write its log again (the pause, below), with any `--dbSync` - a load stops at the
  first record it cannot read; with `--dbSync request`, the writes that sync was for are answered 503 too.
  They were all answered as successes, and a `--dbSync request` write after an earlier failure no longer
  waited for its sync.
  ([`--dbSync`](doc/options.md#--dbsync))
- A distributed subscription's notification, re-dispatched from a Context Source to the subscriber, now
  carries the subscription's `notification.endpoint.receiverInfo` as headers (an `Authorization` among
  them) - it carried none, and an endpoint that requires authentication answered 401. It also carries
  the tenant (`NGSILD-Tenant`), keeps the subscription's `timeout`, and goes over the subscription's
  transport when the endpoint is not HTTP.
- The subordinate subscription created on a Context Source no longer gets the subscriber's
  `receiverInfo` and `notifierInfo` - the subscriber's credentials went to the Context Source. A PATCH of
  the subscription's `notification.endpoint` no longer moves the subordinate's endpoint from this
  broker's callback to the subscriber's.
- The `prev` link of a page past the end pointed before the offset asked for - past the end too (`offset=10`,
  5 entities, `limit=5`: `prev` at `offset=5`); it is the page before the last entity.
- An EntityMap page with an `offset` past the end of the map was empty (`[]`); it is the map's last entity, as
  for a query.
- `GET /ngsi-ld/v1/csourceRegistrations` with a filter that drops a matching registration - `q`, `scopeQ`,
  `geoQ`, a temporal query, or none (a registration with an `observationInterval` or `managementInterval`
  is then left out) - released the matches wrongly: a dropped registration stayed held, so after its
  `DELETE` its memory was never freed, and a kept one was released twice, so a request forwarding to it
  while it was deleted could read freed memory. Each match is now released once.
- A request body's numbers follow JSON's grammar: `+5`, `1.`, a bare `-` and `1.e5` are refused with 400 -
  they were taken as 5, 1, 0 and 100000. `1e400` is refused - it was stored as infinity and rendered `inf`,
  which made every response holding it invalid JSON.
- An integer past 64 bits (`12345678901234567890`) is stored as a float - it wrapped to a negative integer.
- A float is stored as the double nearest to its text: `q=a==0.3` did not find a stored `0.3` on mongoc
  (stored as 0.30000000000000004), and decimals past the 12th were dropped.
  ([Request body](doc/installation.md#request-size))
- A `Link` header (or an `@context` URL in a body) naming a `@context` the broker hosts, by the URL the
  broker gives it (`<--httpEndpoint>/ngsi-ld/v1/jsonldContexts/{id}`), is that context - read from the
  cache or the database. It was downloaded from the broker itself and cached a second time, as a `Cached`
  entry under the URL: `GET /jsonldContexts?kind=Cached` listed the Hosted context too.
- A broker without `--distributed` created subordinate subscriptions at a Context Source when a registration was
  created after a matching subscription; it creates none.
- The DDS bridge starts with a list of plain values in `dds.ddsmodule.dds`, such as
  `"whitelist-interfaces": ["192.168.1.10"]` - the DDS Enabler refused the file and the broker did not start
  (corDdsBridge). A change of the file while the broker runs reloads `allowlist`, `blocklist` and `topics`
  with such a list in it too.
  ([Bridges and Channels](doc/bridge-channels.md))

---

## 0.5.0 — 2026-10-10

Six weeks of work since 0.4.0: a broker that keeps its data on disk with no database
server, temporal history in the same process, its own binary protocol between brokers,
bridges to DDS, MQTT and Modbus, Service Execution - and everything it takes to run it
in production: arm64, Kubernetes, a migration path from Orion-LD and Debian packages.

### New

- **corDB on disk** — `--dbDir`: an append log synced every 100 ms and snapshots; the
  store survives a restart, still with no database server. A clean stop (SIGTERM) loses
  nothing.
- **Temporal history in corDB** — `--troe corDB`: the whole temporal API on history corDB
  keeps itself, on disk with the store - no PostgreSQL.
- **`cor://`** — a binary protocol for broker-to-broker traffic: forwarding without a JSON
  parse, many requests in flight on one connection.
- **Bridges and Channels** — DDS (topics both ways, services, actions; ROS 2), MQTT (device
  topics as Channels, notifications to `mqtt://`) and Modbus TCP (registers as Channels).
  coraine's own mechanism, not (yet) a standard.
- **Service Execution** — "do this" in the API: Service Descriptions, executions,
  synchronous and asynchronous (GR CIM-055).
- **Snapshots** — § 5.16 complete, writes and subscriptions on a Snapshot, on both stores.
- **The WebSocket transport** — subscriptions and notifications over a WebSocket.
- **Array reduction of entity data** — one-element arrays reduced at the input, as the
  `@context` says (`@set` / `@list`).
- **linux/arm64** — every image for amd64 and arm64 under one tag (arm64 without the DDS
  bridge); the whole functional suite runs on ARM every night.
- **Migrating from Orion-LD** — `coraine-import`, a program of its own: entities,
  subscriptions, registrations and the temporal history, with their ids and system
  timestamps (`doc/migration.md`).
- **Debian packages** — `apt install coraine` (and `coraine-dev`: the exact source and
  `coraine-build`) for Ubuntu 26.04, 24.04 and Debian 13, amd64 and arm64, from
  https://seamware.github.io/apt.
- **Kubernetes** — `--healthPort`: `/live`, `/ready` and a report on a port of its own,
  answered outside the HTTP queue; a memory budget that refuses work instead of being
  OOM-killed; a byte budget per query response (`doc/kubernetes.md`).
- **`make tune`** — a broker built for your workload: the profile trained on it, the
  allocator and the lock policy measured on it.
- **Paging that holds while the data changes** — a local query pages by position: its
  `next`/`prev` links carry the query and the place of the page's last/first entity
  (`pageAfter` / `pageBefore`), so deleted entities or entities that stop matching never make
  a page skip or repeat one, and a deep page costs what the first does. A **distributed**
  query freezes its set in an EntityMap the broker creates itself (TS 104-175 § 9.6) and
  fetches each page with one request per Context Source. `entityMap=true` freezes a local set
  on request. The map is named in the `NGSILD-EntityMap` header, which a client may also send
  instead of `?entityMap=<id>`.

### Faster

- Requests that wait run as **coroutines** of the event loops, not on worker threads.
- **Subscriptions at scale** — a write is matched only against the subscriptions that can
  match it: +32 % with 1 000 subscriptions.
- **mongoc: a query by type** reads only the page it returns (an index on
  `{type, createdAt, _id}`): ×19.7 for a type that is 1 % of the store.
- An NGSI-LD-aware JSON parser: the core terms are an enum, not strings.
- **Deep pages**: a page at depth 1 000 by position instead of offset - ×3.3 on mongoc
  (3 485 → 11 301 req/s), ×65 on corDB (243 → 15 958). A page served from an EntityMap is one
  store call (one query on mongoc instead of one per entity).

### Changed behaviour

- **`--maxResponseSize`** (new): a query stops fetching at a byte budget - entity, temporal
  and distributed queries alike: a page shorter than `limit` with a correct `next` link, a
  temporal history cut as the instance cap cuts it (TS 104-176 § 6.4.7.3 pagination), a
  Context Source's answer read only up to the budget, or 403 TooManyResults where a partial
  answer is impossible. By default 1/16 of the memory budget; **no budget outside a container with a
  memory limit**, so nothing changes there.
- **The memory budget** counts anonymous memory (RssAnon + RssShmem), not the whole resident
  set: a persistent corDB is no longer refused for the size of its memory-mapped log. New
  metric `ngsild_memory_used_bytes`.
- **`--high-availability mongo`** refuses a temporal store inside the process
  (`--troe ramDB`): each instance would hold only part of the history.
- **The Docker `HEALTHCHECK`** asks `/version` instead of `/ngsi-ld/v1/types`.
- **Temporal representation:** the entity's `modifiedAt` (timescale) includes its
  attributes' updates.
- **Subscription / registration PATCH** follows TS 104-175 § 8.4.2: a first-level member
  is replaced whole.
- **Delete Entity** with an inclusive registration: a source answering 404 is not an error
  (204).
- **mongoc** drops its old `type_1` index at startup (replaced by `{type, createdAt, _id}`).
- **Service Execution**: a service name is unique within an entity - a registration that would
  give an entity the same name twice is refused (409), and an invocation by a name two older
  registrations share answers 409 instead of picking one. `scopeQ` selects by the entity's scope
  on registrations and grouped executions. Grouped and combined executions and Combined Service
  Templates refuse a member they do not know (400) instead of ignoring it.
- **Paged queries**: a local query's `next`/`prev` links carry `pageAfter` / `pageBefore`
  instead of `offset` (a client's own `offset` works as before). A distributed query with more
  than one page is served from an automatic EntityMap: its links carry `entityMap=<id>` with
  the original query, an entity that stops matching is left out of its page, a request on a map
  with a different query is refused (400), an expired map is recreated from the request; an
  automatic map answers 200 (201 only when the client asked for one).
  `--autoEntityMaps none|distributed|all` (default `distributed`) and `--entityMapMemory`
  (default 64 MiB) bound them.
- **Downgrading to 0.4.x is not supported once 0.5.0 has written to a mongoc database.** 0.5.0
  stores the system timestamps and attribute types once per entity; 0.4.x reads attributes
  0.5.0 has written back without `type` and `createdAt`. 0.4.x cannot detect this - do not run it
  on data 0.5.0 has written.
- **A store records its storage format**, and a broker refuses to start on a store written in a newer
  format than it knows: mongoc in each database (`metadata`, `{_id: "storageFormat", version}`),
  corDB in `<--dbDir>/_storageFormat`, timescale in its schema version. A database without one (0.4.x)
  is read as it is and given 0.5.0's (`doc/installation.md`, "Storage format").
- **A DB or TRoE plugin and the broker check each other's interface stamp** at load - a hash of the
  headers they share structs through - and refuse to start on a mismatch, naming both stamps. A
  broker and plugins built from different sources no longer load and corrupt memory
  (`doc/plugin-architecture.md`, "The DB plugin interface stamp").
- **The built-in HTTP server no longer shares its port** (`SO_REUSEPORT` is off): a second broker on
  the same port fails with "Address already in use" instead of taking part of the connections.
- **`make install`** replaces each installed file (a new file renamed over the old) instead of
  writing into it: a broker running from the installed plugins keeps running.
- **`coraine-build --list-features --json`**, and one `coraine-build: phase <name>` line per phase.
- **WebSocket works like HTTP**: a connection has no tenant nor any other NGSI-LD header - every
  message carries its own in `metadata`, and a message without `NGSILD-Tenant` is for the default
  tenant. An upgrade request carrying `NGSILD-Tenant`, `Link` or `NGSILD-Snapshot` is refused (400).
- **A request in flight when the broker stops** (built-in HTTP server) is answered as failed and
  freed; a notification in flight then is counted as failed.
- **Discovery** (`/attributes`, `/attributes/{attr}`, `/types`, `/types/{type}`): a core attribute's `id`
  is its full IRI (`https://uri.etsi.org/ngsi-ld/location`, `.../observationSpace`, `.../operationSpace`,
  ...), as TS 104 175 § 5.2.6.10.1 requires; `attributeName` stays compacted.
, default `/opt/seamware/etc`): where the broker
  looks for `bridges.json` and `contextSourceExtras.json` when no file is named.

### Fixed (a selection)

- A grouped Service Execution ignored `scopeQ` and ran the service on entities outside the
  scope.
- A GeoProperty with an altitude was refused (400) by corDB built against GEOS < 3.13
  (Ubuntu 24.04); the altitude is kept.
- A request arriving in the first milliseconds after start ran outside the worker pool.
- `make release` linked debug foundation libraries; every release build now checks it
  carries no debug code.
- A `>` in a query (`q=speed>20`) broke the pagination `Link` header; link values are now
  percent-encoded.
- `?entityMap=true` copied itself into the `next` link, creating a new map on every page.
- A registration with 14 or more `contextSourceInfo` entries crashed the broker on the first
  forwarded request (a request with more than 15 headers freed memory it did not own).
- cor:// client connections were not released when a thread ended (a buffer and an open socket
  per thread).
- Periodic and re-dispatched notifications sent a `Link` header from a buffer that had gone out of
  scope.
- Allocations were not 8-byte aligned (undefined behaviour; a fault risk for atomic accesses on
  arm64).
- The built-in HTTP server leaked each thread's pool of finished coroutines when the thread ended.
- A bridge's sample text was parsed in place: the plugin's buffer came back truncated, and a string
  literal crashed the broker.
- Without `--bridgeConfig`, a bridge plugin was not given the default configuration file the
  broker itself read (MQTT: "no server").
- The MQTT and Modbus bridges read at most 64 KiB of their configuration and ignored the rest.
- A forwarded request's response (body, status text, headers) pointed into its connection's buffer,
  which could be reused by another request or freed before it was read - distributed operations,
  forwarding, Service Execution executors, snapshots and the `@context` download.
- A forwarded request whose path and query were longer than about 450 characters failed (502).
- An HTTPS request through the multi client could wait for its full timeout with its answer already
  read (data left inside OpenSSL).
- Distributed discovery counted an attribute twice when a source answered its full IRI.
- An environment-variable prefix ending in `_` gave option variables a double underscore.
- A deleted Snapshot's store was never freed (corDB), nor its geo index cache (mongoc); deleting a
  Snapshot while corDB was writing its own snapshot of the store could read freed memory.
- Coroutines and connections still waiting when the built-in server stopped were never freed.
- The image's health check asked port 1026 whatever the broker was started with: a container broker
  on another `--port` was marked unhealthy. It now asks the broker's own port (`/live` on the health
  port when there is one).

## 0.4.0 — 2026-08-28

The first tagged release. Everything below already existed and had never carried a
version anyone could ask for by name — that is what this release is for, and why
the entry describes a surface rather than a diff.

### The broker

- **NGSI-LD, in full.** ETSI GS CIM 009 v1.9.1 — entities, subscriptions,
  registrations, batch operations, the temporal API, distributed operations across
  context sources, and JSON-LD `@context` handling.
- **Notifications over HTTP, HTTPS, MQTT and MQTTS.** MQTT QoS and protocol
  version are selectable per subscription through `endpoint.notifierInfo`
  (§ 7.2), and the MQTT broker may require TLS, a username and a password.
- **Written in C**, built with CMake. One process, no runtime, no JVM.

### Plugins, loaded at startup as shared libraries

- **Current state** — `mongoc` (MongoDB) and `corDB` (in-memory).
- **Temporal history** — `timescale` (TimescaleDB), `ramdb` (in-memory) and `none`.
- **API surfaces** — `admin`, for the endpoints that are not NGSI-LD: ops and
  administration, and **56 Prometheus metrics** on `/metrics` and
  `/admin/metrics` covering entity, batch, subscription, registration, context
  source and distributed-operation activity.

Which ones a build contains is a compile-time choice, and which ones it loads is a
run-time one.

Where coraine goes from here is on the
[roadmap](https://coraine.readthedocs.io/en/latest/roadmap/).
