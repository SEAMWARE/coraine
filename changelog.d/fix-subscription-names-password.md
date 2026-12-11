### Fixed

- A subscription's `notification.pick` and `notification.omit` name attributes: they are stored expanded with the
  request's `@context` and answered compacted with the `@context` of the GET, as `notification.attributes` is. They
  were stored and answered as sent. The core `@context` gives their values no `@type: @vocab`, so JSON-LD does not
  do it; the broker does.

### Changed behaviour

- The password of an endpoint URI (`mqtt://user:pass@host/topic`, `http://user:pass@host`) is `***` in a response:
  a subscription's `notification.endpoint.uri`, a context source subscription's, a registration's `endpoint`. The
  broker keeps the password and uses it.
