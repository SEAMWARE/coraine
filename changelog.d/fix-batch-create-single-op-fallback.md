### Fixed

- Batch Entity Creation, forwarded: a registration that offers Create Entity but not Batch Entity Creation gets a
  Create Entity per Entity, as TS 104-175 § 10.3.2.4 says. Before, it got nothing (inclusive) or a 409 (exclusive,
  redirect). The source's errors (an AlreadyExists, say) come back as they are, with the registration. Only a
  registration with neither operation still gets the 409, its detail naming both.
