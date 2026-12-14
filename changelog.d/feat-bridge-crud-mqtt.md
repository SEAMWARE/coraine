### New

- MQTT: more Bridges over the API (`POST /ngsi-ld/ex/v1/bridges`, `"plugin": "mqtt"`) - each its own connection,
  to the server of its `bridgeOptions` (the file's `mqtt.server` member) (corMqttBridge, bridge ABI 17).
  [MQTT bridge §3](doc/mqtt-bridge.md#3-more-bridges---more-servers-more-clients)
