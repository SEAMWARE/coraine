### New

- A temporal POST query (`/temporal/entityOperations/query`) and a timepoint POST query
  (`/temporal/timepoint/entityOperations/query`) of several EntitySelectors: the entities one of the selectors
  matches, on every history store (`--troe timescale`, `corDB`, `mongoc`). It was a 501.

### Fixed

- A temporal query with an AND group in its type (`type=(T1;T4)`) was refused as "Query Too Broad" (400); it answers
  the entities that have all the group's types.
