### New

- The container image (quay.io/seamware/coraine) carries the NGSIv2 API plugin, `ngsiv2.so`: `--apiPlugins admin,ngsiv2`
  serves the NGSIv2 API (`/v2/...`) beside NGSI-LD on the same port. It is built in the image against the broker it
  ships with, and the image is not published unless `/v2/entities` answers. The image's default `--apiPlugins` is still
  `admin`.
