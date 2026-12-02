### Faster

- `--troe mongoc`: a multi-entity temporal query with `format=aggregatedValues` is aggregated by MongoDB, with
  one `$group` per entity, attribute and bucket for the page, instead of every instance going to the broker.
  A page of 1 000 entities takes 142 ms instead of 703, a page of 100 49 ms instead of 104 (40 instances an
  entity). The answer is the same; anything MongoDB cannot aggregate the same way stays with the broker
  ([MongoDB history](doc/installation.md#mongodb-history---troe-mongoc),
  [Performance](doc/performance.md#aggregated-values-computed-by-mongodb)).

### Fixed

- A temporal query with `format=aggregatedValues` and `datasetId` answered each entity without its aggregated
  attributes whenever the history store aggregated them (`--troe timescale`, now also `mongoc`). The response's
  datasetId filter, meant for stored entities, dropped them.

### Documentation

- Where `format=aggregatedValues` is computed, and when, for `--troe timescale` and `--troe mongoc`.
