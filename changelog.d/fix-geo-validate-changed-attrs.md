### Faster

- corDB: a write validates the geometry of the GeoProperties it changed only, and before the write lock - every
  GeoProperty of the entity was parsed on every write of it. A one-attribute PATCH (Partial Attribute Update) of an
  entity with a location: 140 900 → 245 200 a second (corDB, 16 connections, five cores).
