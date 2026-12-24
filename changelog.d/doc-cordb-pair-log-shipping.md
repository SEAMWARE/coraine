### Documentation

- Roadmap and ideas: HA with corDB is two brokers per shard, each with corDB linked in, one writing and shipping corDB's log to the other; the pair described in detail (one writer, caches following the log, acknowledgement when applied, notifications, failover, catching up). A standalone corDB server is not planned.
