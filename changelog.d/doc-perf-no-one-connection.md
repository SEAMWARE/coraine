### Documentation

- doc/performance.md: no requests-per-second figure over one connection - a single client's rate measures its
  latency, not the broker's throughput. Those rows, columns and the text built on them are gone; their latencies,
  CPU and cycle counts stay, and the MongoDB history's one-at-a-time reads are given in milliseconds a read.
