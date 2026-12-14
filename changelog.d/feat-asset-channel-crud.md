### New

- AssetChannel CRUD: `POST /ngsi-ld/ex/v1/assetChannels`, `PATCH` and `DELETE /ngsi-ld/ex/v1/assetChannels/{id}`, as
  Channels and DataChannels have it. An AssetChannel created over the API is stored in the database of its tenant
  and brought up again at every start, beside the configuration file's (which the API does not change: 409). The
  body is what `GET` shows, the mapping in `assetEntities`; its rules' entity types are expanded with the request's
  `@context`. A `PATCH` of the mapping maps the model the AssetChannel keeps before it answers - entities written,
  Service Registrations synced; what only the old mapping made is left alone. A `DELETE` deletes its Service
  Registrations at once and leaves its entities. `COR_FEATURE_CHANNEL_CRUD`
  ([doc/bridge-channels.md](doc/bridge-channels.md#creating-changing-and-deleting-assetchannels)).

### Fixed

- An AssetChannel rule whose entity type is an IRI made entity ids with the whole IRI in them
  (`urn:ngsi-ld:https://example.org/Press:Press17`); the id now has the type's last segment
  (`urn:ngsi-ld:Press:Press17`). Short type names make the ids they always did.
