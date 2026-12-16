### Fixed

- Query Context Source Registrations with `pick`: the Entity members it names (`id`, `type`, `scope`) are no longer
  matched as Attribute names. `pick=id` dropped every registration whose RegistrationInfo lists Attributes, and
  `pick=id` alone passed as a list of Attribute names; it is now a too-wide query (400 BadRequestData), as with no
  filter at all (TS 104 175 § 12.3.3.4, TS 104 176 § 9.2.3.1).
