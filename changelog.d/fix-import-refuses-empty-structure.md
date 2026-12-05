### Fixed

- `coraine-import` refuses an empty object or array in a record, as the API refuses it in a request body
  (an empty array is no value, as JSON null is none), with the API's reason. It stored them, so an imported
  entity could not be written back unchanged (#670). Inside a JsonProperty's `json` both still take `{}` and
  `[]` verbatim ([Migration](doc/migration.md#what-the-api-refuses-the-import-refuses)).
