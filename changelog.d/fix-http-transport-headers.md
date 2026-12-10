### Fixed

- A registration's `contextSourceInfo` naming one of HTTP's connection headers - `Connection`, `Keep-Alive`,
  `Proxy-Connection`, `Transfer-Encoding`, `TE`, `Trailer`, `Upgrade` - had it sent on every forwarded request:
  `Connection: close` cost the connection after each request, and `Transfer-Encoding` made the request unreadable
  to the context source. They are now ignored, as `Content-Length` and `Host` were (TS 104 175 § 9.5.1). The same
  for the notifications: a subscription's `receiverInfo` stored before this version, and an NGSIv2 subscription's
  `httpCustom.headers`.
- An HTTP/1.0 server's response without `Connection: keep-alive` left its connection in the client's pool; the next
  request to that server went out on it and, when the server had not closed it yet, timed out. Such a connection is
  now closed after its response (RFC 9112 § 9.3).
- An idle connection to a server was only closed when another request went to that same server: one never contacted
  again kept its connections, and their sockets, open for good. Now every connection idle for 60 seconds is closed
  at the broker's next outgoing request, to any server. See [The client's connections](doc/http-versions.md#today).

### Changed behaviour

- A subscription whose `notification.endpoint.receiverInfo` names `Connection`, `Keep-Alive`, `Proxy-Connection`,
  `TE`, `Trailer` or `Upgrade` is refused with 400 BadRequestData, as `Content-Length`, `Host`, `Transfer-Encoding`
  and `Date` already were.
