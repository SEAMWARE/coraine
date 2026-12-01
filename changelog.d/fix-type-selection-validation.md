### Fixed

- A type selection with an unclosed `(` (`?type=(Building;Vehicle`) crashed the broker or answered `200 []`;
  a misplaced `(` or `)` was taken as part of a type name. Both are now 400 BadRequestData.
- An empty `entities[].type` in a subscription or a query body is 400 BadRequestData - it was accepted.
- A query body's `entities[].type` expression (`"(A;B)|C"`) is expanded type by type, with the request's
  `@context` - it was expanded as one name and matched nothing.
