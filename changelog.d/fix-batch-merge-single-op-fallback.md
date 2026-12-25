### Fixed

- Batch Entity Merge, forwarded: a registration that offers Merge Entity but not Batch Entity Merge gets a Merge
  Entity per Entity, as TS 104-175 § 10.3.5.4 says. Before, it got nothing (inclusive) or a 409 (exclusive,
  redirect). The fragments of one Entity go in one request, an Attribute named twice keeping the earlier one's
  members the later one lacks; Attributes the source reports as not merged are an error beside the Entity's
  success. Only a registration with neither operation still gets the 409, its detail naming both.
