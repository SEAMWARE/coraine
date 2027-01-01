### Faster

- Batch update, merge, upsert and delete on MongoDB: the time followed the cube of the batch's length. 2,000 entities: 2.9 s before, 0.14 s now (the new time with a debug build).
- Batch create with thousands of entities, an attribute with thousands of instances, and an entity with thousands of attributes and `--troe corDB`: each id is looked up in a hash table, not compared with all of them.

### Changed behaviour

- `DELETE /entities` with a `drop` or a `keep` that is not a name is refused (400) and purges nothing. A `keep` that was no name kept nothing: every attribute was deleted.
- `q`: a path of more than 100 names is refused (400): no Entity is deeper than that.

### Fixed

- Batch update, merge, upsert and delete of many thousand entities, with registrations that match them: the lists of a batch are in the request's memory. On the stack, 15,000 entities and three registrations ended the broker.
- `q` with a long value list on MongoDB: the memory a list needs follows its length. It followed the square of it: 8,000 values took 5 GB.
- Service Execution: a request for a service whose name is not a name (`/services/1`) is answered: 404. With a service registered, it ended the broker.
- Distributed subscriptions: the broker no longer hangs when a request needs the registrations or the subscriptions while a subscription is being forwarded to a Context Source.
- `GET /services` with a `serviceName` that is not a name: the 400 has a body that says why.
- `make -j di` and `make -j i` install the build they made, not the one before it.
- Distributed operations: a Context Source's answer that is no Entity (`"x"`, `7`), or has a member that is not what it is called (`"createdAt": {}`, `"datasetId": 1`), is as if that part had not come. It ended the broker.
- A user `@context` that gives an Attribute's name the IRI of a core term (`"b": "Property"`): the Attribute is seen as what its IRI says, at once.
