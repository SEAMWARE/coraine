# Bridges and Channels

A **Channel** ties one endpoint of a foreign transport - an MQTT topic, a DDS
topic, service or action, a Modbus register - to one attribute of one NGSI-LD
entity. A **Bridge** is the transport instance that carries Channels: one DDS
participant, one MQTT connection. A value that arrives on the endpoint becomes
the attribute's value; a write to the attribute goes out on the endpoint.

> Not standard NGSI-LD. coraine implements this now; the concept goes to the
> ETSI TC DATA face-to-face in Athens, 20–22 October 2026, and anything
> normative will realistically follow in 2027. The names may change; the
> endpoint-scheme convention is the part most likely to survive.

## Three concepts, three clocks

| | What it is | Changes at | Over the API |
|---|---|---|---|
| **Capability** | a bridge plugin (`dds.so`, `mqtt.so`, `modbus.so`), named on `--bridges` | startup | not an object |
| **Bridge** | one transport instance - a DDS domain, an MQTT server | configuration, or the API | `GET`, `POST`, `PATCH`, `DELETE /ngsi-ld/ex/v1/bridges` |
| **Channel** | *this endpoint ↔ this attribute, this direction* | configuration | `GET /ngsi-ld/ex/v1/channels` |

`--bridges dds` makes the broker *able* to speak DDS, and brings up the plugin's own Bridge from the
configuration file; more Bridges of the plugin are created over the API ([below](#creating-changing-and-deleting-bridges)).
Plugins are never loaded at runtime and never inferred from configuration.

**A Channel is not a registration.** A registration says *another context
source holds this value; forward to it*. A Channel says *the broker holds the
value and a foreign wire carries a copy*. A value fetched only on demand (a
battery level that polling would drain) stays a registration.

## Configuring

```
coraine --bridges mqtt --bridgeConfig /etc/coraine/bridges.json
```

Where the file comes from:

| | File read | When it is missing or unreadable |
|---|---|---|
| `--bridgeConfig <file>` (env `CORAINE_BRIDGECONFIG`) | `<file>` | the broker exits |
| no `--bridgeConfig` | `/opt/seamware/etc/bridges.json` - `$SEAMWARE_ETC_DIR/bridges.json` when `SEAMWARE_ETC_DIR` is set and not empty | no Channels from a file; not an error |

`SEAMWARE_ETC_DIR` moves the default file as `SEAMWARE_PLUGIN_DIR` moves the plugins
([Installation - environment variables](installation.md#environment-variables)). Neither the `coraine`
package nor `make install` installs a `bridges.json`. Each bridge's `init()` is given the file the
Channels came from, whether named or found by default, and NULL when there is none.

`--bridgeConfig` is one JSON file: per plugin, the transport's own settings and
an `ngsild` section mapping endpoints to `(entityId, entityType, attribute)`.
For DDS the file has the format of Orion-LD's DDS configuration, so such a file works as it is - `dds.ddsmodule`
(eProsima's, every member of it handed to the DDS Enabler) becomes the Bridge, `dds.ngsild.topics` /
`.services` / `.actions` become Channels. Which members of `dds.ddsmodule.dds` decide what the
Enabler reaches - domain, transport, interfaces - is in [corDdsBridge](https://github.com/SEAMWARE-cor/corDdsBridge)'s README, *Reaching the DDS
system*. An MQTT example:

```json
{ "mqtt": { "server": { "uri": "mqtt://mosquitto:1883", "MQTT-Version": "mqtt5.0" },
            "ngsild": { "topics": {
              "plant/tank1/level": { "entityId": "urn:ngsi-ld:Tank:T1", "entityType": "Tank",
                                     "attribute": "level" } } } } }
```

Anything the file does not say has a default: direction
`both`, retention `mirror` (stored locally *and* put on the wire). Every
configured attribute exists from startup, with the value `"uninitialized"`
until the first sample.

Bridges, DataChannels and AssetChannels come **only** from this file - plus the Channels the broker makes
on a bridge's catch-all entity (`ngsild.defaultEntity`) for endpoints its transport discovers - and are
read over the API. The file's objects are not stored in the database: they are built from the file at
every start, and one the file no longer names is gone after the restart. Channels are also created,
changed and deleted over the API, and those are stored
([below](#creating-changing-and-deleting-channels)); a `DELETE` or a `PATCH` that moves a Channel is when
the broker calls a plugin's `channelDel`.

## What `GET` shows

```json
{ "id": "urn:ngsi-ld:Channel:loopback:P1", "type": "Channel",
  "bridgeId": "urn:ngsi-ld:ContextBridge:loopback",
  "channelKind": "topic", "channelDirection": "both", "channelTarget": "P1",
  "entity": { "id": "urn:M:1", "type": "Machine" }, "entityAttribute": "temperature",
  "retention": "mirror", "status": "available",
  "samplesIn": 0, "samplesOut": 0, "requestsWaiting": 0, "requestsNotWaited": 0 }
```

- **`status`** - a Bridge is `available`, or `unavailable` when its plugin
  was not named on `--bridges` - or, for one created over the API, when its plugin would not bring it up
  (`statusReason`, the plugin's words); a Channel is `available`, or `dormant` when it
  cannot carry (its Bridge is unavailable, or the transport refused it). A
  degraded object never stops the broker from starting; *"why is nothing
  arriving?"* is a `GET`, not a log hunt. A plugin can say so later, too, and
  why, in its own words (`channelStatusIn`, bridge ABI 12 -
  `COR_FEATURE_CHANNEL_STATUS_IN`): a resource its peer does not have, a peer
  that cannot be reached, a peer that is back.
- **What a Bridge carries** - `channels`, `dataChannels` and `assetChannels`:
  the ids of its Channels, DataChannels and AssetChannels in the request's
  tenant, so everything one Bridge does is one `GET`. A member only when it
  has one (`dataChannels` needs `COR_FEATURE_DATA_CHANNELS`, `assetChannels`
  `COR_FEATURE_ASSET_CHANNELS`).
- **Counters** - `samplesIn`, `samplesOut`, `requestsWaiting`,
  `requestsNotWaited`; on action Channels `goalsSent`, `goalCancelsSent`;
  `endpointDiscovered: true` once the transport found the endpoint (absent
  before, never `false`); `payloadsRefused` (the payload check, below). On the
  Bridge, `samplesDropped`. In memory, from the
  broker's start. Tests wait on these, never on a trace line.

## Creating, changing and deleting Channels

A Channel is created over the API too, and then it is **stored**: in the database of its tenant (the document
collection `channels`), brought up again at every start, until it is deleted. The Channels of the configuration
file live beside them, made from the file at every start as before; the API does not change those (409).

| Request | Answer |
|---|---|
| `POST /ngsi-ld/ex/v1/channels` | 201, `Location: /ngsi-ld/ex/v1/channels/{id}` |
| `PATCH /ngsi-ld/ex/v1/channels/{channelId}` | 204 - the members of the body replace the Channel's |
| `DELETE /ngsi-ld/ex/v1/channels/{channelId}` | 204 |

```json
{ "id": "urn:ngsi-ld:Channel:C1", "type": "Channel",
  "bridgeId": "urn:ngsi-ld:ContextBridge:loopback",
  "channelTarget": "P1", "channelKind": "topic",
  "entity": { "id": "urn:M:1", "type": "Machine" }, "entityAttribute": "temperature",
  "channelInfo": [ { "key": "qos", "value": "reliable" } ] }
```

- **The body** - the members `GET` shows that are not the broker's to report. Mandatory: `id` (a URI),
  `type` (`"Channel"`), `bridgeId`, `channelTarget`, `entity` (`id`, `type`), `entityAttribute`. Optional:
  `channelKind` (`topic`, the default; `service`, `action`), `channelDirection` (a topic's default `both`, a
  service's and an action's `out`), `retention` (`mirror`, the default; `relay`), `channelInfo` (the
  transport's `{"key", "value"}` pairs, as in the file) and, on an action, `notification` (its goals' default
  endpoint, as in the file). `entity.type` and `entityAttribute` are expanded with the request's @context.
  A counter, `status` or any other member: 400.
- **The checks** - those of the file: one endpoint one Channel, one attribute one writer, DataChannels and
  AssetChannels included (409 `Conflict`, naming the other); the same `id` twice is 409 `AlreadyExists`. The
  Bridge must be loaded (`--bridges`), else 400.
- **The bridge decides** - the Channel is handed to its bridge before it is stored; a bridge that will not
  carry it is a 400 with the bridge's own reason, and nothing is stored. A `PATCH` the bridge refuses
  leaves the Channel as it was, carried.
- **What it writes** - the Channel's entity and attribute are created at `POST`, as the file's are at start
  (`"uninitialized"`); a `DELETE` leaves them: the attribute is the entity's, as any other.
- **A `PATCH` keeps the counters**, and the entity attribute a moved Channel wrote stays where it is.
- **At start** - the stored Channels are loaded after the file's; one whose endpoint or attribute a file
  Channel has is left out, with a warning. A stored Channel whose bridge is not loaded is there, `dormant`,
  `statusReason` naming the bridge: a stored object never stops a start.
- **Tenants** - a Channel is its tenant's (`NGSILD-Tenant`); a `POST` creates the tenant, as an entity's does.
- **Build** - `COR_FEATURE_CHANNEL_CRUD` ([building](building-details.md#channel_crud)); off, the three routes
  answer 501 and nothing is read from the database at start.
- **DataChannels** and **AssetChannels** are created, changed and deleted the same way
  ([DataChannels](#creating-changing-and-deleting-datachannels),
  [AssetChannels](#creating-changing-and-deleting-assetchannels)); every such request, of any of the three,
  waits for the one before it - two at once could each find one endpoint free, and both take it.

## Creating, changing and deleting Bridges

A plugin named on `--bridges` brings up its own Bridge, from the configuration file: its alias is the plugin's
name (`urn:ngsi-ld:ContextBridge:mqtt`). More Bridges of the same plugin - a second MQTT server, another OPC UA
server - are created over the API, and then they are **stored**: in the default tenant's database (the
document collection `bridges` - a Bridge is the broker's, not a tenant's), up again at every start, until
deleted. The plugin's own Bridge is the file's; the API does not change it (409).

| Request | Answer |
|---|---|
| `POST /ngsi-ld/ex/v1/bridges` | 201, `Location: /ngsi-ld/ex/v1/bridges/{id}` |
| `PATCH /ngsi-ld/ex/v1/bridges/{bridgeId}` | 204 - `bridgeOptions` replaced |
| `DELETE /ngsi-ld/ex/v1/bridges/{bridgeId}` | 204 - its stored Channels, DataChannels and AssetChannels with it |

```json
{ "id": "urn:ngsi-ld:ContextBridge:plc2", "type": "ContextBridge",
  "plugin": "opcua",
  "bridgeOptions": { "server": { "url": "opc.tcp://plc2:4840" } } }
```

- **The body** - mandatory: `id` (`urn:ngsi-ld:ContextBridge:<alias>`, the alias of letters, digits, `_` and
  `-`), `plugin` (a plugin loaded with `--bridges`). Optional: `type` (`"ContextBridge"`), `bridgeOptions` (an
  object: the plugin's own settings, what its section of the configuration file holds - without `ngsild`: a
  Bridge's channels are created over the API, and a `bridgeOptions` with `ngsild` is a 400). A counter,
  `status` or any other member: 400.
- **The plugin decides** - it brings the Bridge up (`bridgeAdd`, bridge ABI 17) before it is stored; one that
  will not is a 400 with the plugin's own reason, and nothing is stored. A plugin without `bridgeAdd` carries
  its own Bridge only: 400. Those with it: `mqtt` ([MQTT bridge §3](mqtt-bridge.md#3-more-bridges---more-servers-more-clients)),
  `opcua` (corOpcuaBridge's README, "More Bridges"), `modbus` ([Modbus bridge §4.1](modbus-bridge.md#41-more-devices---more-bridges))
  and `aas` (corAasBridge's README, "More Bridges" - one Bridge per `server.url`: an Operation goes to the Bridge of its server). The alias of a Bridge that is there - the plugin's own included - is 409.
- **Channels on it** - `bridgeId` names it, as any Bridge (`POST /ngsi-ld/ex/v1/channels`, `dataChannels`,
  `assetChannels`).
- **A `PATCH`** changes `bridgeOptions`, nothing else (`plugin` or `id`: 400). The plugin rebuilds the
  transport instance with them (`bridgeUpdate`) and is handed every channel of the Bridge again - one that was
  `dormant` too, `available` again when the plugin takes it. Options the plugin refuses: 400 with its reason,
  and the Bridge as it was, its channels carried. A plugin without `bridgeUpdate`: 422.
- **A `DELETE`** brings the Bridge down (`bridgeDel`, its ports closed first) and deletes its stored Channels,
  DataChannels and AssetChannels, of every tenant, with it - an AssetChannel's Service Registrations too. The
  entities they wrote stay.
- **At start** - the stored Bridges are loaded before any channel, and brought up after the plugins' `init()`;
  one whose plugin is not loaded, or will not come up, is there, `unavailable`, with the reason - and its
  channels `dormant`, saying so. A stored Bridge whose alias a loaded plugin has is left out, with a warning.
- **Build** - `COR_FEATURE_BRIDGE_CRUD` ([building](building-details.md#bridge_crud)), which needs
  `COR_FEATURE_CHANNEL_CRUD`; off, the three routes answer 501. Every such request waits for the one before it,
  as the channels' do.

## Behaviour

- **Transport first.** A write to an attribute an outbound Channel carries is
  sent BEFORE anything is stored, and a refusal stores nothing: 400 for a
  value that does not fit the topic's type, 503 for a topic not yet announced,
  422 (`goalRejected`) for a rejected goal, 504 for an unanswered one (and the
  goal is cancelled). In a multi-attribute write or a batch the refused part
  is left out and the rest written (207). The entity mirrors the wire.
- **Services** (DDS, broker as client): the write invokes; the reply lands in
  the same attribute. `?ddsSync=true` (or `--ddsSync`) waits for the reply,
  up to `--ddsSyncTimeout` (default 200 ms, or the file's `syncTimeoutMs`).
- **Actions** (DDS, broker as client): each goal is an instance of the
  attribute (`datasetId urn:goal:<id>`) with its feedback, status and result.
  Goals are also served at `/ngsi-ld/ex/v1/channels/{id}/goals`
  (`POST`, `GET`, `GET …/{goalId}`, `DELETE …/{goalId}` to cancel). Progress is
  notified as an ordinary NGSI-LD `Notification` to the goal's own endpoint,
  else the Channel's default, else the Bridge's. This representation is
  provisional until ETSI's Service Execution lands.
- **No echo.** A sample that arrived on a transport is not published back out
  of it.
- **Catch-all entity**, on unless the file says `"ngsild": { "defaultEntity": false }`:
  endpoints no Channel claims are stored on `urn:ngsi-ld:<bridge>:default`
  (for DDS `urn:ngsi-ld:dds:default`, type `DDS`), one attribute per endpoint,
  inbound only. The attribute's IRI is `@vocab` + the endpoint
  (`rt/chatter` → `…/default-context/rt/chatter`).
- **Overlap with registrations**: a mirroring Channel and an `exclusive` or
  `redirect` registration may not claim the same attribute; `inclusive` and
  `auxiliary` never conflict.

## The payload check

A bridge may refuse what a client writes to an attribute one of its Channels,
DataChannels or AssetChannels maps, before anything of the write is sent or stored
(`BridgeDriver.payloadCheck`, bridge ABI 13 - `COR_FEATURE_CHANNEL_CHECKS`):

- **Refuse only.** The bridge is handed the endpoint, the attribute (expanded)
  and the value as the client wrote it (the default instance, as the
  application's own JSON - on a merge, the fragment), and answers yes or no.
  A refusal is 400 (`BadRequestData`, the bridge's reason in `detail`); a
  check that fails is a refusal too, 503 (the bridge could not check the
  value). Only the attribute is refused, never the write around it: a write of
  that attribute alone fails and nothing is written; in a multi-attribute write
  or a batch that attribute is left out and reported, and the other attributes
  and entities are written (207). The value is never changed.
- **Optional, per bridge.** A bridge without one costs a write one test of a
  flag. A transport that refuses a wrong value itself (DDS) needs none - a
  Channel writes transport first.
- **Which attributes.** A Channel's own; for a DataChannel, the attributes its
  mapping names, of every entity whose id fits one of its id templates
  (`urn:ngsi-ld:BikeStation:{Number}` fits `urn:ngsi-ld:BikeStation:7`); for
  an AssetChannel, the attributes its last model made. The endpoint the
  bridge is handed is the channel's - for an AssetChannel's attribute, the
  node it was made from (`ns=2;s=P17.Pressure`), or the model's root for one
  made of no one node (a Relationship, a container's).
- **Clients only.** What the bridge itself writes - a sample, a DataChannel's
  record - is not checked.
- **`payloadsRefused`**, on the Channel, the DataChannel and the AssetChannel:
  the writes its bridge refused.

The loopback bridge's `"payloadCheck"` (`{ "<endpoint>": "number" |
"refuse:<reason>" | "error" }`) is the reference implementation.

## DataChannels

A Channel is one endpoint, one attribute of one entity. A **DataChannel** is
one endpoint whose samples are **records** - a row of a CKAN resource, a line
of a CSV file: a JSON object, one member per column - and each record becomes
one or more entities, the entity id taken from a column. It is not a Channel:
it names no entity and no attribute, claims none, and has its own listing.
Inbound only. In the file, a bridge's `dataChannels` section, one entry per
endpoint:

```json
{ "ckan": { "server": { "url": "https://data.boston.gov" },
            "ngsild": { "dataChannels": {
              "44c931aa-4577-4caa-a8f2-ed1e38263e70": {
                "channelInfo": [ { "key": "pageSize", "value": "100" } ],
                "idEncoding": "merge",
                "entities": [
                  { "type": "BikeStation", "id": "urn:ngsi-ld:BikeStation:{Number}",
                    "attributes": {
                      "name":       { "column": "Name" },
                      "totalDocks": { "column": "Total_docks", "as": "number" },
                      "location":   { "point": { "longitude": "Longitude", "latitude": "Latitude" } },
                      "inDistrict": { "relationship": "urn:ngsi-ld:District:{District}" } } },
                  { "type": "District", "id": "urn:ngsi-ld:District:{District}",
                    "attributes": { "name": { "column": "District" } } } ] } } } } }
```

- **`id`** is a template: `{Column}` is the column's value. A record with no
  value in a column the id names makes no entity of that kind; the others it
  names are still made.
- **`idEncoding`** - how a value goes into an id or a Relationship's object:
  - `merge` (the default): each character outside `[A-Za-z0-9._-]` becomes
    `_` (`South Boston` -> `South_Boston`). Values that differ only there name
    one entity, and their records are merged into it.
  - `percent`: each byte outside `[A-Za-z0-9._-]` becomes `%XX`
    (`South Boston` -> `South%20Boston`). Two different values never name the
    same entity.
- **`attributes`**:
  - `{ "column": ... }` a Property; `"as"` converts the value: `number`,
    `integer` (a whole number: `"15"`, `15.0`), `float`, `boolean`
    (`yes`/`true`/`y`/`1`, `no`/`false`/`n`/`0`), `string`, `datetime` (ISO
    8601, normalised to UTC - a DateTime value), `json` (a string holding JSON,
    parsed);
  - `{ "point": { "longitude": ..., "latitude": ... } }` a GeoProperty Point
    from two columns; `{ "geo": ... }` a GeoProperty from one column: `"lat, lng"`
    (latitude first) or GeoJSON, an object or its text;
  - `{ "relationship": <template> }` a Relationship;
  - `{ "json": ... }` a JsonProperty, `{ "vocab": ... }` a VocabProperty,
    `{ "languageMap": ... }` a LanguageProperty (the column an object of language
    to text);
  - `{ "value": <JSON> }` a Property whose value is always that - no column, no
    `observedAt`;
  - `"unitCode"` with `column` or `value`.

  An absent, null or empty column, or a value that does not convert, leaves the
  attribute out. Names and types are expanded as a Channel's are.
- **`scope`** on an entity: a template, the entity's scope (`"/garden/{Zone}"`).
  The `/` of the template stay; what a column puts in is encoded as an id is. A
  column without a value: no scope, the entity is still made.
- **`otherColumns`**: `"property"` - every column the mapping does not use
  becomes a Property of its own name on the first entity the record makes;
  `"none"`, the default, drops them. `otherColumns` in the bridge's `ngsild`
  section is the default for its DataChannels, a DataChannel's own replaces it.
  Never an other column: a name starting with `@` (the bridge's own, as an IoT
  Agent's `@deviceId`), `id`, `type`, a name NGSI-LD does not allow (§ 5.2.2.3), a
  column with no value, and a name the mapping made an attribute of already.
- **The write** is one batch upsert per record, `options=update`, local: the
  entities are created when they are not there, their mapped attributes
  replaced, other attributes left alone - with the checks, notifications and
  temporal events of `POST /entityOperations/upsert`, each entity on its own:
  one the broker refuses does not take the record's others with it.
- **`observedAt`** is the record's time, when its bridge gives one (CKAN: the
  `timeColumn`); without one, no `observedAt`.
- **No owner.** A DataChannel claims no attribute: two DataChannels, or a
  DataChannel and a Channel, may write the same attribute, and the last write
  wins (TRoE keeps the earlier values). One endpoint is a Channel's or a
  DataChannel's, never both - naming it as both is fatal at start.
- **`GET /ngsi-ld/ex/v1/dataChannels`** (and `/{id}`, the id
  `urn:ngsi-ld:DataChannel:<bridge>:<endpoint>`): the bridge, the endpoint,
  `channelInfo`, `idEncoding`, `otherColumns` when it is `"property"`, the mapping
  (`recordEntities`, its entity types and attribute names compacted with the
  request's @context - the file's as the file wrote them), `status` and
  `statusReason` (a bridge reports them with `channelStatusIn`), and `recordsIn`
  (records that wrote an entity), `recordsRefused` (not an object, no entity id,
  every entity refused) and `entitiesWritten`.
- **`channelDirection`**: `"in"` (the default) or `"both"` - write-back. A
  client's write to an attribute the DataChannel maps (an entity whose id fits
  one of its `id` templates, an attribute of that entity's mapping) is published
  to the bridge first, as a record: the columns of the id template, read back
  out of the entity id (as strings, percent-decoded), and the attribute's column
  with the written value - `urn:ngsi-ld:Lamp:{room}-{@deviceId}` written
  `on: true`, `on` from the column `state` ->
  `{"room": "hall a", "@deviceId": "l1", "state": true}`. Stored only when the
  bridge takes it: a refusal answers 400, 422 or 503 and stores nothing; in a
  write of several attributes, or a batch, that attribute is left out (207).
  Only a `column` attribute is written back - any other a write-back
  DataChannel maps answers 422. A record coming in on the DataChannel is never
  published back. Two such DataChannels whose `id` templates both fit the
  entity's id (two bridges each making `urn:ngsi-ld:Light:{@deviceId}` for
  their own devices): the write goes to the one whose record last wrote the
  entity; until one has, since the start, to the first that fits. `"both"` needs `"idEncoding": "percent"` and no two
  placeholders side by side in an `id` (`{a}{b}`): an id that does not read back
  is refused at start (the DataChannel is skipped). The bridge is handed the
  endpoint with the direction (`BridgeDirectionBoth`); the listing shows
  `channelDirection` and `recordsOut` (records published) for such a one.
  `COR_FEATURE_CHANNEL_WRITE_BACK`.

`COR_FEATURE_DATA_CHANNELS`; without it, a `dataChannels` section is warned
about and ignored, and `GET /dataChannels` answers 501. The first bridge built
on it is CKAN's (`ckan.so`, `corCkanBridge`).

### Creating, changing and deleting DataChannels

As a Channel: a DataChannel created over the API is **stored** - in the database of its tenant (the document
collection `dataChannels`), brought up again at every start, until it is deleted - beside the file's, which the
API does not change (409).

| Request | Answer |
|---|---|
| `POST /ngsi-ld/ex/v1/dataChannels` | 201, `Location: /ngsi-ld/ex/v1/dataChannels/{id}` |
| `PATCH /ngsi-ld/ex/v1/dataChannels/{dataChannelId}` | 204 - the members of the body replace the DataChannel's |
| `DELETE /ngsi-ld/ex/v1/dataChannels/{dataChannelId}` | 204 |

```json
{ "type": "DataChannel",
  "bridgeId": "urn:ngsi-ld:ContextBridge:ckan",
  "channelTarget": "44c931aa-4577-4caa-a8f2-ed1e38263e70",
  "idEncoding": "percent",
  "recordEntities": [ { "type": "BikeStation", "id": "urn:ngsi-ld:BikeStation:{Number}",
                        "attributes": { "name": { "column": "Name" } } } ],
  "channelInfo": [ { "key": "pageSize", "value": "100" } ] }
```

- **The body** - the members `GET` shows that are not the broker's to report, in the file's vocabulary:
  `recordEntities` is the file's `entities`. Mandatory: `type` (`"DataChannel"`), `bridgeId`, `channelTarget`,
  `recordEntities`. Optional: `idEncoding`, `otherColumns` (the bridge's `otherColumns` when not said),
  `channelDirection`, `channelInfo`, and `id` - which is made of the bridge and the endpoint
  (`urn:ngsi-ld:DataChannel:<bridge>:<endpoint>`): another one is a 400. A counter, `status` or any other
  member: 400; a mapping the file would refuse: 400, with the same reason.
- **Names** - the entity types and attribute names of `recordEntities` are expanded with the request's
  @context, and stored expanded; `GET` compacts them with its own.
- **A `PATCH` cannot change `bridgeId` or `channelTarget`** (400): they are in the id - a DataChannel on
  another endpoint is another DataChannel. It keeps the counters; the bridge is handed the endpoint again,
  with the new `channelInfo` and direction, and one it refuses leaves the DataChannel as it was, carried.
- **The checks** - one endpoint one Channel, DataChannel or AssetChannel (409 `Conflict`); a DataChannel of
  that id already (the endpoint a DataChannel's, the file's included) is 409 `AlreadyExists`. The Bridge must
  be loaded (`--bridges`), else 400; a bridge that will not carry it is a 400 with its own reason, and
  nothing is stored.
- **A `DELETE`** - out of the database, the bridge stops carrying the endpoint (`channelDel`), and the
  endpoint is free for a Channel or another DataChannel. The entities its records made stay.
- **At start**, **tenants** and **build** - as a Channel's: loaded after the file's (one on an endpoint the
  file has is left out, with a warning), `dormant` when its bridge is not loaded, a `POST` creates the tenant,
  `COR_FEATURE_CHANNEL_CRUD` (with `COR_FEATURE_DATA_CHANNELS`).

## AssetChannels

A source whose data is a **model** - an Asset Administration Shell and its submodels, an OPC UA object and
its components - is neither a Channel nor a DataChannel: one asset is a tree with types, meaning and
references, and becomes a graph of entities, with Relationships where the model has references.

```json
{ "opcua": { "ngsild": { "assetChannels": {
    "ns=2;s=Press17": { "entities": "natural", "attributeLayout": "attributes" } } } } }
```

The bridge hands the model over on the endpoint as a neutral node tree, `{ "model": ... }`, then
`{ "values": [ ... ] }` as values change; which nodes become entities (`entities`: `"natural"` or rules - no
default), what a container becomes (`attributeLayout`), where a node's meaning goes (a `semanticId`
sub-Property), the ids, and the write (a DataChannel's batch upsert) are in
[asset-channels.md](asset-channels.md). `GET /ngsi-ld/ex/v1/assetChannels` (and `/{id}`, the id
`urn:ngsi-ld:AssetChannel:<bridge>:<endpoint>`) lists them. `COR_FEATURE_ASSET_CHANNELS`; without it, an
`assetChannels` section is warned about and ignored, and `GET /assetChannels` answers 501. One endpoint is
a Channel's, a DataChannel's or an AssetChannel's, never two of them.

### Creating, changing and deleting AssetChannels

As a DataChannel: an AssetChannel created over the API is **stored** - in the database of its tenant (the
document collection `assetChannels`), brought up again at every start, until it is deleted - beside the
file's, which the API does not change (409).

| Request | Answer |
|---|---|
| `POST /ngsi-ld/ex/v1/assetChannels` | 201, `Location: /ngsi-ld/ex/v1/assetChannels/{id}` |
| `PATCH /ngsi-ld/ex/v1/assetChannels/{assetChannelId}` | 204 - the members of the body replace the AssetChannel's |
| `DELETE /ngsi-ld/ex/v1/assetChannels/{assetChannelId}` | 204 |

```json
{ "type": "AssetChannel",
  "bridgeId": "urn:ngsi-ld:ContextBridge:opcua",
  "channelTarget": "ns=2;s=Press17",
  "assetEntities": [ { "from": "object", "typeDefinition": "ns=3;i=1002", "type": "Press" },
                     { "from": "object", "typeDefinition": "ns=3;i=1010", "type": "HydraulicUnit" } ],
  "attributeLayout": "subAttributes",
  "channelInfo": [ { "key": "publishingInterval", "value": "500" } ] }
```

- **The body** - the members `GET` shows that are not the broker's to report, in the file's vocabulary:
  `assetEntities` is the file's `entities` (`"natural"` or the rules). Mandatory: `type` (`"AssetChannel"`),
  `bridgeId`, `channelTarget` (the model's root), `assetEntities`. Optional: `attributeLayout` (`attributes`,
  the default), `channelDirection` (`in`, the default; `both`), `channelInfo`, and `id` - which is made of the
  bridge and the model's root (`urn:ngsi-ld:AssetChannel:<bridge>:<endpoint>`): another one is a 400. A
  counter, `status` or any other member: 400; a mapping the file would refuse: 400, with the same reason.
- **Names** - the entity type of each rule is expanded with the request's @context, and stored expanded;
  `GET` compacts it with its own. An entity's id has the type's short name
  ([asset-channels.md § 3](asset-channels.md#3-an-assetchannel)): `urn:ngsi-ld:Press:Press17`, whichever
  @context named `Press`.
- **The entities come with the model** - the bridge hands the model over when it has it; a `POST` writes
  none itself.
- **A `PATCH` cannot change `bridgeId` or `channelTarget`** (400): they are in the id. The AssetChannel is
  changed in place - its counters, its status and the model it keeps go on. The bridge is handed the model's
  root again, with the new `channelInfo` and direction; one it refuses leaves the AssetChannel as it was,
  carried. A new mapping (`assetEntities`, `attributeLayout`) maps the model the AssetChannel keeps **before
  the 204**: its entities written, its operations' Service Registrations made what the new mapping says, and
  other AssetChannels whose references now point elsewhere mapped again - as a new model would, without
  counting one (`modelsIn`). What only the old mapping made - an entity, an attribute - is left alone, as for
  a node a model no longer has. No model yet: the next one is mapped with the new mapping.
- **The checks** - one endpoint one Channel, DataChannel or AssetChannel (409 `Conflict`); an AssetChannel of
  that id already (the file's included) is 409 `AlreadyExists`. The Bridge must be loaded (`--bridges`), else
  400; a bridge that will not carry it is a 400 with its own reason, and nothing is stored.
- **A `DELETE`** - out of the database, the bridge stops carrying the model's root (`channelDel`), and its
  operations' Service Registrations are deleted at once: a service with no channel cannot run. The entities
  its models made stay.
- **At start**, **tenants** and **build** - as a Channel's: loaded after the file's (one on an endpoint the
  file has is left out, with a warning), `dormant` when its bridge is not loaded, a `POST` creates the tenant,
  `COR_FEATURE_CHANNEL_CRUD` (with `COR_FEATURE_ASSET_CHANNELS`).

## Key limits

- Client side only: the broker never answers a DDS request or executes a goal.
- The file makes one Bridge per plugin (its format cannot name a second); more are made over the API, by a
  plugin that can (`bridgeAdd`, bridge ABI 17).
- An MQTT Channel's topic is exact - no `+` / `#` wildcards.
- The plugin contract is `corBridge/BridgeDriver.h`: append-only, with an ABI
  version handshake; a feature compiled out of the broker is a NULL pointer,
  never a `#if` inside the struct.
- A bridge is handed each channel with its type - Channel, DataChannel or
  AssetChannel (`channelTypedAdd`, bridge ABI 15) - and may refuse a type it does
  not carry: the channel is then `dormant`, with the bridge's reason.
- A bridge may ask the broker to serve a port for it, where a device is the
  client (`httpListen`, bridge ABI 16): plain HTTP, every request handed to the
  bridge - no NGSI-LD route and no authentication on that port.
- Each bridge is its own repository (`corDdsBridge`, `corMqttBridge`,
  `corModbusBridge`); the `.so` installs as
  `/opt/seamware/plugins/bridge/<name>.so`.

Per transport: [DDS](dds.md), [MQTT](mqtt-bridge.md), [Modbus](modbus-bridge.md).

The full reference: [bridge-channels-details.md](bridge-channels-details.md).
How it came about: [history](history/bridge-channels.md).
