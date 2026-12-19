### Fixed

- A fatal error (`COR_X`) now always ends the broker. It could carry on when the log mutex could not be taken, and the
  compiler did not know a fatal error ends its path (corLog: `corLogOutExit`, declared noreturn).
- Text built piece by piece with `snprintf` (the health report, plugin lists, forwarded query strings, the log-trim
  line, the OIDC identity cache and more) can no longer run past its buffer once a piece is cut: it uses corBase's
  bounded `corStrAppendf`.
- A distributed temporal query over an EntityMap no longer cuts an entity id longer than 8 KB in the forwarded
  request.
- The bridge configuration file is opened once, without a separate `access()` check before it.
