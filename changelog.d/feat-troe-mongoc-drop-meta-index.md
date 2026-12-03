### Faster

- `--troe mongoc`: MongoDB's inserts of the history take 18-39 % less time. The plugin drops `meta_1_t_1`, the
  index MongoDB adds to a time-series collection, when it sets up a tenant's history - also in a history an
  earlier coraine made. No read uses it.

### Changed behaviour

- `--troe mongoc`: after a MongoDB server restart, each series written goes on in a new bucket instead of its
  open one (without `meta_1_t_1` MongoDB cannot reopen it): 5 000 -> 10 000 buckets in the measured case, the
  same read time ([Performance](doc/performance.md#the-mongodb-historys-two-indexes-of-the-attributes)).
