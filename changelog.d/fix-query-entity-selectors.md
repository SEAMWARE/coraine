### Fixed

- `POST /entityOperations/query` with several EntitySelectors answers the entities one of them matches; it merged them
  into one, losing entities (`[{id A1, type T1}, {type T2}]` was A1 alone, a second `idPattern` was dropped). A
  selector's `id` may be an array, `id` takes precedence over `idPattern`, and `"type": "*"` is any type (it matched
  nothing). A temporal or timepoint query of several selectors is a 501 for now.
- `orderBy` on an attribute that is an integer in some entities and a decimal in others sorts by value; the integers
  came first (30 before 23.5).
