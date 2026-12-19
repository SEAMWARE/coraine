### Fixed

- A retrieve of an entity held by an exclusive or redirect registration that loops back to the broker answers
  508 Loop Detected (TS 104-176 § 6.3, TS 104-175 § 9.7), on `GET /entities/{id}` and
  `GET /temporal/entities/{id}`. It answered 404: the broker that found itself in `Via` answered from its own,
  empty store, and that 404 went back along the loop.
