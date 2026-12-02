### New

- `--troe mongoc` has declared value indexes, as `--troe timescale` does: `--troeValueIndexes` and
  `/admin/troeIndexes` (list, add, delete, with per-tenant `built`, `bytes`, `accesses`). Each declaration is
  three partial indexes of the time-series collection, on the number, the string and the array instances of
  its attribute. A temporal `q` on the attribute then reads only the matching instances: `==` on a number
  reads 10 buckets instead of 10 000 (MongoDB 8.2.12, 20 000 instances). No entity type: a history document
  holds none, so a declaration with one is refused.
  ([`--troeValueIndexes`](doc/options.md#--troevalueindexes-1))

### Changed behaviour

- `--troe mongoc` keeps an instance's value by its kind: a number in `vn`, a string in `vs`, anything else in
  `v`, with an array also marked `va: true`. MongoDB refuses to index a time-series field that holds an array,
  and once such an index exists it refuses every array written to that field, which loses that instance; `vn`
  and `vs` never hold one. An index made in the database on a field that may hold an array is reported in the
  log when a tenant's history is opened. (`--troe mongoc` is not in a release yet: no history to convert.)
