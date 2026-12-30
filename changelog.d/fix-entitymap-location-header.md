### Changed behaviour

- A creating `GET`, `POST` or `HEAD` on `/entityMaps` or `/temporal/entityMaps` now also returns a
  `Location` header with the URI of the new EntityMap, beside the `NGSILD-EntityMap` header it already
  sends. The response creates the map and answers `201 Created`, so it names the created resource in
  `Location` as every other creation does.
