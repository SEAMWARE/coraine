### New

- The history of an entity's `expiresAt` in its temporal representation: the member `expiresAtHistory`, an
  instance per value `expiresAt` had (its value the DateTime, `observedAt` the time of the write) and a
  `urn:ngsi-ld:null` instance with `deletedAt` for its removal - on every TRoE store (timescale, corDB, mongoc),
  with or without `options=sysAttrs`, not in `format=aggregatedValues`. A timepoint entity has the `expiresAt`
  it had at `timeAt`.
  ([expiresAtHistory](doc/expiresat-history.md))
