### New

- `--high-availability peers`: the broker instances of a deployment push their subscription, registration and
  `@context` changes to each other over cor://, and the one that writes answers its client once the others have
  the change - a write is there on every instance for the next request. Any MongoDB, a replica set or not;
  each instance needs a `--corPort` and its own `--csourceAlias`. An instance that does not acknowledge
  within `--haAckTimeout` (100 ms by default) gets what it missed when it answers again, and an instance
  started again makes the others resynchronise. `mongo,peers` runs both channels. `--haHost` gives the
  address the others reach an instance at, where `--httpEndpoint` names a load balancer or a Kubernetes Service.
  [High Availability](doc/high-availability.md#the-peers-channel).

### Fixed

- A cor:// call whose answer had arrived in time was reported as timed out when its caller came to wait for it
  late - several calls started and then awaited one by one, one of the starts slow (a connect to an address that
  does not answer). The wait now reads what has arrived before it gives up (corRest).

### Changed behaviour

- `--high-availability <ip:port>` is refused as "not an HA channel"; it was refused as the address of a
  haaux server not implemented yet.
