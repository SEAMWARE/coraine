### New

- `--troe mongoc`: the timepoint retrieve, `GET /ngsi-ld/v1/temporal/timepoint/entities/{id}?timeAt=`, the
  entity as it was at `timeAt`, from the MongoDB history. The timepoint query is not on it yet (422)
  ([Timepoint](doc/timepoint.md#where-the-history-comes-from)).

### Changed behaviour

- A TRoE with the timepoint retrieve and not the query serves the retrieve. Before, it needed both for either.
  The query resources' 422 now names "entities at a point in time".
