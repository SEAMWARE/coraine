//
// FILE            orionFabricate.js
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// A made-up Orion (NGSIv2) deployment, as Orion's published database model describes its MongoDB:
// 'migtestv2' (the default service), 'migtestv2-t1' (service t1), 'migtestv2-t2' (service t2: names that are
// no NGSI-LD names, renamed by orionE2E.sh) and 'migtestv2-t3' (service t3: subscriptions that are not migrated).
// The migrated subscriptions notify orionE2E.sh's receiver, localhost:19833. Run by orionE2E.sh:
//
//   mongosh --quiet --host localhost:27018 orionFabricate.js
//
const T0 = 1704164645.123;   // 2024-01-02T03:04:05.123Z
const T1 = 1704171845.5;     // 2024-01-02T05:04:05.500Z

function attr(type, value, md, cre, mod)
{
  const a = { type: type, value: value, creDate: cre || T0, modDate: mod || cre || T0, mdNames: [] };
  if (md) { a.md = md; a.mdNames = Object.keys(md).map(k => k.replace(/=/g, '.')); }
  return a;
}

function entity(id, type, servicePath, attrs, extra)
{
  const doc = { _id: { id: id, type: type, servicePath: servicePath }, attrs: attrs,
                attrNames: Object.keys(attrs).map(k => k.replace(/=/g, '.')), creDate: T0, modDate: T1 };
  return Object.assign(doc, extra || {});
}

let d = db.getSiblingDB('migtestv2');
d.dropDatabase();

d.entities.insertMany([
  entity('Room1', 'Room', '/', {
    temperature: attr('Number', 23.5, { TimeInstant: { type: 'DateTime', value: T1 }, unitCode: { type: 'Text', value: 'CEL' },
                                        accuracy: { type: 'Number', value: 0.5 } }, T0, T1),
    name:        attr('Text', 'Kitchen'),
    occupied:    attr('Boolean', false),
    layout:      attr('StructuredValue', { walls: 4, windows: [ 'N', 'S' ] }),
    tags:        attr('StructuredValue', [ 'a', [] ]),
    lastClean:   attr('DateTime', 1704067200),
    pressure:    attr('Float', 1013),
    comment:     attr('Text', null, { unitCode: { type: 'Text', value: 'MTR' } }),
    location:    attr('geo:point', '40.418889, -3.691944'),
    area:        attr('geo:box', [ '40.0, -4.0', '41.0, -3.0' ]),
    refBuilding: attr('Relationship', 'B1')
  }),
  entity('urn:ngsi-ld:Building:HQ', 'Building', '/', {
    footprint:   attr('geo:json', { type: 'Polygon', coordinates: [ [ [ 0, 0 ], [ 1, 0 ], [ 1, 1 ], [ 0, 0 ] ] ] })
  }),
  entity('B1', 'Building', '/', {
    floors:      attr('Number', 3),
    wings:       attr('StructuredValue', [ 'east' ]),
    nextTo:      attr('Relationship', [ 'urn:ngsi-ld:Building:HQ', 'B1' ]),
    owner:       attr('Relationship', 'Acme Inc.')
  }, { expDate: new Date('2030-01-01T00:00:00Z') }),
  entity('Room1', 'Room', '/north/floor2', {
    temperature: attr('Number', 19),
    refBuilding: attr('Text', 'urn:ngsi-ld:Building:HQ')
  })
]);

