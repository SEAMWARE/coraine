### Fixed

- `--distributed`, creating or replacing an Entity that a Context Source is registered for (`exclusive`, `redirect`):
    - An Entity without Attributes is forwarded too. It was stored in this broker, with a 201.
    - A registration with several parts for the same Entity (`information`: one with the Attribute `a`, one with `b`) gets one request with the
      Attributes of all of them. Of a batch create, a batch upsert and a replace, one part's Attributes were lost, with a 201 or a 204.
    - A `redirect` registration for an area (`location`): an Entity outside of it is created in this broker. It was nowhere, with a 201; a batch
      create did not look at the area.
- `--distributed`, writes of an Entity with several types: a registration for any of them gets it. Only a single create did so: a batch create sent it to
  every registration, and the others to none of those that name a type.
- `--distributed`, batch update and merge: an Entity that does not say its type is forwarded to the registrations for its id, as a `PATCH` is. The
  answer was 404.
- `--distributed`, batch create: an Entity created by a Context Source in a batch of its own is in the answer's list.
- `--distributed`, batch update: a registration that matched an Entity not known here was never freed, once deleted.
