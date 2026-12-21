### Changed behaviour

- A PATCH of a subscription ends its running cooldown (`notification.endpoint.cooldown`, or `--cooldownMillis`):
  whatever the PATCH changes, the next notification is tried

### Fixed

- A periodic subscription started its cooldown only after three failures in a row, trying the 2nd and the 3rd
  inside it; it now starts at the first failure, as TS 104-175 clause 5.2.6.6.1 has it and as a change-driven
  subscription does
