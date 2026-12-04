### Faster

- `--troe mongoc`: `?lastN` reads each series' newest instances through the time index and stops - a find sorted on
  `t`, limited to offsetN + lastN + 1 - instead of grouping the whole window in MongoDB (`$topN`): on the axis `t`
  holds (the observedAt in a history made now), without q or a geo-query, in a history without datasetIds.
