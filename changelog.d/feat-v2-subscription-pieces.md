### New

- Migration from Orion: a subscription with `exceptAttrs` (`blacklist`) is migrated, as `notification.omit` - every
  attribute but those; it was left out.
- Migration from Orion: an MQTT subscription is migrated - the endpoint `mqtt[s]://[user[:passwd]@]host:port/<topic>`,
  `MQTT-QoS` from its `qos` - and publishes as Orion did, the NGSIv2 notification alone. One with `retain` or a custom
  MQTT notification is still left out, with its reason.
- `coraine-import --bridges`: the broker's bridge plugins, loaded for the notification schemes they bring - a
  subscription that notifies over MQTT needs the MQTT bridge, on the importer as on the broker; it was refused.

### Changed behaviour

- A notification in one of NGSIv2's formats (`x-ngsiv2-*`) over MQTT is the notification alone, as NGSIv2 publishes
  it; it was wrapped in the TS 104 243 envelope (`metadata`, `body`). NGSI-LD's formats keep the envelope.
