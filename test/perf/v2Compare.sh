#!/usr/bin/env bash
#
# v2Compare.sh - NGSIv2 reads: coraine (NGSIv2 API plugin) on MongoDB and on corDB, against Orion (doc/performance.md)
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
#   test/perf/v2Compare.sh
#
# Every broker in a container of its own - the release images, on the host's network. Each stack - a broker and its
# database - has the same PERF_BROKER_CORES cores (default 5) to share: the brokers and the MongoDB server, a container
# of its own (MONGO_IMAGE, on MONGO_PORT), are pinned to them; corDB is in its broker. The clients on the other cores.
#
#   orion          Orion (ORION_IMAGE), MongoDB - its defaults: -reqMutexPolicy all (one request at a time)
#   orion-nomutex  the same, -reqMutexPolicy none
#   coraine-mongo  coraine (CORAINE_IMAGE, v2Compare.Dockerfile), MongoDB
#   coraine-corDB  coraine, corDB (in the container)
#
# Fair by construction: every store empty at the start (checked), and the Orions given the counterparts of the
# indexes coraine-mongo creates, before the data; every index and each request's MongoDB plan are printed.
#
# The Orions and coraine-mongo on that one MongoDB server, each in a database of its own; the server is started for
# the run and removed after it. The same entities in all three: PERF_ENTITIES Rooms (urn:ngsi-ld:Room:R<n>), each with temperature
# (n % 100, a Number), humidity (a Number), name (a Text) and location (a GeoJSON Point) - created through NGSIv2 in
# Orion and through NGSI-LD in coraine (the plugin has no writes yet).
#
# The requests, all GET /v2:
#
#   byId     entities/urn:ngsi-ld:Room:R500
#   byIdKv   entities/urn:ngsi-ld:Room:R500?options=keyValues
#   attr     entities/urn:ngsi-ld:Room:R500/attrs/temperature
#   type     entities?type=Room                      (20 entities, the default limit)
#   q        entities?type=Room&q=temperature>98     (1 % of the entities, up to 20)
#
# Over HTTP the client is wrk; then the same requests to the two coraine brokers over cor:// (corRequest's load mode).
# coraine with --httpLoops PERF_BROKER_CORES: the cor:// listener runs that many loops (by default one a CPU, at most 4),
# as many threads as libmicrohttpd's workers on the same cores - HTTP and cor:// with the same threads.
# Each request is checked once on every broker first - status and body size - and the bodies are kept in the work
# directory. The brokers run all the time, idle but for the one measured; the targets are interleaved per repeat.
#
# Env: PERF_DURATION (10s) PERF_REPEATS (3) PERF_CONCURRENCY ("1 16") PERF_ENTITIES (1000) PERF_BROKER_CORES (5)
#      PERF_PORT (4060: Orion; coraine-mongo +1, coraine-corDB +2, orion-nomutex +3; cor:// ports +11, +12)
#      MONGO_PORT (27031) MONGO_IMAGE (quay.io/seamware/mongo-rs:2026-12-04-393fb58, MongoDB 9.0 as a one-member
#      replica set) ORION_IMAGE (telefonicaiot/fiware-orion:4.3.0)
#      CORAINE_IMAGE (coraine:perf-v2) CORREQUEST (corTools/obj/release/corRequest)
#      PERF_CASES ("byId byIdKv attr type q") PERF_PROTOCOLS ("http cor")
#
set -u
PORT=${PERF_PORT:-4060}
DURATION=${PERF_DURATION:-10s}
REPEATS=${PERF_REPEATS:-3}
CONCURRENCY=${PERF_CONCURRENCY:-1 16}
ENTITIES=${PERF_ENTITIES:-1000}
CORES=${PERF_BROKER_CORES:-5}
CASES=${PERF_CASES:-byId byIdKv attr type q}
PROTOCOLS=${PERF_PROTOCOLS:-http cor}
MONGO_HOST=localhost
MONGO_PORT=${MONGO_PORT:-27031}
MONGO_IMAGE=${MONGO_IMAGE:-quay.io/seamware/mongo-rs:2026-12-04-393fb58}
ORION_IMAGE=${ORION_IMAGE:-telefonicaiot/fiware-orion:4.3.0}
CORAINE_IMAGE=${CORAINE_IMAGE:-coraine:perf-v2}
SCRIPTDIR=$(cd "$(dirname "$0")" && pwd)
CORREQUEST=${CORREQUEST:-$SCRIPTDIR/../../../corTools/obj/release/corRequest}   # a release build: make -C corTools BUILD=release
WORK=${PERF_WORK:-/tmp/v2Compare.$$}

