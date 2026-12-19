### Fixed

- A notification relayed from a Context Source for a distributed subscription is compacted with the
  subscription's `jsonldContext` (TS 104-175 § 10.5.2.4), as its local notifications are. It came with the
  user's terms expanded and a `Link` to the core context.
- A subscription made with a `Link` to an `@context` document that holds an array (a vocabulary plus the
  core context) gets that URL as its `jsonldContext`. It got the core context, and its notifications lost
  the client's terms. The subordinate subscription on a Context Source gets the same URL (it got the
  array's first element).
