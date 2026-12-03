### New

- `--troe mongoc`: the timepoint query, `GET /ngsi-ld/v1/temporal/timepoint/entities?timeAt=` and
  `POST /ngsi-ld/v1/temporal/timepoint/entityOperations/query`, reads the MongoDB history. Every entity of the
  history that existed at `timeAt` is rebuilt as it was then, and corDB's query (its filters, order, page and
  count) is applied to them. With no Scope in the MongoDB history, a `scopeQ` matches nothing
  ([Timepoint](doc/timepoint.md#where-the-history-comes-from)).
