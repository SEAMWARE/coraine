### Fixed

- Security (GHSA-jrw5-v9fr-pfx6, critical): with `--troe timescale`, a `'` in a member name of a q value path
  (`attr[member]`) ended the SQL literal it was written into - SQL injection through the temporal query. Every
  member name is now an SQL literal of its own.
- Security (GHSA-jrw5-v9fr-pfx6): with `--database mongoc`, a q attribute path longer than about 2 KB overflowed a
  stack buffer and crashed the broker; with `--troe timescale`, the same for about 1 KB, and a `georel=near`
  distance such as `1e308` overflowed a heap buffer. Every path and clause is now sized from the request - no
  length limit.
- With `--database mongoc`, a `"` in a q path name broke the generated `$expr` (wrong results): the names are
  JSON-escaped.
- Long q names and values were cut to fixed lengths in the TRoE SQL (wrong results), and the MongoDB plugin cut a
  key with dots longer than about 340 characters: both are now whole.
