### Fixed

- The apt packages carry their own libmicrohttpd 1.0.10 (with the stack's patches, in `/opt/seamware/lib`)
  on every distribution, instead of the distribution's 1.0.0 (Ubuntu 24.04) or 1.0.1 (Ubuntu 26.04,
  Debian 13), which predate the HTTP request-smuggling fixes of 1.0.4 and 1.0.5. `coraine-dev` ships its
  header and `coraine-build` builds against it.
