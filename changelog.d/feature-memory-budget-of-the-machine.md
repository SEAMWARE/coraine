### Changed behaviour

- The memory budget without `--memoryLimit`, outside a container or in one without a memory limit, is 85 % of the machine's RAM; there was none.
  Over 90 % of it the requests that grow memory get a 503, over all of it everything but deletes and monitoring. A broker that shares its machine with
  a database, or with another broker, needs a `--memoryLimit` of its share. With it comes a default for `--maxResponseSize`: 1/16 of the budget.
  A `--memoryLimit` above the machine's RAM is warned about.
