### Fixed

- A deletion notification of a subscription with `notification.sysAttrs` gives the system timestamps as every
  other response does: `createdAt`, `modifiedAt` and `deletedAt` of an Entity's deletion, and of the Attributes
  it deleted, had 3 fractional digits instead of 6 (9 with high precision), so they did not equal the ones a
  GET had given.
- The notification of an Attribute's deletion (`DELETE /entities/{id}/attrs/{attr}`) with
  `notification.sysAttrs` gives the deleted Attribute's `createdAt` and `modifiedAt` beside its `deletedAt`
  (TS 104-175 clause 10.5.7) - it gave `deletedAt` alone.
