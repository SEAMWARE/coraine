### Changed behaviour

- A name (entity type, attribute, sub-attribute) is checked in this order: a URI is a long name and is accepted,
  whatever its characters (`urn:ex:temp.in`, also in a URL path); else a short name must be a letter, then letters,
  digits or `_` (TS 104 175 § 5.2.2.3); else 400 BadRequestData. A short name with a `.` or a `-` was tolerated. A term
  the request's `@context` defines is the user's and is not checked: `"sensor.temp": "https://example.org/sensor.temp"`
  keeps the dot. A DataChannel record column with such a name is left out, as other invalid names are. The error
  detail says "name" instead of "attribute name" (it is an entity type too).

### Fixed

- Service Execution: an AttributeSelector key inside a value (`config[a%2Eb]`) was checked as an attribute name;
  a value's keys are no names.
