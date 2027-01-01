### Faster

- The notification sender has one thread per two CPUs, not one per CPU, each with up to 128 notifications on their way, not 64: as many in
  all. Writes that notify are up to 26 % faster on four CPUs; with ten subscriptions an entity between 8 % slower and 10 % faster;
  with nine subscriptions on a type, each notified of every write, 17 % slower - `--notifyThreads` sets it.
  ([How many sender threads](doc/performance.md#how-many-sender-threads))

### Changed behaviour

- The defaults of `--notifyThreads` (`-1`: one per two CPUs), `--notifyInFlight` (128, was 64) and `--notifyQueue` (20000, was 10000).
  `--notifyQueue` may not be less than `--notifyInFlight`: a broker started with a `--notifyQueue` under 128 needs a
  `--notifyInFlight` too.
