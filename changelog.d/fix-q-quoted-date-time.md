### Fixed

- `q` compares a quoted Date or Time with a TemporalProperty by time, as an unquoted one (and a quoted DateTime) did:
  `day=="2021-02-28"` and `at<"01:00:00Z"` found no TemporalProperty. A quoted literal still compares as a string
  with a string-valued Property.
- `q` with a list of times finds the TemporalProperties: corDB and ramDB matched no list against one, and a list of
  Times (`at==00:30:00Z,08:00:00Z`) compared as strings only, on every store.
- corDB with a declared value index (`--dbValueIndexes`) on the attribute: a Time in `q` found no TemporalProperty.
- Temporal queries on timescale: a quoted DateTime or Date, and a Time, quoted or not, compared as strings only; a
  list of times found no Date or Time; a DateTime met the Times (`at<2000-01-01` matched them). On mongoc's history:
  a Time, and a list of quoted Dates or Times, found no TemporalProperty.
