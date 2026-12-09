### Fixed

- The temporal API with `format=simplified`, `format=keyValues` or `options=keyValues` answers with the Temporal
  Simplified representation (`temporalValues`, TS 104-175 § 5.3.2.6); it gave each attribute's values without
  their times, under a `dataset` map of duplicate `@none` keys.
