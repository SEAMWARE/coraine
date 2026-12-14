### Fixed

- `geoproperty` without a geo-query (`georel`, `geometry`, `coordinates`) is ignored, as TS 104 176 says, in Query
  Entities, Purge Entities and Query Context Source Registrations; it was answered 400 "Invalid geo-query".
