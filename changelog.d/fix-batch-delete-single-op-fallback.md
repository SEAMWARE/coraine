### Fixed

- Batch Entity Delete, forwarded: a registration that offers Delete Entity but not Batch Entity Delete gets a Delete
  Entity per Entity, as TS 104-175 § 10.3.6.4 says - before, it got nothing (inclusive) or a 409 (exclusive,
  redirect). Only a registration with neither operation still gets the 409, its detail naming both.
