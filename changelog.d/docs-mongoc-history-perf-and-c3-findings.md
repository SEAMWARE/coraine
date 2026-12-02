### Changed behaviour

- `coraine-build --pgo` and `--tune` take `--http-server builtin`. The training runs the broker the build made,
  on corHttp. Only `both` is refused: its training runs one server, so the other would be compiled as code that
  never ran.

### Documentation

- `--troe mongoc`'s `q` pre-filter and value indexes, measured: the pre-filter halves a temporal query's time.
  An index narrows the pre-filter when an entity's values stay in a narrow range (5.7 -> 1.9 ms) and costs 6-8 %
  of the request when each entity's values cover the whole range ([Performance](doc/performance.md)).
- The image's bridges (`aas`, `ckan`), `coraine-build --bridges`' values and default (`mqtt,modbus,cep`), the
  image tag of a merge after a release (`<release>-post-<date>-<sha>`), and the MongoDB history on the roadmap.
