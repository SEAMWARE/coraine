### Changed behaviour

- **corDB is always on disk: `--dbDir` defaults to `/var/lib/coraine/db`.** `--database corDB` without
  `--dbDir` was in RAM only, and a restart started empty; it now keeps the store in `/var/lib/coraine/db`
  (the package's directory, outside `$HOME`). In RAM only is `--database ramDB` - the same store, built
  without the disk. A user who cannot write `/var/lib` gives a `--dbDir` of their own, or uses ramDB: the
  default is refused with the way out, `corDB: --dbDir '/var/lib/coraine/db' (the default): Permission
  denied - give a --dbDir this user can write to, or --database ramDB for a store in RAM only`. An empty
  `--dbDir` is refused. In a container the store is in the container: `-v coraine-db:/var/lib/coraine/db`
  keeps it. The disk options (`--dbSync`, `--dbSyncInterval`, `--dbSnapshotEvery`, `--dbCompress`) no
  longer need a `--dbDir` given. ([`--dbDir`](doc/options.md#--dbdir))
