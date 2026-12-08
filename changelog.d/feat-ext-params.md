### Fixed

- `GET /ngsi-ld/v1/services?serviceName=...` (also `entityId`, `executionStatus`) answered 400 "incomplete
  geo-query": the broker's own URL parameters and NGSI-LD's shared one 64-bit space, and `serviceName`'s bit was the
  one NGSIv2's `coords` had just been given. The two now have separate spaces: NGSI-LD's parameters, and the broker's
  own plus every API plugin's. Two more overlaps went with it: `mq` was accepted on NGSI-LD's `GET /entities`, and
  `includeServices` on `GET /temporal/entities` - both 400 now, as any unknown parameter.
- The broker refuses to start when an API plugin registers a URL parameter on a bit another table already has (both
  names are printed), instead of mixing the two parameters up on every request.
