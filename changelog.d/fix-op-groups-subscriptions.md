### Fixed

- A subscription is forwarded to the Context Source of a registration with `"operations": ["federationOps"]`,
  `["associationOps"]` or no `operations` (TS 104-175 § 9.2: both groups include the subscription operations,
  and federationOps is the default), and its update and delete follow. Only a registration naming
  `createSubscription` itself got one.
