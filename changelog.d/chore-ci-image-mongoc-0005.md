### Faster

- Stopping a broker on `mongoc`: 7-8 ms, from 23-447 ms (mean 250 ms). The image, the CI and the `.deb` packages build
  the MongoDB C driver 2.5.7 with a fifth patch of ours (corLibs#48, CI base image `2026-12-16-785ab35`): a cancel of
  the server monitor's awaitable hello wakes its poll at once, where it waited for the next 500 ms slice - every
  `mongoc_client_pool_destroy()` paid it.
