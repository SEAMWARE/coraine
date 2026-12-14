### New

- DataChannel CRUD: `POST /ngsi-ld/ex/v1/dataChannels`, `PATCH` and `DELETE /ngsi-ld/ex/v1/dataChannels/{id}`, as
  Channels have it. A DataChannel created over the API is stored in the database of its tenant and brought up again
  at every start, beside the configuration file's (which the API does not change: 409). The body is what `GET`
  shows, the mapping in `recordEntities`; its names are expanded with the request's `@context`. The id is made of the
  bridge and the endpoint, so a `PATCH` changes the mapping, `idEncoding`, `otherColumns`, `channelDirection` and
  `channelInfo`, not those. `COR_FEATURE_CHANNEL_CRUD`
  ([doc/bridge-channels.md](doc/bridge-channels.md#creating-changing-and-deleting-datachannels)).

### Fixed

- `GET /ngsi-ld/ex/v1/dataChannels` showed no `otherColumns`: a DataChannel that keeps the columns its mapping does
  not use (`"otherColumns": "property"`, its own or its bridge's) now says so.
- Two Channel requests at once (`POST`, `PATCH`, `DELETE /ngsi-ld/ex/v1/channels`) could each find an endpoint
  free and both take it; such requests, Channels' and DataChannels', now wait for one another.