// Subscriptions: one of each NGSI-LD form an NGSIv2 subscription takes (orionExport.py, SubExport); the ones that are
// not migrated are in service t3
const NEVER = 9223372036854;
d.csubs.insertMany([
  // a pattern on the ids of a type, q, a watched attribute, counters - Cygnus' kind; a metadata list with builtin ones
  { _id: '65a1b2c3d4e5f6a7b8c9d0e1', servicePath: '/#', expiration: NEVER, reference: 'http://localhost:19833/notify',
    entities: [ { id: '.*', type: 'Room', isPattern: true, isTypePattern: false } ], attrs: [], conditions: [ 'temperature' ],
    metadata: [ 'accuracy', 'previousValue', 'actionType' ],
    expression: { q: 'temperature>40', mq: '', georel: '', geometry: '', coords: '' }, format: 'normalized', status: 'active',
    count: 12, lastNotification: T1, lastSuccess: T1, lastFailure: T0, lastFailureReason: 'timeout', lastSuccessCode: 200,
    custom: false },
  // a custom notification on one entity of the root service path (the id rule names it), with macros
  { _id: '65a1b2c3d4e5f6a7b8c9d0e2', servicePath: '/', expiration: NEVER, reference: 'http://localhost:19833/x/${id}',
    entities: [ { id: 'Room1', type: 'Room', isPattern: false, isTypePattern: false } ], attrs: [ 'temperature' ], conditions: [],
    format: 'normalized', status: 'active', custom: true, method: 'PUT', headers: { 'X-Auth': 'k' }, qs: { a: '${id}' },
    payload: 'T=${temperature}', timeout: 2000 },
  // a type pattern, an id pattern, alterationTypes entityChange (metadata no change), onlyChangedAttrs, mq,
  // a service path subtree, throttling, an expiration, maxFailsLimit, inactive
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e3'), servicePath: '/north/#', expiration: 1893456000, reference: 'http://cygnus:5050/n',
    entities: [ { id: 'Room', type: '^Ro', isPattern: true, isTypePattern: true } ], attrs: [ 'temperature', 'name' ],
    conditions: [], expression: { q: 'temperature==10..30;name==Kitchen,Hall', mq: 'temperature.accuracy<1' },
    format: 'keyValues', status: 'inactive', altTypes: [ 'entityChange', 'entityDelete' ], notifyOnMetadataChange: false,
    onlyChanged: true, throttling: 5, maxFailsLimit: 3, description: 'rooms up north' },
  // a geo-query (box), covered, a builtin attribute in q, entityUpdate (every update), no type at all
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e4'), servicePath: '/#', expiration: NEVER, reference: 'http://localhost:19833/geo',
    entities: [ { id: '.*', type: '', isPattern: true } ], attrs: [ 'temperature', 'humidity' ], conditions: [],
    expression: { q: 'dateModified>2024-01-01', georel: 'coveredBy', geometry: 'box', coords: '41,-2;40,-4' },
    format: 'simplifiedKeyValues', status: 'active', altTypes: [ 'entityUpdate', 'entityCreate' ], covered: true },
  // exceptAttrs (blacklist): NGSI-LD's notification.omit - every attribute but these; oneshot: notifies once, then paused
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e5'), servicePath: '/#', expiration: NEVER, reference: 'http://localhost:19833/except',
    entities: [ { id: 'Room1', type: 'Room', isPattern: false } ], attrs: [ 'layout', 'tags', 'area', 'location', 'refBuilding' ],
    blacklist: true, conditions: [ 'temperature' ], format: 'keyValues', status: 'oneshot' },
  // MQTT: the topic (a leading '/'), QoS 1, a user and password - published as NGSIv2 publishes, the body alone
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e6'), servicePath: '/#', expiration: NEVER, reference: 'mqtt://localhost:11892',
    topic: '/rooms/temp', qos: 1, retain: false, user: 'iot', passwd: 'pw1', entities: [ { id: 'Room1', type: 'Room', isPattern: false } ],
    attrs: [ 'temperature' ], conditions: [ 'temperature' ], format: 'normalized', status: 'active' },
  // a JEXL filter (jexlExpression): Room1 notifies only above 45
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e7'), servicePath: '/', expiration: NEVER, reference: 'http://localhost:19833/jexl',
    entities: [ { id: 'Room1', type: 'Room', isPattern: false } ], attrs: [ 'temperature' ], conditions: [ 'temperature' ],
    format: 'normalized', status: 'active', jexlExpression: 'temperature > 45' },
  // JEXL in a custom template's macro
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e8'), servicePath: '/', expiration: NEVER, reference: 'http://localhost:19833/double',
    entities: [ { id: 'Room1', type: 'Room', isPattern: false } ], conditions: [ 'temperature' ], format: 'normalized',
    status: 'active', custom: true, payload: 'T=${temperature * 2}' },
  // mqttCustom, retained: the topic with a macro, a payload reading another entity (contextReferences, B1 by its NGSIv2 id)
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0e9'), servicePath: '/', expiration: NEVER, reference: 'mqtt://localhost:11892',
    topic: '/rooms/${id}/building', qos: 0, retain: true, custom: true, payload: '${temperature} in a building of ${contextReferences[0].floors} floors',
    contextReferences: [ { id: 'B1', type: 'Building' } ], entities: [ { id: 'Room1', type: 'Room', isPattern: false } ],
    conditions: [ 'temperature' ], format: 'normalized', status: 'active' }
]);

d.registrations.insertOne(
  { _id: '65a1b2c3d4e5f6a7b8c9d0f1', format: 'normalized', fwdMode: 'all', servicePath: '/', status: 'active', expiration: 9223372036854,
    contextRegistration: [ { entities: [ { id: 'Room2', type: 'Room', isPattern: false, isTypePattern: false } ],
                             attrs: [ { name: 'humidity', type: 'Number' } ], providingApplication: 'http://cp:1234/v2' } ] });

