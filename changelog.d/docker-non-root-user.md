### Changed behaviour

- The image runs the broker as the user `coraine`, UID and GID 1026, not root (FIWARE's Docker guidelines;
  Kubernetes' `runAsNonRoot`). It owns `/var/lib/coraine` (the corDB store), `/var/log/coraine` and the DDS
  bridge's types directory. A volume written by an earlier image, as root, is the broker's after one
  `chown -R 1026:1026` - docker/README.md has the command; a bind-mounted directory has to be writable by UID
  1026. The Kubernetes examples set `runAsUser`, `runAsGroup` and `fsGroup` 1026.
