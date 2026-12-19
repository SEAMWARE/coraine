### Fixed

- `orderBy` with `collation=...-u-kf-upper` now sorts uppercase first (`ITEM2 Item2 item2`), and `-u-kf-lower` compares the case before the other third-level differences, as ICU does - on Query Entities, Query Temporal Evolution and snapshots, in the build without ICU (ETSI 021_29_03).
- `collation=sv` puts þ between t and T (`thorn þorn Thorn Þorn`, CLDR `&t<<<þ`); it sorted after T.
