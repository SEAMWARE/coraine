### New

- The notification sender (`--notifyThreads`, default one per CPU; `--notifyInFlight`, `--notifyQueue`; build switch
  `COR_FEATURE_NOTIFY_ASYNC`): HTTP notifications are sent by threads of their own, each an event loop with many on
  their way at once - the thread that served the write (with libmicrohttpd one of its I/O threads) no longer waits
  for receivers, one after the other. A subscription's notifications go out in order, one at a time; those of
  different subscriptions at once. A full sender makes the write wait, none is dropped. `--notifyThreads 0`: as before.

### Changed behaviour

- The notifications of one write to several subscriptions reach their receivers in any order (`--notifyThreads 0`:
  one after the other, as before); those of one subscription still in order. A
  subscription's counters (`timesSent`, `lastSuccess`, ...) are counted when the answer is there, after the write's
  response.
