### Fixed

- Temporal `q` on `--troe timescale` follows TS 104-175 § 7.2.3.3 / § 7.2.3.4, as the other stores do: an array
  value matches `==` (a value, a range, a list) by an element, and `~=` by a string element; `!=` holds for a value
  of another type (`q=s!=10` takes `s` = `"50"`); a Relationship's object answers `==` and `!=` only. Before, an
  array matched nothing, and `!=` skipped values of another type.
- Temporal `q`: a deleted attribute's instance has no value, so no comparison matches it (`q=s>"e"` selected an
  entity by its deletion, which is rendered as `"urn:ngsi-ld:null"`): `--troe corDB` (corDB#57) and
  `--troe mongoc`, as `--troe timescale` already did.

### New

- A declared value index of the TimescaleDB history (`--troeValueIndexes`, `/admin/troeIndexes`) is three partial
  indexes. The third, `cor_a_<id>`, holds the attribute's rows whose value is an array, so that an `==` served by
  the index keeps the entities matched through an array. With 1 000 arrays among 1 001 000 rows it takes 56 KB.
  ([TimescaleDB (the history)](doc/installation.md#timescaledb-the-history))

### Changed behaviour

- An index made in the database on one attribute's `v_number` or `v_text` serves the orderings of that attribute,
  and no longer an `==`, which also needs the attribute's array rows indexed (the form is in
  [TimescaleDB (the history)](doc/installation.md#timescaledb-the-history)). Without that index, the `==` is
  checked on every entity, which is slower but no longer misses an entity whose value is an array.

### Faster

- `--troe mongoc`: a temporal query with `q` reads, for each attribute of a pushable term, only the instances that
  can satisfy it (a MongoDB filter per term: `==`, the orderings, ranges, lists, `~=`); the broker still evaluates
  `q` exactly on them.
