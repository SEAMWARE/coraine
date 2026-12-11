### Faster

- A query's page on `corDB` (`GET /ngsi-ld/v1/entities`, `/v2/entities`) without `sysAttrs`: the store no longer puts back
  the attribute times it keeps inherited from the entity, which the response then stripped again
  (`DbQueryFilter.noAttrTimes`). Not with `sysAttrs`, a broker-side `orderBy`, a linked q, a `join`, or with a
  registration in the tenant. One core, a page of 20: 7 % fewer cycles a request.
