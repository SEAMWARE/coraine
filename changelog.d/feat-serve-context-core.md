### New

- Serve `@context` with `core` (TS 104 175 § 13.4): `GET /ngsi-ld/v1/jsonldContexts/{id}?core=<major.minor>` answers
  `{"@context": [<URL>, <core URL>]}` - the URL of the `@context` asked for (Hosted: where the broker serves it;
  Cached: where it was downloaded from, its body itself still refused) and the core `@context` URL of that version. A
  `core` not in the form major.minor, or given with `details`, answers 400 BadRequestData. The core is named as asked:
  a core `@context` of another version in an `@context` is recognised and skipped, so the array expands with the
  broker's own core.
