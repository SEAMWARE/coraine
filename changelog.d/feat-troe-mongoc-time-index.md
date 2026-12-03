### Faster

- `--troe mongoc`: a window on the observedAt - NGSI-LD's default `timeproperty` - reads the buckets of the window,
  not every bucket of the series: the time field `t` of a history made now is the instance's observedAt, and the
  window is bounded on it too (1 bucket instead of 89 for one hour of a 7-day series updated every 10 s). The
  timepoint and the old version of a modified instance are bounded the same way.
- `--troe mongoc`: Modify and Delete of an attribute instance read the one bucket that holds it, not the whole
  series: its instanceId is a UUID v7 whose time is the instance's `t` (was a UUID v4). An id the plugin did not
  make, and an instance whose `t` a Modify changed, are still found - in the whole series.
- `--troe mongoc`: a temporal retrieve or query no longer reads the whole history of each entity to find its last
  write, except with `sysAttrs` or `orderBy` - the only answers that show it.
- `--troe mongoc`: `lastN` is selected by MongoDB instead of the broker taking every instance of the window:
  `lastN=10` of a series updated every 10 s, 7 days, 106 -> 74 ms; every 5 minutes, 7.5 -> 3.3 ms.

### Changed behaviour

- `--troe mongoc`: in a history made from now on, `t` is the instance's observedAt (its modifiedAt when it has none
  or is a deletion), and a deletion keeps no observedAt. A history made before keeps `t` as the modifiedAt, and is
  read as such; the database's `metadata` says which (`{_id: "layout", v: 2}`, none: the earlier one). A window on
  the modifiedAt is no longer bounded on `t` in a new history - it reads every bucket of the series.
