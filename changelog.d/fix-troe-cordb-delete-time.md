### Fixed

- With `--troe corDB`, an entity's deletion time in its history is the same instant as the `deletedAt` of its deletion notification (single, batch and NGSIv2 delete). The history used to record a second, slightly later clock read.
