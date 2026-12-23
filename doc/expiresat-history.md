# expiresAtHistory - the history of an entity's expiresAt

An entity's `expiresAt` (TS 104-175 § 5.2.4) is a DateTime of the entity, set by the user: no Attribute, no system
attribute. The temporal representation of an entity has no instances of it, and in a temporal entity `expiresAt`
is the DateTime the spec defines. Its history is kept under a member of its own, **`expiresAtHistory`**: an instance
per value `expiresAt` had - what a client needs to know when each value was set, and until when the entity was meant
to live.

`expiresAtHistory` is coraine's own member (not in the NGSI-LD API, see [/ngsi-ld/ex/v1](ex-prefix.md)). It is
recorded by every TRoE store (`--troe timescale`, `corDB`, `mongoc`) and answered the same by each.

## Its instances

```json
"expiresAtHistory": [
  {
    "type":       "Property",
    "value":      "2099-01-01T00:00:00Z",
    "observedAt": "2026-12-23T18:13:46.547484Z",
    "createdAt":  "2026-12-23T18:13:46.547484Z",
    "modifiedAt": "2026-12-23T18:13:46.547484Z",
    "instanceId": "urn:ngsi-ld:Instance:8dd439ed-df0c-470f-bb5b-838446309d5b"
  },
  {
    "type":       "Property",
    "value":      "urn:ngsi-ld:null",
    "deletedAt":  "2026-12-23T18:13:46.714104Z",
    "createdAt":  "2026-12-23T18:13:46.714104Z",
    "modifiedAt": "2026-12-23T18:13:46.714104Z",
    "instanceId": "urn:ngsi-ld:Instance:4b0f0d7c-2a59-4d43-9a8c-5a3c3f8a0e11"
  }
]
```

- **value**: the DateTime `expiresAt` was set to, as the entity rendered it when it was written (6 fraction digits at
  most, 9 with `--high-precision`, trailing zeros dropped).
- **observedAt**: a copy of the write's `modifiedAt`, as the Scope's history has it (§ 5.3.2.5): the instances have a
  time on the default axis, so `timerel` keeps them and `format=temporalValues` pairs each value with it.
- **createdAt**, **modifiedAt**: the time of the write. In the answer **with or without** `options=sysAttrs`:
  `expiresAt` is the user's, and so is its history.
- A removed `expiresAt` (`"expiresAt": "urn:ngsi-ld:null"` in a merge, or a Replace without one) is an instance
  with the value `urn:ngsi-ld:null` and `deletedAt`, and no `observedAt` - as every deleted instance (§ 5.3.2.5).

## Which writes record an instance

| Write | Instance |
|---|---|
| Create (`POST /entities`, batch create, batch upsert of a new entity) with `expiresAt` | the first value |
| Merge (`PATCH /entities/{id}`, batch update, batch merge, batch upsert in update mode) with `expiresAt` | the value written, or the deletion |
| Replace (`PUT /entities/{id}`, batch upsert in replace mode) | a new or changed value; the deletion when the new entity has none; nothing when it is unchanged |

An entity that expires is deleted: its history ends with the entity's deletion, as any entity's.

## In the answers

- `/temporal/entities` and `/temporal/entities/{id}`: an array of instances, as above.
- `format=temporalValues`: `{ "type": "Property", "values": [[value, observedAt], ...] }`.
- `format=aggregatedValues`: not there - the aggregated representation has a member per Property and
  Relationship (§ 5.3.2.7); a DateTime is nothing to aggregate.
- `pick` and `omit` name it as `expiresAtHistory`: the member has no @context term, the name is not expanded.
- `attrs` selects Attributes: `attrs=P1` answers without `expiresAtHistory`, as without the Scope.
- [Timepoint](timepoint.md) (an entity as it was at `timeAt`): the entity has the `expiresAt` it had then - its plain
  member again, no `expiresAtHistory` in a Core API entity.

## Build

No build switch: the history is part of the TRoE. What it costs is a history row per write that carries
`expiresAt`; a write without one costs a name compare per entity member.
