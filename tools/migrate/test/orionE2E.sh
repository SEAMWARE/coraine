#!/bin/bash
#
# FILE            orionE2E.sh
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# The NGSIv2 migration, end to end, on a made-up Orion deployment:
#
#   1. fabricate an Orion MongoDB: 'migtestv2' (default service) + 'migtestv2-t1' ... 'migtestv2-t5'
#      - orionFabricate.js
#   2. scan it with orionExport.py --scan, and check what the scan says the export would need: a long
#      name for the NGSIv2 type Text (a Text whose value is null becomes a JsonProperty with valueType Text), and
#      which subscriptions it would migrate, which not and why
#   3. what the export refuses: an id rule that gives two entities one id, a @context without Text, names that
#      are no NGSI-LD names (service t2) - and the same names renamed (--rename), and a rename to no NGSI-LD name;
#      the subscriptions that cannot notify as they did (service t3), each with its reason; JEXL naming renamed
#      attributes (service t4); and Kafka subscriptions, exported (service t5)
#   4. export it (the default service and t1), and compare the stream with the one the broker's functest imports
#      (test/funcTests/fixtures/migrate/orion-stream.ndjson) - the reader's test
#   5. import the stream with coraine-import into corDB and into mongoc
#   6. start coraine on each migrated store, with the NGSIv2 API plugin, and GET everything back through NGSI-LD and
#      NGSIv2, the subscriptions too; then update an entity: the migrated subscriptions notify the receiver as NGSIv2
#      did (normalized, a custom PUT, simplifiedKeyValues with covered), the oneshot one once - then paused. The two
#      stores must answer the same, and as orionE2E.expected says
#
# The receiver (localhost:$RECEIVER_PORT, a python http.server) also serves the @context, for --contextUrl: a
# subscription with a typePattern names it (jsonldContext).
#
# Needs: a MongoDB, mongosh, a python with pymongo (PYTHON=/path/to/python if it is not python3), and
# for the NGSIv2 half the plugin (V2_PLUGIN=<ngsiv2.so>, default /opt/seamware/plugins/api/ngsiv2.so).
#
# Every database it creates is named migtest*, and only those are dropped. --keep leaves them.
#
# Usage: orionE2E.sh [--keep] [--update]   (--update rewrites the fixture and the expected output)
#
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
PYTHON=${PYTHON:-python3}
CORAINE=${BROKER_BIN:-coraine}
IMPORTER=${IMPORT_BIN:-coraine-import}
V2_PLUGIN=${V2_PLUGIN:-/opt/seamware/plugins/api/ngsiv2.so}
PORT=${MIGTEST_PORT:-19832}
RECEIVER_PORT=19833                     # orionFabricate.js's subscriptions notify it
MQTT_PORT=11892                         # and its MQTT subscription publishes to it
MONGO=${COR_MONGO_HOST:-localhost}
MONGO_PORT=${COR_MONGO_PORT:-27017}
FIXTURE=$ROOT/test/funcTests/fixtures/migrate/orion-stream.ndjson
EXPECTED=$HERE/orionE2E.expected
CONTEXT=$HERE/orionContext.jsonld
W=$(mktemp -d /tmp/migtest-v2e2e.XXXXXX)
KEEP=0
UPDATE=0

for a in "$@"; do
  case "$a" in
    --keep)   KEEP=1 ;;
    --update) UPDATE=1 ;;
    *)        echo "usage: $0 [--keep] [--update]"; exit 1 ;;
  esac
done

[ -f "$V2_PLUGIN" ] || { echo "no NGSIv2 plugin at $V2_PLUGIN (V2_PLUGIN=): the NGSIv2 half needs it"; exit 1; }

dropAll() {
  mongosh --quiet --host "$MONGO" --port "$MONGO_PORT" --eval '
    for (const d of db.adminCommand({ listDatabases: 1 }).databases)
      if (d.name.startsWith("migtest")) db.getSiblingDB(d.name).dropDatabase();' > /dev/null
}

