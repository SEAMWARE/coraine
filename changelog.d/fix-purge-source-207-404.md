### Fixed

- Purge Entities and Batch Delete, forwarded to a Context Source: a source's "not found" (a 404 answer, or a 404
  for one entity in its 207) is no longer reported as an error. An entity deleted locally is listed only under
  `success`, and an entity found nowhere gets a single 404 - the local one - instead of one per source. Any other
  error of a source is still reported, with its registration.
