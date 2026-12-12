### Changed behaviour

- An entity type, attribute or sub-attribute name with a `.` or a `-` is refused with 400 BadRequestData, as
  TS 104 175 § 5.2.2.3 says (a letter, then letters, digits or `_`; `prefix:name`). They were tolerated. A term
  the request's `@context` defines is the user's and is not checked: `"sensor.temp": "https://example.org/sensor.temp"`
  keeps the dot. A DataChannel record column with such a name is left out, as other invalid names are. The error
  detail says "name" instead of "attribute name" (it is an entity type too).

### Fixed

- Service Execution: an AttributeSelector key inside a value (`config[a%2Eb]`) was checked as an attribute name;
  a value's keys are no names.
