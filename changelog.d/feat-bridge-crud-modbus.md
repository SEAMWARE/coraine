### New

- Modbus: more Bridges over the API (`POST /ngsi-ld/ex/v1/bridges`, `"plugin": "modbus"`) - each a device of its
  own, the server of its `bridgeOptions` (the file's `modbus.server` member), with its own connection and I/O
  thread (corModbusBridge, bridge ABI 17). [Modbus bridge §4.1](doc/modbus-bridge.md#41-more-devices---more-bridges)

### Changed behaviour

- Modbus: a member of the configuration file's `modbus.server` of the wrong type or range, or not a member, is
  said in the log (it was left out without a word).
