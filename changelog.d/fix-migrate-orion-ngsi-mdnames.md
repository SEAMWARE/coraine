### Fixed

- Migration from Orion: the attributes of an `ngsi` custom notification template were exported with Orion's internal `mdNames`, and notified with it.
- NGSIv2: a migrated subscription's attribute names are shown short in `GET /v2/subscriptions`, not expanded; Kafka notifications have the header `Fiware-Servicepath`, spelled as Orion spells it.
