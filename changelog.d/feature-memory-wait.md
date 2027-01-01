### New

- When the memory runs out the broker waits for up to 5 seconds for some to be freed. Meanwhile it accepts no connection, and answers the requests on
  open ones with a 503 (`Retry-After: 5`). The requests that waited are answered as always. Without any memory after that it ends, with a line in the
  log and exit code 1. It crashed, or answered with an error, at the first allocation that failed.

### Fixed

- Without memory for the type of a subscription's entities, the subscription was notified of every entity. It is refused, and the log says so.
