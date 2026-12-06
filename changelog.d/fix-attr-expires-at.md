### Fixed

- Transient Attributes (TS 104 175 clause 5.2.4): an Attribute instance past its own `expiresAt` was served, matched
  by `q` and kept forever - only an Entity's `expiresAt` was honoured. It is now left out of every read (GET of the
  Entity, of the Attribute, queries; per datasetId), not matched by `q`, and removed from storage after the response,
  as an expired Entity is.
- `GET /entities/{id}/attrs/{attrId}` (and its `/value`) served the Attributes of an Entity past its `expiresAt`;
  now 404, as `GET /entities/{id}`.
