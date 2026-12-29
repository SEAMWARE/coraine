### Fixed

- A synchronous service executed by a bridge no longer holds up other requests while the broker waits for its
  outcome. With a store that never waits (`corDB`, `ramDB`), the requests of every connection on the same I/O
  thread waited with it, up to the service's `executionTimeout`.
  ([Service execution](doc/service-execution.md), [coroutines](doc/coroutines.md))
