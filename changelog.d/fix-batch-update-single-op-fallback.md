### Fixed

- Batch Entity Update, forwarded: a registration that offers Update Attributes but not Batch Entity Update gets an
  Update Attributes per Entity - with `noOverwrite`, an Append Attributes per Entity, when it offers that - as
  TS 104-175 § 10.3.4.4 says. Before, it got nothing (inclusive) or a 409 (exclusive, redirect). The fragments of
  one Entity go in one request; Attributes the source reports as not updated are an error beside the Entity's
  success. Only a registration with neither operation still gets the 409, its detail naming both.
