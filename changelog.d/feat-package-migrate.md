### New

- The migration readers, `orionExport.py` and `orionldExport.py`, with the core `@context` they use, are installed in
  `/opt/seamware/tools/migrate/` by the `coraine` .deb and in the container image. The image holds Python 3,
  `pymongo` and `psycopg` for them (56 MB); the .deb Recommends `python3`, `python3-pymongo` and `python3-psycopg`.
  See [doc/migration.md](doc/migration.md).
