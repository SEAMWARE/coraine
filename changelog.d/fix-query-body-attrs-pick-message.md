### Fixed

- POST `/entityOperations/query` and POST `/temporal/entityOperations/query` with `attrs` and `pick` or `omit` in the
  Query: the 400 names the Query's members (`the Query's 'attrs' cannot be combined with its 'pick' or 'omit'`), not
  the URL parameters `?attrs=` and `?pick=` the request does not have.
