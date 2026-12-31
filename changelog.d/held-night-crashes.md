### Changed behaviour

- `DELETE /entities` with a `drop` or a `keep` that is not a name is refused (400) and purges nothing. A `keep` that was no name kept nothing: every attribute was deleted.

### Fixed

- Service Execution: a request for a service whose name is not a name (`/services/1`) is answered: 404. With a service registered, it ended the broker.
- Distributed subscriptions: the broker no longer hangs when a request needs the registrations or the subscriptions while a subscription is being forwarded to a Context Source.
- `GET /services` with a `serviceName` that is not a name: the 400 has a body that says why.
- `make -j di` and `make -j i` install the build they made, not the one before it.
