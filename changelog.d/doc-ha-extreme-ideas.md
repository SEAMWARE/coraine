### Documentation

- The roadmap's high availability: HA is a shared database (`mongo`, `peers`); the haaux cache-sync server is
  gone, and two corDB brokers per shard (log shipping, or shared files under a lock) are the design kept for
  loads beyond MongoDB.