cleanup() {
  [ -f "$W/broker.pid" ] && kill "$(cat "$W/broker.pid")" 2>/dev/null
  [ -f "$W/receiver.pid" ] && kill "$(cat "$W/receiver.pid")" 2>/dev/null
  [ -f "$W/mqttSub.pid" ] && kill "$(cat "$W/mqttSub.pid")" 2>/dev/null
  [ -f "$W/mosquitto.pid" ] && kill "$(cat "$W/mosquitto.pid")" 2>/dev/null
  [ $KEEP == 1 ] && { echo "kept: the migtest* databases and $W"; return; }
  dropAll
  rm -rf "$W"
}
trap cleanup EXIT

dropAll

fail() { echo "FAIL: $*"; exit 1; }

CTXURL=http://localhost:$RECEIVER_PORT/orionContext.jsonld
EXPORT=("$PYTHON" "$ROOT/tools/migrate/orionExport.py" --mongo "mongodb://$MONGO:$MONGO_PORT" --db migtestv2 --contextUrl "$CTXURL")
RULE='urn:ngsi-ld:{type}:{scope}:{id}'

#
# The receiver: GET serves this directory (the @context); any other request is a notification, one JSON line in
# $W/notified.log - method, path and query, the headers NGSIv2 notifications carry, the body
#
"$PYTHON" - "$HERE" "$W/notified.log" "$RECEIVER_PORT" > "$W/receiver.log" 2>&1 <<'EOF' &
import http.server, json, os, sys
root, log, port = sys.argv[1], sys.argv[2], int(sys.argv[3])
class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=root, **k)
    def note(self):
        body = self.rfile.read(int(self.headers.get('Content-Length') or 0)).decode('utf-8')
        try:
            body = json.loads(body)
        except ValueError:
            pass
        rec = {'method': self.command, 'path': self.path, 'body': body,
               'headers': {k: self.headers[k] for k in ('Content-Type', 'Ngsiv2-AttrsFormat', 'Fiware-Service', 'Fiware-ServicePath', 'X-Auth') if k in self.headers}}
        with open(log, 'a') as f:
            f.write(json.dumps(rec, sort_keys=True) + '\n')
        self.send_response(200); self.send_header('Content-Length', '0'); self.end_headers()
    do_POST = do_PUT = do_PATCH = do_DELETE = note
http.server.ThreadingHTTPServer(('localhost', port), H).serve_forever()
EOF
echo $! > "$W/receiver.pid"
for i in $(seq 1 50); do curl -s -o /dev/null "$CTXURL" && break; sleep 0.1; done

#
# The MQTT receiver: a private mosquitto on $MQTT_PORT (anonymous - any user and password are taken) and a paho
# subscriber to every topic, each message one JSON line in $W/notified.log as the HTTP receiver writes them:
# method MQTT, path the topic, the body
#
printf 'listener %s\nallow_anonymous true\n' "$MQTT_PORT" > "$W/mosquitto.conf"
mosquitto -c "$W/mosquitto.conf" > "$W/mosquitto.log" 2>&1 &
echo $! > "$W/mosquitto.pid"
for i in $(seq 1 50); do (echo > /dev/tcp/127.0.0.1/$MQTT_PORT) 2>/dev/null && break; sleep 0.1; done
"$PYTHON" - "$W/notified.log" "$MQTT_PORT" > "$W/mqttSub.log" 2>&1 <<'EOF' &
import json, sys, paho.mqtt.client as mqtt
log, port = sys.argv[1], int(sys.argv[2])
def onConnect(c, u, f, rc, p=None):
    c.subscribe('#', qos=1)
    print('ready', flush=True)
def onMessage(c, u, m):
    try:
        body = json.loads(m.payload.decode('utf-8'))
    except ValueError:
        body = m.payload.decode('utf-8')
    with open(log, 'a') as f:
        f.write(json.dumps({'method': 'MQTT', 'path': m.topic, 'body': body, 'headers': {}}, sort_keys=True) + '\n')