declare -A HTTP_PORT=([orion]=$PORT [coraine-mongo]=$((PORT + 1)) [coraine-corDB]=$((PORT + 2)) [orion-nomutex]=$((PORT + 3)))
declare -A COR_PORT=([coraine-mongo]=$((PORT + 11)) [coraine-corDB]=$((PORT + 12)))
TARGETS="orion orion-nomutex coraine-mongo coraine-corDB"

declare -A PATHS=(
  [byId]="/v2/entities/urn:ngsi-ld:Room:R500"
  [byIdKv]="/v2/entities/urn:ngsi-ld:Room:R500?options=keyValues"
  [attr]="/v2/entities/urn:ngsi-ld:Room:R500/attrs/temperature"
  [type]="/v2/entities?type=Room"
  [q]="/v2/entities?type=Room&q=temperature>98"
)

if pgrep -x chrome >/dev/null || pgrep -x chromium >/dev/null; then echo "Chrome is running - no perf"; exit 1; fi

# one logical CPU per physical core, from sysfs
mapfile -t phys < <(for d in /sys/devices/system/cpu/cpu[0-9]*; do id=${d##*/cpu}; sib=$(cut -d, -f1 < "$d/topology/thread_siblings_list"); [ "$sib" = "$id" ] && echo "$id"; done | sort -n)
brokerCpus=$(IFS=,; echo "${phys[*]:0:CORES}")
otherCpus=$(IFS=,; echo "${phys[*]:CORES}")

containers=()
stopAll() { for c in "${containers[@]}"; do docker rm -f "$c" > /dev/null 2>&1; done; containers=(); }
trap stopAll EXIT

mkdir -p "$WORK"
echo "== v2Compare - $("$SCRIPTDIR"/cpuIdle.sh show 2>/dev/null) - brokers and MongoDB on CPUs $brokerCpus, clients on $otherCpus"
echo "== $ORION_IMAGE | $CORAINE_IMAGE ($(docker image inspect -f '{{.Id}}' "$CORAINE_IMAGE" | cut -c8-19))"

docker rm -f v2cmp-mongo > /dev/null 2>&1
docker run -d --name v2cmp-mongo --network host --cpuset-cpus "$brokerCpus" "$MONGO_IMAGE" \
       --replSet rs0 --port "$MONGO_PORT" --bind_ip 127.0.0.1 > /dev/null || exit 1
containers+=(v2cmp-mongo)
for _ in $(seq 100); do mongosh --port "$MONGO_PORT" --quiet --eval 1 > /dev/null 2>&1 && break; sleep 0.2; done
mongosh --port "$MONGO_PORT" --quiet --eval 'try { rs.status() } catch (e) { rs.initiate({_id: "rs0", members: [{_id: 0, host: "127.0.0.1:'"$MONGO_PORT"'"}]}) }' > /dev/null
for _ in $(seq 100); do [ "$(mongosh --port "$MONGO_PORT" --quiet --eval 'db.hello().isWritablePrimary')" = true ] && break; sleep 0.2; done
echo "== MongoDB $(mongosh --port "$MONGO_PORT" --quiet --eval 'db.version()') on port $MONGO_PORT, CPUs $brokerCpus"

run() {   # run <name> <image> <docker args...> -- <broker args...>
  local name=$1 image=$2
  shift 2
  local -a dargs=()
  while [ "$1" != "--" ]; do dargs+=("$1"); shift; done
  shift
  docker rm -f "v2cmp-$name" > /dev/null 2>&1
  docker run -d --name "v2cmp-$name" --network host --cpuset-cpus "$brokerCpus" "${dargs[@]}" "$image" "$@" > /dev/null || exit 1
  containers+=("v2cmp-$name")
}

run orion "$ORION_IMAGE" -- -port "${HTTP_PORT[orion]}" -dbURI "mongodb://$MONGO_HOST:$MONGO_PORT/?directConnection=true" -db v2cmp-o -logLevel ERROR
run orion-nomutex "$ORION_IMAGE" -- -port "${HTTP_PORT[orion-nomutex]}" -dbURI "mongodb://$MONGO_HOST:$MONGO_PORT/?directConnection=true" -db v2cmp-o2 \
    -logLevel ERROR -reqMutexPolicy none
run coraine-mongo "$CORAINE_IMAGE" -- --port "${HTTP_PORT[coraine-mongo]}" --corPort "${COR_PORT[coraine-mongo]}" --database mongoc \
    --dbHost "$MONGO_HOST" --dbPort "$MONGO_PORT" --dbName v2cmp-c --troe none --apiPlugins ngsiv2 --httpLoops "$CORES"
run coraine-corDB "$CORAINE_IMAGE" -- --port "${HTTP_PORT[coraine-corDB]}" --corPort "${COR_PORT[coraine-corDB]}" \
    --database corDB --troe none --apiPlugins ngsiv2 --httpLoops "$CORES"

for t in $TARGETS
do
  for _ in $(seq 100); do curl -s -o /dev/null "localhost:${HTTP_PORT[$t]}/version" && break; sleep 0.1; done
  curl -s -o /dev/null "localhost:${HTTP_PORT[$t]}/version" || { echo "$t did not start:"; docker logs "v2cmp-$t" 2>&1 | tail -20; exit 1; }
done

#
# Every store empty before anything is created: a fresh MongoDB container, fresh broker containers - checked
#
for t in $TARGETS
do
  n=$(curl -s -D - -o /dev/null "localhost:${HTTP_PORT[$t]}/v2/entities?limit=1&options=count" | tr -d '\r' | awk 'tolower($1) == "fiware-total-count:" {print $2}')
  [ "$n" = 0 ] || { echo "$t: not empty before the run (Fiware-Total-Count: '$n')"; exit 1; }
done

#
# The same indexes on both sides, before the entities are created. coraine-mongo creates its own: the entity id (_id),
# {type, createdAt, _id} and {createdAt, _id} for a page in creation order, and a 2dsphere on location. Orion creates a
# 2dsphere on location.coords (and expDate); its _id is {id, type, servicePath}, which a query on _id.id cannot use.
# The Orions get the counterparts of coraine's: without them every one of their queries is a collection scan.
#
for db in v2cmp-o v2cmp-o2
do
  mongosh --port "$MONGO_PORT" --quiet --eval '
    const e = db.getSiblingDB("'"$db"'").entities;
    e.createIndex({ "_id.id": 1 });
    e.createIndex({ "_id.type": 1, creDate: 1, "_id.id": 1 });
    e.createIndex({ creDate: 1, "_id.id": 1 });' > /dev/null || exit 1
done

#
# The entities, 100 per request
#
seed() {   # seed <target>
  local t=$1 from to n body
  for ((from = 0; from < ENTITIES; from += 100))
  do
    to=$((from + 100 < ENTITIES ? from + 100 : ENTITIES))
    body=""
    for ((n = from; n < to; n++))
    do
      lon=$(printf '%d.%04d' $(( -3 )) $((n % 10000)))
      if [[ $t == orion* ]]
      then
        body="$body${body:+,}{\"id\":\"urn:ngsi-ld:Room:R$n\",\"type\":\"Room\",\"temperature\":{\"type\":\"Number\",\"value\":$((n % 100))},\"humidity\":{\"type\":\"Number\",\"value\":$((n % 60 + 20))},\"name\":{\"type\":\"Text\",\"value\":\"Room $n\"},\"location\":{\"type\":\"geo:json\",\"value\":{\"type\":\"Point\",\"coordinates\":[$lon,40.4]}}}"
      else
        body="$body${body:+,}{\"id\":\"urn:ngsi-ld:Room:R$n\",\"type\":\"Room\",\"temperature\":{\"type\":\"Property\",\"value\":$((n % 100))},\"humidity\":{\"type\":\"Property\",\"value\":$((n % 60 + 20))},\"name\":{\"type\":\"Property\",\"value\":\"Room $n\"},\"location\":{\"type\":\"GeoProperty\",\"value\":{\"type\":\"Point\",\"coordinates\":[$lon,40.4]}}}"
      fi
    done
    if [[ $t == orion* ]]
    then
      code=$(curl -s -o "$WORK/seed.out" -w '%{http_code}' "localhost:${HTTP_PORT[$t]}/v2/op/update" -H 'Content-Type: application/json' -d "{\"actionType\":\"append\",\"entities\":[$body]}")
    else
      code=$(curl -s -o "$WORK/seed.out" -w '%{http_code}' "localhost:${HTTP_PORT[$t]}/ngsi-ld/v1/entityOperations/create" -H 'Content-Type: application/json' -d "[$body]")
    fi
    case $code in 20?) ;; *) echo "$t: seeding answered $code: $(head -c 300 "$WORK/seed.out")"; exit 1 ;; esac
  done
}

