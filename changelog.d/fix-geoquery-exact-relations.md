### Fixed

- Geo-queries: `within` takes any reference geometry but a GeometryCollection (TS 104-175 § 7.2.4), so a line
  can be within a line and a point within a MultiPoint. Before, every reference but a Polygon or MultiPolygon
  was a 400. On mongoc, `overlaps` with a non-areal reference was a 500.
- mongoc: `within` (any reference but a Polygon or MultiPolygon), `overlaps`, `contains` and `equals` are exact,
  as on corDB. Before, `contains` also returned the entities that only intersect the reference, `overlaps` returned
  the ones that contain it, and `equals` missed the same geometry written differently. MongoDB has no operator for
  them: it is asked for the entities that intersect the reference, and GEOS decides. Paging and
  `NGSILD-Results-Count` are of the matches.
- The distance of `near` is a positive number (§ 7.2.4): `maxDistance==0`, `==10m` or `==nan` is a 400.
