### New

- Migrating from Orion (NGSIv2): `tools/migrate/orionExport.py` reads an Orion MongoDB and writes the migration
  stream `coraine-import` imports - the entities, every name expanded with the user's `@context` (the one the NGSIv2
  API plugin then serves them with), the ids made URIs by an id rule the data owner picks (`--idRule`, refused when
  two entities would share one), the service path as scope, NGSIv2 attribute types kept as `valueType` where the
  NGSIv2 API would not give them back, DateTime as TemporalProperty, `ref*` attributes as Relationships on request,
  the system timestamps as they were. `--scan` reports what the export needs from the user first (long names,
  the id rule's collisions, the subscriptions' features); subscriptions and registrations are not migrated yet.
  ([Migrating a database to coraine](doc/migration.md#reading-an-orion-ngsiv2-database))
