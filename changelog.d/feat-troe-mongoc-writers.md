### New

- `--troe mongoc` writes the history with writer threads, as `--troe timescale` does: the history of
  concurrent requests in shared bulk inserts (`--troeWriters`, 8 per tenant), held in memory while MongoDB is
  down (up to 8 MiB) and written once it is back, past that lost and counted in the health report's
  `troe.history`; `--troeDownExit` exits instead. A batch cut off mid-insert by an outage may be written twice,
  never lost. ([Command-line options](doc/options.md#plugin-mongoc-troe-loaded-by-troe-mongoc),
  [The database down](doc/installation.md#the-database-down))
- The TRoE tests that read the store run on every store: the harness reads timescale's and MongoDB's history
  alike (`corTroeInstances`, `corTroeEvents`, `corTroeCount`, `corTroeChildDbs`), takes it away and gives it
  back (`corTroeDbBlock`, through a TCP proxy for MongoDB) and holds its writes up (`corTroeWriteLock`); the
  CI's troe-mongoc shard runs them on every PR.
