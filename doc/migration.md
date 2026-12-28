# Migrating a database to coraine

A migration moves what another broker holds - entities, subscriptions, context source registrations,
and the temporal history - into coraine's stores, with the identities and the system timestamps it
had there.

It has two halves that meet in one intermediate representation, the **migration stream**:

```
  source database            READER                     STREAM                 WRITER                       target stores
 ─────────────────     ──────────────────────     ───────────────────     ─────────────────────     ─────────────────────────
 Orion-LD  MongoDB ──▶ tools/migrate/           ──▶                   ──▶ coraine-import       ──▶ current state: mongoc | corDB
 Orion-LD  TRoE    ──▶   orionldExport.py           one JSON record       (the broker's code    history:       timescale | corDB
 Orion     MongoDB ──▶   orionExport.py             per line, expanded     and store plugins)
                       (one reader per source)      NGSI-LD
```

A reader knows its source and nothing about coraine's storage. The writer, `coraine-import`, is a
program of its own, linked against the broker's libraries and loading the broker's store plugins: it
knows nothing about any source, and what it stores is always what the current broker stores. The
broker itself carries no import code.

```console
tools/migrate/orionldExport.py --mongo mongodb://localhost:27017 --db orion \
                               --troe 'host=localhost user=postgres password=...' --out stream.ndjson
coraine-import -db corDB --dbDir /var/lib/coraine --troe corDB --file stream.ndjson
```

**Where the readers are.** In the source, `tools/migrate/`; installed - the `coraine` .deb and the container image -
`/opt/seamware/tools/migrate/`, with the core `@context` the readers use (`ngsi-ld-core-context-v1.9.jsonld`), and
`coraine-import` in the `PATH`. The .deb Recommends what they run on (`python3`, `python3-pymongo`,
`python3-psycopg`). The image holds no Python (56 MB, for a one-off); the readers of an image's version run outside it:

```console
c=$(docker create quay.io/seamware/coraine:<version>) && docker cp $c:/opt/seamware/tools/migrate ./migrate && docker rm $c
docker run --rm -v $PWD:/work -w /work python:3.14-slim sh -c \
  'pip install -q pymongo "psycopg[binary]" && migrate/orionldExport.py --mongo mongodb://orion-mongo:27017 --db orion --out stream.ndjson'
```

