### Documentation

- The p99 of the fastest corDB reads over HTTP (1.6 - 2.6 ms at a p50 of ~30 µs, "not explained yet") was wrk's: the
  NGSIv2 benchmark (`test/perf/v2Compare.sh`) ran four connections on each wrk thread. With one thread a connection,
  or with corRequest over HTTP, the same broker answers with a p99 of 71 - 86 µs, as over cor://. The script runs a
  wrk thread a connection now, and every NGSIv2 case (reads, writes, subscriptions, NGSI-LD against NGSIv2) is
  measured again in one run; `test/perf/corChain.sh` runs a thread a connection too.
- NGSI-LD's `q` on MongoDB against NGSIv2's: the cost is the pre-filter's datasetId mark condition, not the `$expr`
  (which runs on the documents the pre-filter lets through only). The roadmap item "without the `$expr` for the
  common case" is removed: tried, and slower (doc/history/performance.md).
- `test/perf/v2Compare.sh` discards a MongoDB write point that ran in the journal's slow mode (each point's time a
  sync from MongoDB, against the target's fastest) and measures it again; performance.md explains the two modes and
  what the slow one costs a long load (nothing measurable over an hour).
- Every figure of doc/performance.md that a script on `main` reproduces measured again on 0.11.0+dev (2026-12-16/17):
  every scenario on the four builds, core scaling, forwarding, the database's cost and the mongod sweep, authorization
  in the broker or a gateway, the provider-side footprint, Service Execution, split entities, the NGSIv2 comparison on
  an image of today's code; the
  copies in README.md, cor-protocol.md, cor-protocol-details.md and cor-data-space-connector.md with them. What moved:
  doc/history/performance.md.
