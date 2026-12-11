### Faster

- NGSIv2 (the `ngsiv2` API plugin) on `corDB` and `ramDB`: the `/v2/entities` reads run on the I/O thread that read
  them, as `/ngsi-ld/v1/entities` does, no worker - a route of an API plugin declares it (corRest's `onIoThread` route
  bit). One core, 16 connections: by id 90 000 - 98 000 requests a second (71 000 before), a page of 20 16 200 (13 000).