`coraine-import` takes the broker's store options, by the broker's names (`--database`/`-db`,
`--troe`, and each plugin's own: `--dbDir`, `--dbName`, `--dbHost`, `--troeName`, ...) and `--file`
(`-` = stdin). It writes the stream, prints a report on stderr (its log is stdout) and exits: 0 when
every record was imported, 1 when any was refused. Then the broker is started the usual way on the
same stores. The importer and a broker never share a store: the import runs before the broker starts.

`coraine-import` is built with `COR_FEATURE_MIGRATE` (on by default); off, it is not built.

## Step by step

1. **Stop the writes to the source.** What is written after the export is not in the stream. A
   deployment that cannot stop can export once, import, and export + import again what changed -
   but a record already imported is refused the second time (see 5), so a second pass is for new
   entities, not for changed ones.
2. **Export.** From a checkout of this repository, with the source's MongoDB (and its TRoE
   PostgreSQL, for the history) reachable:

   ```console
   pip install pymongo psycopg            # psycopg only for the history
   tools/migrate/orionldExport.py --mongo mongodb://orion-mongo:27017 --db orion \
                                  --troe 'host=orion-pg user=postgres password=...' \
                                  --out stream.ndjson
   ```

   | Option | Meaning | Default |
   |---|---|---|
   | `--mongo` | MongoDB URI of the current state | `mongodb://localhost:27017` |
   | `--db` | the database-name prefix the deployment ran with (`-db`) | `orion` |
   | `--troe` | libpq connection string of the TRoE server, without `dbname`; `none`: no history | none |
   | `--troeDb` | the TRoE database-name prefix | the `--db` prefix |
   | `--tenants` | comma-separated tenants (`default` or `''` for the default tenant) | all |
   | `--noCurrent` | leave the current state out (history only) | |
   | `--out` | the stream file | stdout |

   What the exporter leaves out says so on stderr ([Reading an Orion-LD database](#reading-an-orion-ld-database)).
3. **Import**, into the stores the broker will run on, with the broker NOT running on them:

   ```console
   coraine-import --database mongoc --dbHost mongo --troe timescale --troeHost pg --file stream.ndjson
   coraine-import --database corDB  --dbDir /var/lib/coraine --troe corDB      --file stream.ndjson
   ```

   | Option | Meaning | Default |
   |---|---|---|
   | `--file` | the stream (`-` = stdin) | |
   | `--database` | the DB plugin, and that plugin's own options (`--dbHost`, `--dbDir`, ...) - as the broker's | the broker's |
   | `--troe` | the TRoE plugin (`none`: no history imported), and its own options - as the broker's | `none` |
   | `--apiPlugins` | API plugins to load, comma-separated - as the broker's. `ngsiv2` for a stream with subscriptions that notify in NGSIv2's formats (what the [Orion reader](#subscriptions) writes): the broker refuses such a subscription without the NGSIv2 API plugin, and so does the import. Only loaded: their routes are not served, their options not taken; a plugin that needs the broker itself (`admin`) does not load | none |
   | `--bridges` | bridge plugins to load, comma-separated - as the broker's. `mqtt` for a stream with subscriptions that notify over MQTT (`mqtt[s]://`): the broker refuses such a subscription without the MQTT bridge, and so does the import. Only loaded: no transport is brought up, nothing published, their options not taken | none |
   | `--traceLevels` | trace levels (a debug build) | none |

   ```console
   coraine-import --database mongoc --dbHost mongo --apiPlugins ngsiv2 --file stream.ndjson
   ```

   The report, on stderr:

   ```
   import of stream.ndjson:
     entities                        3 imported,      0 refused
     subscriptions                   3 imported,      0 refused
     registrations                   1 imported,      0 refused
     temporal entity events          4 imported,      0 refused
     temporal instances              8 imported,      0 refused
     created rows (history)          1 written,       0 failed
   ```

   Exit code 0: everything was imported. 1: something was refused - each refused record is named
   above the report by its line in the stream and the reason:

   ```
   stream.ndjson:3: entity: entity type 'Room' is not expanded - the stream must hold expanded NGSI-LD (full IRIs, core terms short)
   ```
4. **Start the broker** on the same stores, the usual way, and compare: the number of entities per
   type (`GET /ngsi-ld/v1/types?details=true`), the subscriptions, the registrations, and a few
   entities' temporal evolution against the source.
5. **A refused record** is not written, and the others are: the import does not stop at the first
   one. Fix those lines of the stream (or the reader) and import a stream of just them. A record
   that is already in the target store is refused too - an import never overwrites - so importing
   the whole stream again refuses everything that went in the first time.

### In a container

`coraine-import` is in the image beside `coraine`:

```console
docker run --rm -v $PWD:/migrate --network <the stores' network> --entrypoint coraine-import \
       quay.io/seamware/coraine:<tag> --database mongoc --dbHost mongo --file /migrate/stream.ndjson
```

On Kubernetes, a one-off **Job** before the broker starts, on the broker's stores - for a persistent
corDB the same volume the broker's StatefulSet mounts (a ReadWriteOnce volume: run the Job with the
StatefulSet at zero replicas, then scale it up). Not an initContainer: it would run again at every
restart of the pod, and a second import refuses everything and exits 1.

## The stream

One JSON object per line ([NDJSON](https://github.com/ndjson/ndjson-spec)), version 1:

```json
{"kind":"header","format":"coraine-migration","version":1,"source":"orion-ld"}
{"kind":"registration","tenant":"","data":{ ...a ContextSourceRegistration... }}
{"kind":"subscription","tenant":"","data":{ ...a Subscription... }}
{"kind":"entity","tenant":"t1","data":{ ...an Entity... }}
{"kind":"temporalEntity","tenant":"","data":{"id":"urn:E1","type":"https://ex.org/T","op":"created","at":"2024-01-02T03:04:05.123Z"}}
{"kind":"temporalInstance","tenant":"","data":{"id":"urn:E1","type":"https://ex.org/T","attr":"https://ex.org/speed","op":"modified","instance":{ ... }}}
```

| member | |
|---|---|
| `kind` | `header` (optional, first line), `entity`, `subscription`, `registration`, `temporalEntity`, `temporalInstance` |
| `tenant` | the tenant; `""` or absent: the default tenant |
| `data` | the record, in NGSI-LD's own representation - below |

The data is **NGSI-LD as the API represents it, with every name expanded** (full IRIs; a core term
such as `location` may stay short) - nothing of any broker's storage - whatever the source. That makes
the stream readable without coraine and close to what an ETSI neutral export format will have to carry.

- **entity** - an Entity, normalized, with its system attributes: `createdAt` / `modifiedAt` on the
  entity, on every attribute instance and on every Sub-Attribute. A multi-instance attribute is an
  array, each instance with its `datasetId`.
- **subscription** - a Subscription, with `id`, `createdAt`, `modifiedAt`, and in `notification`
  the counters a GET shows: `timesSent`, `timesFailed`, `lastNotification`, `lastSuccess`,
  `lastFailure`. A `q` names attributes by IRI with the dots of the IRI written `%2E` (in a q a dot
  separates an attribute from its sub-attribute).
- **registration** - a ContextSourceRegistration, with `id`, `createdAt`, `modifiedAt`.
- **temporalEntity** - an entity-level history event: `op` `created` | `replaced` | `deleted`, at `at`.
- **temporalInstance** - one attribute instance of the history: the entity's `id` and `type`, the
  attribute `attr`, `op` `created` | `modified` | `replaced` | `deleted`, and the `instance` with its
  `instanceId`, `createdAt`, `modifiedAt` (a deletion: `deletedAt`) and `datasetId`.

The writer imports the records in the order they come; the history is written in batches of 500
events, one transaction each. A reader therefore writes the registrations first (an exclusive or
redirect registration is refused over local entities that hold what it claims), and the
`temporalEntity` records before the `temporalInstance` records of the same entity.

## Names: expanded, always

The importer expands nothing and takes no @context. Every name that NGSI-LD expands - an entity type,
an attribute name, a Sub-Attribute name, a VocabProperty's vocab, the names in a subscription's
`entities`, `watchedAttributes` and `notification.attributes`, in a registration's `information`, a
history record's `type` and `attr` - must be an absolute IRI (`http://`, `https://`, `urn:`) or an
NGSI-LD core term. Anything else - `Room`, `temperature`, a compact IRI such as `ex:humidity` - means
the stream is not expanded: **the record is refused**, and the report names the term. The member names
inside a compound value are the application's own JSON and are not checked.

An Orion-LD database stores names expanded (core terms short), so the Orion-LD reader writes them as
they are. A reader for a source that does not expand names expands them itself (below).

## What the API refuses, the import refuses

Every record goes through the checks a request body goes through, before anything else: a member
named twice in one JSON object, and an **empty array `[]`** anywhere in it - an entity's Property
value at any depth included - refuse the record, with the API's own reason:

```
stream.ndjson:3: entity: an empty array is not valid NGSI-LD input
```

An empty array is no value in NGSI-LD, as JSON null is none, so neither the API nor the import stores
one; inside a JsonProperty's `json` (JSON taken verbatim) both take it. An empty object `{}` is a value:
`"value": {}` or `{"a": {}}` is imported as it is, returned as it was, and can be written back through
the API unchanged. Orion-LD stored a Property value as it was sent, empty arrays included; such an
entity is refused and has to be fixed in the stream: the empty array left out, or the attribute made a
JsonProperty if the value is JSON to keep as it is.

## How the writer writes

`coraine-import` loads the DB and TRoE plugins, brings the stores and the caches the create routines
consult up as the broker does, and writes every record through the code a live write goes through:

| record | written by |
|---|---|
| entity | the conversion a create runs - JSON-LD expansion, `ldNormalizeInput`, `ldCheckEntity`, `ldApiEntityToDbModel` - then `db.entityCreate`. The system timestamps are taken out before the conversion and put back on the DB model after it, on the entity, every instance and every Sub-Attribute; the driver then stores them its own way (once per entity where an attribute's equal the entity's). |
| subscription | the service routine of `POST /subscriptions`, `postSubscriptions`, in-process - its validation, the stored `q`, `status`, `jsonldContext` - with the request clock at the source's `createdAt`; then `db.subscriptionUpdate` for `modifiedAt` and `db.subscriptionStatsFlush` for the counters |
| registration | `postCsourceRegistration` the same way; `modifiedAt` set on the stored registration as a PATCH sets it (`db.registrationUpdate`) |
| temporalEntity, temporalInstance | the instance converted like an entity's, as an event of the TRoE plugin carrying the source's `instanceId` and `createdAt` (`TroeEvent.instanceId`, `createdAtNs`). A plugin with `TroeDriver.historyImport` takes them there (`--troe corDB`), any other through its live event entry points (`TroeDriver.eventList` - timescale), where a live write leaves both unset and the plugin generates them |

So no storage format is written by anything but the plugin that owns it - mongoc's documents, corDB's
log, snapshots and history log, timescale's tables - and a change to one of them needs no change here.
Nothing a live write does besides storing happens: no notification, no forwarding to a registration,
no history for the current state - corDB, which records history at its own write sites, is told not
to (`corNgsild.troeSkip`, as a Snapshot's capture tells it). The history is what the stream's
`temporal*` records say:

- **corDB** (`TroeDriver.historyImport`): the entity events at their time, every instance with the
  source's instanceId, createdAt, modifiedAt and observedAt, into corDB's history index and history log
  (`hist-N.cor`), as the temporal API's own writes are - not through them (they give an instance a new
  id and the request's time). A deletion becomes the tombstone a live deletion writes: the attribute's
  type (the record's, else the type of the attribute's last instance), `urn:ngsi-ld:null`, `deletedAt`.
- **timescale**: one transaction per batch; an imported instance keeps its instanceId and createdAt.

**An entity the stream gives no history.** With a TRoE store, an entity of the stream's current state
that no `temporal*` record names gets the history a create writes: its `created` event at its
createdAt, and an instance of each attribute as it is now, at the instance's own createdAt and
modifiedAt (the value it holds is the one it has had since its modifiedAt), its instanceId generated
by the store. The report counts them (`created rows`). An entity the stream has history for - even a
history record that was refused - gets what the stream holds and nothing more.

**Why not the API.** A create through the API cannot keep `createdAt`, `modifiedAt`, a subscription's
counters or an instance's `instanceId` - the broker sets them, as it must. **Why not the files.**
Writing mongoc documents or corDB log records from outside would be a second copy of each format, to
be kept in step with the broker forever. **Why not an import route on a serving broker.** A route that
lets a client set system timestamps is a hole in what a broker guarantees about them; a migration is a
run of its own, on stores nothing else is using yet.

## What is kept

| | kept | notes |
|---|---|---|
| entity id, type(s), scope, expiresAt | yes | an entity past its expiresAt is imported, and expires as any other |
| attribute values, every attribute type, datasetId instances, Sub-Attributes, observedAt, unitCode | yes | |
| createdAt / modifiedAt - entity, instance, Sub-Attribute | yes | a level without its own gets the level above's |
| tenants | yes | the source's tenant names, lowercased as coraine names tenants; a name coraine cannot have (letters, digits and `_`, at most 42 characters - [Multi-tenancy](installation.md#multi-tenancy)) fails the import of its records |
| subscription id, every member, createdAt, modifiedAt | yes | `status` is recomputed (it is computed, never stored); `isActive: false` is kept |
| subscription counters - timesSent, timesFailed, lastNotification, lastSuccess, lastFailure | yes | |
| registration id, every member, createdAt, modifiedAt | yes | |
| history - instanceId, createdAt, modifiedAt, observedAt, deletions, deleted entities | yes | timescale and corDB |
| history of an entity the stream has none for | its created row | see above |
| registration counters | no | the source keeps none in its database |
| a subscription's subordinate subscriptions (distributed) | no | recreated by the broker from the registrations |
| hosted / cached @contexts | no | not yet |

An import goes into **empty** stores: a record whose id is already there is refused, never overwritten,
and a history batch with an instanceId already there is refused as a whole (corDB looks for the first
instance of each attribute of the batch - the one a re-import repeats).

## Reading an Orion-LD database

`tools/migrate/orionldExport.py` (Python 3; `pymongo` for the current state, `psycopg` 3 or `psycopg2`
for the history) reads an Orion-LD deployment's databases and writes the stream. It reads, per tenant:

| Orion-LD | read from | becomes |
|---|---|---|
| current state | MongoDB `<db>` (default tenant) and `<db>-<tenant>`; collections `entities`, `csubs`, `registrations` | entity, subscription, registration records |
| history (TRoE) | PostgreSQL `<db>` and `<db>_<tenant>`; tables `entities`, `attributes`, `subAttributes` | temporalEntity, temporalInstance records |

The conversions, in short: a stored key's `=` is a `.` of the expanded name; epoch-second timestamps
become ISO 8601; an attribute's `value` becomes the member its type names (`object`, `languageMap`,
`vocab`, `json`); `md` entries become `observedAt`, `unitCode` and Sub-Attributes; `@datasets`
instances join the default instance in an array; `csubs` become Subscriptions (`ldQ` → `q`, the
stored geo-expression → `geoQ`, `count` → `timesSent`, `headers` → `receiverInfo`, `status`
`paused`/`inactive` → `isActive: false`); `contextRegistration` becomes `information` + `endpoint`;
history rows become instances by their `valueType`, sub-attribute rows join their attribute's instance,
`opMode` `Create`/`Append` → `created`, `Update` → `modified`, `Replace` → `replaced`, `Delete` →
`deleted`.

Not exported, each said on stderr: NGSIv2 subscriptions in `csubs` (an ObjectId `_id`), the `casubs`
collection, and history rows of an entity whose type neither the history nor the current state knows.
A history value is what the history table kept: an integral number comes back as an integer, and
attribute types that table does not record come back as Properties.

A tenant whose name coraine cannot take (letters, digits and `_`, at most 42 characters -
[Multi-tenancy](installation.md#multi-tenancy)) - an Orion-LD tenant `site-1`, say - is renamed with
`--rename`, a JSON file `{"tenants": {"site-1": "site_1"}}`; a new name coraine cannot take either is refused
(exit code 2, nothing written). Not renamed, its records are left out, said on stderr with their count, and
the exit code is 1. The longest name is the target's: 63 - 18 - the length of its `--dbName` (42 with `cor`, and
always 42 for corDB) - `--tenantMax` gives it, when the target's `--dbName` is another.

`--scan` writes, instead of the stream, the tenants of the current state, each with its entity count and its
`tenantName` - `valid` (false: it needs a rename) and `renamedTo` (what `--rename` makes of it, else null):

```json
{ "source": "orion-ld",
  "tenants": { "":     { "entities": 120, "tenantName": { "valid": true,  "renamedTo": null } },
               "site-1": { "entities": 40, "tenantName": { "valid": false, "renamedTo": "site_1" } } } }
```

## Reading an Orion (NGSIv2) database

`tools/migrate/orionExport.py` (Python 3, `pymongo`) reads an Orion deployment's MongoDB, as Orion's
published database model describes it, and writes the stream: the entities, then the subscriptions, as NGSI-LD
Subscriptions that notify as NGSIv2 notifies ([Subscriptions](#subscriptions)). NGSIv2 registrations are reported,
not written ([Not migrated](#not-migrated)). An entity migrated this way is served by both of the
broker's APIs - NGSI-LD and, with the NGSIv2 API plugin (`--apiPlugins ngsiv2`), NGSIv2 - as **one
dataset**: the plugin answers in NGSIv2 what the migration stored as NGSI-LD.

```console
tools/migrate/orionExport.py --mongo mongodb://orion-mongo:27017 --scan --context ctx.jsonld > scan.json
tools/migrate/orionExport.py --mongo mongodb://orion-mongo:27017 --context ctx.jsonld --rename rename.json \
                             --relationships refRoom,refBuilding --idRule 'urn:ngsi-ld:{type}:{id}' \
                             --contextUrl https://example.org/ctx.jsonld --out stream.ndjson
coraine-import --database mongoc --dbHost mongo --apiPlugins ngsiv2 --bridges mqtt --file stream.ndjson
coraine --database mongoc --dbHost mongo --apiPlugins ngsiv2 --bridges mqtt --defaultUserContext https://example.org/ctx.jsonld
```

| Option | Meaning | Default |
|---|---|---|
| `--mongo` | MongoDB URI | `mongodb://localhost:27017` |
| `--db` | the database-name prefix Orion ran with (`-db`) | `orion` |
| `--tenants` | comma-separated services (`default` or `''` for the default one) | all |
| `--context` | the @context - a file or a URL - that gives every short name its long name | |
| `--contextUrl` | the URL the broker knows that @context by (its `--defaultUserContext`): a migrated subscription with a type pattern names it (`jsonldContext`), as its pattern matches the type by the short name. `coraine-import` fetches it, as the broker does for a new subscription: unreachable during the import, such a subscription is refused (`subscription jsonldContext '<url>' could not be fetched`) | `--context`, when that is a URL |
| `--vocab` | expand a name the @context does not define with its `@vocab` (else the core context's) | off |
| `--rename` | a JSON file of the entity types, attribute names, metadata names and tenants to rename (below) | none |
| `--tenantMax` | the target's longest tenant name: 63 - 18 - the length of its `--dbName` | 42 |
| `--relationships` | comma-separated attribute names (the NGSIv2 ones) whose values name entities: they become Relationships | none |
| `--idRule` | how an NGSIv2 id becomes an NGSI-LD id - a template of `{id}`, `{type}`, `{servicePath}`, `{scope}` | `{id}` |
| `--idRuleAll` | apply `--idRule` to every id, the ones that are URIs already too | off |
| `--scan` | write a JSON report instead of the stream | |
| `--out` | the stream (or report) file | stdout |

Exit code 0: everything the stream is for was written. 1: something was left out, each said on stderr.

### Names: one @context for both APIs

NGSIv2 expands nothing; NGSI-LD names every entity type, attribute and Sub-Attribute by IRI. The reader
expands every entity type, attribute name and metadata name - and every NGSIv2 attribute type that becomes a
`valueType` (below) - with the @context given (`--context`). The broker then runs with the same @context as
its default user context (`--defaultUserContext`): the NGSIv2 API expands the names of NGSIv2 requests with it
and compacts its answers with it, so NGSIv2 clients keep their short names and NGSI-LD clients see the same
entities by the same IRIs.

A name of the NGSI-LD core context (`location`, `DateTime`, `Relationship`, ...) stays short, as the core
context cannot be overridden. A name the @context does not define is an error: its entities are not written,
and stderr names it with its count. Whether such a name may instead be expanded through the context's `@vocab`
is the end user's choice - `--vocab`, off by default. We do not recommend it: `@vocab` gives any word an IRI,
typos included, and the IRI it gives is one nobody chose.

### Names NGSI-LD does not allow: renamed

NGSI-LD restricts entity type, Property and Relationship names (TS 104 175 § 5.2.2.3): a Unicode letter, then
letters, digits and `_` - or `prefix:name`, both halves so. NGSIv2 allows far more: `temp-in`, `co2.level`,
`1stFloor` are NGSIv2 names and no NGSI-LD names. No encoding helps (`a.b` is no IRI either; an IRI starts with
a scheme and a `:`), and NGSI-LD's `q` could not name such an attribute. Such a name is renamed: the user picks
the new name, and `--rename` gives the reader the renames, in a JSON file keyed as the scan is:

```json
{ "entityTypes":    { "Air-Sensor": "AirSensor" },
  "attributeNames": { "temp.in": "tempIn", "co2-level": "co2Level" },
  "metadataNames":  { "cal-date": "calDate" },
  "tenants":        { "t2": "site_two" } }
```

A new name is expanded like any other (it needs its long name in the @context, or `--vocab`); a new name that
is no NGSI-LD name is refused (exit code 2, nothing written). A name that is no NGSI-LD name and is not renamed
leaves its entities out, each name said on stderr with its count. Two attributes of one entity renamed to one
name leave that entity out. `--relationships` names the NGSIv2 attributes, before renaming.

`tenants` renames a service: coraine's tenant names are letters, digits and `_`, at most 42 characters
([Multi-tenancy](installation.md#multi-tenancy)) - Orion's service names always are, unless longer. A new tenant
name coraine cannot take is refused (exit code 2); a service whose name it cannot take, not renamed, is left
out, said on stderr.

### Ids: URIs, by a rule the data owner picks

An NGSI-LD entity id is a URI, and it is the entity's whole key; an NGSIv2 entity is keyed by its id, type and
service path together, and its id is any string. `--idRule` turns each NGSIv2 id that is not a URI into one:
a template of `{id}`, `{type}`, `{servicePath}` and `{scope}` (the service path with `:` for each `/`; an empty
one leaves no `::` behind). An id that is a URI already is kept - with `--idRuleAll` the rule applies to it too.

- `urn:ngsi-ld:{type}:{id}` - the type inside the id, as NGSI-LD ids usually are
- `urn:ngsi-ld:{type}:{scope}:{id}` - and the service path, when the same id and type live under several

A rule that gives two NGSIv2 entities one id is refused: nothing of that service is written, and stderr names
the id and the entities. A rule whose result is no URI leaves that entity out. `--scan` reports both for the
rule given, before anything is written.

A Relationship's target is renamed with the same rule: the NGSIv2 id it holds is looked up among the
migrated entities (the same service path first, then the type that a `ref<Type>` name names); a target that
names no migrated entity is kept when it is a URI and refused otherwise.

### The conversion

| Orion | NGSI-LD |
|---|---|
| `_id.id` | `id`, by `--idRule` |
| `_id.type` | `type`, expanded |
| `_id.servicePath` | `scope` (the root `/`: no scope) |
| an attribute of type `Number`, `Text`, `Boolean`, `StructuredValue`, any other | Property |
| `DateTime` (stored as epoch seconds) | TemporalProperty, `dateTimeValue` |
| `geo:point`, `geo:line`, `geo:box`, `geo:polygon` (`"lat, lon"` points) | GeoProperty, GeoJSON (`[lon, lat]`): Point, LineString, Polygon, Polygon |
| `geo:json` | GeoProperty, as it is |
| NGSIv1's `"lat, lon"` with metadata `location` `WGS84` | GeoProperty Point (the metadata dropped) |
| a geo type with metadata `ignoreType: true` | Property, its value as it is |
| an attribute named in `--relationships` | Relationship (an array of ids: ListRelationship) |
| an attribute of type `Relationship` whose value names entities of the migration or URIs | Relationship (an array of them: ListRelationship); naming none, a Property with `valueType` `Relationship` |
| a value null, holding an empty array anywhere, or an array of one | JsonProperty, `json` the value as it is (an NGSI-LD Property's array of one is its element) |
| metadata | Sub-Attributes, converted the same way; `TimeInstant` stays a Sub-Attribute of that name |
| metadata `unitCode`: a string, on an attribute that becomes a Property | `unitCode` |
| metadata `unitCode`: on any other attribute (NGSI-LD gives only a Property and a ListProperty a `unitCode`), or a value no string | the Sub-Attribute `https://uri.fiware.org/ns/v2#unitCode` (the NGSIv2 API plugin shows it as the metadata `unitCode`) |
| `creDate`, `modDate` (entity, attribute) | `createdAt`, `modifiedAt` (a Sub-Attribute gets its attribute's) |
| `expDate` (transient entities) | `expiresAt` |
| one database per service: `<db>`, `<db>-<service>` | tenants |

**The NGSIv2 attribute type** is kept so that the entity reads back through the NGSIv2 API as it was. That
API types an attribute without `valueType` by its form: a Property or JsonProperty by its JSON value (`Number`,
`Text`, `Boolean`, `StructuredValue`, `None`), a TemporalProperty `DateTime`, a GeoProperty `geo:json`, a
Relationship or ListRelationship `Relationship`. Where that gives the NGSIv2 type back, nothing more is stored; any other type -
an application's own (`Temperature`), `Text` on a null value, `geo:point` - becomes the attribute's
`valueType`, expanded like any name (`geo:*` stays as it is). An attribute made a Relationship gets no
`valueType` from NGSIv2's `Text`. A GeoProperty with `valueType` `geo:point`, `geo:line`, `geo:polygon` or `geo:box`
reads back through NGSIv2 as that type's `"lat, lon"` points. An entity written through the NGSIv2 API
(`POST /v2/entities`) is converted the same way.

### Subscriptions

Each subscription of `csubs` becomes an NGSI-LD Subscription that notifies as it did: in NGSIv2's formats, with the
NGSIv2 API plugin's extensions (corNgsiV2's README, "Notifications in NGSIv2's formats"). They are written after the
entities, so nothing of the import notifies. Importing them needs the plugin: `coraine-import --apiPlugins ngsiv2`;
the MQTT ones need the MQTT bridge too (`--bridges mqtt`), on the importer and on the broker.

| Orion (`csubs`) | NGSI-LD |
|---|---|
| `_id` (an ObjectId) | `id` `urn:ngsi-ld:Subscription:<the ObjectId's hex>`; its NGSIv2 notifications carry the hex as `subscriptionId`, as Orion's did |
| `description` | `description` |
| `entities[]`: `id` | `id`, by `--idRule`: the ids of the migrated entities it names (several: one selector each); none yet, the rule's |
| `entities[]`: `id` with `isPattern` | `idPattern`; `.*`: none. Under an `--idRule` that changes ids, an anchored pattern (`^`, `$`) gets the rule's text around `{id}` (optional, unless `--idRuleAll`); an unanchored one finds the NGSIv2 id inside the new one as it is |
| `entities[]`: `type` | `type`, expanded; none: `*` (any type) |
| `entities[]`: `type` with `isTypePattern` | `x-ngsiv2-typePattern`, and `jsonldContext` `--contextUrl` (the pattern matches the short name); `.*`: `type` `*` |
| `servicePath` | `/#`: none; `/`: `!scope` in `q` (the entities with no Scope); any other: `scopeQ`, as it is |
| `conditions` | `watchedAttributes`, expanded |
| `expression.q`, `expression.mq` | `q`: NGSI-LD's q, as the NGSIv2 API translates them (`(q);(mq)` with both), the names expanded and renamed |
| `expression.georel`, `geometry`, `coords` | `geoQ`, on any GeoProperty (`geoproperty` `*`), as the NGSIv2 API translates them (`box` a Polygon, `coveredBy` `within`) |
| `altTypes` | `notificationTrigger` and `x-ngsiv2-notifyOn`: `entityCreate` `entityCreated`, `entityDelete` `entityDeleted`, `entityUpdate` `entityUpdated`, `entityChange` `entityUpdated` + `x-ngsiv2-notifyOn`; none: `entityCreated`, `entityUpdated` + `x-ngsiv2-notifyOn` |
| `notifyOnMetadataChange` | `x-ngsiv2-notifyOn`: `false` `valueChange`, else `change` |
| `jexlExpression` | `x-ngsiv2-jexlExpression`, as it is: an entity is notified only if it is `true` for it (the NGSIv2 API plugin evaluates it) |
| `throttling` (> 0) | `throttling` |
| `expiration` (not the "never" value) | `expiresAt` |
| `status` `inactive` | `isActive` false |
| `status` `oneshot` | `oneshot` true - notifies once, then paused, until a PATCH sets `isActive` true ([api-walkthrough](api-walkthrough.md#5-subscribe)) |
| `maxFailsLimit` | `x-ngsiv2-maxFailsLimit` |
| `format` | `notification.format` `x-ngsiv2-<format>` |
| `attrs` | `notification.attributes`, expanded; with `blacklist` (`exceptAttrs`): `notification.omit` - every attribute but these |
| `onlyChanged` | `notification.x-ngsiv2-onlyChangedAttrs` |
| `covered` (with `attrs`) | `notification.x-ngsiv2-covered` |
| `metadata` | `notification.x-ngsiv2-metadata`: `*` and the builtin ones (`dateCreated`, `dateModified`, `previousValue`, `actionType`) as they are, a metadata by its name (`--rename`) |
| `reference` | `notification.endpoint.uri` |
| MQTT: `reference` (`mqtt[s]://host:port`), `topic`, `user`, `passwd` | `notification.endpoint.uri` `mqtt[s]://[user[:passwd]@]host:port/<topic>` - the topic as it is, a leading `/` kept (`/rooms/temp`: `mqtt://host:1883//rooms/temp`). Published as NGSIv2 publishes: the notification alone, no TS 104 243 envelope |
| MQTT: `qos` | `notification.endpoint.notifierInfo` `MQTT-QoS`; and `MQTT-Version` `mqtt3.1.1`, the version Orion publishes with |
| MQTT: `retain` | `notification.endpoint.notifierInfo` `MQTT-Retain` `true` |
| MQTT, `custom` (`mqttCustom`): `topic`, `payload`, `json`, `ngsi` | `notification.endpoint.x-ngsiv2-mqttCustom`: the topic and the template, as they are; the endpoint's uri has the topic up to its first macro (`/rooms/${id}`: `mqtt://host:1883//rooms/`) |
| Kafka: `reference`, `kafkaTopic` | `notification.endpoint.uri`: `kafka://host[:port][,host[:port]]/<topic>` |
| Kafka: `key`, `user`, `passwd`, `saslMechanism`, `securityProtocol` | `notification.endpoint.notifierInfo`: `Kafka-Key`, `Kafka-User`, `Kafka-Password`, `Kafka-SASL-Mechanism`, `Kafka-Security-Protocol` |
| Kafka, `custom` (`kafkaCustom`): `kafkaTopic`, `key`, `headers`, `payload`, `json`, `ngsi` | `notification.endpoint.x-ngsiv2-kafkaCustom`: the topic, the key and the template, as they are; the endpoint's uri has the topic up to its first macro, `_` when it starts with one |
| `timeout` | `notification.endpoint.timeout`; custom: `x-ngsiv2-httpCustom.timeout` |
| `custom`: `headers`, `qs`, `method`, `payload`, `json`, `ngsi` | `notification.endpoint.x-ngsiv2-httpCustom`, as they are (`ngsi`'s `md`: `metadata`), JEXL in the macros included; a `reference` with macros is its `url`, the endpoint's `uri` its scheme and host |
| `contextReferences` (custom) | in the template (`x-ngsiv2-httpCustom`, `x-ngsiv2-mqttCustom`, `x-ngsiv2-kafkaCustom`): an `id` with no macro the NGSI-LD id of the entity it names, by `--idRule` (one), a `type` with no macro renamed (`--rename`); one with macros as it is |
| `count` | `notification.timesSent` - as in the database: Orion writes its counters there every `-subCacheIval` seconds (60), not when it stops |
| `lastNotification`, `lastSuccess`, `lastFailure` | the same, as DateTimes |

Dropped: `lastFailureReason`, `lastSuccessCode` (NGSI-LD's Subscription has neither), `failsCounter` (the broker
counts from 0 after a restart too), `statusLastChange`.

**Not migrated**, each said on stderr with its reason, and in the scan (`notMigrated`): a subscription that

- notifies NGSIv1 (`format` `JSON`, `legacy` or none)
- has a `jexlExpression`, or a custom template's macro, naming an attribute or a metadata that `--rename` renames:
  the JEXL is not rewritten (`${co2-level}`, `hum > 50` with `hum` renamed)
- has a `contextReferences` id that names several migrated entities
- notifies over Kafka with a `user` and no `saslMechanism`, or a `reference` that is not `kafka://host[:port]`
- notifies over MQTT with a `user` or `passwd` that holds `:`, `@` or `/` (the endpoint URI carries them as they are)
- names an entity type, attribute or metadata that has no NGSI-LD name and is not renamed, or no long name
- has a `q` or `mq` NGSI-LD's q cannot say (a value with a double quote; a quoted, dotted attribute name), or a
  geo-query NGSI-LD's cannot
- has a type pattern and no `--contextUrl`, or an anchored id pattern under an `--idRule` that needs the type or the
  service path the subscription does not fix

The q and geo-query translation is `tools/migrate/v2Q.py`, the NGSIv2 API plugin's (corNgsiV2 `src/v2Q.c`,
`src/v2Geo.c`) in Python; `tools/migrate/test/v2QVectors.json` holds the cases both must translate alike.

### The scan

`--scan` reads everything the export would and writes, per service, a JSON report - what a front end (c3) asks
the user about before the export:

- every entity type, attribute name, metadata name, attribute type and metadata type, with its count, its long
  name and `needsOne`: true when the export would need a long name the @context does not give
- for an entity type, attribute name and metadata name also `validName` (false: no NGSI-LD name, it needs a
  rename) and `renamedTo` (what `--rename` makes of it, else null); `longName` and `needsOne` are for the name the
  export writes
- the service's own name, `tenantName`: `valid` (false: no coraine tenant name, it needs a rename) and
  `renamedTo` (what `--rename`'s `tenants` makes of it, else null)
- the service paths; how many ids are not URIs; the id rule's results that are no URIs, and its collisions
- every `ref*` attribute (and each one of `--relationships`, and each of NGSIv2 type `Relationship`): how often its
  value names a migrated entity, how often it is a URI
- how many values become JsonProperties (null, holding an empty array, an array of one)
- the entities the export would leave out, and why
- the subscriptions: the count, per notification format, per protocol (http, mqtt, kafka), how many use custom
  notifications and which parts (`headers`, `qs`, `method`, `payload`, `json`, `ngsi`), `mq`, `jexlExpression`,
  `altTypes`; how many the export would migrate (`migrated`), and the ones it would not, by id, each with its
  reasons (`notMigrated`)
- the registrations: the count

### Not migrated

- **NGSIv2 registrations** - their providers speak NGSIv2 (or NGSIv1), which NGSI-LD forwarding does not reach;
  NGSI-LD registrations take their place. The count is reported.
- **The NGSIv2 subscriptions that cannot notify as they did** - [Subscriptions](#subscriptions).
- NGSIv1 attributes with an id (`name()id` keys): the entity is left out, said on stderr.
- `lastCorrelator`, `attrNames`, `mdNames`, `location` (the geo index): Orion's own bookkeeping.

## Readers to come

A reader is a program that writes the stream; the writer does not change for a new source.

- **History kept outside the broker** - CrateDB or PostgreSQL tables written by a history service of
  an NGSIv2 deployment. A reader per layout, writing `temporalEntity` / `temporalInstance` records;
  where the source has no instance ids, the reader omits `instanceId` and the TRoE plugin generates them.
- **An ETSI neutral export format.** Once ETSI TC DATA defines one, a reader from it (and, for
  exports, a writer to it) - the stream already holds the same content: expanded NGSI-LD with system
  attributes.

## Not yet

- @contexts (hosted, cached) of the source.

## Testing

- `test/funcTests/cases/migrate_import.test` imports `test/funcTests/fixtures/migrate/orionld-stream.ndjson`
  into the suite's store (mongoc or corDB) and timescale and reads everything back through the API - the
  created row of the entity without history included - then a stream that is not expanded and a second
  import.
- `test/funcTests/cases/migrate_import_cordb_troe.test` imports the same stream into corDB with
  `--troe corDB`: the history as the source had it, nothing on top, the created row, the same after a
  restart (the history log), a second import refused.
- `tools/migrate/test/orionldE2E.sh` is the whole chain: it fabricates an Orion-LD deployment (MongoDB
  and PostgreSQL databases named `migtest*`), reads it with `orionldExport.py`, checks the stream is the
  functest's fixture, imports it with `coraine-import` into corDB + timescale and into mongoc + timescale, and checks both
  read back alike and as `orionldE2E.expected` says. It needs a python with `pymongo` and `psycopg`
  (`PYTHON=`), and drops only the `migtest*` databases it made. `COR_MONGO_HOST`/`COR_MONGO_PORT` and
  `COR_TROE_HOST`/`COR_TROE_PORT`/`COR_TROE_USER` (+ `PGPASSWORD`) say where the stores are, as for the functests.
- `test/funcTests/cases/migrate_import_orion.test` imports `test/funcTests/fixtures/migrate/orion-stream.ndjson` -
  what `orionExport.py` writes for the made-up Orion deployment below - into the suite's store (mongoc or corDB)
  and reads it back through the API: the ids by the id rule, the scope, the names expanded, the valueTypes, the
  TemporalProperties and JsonProperties, the renamed Relationship target, every system timestamp. Its subscriptions
  are refused, each said: they notify in NGSIv2's formats, and the suite loads no NGSIv2 API plugin.
- `tools/migrate/test/orionE2E.sh` is the NGSIv2 chain: it fabricates an Orion MongoDB (`migtestv2*`,
  `orionFabricate.js`), checks the scan, checks what the export refuses (an id rule that is not injective, a name
  without a long one, the subscriptions that cannot be migrated - service t3 - each for its reason), exports it with
  `orionContext.jsonld` and checks the stream is the functest's fixture, imports it into corDB and into mongoc with
  the NGSIv2 API plugin (`V2_PLUGIN=`, default `/opt/seamware/plugins/api/ngsiv2.so`), reads both back through
  NGSI-LD and NGSIv2, the subscriptions included, and updates an entity: the migrated subscriptions notify its
  receiver (a normalized notification, a custom PUT, a covered simplifiedKeyValues). Alike on both stores, and as
  `orionE2E.expected` says.
- `tools/migrate/test/v2QTest.py` runs `v2QVectors.json` through `tools/migrate/v2Q.py`; with
  `--c <harness>` through the NGSIv2 API plugin's own translation too (corNgsiV2's `make vectors` builds the
  harness and runs it, in its CI).
