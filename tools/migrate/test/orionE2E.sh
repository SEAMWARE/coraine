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
#   1. fabricate an Orion MongoDB: 'migtestv2' (default service) + 'migtestv2-t1' + 'migtestv2-t2' - orionFabricate.js
#   2. scan it with orionExport.py --scan, and check what the scan says the export would need: a long
#      name for the NGSIv2 type Text (a Text whose value is null becomes a JsonProperty with valueType Text)
#   3. what the export refuses: an id rule that gives two entities one id, a @context without Text, names that
#      are no NGSI-LD names (service t2) - and the same names renamed (--rename), and a rename to no NGSI-LD name
#   4. export it (the default service and t1), and compare the stream with the one the broker's functest imports
#      (test/funcTests/fixtures/migrate/orion-stream.ndjson) - the reader's test
#   5. import the stream with coraine-import into corDB and into mongoc
#   6. start coraine on each migrated store - with the NGSIv2 API plugin, when there is one - and GET
#      everything back through NGSI-LD and NGSIv2; the two stores must answer the same, and as
#      orionE2E.expected says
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
  [ $KEEP == 1 ] && { echo "kept: the migtest* databases and $W"; return; }
  dropAll
  rm -rf "$W"
}
trap cleanup EXIT

dropAll

fail() { echo "FAIL: $*"; exit 1; }

EXPORT=("$PYTHON" "$ROOT/tools/migrate/orionExport.py" --mongo "mongodb://$MONGO:$MONGO_PORT" --db migtestv2)
RULE='urn:ngsi-ld:{type}:{scope}:{id}'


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
assert r['jsonPropertyValues'] == {'null': 1, 'emptyArray': 1}, r['jsonPropertyValues']
s = r['subscriptions']
assert s['count'] == 2 and s['custom'] == 1 and s['customParts'] == {'headers': 1, 'qs': 1, 'method': 1, 'payload': 1}, s
assert r['registrations']['count'] == 1
print('   lacking a long name: Text; 3 ids are no URIs; refBuilding names an entity 2 of 2; 1 custom subscription (headers, qs, method, payload)')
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
grep -q 'urn:ngsi-ld:Room:Room1"' "$W/noText.ndjson" && fail "the entity with the undefined name was exported"
echo "   an id rule that is not injective: the tenant refused; a name without a long one: its entity left out"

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
assert sorted(k for k in e[0] if k.startswith('http')) == [V + 'co2Level', V + 'humidity', V + 'tempIn'], e[0]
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

  $IMPORTER $DBARGS --file "$W/stream.ndjson" 2> "$W/import-$store.out" > "$W/import-$store.log" || { cat "$W/import-$store.out"; fail "import into $store"; }
  sed 's/^/   /' "$W/import-$store.out"

  $CORAINE -p $PORT -pp 2 $DBARGS --apiPlugins "$V2_PLUGIN" --defaultUserContext "$CONTEXT" > "$W/broker-$store.log" 2>&1 &
  echo $! > "$W/broker.pid"
  for i in $(seq 1 50); do curl -s -o /dev/null "http://localhost:$PORT/ngsi-ld/v1/types" && break; sleep 0.1; done

  get() { echo "== GET $1 ${2:+($2)}"; curl -s ${2:+-H "$2"} "http://localhost:$PORT$1"; echo; }
  {
    get '/ngsi-ld/v1/entities?type=Room,Building&options=sysAttrs&orderBy=id&local=true'
    get '/ngsi-ld/v1/entities?type=Room' 'NGSILD-Tenant: t1'
    get '/v2/entities?type=Room,Building&orderBy=id'
    get '/v2/entities?options=keyValues' 'Fiware-ServicePath: /north/floor2'
    get '/v2/entities?type=Room&options=keyValues' 'Fiware-Service: t1'
  } > "$W/get-$store.out"

  kill "$(cat "$W/broker.pid")"; wait "$(cat "$W/broker.pid")" 2>/dev/null; rm -f "$W/broker.pid"
done

diff "$W/get-corDB.out" "$W/get-mongoc.out" > "$W/stores.diff" || { cat "$W/stores.diff"; fail "corDB and mongoc answer differently"; }
echo "   corDB and mongoc answer the same"

[ $UPDATE == 1 ] && cp "$W/get-corDB.out" "$EXPECTED" && echo "   expected output rewritten: $EXPECTED"
diff "$W/get-corDB.out" "$EXPECTED" > "$W/expected.diff" || { cat "$W/expected.diff"; fail "the migrated data differs from $EXPECTED"; }
echo "   and as $(basename "$EXPECTED") says"

echo "PASS"
