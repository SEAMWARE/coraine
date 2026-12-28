### Fixed

- A geo-query matches an entity when any instance of the GeoProperty does (TS 104 175 § 10.4.3.4), in queries on every store
  and in subscriptions. Only the default instance was looked at, so an entity whose instance with a `datasetId` was the one
  near was left out. On `mongoc`, a `near` on a GeoProperty with more than one instance somewhere in the database is no longer
  MongoDB's `$geoNear`: every match is read, and ordered by the broker.
