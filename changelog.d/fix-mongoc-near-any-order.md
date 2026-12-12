### Fixed

- `georel=near` with `geoproperty=*` on MongoDB comes nearest first (each entity at its nearest GeoProperty's
  distance), and `offset`/`limit` page that order - as on corDB and ramDB. It came in the order the entities were
  created.
