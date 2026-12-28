### New

- `--dbGeoExact` (mongoc, default off): geo-queries as § 7.2.4 and OGC 06-103r4 define them, the answers `corDB` gives.
  Without it MongoDB's answer is the broker's: on the globe, not in the plane, so an entity on a polygon's boundary may be on
  either side of it, and a `near;maxDistance` from a Point matches a line or a polygon that only reaches into the distance.
  What it costs: doc/performance.md.

### Changed behaviour

- `georel=near` with a `maxDistance` matches the entities whose geometry is **within** the buffer around the reference
  geometry, all of it, as § 7.2.4 has it (and OGC 06-103r4, which it refers to). A LineString or a Polygon that only
  reaches into the buffer matched before. Nothing changes for Points. In queries, temporal queries and subscriptions; on
  `mongoc`, a query from a Point only with `--dbGeoExact`.

### Fixed

- `georel=near` from a reference geometry other than a Point (a LineString, a Polygon, a MultiPoint, ...) was answered with
  a 500 on `mongoc`, and with `geoproperty=*` its first coordinate was taken for a Point.
- `near` with only a `minDistance` in a temporal query on `timescale` asked for a maximum distance of -1.
- The discovery of registrations with `near` did not look at `minDistance`.
- The distance between two geometries of which one is not a Point was taken between the points nearest each other in degrees:
  too long by up to a quarter at 60 degrees north, for a line that runs neither north-south nor east-west.
- `near` with `geoproperty=*` on `mongoc`: a line or a polygon partly in the buffer no longer matches `minDistance`; an
  EntityMap has its entities nearest first; and a page that `--maxResponseSize` ends is the nearest entities, not the
  first ones created.
- `overlaps`, `contains`, `equals`, and `within` a geometry that is not a polygon, on `mongoc`: an entity that touches the
  reference only where MongoDB's great circles miss it was left out.
