### Fixed

- `GET /metrics` while a counter gained a digit and outgrew the render buffer: the last metrics were cut or garbled - it is rendered again into a buffer grown to fit
