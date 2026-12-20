### Fixed

- A page of a temporal EntityMap (`/temporal/entities?entityMap=<id>`) is filled to `limit`, as a page of
  `/entities` is (TS 104-175 § 7.4.2.4): an entity with no history left in the map's window, or that the
  map's `scopeQ` no longer matches, is removed from the map and the next entities take its place.
  `NGSILD-Results-Count` is what the map still holds. An entity of a map made by `/entityMaps` with no
  history in the page's own window stays in the map, and the page takes the next entities.
