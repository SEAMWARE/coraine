### New

- Bridge CRUD: `POST`, `PATCH` and `DELETE /ngsi-ld/ex/v1/bridges`. A Bridge created over the API is another
  transport instance of a loaded plugin - a second MQTT server, another OPC UA server - brought up by the
  plugin's `bridgeAdd` (bridge ABI 17), stored in the default tenant's database and up again at every start. A
  `PATCH` replaces its `bridgeOptions` (the plugin rebuilds the instance, `bridgeUpdate`, and every channel of
  the Bridge is handed to it again); a `DELETE` takes its stored Channels, DataChannels and AssetChannels with
  it. `GET /ngsi-ld/ex/v1/bridges` shows them with their `plugin` and `bridgeOptions`. Build flag
  `COR_FEATURE_BRIDGE_CRUD` (needs `CHANNEL_CRUD`). The loopback test plugin makes instances.
- A request on a port the broker serves for a bridge (`httpListen`) says whose port it came on:
  `BridgeHttpRequest.bridgeName` and `.port` (bridge ABI 17).

### Fixed

- An endpoint a bridge discovers (`endpointDiscoveredIn`) was handed to it with `channelAdd` only: a plugin
  with `channelTypedAdd` alone was never handed it. It now goes the way every channel does.
- At startup a plugin that has `channelTypedAdd` but neither `channelAdd` nor `channelAddInfo` was taken for
  one that carries no channel, and a channel it refused stayed `available`; it is now `dormant`, with the
  reason.
