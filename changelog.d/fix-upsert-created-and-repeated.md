### Fixed

- **A batch upsert answers 201, with the ids, also for the Entities a Context Source created.** It answered 204, as if they had existed.
- **A batch upsert that names an Entity twice, where the first occurrence belongs entirely to a Context Source**, creates this broker's part from the
  second one. That part was not stored, and the answer was a 207 with a 404 for the Entity.
- **A batch upsert that names an Entity twice, the second time without Attributes**, leaves it without Attributes. The second occurrence was ignored.
