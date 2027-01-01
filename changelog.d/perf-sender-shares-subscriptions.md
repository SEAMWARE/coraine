### Faster

- **Notifications of a few subscriptions that get most of the writes** (subscriptions on a type): the sender's threads share the
  subscriptions evenly, and one with notifications waiting moves to a thread with less to do. They were spread by a hash of their address, one
  thread full and another not. A `PATCH` that notifies ten, nine of them on the type: 19 000 a second instead of 17 000 on four cores, and
  no longer another figure at every start. A subscription's notifications still go out one at a time, in order.
