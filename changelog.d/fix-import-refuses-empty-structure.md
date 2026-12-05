### Changed behaviour

- An empty object `{}` is a value: in a Property's value, at any depth, it is stored and returned as sent
  (`"value": {}`, `{"a": {}}`), where it was refused with `400 Empty Structure`. As agreed in ETSI, on its way
  into the specification. An empty array `[]` is still refused, as JSON null is (a JsonProperty's `json`
  takes both). Where an empty object makes no sense - a whole body `{}`, `"notification": {}`, an entity
  selector `{}` - the field's own check refuses it, with its own reason (an entity without `id`, a
  notification without `endpoint`).

### Fixed

- `coraine-import` refuses an empty array in a record, as the API refuses it in a request body, with the
  API's reason. It stored it, so an imported entity could not be written back unchanged (#670)
  ([Migration](doc/migration.md#what-the-api-refuses-the-import-refuses)).
