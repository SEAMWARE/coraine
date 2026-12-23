# /ngsi-ld/ex/v1 - what the NGSI-LD API does not have

coraine serves the NGSI-LD API (ETSI GS CIM 009, TS 104 175 / 104 176) under `/ngsi-ld/v1`. What it serves beyond
that API - resources ETSI has not specified, some of them proposed to it - is under `/ngsi-ld/ex/v1` ("ex": extra),
as Orion-LD served `GET /ngsi-ld/ex/v1/tenants`. A path under `/ngsi-ld/v1` is the spec's; a path under
`/ngsi-ld/ex/v1` is coraine's own, and its shape can differ from what ETSI later specifies. When ETSI specifies one
of them, the spec's form is served under `/ngsi-ld/v1`.

Service Execution (`/ngsi-ld/v1/services`, `serviceRegistrations`, `combinedServiceTemplate`,
`/ngsi-ld/v1/entities/{id}/services`) and Snapshots (`/ngsi-ld/v1/snapshots`) are under `/ngsi-ld/v1`: each has an
ETSI specification.

## The resources

| Resource | Paths | Its page |
|---|---|---|
| ContextBridges | `GET`, `POST /ngsi-ld/ex/v1/bridges`, `GET`, `PATCH`, `DELETE /ngsi-ld/ex/v1/bridges/{bridgeId}` | [Bridges and Channels](bridge-channels.md) |
| Channels | `GET`, `POST /ngsi-ld/ex/v1/channels`, `GET`, `PATCH`, `DELETE /ngsi-ld/ex/v1/channels/{channelId}` | [Bridges and Channels](bridge-channels.md) |
| An action Channel's goals | `POST`, `GET /ngsi-ld/ex/v1/channels/{channelId}/goals`, `GET`, `DELETE .../goals/{goalId}` | [Bridges and Channels, details](bridge-channels-details.md) |
| DataChannels | `GET`, `POST /ngsi-ld/ex/v1/dataChannels`, `GET`, `PATCH`, `DELETE /ngsi-ld/ex/v1/dataChannels/{dataChannelId}` | [Bridges and Channels](bridge-channels.md) |
| AssetChannels | `GET`, `POST /ngsi-ld/ex/v1/assetChannels`, `GET`, `PATCH`, `DELETE /ngsi-ld/ex/v1/assetChannels/{assetChannelId}` | [AssetChannels](asset-channels.md) |
| Timepoint | `GET /ngsi-ld/ex/v1/temporal/timepoint/entities[/{entityId}]`, `POST /ngsi-ld/ex/v1/temporal/timepoint/entityOperations/query` | [Timepoint](timepoint.md) |
| WebSocket | `GET /ngsi-ld/ex/v1/ws`, `Upgrade: websocket` | [WebSocket](websocket.md) |
| Another broker's Service Executor | `POST /ngsi-ld/ex/v1/executor/{serviceName}`, `DELETE /ngsi-ld/ex/v1/executor/{serviceName}/{id}` | [Service Execution](service-execution.md) |
| A distributed subscription's notifications | `POST /ngsi-ld/ex/v1/notifications/{subscriptionId}` - the Context Source notifies this broker | [Installation](installation.md) (`--httpEndpoint`) |

A goal's `Location` (201 to `POST .../goals`) is under `/ngsi-ld/ex/v1`.

Not a resource but a member: a temporal entity's `expiresAtHistory`, the history of its `expiresAt`
([expiresAtHistory](expiresat-history.md)).

## The paths before 0.11.0 - deprecated

Up to 0.10.0 the Bridges, the Channels and their goals, the DataChannels, the AssetChannels, the timepoint resources
and the WebSocket upgrade were under `/ngsi-ld/v1` (`/ngsi-ld/v1/channels`, `/ngsi-ld/v1/ws`, ...). 0.11.0 answers
those paths too, the same as the `/ngsi-ld/ex/v1` ones; they are deprecated, and every response to one of them - an
error included, and the WebSocket upgrade's 101 - carries an `NGSILD-Warning` that names the new path:

```text
NGSILD-Warning: 299 coraine "/ngsi-ld/v1/channels is deprecated - use /ngsi-ld/ex/v1/channels"
```

Which release stops answering them is not decided; it is announced a release ahead, and from then on they are
answered with an error that names the `/ngsi-ld/ex/v1` path ([Roadmap](roadmap.md#smaller-still-open)).
