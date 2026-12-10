### New

- The migration readers, `orionExport.py` and `orionldExport.py`, with the core `@context` they use, are installed in
  `/opt/seamware/tools/migrate/` by the `coraine` .deb and in the container image, beside `coraine-import`. The .deb
  Recommends `python3`, `python3-pymongo` and `python3-psycopg`; the image holds no Python - the readers run outside
  it. See [doc/migration.md](doc/migration.md).
