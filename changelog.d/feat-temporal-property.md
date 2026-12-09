### New

- **TemporalProperty** - an Attribute whose value is a time, under one of three keys: `dateTimeValue`, `dateValue`,
  `timeValue` (core terms). Kept as an int64 of nanoseconds, rendered in UTC as observedAt is; `q` compares it as a
  time (an unquoted DateTime, Date or Time literal, or a quoted DateTime) and `orderBy` orders by it, on every
  store, in subscriptions and in temporal queries on every history store. normalized
  `{"type": "TemporalProperty", "dateTimeValue": ...}`, concise and simplified `{"dateTimeValue": ...}`; showChanges
  gives `previousDateTimeValue` / `previousDateValue` / `previousTimeValue`; temporalValues `dateTimeValues` / `dateValues` / `timeValues`.
  Beyond TS 104-175 (agreed in ETSI); `COR_FEATURE_TEMPORAL_PROPERTY`, on by default
  ([doc](doc/temporal-property.md)).

### Fixed

- An attribute named `json` or `vocab` (the name of a value key) was given with its `createdAt` and `modifiedAt`
  without `options=sysAttrs`.
