### New

- Service Execution: a Service Registration's `receiverInfo` - `[ { key, value } ]`, headers on every request to its
  http(s) or cor:// executor (the invocation and the cancel), the executor's credentials (`Authorization`) say. This
  broker's name; GR CIM-055 has no member for it yet. And `notification.endpoint.receiverInfo` - a registration's
  notification, an execution's own - headers on the execution's notifications. A header the broker sets
  (`Service-Execution`, `Content-Type`, `Link`, `NGSILD-Tenant`) or HTTP's own is refused, 400.

### Fixed

- `POST /ngsi-ld/v1/services` with a `notification` that has no `endpoint` (`"notification": {}`) crashed the broker;
  it is a 400.
