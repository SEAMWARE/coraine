### Changed behaviour

- A credential header's value (`Authorization`, `Proxy-Authorization`, `Cookie`, `Set-Cookie`, `X-Auth-Token`,
  `Fiware-Token`, any case) is answered as `***`: a subscription's and a csource subscription's
  `notification.endpoint.receiverInfo` and `x-ngsiv2-httpCustom.headers`, a registration's `contextSourceInfo`, a
  Service Registration's `receiverInfo` and a Service Execution's `notification.endpoint.receiverInfo`. Stored and sent
  as given; it was answered as given. `x-ngsiv2-httpCustom.url`'s password is `***` too, as an endpoint URI's is.

### Documentation

- `doc/authorization.md` § 9: the credentials the broker sends on - kept, not answered.
