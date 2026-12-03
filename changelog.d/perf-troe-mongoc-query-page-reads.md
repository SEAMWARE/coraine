### Faster

- `--troe mongoc`: a temporal query reads its page's history 100 entities at a time (their events, last writes
  and instances, one read each) instead of three round trips per entity. A page of 1 000 entities with 40
  instances each takes 154 ms instead of 715; with `lastN=1` 107 ms instead of 663; a page of 100 48 ms instead
  of 104 ([Performance](doc/performance.md#a-temporal-querys-page-100-entities-at-a-time-mongodb-history)).
