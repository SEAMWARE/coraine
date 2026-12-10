# HTTP/2 and HTTP/3

coraine speaks HTTP/1.1 - its servers and its client. This page is where HTTP/2 and HTTP/3 stand for it: what each
would bring, what a deployment can do without them, and what building them takes. Both are on the
[roadmap](roadmap.md#medium-term), HTTP/2 first.

## Today

| | HTTP/1.1 | TLS (`https`) | HTTP/2 | HTTP/3 |
|---|---|---|---|---|
| the broker's server, libmicrohttpd (`--httpServer mhd`, the default) | yes | yes - [`--https`](options.md#--https) | no (libmicrohttpd 1.x has none) | no |
| the broker's server, corHttp (`--httpServer builtin`) | yes | no - it refuses `--https` at start | no | no |
| the broker's client, corRest (notifications, forwarding, distributed operations) | yes, keep-alive pooled | yes | no | no |

**The client's connections.** corRest keeps the connections it opens - HTTP/1.1 connections are persistent unless
a response says `Connection: close`; an HTTP/1.0 response keeps its connection only with `Connection: keep-alive`
(RFC 9112 § 9.3). After a request, its connection waits in a pool for the next request to the same host, port and
scheme, and is closed:

- unused for 60 seconds - every connection in the pool is checked each time a connection is taken from it;
- when the pool already holds 4 idle connections to that host, port and scheme;
- when the server has closed it - seen before it is reused;
- after a request on it failed or timed out.

None of these is a request header's to change: a registration's `contextSourceInfo` naming `Connection`,
`Keep-Alive`, `Proxy-Connection`, `Transfer-Encoding`, `TE`, `Trailer`, `Upgrade`, `Content-Length` or `Host` is
ignored on the forwarded request (TS 104 175 § 9.5.1, TS 104 176 § 6.5.4), and a subscription's `receiverInfo`
naming one of them (or `Date`) is a 400.

The NGSI-LD HTTP binding (ETSI GS CIM 009 / TS 104 176) names the HTTP/1.1 RFCs; its semantics (RFC 9110) are those
of every HTTP version, and nothing in the binding ties NGSI-LD to HTTP/1.1.

**Without either, a deployment can have both today at its edge**: nginx, Envoy or APISIX in front speaks HTTP/2 and
HTTP/3 to its clients and HTTP/1.1 keep-alive to coraine. That is also where the public web uses them: HTTP/3 is
offered by about 40 % of websites (W3Techs, 2026) - 89 % of those behind Cloudflare - and ends at the CDN or proxy,
which speaks HTTP/1.1 or HTTP/2 to the server behind it.

## HTTP/2

**What it brings to a broker** - in the order of what it is worth:

1. **Browsers: many streams over one connection.** A browser opens about 6 HTTP/1.1 connections per host, and each
   open [Server-Sent Events](sse.md) stream holds one: a page - a c³ dashboard - gets 6 live subscriptions per
   broker. HTTP/2 carries about 100 concurrent streams on one connection. Browsers speak HTTP/2 over TLS only
   (ALPN `h2`).
2. **Header compression (HPACK).** NGSI-LD requests repeat the same headers - `Link` with the @context,
   `NGSILD-Tenant`, `Accept`, a token - and HPACK sends a repeated header as an index into a table.
3. **Server to server: little.** Notification receivers are nearly all HTTP/1.1 webhooks; between brokers,
   [cor://](cor-protocol.md) is the binary path. HTTP/2 without TLS (`h2c`, with prior knowledge) would serve both,
   for those that speak it.

**What a proxy in front already gives**: all of 1 and 2 towards the clients - the proxy holds the browsers' HTTP/2
connections and keeps a pool of HTTP/1.1 keep-alive connections to coraine. Native HTTP/2 matters for a broker its
clients reach directly.

**Building it** - in corHttp, the builtin server, behind a build switch of its own (`COR_FEATURE_HTTP2`):

1. **TLS in corHttp** (OpenSSL), with ALPN - the browsers' way to HTTP/2, and `--https` for the builtin server.
2. **HTTP/2 in corHttp.** A connection carries one request at a time today; with HTTP/2 it carries many streams, so
   what belongs to a request moves from the connection to the stream: the request object, suspend and resume (a
   request waiting for its database or a forward), and the response being written. An SSE stream becomes one
   stream among the connection's others. HPACK-decoded header values are copied (today they are pointers into the
   read buffer, NUL-terminated in place). Flow control: per stream and per connection, the window updated as the
   broker consumes a request body.
3. **The client (corRest)**: only when receivers ask for it.

**The library: nghttp2, or our own.** nghttp2 implements the framing, HPACK and flow control and does no I/O of its
own - it takes the bytes read and gives the bytes to write - so it sits in corHttp's event loop; it is what curl
and Apache httpd use, MIT, in every Linux distribution. It ends corHttp's "corAlloc, corBase and libc only" in the
build that has HTTP/2. Our own: frames, HPACK (with its Huffman table) and flow control, about 3 000 - 5 000 lines,
and the rule kept. **Open.**

**Measured first, before it is built**: nginx with HTTP/2 in front of coraine, driven by `h2load`, against coraine
over HTTP/1.1 - many small reads in parallel on one connection, many SSE streams from one client, and the bytes HPACK
saves on NGSI-LD requests. What native HTTP/2 can win is at most what the proxy shows.

## HTTP/3

HTTP/3 is HTTP over QUIC, on UDP. **What it brings**: a connection that survives a change of network (a phone from
Wi-Fi to cellular), a first request in fewer round trips, and no head-of-line blocking - a lost packet holds back
its own stream only. Those pay on lossy, high-latency or changing links: devices and apps on cellular, the field.
On a LAN or in a datacenter, TCP with keep-alive serves as well, and QUIC in user space costs more CPU per byte
than the kernel's TCP.

**Building it**: after HTTP/2, whose per-stream request model it shares. QUIC brings TLS 1.3 inside it, UDP
sockets on the loop, and two libraries - ngtcp2 (QUIC) and nghttp3 (HTTP/3), the pair curl's HTTP/3 uses
without its experimental label. Until then: the proxy in front.

Sources: [W3Techs, HTTP/3](https://w3techs.com/technologies/details/ce-http3),
[by reverse proxy](https://w3techs.com/technologies/breakdown/ce-http3/proxy);
[curl, HTTP/3](https://curl.se/docs/http3.html).
