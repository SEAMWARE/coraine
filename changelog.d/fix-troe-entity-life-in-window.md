### Fixed

- A temporal query with `timeproperty=createdAt`, `modifiedAt` or `deletedAt` answers the entities whose own
  creation, replacement or deletion is in the window, with no attribute instance there too (TS 104-175 § 7.2.6:
  an Entity's own Temporal Properties are tested): an entity whose only change in a `between` window was its
  deletion, or an entity created with no attribute, was missing from the answer. Every TRoE store (timescale,
  corDB, mongoc).
- Tests: a time taken with `date +%3N` / `%6N` is cut from `%N` instead: uutils `date` drops the leading zeros
  of `%3N` / `%6N` (`.098` came out `.987`), a window built from one was out of order about one time in ten.
