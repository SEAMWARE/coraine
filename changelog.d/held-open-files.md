### Fixed

- The broker raises its limit on open files to the hard limit (`ulimit -Hn`), and has at most half of it in notifications on their way: with the 1024 that a container without a `--ulimit` has, about 900 notifications at once failed the rest, and the broker accepted no client any more
- Idle connections to receivers are closed in time also when no notification follows
