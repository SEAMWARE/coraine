### Changed behaviour

- What the NGSI-LD API does not have is served under `/ngsi-ld/ex/v1`
  ([doc/ex-prefix.md](doc/ex-prefix.md)): the Bridges (`/ngsi-ld/ex/v1/bridges`), the Channels and their goals
  (`/ngsi-ld/ex/v1/channels`), the DataChannels, the AssetChannels, the timepoint resources
  (`/ngsi-ld/ex/v1/temporal/timepoint/...`) and the WebSocket upgrade (`/ngsi-ld/ex/v1/ws`). A goal's `Location` is
  under `/ngsi-ld/ex/v1`.
- **Deprecated**: the same resources under `/ngsi-ld/v1` - still answered, as before, every response with an
  `NGSILD-Warning: 299 coraine "/ngsi-ld/v1/<resource> is deprecated - use /ngsi-ld/ex/v1/<resource>"`. The release that stops
  answering them (with an error naming the `/ngsi-ld/ex/v1` path) is not decided yet; it is announced a release
  ahead.
