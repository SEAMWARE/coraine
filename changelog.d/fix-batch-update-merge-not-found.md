### Fixed

- Batch Update and Batch Merge, forwarded to Context Sources: an entity is "not found" only where nobody has it. An
  entity updated locally or by a source is no longer listed under `errors` with the other side's 404 (a source's
  "not found", or the broker's own for an entity held only by a source), and an entity found nowhere gets one 404
  instead of one from the broker and one from each source.
