### New

- **[`--entityCache <MiB>`](doc/options.md#--entitycache)**: entities read by id kept in the broker's RAM, in front of MongoDB - for
  one broker on the database, off by default. A write drops its entities: no answer is older than a write already answered. Hits,
  misses and size in `/metrics`. [x2.3 - 2.6 on reads by id](doc/performance.md#the-entity-cache---entitycache) with
  `--dbCoroutines` when the entities fit.
