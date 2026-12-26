### Fixed

- A build without cor:// (`-DCOR_FEATURE_COR_PROTOCOL=OFF`) compiles again. The default that puts the notification
  sender on the HTTP loop when there is one CPU asked whether cor:// listens, and that variable does not exist in
  such a build.
