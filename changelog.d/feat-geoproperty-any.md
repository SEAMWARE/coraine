### New

- `geoproperty=*`: a geo-query on any GeoProperty of an entity, not one named - an entity matches when one of its
  GeoProperties does, whatever its name. In `GET /entities`, a query body's and a subscription's `geoQ`, and
  registration discovery (`location`, `observationSpace` or `operationSpace`); a temporal query answers 400.
  mongoc asks MongoDB for an `$or` over every GeoProperty the database has had, `near` as circles. Build switch
  `COR_FEATURE_GEOPROPERTY_ANY` (off: 501). [Geo-queries on any GeoProperty](doc/geo-queries.md).

### Fixed

- A subscription's `geoQ` without `geoproperty` notified nothing: its default was the literal IRI
  `https://uri.etsi.org/ngsi-ld/location`, a name no stored entity has. It is `location`, as for a query.
