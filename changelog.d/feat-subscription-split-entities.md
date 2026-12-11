### New

- Subscriptions with split entities (TS 104-175 § 5.2.12 `splitEntities`, § 10.5): an entity held in parts by
  the broker and its Context Sources is assembled before a Subscription's `q`, `geoQ` and `scopeQ` decide on
  it. The subordinate subscriptions on the sources get none of those filters (nor `notification.attributes`,
  `pick`, `omit`) and notify normalized with `sysAttrs`; each entity a source notifies is merged with the local
  part and the other sources' parts, filtered, and notified as one of the Subscription's own notifications.
  A PATCH that changes `splitEntities` recreates the subordinates. The deployment's default is
  `--subSplitEntities` (default: not split) - separate from a query's, `--noSplitEntities`.
  ([Command-line options](doc/options.md#--subsplitentities))

### Fixed

- A distributed query with split entities (the default) kept one instance of an attribute that two Context Sources
  held with different `datasetId`s - every forwarded instance was taken as the default instance. Both are kept.