d = db.getSiblingDB('migtestv2-t1');
d.dropDatabase();
d.entities.insertOne(entity('urn:ngsi-ld:Room:R9', 'Room', '/', { temperature: attr('Number', 7) }));

// service t3: the subscriptions that are not migrated, each for a reason of its own
d = db.getSiblingDB('migtestv2-t3');
d.dropDatabase();
d.csubs.insertMany([
  // NGSIv1, a Kafka url with a path, a name with no NGSI-LD name, a q that has no NGSI-LD form, an anchored id pattern the id rule
  // cannot follow (the rule names the scope, the subscription is on every service path)
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0f4'), servicePath: '/#', reference: 'http://r/5', format: 'JSON', status: 'active',
    entities: [ { id: '.*', type: 'Room', isPattern: true } ] },
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0f5'), servicePath: '/#', reference: 'kafka://k:9092/t', kafkaTopic: 't', format: 'normalized',
    status: 'active', entities: [ { id: '.*', type: 'Room', isPattern: true } ] },
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0f8'), servicePath: '/#', reference: 'http://r/9', format: 'normalized', status: 'active',
    entities: [ { id: '.*', type: 'Room', isPattern: true } ], conditions: [ 'temp-in' ] },
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0f9'), servicePath: '/#', reference: 'http://r/10', format: 'normalized', status: 'active',
    entities: [ { id: '.*', type: 'Room', isPattern: true } ], expression: { q: 'name==\'say "hi"\'' } },
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0fa'), servicePath: '/#', reference: 'http://r/11', format: 'normalized', status: 'active',
    entities: [ { id: '^Room', type: 'Room', isPattern: true } ] }
]);

// service t4: JEXL naming attributes --rename renames (co2-level, hum) - the expressions are not rewritten
d = db.getSiblingDB('migtestv2-t4');
d.dropDatabase();
d.csubs.insertMany([
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0b1'), servicePath: '/#', reference: 'http://r/b1', format: 'normalized', status: 'active',
    entities: [ { id: '.*', type: 'Air', isPattern: true } ], custom: true, payload: 'CO2 ${co2-level}' },
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0b2'), servicePath: '/#', reference: 'http://r/b2', format: 'normalized', status: 'active',
    entities: [ { id: '.*', type: 'Air', isPattern: true } ], jexlExpression: 'hum > 50 && humidity < 90' }
]);

// service t5: Kafka - with a key and credentials (a password no URI could carry), and custom with macros in topic and key
d = db.getSiblingDB('migtestv2-t5');
d.dropDatabase();
d.csubs.insertMany([
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0c1'), servicePath: '/#', reference: 'kafka://k1:9092,k2:9092', kafkaTopic: 'rooms', format: 'normalized',
    status: 'active', custom: false, key: 'line-7', user: 'orion', passwd: 'p@ss:/w', saslMechanism: 'SCRAM-SHA-256', securityProtocol: 'SASL_SSL',
    entities: [ { id: '.*', type: 'Room', isPattern: true } ] },
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0c2'), servicePath: '/#', reference: 'kafka://k1:9092', kafkaTopic: '${id}-t', format: 'normalized',
    status: 'active', custom: true, key: '${id}', headers: { 'X-T': '${temperature}' }, payload: 'T=${temperature}',
    entities: [ { id: '.*', type: 'Room', isPattern: true } ] },
  // an ngsi template as Orion 4.5.0 stores it: each attribute with mdNames, md only when it has metadata
  { _id: ObjectId('65a1b2c3d4e5f6a7b8c9d0c3'), servicePath: '/#', reference: 'kafka://k1:9092', kafkaTopic: 'ngsi', format: 'normalized',
    status: 'active', custom: true, entities: [ { id: '.*', type: 'Room', isPattern: true } ],
    ngsi: { id: 'x-${id}', attrs: { temperature: { type: 'Number', value: '${temperature+1}', md: { evalPriority: { type: 'Number', value: 1 } }, mdNames: [ 'evalPriority' ] },
                                    name: { type: 'Text', value: '${name}', mdNames: [] } } } }
]);

d = db.getSiblingDB('migtestv2-t2');
d.dropDatabase();
d.entities.insertOne(entity('urn:ngsi-ld:AirSensor:A1', 'Air-Sensor', '/', {
  'temp=in':   attr('Number', 21, { 'cal-date': { type: 'Text', value: '2024-01-01' } }),
  'co2-level': attr('Number', 410),
  humidity:    attr('Number', 40)
}));
