### Fixed

- Two processes on one corDB `--dbDir` - a second broker, or `coraine-import` beside a running broker -
  wrote the same logs and snapshots over each other's: after a restart an acknowledged Entity could be
  gone. The second process is now refused at start, exit code 1:
  `corDB: --dbDir '<dir>' is in use by another process (a broker, or coraine-import) - one --dbDir is one process's`.
  ([`--dbDir`](doc/options.md#--dbdir))
