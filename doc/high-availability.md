# High Availability (running more than one broker)

Several Coraine instances behind a load balancer, sharing one MongoDB, their caches kept in step by
`--high-availability`: by MongoDB's change streams (`mongo`), by the instances pushing their changes to
each other (`peers`), or both.

## What an HA setup is

Three parts, and all three are needed:

1. **Two or more Coraine instances** (pods, containers, hosts).
2. **A load balancer** in front of them. A request may land on any instance - there is no session
   affinity and none is needed.
3. **MongoDB**, shared by all instances, used through the `mongoc` database plugin - a replica set for
   the `mongo` channel, any MongoDB for `peers`.

## Why the instances must be kept in sync

Each instance keeps its subscriptions, registrations and @contexts in RAM, pre-compiled, so that
matching an update or forwarding a request never costs a database round trip. A subscription or
registration created on one instance lands in **that instance's** caches. Without
`--high-availability` the other instances never learn about it, and because the load balancer
spreads requests, the symptoms look *intermittent*: notifications sent by some instances and not
others, forwarded requests that work on one instance and `404` on the next.

`--high-availability` keeps them in step, over one channel or both:

- **`mongo`** - every instance watches the shared database with a MongoDB **change stream** and is
  *pushed* every subscription, registration and @context change as it is written - no polling, no
  interval to tune. Instances never connect to each other and need no knowledge of each other: no peer
  list, no extra port. Needs a replica set.
