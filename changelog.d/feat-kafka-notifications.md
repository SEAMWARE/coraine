### New

- **[Notifications to Kafka topics](doc/kafka-bridge.md)** (`--bridges kafka`): a Subscription's endpoint is
  `kafka://host:port/topic`; key, user, password, SASL mechanism and security protocol are in `notifierInfo`. The message is the
  Notification, with Kafka headers, sent when every in-sync replica has it.
- **NGSIv2's `kafka` and `kafkaCustom`** on `/v2/subscriptions`, as Orion has them, and the
  [migration](doc/migration.md) of an Orion database's Kafka subscriptions.

### Fixed

- A periodic Subscription's MQTT notifications ignored `notifierInfo`: they were published with QoS 0 and MQTT 5, whatever
  `MQTT-QoS` and `MQTT-Version` said.
