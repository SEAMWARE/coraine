### Fixed

- The history stores (`--troe timescale`, `--troe mongoc`) gave tenants whose names differ only outside
  `a-z 0-9` one database between them: `ab`, `_ab` and `ab_`, or `a_b` and `a__b`, read and wrote each
  other's history; and PostgreSQL cut a history database name past 63 bytes, so two long tenant names could
  share one too. Every tenant now has a history database of its own, at most 63 bytes; a name of `a-z 0-9`
  only, and a snapshot's, keeps its database. See [A tenant's history database
  name](doc/options.md#a-tenants-history-database-name).
- A tenant whose name MongoDB cannot hold as a database name (`a.b`, `a/b`, `a b`) made the mongoc store
  answer 500 on its first creation. Such a name is now a 400 (below).

### Changed behaviour

- A tenant's name is letters, digits and `_` (case-insensitive, as before), at most 42 characters with the
  default `--dbName` `cor` (63 bytes of a database name, less the `--dbName`, `_r-` and a snapshot's
  `-_snap_<8 hex>`). Any other name answers 400 BadRequestData, on every request, and fails its records in
  `coraine-import`; a store's database of such a name, made before, is loaded with a warning in the log, but no
  request reaches it. TS 104 175 7.8.2: how tenants are created is implementation-specific. See
  [Multi-tenancy](doc/installation.md#multi-tenancy).
- The broker refuses to start with a `--dbName` that leaves a tenant fewer than 8 characters, or a
  `--troeName` longer than 44 characters.
- The history database of a tenant whose name holds a `_` has a new name (tenant `a_b`: `corh_a_x5fb` in
  timescale, `corh-a_x5fb` in mongoc). History written before the upgrade stays in the old database, which may
  hold other tenants' history too, and is not read.

### New

- The migration readers rename tenants: `--rename`'s `"tenants": {old: new}` (`orionExport.py`, and now
  `orionldExport.py`). A tenant coraine cannot take and not renamed is left out and said on stderr;
  `orionExport.py --scan` gives each service's `tenantName` (`valid`, `renamedTo`); `--tenantMax` gives the
  target's longest tenant name (42 by default).
- `orionldExport.py --scan`: the tenants of an Orion-LD deployment, each with its entity count and its
  `tenantName`. See [doc/migration.md](doc/migration.md).
