### Fixed

- A Channel made over the API (`POST /ngsi-ld/ex/v1/channels`) could lose its first sample: the bridge has it
  before its entity is pre-populated, and a bridge that samples at once (Modbus polls on the spot) found no entity
  to write - a change-only transport never sent that value again. Such a sample now pre-populates and is written.
