### Fixed

- `count=true&limit=0` (the count alone, TS 104-176 § 6.4.6) no longer carries a `rel="next"` or `rel="prev"`
  Link. The links kept `limit=0` and named the request itself, so a client following "next" asked it forever.
  This hit subscriptions, context source subscriptions, context source registrations, temporal entities and
  EntityMap pages. A page of an EntityMap and `GET /csourceRegistrations` also returned elements for
  `limit=0` (20 entities, or every matching registration); they now return an empty array, with the count.
