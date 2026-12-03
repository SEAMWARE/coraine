### Fixed

- `--database mongoc` on MongoDB 9: a GeoProperty that MongoDB's geo index refuses (a degenerate or self-intersecting
  polygon, or another type written under a geo-indexed Attribute name) answered 500 instead of 400 / 409. MongoDB 9
  words the refusal "Could not extract geo keys" (8.x: "Can't extract geo keys"); both are recognised.
