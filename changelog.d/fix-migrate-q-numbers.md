### Fixed

- `tools/migrate`: a number of an NGSIv2 `q` that is none in NGSI-LD (`.5`, `+1.5`, `007`) is written as one (`0.5`, `1.5`, `7`), and a number of 64 characters or more is a number, as in the NGSIv2 plugin