try:
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
except AttributeError:
    c = mqtt.Client()
c.on_connect = onConnect
c.on_message = onMessage
c.connect('localhost', port)
c.loop_forever()
EOF
echo $! > "$W/mqttSub.pid"
for i in $(seq 1 50); do grep -q ready "$W/mqttSub.log" && break; sleep 0.1; done
grep -q ready "$W/mqttSub.log" || { cat "$W/mqttSub.log"; fail "the MQTT receiver did not start (paho-mqtt for $PYTHON?)"; }


echo "1. fabricate the Orion database"
mongosh --quiet --host "$MONGO" --port "$MONGO_PORT" "$HERE/orionFabricate.js" || fail "mongosh"


echo "2. scan it"
grep -v '"Text"' "$CONTEXT" > "$W/noText.jsonld"
"${EXPORT[@]}" --scan --context "$W/noText.jsonld" --relationships refBuilding --idRule "$RULE" > "$W/scan.json" || fail "scan"
$PYTHON - "$W/scan.json" <<'EOF' || fail "the scan"
import json, sys
r   = json.load(open(sys.argv[1]))['tenants']['']
lacking = sorted(k for part in ('entityTypes', 'attributeNames', 'metadataNames', 'attributeTypes', 'metadataTypes')
                 for k, v in r[part].items() if v['needsOne'])
assert lacking == ['Text'], lacking
assert r['idRule']['collisionsCount'] == 0 and r['idsNotUris'] == 3, r['idRule']
assert r['referenceAttributes']['refBuilding'] == {'count': 2, 'namesAnEntity': 2, 'uri': 1}, r['referenceAttributes']
assert r['referenceAttributes']['nextTo'] == {'count': 1, 'namesAnEntity': 1, 'uri': 0}, r['referenceAttributes']
assert r['referenceAttributes']['owner'] == {'count': 1, 'namesAnEntity': 0, 'uri': 0}, r['referenceAttributes']
assert r['jsonPropertyValues'] == {'null': 1, 'emptyArray': 1, 'arrayOfOne': 1}, r['jsonPropertyValues']
s = r['subscriptions']
assert s['count'] == 9 and s['custom'] == 3 and s['customParts'] == {'headers': 1, 'qs': 1, 'method': 1, 'payload': 3}, s
assert s['protocols'] == {'http': 7, 'mqtt': 2} and s['withExpression'] == 3 and s['withMq'] == 1 and s['withAltTypes'] == 2, s
assert s['withJexlExpression'] == 1, s
assert s['migrated'] == 9 and s['notMigrated'] == {}, s
assert r['registrations']['count'] == 1
print('   lacking a long name: Text; 3 ids are no URIs; refBuilding names an entity 2 of 2, nextTo 1 of 1, owner none; 9 subscriptions, all migrated')
t3 = json.load(open(sys.argv[1]))['tenants']['t3']['subscriptions']
why = {k[-2:]: ' '.join(v) for k, v in t3['notMigrated'].items()}
for oid, reason in (('f4', 'format JSON - NGSIv1'), ('f5', 'Kafka'),
                    ('f8', "attribute name 'temp-in' is no NGSI-LD name"), ('f9', 'double quote'),
                    ('fa', "idPattern '^Room' is anchored and the id rule needs the service path")):
    assert reason in why.pop(oid, ''), (oid, reason, t3['notMigrated'])
assert why == {} and t3['migrated'] == 0, why
print('   service t3: 5 subscriptions not migrated, each with its reason')
t2  = json.load(open(sys.argv[1]))['tenants']['t2']
bad = sorted(k for part in ('entityTypes', 'attributeNames', 'metadataNames') for k, v in t2[part].items() if not v['validName'])
assert bad == ['Air-Sensor', 'cal-date', 'co2-level', 'temp.in'], bad
assert t2['attributeNames']['humidity']['validName'] is True and t2['attributeNames']['temp.in']['renamedTo'] is None
print('   service t2: no NGSI-LD names: Air-Sensor, cal-date, co2-level, temp.in')
EOF


