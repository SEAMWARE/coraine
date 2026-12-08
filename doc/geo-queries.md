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
| `near;maxDistance==N` | one of its GeoProperties is at most N metres away |
| `near;minDistance==N` | one of its GeoProperties is at least N metres away |
| `within`, `contains`, `intersects`, `overlaps`, `equals` | one of its GeoProperties is |
| `disjoint` | one of its GeoProperties is disjoint - an entity with a GeoProperty in Paris and another in Madrid is disjoint from a box around Madrid |

An entity with no GeoProperty matches none of them, `disjoint` included (§ 7.2.4: "Entities which do not convey
the target GeoProperty of the query shall be considered as non-matching"). Each GeoProperty's default instance
is the one queried (an instance with a `datasetId` is not), as for a named `geoproperty`.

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
- **mongoc**: an `$or` of the geo-query on every GeoProperty the database has had (the names its 2dsphere
  indexes are built for, `mongocGeoIndex.c`). A database with none answers `[]` without asking MongoDB. `near`
  is not `$near` (MongoDB takes `$near` neither inside an `$or` nor more than once): `maxDistance` is
  `$geoWithin` a `$centerSphere` of that radius - § 7.2.4's "within the buffer" - and `minDistance` is not
  `$geoWithin` one. For a Point value both are exact. A LineString or Polygon partly inside the circle matches
  `minDistance`, where § 7.2.4 asks it to be disjoint from the buffer. The entities come in the store's order,
  not by distance.

## The build switch

`COR_FEATURE_GEOPROPERTY_ANY` (default ON, [building](building-details.md#geoproperty_any)). Off: `geoproperty=*`
in a query, and `"geoproperty": "*"` in a subscription's `geoQ`, are answered **501** "not in this build".
