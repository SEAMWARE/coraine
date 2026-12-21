### New

- A context source registration's read-only members of TS 104-175 clause 5.2.6.5.3 - `status`, `timesSent`,
  `timesFailed`, `lastSuccess`, `lastFailure` - are in its GET (one, or a query), each once it has a value; a PATCH
  keeps them (they are this broker's, in memory)

### Changed behaviour

- A PATCH of a registration ends its running `management.cooldown`, as for a subscription's

### Fixed

- A forward declined because the registration was in its cooldown was counted as a failed one and set
  `lastFailure`: every declined request restarted the cooldown, so a busy registration never left it
