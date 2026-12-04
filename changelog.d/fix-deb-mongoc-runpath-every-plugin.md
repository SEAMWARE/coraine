### Fixed

- **The Debian packages and the MongoDB history.** `troe/temporal/mongoc.so` (`--troe mongoc`) links the
  bundled mongo-c driver like the current-state store, but only the store was pointed at it
  (`/opt/seamware/lib`): the package's install test failed with "a library is not found". Every plugin that
  links the driver gets its RUNPATH now, found by what it links, and the package build checks each one.
