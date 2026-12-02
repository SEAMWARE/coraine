### Documentation

- `--troe mongoc`: the two indexes of the history's attributes, measured. `meta_1_t_1`, which MongoDB adds
  itself, is used by no read and costs 18-39 % of MongoDB's insert time; MongoDB reopens buckets with it, and
  without it a restart starts a new bucket per series ([Performance](doc/performance.md#the-mongodb-historys-two-indexes-of-the-attributes)).
- The time field `t` of the history's attribute documents is the instance's modifiedAt. The documentation
  said observedAt.
