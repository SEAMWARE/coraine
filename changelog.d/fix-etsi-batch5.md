### Fixed

- Purge Entities (`DELETE /entities`) refuses a too wide query with 400 BadRequestData: it needs a type, `attrs`,
  `drop`, `keep`, `q`, a GeoQuery or `local=true` - entity ids, an `idPattern` or a `scopeQ` alone purged every
  match (TS 104 175 clause 10.2.12.4; ETSI 060_11).
- Purge Entities with `attrs` purges only the entities that have one of those attributes - `attrs` was ignored.
- Purge Entities over Context Sources: an error of a source names the entities in error (`entityId`), the ones
  the request names - it named the registration; a source's own BatchOperationResult is taken over (ETSI
  D017_02_02).
- PATCH, PUT and DELETE `/entities/{id}/attrs/{attrId}` with a failing Context Source answer an UpdateResult
  (`updated`, `notUpdated`), not a BatchOperationResult (TS 104 176 tables 7.5.3.2-7.5.3.4; ETSI D005_02,
  D006_03, D009_02).
- PATCH and DELETE `/entities/{id}/attrs/{attrId}` of an attribute held by one exclusive or redirect source that
  fails answer that source's error - 504 when it did not answer in time, 502 otherwise (TS 104 176 clause
  6.3.5) - not 404 from the broker's own copy, which never held the attribute; when several sources fail, 207
  where it used to be 409.
- PATCH, PUT and DELETE `/entities/{id}` (and of one attribute) served by one exclusive or redirect source that
  fails answer a ProblemDetails - 504, 502 or 409 - instead of a BatchOperationResult under that status: TS 104
  176 clause 6.3.5 "the following errors shall be returned", and a BatchOperationResult is the body of a 207.
