### Fixed

- A notification of a subscription with `notification.sysAttrs` and `notification.attributes` has the
  Entity's own `createdAt` and `modifiedAt` - the attribute projection removed them, and kept only `id`,
  `type` and `scope`.
