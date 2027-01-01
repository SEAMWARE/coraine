### Faster

- Batch update, merge, upsert and delete on MongoDB: the time followed the cube of the batch's length. 2,000 entities: 2.9 s before, 0.14 s now (the new time with a debug build).
- Batch create with thousands of entities, an attribute with thousands of instances, and an entity with thousands of attributes and `--troe corDB`: each id is looked up in a hash table, not compared with all of them.

### Changed behaviour

- `DELETE /entities` with a `drop` or a `keep` that is not a name is refused (400) and purges nothing. A `keep` that was no name kept nothing: every attribute was deleted.
- `q`: a path of more than 100 names is refused (400): no Entity is deeper than that.
- Temporal writes (`POST /temporal/entities`, `POST` and `PATCH` of its `attrs`): an Attribute instance that is not valid is refused
  (400). It was stored as it came.
- Stop (SIGTERM): the notifications still queued get 5 seconds together, then they have failed.

### Fixed

- Batch update, merge, upsert and delete of many thousand entities, with registrations that match them: the lists of a batch are in the request's memory. On the stack, 15,000 entities and three registrations ended the broker.
- `q` with a long value list on MongoDB: the memory a list needs follows its length. It followed the square of it: 8,000 values took 5 GB.
- Service Execution: a request for a service whose name is not a name (`/services/1`) is answered: 404. With a service registered, it ended the broker.
- Distributed subscriptions: the broker no longer hangs when a request needs the registrations or the subscriptions while a subscription is being forwarded to a Context Source.
- `GET /services` with a `serviceName` that is not a name: the 400 has a body that says why.
- `make -j di` and `make -j i` install the build they made, not the one before it.
- Distributed operations: a Context Source's answer that is no Entity (`"x"`, `7`), or has a member that is not what it is called (`"createdAt": {}`, `"datasetId": 1`), is as if that part had not come. It ended the broker.
- A user `@context` that gives an Attribute's name the IRI of a core term (`"b": "Property"`): the Attribute is seen as what its IRI says, at once.
- `limit=2147483647` with an EntityMap (`?entityMap=true`, or the page of a map): the whole set. It ended the broker. Without a map corDB answered `[]`.
- `--troe timescale`: an Entity whose type names together pass 1,000 bytes: the history has them all. It ended the broker.
- `--troe timescale`: a `q` of many terms ANDed (`a;b;c...`): 256 terms take 0.04 seconds - were 26, and PostgreSQL ran out of memory at 512. A long `attrs` is no longer cut in the middle of the SQL (500).
- `--troe timescale`, `--troe mongoc`: the types a `POST /temporal/entities` brings for an entity whose history is there already are added to it (TS 104-175 § 11.2.2.4) - they were with `--troe corDB` only.
- Stop (SIGTERM) with notifications queued for a receiver that never answers: what is queued gets 5 seconds, then it has failed, and the broker ends in order. It took 10 seconds (the notification's timeout) for each of them.
- A notification relayed from a Context Source, and a Service Execution's: the `Link` header of an `@context` whose URL is long is whole. It was cut after 511 and 599 bytes; an executor's URL and a `reportTo` after 2,047.
- Split entities: a notification with an Attribute whose `datasetId` is not a string (`1`): what is wrong is left out, the rest is notified. It ended the broker.
- `--corPort`, Stop (SIGTERM): the requests over `cor://` are finished first, and no more are taken. One still running used what the broker was freeing.
- libmicrohttpd server: a page of a query whose URL is long (3.8 kB and up, by default) is answered: 414, and why - its `Link` header repeats the URL and does not fit in the connection's memory (`--httpConnectionMemory`). The connection was closed without an answer.
- `@context` arrays with the core `@context` before the user's (`[ core, { "speed": "ngsi-ld:speed" } ]`): a definition that refers to a term or a prefix of the core gives the IRI it gives with the core last. The Attribute was stored as `ngsi-ldspeed`. An Entity stored with
  such a name keeps it: what is written from now on gets the right one.
- A Snapshot read by another request (`NGSILD-Snapshot`) while it is being created is not there yet: 404. A temporal GET ended the broker, with `--troe corDB`.
- `--distributed`: the creation, update or deletion of a registration no longer makes the tenant's other distributed requests wait until its Context Source has answered the subscriptions forwarded to it.
- The database not reachable: the creation, update or deletion of a Snapshot, of a registration subscription, of a hosted `@context`, and a purge of entities were answered as done; an update of an entity's attributes, of a subscription or of a registration, and batch update and delete, with 404. All are 500 now (in a batch, per entity), and nothing of them is done in memory only.
- The Attribute instances of a temporal write (`POST /temporal/entities`, `POST` and `PATCH` of its `attrs`) are checked as those of an entity: 400 if not valid. They were stored as they came, and a `datasetId` that is no string ended the broker, with `--troe corDB`.
- A number for a text parameter (`idPattern`) in the body of `POST /entityMaps`: the text was read after its memory had been used for something else.
