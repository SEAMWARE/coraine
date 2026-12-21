### New

- A context source registration's counters (TS 104-175 clause 5.2.6.5.3: `timesSent`, `timesFailed`,
  `lastSuccess`, `lastFailure`, and `status` from them) survive a restart, as a subscription's do: written with the
  registration every `--subStatsFlushInterval` seconds, on `POST /admin/subStats/flush` and at a graceful stop
  (MongoDB: `$inc`, so brokers sharing the database add theirs up; corDB too), and loaded with it at the start

### Fixed

- The counters of TS 104-175 clause 5.2.6.5.3 in a registration's create or PATCH body are ignored, as the spec has
  it ("shall ignore them"); they were stored with the registration

### Documentation

- `--subStatsFlushInterval`: a graceful stop writes the counters (the help and doc said it did not); the
  interval only bounds what a crash loses
