### Faster

- The notification sender on the HTTP loop: on a broker that may run on one CPU only, with the built-in server
  on one loop and no cor:// listener, the default `--notifyThreads` (`-1`) no longer starts a sender thread - the
  sender runs as a coroutine of the HTTP loop, a notification of a write that loop served sent with no hand-over
  from one thread to another: on one core the writes that notify are 18-30 % faster, their p99 19-45 % lower
  ([performance](doc/performance.md#the-notification-sender-on-the-http-loop-one-core)). The order per subscription, `--notifyInFlight` and `--notifyQueue` are kept;
  `--notifyThreads 1` asks for the thread. Full, it holds the connection of a write whose notifications find no
  room until they are handed over - the other clients are served meanwhile, and the writes waiting for room get it
  in the order they came.

### Fixed

- The coroutines' event loop (corBase corCoLoopExpire) resumed, in the same round, waits armed during that round:
  a coroutine that armed a short timer again and again, or two that woke each other, could keep the loop from
  its epoll_wait for good. Each round now resumes only what was due, or woken, when it started.
