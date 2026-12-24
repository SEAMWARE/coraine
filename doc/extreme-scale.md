# What if I need 100 million requests a second, and HA?

A design, not a product: no deployment known today needs it. What is built is the pieces - corDB linked into
the broker, distributed operations, cor://, and high availability over a shared MongoDB
([High Availability](high-availability.md)). This note puts them together for a load two orders of magnitude
beyond anything seen, and says what would have to be built and measured first.

## The arithmetic

From [Performance](performance.md#every-scenario-2026-12-17), one physical core, PGO release, 2026-12-16/17:

| one core | corDB (on disk) | mongoc |
|---|---:|---:|
| PATCH | 106 455 req/s | 14 707 req/s |
| retrieve by id | 113 829 req/s | 25 245 req/s |
| create | 65 454 req/s | 24 285 req/s |

Measured core scaling stops at eight cores: 5.8 times one core ([core scaling](performance.md#every-scenario-2026-12-17)).
Taking that efficiency (72 %) to a 32-core broker - an extrapolation, not a measurement:

| 100 M PATCH/s | per 32-core broker | brokers for the load | with a second per shard (HA) |
|---|---:|---:|---:|
| corDB | ~2.4 M/s | ~41 | ~82 |
| mongoc | ~340 k/s | ~300 | ~300 (HA is the shared database) - and a MongoDB cluster taking 100 M writes a second |

Then the network: a PATCH of a few hundred bytes, its answer, and - with corDB pairs - the same write once more to
the second broker of the shard. At ~500 bytes a request that is ~400 Gbit/s into the deployment, ~10 Gbit/s into
each of 41 corDB shards and as much again out to its partner. No single load balancer carries that: the spreading
has to be in the network itself (ECMP, DNS, anycast) or in the clients.

## The shape

1. **Shards**, each a broker with corDB linked in - by tenant first, then by entity type, a big type split by id
   ([sharding](ideas.md#scaling-out-sharding-by-tenant-and-by-entity-type)). A shard holds its entities and the
   subscriptions and registrations about them: an update is matched where it is written, with no cross-shard step.
2. **Two brokers per shard** - a shard of one process is scale without HA. The two hold the same data, corDB
   replicated between them ([below](#two-brokers-one-shard)).
3. **Routing** - every request to the shard that owns its entity ([below](#routing)).
4. **The rest of NGSI-LD across shards** - a query over several types, a subscription over several types, a batch
   mixing them: distributed operations, which coraine has (forwarding, merging and paging over sources, distributed
   subscriptions), over cor://.

## Two brokers, one shard

The two brokers of a shard must hold the same data, and a write acknowledged to a client must survive the loss of
either - no data lost by design. Two ways:

**Log shipping.** The broker that takes a write appends it to its corDB log - as today - and streams the log to its
partner over cor://, which applies it. The client gets its answer once the partner has acknowledged the write. The
stream is batched - many writes to an acknowledgement - so the LAN round trip costs latency, not throughput. Both
brokers serve reads; one of them takes the writes, the other forwarding the writes it receives - one writer, so no
conflicting writes ([the pair in detail](ideas.md#extreme-availability-two-cordb-brokers-per-shard)).

**Shared files.** Both brokers' corDB on the same files: the log on the disk is the shared database. corDB's state
is in RAM, so each broker applies what the other appends (on a local disk inotify says when: no polling); a write
holds an fcntl lock from "apply the log to its end" through "append", or an update decided on stale RAM is lost.
Reads stay local; writes of the two brokers are serialised. On one host and one disk it protects from a process
dying, not from the host; across hosts it needs shared storage, fencing for a broker hung with the lock, and a
clustered file system (GFS2, OCFS2) with its lock manager - milliseconds a lock.

At 2.4 M writes a second a shard, the serialised writes of shared files do not keep up; log shipping is the one for
this load.

## Routing

The tenant is in every request (`NGSILD-Tenant`): a proxy routes on it. The entity type is not - a request by id
(`PATCH /entities/{id}/attrs`, `GET /entities/{id}`, `DELETE`) names no type. Three ways to get from a request to its
shard:

- **The id names the type** - `urn:ngsi-ld:<Type>:<id>`, a convention NGSI-LD does not require. Where a deployment
  enforces it, a proxy routes by URL prefix, no hop added.
- **Routing coraines** - a broker build with no store, exclusive registrations per type pointing at the shards; a
  request by id needs an id -> shard directory. Any request, any client - at the cost of one hop, over cor://.
- **The client routes** - it reads the registrations once, and sends each request to its shard itself. No hop, no
  proxy; the clients have to be written for it.

Routing coraines take every request once more - routers in proportion to the load, their cost per forward not yet
measured on its own (a chain of three brokers over cor://: [forwarding](performance.md#throughput--per-core)). The
first and third ways have no such tier.

## What would come first

1. **Log shipping, measured** - a corDB pair against one corDB broker: the throughput kept and the latency added.
   If the round trip eats corDB's lead over MongoDB, the rest of this note is not worth building.
2. **Core scaling past eight cores** - the table above extrapolates from eight to 32.
3. **The routing**, the one the deployment's clients allow - for routing coraines, the cost of a forward per core.
4. **Failover** - which broker of a shard takes over the other's writes, and how a returning one catches up (the
   log from where it left).
