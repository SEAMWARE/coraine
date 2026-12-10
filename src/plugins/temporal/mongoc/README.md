# mongoc - the MongoDB time-series history plugin

`troe/temporal/mongoc.so`, loaded by `--troe mongoc` - not the current-state plugin of the same name
(`db/currentState/mongoc.so`). The temporal history in MongoDB: the attribute instances in a time-series
collection (`attrs`, meta field `{e, a}`), the entity events in a plain one (`entities`), a database per
tenant: `<--troeName>` and `<--troeName>-<tenant>`. A request's history goes to the tenant's writer threads (`--troeWriters`),
after its response or before it with `--troeSync`; while the server is down it is held, up to 8 MiB. Works with any `--database`. Built with
`COR_FEATURE_TROE_MONGOC` (on by default).

Also documented in: [Command-line options](../../../../doc/options.md#plugin-mongoc-troe-loaded-by-troe-mongoc)
and [MongoDB history](../../../../doc/installation.md#mongodb-history-troe-mongoc) in Installation & Administration.

## Options

<!-- options of the mongoc-troe plugin: copied from doc/options.md by tools/pluginOptions.sh - edit them there -->

### `--troeHost`

`-troeHost` · `CORAINE_TROEHOST` · String · default: `localhost`
· values: a host name or IP address · plugin: mongoc-troe

The MongoDB server's host. With `--troePort` it makes the URI `mongodb://<troeHost>:<troePort>`. Not used
when `--troeURI` is given.

    coraine --troe mongoc --troeHost mongo-history

### `--troePort`

`-troePort` · `CORAINE_TROEPORT` · UShort · default: `27017`
· values: 1-65535 · plugin: mongoc-troe

The MongoDB server's TCP port, MongoDB's own default. Not used when `--troeURI` is given.

### `--troeUser`

`-troeUser` · `CORAINE_TROEUSER` · String · no default - no user: the connection is not authenticated
· values: a MongoDB user name · plugin: mongoc-troe

The user the broker authenticates as, used only together with `--troePwd`: both given, the URI is
`mongodb://<troeUser>:<troePwd>@<troeHost>:<troePort>`. Percent-encoded as [`--dbUser`](../../../../doc/options.md#--dbuser) is: the
broker passes it as it is. Not used when `--troeURI` is given.

### `--troePwd`

`-troePwd` · `CORAINE_TROEPWD` · String · no default - no password: `--troeUser` is ignored
· values: the password · plugin: mongoc-troe

The password of `--troeUser`, percent-encoded. A secret: `GET /admin/config` shows its value as `"***"`;
given as `CORAINE_TROEPWD` it is not on the command line.

    CORAINE_TROEUSER=coraine CORAINE_TROEPWD="$(cat /run/secrets/mongo)" coraine --troe mongoc --troeHost mongo

### `--troeURI`

`-troeURI` · `CORAINE_TROEURI` · String · no default - the URI is built from `--troeHost`, `--troePort`, `--troeUser`, `--troePwd`
· values: a MongoDB connection string (`mongodb://...`, `mongodb+srv://...`) · plugin: mongoc-troe

The whole connection string, passed to the driver as it is: several hosts, a replica set, TLS, an
authentication database. Given, `--troeHost`, `--troePort`, `--troeUser` and `--troePwd` are not used; the
database names still come from `--troeName`. A secret, as a URI may carry a password: `GET /admin/config`
shows `"***"`.

    coraine --troe mongoc --troeURI "mongodb+srv://coraine:pw@cluster0.example.net/"

### `--troeName`

`-troeName` · `CORAINE_TROENAME` · String · default: `corh`
· values: a MongoDB database name, at most 44 characters · plugin: mongoc-troe

The database of the default tenant's history, and the prefix of the others: tenant `t1` is in `corh-t1`
([A tenant's history database name](../../../../doc/options.md#a-tenants-history-database-name)). On the server of `--database mongoc`
it must differ from `--dbName` (default `cor`). Every broker that writes the same history - the instances of
a [High Availability](../../../../doc/high-availability.md) set - uses the same name. Longer than 44 characters it leaves a
tenant's part no room in MongoDB's 63 bytes, and the start is refused (as timescale's `--troeName`).

### `--troeConnectTimeout`

`-troeConnectTimeout` · `CORAINE_TROECONNECTTIMEOUT` · Int · default: `30`
· values: 1-3600 (seconds) · plugin: mongoc-troe

How long a start waits for the server - it is tried every 2 s, the time a request waits for a server it cannot
reach. Past it the broker does not start (exit code 1):

    $ coraine --database corDB --troe mongoc --troePort 19999 --troeConnectTimeout 3
    W: ... troeMongocInit: mongoc TRoE: the history database cannot be reached - trying again every 2 s, for 3 s (--troeConnectTimeout)
    E: ... troeMongocInit: mongoc TRoE: failed to initialise the default-tenant database (3 s, --troeConnectTimeout) - mongodb://localhost:19999 cannot be reached: No suitable servers found: ...

### `--troeWriters`

`-troeWriters` · `CORAINE_TROEWRITERS` · Int · default: `8`
· values: 0-64 · plugin: mongoc-troe

The writer threads per tenant, each with a client of the pool while it writes - what they do: the plugin's
section above. `0`: no writers - every request writes its own history, after its response (before it with
`--troeSync`), and nothing is held while the server is down: a request whose history does not go in loses
it, counted.

### `--troeDownExit`

`-troeDownExit` · `CORAINE_TROEDOWNEXIT` · Int · default: `0`
· values: 0-86400 (seconds) · plugin: mongoc-troe

What the broker does when the history's server goes down while it serves. `0`: it keeps serving the current
state and its subscriptions; the history is held in memory, up to 8 MiB, retried, and written when the
server is back - past 8 MiB it is lost, and counted. With `<s>` the broker exits (code 1, at once, no clean
stop) after `<s>` seconds of the server down while history is held, or at the first document of history that
would be lost, whichever comes first. The history held is lost at the exit. With `--troeWriters 0` it exits
at the first history lost.

    coraine --database corDB --troe mongoc --troeDownExit 30

### `--troeInstanceCap`

`-troeCap` · `CORAINE_TROEINSTANCECAP` · Int · default: `1000000`
· values: 1-1000000 · plugin: mongoc-troe

The most instances per Attribute a temporal retrieve or query returns when it has no `lastN` or `firstN`
(§ 6.4.7.3); more there: a `200` with the first page and a `Link: <...?offsetN=<cap>>; rel="intervalafter"`
header for the next - as [`--troeInstanceCap`](../../../../doc/options.md#--troeinstancecap) of `--troe corDB`.

### `--troeValueIndexes`

`-troeValueIndexes` · `CORAINE_TROEVALUEINDEXES` · String · no default - no declared indexes (the admin API can add some)
· values: attribute IRIs, comma-separated, or a JSON array of `{ "attribute", "tenant"? }`; at most 20 · plugin: mongoc-troe

The attributes whose `q` value terms an index of the history serves, for temporal queries. Each declaration
is three partial indexes of `attrs`, partial on the attribute (`meta.a`): `cor_n_<id>` on `{meta.a, vn}` (a
number), `cor_t_<id>` on `{meta.a, vs}` (a string), `cor_a_<id>` on `{meta.a, va}` (an array - an array
matches `==`, a range and a list by an element, so those read the attribute's arrays too). In the history
database of every tenant it covers, applied when a tenant's history is opened; an index `cor_n_*` /
`cor_t_*` / `cor_a_*` that no declaration names is dropped then. No entity type: a history document holds
none - a declaration with one is refused (`409` from the admin API, the start stops for the option). Each
costs the writes of its attribute's history. The format and the other rules are those of
[`--dbValueIndexes`](../../../../doc/options.md#--dbvalueindexes); `/admin/troeIndexes` as for timescale
([TimescaleDB (the history)](../../../../doc/installation.md#timescaledb-the-history)), its declarations kept in the default
tenant's history database (`metadata`, `_id: "troeIndexes"`). Needs `COR_FEATURE_DB_INDEXES` (on by default).

Measured 2026-12-02 (MongoDB 8.2.12, 20 000 instances of one attribute, one an array): `vn == 5` reads 10
buckets with the index, 10 000 without; a range 30; the array instances 1. The indexes take 248 KiB
(`cor_n_`) and 20 KiB (`cor_a_`).
An index holds a bucket's lowest and highest value, so it skips the buckets whose range misses the value:
with each entity's values in a narrow range the pre-filter takes 1.9 ms instead of 5.7 (5 000 entities); with
each spread over the whole range it skips none and costs 6-8 % of the request
([Performance](../../../../doc/performance.md#the-q-pre-filter-and-declared-indexes-of-the-mongodb-history)).

    coraine --database corDB --troe mongoc --troeValueIndexes https://example.org/speed

<!-- end of the options of the mongoc-troe plugin -->