echo "3. what the export refuses"
"${EXPORT[@]}" --context "$CONTEXT" --relationships refBuilding --idRule 'urn:ngsi-ld:{type}:{id}' > /dev/null 2> "$W/refuse1.err" && fail "a rule that is not injective was taken"
grep -q "the id rule gives 2 entities the id 'urn:ngsi-ld:Room:Room1'" "$W/refuse1.err" || { cat "$W/refuse1.err"; fail "no collision said"; }
"${EXPORT[@]}" --context "$W/noText.jsonld" --relationships refBuilding --idRule "$RULE" > "$W/noText.ndjson" 2> "$W/refuse2.err" && fail "a name without a long one was taken"
grep -q "attribute type 'Text' (1 times): the @context gives it no long name" "$W/refuse2.err" || { cat "$W/refuse2.err"; fail "no undefined name said"; }
grep '"kind":"entity"' "$W/noText.ndjson" | grep -q '"id":"urn:ngsi-ld:Room:Room1"' && fail "the entity with the undefined name was exported"
echo "   an id rule that is not injective: the tenant refused; a name without a long one: its entity left out"

"${EXPORT[@]}" --tenants t3 --context "$CONTEXT" --idRule "$RULE" > "$W/t3.ndjson" 2> "$W/refuse7.err" && fail "subscriptions that cannot be migrated were taken"
[ "$(grep -c 'not migrated - ' "$W/refuse7.err")" == 5 ] || { cat "$W/refuse7.err"; fail "not every subscription left out was said"; }
grep -q '"kind":"subscription"' "$W/t3.ndjson" && fail "a subscription that cannot be migrated was exported"
echo "   service t3: 5 subscriptions that cannot notify as they did - each said, none exported"

echo '{ "attributeNames": { "co2-level": "co2Level", "hum": "humidity2" } }' > "$W/renameT4.json"
"${EXPORT[@]}" --tenants t4 --context "$CONTEXT" --idRule "$RULE" --rename "$W/renameT4.json" > "$W/t4.ndjson" 2> "$W/refuse8.err" && fail "JEXL naming renamed attributes was taken"
grep -q 'httpCustom names co2-level, renamed (--rename)' "$W/refuse8.err" || { cat "$W/refuse8.err"; fail "the renamed macro not said"; }
grep -q 'jexlExpression names hum, renamed (--rename)' "$W/refuse8.err" || { cat "$W/refuse8.err"; fail "the renamed jexlExpression name not said"; }
grep -q '"kind":"subscription"' "$W/t4.ndjson" && fail "a subscription whose JEXL names a renamed attribute was exported"
echo "   service t4: JEXL naming renamed attributes (\${co2-level}, hum in a jexlExpression) - said, not exported"

"${EXPORT[@]}" --tenants t5 --context "$CONTEXT" --idRule "$RULE" --out "$W/t5.ndjson" 2> "$W/t5.err" || { cat "$W/t5.err"; fail "the Kafka subscriptions"; }
$PYTHON - "$W/t5.ndjson" <<'EOF5' || fail "the Kafka endpoints"
import json, sys
e = [r['data']['notification']['endpoint'] for r in map(json.loads, open(sys.argv[1])) if r['kind'] == 'subscription']
assert e == [
  {'uri': 'kafka://k1:9092,k2:9092/rooms',
   'notifierInfo': [{'key': 'Kafka-Key', 'value': 'line-7'}, {'key': 'Kafka-User', 'value': 'orion'}, {'key': 'Kafka-Password', 'value': 'p@ss:/w'},
                    {'key': 'Kafka-SASL-Mechanism', 'value': 'SCRAM-SHA-256'}, {'key': 'Kafka-Security-Protocol', 'value': 'SASL_SSL'}]},
  {'uri': 'kafka://k1:9092/_',
   'x-ngsiv2-kafkaCustom': {'headers': {'X-T': '${temperature}'}, 'payload': 'T=${temperature}', 'topic': '${id}-t', 'key': '${id}'}},
  {'uri': 'kafka://k1:9092/ngsi',
   'x-ngsiv2-kafkaCustom': {'ngsi': {'id': 'x-${id}', 'temperature': {'type': 'Number', 'value': '${temperature+1}', 'metadata': {'evalPriority': {'type': 'Number', 'value': 1}}},
                                     'name': {'type': 'Text', 'value': '${name}'}}, 'topic': 'ngsi'}}], e
