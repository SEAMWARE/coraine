### Fixed

- TRoE on timescale and mongoc: a Replace (`PUT /entities/{id}`, and a batch upsert in replace mode) records the Scope it set, changed or removed. A changed Scope is an instance and a removed one is a deletion, as a merge records them and as corDB already did.
- TRoE on timescale and mongoc: the entity's `expiresAt` makes no instance in the temporal history. Before, create, PATCH and PUT stored a value-less instance named `expiresAt`, which also showed up in `aggregatedValues`.
- `?pick=expiresAt` (and an `omit` that leaves only `expiresAt`) returns the `expiresAt` on retrieve and temporal retrieve. It used to answer 404 "Nothing left to return", because `expiresAt` was counted as a system attribute. It is set by the user and always rendered.
