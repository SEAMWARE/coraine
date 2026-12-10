### New

- NGSIv2 migration (`tools/migrate/orionExport.py`): `--rename` renames entity types, attribute names and metadata
  names, from a JSON file keyed as the scan is. A name that is no NGSI-LD name (TS 104 175 5.2.2.3: a letter, then
  letters, digits, `_` - NGSIv2 allows `temp-in`, `a.b`, ...) must be renamed, or its entities are left out, each
  name said on stderr. The scan gives every such name `validName` and `renamedTo`; doc/migration.md.
