### New

- `--troe mongoc` - the temporal history in MongoDB: the attribute instances in a time-series collection,
  the entity events beside them, a database per tenant. The whole Temporal API - retrieve, query (`q`,
  geo-queries, `lastN` / `firstN`, `timeproperty`, `datasetId`, pagination, count, EntityMaps), the
  aggregations, and the Temporal API's writes - passes the same functional tests as `--troe timescale`.
  Built with `COR_FEATURE_TROE_MONGOC` (on by default).
  ([Command-line options](doc/options.md#plugin-mongoc-troe-loaded-by-troe-mongoc),
  [Installation](doc/installation.md#mongodb-history-troe-mongoc))

### Fixed

- A batch upsert or update wrote a temporal-history instance for the entity's `type`, as if it were an
  Attribute.
- The MongoDB driver's own debug lines no longer reach the broker's stderr - a MongoDB server that could not
  be reached at start printed them after the broker's exit line. The driver's errors and warnings are the
  broker's `E` and `W` log lines.