for t in $TARGETS; do seed "$t"; done

#
# The indexes of each database, as MongoDB has them (the collections with entities)
#
echo
for db in v2cmp-o v2cmp-o2 v2cmp-c
do
  mongosh --port "$MONGO_PORT" --quiet --eval '
    const d = db.getSiblingDB("'"$db"'");
    for (const c of d.getCollectionNames().sort())
      for (const ix of d[c].getIndexes())
        print("index '"$db"'." + c + " " + JSON.stringify(ix.key) + (ix.sparse ? " sparse" : "") + (ix.partialFilterExpression ? " partial " + JSON.stringify(ix.partialFilterExpression) : ""));'
done

#
# Each request once on each broker: the status and the body size (the bodies in $WORK)
#
echo
printf "%-8s" check; for t in $TARGETS; do printf " %16s" "$t"; done; echo
for c in $CASES
do
  printf "%-8s" "$c"
  for t in $TARGETS
  do
    r=$(curl -s -o "$WORK/$t.$c.json" -w '%{http_code} %{size_download}B' "localhost:${HTTP_PORT[$t]}${PATHS[$c]}")
    printf " %16s" "$r"
  done
  echo
done

#
# Each request once more on the MongoDB brokers, with MongoDB's profiler on: the plan of each query it sent
#
echo
declare -A DBOF=([orion]=v2cmp-o [orion-nomutex]=v2cmp-o2 [coraine-mongo]=v2cmp-c)
for t in orion coraine-mongo
do
  [[ " $TARGETS " == *" $t "* ]] || continue
  for c in $CASES
  do
    mongosh --port "$MONGO_PORT" --quiet --eval 'const d = db.getSiblingDB("'"${DBOF[$t]}"'"); d.setProfilingLevel(0); d.system.profile.drop(); d.setProfilingLevel(2);' > /dev/null
    curl -s -o /dev/null "localhost:${HTTP_PORT[$t]}${PATHS[$c]}"
    mongosh --port "$MONGO_PORT" --quiet --eval '
      const d = db.getSiblingDB("'"${DBOF[$t]}"'"); d.setProfilingLevel(0);
      d.system.profile.find({ ns: /entities$/ }).forEach(p => print("plan '"$t"' '"$c"' " + p.op + " " + (p.planSummary || "-") +
        " keys " + (p.keysExamined ?? "-") + " docs " + (p.docsExamined ?? "-") + (p.hasSortStage ? " +sort" : "") + " " +
        JSON.stringify((p.command || {}).filter || (p.command || {}).pipeline || {}).slice(0, 160)));'
  done
