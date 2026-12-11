### Fixed

- A Subscription's `localOnly` is honoured: the subscription is not fanned out to the registered Context Sources
  (a distributed broker made subordinate subscriptions for it); a PATCH to `true` deletes the subordinates it had.
- A Subscription with an invalid `csf` is refused (400); it was stored and answered 201 with an error body. `lang`,
  `localOnly` and `splitEntities` are checked too (a string, booleans).

### New

- `temporalQ` in a Context Source Registration Subscription: matched against the registration's
  `observationInterval` or `managementInterval`, as discovery matches it (TS 104 175 § 5.2.12, § 5.10.2.4). On an
  Entity Subscription `temporalQ` is a 400 (the spec has it for Context Source Registration Subscriptions only).
