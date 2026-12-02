### Fixed

- The release build compiles again. At `-O2`, gcc's `-Wformat-truncation` (an error with `-Werror`) caught
  fixed buffers in the timescale `q` translator and in the `--troe mongoc` index statistics. The `q`
  translator now sizes each piece of its SQL from its parts, so a long attribute path or pattern can never
  be cut off into broken SQL.
