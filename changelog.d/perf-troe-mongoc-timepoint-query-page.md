### Faster

- `--troe mongoc`: a timepoint query (`/temporal/timepoint/entities?type=...`) rebuilds only the entities its page
  needs. The types asked for go to MongoDB, so an entity of another type is not rebuilt at all; the others are
  rebuilt at the time asked for, in order, until the page is full (offset + limit, and one more to know whether
  there is a next page). Before, every entity of the history was rebuilt for every page. A count
  (`count=true`), a `georel=near` and a distance order still rebuild every candidate.
