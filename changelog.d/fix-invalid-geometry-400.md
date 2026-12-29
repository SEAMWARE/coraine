### Fixed

- A GeoProperty whose geometry the store refuses, such as a polygon that crosses itself: Replace Entity and the batch writes answered 500 Internal Error for it. They answer 400 now, as the other writes do; the detail says it is the geometry.
