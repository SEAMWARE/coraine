### Changed behaviour

- An http(s) endpoint with user information (`http://user:password@host/...`) is refused, 400 BadRequestData, on
  create and PATCH of a subscription's `notification.endpoint.uri`, a csource subscription's and a registration's
  `endpoint`, and on a Service Registration's `endpoint` and `notification.endpoint.uri` and a Service Execution's
  `notification.endpoint.uri`. An http(s) URI has no user information (RFC 9110 4.2.4), and nothing sent it: every notification,
  forwarded request and service invocation to one failed. The credentials go in `receiverInfo` (a registration: `contextSourceInfo`)
  as an `Authorization` header. `mqtt://user:password@` is unchanged; an `@` in a path or a query is not user
  information.
