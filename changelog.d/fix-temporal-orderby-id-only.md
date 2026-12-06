### Changed behaviour

- A temporal query (`GET /temporal/entities`, `POST /temporal/entityOperations/query`) orders by `id` only:
  `orderBy` on anything else - `createdAt`, an attribute, a sub-attribute path, a list naming more than `id` -
  answers 400 BadRequestData, where it used to order by the most recent instance (TS 104 175 clause 11.3.3.4,
  TS 104 176 table 8.2.3.1-1; ETSI 021_40).