print('   service t5: three Kafka subscriptions, their credentials in notifierInfo, the custom ones their templates - exported')
EOF5

T2=("${EXPORT[@]}" --tenants t2 --context "$CONTEXT" --vocab)
"${T2[@]}" > "$W/t2.ndjson" 2> "$W/refuse3.err" && fail "names that are no NGSI-LD names were taken"
for n in "entity type 'Air-Sensor'" "attribute name 'temp.in'" "attribute name 'co2-level'" "metadata name 'cal-date'"; do
  grep -q "$n (1 times): no NGSI-LD name" "$W/refuse3.err" || { cat "$W/refuse3.err"; fail "not said: $n"; }
done
grep -q '"kind":"entity"' "$W/t2.ndjson" && fail "the entity with names that are no NGSI-LD names was exported"
echo "   names that are no NGSI-LD names, not renamed: said, the entity left out"

echo '{ "entityTypes": { "Air-Sensor": "AirSensor" }, "attributeNames": { "temp.in": "tempIn", "co2-level": "co2Level" },
        "metadataNames": { "cal-date": "calDate" } }' > "$W/rename.json"
"${T2[@]}" --rename "$W/rename.json" --out "$W/t2.ndjson" 2> "$W/t2.err" || { cat "$W/t2.err"; fail "the renamed export"; }
"${T2[@]}" --rename "$W/rename.json" --scan > "$W/t2scan.json" || fail "the renamed scan"
$PYTHON - "$W/t2.ndjson" "$W/t2scan.json" <<'EOF' || fail "the renamed names"
import json, sys
V = 'https://uri.etsi.org/ngsi-ld/default-context/'
e = [json.loads(l)['data'] for l in open(sys.argv[1]) if '"kind":"entity"' in l]
assert len(e) == 1 and e[0]['type'] == V + 'AirSensor', e
assert sorted(k for k in e[0] if k.startswith('http')) == ['https://example.org/humidity', V + 'co2Level', V + 'tempIn'], e[0]
assert V + 'calDate' in e[0][V + 'tempIn'], e[0][V + 'tempIn']
r = json.load(open(sys.argv[2]))['tenants']['t2']
a = r['attributeNames']['temp.in']
assert a == {'count': 1, 'longName': V + 'tempIn', 'needsOne': False, 'validName': False, 'renamedTo': 'tempIn'}, a
print('   renamed (--rename): AirSensor, tempIn, co2Level, tempIn.calDate - the scan says what each becomes')
EOF

echo '{ "attributeNames": { "temp.in": "temp-in" } }' > "$W/badRename.json"
"${T2[@]}" --rename "$W/badRename.json" > /dev/null 2> "$W/refuse4.err" && fail "a rename to no NGSI-LD name was taken"
grep -q "attributeNames 'temp.in' -> 'temp-in' (no NGSI-LD name)" "$W/refuse4.err" || { cat "$W/refuse4.err"; fail "the bad rename not said"; }
echo "   a rename to no NGSI-LD name: refused"

echo '{ "entityTypes": { "Air-Sensor": "AirSensor" }, "attributeNames": { "temp.in": "tempIn", "co2-level": "co2Level" },
        "metadataNames": { "cal-date": "calDate" }, "tenants": { "t2": "site_two" } }' > "$W/renameTenant.json"
