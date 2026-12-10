//
// FILE            orionFabricate.js
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// A made-up Orion (NGSIv2) deployment, as Orion's published database model describes its MongoDB:
// 'migtestv2' (the default service), 'migtestv2-t1' (service t1) and 'migtestv2-t2' (service t2: names that are
// no NGSI-LD names, renamed by orionE2E.sh). Run by orionE2E.sh:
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
    comment:     attr('Text', null),
    location:    attr('geo:point', '40.418889, -3.691944'),
    area:        attr('geo:box', [ '40.0, -4.0', '41.0, -3.0' ]),
    refBuilding: attr('Relationship', 'B1')
  }),
  entity('urn:ngsi-ld:Building:HQ', 'Building', '/', {
    footprint:   attr('geo:json', { type: 'Polygon', coordinates: [ [ [ 0, 0 ], [ 1, 0 ], [ 1, 1 ], [ 0, 0 ] ] ] })
  }),
  entity('B1', 'Building', '/', {
    floors:      attr('Number', 3)
  }, { expDate: new Date('2030-01-01T00:00:00Z') }),
  entity('Room1', 'Room', '/north/floor2', {
    temperature: attr('Number', 19),
    refBuilding: attr('Text', 'urn:ngsi-ld:Building:HQ')
  })
]);

d.csubs.insertMany([
  { _id: '65a1b2c3d4e5f6a7b8c9d0e1', servicePath: '/#', expiration: 9223372036854, reference: 'http://cygnus:5050/notify',
    entities: [ { id: '.*', type: 'Room', isPattern: true, isTypePattern: false } ], attrs: [], conditions: [ 'temperature' ],
    expression: { q: 'temperature>40', mq: '', georel: '', geometry: '', coords: '' }, format: 'normalized', status: 'active',
    count: 12, custom: false },
  { _id: '65a1b2c3d4e5f6a7b8c9d0e2', servicePath: '/', expiration: 9223372036854, reference: 'http://hook:8080/x',
    entities: [ { id: 'Room1', type: 'Room', isPattern: false, isTypePattern: false } ], attrs: [ 'temperature' ], conditions: [],
    format: 'normalized', status: 'active', custom: true, method: 'PUT', headers: { 'X-Auth': 'k' }, qs: { a: '${id}' },
    payload: 'T=${temperature}' }
]);

d.registrations.insertOne(
  { _id: '65a1b2c3d4e5f6a7b8c9d0f1', format: 'normalized', fwdMode: 'all', servicePath: '/', status: 'active', expiration: 9223372036854,
    contextRegistration: [ { entities: [ { id: 'Room2', type: 'Room', isPattern: false, isTypePattern: false } ],
                             attrs: [ { name: 'humidity', type: 'Number' } ], providingApplication: 'http://cp:1234/v2' } ] });

d = db.getSiblingDB('migtestv2-t1');
d.dropDatabase();
d.entities.insertOne(entity('urn:ngsi-ld:Room:R9', 'Room', '/', { temperature: attr('Number', 7) }));

d = db.getSiblingDB('migtestv2-t2');
d.dropDatabase();
d.entities.insertOne(entity('urn:ngsi-ld:AirSensor:A1', 'Air-Sensor', '/', {
  'temp=in':   attr('Number', 21, { 'cal-date': { type: 'Text', value: '2024-01-01' } }),
  'co2-level': attr('Number', 410),
  humidity:    attr('Number', 40)
}));
