### Fixed

- **Kafka notifications: servers that cannot be used are given up after a second with every version of librdkafka** - it took
  10 seconds with 2.3.0 (Ubuntu 24.04's) and with 2.16.0, and with a server listed twice. With 2.16.0, a host name
  that does not resolve also cost more than a CPU core as long as the notification was tried. The log says why when a
  server closes the connection at once.
