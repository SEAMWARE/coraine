### Fixed

- Orion migration: an NGSIv2 metadata `unitCode` on an attribute NGSI-LD gives no `unitCode` member (a null value, a
  geo type, `DateTime`, a Relationship - anything but a Property or ListProperty), or whose value is not a string,
  is exported as the Sub-Attribute `https://uri.fiware.org/ns/v2#unitCode` instead of a `unitCode` member NGSI-LD
  forbids there; the NGSIv2 API plugin shows it as the metadata `unitCode` again.
