### Fixed

- The temporal API answers `format` (or the deprecated `options`) `normalized`, `concise`, `simplified` or
  `keyValues` with a 400 InvalidRequest: its format "shall be one of temporalValues, aggregatedValues" (TS 104-176
  § 6.4.3), and those are Entity representations. It ran the Entity representation over the history instead - with
  `simplified`, each attribute's values without their times, under a `dataset` map of duplicate `@none` keys. No
  format is still Temporal Normalized; `format` takes precedence over `options`.
