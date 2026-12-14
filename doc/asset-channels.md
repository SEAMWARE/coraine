# AssetChannels - a source model as a graph of entities

**Status:** built in the broker (§ 7 steps 1-3): the Bridge listing what it carries, the payload check (§ 2.1, [bridge-channels.md](bridge-channels.md#the-payload-check)), and the AssetChannel - its object, its listing, the mapping (§ 3) and the node tree a bridge hands over (§ 3.3), `COR_FEATURE_ASSET_CHANNELS`. The OPC UA bridge (§ 7 step 4) is [corOpcuaBridge](https://github.com/SEAMWARE-cor/corOpcuaBridge). Operations as services (§ 4): `COR_FEATURE_ASSET_CHANNEL_SERVICES`.

A [Channel](bridge-channels.md) ties one endpoint to one attribute; a [DataChannel](bridge-channels.md#datachannels)
makes each record of an endpoint one or more entities. Neither fits a source whose data is a **model**: an
Asset Administration Shell with its submodels, an OPC UA server's objects. There one asset is a tree of
elements, typed and with meaning attached (a semanticId, a type definition), with references across it -
and it becomes a **graph of entities**, with Relationships where the model has references. An AssetChannel
is that mapping.

## 1. Three shapes of data, three channel types

| | One message, one reading | Becomes | Type |
|---|---|---|---|
| **Signal** | one value: a DDS topic sample, an OPC UA variable, a Modbus register | one attribute of one entity | Channel |
| **Record** | a flat object of fields: MQTT JSON (an IoT agent's measures), a Kafka message, a CKAN row | an entity or a few, a field per attribute | DataChannel |
| **Model** | a tree with types, meaning and references: an AAS shell and its submodels, an OPC UA object and its components | a graph of entities and Relationships | **AssetChannel** |

Three types, not one with a sub-type: their members differ (an attribute and an entity; a column mapping
and an id template; a model root and node rules), and a type whose members depend on a sub-type is what
OpenAPI describes worst - and what every client must branch on (decided 2026-10-16).

## 2. What the three share

Every channel type is the same base, and adds its own members:

| Member | |
|---|---|
| `id`, `type` | `urn:ngsi-ld:<Type>:<bridge>:<endpoint>`; `Channel`, `DataChannel`, `AssetChannel` |
| `bridgeId` | the Bridge that carries it - every channel points to its Bridge |
| `channelTarget` | the endpoint the Bridge reads: a topic, a register, a resource id, a model root |
| `channelInfo` | the endpoint's settings, the bridge's own (key, value) |
| `channelDirection` | `in` (the default), or `both`: write-back - a client's write goes to the source first (a DataChannel's record fragment, an AssetChannel's node; a Channel's own `in`/`out`/`both`) |
| `status`, `statusReason` | `available`, `dormant`, and why (`channelStatusIn`) |
| counters | what came in, what was refused - each type its own |

In OpenAPI: one base schema, each type `allOf` it. The Bridge lists what it carries - its Channels,
DataChannels and AssetChannels - so "everything this bridge does" is one request without one polymorphic
collection. (Channel and DataChannel have these members today - `channelTarget` both - the base makes it a
rule for every type.)

### 2.1 The payload check

A bridge may check what a client writes to an attribute one of its channels maps - Channel, DataChannel
and AssetChannel alike - before the broker stores it:

- **Refuse only.** The check answers yes or no; a no stores nothing, and the client gets 400 with the
  bridge's reason. It never changes the payload.
- **Optional, per bridge.** A bridge without a check costs nothing. One whose transport already refuses a
  wrong value (DDS: the DDS enabler rejects a sample that is not exact; a Channel writes transport first)
  does not need one - the check would be the same work twice, and throughput lost. It is for a source
  whose rules the broker would otherwise not see: an inbound-only channel (a client's write is not sent to
  the source), a model's types (OPC UA DataType, AAS `valueType`).
- **On the PATCH path,** only for the attributes a channel maps: one lookup for every other attribute,
  none when compiled out. Its own `COR_FEATURE_CHANNEL_CHECKS`, sized before it becomes a declared
  switch; an entry of the bridge ABI, NULL for a bridge without one. Not the Channel's owner rule: an
  owner decides *who* writes, the check *what* may be written.

## 3. An AssetChannel

The first bridge is OPC UA's (decided 2026-10-17):

```json
{ "opcua": { "server": { "url": "opc.tcp://press-17.acme.example:4840" },
             "ngsild": { "assetChannels": {
               "ns=2;s=Press17": {
                 "entities": [
                   { "from": "object", "typeDefinition": "ns=3;i=1002", "type": "Press" },
                   { "from": "object", "typeDefinition": "ns=3;i=1010", "type": "HydraulicUnit" } ],
                 "attributeLayout": "attributes" } } } } }
```

An AAS one, the same members:

```json
{ "aas": { "server": { "url": "http://aas-server:8081" },
           "ngsild": { "assetChannels": {
             "https://acme.example/ids/aas/press-17": {
               "entities": "natural",
               "attributeLayout": "subAttributes" } } } } }
```

- **The endpoint** (`channelTarget`) - the model's root: an OPC UA NodeId; an AAS shell's or submodel's id.
- **`entities`** - which nodes become entities. The data's owner decides, per channel; there is no default,
  and a channel without `entities` is refused:
  - `"natural"` (working name): the source's own units - each node of kind `object` (OPC UA), `shell` or
    `submodel` (AAS); its entity type the node's `typeName`, else its kind capitalized (`Shell`);
  - rules: by the node's kind (OPC UA `object`; AAS `shell`, `submodel`, `collection`) and optionally its
    meaning (OPC UA `typeDefinition`; AAS `semanticId`). Each rule names the entity type; the first rule a
    node matches wins. Nodes no rule names are not entities: their content goes into the entity above them
    (the root's, when the root is no entity, is dropped).
- **The entity id** - the node's own id when it is an IRI (AAS ids are: `https://acme.example/ids/aas/press-17`
  is a valid NGSI-LD id as it is); else `urn:ngsi-ld:<type>:<the names from the root to the node>` - the
  type's short name (an IRI's last segment: `https://example.org/Press` -> `Press`) - each
  byte outside `[A-Za-z0-9._-]` as `%XX` (`urn:ngsi-ld:HydraulicUnit:Press17:Unit1`). An id names one
  thing: a model in which two entity nodes have the same id (an AAS shell and a submodel given one id) is
  refused - nothing written, the AssetChannel dormant with why - until the source hands over a model with
  distinct ids.
- **`attributeLayout`** - what a container that is not an entity becomes in the entity above it:
  - `attributes` (the default): each leaf an attribute, named by its path (`ContactInformation` / `Phone` ->
    `contactInformationPhone`; only `[A-Za-z0-9_]` kept, a space starting a word; the first word lower-case, a
    leading acronym whole: `URIOfTheProduct` -> `uriOfTheProduct`, `PLC` -> `plc`), each one queryable with `q`;
  - `subAttributes`: one Property named by the container, its value the container's name, its leaves
    sub-attributes (one level: a deeper container's leaves by their path);
  - `value`: the container one JsonProperty, its value as the source has it.

  The values are plain strings of the bridge's configuration (and of `GET /assetChannels`), never expanded
  as JSON-LD terms - `attributes` collides with nothing.
- **A node's meaning** (OPC UA: its HasDictionaryEntry references and its TypeDefinition; AAS: its
  semanticId) goes into a `semanticId` sub-Property of its attribute - always, no option. Not into the
  @context: there the meaning would hang on every reader's @context being complete, which no broker can
  check.
  - A node without a semanticId: its attribute has no `semanticId`.
  - A `semanticId` removed in the broker (an attribute replaced by a client; correct NGSI-LD, and with no
    owner, § 3.2, allowed): the channel does not depend on it - its rules match the source's semanticIds,
    never the broker's. The next write of its entity (the model again, or a value of a node in it) writes
    it again.

### 3.1 Elements to attributes (AAS; OPC UA alike)

| AAS element | NGSI-LD |
|---|---|
| Property (`valueType` xs:int, xs:double, xs:boolean, xs:string, xs:dateTime ...) | Property, the value converted |
| MultiLanguageProperty | LanguageProperty |
| Range | Property, value `{ "min": ..., "max": ... }` |
| File, Blob | Property: the file's URL (and `contentType` sub-Property); a Blob's content not copied |
| ReferenceElement to a node that is an entity - of this model or of another AssetChannel's | Relationship to it |
| ReferenceElement to a node in an entity (an element) - of this model or of another AssetChannel's | Relationship to that entity, and a `targetNode` sub-Property: the node's id |
| ReferenceElement to anything else (no AssetChannel has the node; an external reference) | Property, the reference as the source writes it |
| RelationshipElement (`first`, `second`) | a Relationship on `first`'s entity to `second`'s |
| a child that is an entity (the shell's submodels) | a Relationship named by the child (`nameplate`) |
| SubmodelElementList | ListProperty (of values) or ListRelationship (of references) |
| Operation | a **service** of the entity (§ 4) |
| BasicEventElement, Capability | not mapped in v1 |

OPC UA: a Variable -> Property (its DataType converted, `EngineeringUnits` -> `unitCode`, the
SourceTimestamp -> `observedAt`); HasComponent / HasProperty -> attributes; Organizes and the other
references between object nodes -> Relationships; a Method -> a service.

### 3.2 Behaviour

- **At start**, the Bridge reads the model (AAS: its HTTP/REST API - `GET /shells/{id}` and the submodels it
  references, ids base64url-encoded in the path; OPC UA: browse from the root) and writes the graph: one batch upsert, `options=update`, local - as a DataChannel's
  record is written: created when not there, the mapped attributes replaced, the others left alone.
- **A value that changes** (OPC UA: a monitored item; AAS: a server's events where it has them, else the
  model read again on `channelInfo`'s `pollInterval`) -> the bridge's `{ "values": [ ... ] }` (§ 3.3): the
  broker's kept copy of the model updated, and each entity a changed node is in written again, the same
  batch upsert - `observedAt` the node's `sourceTime`. A value of no node of the model is counted
  (`valuesRefused`) and dropped.
- **The model's structure that changes** (a submodel added, an element removed) -> the bridge hands the model
  over again: its entities and attributes are written; what the model no longer has is **left alone** (§ 6.8)
  - a node that is gone may be a server restarting or a connection lost, and its last values stay readable.
- **Inbound** by default. **`"channelDirection": "both"`** - write-back: a client's write to an attribute the
  last model made from a node (a Variable, an AAS Property) is published to the bridge first, on that node -
  `publish("ns=2;s=P17.Pressure", "300")`, the endpoint the node's `id` in the model, the json the value (on
  a merge route, the value merged) - and stored only when the bridge takes it: a refusal answers 400 (the
  value does not fit the node), 422 (the bridge cannot send it) or 503 (not reached) and stores nothing; in a
  write of several attributes, or a batch, that attribute is left out (207). An attribute made of no one
  node (a container's, a Relationship, the semanticId) answers 422. A value the bridge takes is the node's
  value in the broker's kept model too: values coming in write their entity from the kept model, and a
  source that does not hand its own writes back (an AAS server read on a poll) must not see the client's
  value undone by the next one. What the bridge hands in (the model, its values) is never published back. The bridge is handed the endpoint with the direction
  (`BridgeDirectionBoth`); the listing shows `channelDirection` and `valuesOut` (values published) for such a
  one. `COR_FEATURE_CHANNEL_WRITE_BACK`.
- **No owner**, as a DataChannel: an AssetChannel claims no attribute; the last write wins.

### 3.3 What a bridge hands over: the node tree

The seam is a Channel's - the bridge carries `(endpoint, json, time)` and knows nothing about entities
(decided 2026-10-17). On an AssetChannel's endpoint the json is a neutral node tree, the same from every
model bridge, so that every model maps the same way, in the broker:

```json
{ "model": {
    "node": "object", "id": "ns=2;s=Press17", "name": "Press17", "typeName": "Press",
    "typeDefinition": "ns=3;i=1002", "semanticIds": [ "0173-1#01-AKJ975#017" ],
    "children": [
      { "node": "folder", "name": "Hydraulics", "children": [
          { "node": "variable", "id": "ns=2;s=P17.Pressure", "name": "Pressure", "value": 212.5,
            "unit": "BAR", "sourceTime": "2026-10-17T10:00:00Z" } ] },
      { "node": "method", "name": "Start", "input": [], "output": [] } ],
    "references": [ { "type": "Organizes", "target": "ns=2;s=Line1" } ] } }
```

and, as values change:

```json
{ "values": [ { "id": "ns=2;s=P17.Pressure", "value": 214.0, "sourceTime": "2026-10-17T10:00:05Z" } ] }
```

| Member | |
|---|---|
| `node` | the node's kind, the source's word: `object`, `variable`, `folder`, `method` (OPC UA); `shell`, `submodel`, `collection`, `property`, `operation` (AAS) |
| `id`, `name` | the source's id (a NodeId, an AAS id) and name (BrowseName, idShort) |
| `typeName`, `typeDefinition` | its type's name, and id |
| `semanticIds` | its meaning: the `semanticId` sub-Property (§ 3) |
| `value`, `unit`, `sourceTime` | a leaf's value (JSON, converted by the bridge), `unitCode`, `observedAt` |
| `attributeType` | a leaf's attribute type when it is not a Property: `LanguageProperty` (the value a language map, `{ "en": "ACME Presses" }` - an AAS MultiLanguageProperty) or `ListProperty` (the value an array - an AAS SubmodelElementList); a value that is not one makes a Property |
| `contentType` | a leaf's MIME type (an AAS File, a Blob): a `contentType` sub-Property |
| `children` | the nodes it contains |
| `endpoint` | a `method`'s or an `operation`'s: where the bridge invokes it - the endpoint of its Service Registration (§ 4) |
| `input`, `output` | a `method`'s or an `operation`'s variables, `{ "name", "valueType", "array" }` - `valueType` an XML Schema type (`xs:double`), left out when the source's type has none; `array` true for an array (an OPC UA argument of a ValueRank of dimensions) |
| `references` | `{ "type", "target" }`, the target a node's id: a Relationship, named by the type, to the entity the target node is or is in - a node of this model or of another AssetChannel's last model; to a node in it, not the entity itself, with a `targetNode` sub-Property, the node's id. Several of one type: a ListRelationship, its `targetNode` a ListProperty, one node id per object. A target no AssetChannel has: a Property, the target's id |

A `method` or `operation` makes no attribute: a Service Registration of its entity when it has an `endpoint` (§ 4),
nothing when it has none. A sample that is neither `model` nor `values`, or a model
that makes no entity, is counted (`samplesRefused`) and dropped; a model with two entity nodes of one id is
counted so too, and makes the AssetChannel dormant (`statusReason` says which id) until a model is taken.

A reference to another AssetChannel's node follows that AssetChannel's last model. When a model comes in
that changes what such a reference becomes - the node now there (a Relationship where it was a Property), in
another entity, or gone (a Property again) - every AssetChannel of the tenant with that reference is mapped
again from its kept model and written. One model's mapping and write at a time per AssetChannel; the one
mapped again waits for nothing else.

## 4. Operations and methods: Service Execution

An AAS Operation and an OPC UA Method are what [Service Execution](service-execution.md) calls a service:
the asset does something when asked, with input and output arguments. Each `operation` (or `method`) node of
a model that has an `endpoint` is registered as a service of the entity it is in - the entity node it is a
child of, or that holds the container it is in - and the Bridge is its **executor**, through the bridge
executor contract (ABI 11) the IoT agents' commands use ([iot-agent-executor.md](iot-agent-executor.md)).
`POST /ngsi-ld/v1/entities/{id}/services/{name}` then invokes it. The endpoint is the bridge's to say - the
broker knows neither the server's address nor its API (AAS: `aas+http[s]://<server>/submodels/<id,
base64url>/submodel-elements/<idShortPath>`, [corAasBridge](https://github.com/SEAMWARE-cor/corAasBridge);
OPC UA: `opcua://<object NodeId>/<method NodeId>`, the object the method is in,
[corOpcuaBridge](https://github.com/SEAMWARE-cor/corOpcuaBridge)).

One Service Registration per operation:

```json
{
  "id": "urn:ngsi-ld:ServiceRegistration:assetChannel:a3bff6b2ef9985f8:260c30320182eebf:SetSpeed",
  "type": "ServiceRegistration",
  "entities": [ { "id": "urn:ngsi-ld:Press:Press30", "type": "Press" } ],
  "serviceInformation": {
    "serviceName": "SetSpeed",
    "inputSchema": { "type": "object", "properties": { "speed": { "type": "number" }, "ramp": { "type": "boolean" } },
                     "required": [ "speed", "ramp" ], "additionalProperties": false },
    "outputSchema": { "type": "object", "properties": { "previous": { "type": "number" } },
                      "required": [ "previous" ], "additionalProperties": false }
  },
  "endpoint": "aas+http://aas.example:8081/submodels/aHR0cHM6Ly9...ZXJhdGlvbmFs/submodel-elements/SetSpeed"
}
```

- **The id**: `urn:ngsi-ld:ServiceRegistration:assetChannel:<AssetChannel>:<entity>:<name>` - 16 hex digits
  of the AssetChannel (its Bridge and endpoint), 16 of the entity id, the operation's name. The same
  operation keeps its registration across models and restarts.
- **The schemas**: an object of exactly the variables - each one required, no other member - which the
  broker checks a client's input against (400) before anything is executed. A variable's `valueType`:
  `xs:double`, `xs:float`, `xs:decimal` a `number`; `xs:integer` and the integer types an `integer`, a bounded
  one with its `minimum` and `maximum` (`xs:int`, `xs:short`, `xs:byte`, the unsigned ones); `xs:boolean` a
  `boolean`; any other a `string`; none, any value (`{}`). An `array` variable is `{ "type": "array", "items":
  <that> }`.
- **A new model** (`{ "model": ... }`) makes them what it says: a new operation's registration is created,
  a changed one replaced (`createdAt` kept), one the model no longer has deleted. Values (`{ "values": ...
  }`) change none. An operation is an executable thing, so unlike an entity or an attribute (§ 6, decision 8) a gone
  operation is not left alone - a service that cannot run would only fail.
- **An AssetChannel configured away**: its registrations are deleted when another AssetChannel of the same
  tenant reads its model. **One deleted over the API** (`DELETE /ngsi-ld/ex/v1/assetChannels/{id}`): at once.
- **A new mapping** (`PATCH`, [bridge-channels.md](bridge-channels.md#creating-changing-and-deleting-assetchannels)):
  the kept model's operations registered as the new mapping says - an operation now in another entity is that
  entity's.
- **A client's registration** is never touched. One that already offers the same service on the same entity
  wins: the operation is not registered (a warning in the log).
- An operation with no `endpoint` (a bridge that does not execute) makes nothing; two operations of one
  entity with the same name, only the first.

The execution's status follows the source's (AAS: the operation's invocation; OPC UA: the Call's result).
Without `COR_FEATURE_ASSET_CHANNEL_SERVICES` (off as well when `ASSET_CHANNELS` or `SERVICE_EXECUTION` is),
operation nodes make nothing.

## 5. GET /ngsi-ld/ex/v1/assetChannels

And `/{id}`, the id `urn:ngsi-ld:AssetChannel:<bridge>:<endpoint>`. The base (§ 2), and: the mapping as the
file wrote it (`assetEntities`), `attributeLayout`, `modelsIn`, `valuesIn`, `valuesRefused`,
`samplesRefused`, `entitiesWritten`, `payloadsRefused` - and `channelDirection` and `valuesOut` for one that
writes back (§ 3.2). `POST`, `PATCH` and `DELETE` create, change and delete stored AssetChannels
([bridge-channels.md](bridge-channels.md#creating-changing-and-deleting-assetchannels),
`COR_FEATURE_CHANNEL_CRUD`). Without `COR_FEATURE_ASSET_CHANNELS`, an
`assetChannels` section is warned about and ignored, and `GET /assetChannels` answers 501.

## 6. Decisions

Decided (KZ, 2026-10-17):

1. **The name**: AssetChannel.
2. **What becomes an entity**: the data's owner decides, in the channel (`entities`, § 3) - no default.
3. **What a container becomes**: the member `attributeLayout`, its values `attributes` (the default),
   `subAttributes`, `value`.
4. **A node's meaning**: always a `semanticId` sub-Property - no @context mode, no option.
5. **Operations as services**: after the read side works, step by step.
6. **The first bridge**: OPC UA.
7. **How a bridge hands a model over**: on the existing seam, as a neutral node tree (§ 3.3) - no new bridge
   ABI, and the mapping in the broker, the same for every model bridge.
8. **What a model no longer has** - an entity or an attribute whose node is gone: left alone, not deleted
   (KZ 2026-10-17) - a reconnect may bring it back, and its last values stay readable.
9. **A new mapping over the API** (`PATCH`): the kept model mapped with it before the answer; what only the
   old mapping made left alone, as in 8 (KZ 2026-12-14).
10. **An AssetChannel deleted over the API**: its Service Registrations deleted at once, its entities kept
   (KZ 2026-12-14).

## 7. Plan

1. The shared base: Channel and DataChannel as it says (members, the Bridge listing them) - coraine, no new
   behaviour.
2. The payload check (§ 2.1), with the bridge ABI entry.
3. AssetChannel in the broker: the object, its listing, the write path (a DataChannel's batch upsert), the
   mapping vocabulary - `COR_FEATURE_ASSET_CHANNELS`, sized before it becomes a declared switch.
4. The OPC UA bridge, its own repository, on the bridge ABI as it is: the model and its values as the node
   tree (§ 3.3). The client library is to choose.
5. AAS, the second source, its own repository ([corAasBridge](https://github.com/SEAMWARE-cor/corAasBridge)): [aas.md](aas.md), written for AAS engineers.
6. Operations and methods as services (§ 4) - built, `COR_FEATURE_ASSET_CHANNEL_SERVICES`.