"${T2[@]}" --rename "$W/renameTenant.json" --out "$W/t2tenant.ndjson" 2> "$W/t2tenant.err" || { cat "$W/t2tenant.err"; fail "the tenant rename"; }
"${T2[@]}" --rename "$W/renameTenant.json" --scan > "$W/t2tenantScan.json" || fail "the tenant-renamed scan"
$PYTHON - "$W/t2tenant.ndjson" "$W/t2tenantScan.json" <<'EOF2' || fail "the renamed tenant"
import json, sys
t = sorted({r['tenant'] for r in map(json.loads, open(sys.argv[1])) if r['kind'] != 'header'})
assert t == ['site_two'], t
n = json.load(open(sys.argv[2]))['tenants']['t2']['tenantName']
assert n == {'valid': True, 'renamedTo': 'site_two'}, n
print('   a tenant renamed (--rename "tenants"): t2 -> site_two, the scan says so')
EOF2

echo '{ "tenants": { "t2": "site-two" } }' > "$W/badTenant.json"
"${T2[@]}" --rename "$W/badTenant.json" > /dev/null 2> "$W/refuse5.err" && fail "a rename to no coraine tenant name was taken"
grep -q "tenants 't2' -> 'site-two' (no coraine tenant name" "$W/refuse5.err" || { cat "$W/refuse5.err"; fail "the bad tenant rename not said"; }
echo "   a tenant rename to no coraine tenant name (site-two): refused"
"${T2[@]}" --rename "$W/renameTenant.json" --tenantMax 7 > /dev/null 2> "$W/refuse6.err" && fail "a rename longer than --tenantMax was taken"
grep -q "tenants 't2' -> 'site_two' (no coraine tenant name: letters, digits, '_', at most 7)" "$W/refuse6.err" || { cat "$W/refuse6.err"; fail "--tenantMax not said"; }
echo "   --tenantMax 7 (the target's --dbName is long): a rename to site_two (8) refused"


echo "4. export it"
"${EXPORT[@]}" --tenants default,t1 --context "$CONTEXT" --relationships refBuilding --idRule "$RULE" --out "$W/stream.ndjson" 2> "$W/export.err" || { cat "$W/export.err"; fail "orionExport.py"; }
sed 's/^/   /' "$W/export.err"
if [ $UPDATE == 1 ]; then
  tail -n +2 "$W/stream.ndjson" > "$FIXTURE"
  echo "   fixture rewritten: $FIXTURE"
fi
diff <(tail -n +2 "$W/stream.ndjson") "$FIXTURE" > "$W/stream.diff" || { cat "$W/stream.diff"; fail "the stream differs from $FIXTURE"; }
echo "   the stream is the fixture the functest imports ($(wc -l < "$FIXTURE") records)"


