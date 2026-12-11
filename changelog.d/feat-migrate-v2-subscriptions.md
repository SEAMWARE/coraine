### New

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