- **`peers`** - the instance that writes pushes the change to every other one over cor:// and answers
  its client **once they have it**. Any MongoDB; each instance needs a cor:// port and a name of its own.
  See [The peers channel](#the-peers-channel).
- **`mongo,peers`** - both: each change arrives twice, each arrival a re-read of the same item.

## Choosing the channel

| | `mongo` | `peers` |
|---|---|---|
| MongoDB | a replica set | any |
| A write read back at once on another instance | not guaranteed - the stream is asynchronous | always there: the writer answers after the others acknowledged |
| Cost per subscription / registration / @context write | none | the acknowledgements: +0.2 ms p50 (measured below) |
| Instances know each other | no | yes: a group in the collection `haMembers`, a cor:// port each |
| A break in the channel | the stream is reopened; what was written meanwhile is missed until a restart | what an instance missed is kept for it and sent when it answers; an instance started again makes the others resynchronise |
| MongoDB privileges | `find` + `changeStream` on all databases | `readWrite` on Coraine's own |

Measured 2026-12-22, release build, one host, CPU idle states deep, a single-node replica set; 500 subscriptions
created on one instance, each read from a second one right after the `201`, two runs per setup:

| setup | create p50 | create p99 | the second instance had it at the `201` |
|---|---|---|---|
| no HA, one instance | 0.75-0.79 ms | 1.51 ms | - |
| `mongo`, 2 instances | 0.74-0.77 ms | 1.41 ms | 34 and 149 of 500; the rest 0.2 ms later (p99 0.34 ms) |
| `peers`, 2 instances | 0.92-1.01 ms | 1.67-1.93 ms | 500 of 500 |
| `peers`, 3 instances | 0.95-0.99 ms | 1.88-2.01 ms | 500 of 500 |

The change stream reports a write once a majority of the replica set has it: on a single node that is at
once, on a real replica set it adds the replication round trip. The pushes go to all instances in parallel,
so a third instance costs no more than the second.

## Requirements

| | |
|---|---|
| Database plugin | `mongoc` - an in-memory store is nobody else's, and the broker refuses `--high-availability` with it. |
| MongoDB (`mongo`) | A **replica set**. A single node is enough to run the mechanism (`mongod --replSet rs0`, then `rs.initiate()` once); real HA needs real redundancy in the database too. |
| MongoDB (`peers`) | Any MongoDB. |
| MongoDB version | 4.0 or later (`mongo`: a change stream over the whole deployment). |
| MongoDB privileges (`mongo`) | `find` and `changeStream` on **all** databases - see [below](#mongodb-privileges). |
| Each instance (`peers`) | A [`--corPort`](options.md#--corport) the others can reach, its own [`--csourceAlias`](options.md#--csourcealias), and a host of its own the others can reach: [`--haHost`](options.md#--hahost), by default the host of [`--httpEndpoint`](options.md#--httpendpoint). |
| Temporal history (TRoE) | `--troe timescale` (one PostgreSQL shared by every instance) or `--troe none`. A history kept inside the process (`ramDB`, `corDB`) would hold, in each instance, only the writes that instance served; the broker refuses it with `--high-availability mongo`. See [Temporal history](#temporal-history). |
| Coraine | The same version on every instance. |

The replica set, the credentials and the auth database are given in the connection URI:

```
--dbURI "mongodb://<user>:<password>@<host1>,<host2>,<host3>/?replicaSet=rs0&authSource=admin"
```

### MongoDB privileges

If MongoDB runs with authentication, the user Coraine connects as needs more than `readWrite` on
Coraine's own databases. Each instance watches the **whole deployment** with one change stream - a
tenant is a database of its own, and new tenants appear at any time - and MongoDB only allows that to
a user with the `find` and `changeStream` actions on every database. A role that grants exactly that:

```js
use admin
db.createRole({
  role:       "coraineHaWatch",
  privileges: [ { resource: { db: "", collection: "" }, actions: [ "find", "changeStream" ] } ],
  roles:      []
})
db.grantRolesToUser("<the Coraine user>", [ { role: "coraineHaWatch", db: "admin" } ])
```

(The built-in `readAnyDatabase` role also covers it, but grants more than is needed.)

## Enabling it

Off by default. Enable it on **every** instance, with the option or its environment variable - they
are the same setting:

```
coraine --dbURI "mongodb://.../?replicaSet=rs0" --high-availability mongo
CORAINE_HIGH_AVAILABILITY=mongo

coraine --corPort 2026 --csourceAlias b1 --httpEndpoint http://10.0.0.5:1026 --high-availability peers
CORAINE_HIGH_AVAILABILITY=peers
```

The instances of one deployment may mix `peers` and `mongo,peers`; an instance with `mongo` alone is not
in the group and gets no pushes.

An instance started with `--high-availability mongo` **refuses to start** - it does not fall back to
running unsynchronised - when:

* the database is not a replica set, or
* the change stream cannot be opened, typically because of the [privileges](#mongodb-privileges):

```
E: ... mongocHaWatchStart: -ha mongo: unable to open the change stream (not authorized on admin to execute command { aggregate: 1, pipeline: [ { $changeStream: { allChangesForCluster: true } } ] ... }). The stream watches the whole deployment ...
X: ... main: unable to start the HA channel 'mongo'
```

On Kubernetes this shows as pods in a crash loop with that message. Grant the role and they start.

## How the change stream works

* One change stream per instance covers **every tenant** in a single thread. It is opened at startup,
  **before** the caches are loaded from the database, and nothing is applied until the load is done -
  so nothing written by another instance in between can be missed.
* Each event names the item and the operation - insert, update, delete; the instance re-reads that
  one item and updates the relevant cache. An instance also receives its own changes; applying them
  again is harmless.
* **Adding an instance** needs no action anywhere: it loads the caches at startup and then watches.
  Removing one needs nothing either.
* **If the connection drops** (a brief network loss, a primary failover), the MongoDB driver resumes the
  stream by itself. If it cannot, the error is logged and the stream is reopened 5 seconds later - from
  that moment, not from where it left off - and the instance keeps serving meanwhile:

  ```
  E: ... HA: change stream error (...) - restarting the stream in 5 seconds
  ```

  ⚠️ Changes made between the break and the reopen are **not** applied until the instance restarts
  (with `mongo,peers` the pushes cover them).

## The peers channel

* **The group** is the MongoDB collection `haMembers` in the [`--globalDb`](options.md#--globaldb) database:
  one document per instance - its `--csourceAlias`, its cor:// address, a boot id drawn at each start, and a
  lease. The lease is 30 s, renewed every 10 s; a document whose lease ran out is gone (a TTL index), and a
  graceful stop removes its own.
* **At start** an instance puts itself in the group, reads it, and says hello to every member
  (`POST /ngsi-ld/ex/v1/ha/members` over cor://), then loads its caches - so whatever a member wrote before
  this instance could get its pushes is in the database when the caches are loaded.
* **A hello is checked** against the group: the alias must be listed there with that address and boot id.
  An alias that is another instance's own is refused, and logged by both.
* **A write** of a subscription, registration or @context - create, update, replace, delete, through any API -
  is pushed to every member in parallel (`POST /ngsi-ld/ex/v1/ha/changes`: kind, operation, tenant, id), and
  the client gets its answer once every member acknowledged or [`--haAckTimeout`](options.md#--haacktimeout)
  (100 ms by default) has passed. Each member re-reads the item from the database and updates its cache;
  the push carries no content, so the database stays the only source of what an item is. Entity writes are
  not pushed: entities are not cached. The counters of subscriptions and registrations are not pushed either:
  they are statistics, flushed to the database.
* **An instance that did not acknowledge** is marked down. What it misses from then on is kept for it - each
  item once, up to 1024, past that a full resynchronisation instead - and sent when it answers again; it is
  tried after 1 s, 2 s, 4 s, then every 8 s. Down for longer than a lease and with no lease left, it has left
  the group.
* **An instance started again** (a known alias with a new boot id) or **back after leaving the group** may
  have died between a write and its push, so the others resynchronise: every subscription, registration and
  hosted @context in the database and in the caches is read again.
* **What grows with the group**: the acknowledgements a subscription, registration or @context write waits
  for - in parallel, so the slowest one counts, not their number. Entity updates, queries and notifications
  cost the same with one instance or ten. The group holds up to 64 instances.

### Consistency model

With `mongo`, propagation is **eventual, but push-based** - typically milliseconds after the write is
committed. It is *not* instantaneous: a client that creates a subscription and immediately sends an entity
update through the load balancer may have the update handled by an instance that has not applied the new
subscription yet.

With `peers`, the write's answer comes after every member has applied it: the next request sees it,
whichever instance it lands on. An instance that did not acknowledge within `--haAckTimeout` is the
exception - it gets the change when it answers again.

## Temporal history

With `--troe timescale` every instance writes the history of the requests it serves into the one
shared PostgreSQL, and any instance answers a temporal query with all of it. Nothing about history is
synchronised between the instances, so nothing is written twice and nothing is lost when an instance
goes:

- **Schema migrations** at startup hold a PostgreSQL advisory lock: instances that start together
  upgrade the schema once.
- **A tenant's database** created by two instances at the same moment is created once; the second
  `CREATE DATABASE` is taken as done.
- **Instance ids** are UUIDs, unique whichever instance creates them.

Two things are each instance's own:

- **The clock.** An instance stamps the history it writes (`modifiedAt`, `createdAt`) with its own
  clock, and those stamps order the instances of an attribute and give the Entity its `modifiedAt`.
  Keep the instances' clocks synchronised (NTP); a skew between two instances is a skew in the order
  of the writes they served.
- **When the history is written.** By default an instance queues a request's history for its
  writers right after its response, and a writer writes it, with the history of the other requests
  queued meanwhile, in one transaction ([TimescaleDB history](installation.md#timescaledb-history---troe-timescale)).
  An instance that dies between the response and that commit leaves the write in the current state
  and not in the history - with `--troeSync` too, which queues it before the response but does not
  wait for the commit.
- **The shared PostgreSQL down.** Every instance keeps serving the current state; each holds the
  history of the writes it serves, up to 8 MiB, and loses what does not fit; `/ready` stays 200
  ([The database down](installation.md#the-database-down)). `--troeDownExit` makes an instance exit
  instead.

## Troubleshooting: instances that disagree

The symptom: MongoDB holds everything, but each instance only knows what was created on it - a
subscription created through instance 1 is known to instance 1 only, one created through instance 2
to instance 2 only, and the rest know neither. Clients that list subscriptions to "reconcile" them
then see different answers depending on which instance replies, and create duplicates.

1. **Is `--high-availability` set on every instance?** Without it there is no synchronisation at
   all, and this is exactly what that looks like. An instance with `mongo` alone is not in a `peers`
   group: it gets no pushes.
2. **`peers`: is every instance in the group?** At start each one logs the group it joined, and each
   other member logs it in:

   ```
   I: ... HA peers: 'b2' (cor://10.0.0.6:2026) joined a group of 3 broker(s)
   I: ... HA peers: 'b2' (cor://10.0.0.6:2026) is in the group
   ```

   The group is the collection `haMembers` of the [`--globalDb`](options.md#--globaldb) database (`coraine`
   by default): one document per instance, `_id` its `--csourceAlias`, `url` its cor:// address. Then, by
   what the logs say:

   - `HA peers: 'b2' (cor://...) did not acknowledge (...)` on every write - the others cannot reach b2 at
     that address: its host (`--haHost`, else the `--httpEndpoint` host) is not one they can reach
     (`localhost`, a name only the clients resolve), or its `--corPort` is closed between them. The changes are kept for it and sent when it answers.
   - `HA peers: cor://.../ngsi-ld/ex/v1/ha/members answered 400` - the member answering does not find the
     one saying hello in `haMembers` under that address and boot id: the two are not on the same MongoDB or
     `--globalDb`.
   - `HA peers: a broker at ... says it is 'b1' - this broker's own --csourceAlias` - two instances have the
     same `--csourceAlias`.
   - `HA peers: the lease of 'b1' could not be renewed` - that instance does not reach MongoDB; the others
     drop it from the group 30 s later, and take it back, resynchronising, when it says hello again.
3. **`mongo`: is the change stream working?** Grep every instance's log for `HA: change stream error`. A
   `not authorized ... $changeStream ... allChangesForCluster` there means the
   [privileges](#mongodb-privileges) are missing. (Versions that refuse to start in that case show it
   as a failed start instead.)
4. **`mongo`: grant the privileges**, then **restart the instances** - a rolling restart is fine. A running
   instance retries the stream every 5 seconds, so once the privileges are in place it starts receiving
   changes by itself, but changes made before that are **not** replayed. A restart makes every instance
   load the complete state from MongoDB and watch from there.
5. **Check**: create a subscription through the load balancer, then ask **each instance directly**
   (not through the load balancer) for `GET /ngsi-ld/v1/subscriptions/<id>`. Every instance must answer
   `200`.
6. **Clean up duplicates** created while the instances disagreed - synchronising does not remove them;
   they are real subscriptions. `GET /ngsi-ld/v1/subscriptions` answers from the instance's cache, so to
   see what is really stored, look in MongoDB (the `subscriptions` collection of the tenant's
   database), or ask each instance once it has been restarted, and `DELETE` the extras.

## WebSocket subscriptions of an instance gone

A subscription that notifies a WebSocket connection (`--transports ws`, see [WebSocket](websocket.md#subscriptions))
names the connection's run: `urn:ngsi-ld:WebSocket:<run>-<n>`, the run being the instance's boot id. A
connection lives in one instance. When that instance is killed or crashes, its connections are gone, but
its subscriptions are in the shared database, and every instance would go on matching them.

* Every instance writes the **beat** of its run every **10 seconds**: a document `{ id: <run>, beat: <ms> }`
  in the collection `runs` of the default tenant's database.
* On each of its beats, an instance reads the beats of all runs. A run with **no beat for 60 seconds**
  is gone. Every subscription, periodic subscription and context source subscription, in every tenant,
  that notifies a connection of a run with no beat document, or a run that is gone, is deleted. Then the
  beat document of each run that is gone is deleted.

  ```
  I: ... HA: run 1a2b3c4d5e6f7a8b gone - no beat for 60 s; its WebSocket subscriptions deleted
  ```

  An instance killed is thus cleaned up 60 to 70 seconds later by any instance alive, also when it never
  comes back.
* An instance whose own beat has not been written for 60 seconds (the database not reachable from it)
  is gone for the others: they delete its subscriptions. It closes all its WebSocket connections, with
  status 1012 (*Service Restart*), and a client reconnects, maybe to another instance:

  ```
  W: ... HA: no beat of this run (1a2b3c4d5e6f7a8b) written for 60 s - the other instances take it for gone; every WebSocket connection closed (1012)
  ```
* An instance stopped (SIGTERM) closes its connections, which deletes their subscriptions, and deletes its
  beat document.

The time of a beat is the clock of the instance that wrote it, so the clocks of the instances must agree
to within a few tens of seconds. A version of Coraine without beats (before the build feature `HA_RUNS`)
writes none: next to an instance that writes beats, its WebSocket subscriptions are deleted within 10
seconds. A rolling upgrade from such a version loses the WebSocket subscriptions of the instances not
yet upgraded, and their clients get notifications again only after they subscribe again.

A subscription on an event stream ([Server-Sent Events](sse.md), the endpoint `urn:ngsi-ld:self`)
names no run: under `--high-availability`, one of an instance killed stays.

## What synchronisation does **not** cover

**Snapshots** (NGSI-LD § 16). Each instance loads them at startup, but changes to them are not
synchronised: a snapshot created through one instance is known to the others only after they restart.

**A hosted @context deleted while its push was lost** (`peers`: the writer died before the instance that
missed it answered again). The resynchronisation reads again the @contexts the database has; the @context
cache also holds the @contexts downloaded from elsewhere, so one that is in no database is not dropped. It
stays cached in that instance until it restarts.
