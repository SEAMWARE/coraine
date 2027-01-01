# Scaling out corDB - a broker per group of tenants

corDB is made for speed: it runs inside the broker, with every entity in RAM. That sets its size - one
broker holds what the RAM of its machine holds. A deployment that outgrows it runs **more brokers, each with
a part of the data**, not a bigger store. Every broker stays small, fast and quick to start.

Two ways to divide the data:

| | by tenant | by entity type |
|---|---|---|
| What routes a request | any HTTP proxy, on the header `NGSILD-Tenant` | a coraine in front, with a registration per type |
| The brokers behind it | know nothing of each other | know nothing of each other |
| A request costs | the proxy's hop | a forward by the front broker |
| Queries, subscriptions | always within one broker | over several types: over several brokers |

**By tenant is the better of the two** where the data divides that way - a customer, a city, a site per tenant.
Tenants share nothing: no query, subscription or relationship crosses them, so nothing is lost by having them
in different brokers.

## How much one broker holds

An entity of five attributes takes about 2 KiB of RAM and 630 bytes of disk. Measured with
[one and ten million of them](performance.md#a-store-of-one-and-ten-million-entities) (2026-10-19):

| Entities | RAM | Disk |
|---:|---:|---:|
| 1 million | 2.04 GiB | 602 MiB |
| 10 million | 19.5 GiB | 5.9 GiB |

It grows in proportion: 100 million such entities would be around 200 GiB of RAM - ten brokers with 20 GiB each,
rather than one. Larger entities take more, and so does `--troe corDB`, the history. The requests were as fast
with ten million entities as with one.

Data that neither fits one broker nor divides belongs in MongoDB
([`--database mongoc`](options.md#--database)): there the entities are on disk, with the part in use in RAM, and
several brokers can share them ([High Availability](high-availability.md)).

## By tenant

Each broker is an ordinary coraine with a `--dbDir` of its own. The proxy has the list of which tenant is where.

```
                         ┌── broker1   tenants north, east    its own --dbDir
client ──► proxy ────────┤
      NGSILD-Tenant      └── broker2   tenant south, and      its own --dbDir
                                       the default tenant
```

Two brokers and nginx, with Docker:

```sh
docker network create scale
docker run -d --name broker1 --network scale -v broker1:/var/lib/coraine/db \
    quay.io/seamware/coraine:0.12.2 --database corDB --troe corDB
docker run -d --name broker2 --network scale -v broker2:/var/lib/coraine/db \
    quay.io/seamware/coraine:0.12.2 --database corDB --troe corDB
docker run -d --name proxy --network scale -p 1026:8080 \
    -v $PWD/nginx.conf:/etc/nginx/nginx.conf:ro nginx:alpine
```

`nginx.conf`:

```nginx
events {}

http {
  upstream broker1 { server broker1:1026; keepalive 64; }
  upstream broker2 { server broker2:1026; keepalive 64; }

  map $http_ngsild_tenant $broker {     # which broker has the tenant
    north    broker1;
    east     broker1;
    south    broker2;
    ""       broker2;                   # requests that name no tenant
    default  "";                        # a tenant nobody has
  }

  server {
    listen 8080;
    client_max_body_size 0;

    location / {
      if ($broker = "") { return 404; }
      proxy_pass          http://$broker;
      proxy_http_version  1.1;
      proxy_set_header    Connection "";
      proxy_set_header    Host $http_host;
      proxy_buffering     off;
    }
  }
}
```

A client sees one broker:

```sh
curl localhost:1026/ngsi-ld/v1/entities -H 'NGSILD-Tenant: east' -H 'Content-Type: application/json' \
     -d '{ "id": "urn:ngsi-ld:Room:1", "type": "Room", "temperature": { "type": "Property", "value": 21 } }'
curl localhost:1026/ngsi-ld/v1/entities/urn:ngsi-ld:Room:1 -H 'NGSILD-Tenant: east'
```

Any proxy that can choose its target by a header does the same: APISIX, Envoy, HAProxy, a Kubernetes Gateway.

- **`default ""` matters.** A tenant comes into being with its first write. Without that line, a misspelt name makes a
  new tenant in whichever broker gets it.
- **What is the broker's is per broker**, not per tenant: the metrics, `/admin` (`GET /admin/tenants` lists that
  broker's tenants), and the `@context`s it hosts (`/jsonldContexts`) - a hosted `@context` is known to the broker it was
  created in.
- **It is scale, not availability.** A broker that is down takes its tenants with it, and only its own. They are
  back when it has started again.

### Moving a tenant to another broker

A tenant is one directory in the `--dbDir`, with its name: its entities, subscriptions, registrations and, with
`--troe corDB`, its history. To move it:

1. Stop both brokers - a broker reads its tenants at the start, and writes their last snapshot at the stop.
2. Move the directory from the one `--dbDir` to the other. The files belong to the user the broker runs as: UID 1026
   in the image.
3. Start both brokers, change the tenant's line in the proxy, and reload it.

The two brokers should be of the same version: a store written by a newer one may not be readable by an older.

With the brokers and the volumes above, `east` from `broker1` to `broker2`:

```sh
docker stop broker1 broker2
docker run --rm -v broker1:/from -v broker2:/to alpine mv /from/east /to/
docker start broker1 broker2
# nginx.conf:  east  broker2;
docker restart proxy
```

## By entity type

When one tenant alone is too big, its entity types can be divided: a broker for `Room`, another for `Car`. Here a proxy is
not enough - a request by id does not say the type, and a query may name several. A coraine in front does it
instead, with the distributed operations of NGSI-LD: it is started with `--distributed`, and a **redirect** registration
tells it which broker has a type.

```sh
curl localhost:1026/ngsi-ld/v1/csourceRegistrations -H 'Content-Type: application/json' -d '{
  "id": "urn:ngsi-ld:ContextSourceRegistration:Room",
  "type": "ContextSourceRegistration",
  "mode": "redirect",
  "information": [ { "entities": [ { "type": "Room" } ] } ],
  "operations": [ "redirectionOps", "retrieveOps", "updateOps" ],
  "endpoint": "http://rooms:1026"
}'
```

`redirect` says that the data is there and not here: what matches is forwarded, and nothing of it is stored in front.
(An `exclusive` registration is for named attributes of one entity, never for a type.) Creating, reading, updating and
deleting by id, batch creation, and a query of one type or of several work through the front broker, without the
client knowing.

- **Every request by id goes to every broker that may have the entity**, as its type is not known. That is the price
  against dividing by tenant, where a request always goes to one.
- **An entity without any attribute stays in the front broker**, whatever its type: in 0.12.2 it is not forwarded.

Brokers that do nothing but route, and one type divided over several brokers, are
[ideas](ideas.md#scaling-out-sharding-by-tenant-and-by-entity-type), not built.
