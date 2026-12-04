### Faster

- `--troe mongoc`: `?lastN` reads each series' newest instances through the time index and stops - a find sorted on
  `t`, limited to offsetN + lastN + 1 - instead of grouping the whole window in MongoDB (`$topN`): `lastN=10` of a
  259 200-instance series 298 ms -> 11 ms (x27.6), a page of 10 such entities x19, an 8 640-instance series x7.1.
  On the axis `t` holds (the observedAt in a history made now), without q or a geo-query, in a history without
  datasetIds; the rest keeps `$topN`.
