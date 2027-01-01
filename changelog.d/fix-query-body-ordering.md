### Fixed

- `POST /entityOperations/query` and `POST /temporal/entityOperations/query`: the Query's `ordering` (`orderBy`, `collation`, `geometry`, `coordinates`)
  orders the entities, and its errors are 400s, as with the URL parameters. It was accepted and ignored.
- `POST /temporal/entityOperations/query`: the Query's `aggrParams` (`aggrMethods`, `aggrPeriodDuration`) is used. It was accepted and ignored.
