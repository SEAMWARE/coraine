### Faster

- The image and CI build on the CI base image `2026-12-12-2021eb7` (corLibs#47): libmicrohttpd 1.0.10 with patch 0003 -
  a connection's pool memory is no longer zeroed after every request, nor on a free or a shrink. Measured (one core,
  corDB, 16 connections, ABBA): about 700 instructions a request fewer (-0.9 %); cycles a request within the run noise.
