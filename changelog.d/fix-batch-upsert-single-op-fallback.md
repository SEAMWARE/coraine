### Fixed

- Batch Entity Upsert, forwarded: a registration without Batch Entity Upsert gets, per Entity, what TS 104-175
  § 10.3.3.4 says - a Create Entity, and when the Entity already exists there a Replace Entity (replace mode) or an
  Update Attributes (`?options=update`), when it offers that, an OperationNotSupported error otherwise; without
  Create Entity, the Replace Entity or the Update Attributes directly. Before, it got nothing (inclusive) or a 409
  (exclusive, redirect). One request per Entity: its last fragment for a replace, its fragments joined (the later
  Attribute winning) for an update. Only a registration with none of these operations still gets the 409, its
  detail naming them.
