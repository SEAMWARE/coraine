### Documentation

- The roadmap's high availability: HA is a shared database (`mongo`, `peers`); the haaux cache-sync server is
  gone, and two corDB brokers per shard (log shipping, or shared files under a lock) are the design kept for
  loads beyond MongoDB.
- [100 million requests a second, and HA](doc/extreme-scale.md): a design - shards on linked corDB, two brokers
  each with corDB replicated between them, the routing, and the arithmetic from the measured per-core rates.
