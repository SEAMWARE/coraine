# mongoc - the MongoDB time-series history plugin

`troe/temporal/mongoc.so`, loaded by `--troe mongoc` - not the current-state plugin of the same name
(`db/currentState/mongoc.so`). The temporal history in MongoDB: the attribute instances in a time-series
collection (`attrs`, meta field `{e, a}`), the entity events in a plain one (`entities`), a database per
tenant: `<--troeName>` and `<--troeName>-<tenant>`. A request's history is written before it returns, after
its response or before it with `--troeSync`. Works with any `--database`. Built with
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
· values: a MongoDB database name · plugin: mongoc-troe

The database of the default tenant's history, and the prefix of the others: tenant `t1` is in `corh-t1`.
On the server of `--database mongoc` it must differ from `--dbName` (default `cor`). Every broker that
writes the same history - the instances of a [High Availability](../../../../doc/high-availability.md) set - uses the same
name.

### `--troeConnectTimeout`

`-troeConnectTimeout` · `CORAINE_TROECONNECTTIMEOUT` · Int · default: `30`
· values: 1-3600 (seconds) · plugin: mongoc-troe

How long a start waits for the server (the driver's `serverSelectionTimeoutMS`). Past it the broker does
not start (exit code 1):

    $ coraine --database corDB --troe mongoc --troePort 19999 --troeConnectTimeout 1
    E: ... troeMongocInit: mongoc TRoE: mongodb://localhost:19999 cannot be reached (1 s, --troeConnectTimeout): No suitable servers found: ...

### `--troeInstanceCap`

`-troeCap` · `CORAINE_TROEINSTANCECAP` · Int · default: `1000000`
· values: 1-1000000 · plugin: mongoc-troe

The most instances per Attribute a temporal retrieve or query returns when it has no `lastN` or `firstN`
(§ 6.4.7.3); more there: a `200` with the first page and a `Link: <...?offsetN=<cap>>; rel="intervalafter"`
header for the next - as [`--troeInstanceCap`](../../../../doc/options.md#--troeinstancecap) of `--troe corDB`.

<!-- end of the options of the mongoc-troe plugin -->
