### Changed behaviour

- **`POST /entityMaps` checks its body**, as the other operations that take a Query do: a member with a wrong type or name is a 400, where it was ignored or
  converted. A number in `idPattern` was taken as its text.

### Fixed

- **An EntityMap keeps its Entities when MongoDB is away for a moment.** A page read from the map meanwhile answered 200 without this broker's Entities and
  removed them from the map for good. Now it is a 500, and the map is as it was when the database is back.
- **With MongoDB unreachable, these answered as if there were nothing, and now answer 500:** `count=true` with `limit=0` (a count of 0), the retrieve of an
  Entity that matches a registration (404), a temporal query with `scopeQ` (an empty array), and `GET /jsonldContexts/{id}` (404).
