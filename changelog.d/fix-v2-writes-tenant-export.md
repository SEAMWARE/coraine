### Fixed

- The Orion migration (`tools/migrate/orionExport.py`) wrote an NGSIv2 array of one as a Property's value: NGSI-LD
  gives that back as its element (`["a"]` reads `"a"`), so the attribute read back through NGSIv2 as `Text`. It is a
  JsonProperty now, its `json` the array, as a value holding an empty array is.
- The migration gave a ListRelationship the `valueType` `Relationship`, which NGSI-LD does not allow on a
  ListRelationship. The NGSIv2 API types a ListRelationship `Relationship` by itself (corNgsiV2), so none is written.

### Changed behaviour

- The migration makes an attribute of NGSIv2 type `Relationship` a Relationship (a ListRelationship for an array)
  when its value names entities of the migration or URIs, as it does for the attributes `--relationships` names;
  one that names none stays a Property with `valueType` `Relationship`. Before, only `--relationships` made
  Relationships. The scan counts these attributes with the `ref*` ones.
- A request that creates an entity through an API plugin's route (NGSIv2's `POST /v2/entities`) creates the tenant
  `NGSILD-Tenant` names when it does not exist, as `POST /ngsi-ld/v1/entities` does: the broker reads the route's
  NGSI-LD operation (Create Entity, Batch Create, Batch Upsert), not only the URL.
