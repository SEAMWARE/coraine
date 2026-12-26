### New

- `--dbCoroutines` (mongoc): a request that waits for MongoDB runs as a coroutine of the built-in HTTP server's loop
  instead of on a worker thread - the plugin's own MongoDB stream waits through the loop. With `--httpServer builtin`,
  TRoE `none` or `corDB`, MongoDB over plain TCP; otherwise the broker says which is missing and keeps the workers.
  ([Command-line options](doc/options.md#--dbcoroutines), [Coroutines](doc/coroutines.md))

### Faster

- `mongoc` with `--dbCoroutines`, against the default (libmicrohttpd, 32 workers): attribute GET +74 % on 4 cores
  (77 000 -> 134 500 requests/s, p99 1.5 -> 0.42 ms) and +68 % on one; PATCH +27 % and +40 %.
  ([Performance](doc/performance.md#mongoc-coroutines))
- The built-in HTTP server: a request that runs as a coroutine keeps its connection in the loop's epoll - two
  `epoll_ctl` calls a request fewer, and none at all on a kept-alive connection with nothing to report meanwhile.
