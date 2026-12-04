### New

- `--database mongoc`, `--troe mongoc`: the MongoDB server's version logged at start (an `I` line, `--verbose`), and a
  warning when it is 8.0 - on a Linux kernel 6.19
  or newer, 8.0 up to 8.0.20 crashes about a minute after its start and later 8.0 releases may refuse to start
  (MongoDB SERVER-121912, SERVER-136848).

### Documentation

- Installation, MongoDB server: MongoDB 8.0 and Linux 6.19+ as a warning of its own - which 8.0 releases crash,
  which refuse to start and on which kernels, and that a host's kernel upgrade can stop a running `mongo:8.0`.
