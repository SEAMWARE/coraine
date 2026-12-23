### Fixed

- The Scope's temporal evolution (TS 104-175 § 5.3.2.5), every TRoE store:
  - `--troe mongoc` and `--troe timescale` lost it: the Scope set at create was not recorded, a change was recorded
    as an instance without a value, and a Scope deleted by a merge-patch (`"scope": "urn:ngsi-ld:null"`) left no
    deleted instance. Each Scope is now an instance with its value, and a deleted one an instance with
    `urn:ngsi-ld:null` and `deletedAt`.
  - Each Scope instance has an `observedAt`, a copy of its `modifiedAt`, as § 5.3.2.5 has it: `format=temporalValues`
    gave the Scope's pairs a `null` time, and a temporal query with `timerel` (on `observedAt`, the default) left
    the Scope out. `--troe corDB` gives it to the instances its history already holds as well. A deleted instance
    has none, as any deleted instance.
  - `format=aggregatedValues` showed the Scope's instances in the aggregated answer, without a `timerel`; the
    aggregated representation (§ 5.3.2.7) has no Scope.
  - The time-point routes on `--troe mongoc` (`/ngsi-ld/ex/v1/temporal/timepoint/...`) give an entity its Scope as it
    was at `timeAt`, and `scopeQ` matches it, as on corDB: the MongoDB history kept none.
