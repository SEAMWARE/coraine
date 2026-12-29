# Geo-queries on any GeoProperty

A geo-query (`georel`, `geometry`, `coordinates` - TS 104 175 § 7.2.4) runs on one GeoProperty of each entity:
the one `geoproperty` names, `location` when it names none. coraine adds one value: **`geoproperty=*`**, the
geo-query on **any** GeoProperty. An entity matches when one of its GeoProperties does, whatever its name.

```bash
# every entity with a GeoProperty within 10 km of Madrid - its location, an origin, a position, ...
curl -G 'localhost:1026/ngsi-ld/v1/entities' --data-urlencode 'type=Room,Bus' \
     --data-urlencode 'georel=near;maxDistance==10000' --data-urlencode 'geometry=Point' \
     --data-urlencode 'coordinates=[-3.70,40.42]' --data-urlencode 'geoproperty=*'
```

`*` is not a name: an attribute name cannot hold one (§ 5.2.2.3), so it never meets an attribute's, and no
@context expands it.

## What matches

| georel | an entity matches when |
|---|---|
| `near;maxDistance==N` | one of its GeoProperties is, all of it, at most N metres away |
| `near;minDistance==N` | one of its GeoProperties is, all of it, more than N metres away |
| `within`, `contains`, `intersects`, `overlaps`, `equals` | one of its GeoProperties is |
| `disjoint` | one of its GeoProperties is disjoint - an entity with a GeoProperty in Paris and another in Madrid is disjoint from a box around Madrid |

An entity with no GeoProperty matches none of them, `disjoint` included (§ 7.2.4: "Entities which do not convey
the target GeoProperty of the query shall be considered as non-matching").

## Several instances

Of a GeoProperty with several instances (`datasetId`), named or by `*`, any instance is enough for the entity to match
(§ 10.4.3.4), `disjoint` and `minDistance` included. A `near` puts the entity where its nearest matching instance is. The
distance *order* (`orderBy=location;dist-asc`) is by the default instance.

## Where

| | `*` |
|---|---|
| `GET /ngsi-ld/v1/entities`, `POST /ngsi-ld/v1/entityOperations/query` (`geoQ.geoproperty`) | yes |
| a subscription's `geoQ.geoproperty` | yes |
| `GET /ngsi-ld/v1/csourceRegistrations` | a registration's `location`, `observationSpace` or `operationSpace` |
| a distributed query | forwarded as it is; no registration is left out by its geometry (the entities behind it may have GeoProperties its geometries say nothing about) |
| the temporal API (`/temporal/entities`, `/temporal/entityOperations/query`) | 400 BadRequestData |

The NGSIv2 API plugin ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2)) queries with `*` when an NGSIv2
geo-query (`coords`) names no `geoproperty`: an NGSIv2 entity has one geo attribute, whatever its name.

## How each store does it

- **corDB, ramDB, subscriptions**: every GeoProperty of the entity, with GEOS, exactly as for one named. A `near`
  comes back nearest first - by the nearest of an entity's matching GeoProperties.
- **mongoc**: an `$or` of the geo-query on every instance of every GeoProperty the database has had (the fields its
  2dsphere indexes are built for, `mongocGeoIndex.c`); the same for a named GeoProperty that has had more than one
  instance in the database. With one, the ordinary case, it is one field, and `near` from a Point MongoDB's `$geoNear`.
  A database with none answers `[]` without asking MongoDB. In the `$or`, `near`
  is not `$near` (MongoDB takes `$near` neither inside an `$or` nor more than once): `maxDistance` is
  `$geoWithin` a `$centerSphere` of that radius; with a `minDistance` the broker decides, on the entities that have a
  GeoProperty. The entities come nearest first: every match is read, and its distance taken by the broker.

## near, from any geometry

The reference geometry of `near` is any GeoJSON geometry but a GeometryCollection. § 7.2.4 defines the two distances by
the buffer around it - every point at that distance or less (OGC 06-103r4 § 6.1.2.4):

| | an entity matches when |
|---|---|
| `maxDistance` | its geometry is **within** the buffer: all of it, so a line or a polygon that is partly farther away does not match |
| `minDistance` | its geometry is **disjoint** from the buffer: its nearest point is farther away |

A geometry partly in the buffer matches neither. For a Point the two are simply its distance. The entities come nearest
first, by the shortest distance between the two geometries.

```bash
# every building within 1500 m of a stretch of road
curl -G 'localhost:1026/ngsi-ld/v1/entities' --data-urlencode 'type=Building' \
     --data-urlencode 'georel=near;maxDistance==1500' --data-urlencode 'geometry=LineString' \
     --data-urlencode 'coordinates=[[13.35,52.56],[13.39,52.56]]'
```

On **mongoc**, from a Point, MongoDB does it (`$geoNear`, by the 2dsphere index). From any other geometry it cannot:
MongoDB is asked for the entities that the rest of the query selects and that have the GeoProperty, and the broker takes
each one's distance. The cost follows the number of those entities, not the number of matches: a `type`, a `q` or a
`scopeQ` beside the geo-query keeps it down.

Which part of a line or a polygon has to be within `maxDistance`, from a Point, is one of the differences below.

## MongoDB's answer, or OGC's

§ 7.2.4 takes the relations from OGC 06-103r4, which has them in the plane: a side is a straight line in longitude and
latitude. `corDB`, `ramDB`, subscriptions and the temporal stores calculate that way. MongoDB calculates on the globe, and
on **mongoc** its answer to `within` a polygon, `intersects`, `disjoint` and `near` from a Point is the broker's. The two
differ on the boundary, along long sides, and in `near;maxDistance` for lines and polygons partly farther away: `$geoNear`
matches them, the `$or` of circles above (`*`, several instances) does not.

With [`--dbGeoExact`](options.md#--dbgeoexact) (default off) the broker decides, and `mongoc` answers as the others do.
[What it costs](performance.md#exact-geo-queries-on-mongodb).

## The build switch

`COR_FEATURE_GEOPROPERTY_ANY` (default ON, [building](building-details.md#geoproperty_any)). Off: `geoproperty=*`
in a query, and `"geoproperty": "*"` in a subscription's `geoQ`, are answered **501** "not in this build".
