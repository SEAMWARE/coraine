### Fixed

- A build without cor:// (`-DCOR_FEATURE_COR_PROTOCOL=OFF`) compiles again: the HA start-up handed `--corPort` to
  `haInit`, and that option only exists with cor:// (since `--high-availability peers`, #813).