done

#
# The load: wrk over HTTP, corRequest over cor://
#
cat > "$WORK"/get.lua <<'EOF'
local function pctl(latency)
  io.write(string.format("PCTL %d %d %d\n", latency:percentile(50), latency:percentile(95), latency:percentile(99)))
end
function done(summary, latency, requests)
  pctl(latency)
end
EOF

measure() {   # measure <protocol> <target> <case> <conns> - "req/s p50 p99 errors"
  local p=$1 t=$2 c=$3 conns=$4 out
  if [ "$p" = http ]
  then
    out=$(taskset -c "$otherCpus" wrk -t"$((conns < 4 ? conns : 4))" -c"$conns" -d"$DURATION" -s "$WORK/get.lua" "http://localhost:${HTTP_PORT[$t]}${PATHS[$c]}")
    rps=$(echo "$out" | awk '/Requests\/sec/ {print $2}')
    read -r p50 _ p99 < <(echo "$out" | awk '/^PCTL/ {print $2, $3, $4}')
    err=$(echo "$out" | awk '/Non-2xx/ {print $NF}')
  else
    out=$(taskset -c "$otherCpus" "$CORREQUEST" --url "cor://localhost:${COR_PORT[$t]}" --path "${PATHS[$c]}" -c "$conns" --duration "${DURATION%s}" < /dev/null)
    field() { echo "$out" | awk -v k="$1" -v o="$2" '{ for (i = 1; i <= NF; i++) if ($i == k) print $(i + o) }'; }
    rps=$(field req/s -1); p50=$(field p50 1); p99=$(field p99 1); err=$(field errors -1)
  fi
  echo "${rps:-?} ${p50:-?} ${p99:-?} ${err:-0}"
}

echo
printf "%-5s %-14s %-7s %5s %12s %10s %10s\n" proto target case conns "req/s" "p50 us" "p99 us"
for p in $PROTOCOLS
do
  targets=$TARGETS
  [ "$p" = cor ] && targets="coraine-mongo coraine-corDB"
  for conns in $CONCURRENCY
  do
    for c in $CASES
    do
      for r in $(seq "$REPEATS")
      do
        for t in $targets
        do
          read -r rps p50 p99 err < <(measure "$p" "$t" "$c" "$conns")
          printf "%-5s %-14s %-7s %5s %12s %10s %10s %s\n" "$p" "$t" "$c" "$conns" "$rps" "${p50%us}" "${p99%us}" "$([ "$err" != 0 ] && echo "errors $err")"
        done
      done
    done
  done
done

for t in $TARGETS mongo; do echo "$t memory: $(docker stats --no-stream --format '{{.MemUsage}}' "v2cmp-$t")"; done
echo "bodies: $WORK"
