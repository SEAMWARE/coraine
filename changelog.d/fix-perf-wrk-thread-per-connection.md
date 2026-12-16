### Documentation

- The p99 of the fastest corDB reads over HTTP (1.6 - 2.6 ms at a p50 of ~30 µs, "not explained yet") was wrk's: the
  NGSIv2 benchmark (`test/perf/v2Compare.sh`) ran four connections on each wrk thread. With one thread a connection,
  or with corRequest over HTTP, the same broker answers with a p99 of 71 - 86 µs, as over cor://. The script runs a
  wrk thread a connection now, and every NGSIv2 case (reads, writes, subscriptions, NGSI-LD against NGSIv2) is
  measured again in one run; `test/perf/corChain.sh` runs a thread a connection too.
- NGSI-LD's `q` on MongoDB against NGSIv2's: the cost is the pre-filter's datasetId mark condition, not the `$expr`
  (which runs on the documents the pre-filter lets through only). The roadmap item "without the `$expr` for the
  common case" is removed: tried, and slower (doc/history/performance.md).
