# TemporalProperty

An NGSI-LD Property holds a time as a string, or as `{"@type": "DateTime", "@value": "..."}`; a query compares
it as that string. coraine adds a fourth kind of Property: the **TemporalProperty**, an Attribute whose value
is a time. It is beyond TS 104-175 - agreed in ETSI as a user-defined temporal Attribute, not in the
specification yet - and in the build by default (`COR_FEATURE_TEMPORAL_PROPERTY`,
[Building - details](building-details.md#temporal_property)).

```bash
curl localhost:1026/ngsi-ld/v1/entities -H 'Content-Type: application/json' -d '{
  "id": "urn:ngsi-ld:Machine:M1", "type": "Machine",
  "lastService": { "type": "TemporalProperty", "dateTimeValue": "2026-11-30T14:05:00+01:00" },
  "warrantyEnds": { "dateValue": "2028-06-30" },
  "shiftStart":   { "timeValue": "06:00:00Z" }
}'

# the machines serviced after 1 November - a comparison of times, not of strings
curl -G localhost:1026/ngsi-ld/v1/entities -d type=Machine --data-urlencode 'q=lastService>2026-11-01'
```

## The three forms

The value is under one of three keys; the key is the form. All three are core terms, so no @context is needed.
A core term is a name the broker reads the same way everywhere, so the keys are names no model uses for an
attribute: `date` and `time` would have turned every attribute and sub-attribute of those names into a value
key, and given a stored `time` another IRI.

| key | form | text | kept as (int64, nanoseconds) |
|---|---|---|---|
| `dateTimeValue` | DateTime | `YYYY-MM-DDThh:mm:ss[.f][Z\|±hh:mm]` | since 1970-01-01T00:00:00Z |
| `dateValue` | Date | `YYYY-MM-DD` | midnight UTC of that day |
| `timeValue` | Time | `hh:mm:ss[.f][Z\|±hh:mm]` | since midnight UTC; an offset is applied modulo a day |

The time is rendered as observedAt is: in UTC with a `Z`, the fraction to the microsecond (to the nanosecond
with `-hp`), its trailing zeros left out. `12:00:00+02:00` comes back as `10:00:00Z`.

A text that is not its form, a number, two keys, or `value` with `"type": "TemporalProperty"`: **400**.
`unitCode` is refused, as on every Attribute whose value cannot be a number. Everything else an Attribute has,
a TemporalProperty has: sub-attributes, `observedAt`, `datasetId`, several instances. A sub-attribute can be a
TemporalProperty too.

## Representations

| format | `lastService` |
|---|---|
| normalized | `{ "type": "TemporalProperty", "dateTimeValue": "2026-11-30T13:05:00Z" }` |
| concise | `{ "dateTimeValue": "2026-11-30T13:05:00Z" }` - the key tells the type |
| simplified | `{ "dateTimeValue": "2026-11-30T13:05:00Z" }` - the wrapper kept, as for `json` and `vocab` |

In a request, the concise form is the Attribute: `{"dateValue": "2028-06-30"}` creates a TemporalProperty. A merge
or a PATCH in the simplified form (`?format=simplified`) with a bare text keeps the Attribute's form and parses
the text as it. A PATCH with another key changes the form.

In a notification with `showChanges`, the earlier time is `previousDateTimeValue`, `previousDateValue` or
`previousTimeValue` - the key of the form it had, as text.

The temporal API gives every instance in its own form. With `format=temporalValues` the values member is
`dateTimeValues`, `dateValues` or `timeValues` (the first instance's form), and each pair is wrapped -
`[{"dateTimeValue": "..."}, "<timestamp>"]` - as `jsons` and `vocabs` are.

## q and orderBy

A literal in `q` that reads as a time is compared as a time:

| literal | compared with | example |
|---|---|---|
| a DateTime or a Date, unquoted | DateTime and Date TemporalProperties | `lastService>2026-11-01`, `lastService==2026-01-01..2026-12-31` |
| a DateTime or a Date, quoted | DateTime and Date TemporalProperties, and strings | `lastService=="2026-11-30T13:05:00Z"`, `lastService>"2026-11-01"` |
| a Time, unquoted or quoted | Time TemporalProperties, and strings | `shiftStart<07:00:00Z`, `shiftStart<"07:00:00Z"` |
| a list (`==`, `!=`) | any of its items, each as above | `shiftStart==07:00:00Z,"15:00:00Z"` |

A quoted literal is a string too: it compares with a string-valued Property as a string. A string that only starts like a
date (`"2026-11-01x"`) is a string.

Any other pair - a Time literal and a DateTime, a number and any TemporalProperty, a numeric range - is a type
mismatch: nothing matches, except `!=`. A string-valued Property keeps its string comparison: `q` on a
TemporalProperty changes nothing for the attributes that are not one. `orderBy` orders by the time; a
TemporalProperty sorts before a string-valued instance of the same attribute.

The same holds on every store (mongoc, corDB, ramDB), with a declared value index (`--dbValueIndexes`) or without,
in subscriptions, and in temporal queries on every history store (timescale, mongoc, corDB).

## Storage

The time is kept as an int64 of nanoseconds under the store's value member, with a store-only member `@form`
(`"Date"` or `"Time"`; absent for a DateTime). Every store compares, indexes and sorts it as a number.
timescale keeps a TemporalProperty's time in its `TIMESTAMPTZ` column `v_datetime`, to the microsecond, as it
keeps every time.

## Why an int64

Measured 2026-12-09 on a prototype that kept a DateTime-valued Property's time as an int64 beside its text
(the same storage choice), against main 3627b90d: release builds, mongoc on MongoDB 9.0, 10,000 entities,
`-t4 -c32`, CPU idle `deep`, ABBA rounds, medians in requests/s.

| scenario | text only | int64 kept too | |
|---|---|---|---|
| create, a DateTime value | 16,953 | 17,343 | noise |
| create, the same text as a String | 17,727 | 17,412 | noise |
| PATCH a DateTime value | 16,155 | 15,867 | noise |
| retrieve | 75,041 | 75,351 | noise |
| q on a time (`>`, 1 match in 10,000) | 144 | 15,967 | x111 - a string compare scans, an int64 one uses the index |

Storing the int64 costs nothing measurable on writes. The other way to make a query find a time - with no
int64, an `$or` of the string member and the `@value` member in every query - costs every query, a time in it
or not: `q` on a number went from 5,462 to 3,422 requests/s (-37 %), MongoDB's CPU from 5.0 to 8.2 ms per
request. That way was dropped. One more run was dropped: the first create round returned 409s, its warm-up
having created the ids the run then created again.
