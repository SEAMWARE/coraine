### Fixed

- A graceful stop writes the subscriptions' delivery counters (`timesSent`, `timesFailed`, `lastNotification`, ...)
  gathered since the last periodic flush - before, up to `--subStatsFlushInterval` seconds of them (60 by
  default; all of them with 0) were lost at every stop. The flush thread is joined first, so none runs beside the
  final flush or after the database is closed.

### Faster

- A graceful stop with `--healthPort` no longer waits out the store and TRoE pingers' sleep (up to a second): they
  wait on a condition the stop signals. With `--database mongoc` a stop took 0.85-1.25 s, now 0.14-0.5 s - the rest
  is the mongo C driver's server monitor, which checks for its shutdown every 500 ms (2026-12-15, 8 stops each). The
  subscription stats flush thread, joined at the stop, waits the same way: a stop on `--database ramDB` takes 6-7 ms.
