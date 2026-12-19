### Fixed

- With split entities, an EntityMap listed `"@none"` for every entity a Context Source holds, as if the
  broker held a part of each one. `"@none"` is an entity held locally (TS 104-175 § 5.2.6.5.5): the
  candidates of the sources are now looked up locally by id, and only those found get `"@none"`.
