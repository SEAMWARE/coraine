### Fixed

- A graceful stop writes the subscriptions' delivery counters (`timesSent`, `timesFailed`, `lastNotification`, ...)
  gathered since the last periodic flush - before, up to `--subStatsFlushInterval` seconds of them (60 by
  default; all of them with 0) were lost at every stop. The flush thread is joined first, so none runs beside the
  final flush or after the database is closed.