echo "5/6. import it - corDB and mongoc - and read it back, NGSI-LD and NGSIv2"
for store in corDB mongoc; do
  case $store in
    corDB)  DBARGS="-db corDB --dbDir $W/cordb" ;;
    mongoc) DBARGS="-db mongoc --dbHost $MONGO --dbPort $MONGO_PORT --dbName migtestv2-cor --globalDb migtestv2-coraine" ;;
  esac

  $IMPORTER $DBARGS --apiPlugins "$V2_PLUGIN" --bridges mqtt --file "$W/stream.ndjson" 2> "$W/import-$store.out" > "$W/import-$store.log" || { cat "$W/import-$store.out"; fail "import into $store"; }
  sed 's/^/   /' "$W/import-$store.out"

  $CORAINE -p $PORT -pp 2 $DBARGS --apiPlugins "$V2_PLUGIN" --bridges mqtt --defaultUserContext "$CONTEXT" > "$W/broker-$store.log" 2>&1 &
  echo $! > "$W/broker.pid"
  for i in $(seq 1 50); do curl -s -o /dev/null "http://localhost:$PORT/ngsi-ld/v1/types" && break; sleep 0.1; done

  get() { echo "== GET $1 ${2:+($2)}"; curl -s ${2:+-H "$2"} "http://localhost:$PORT$1"; echo; }
  byId() { "$PYTHON" -c 'import json, sys; print(json.dumps(sorted(json.load(sys.stdin), key=lambda s: s["id"]), indent=2, sort_keys=True))'; }
  : > "$W/notified.log"
  {
    get '/ngsi-ld/v1/entities?type=Room,Building&options=sysAttrs&orderBy=id&local=true'
    get '/ngsi-ld/v1/entities?type=Room' 'NGSILD-Tenant: t1'
    get '/v2/entities?type=Room,Building&orderBy=id'
    get '/v2/entities?options=keyValues' 'Fiware-ServicePath: /north/floor2'
    get '/v2/entities?type=Room&options=keyValues' 'Fiware-Service: t1'
    echo "== GET /ngsi-ld/v1/subscriptions (by id)"
    curl -s -H "Link: <$CTXURL>; rel=\"http://www.w3.org/ns/json-ld#context\"; type=\"application/ld+json\"" \
         "http://localhost:$PORT/ngsi-ld/v1/subscriptions" | byId

    # Room1 (service path /) to 45: the Cygnus-like subscription (q temperature>40), the custom PUT (Room1 of /),
    # the geo-query (Room1 is in the box), the exceptAttrs one (all but five attributes), the MQTT one (published to
    # /rooms/temp, the body alone), the JEXL macro (T=90) and the mqttCustom one (its topic and payload rendered, B1
    # read through contextReferences) notify; the inactive one and the jexlExpression one (above 45 only) do not
    echo "== PATCH Room1's temperature to 45 - the notifications, sorted"
    curl -s -X PATCH "http://localhost:$PORT/ngsi-ld/v1/entities/urn:ngsi-ld:Room:Room1/attrs" -H 'Content-Type: application/json' \
         -d '{ "https://example.org/temperature": { "type": "Property", "value": 45 } }'
    for i in $(seq 1 50); do [ "$(wc -l < "$W/notified.log")" -ge 7 ] && break; sleep 0.1; done
    sleep 0.5    # nothing more is to come
    sort "$W/notified.log"

    # The exceptAttrs one is Orion's status "oneshot": notified once, it is paused - Room1 to 46 notifies the other six,
    # and the jexlExpression one (46 > 45)
    echo "== GET the oneshot subscription - paused (isActive, status, oneshot)"
    curl -s "http://localhost:$PORT/ngsi-ld/v1/subscriptions/urn:ngsi-ld:Subscription:65a1b2c3d4e5f6a7b8c9d0e5" |
      "$PYTHON" -c 'import json, sys; s = json.load(sys.stdin); print(json.dumps({k: s.get(k) for k in ("isActive", "status", "oneshot")}, sort_keys=True))'
    echo "== PATCH Room1's temperature to 46 - the notifications, sorted: not the oneshot one"
    : > "$W/notified.log"
    curl -s -X PATCH "http://localhost:$PORT/ngsi-ld/v1/entities/urn:ngsi-ld:Room:Room1/attrs" -H 'Content-Type: application/json' \
         -d '{ "https://example.org/temperature": { "type": "Property", "value": 46 } }'
    for i in $(seq 1 50); do [ "$(wc -l < "$W/notified.log")" -ge 7 ] && break; sleep 0.1; done
    sleep 0.5    # nothing more is to come
    sort "$W/notified.log"
  } > "$W/get-$store.out"

  kill "$(cat "$W/broker.pid")"; wait "$(cat "$W/broker.pid")" 2>/dev/null; rm -f "$W/broker.pid"
done

diff "$W/get-corDB.out" "$W/get-mongoc.out" > "$W/stores.diff" || { cat "$W/stores.diff"; fail "corDB and mongoc answer differently"; }
echo "   corDB and mongoc answer the same"

[ $UPDATE == 1 ] && cp "$W/get-corDB.out" "$EXPECTED" && echo "   expected output rewritten: $EXPECTED"
diff "$W/get-corDB.out" "$EXPECTED" > "$W/expected.diff" || { cat "$W/expected.diff"; fail "the migrated data differs from $EXPECTED"; }
echo "   and as $(basename "$EXPECTED") says"

echo "PASS"
