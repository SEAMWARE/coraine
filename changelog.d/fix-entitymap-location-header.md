### Changed behaviour

- A response that answers `201 Created` by (re)creating an EntityMap now also returns a `Location` header
  with the URI of the new map, beside the `NGSILD-EntityMap` header it already sends - naming the created
  resource as every other creation does. One rule in the render path covers every route that makes a map:
  a creating `GET`, `POST` or `HEAD` on `/entityMaps` or `/temporal/entityMaps`; Query Entities, Retrieve
  Entity, Retrieve Attribute and its value with `entityMap=true`; the temporal query forms; and a map
  (re)created because the one the client named had expired.
