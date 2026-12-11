### New

- A Subscription in an NGSIv2 format chooses the metadata its notifications show with `notification.x-ngsiv2-metadata`
  (NGSIv2's `notification.metadata`): by name, `*` every one; the builtin ones by name only - `dateCreated`,
  `dateModified`, `previousValue` (the value before the change) and `actionType` (`append`, `update`, `delete`). The
  Orion reader migrates a subscription with a `metadata` list (`tools/migrate/orionExport.py`) - it left it out.
  ([Migration](doc/migration.md#reading-an-orion-ngsiv2-database))
