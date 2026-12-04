### Fixed

- `null` inside a user `@context` (JSON-LD 1.1): a term that is null or has a null `@id` is decoupled from any IRI
  - never `@vocab`-expanded, and a member or entity type named by it is dropped, as JSON-LD expansion does. Was:
  stored under the bare short name. A null in an array of contexts clears the contexts before it - was: the whole
  user context ignored. `@base`, `@language`, `@direction` are no longer taken for terms. A term, `@id`, `@type`
  or `@vocab` that is a number, boolean or array is a 400 (was: the term mapped to itself).
