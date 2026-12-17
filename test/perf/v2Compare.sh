#!/usr/bin/env bash
#
# v2Compare.sh - NGSIv2 reads and writes: coraine (NGSIv2 API plugin) on MongoDB and on corDB, against Orion (doc/performance.md)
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
#   orion-nomutex  the same, -reqMutexPolicy none - not a default target: it lets two concurrent updates of one entity
#                  lose one of them, so Orion is compared with its default, all
#   orion-pool     Orion, -reqMutexPolicy all and -notificationMode threadpool:ORION_POOL (its default, transient, sends
#                  each notification from a thread of its own) - the subscription cases only
#   coraine-mongo  coraine (CORAINE_IMAGE, v2Compare.Dockerfile), MongoDB
#   coraine-corDB  coraine, corDB (in the container)
#
# Fair by construction: every store empty at the start (checked), and the Orions given the counterparts of the
# indexes coraine-mongo creates, before the data; every index and each request's MongoDB plan are printed.
#
# The Orions and coraine-mongo on that one MongoDB server, each in a database of its own; the server is started for
# the run and removed after it. The same entities in all three: PERF_ENTITIES Rooms (urn:ngsi-ld:Room:R<n>), each with temperature
# (n % 100, a Number), humidity (a Number), name (a Text) and location (a GeoJSON Point) - created through NGSIv2 in
# Orion and through NGSI-LD's Batch Entity Create in coraine.
#
# The reads - all GET /v2:
#
#   byId     entities/urn:ngsi-ld:Room:R500
#   byIdKv   entities/urn:ngsi-ld:Room:R500?options=keyValues
#   attr     entities/urn:ngsi-ld:Room:R500/attrs/temperature
#   type     entities?type=Room                      (20 entities, the default limit)
#   q        entities?type=Room&q=temperature>98     (1 % of the entities, up to 20)
#
# Over HTTP the client is wrk, one thread a connection; then the same requests to the two coraine brokers over cor://
# (corRequest's load mode, a thread a connection too). wrk with several connections on a thread adds its own tail:
# p99 1.6-2.6 ms on reads the broker answers with a p99 of 71-86 us (performance.md, "The p99 of a load generator").
# coraine with --httpLoops PERF_BROKER_CORES: the cor:// listener runs that many loops (by default one a CPU, at most 4),
# as many threads as libmicrohttpd's workers on the same cores - HTTP and cor:// with the same threads.
# Each request is checked once on every broker first - status and body size - and the bodies are kept in the work
# directory. The brokers run all the time, idle but for the one measured; the targets are interleaved per repeat.
#
# Env: PERF_DURATION (10s) PERF_REPEATS (3) PERF_CONCURRENCY (16) PERF_ENTITIES (1000) PERF_BROKER_CORES (5)
#      PERF_PORT (4060: Orion; coraine-mongo +1, coraine-corDB +2, orion-nomutex +3, orion-pool +4; cor:// ports +11,
#      +12; the notification receivers +21 ..., PERF_RECEIVERS a target) ORION_POOL (10000:16, the queue and the threads)
#      RECEIVER (corLibs/bin/corTestClient) PERF_DRAIN (60, the seconds a receiver's count may take to stop growing)
#      PERF_RECEIVER_DELAY (none; ms each receiver waits before it answers - each answer holds one of its PERF_RECEIVER_THREADS
#      HTTP threads, so give it as many as the notifications it should hold at once) CORAINE_ARGS (none; more options for both
#      coraine brokers, e.g. "--notifyThreads 0")
#      PERF_SLOW_RATIO (1.4) PERF_SLOW_SYNC_MS (none) PERF_SLOW_TRIES (3) PERF_SLOW_PAUSE (20): MongoDB's journal has a
#      fast and a slow mode (performance.md, "MongoDB's journal: a fast and a slow mode"; on the reference machine a sync
#      of coraine-mongo's single-entity writes 0.66-0.74 ms or ~1.2-1.3 ms, and every durable write waits for one). Each
#      write point on a MongoDB target shows its time a sync (MongoDB's serverStatus: the sync time over the syncs of the
#      point). A sync's time depends on what is written - a batch's fast mode is ~0.8 ms, a write at a subscription
#      case's lower rate ~0.5 - so each case has its own fastest on each target: its first point is measured twice, with
#      the pause between. A point slower than PERF_SLOW_RATIO times its case's fastest (or than PERF_SLOW_SYNC_MS ms,
#      when set) is discarded and measured again after PERF_SLOW_PAUSE s of idle (which ends the mode), at most
#      PERF_SLOW_TRIES tries - the last kept, marked SLOW JOURNAL. At the end every kept point is checked against its
#      case's fastest of the whole run; any over the ratio is listed.
#      MONGO_PORT (27031) MONGO_IMAGE (quay.io/seamware/mongo-rs:2026-12-04-393fb58, MongoDB 9.0 as a one-member
#      replica set) ORION_IMAGE (telefonicaiot/fiware-orion:4.3.0)
#      CORAINE_IMAGE (coraine:perf-v2) CORREQUEST (corTools/obj/release/corRequest)
#      PERF_CASES ("byId byIdKv attr type q") PERF_PROTOCOLS ("http cor") PERF_TARGETS ("orion orion-pool coraine-mongo coraine-corDB")
#
# The writes, PERF_CASES naming them (over HTTP only: cor://'s load mode sends one body to one path), each request to the
# next entity (each wrk thread from its own place in the PERF_ENTITIES Rooms), a value no other write of the run writes -
# (thread + 1) x 10^12 + (the run's nonce mod 1000) x 10^8 + the request counter - so every write changes the entity. A
# value taken modulo the entities wrote entity k the value k again and again, and Orion writes an unchanged value ~6
# times as fast as a changed one; a value shared by the threads let two of them write the same value to one entity
# (wrk's threads do not keep pace), and the second write, a no-change, notified nobody:
#
#   patch      PATCH /v2/entities/<id>/attrs                  temperature                           204
#   postAttrs  POST /v2/entities/<id>/attrs                   temperature and humidity              204
#   putValue   PUT /v2/entities/<id>/attrs/temperature/value  text/plain                            204
#   opUpdate   POST /v2/op/update, actionType update          10 entities, temperature each         204
#   opAppend   POST /v2/op/update, actionType append          10 entities, temperature each         204
#   create     POST /v2/entities                              a new Room (an id unique to the run)  201
#
#
# The NGSI-LD counterparts, PERF_CASES naming them, on the coraine targets only (HTTP): the same requests through
# coraine's NGSI-LD API - what the NGSIv2 layer costs. No Link header on either API: both expand with the same @context.
#
#   ldById ldByIdKv  GET /ngsi-ld/v1/entities/<id> (?options=keyValues)   ldAttr  the same, ?attrs=temperature
#   ldType ldQ       GET /ngsi-ld/v1/entities?type=Room (&q=temperature>98)
#   ldPatch          PATCH /ngsi-ld/v1/entities/<id>/attrs                 temperature                  204
#   ldPostAttrs      POST /ngsi-ld/v1/entities/<id>/attrs                  temperature and humidity     204
#   ldPutValue       PATCH /ngsi-ld/v1/entities/<id>/attrs/temperature     {"value": ...}               204
#   ldOpUpdate       POST /ngsi-ld/v1/entityOperations/update              10 entities                  204
#   ldOpAppend       POST /ngsi-ld/v1/entityOperations/upsert?options=update  10 entities               204
#   ldCreate         POST /ngsi-ld/v1/entities                             a new Room                   201
#   ldSubs10 ldSubs100  ldPatch with 10 / 100 NGSI-LD subscriptions (entities type Room, watchedAttributes and
#                    notification attributes temperature) - NGSI-LD notifications
#
# The subscription cases, PERF_CASES naming them: patch's request, a value as above (each update a
# change, so each one notifies), while N NGSIv2 subscriptions (POST /v2/subscriptions) match every update - each
# for the Rooms (idPattern .*), condition attrs temperature, notification attrs temperature, to the receivers of the
# target's own (PERF_RECEIVERS (4) corTestClient --discard, on the clients' CPUs, counting; subscription i to receiver
# i % PERF_RECEIVERS - one takes ~130 000 notifications a second, and a receiver too slow makes notifications fail, and
# a failed notification's subscription cool down: --cooldownMillis). Created on every target before the case,
# deleted after it:
#
#   subs10     10 subscriptions
#   subs100    100 subscriptions
#
# For them: the requests a second, the notifications received a second during the load, and the notifications
# received in all - once the count stops growing (a queue drained) - against the updates times N.
#
set -u
PORT=${PERF_PORT:-4060}
DURATION=${PERF_DURATION:-10s}
REPEATS=${PERF_REPEATS:-3}
CONCURRENCY=${PERF_CONCURRENCY:-16}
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

declare -A HTTP_PORT=([orion]=$PORT [coraine-mongo]=$((PORT + 1)) [coraine-corDB]=$((PORT + 2)) [orion-nomutex]=$((PORT + 3)) [orion-pool]=$((PORT + 4)))
declare -A RCV_PORT=([orion]=$((PORT + 21)) [coraine-mongo]=$((PORT + 25)) [coraine-corDB]=$((PORT + 29)) [orion-nomutex]=$((PORT + 33)) [orion-pool]=$((PORT + 37)))
RECEIVERS=${PERF_RECEIVERS:-4}
ORION_POOL=${ORION_POOL:-10000:16}
DRAIN=${PERF_DRAIN:-60}
RECEIVER=${RECEIVER:-$SCRIPTDIR/../../../corLibs/bin/corTestClient}
RECEIVER_DELAY=${PERF_RECEIVER_DELAY:-}         # ms each receiver waits before it answers - a slow receiver; empty: none
RECEIVER_THREADS=${PERF_RECEIVER_THREADS:-}     # each receiver's HTTP threads (a delay holds one); empty: its default
CORAINE_ARGS=${CORAINE_ARGS:-}                  # more options for both coraine brokers (word-split)
SLOW_RATIO=${PERF_SLOW_RATIO:-1.4}               # a write point whose journal sync took this times the target's fastest: the slow mode
SLOW_SYNC_MS=${PERF_SLOW_SYNC_MS:-}              # or longer than this many ms (empty: the ratio)
declare -A SYNC_MIN=()                           # per MongoDB target and case: the fastest time a journal sync of its points
KEPT=()                                          # "target/case ms line" of every MongoDB write point kept, checked again at the end
SLOW_TRIES=${PERF_SLOW_TRIES:-3}                 # the tries of a point before a slow-mode one is kept (marked)
SLOW_PAUSE=${PERF_SLOW_PAUSE:-20}                # the seconds of idle before a try again
declare -A COR_PORT=([coraine-mongo]=$((PORT + 11)) [coraine-corDB]=$((PORT + 12)))
TARGETS=${PERF_TARGETS:-orion orion-pool coraine-mongo coraine-corDB}

WRITES=" patch postAttrs putValue opUpdate opAppend create subs10 subs100 ldPatch ldPostAttrs ldPutValue ldOpUpdate ldOpAppend ldCreate ldSubs10 ldSubs100 "
SUBS=" subs10 subs100 ldSubs10 ldSubs100 "
LD=" ldById ldByIdKv ldAttr ldType ldQ ldPatch ldPostAttrs ldPutValue ldOpUpdate ldOpAppend ldCreate ldSubs10 ldSubs100 "
declare -A SUBS_N=([subs10]=10 [subs100]=100 [ldSubs10]=10 [ldSubs100]=100)
isLd() { [[ $LD == *" $1 "* ]]; }
isCreate() { [ "$1" = create ] || [ "$1" = ldCreate ]; }
declare -A PATHS=(
  [byId]="/v2/entities/urn:ngsi-ld:Room:R500"
  [byIdKv]="/v2/entities/urn:ngsi-ld:Room:R500?options=keyValues"
  [attr]="/v2/entities/urn:ngsi-ld:Room:R500/attrs/temperature"
  [type]="/v2/entities?type=Room"
  [q]="/v2/entities?type=Room&q=temperature>98"
  [patch]="/v2/entities/urn:ngsi-ld:Room:R500/attrs"
  [postAttrs]="/v2/entities/urn:ngsi-ld:Room:R500/attrs"
  [putValue]="/v2/entities/urn:ngsi-ld:Room:R500/attrs/temperature/value"
  [opUpdate]="/v2/op/update"
  [opAppend]="/v2/op/update"
  [create]="/v2/entities"
  [subs10]="/v2/entities/urn:ngsi-ld:Room:R500/attrs"
  [subs100]="/v2/entities/urn:ngsi-ld:Room:R500/attrs"
  [ldById]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500"
  [ldByIdKv]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500?options=keyValues"
  [ldAttr]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500?attrs=temperature"
  [ldType]="/ngsi-ld/v1/entities?type=Room"
  [ldQ]="/ngsi-ld/v1/entities?type=Room&q=temperature>98"
  [ldPatch]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500/attrs"
  [ldPostAttrs]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500/attrs"
  [ldPutValue]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500/attrs/temperature"
  [ldOpUpdate]="/ngsi-ld/v1/entityOperations/update"
  [ldOpAppend]="/ngsi-ld/v1/entityOperations/upsert?options=update"
  [ldCreate]="/ngsi-ld/v1/entities"
  [ldSubs10]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500/attrs"
  [ldSubs100]="/ngsi-ld/v1/entities/urn:ngsi-ld:Room:R500/attrs"
)

#
# A write case's one request for the checks (curl arguments)
#
declare -A CHECK_ARGS=(
  [patch]="-X PATCH -H Content-Type:application/json -d {\"temperature\":{\"value\":1,\"type\":\"Number\"}}"
  [postAttrs]="-X POST -H Content-Type:application/json -d {\"temperature\":{\"value\":1,\"type\":\"Number\"},\"humidity\":{\"value\":1,\"type\":\"Number\"}}"
  [putValue]="-X PUT -H Content-Type:text/plain -d 1"
  [opUpdate]="-X POST -H Content-Type:application/json -d {\"actionType\":\"update\",\"entities\":[{\"id\":\"urn:ngsi-ld:Room:R500\",\"type\":\"Room\",\"temperature\":{\"value\":1,\"type\":\"Number\"}}]}"
  [subs10]="-X PATCH -H Content-Type:application/json -d {\"temperature\":{\"value\":2,\"type\":\"Number\"}}"
  [subs100]="-X PATCH -H Content-Type:application/json -d {\"temperature\":{\"value\":3,\"type\":\"Number\"}}"
  [opAppend]="-X POST -H Content-Type:application/json -d {\"actionType\":\"append\",\"entities\":[{\"id\":\"urn:ngsi-ld:Room:R500\",\"type\":\"Room\",\"temperature\":{\"value\":1,\"type\":\"Number\"}}]}"
  [ldPatch]="-X PATCH -H Content-Type:application/json -d {\"temperature\":{\"type\":\"Property\",\"value\":1}}"
  [ldPostAttrs]="-X POST -H Content-Type:application/json -d {\"temperature\":{\"type\":\"Property\",\"value\":1},\"humidity\":{\"type\":\"Property\",\"value\":1}}"
  [ldPutValue]="-X PATCH -H Content-Type:application/json -d {\"value\":1}"
  [ldOpUpdate]="-X POST -H Content-Type:application/json -d [{\"id\":\"urn:ngsi-ld:Room:R500\",\"type\":\"Room\",\"temperature\":{\"type\":\"Property\",\"value\":1}}]"
  [ldOpAppend]="-X POST -H Content-Type:application/json -d [{\"id\":\"urn:ngsi-ld:Room:R500\",\"type\":\"Room\",\"temperature\":{\"type\":\"Property\",\"value\":1}}]"
  [ldSubs10]="-X PATCH -H Content-Type:application/json -d {\"temperature\":{\"type\":\"Property\",\"value\":2}}"
  [ldSubs100]="-X PATCH -H Content-Type:application/json -d {\"temperature\":{\"type\":\"Property\",\"value\":3}}"
)

if pgrep -x chrome >/dev/null || pgrep -x chromium >/dev/null; then echo "Chrome is running - no perf"; exit 1; fi

# one logical CPU per physical core, from sysfs
mapfile -t phys < <(for d in /sys/devices/system/cpu/cpu[0-9]*; do id=${d##*/cpu}; sib=$(cut -d, -f1 < "$d/topology/thread_siblings_list"); [ "$sib" = "$id" ] && echo "$id"; done | sort -n)
brokerCpus=$(IFS=,; echo "${phys[*]:0:CORES}")
otherCpus=$(IFS=,; echo "${phys[*]:CORES}")

containers=()
receivers=()
stopAll() {
  for c in "${containers[@]}"; do docker rm -f "$c" > /dev/null 2>&1; done; containers=()
  for pid in "${receivers[@]}"; do kill "$pid" 2> /dev/null; done; receivers=()
}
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
[[ " $TARGETS " == *" orion-pool "* ]] && run orion-pool "$ORION_IMAGE" -- -port "${HTTP_PORT[orion-pool]}" -dbURI "mongodb://$MONGO_HOST:$MONGO_PORT/?directConnection=true" -db v2cmp-o3 \
    -logLevel ERROR -notificationMode "threadpool:$ORION_POOL"
[[ " $TARGETS " == *" orion-nomutex "* ]] && run orion-nomutex "$ORION_IMAGE" -- -port "${HTTP_PORT[orion-nomutex]}" -dbURI "mongodb://$MONGO_HOST:$MONGO_PORT/?directConnection=true" -db v2cmp-o2 \
    -logLevel ERROR -reqMutexPolicy none
run coraine-mongo "$CORAINE_IMAGE" -- --port "${HTTP_PORT[coraine-mongo]}" --corPort "${COR_PORT[coraine-mongo]}" --database mongoc \
    --dbHost "$MONGO_HOST" --dbPort "$MONGO_PORT" --dbName v2cmp-c --troe none --apiPlugins ngsiv2 --httpLoops "$CORES" $CORAINE_ARGS
run coraine-corDB "$CORAINE_IMAGE" -- --port "${HTTP_PORT[coraine-corDB]}" --corPort "${COR_PORT[coraine-corDB]}" \
    --database corDB --troe none --apiPlugins ngsiv2 --httpLoops "$CORES" $CORAINE_ARGS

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
for db in v2cmp-o v2cmp-o2 v2cmp-o3
do
  [ "$db" = v2cmp-o2 ] && [[ " $TARGETS " != *" orion-nomutex "* ]] && continue
  [ "$db" = v2cmp-o3 ] && [[ " $TARGETS " != *" orion-pool "* ]] && continue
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
for db in v2cmp-o v2cmp-o2 v2cmp-o3 v2cmp-c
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
    if isCreate "$c" || { isLd "$c" && [[ $t == orion* ]]; }; then printf " %16s" "-"; continue; fi
    # shellcheck disable=SC2086
    r=$(curl -s -o "$WORK/$t.$c.json" -w '%{http_code} %{size_download}B' ${CHECK_ARGS[$c]:-} "localhost:${HTTP_PORT[$t]}${PATHS[$c]}")
    printf " %16s" "$r"
  done
  echo
done

#
# Each request once more on the MongoDB brokers, with MongoDB's profiler on: the plan of each query it sent
#
echo
declare -A DBOF=([orion]=v2cmp-o [orion-nomutex]=v2cmp-o2 [orion-pool]=v2cmp-o3 [coraine-mongo]=v2cmp-c)
for t in orion coraine-mongo
do
  [[ " $TARGETS " == *" $t "* ]] || continue
  for c in $CASES
  do
    isCreate "$c" && continue
    isLd "$c" && [ "$t" = orion ] && continue
    mongosh --port "$MONGO_PORT" --quiet --eval 'const d = db.getSiblingDB("'"${DBOF[$t]}"'"); d.setProfilingLevel(0); d.system.profile.drop(); d.setProfilingLevel(2);' > /dev/null
    # shellcheck disable=SC2086
    curl -s -o /dev/null ${CHECK_ARGS[$c]:-} "localhost:${HTTP_PORT[$t]}${PATHS[$c]}"
    mongosh --port "$MONGO_PORT" --quiet --eval '
      const d = db.getSiblingDB("'"${DBOF[$t]}"'"); d.setProfilingLevel(0);
      d.system.profile.find({ ns: /\.entities$/ }).forEach(p => print("plan '"$t"' '"$c"' " + p.op + " " + (p.planSummary || "-") +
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

#
# A write case's script: each thread its own place in the entities, a counter for the next entity and the value;
# 'create' an id made of the run's nonce (wrk ... -- <nonce>), the thread and the counter
#
writeLua() {   # writeLua <case>
  cat "$WORK"/get.lua
  cat <<EOF
local threads, n, nonce = 0, 0, "x"
tid = 0                                        -- a global: thread:set("tid", ...) sets the thread's
function setup(thread) thread:set("tid", threads); threads = threads + 1 end
function init(args) nonce = args[1] or "x"; n = tid * 7919 end
local function room(k) return "urn:ngsi-ld:Room:R" .. (k % $ENTITIES) end
-- a value no other thread and no other repeat writes: two threads writing the same value to one entity make the second
-- write a no-change, which notifies nobody - and the subscription cases count every update as notifying
local function val(k) return string.format("%.0f", (tid + 1) * 1000000000000 + ((tonumber(nonce) or 0) % 1000) * 100000000 + k) end
local json = { ["Content-Type"] = "application/json" }
EOF
  case $1 in
    patch) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("PATCH", "/v2/entities/" .. room(n) .. "/attrs", json, '{"temperature":{"value":' .. val(n) .. ',"type":"Number"}}') end
EOF
    ;;
    postAttrs) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("POST", "/v2/entities/" .. room(n) .. "/attrs", json,
    '{"temperature":{"value":' .. val(n) .. ',"type":"Number"},"humidity":{"value":' .. val(n) .. ',"type":"Number"}}') end
EOF
    ;;
    putValue) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("PUT", "/v2/entities/" .. room(n) .. "/attrs/temperature/value", { ["Content-Type"] = "text/plain" }, val(n)) end
EOF
    ;;
    opUpdate|opAppend) cat <<EOF
request = function()
  local e = {}
  for i = 1, 10 do n = n + 1; e[i] = '{"id":"' .. room(n) .. '","type":"Room","temperature":{"value":' .. val(n) .. ',"type":"Number"}}' end
  return wrk.format("POST", "/v2/op/update", json, '{"actionType":"$([ "$1" = opUpdate ] && echo update || echo append)","entities":[' .. table.concat(e, ",") .. ']}') end
EOF
    ;;
    subs10|subs100) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("PATCH", "/v2/entities/" .. room(n) .. "/attrs", json, '{"temperature":{"value":' .. val(n) .. ',"type":"Number"}}') end
EOF
    ;;
    ldPatch|ldSubs10|ldSubs100) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("PATCH", "/ngsi-ld/v1/entities/" .. room(n) .. "/attrs", json, '{"temperature":{"type":"Property","value":' .. val(n) .. '}}') end
EOF
    ;;
    ldPostAttrs) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("POST", "/ngsi-ld/v1/entities/" .. room(n) .. "/attrs", json,
    '{"temperature":{"type":"Property","value":' .. val(n) .. '},"humidity":{"type":"Property","value":' .. val(n) .. '}}') end
EOF
    ;;
    ldPutValue) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("PATCH", "/ngsi-ld/v1/entities/" .. room(n) .. "/attrs/temperature", json, '{"value":' .. val(n) .. '}') end
EOF
    ;;
    ldOpUpdate|ldOpAppend) cat <<EOF
request = function()
  local e = {}
  for i = 1, 10 do n = n + 1; e[i] = '{"id":"' .. room(n) .. '","type":"Room","temperature":{"type":"Property","value":' .. val(n) .. '}}' end
  return wrk.format("POST", "$([ "$1" = ldOpUpdate ] && echo /ngsi-ld/v1/entityOperations/update || echo '/ngsi-ld/v1/entityOperations/upsert?options=update')", json, '[' .. table.concat(e, ",") .. ']') end
EOF
    ;;
    ldCreate) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("POST", "/ngsi-ld/v1/entities", json,
    '{"id":"urn:ngsi-ld:Room:L' .. nonce .. 't' .. tid .. 'n' .. n .. '","type":"Room","temperature":{"type":"Property","value":' .. (n % 1000) .. '}}') end
EOF
    ;;
    create) cat <<'EOF'
request = function() n = n + 1
  return wrk.format("POST", "/v2/entities", json,
    '{"id":"urn:ngsi-ld:Room:W' .. nonce .. 't' .. tid .. 'n' .. n .. '","type":"Room","temperature":{"value":' .. (n % 1000) .. ',"type":"Number"}}') end
EOF
    ;;
  esac
}
for c in $WRITES; do [[ " $CASES " == *" $c "* ]] && writeLua "$c" > "$WORK/$c.lua"; done

measure() {   # measure <protocol> <target> <case> <conns> - "req/s p50 p99 errors requests"
  local p=$1 t=$2 c=$3 conns=$4 out
  if [ "$p" = http ]
  then
    local script="$WORK/get.lua"
    [[ $WRITES == *" $c "* ]] && script="$WORK/$c.lua"
    out=$(taskset -c "$otherCpus" wrk -t"$conns" -c"$conns" -d"$DURATION" -s "$script" "http://localhost:${HTTP_PORT[$t]}${PATHS[$c]}" -- "$RANDOM$RANDOM")
    rps=$(echo "$out" | awk '/Requests\/sec/ {print $2}')
    read -r p50 _ p99 < <(echo "$out" | awk '/^PCTL/ {print $2, $3, $4}')
    err=$(echo "$out" | awk '/Non-2xx/ {print $NF}')
    total=$(echo "$out" | awk '/requests in/ {print $1}')
  else
    out=$(taskset -c "$otherCpus" "$CORREQUEST" --url "cor://localhost:${COR_PORT[$t]}" --path "${PATHS[$c]}" -c "$conns" --duration "${DURATION%s}" < /dev/null)
    field() { echo "$out" | awk -v k="$1" -v o="$2" '{ for (i = 1; i <= NF; i++) if ($i == k) print $(i + o) }'; }
    rps=$(field req/s -1); p50=$(field p50 1); p99=$(field p99 1); err=$(field errors -1)
  fi
  echo "${rps:-?} ${p50:-?} ${p99:-?} ${err:-0} ${total:-0}"
}

journalSyncs() {   # journalSyncs - MongoDB's journal sync operations and their total time in us so far
  mongosh --port "$MONGO_PORT" --quiet --eval 'const l = db.adminCommand({ serverStatus: 1 }).wiredTiger.log; print(l["log sync operations"] + " " + l["log sync time duration (usecs)"])'
}

#
# The subscription cases: the receivers (one a target), the subscriptions made and removed per case
#
rcvCount() {   # rcvCount <target> - the notifications its receivers have counted
  local k sum=0 c
  for ((k = 0; k < RECEIVERS; k++)); do c=$(curl -s "localhost:$((RCV_PORT[$1] + k))/count"); sum=$((sum + ${c:-0})); done
  echo "$sum"
}

declare -A SUB_IDS=()
SUB_PATH=/v2/subscriptions
subsCreate() {   # subsCreate <target> <n> [ld] - n subscriptions (NGSIv2, or NGSI-LD) to the target's receivers; ids in SUB_IDS
  local t=$1 n=$2 ld=${3:-} i loc ids="" rcv
  for ((i = 0; i < n; i++))
  do
    rcv="http://localhost:$((RCV_PORT[$t] + i % RECEIVERS))/notify"
    if [ -n "$ld" ]
    then
      loc=$(curl -s -D - -o /dev/null "localhost:${HTTP_PORT[$t]}/ngsi-ld/v1/subscriptions" -H 'Content-Type: application/json' -d '{
              "type": "Subscription", "description": "perf '"$i"'",
              "entities": [ { "type": "Room" } ], "watchedAttributes": [ "temperature" ],
              "notification": { "attributes": [ "temperature" ], "endpoint": { "uri": "'"$rcv"'", "accept": "application/json" } } }' |
            tr -d '\r' | awk 'tolower($1) == "location:" {print $2}')
    else
      loc=$(curl -s -D - -o /dev/null "localhost:${HTTP_PORT[$t]}/v2/subscriptions" -H 'Content-Type: application/json' -d '{
              "description": "perf '"$i"'",
              "subject": { "entities": [ { "idPattern": ".*", "type": "Room" } ], "condition": { "attrs": [ "temperature" ] } },
              "notification": { "http": { "url": "'"$rcv"'" }, "attrs": [ "temperature" ] } }' |
            tr -d '\r' | awk 'tolower($1) == "location:" {print $2}')
    fi
    [ -n "$loc" ] || { echo "$t: subscription $i not created"; exit 1; }
    ids="$ids ${loc##*/}"
  done
  SUB_IDS[$t]=$ids
  SUB_PATH=/v2/subscriptions; [ -n "$ld" ] && SUB_PATH=/ngsi-ld/v1/subscriptions
}
subsDelete() {   # subsDelete <target> - first: how many of them had a notification fail (lastFailure)
  local t=$1 id code failed=0 all=0
  for id in ${SUB_IDS[$t]:-}
  do
    all=$((all + 1))
    curl -s "localhost:${HTTP_PORT[$t]}$SUB_PATH/$id" | grep -q '"lastFailure"' && failed=$((failed + 1))
  done
  echo "subscriptions $t: $failed of $all had a notification fail"
  for id in ${SUB_IDS[$t]:-}
  do
    code=$(curl -s -o /dev/null -w '%{http_code}' -X DELETE "localhost:${HTTP_PORT[$t]}$SUB_PATH/$id")
    [ "$code" = 204 ] || echo "$t: DELETE subscription $id: $code"
  done
  SUB_IDS[$t]=""
}
drained() {   # drained <target> - the receiver's count once it has not grown for 2 s (at most DRAIN s)
  local t=$1 last now i
  last=$(rcvCount "$t")
  for ((i = 0; i < DRAIN * 2; i++))
  do
    sleep 0.5
    now=$(rcvCount "$t")
    if [ "$now" = "$last" ]
    then
      sleep 1.5
      now=$(rcvCount "$t")
      [ "$now" = "$last" ] && break
    fi
    last=$now
  done
  echo "$last"
}

anySubs=""
for c in $CASES; do [[ $SUBS == *" $c "* ]] && anySubs=1; done
if [ -n "$anySubs" ]
then
  [ -x "$RECEIVER" ] || { echo "no notification receiver at '$RECEIVER' - set RECEIVER"; exit 1; }
  for t in $TARGETS
  do
    for ((k = 0; k < RECEIVERS; k++))
    do
      rp=$((RCV_PORT[$t] + k))
      taskset -c "$otherCpus" "$RECEIVER" --port "$rp" --discard --traceLevels "" --foreground ${RECEIVER_DELAY:+--delay "$RECEIVER_DELAY"} ${RECEIVER_THREADS:+--threads "$RECEIVER_THREADS"} > /dev/null 2>&1 &
      receivers+=($!)
      for _ in $(seq 50); do curl -s -o /dev/null "localhost:$rp/count" && break; sleep 0.1; done
      curl -s -o /dev/null "localhost:$rp/count" || { echo "receiver $k of $t did not start"; exit 1; }
    done
  done
fi

echo
printf "%-5s %-14s %-7s %5s %12s %10s %10s\n" proto target case conns "req/s" "p50 us" "p99 us"
#
# The reads first, over every protocol, then the writes: a write changes the data the reads would see (q, a page)
#
readCases=""; writeCases=""
for c in $CASES; do if [[ $WRITES == *" $c "* ]]; then writeCases="$writeCases $c"; else readCases="$readCases $c"; fi; done
for pass in reads writes
do
for p in $PROTOCOLS
do
  targets=$TARGETS
  [ "$p" = cor ] && targets="coraine-mongo coraine-corDB"
  for conns in $CONCURRENCY
  do
    passCases=$readCases
    [ "$pass" = writes ] && passCases=$writeCases
    for c in $passCases
    do
      [ "$p" = cor ] && [[ $WRITES == *" $c "* ]] && continue
      ctargets=""
      [ "$p" = cor ] && isLd "$c" && continue
      for t in $targets
      do
        [ "$t" = orion-pool ] && [[ $SUBS != *" $c "* ]] && continue
        isLd "$c" && [[ $t == orion* ]] && continue
        ctargets="$ctargets $t"
      done
      if [[ $SUBS == *" $c "* ]]
      then
        for t in $ctargets; do subsCreate "$t" "${SUBS_N[$c]}" "$(isLd "$c" && echo ld)"; done
        sleep 2                                    # the subscription caches
      fi
      for r in $(seq "$REPEATS")
      do
        for t in $ctargets
        do
          for ((try = 1; ; try++))
          do
            journal=""
            [ "$t" != coraine-corDB ] && [ "$pass" = writes ] && read -r s0 u0 < <(journalSyncs)
            if [[ $SUBS == *" $c "* ]]
            then
              n0=$(rcvCount "$t")
              read -r rps p50 p99 err total < <(measure "$p" "$t" "$c" "$conns")
              n1=$(rcvCount "$t")
              n2=$(drained "$t")
              expected=$((total * SUBS_N[$c]))
              line=$(printf "%-5s %-14s %-7s %5s %12s %10s %10s notif/s %s received %s of %s (%s %%)%s" "$p" "$t" "$c" "$conns" "$rps" "${p50%us}" "${p99%us}" \
                     "$(( (n1 - n0) / ${DURATION%s} ))" "$((n2 - n0))" "$expected" "$(( expected > 0 ? (n2 - n0) * 100 / expected : 0 ))" \
                     "$([ "$err" != 0 ] && echo " errors $err")")
            else
              read -r rps p50 p99 err total < <(measure "$p" "$t" "$c" "$conns")
              line=$(printf "%-5s %-14s %-7s %5s %12s %10s %10s%s" "$p" "$t" "$c" "$conns" "$rps" "${p50%us}" "${p99%us}" "$([ "$err" != 0 ] && echo " errors $err")")
            fi
            if [ "$t" != coraine-corDB ] && [ "$pass" = writes ]
            then
              read -r s1 u1 < <(journalSyncs)
              journal=$(awk -v n=$((s1 - s0)) -v u=$((u1 - u0)) 'BEGIN { printf "%.3f", (n > 0 ? u / n / 1000 : 0) }')
              first=0; [ -z "${SYNC_MIN[$t/$c]:-}" ] && first=1
              [ "$first" = 1 ] || awk -v j="$journal" -v m="${SYNC_MIN[$t/$c]}" 'BEGIN { exit !(j < m) }' && SYNC_MIN[$t/$c]=$journal
              limit=${SLOW_SYNC_MS:-$(awk -v m="${SYNC_MIN[$t/$c]}" -v r="$SLOW_RATIO" 'BEGIN { printf "%.3f", m * r }')}
              if [ "$first" = 1 ] || awk -v j="$journal" -v m="$limit" 'BEGIN { exit !(j > m) }'
              then
                if [ "$try" -lt "$SLOW_TRIES" ]
                then
                  why="over $limit ms - the slow mode"; [ "$first" = 1 ] && why="the case's first point on the target, measured twice"
                  echo "#     discarded: $line journal $journal ms a sync ($why); ${SLOW_PAUSE} s idle, then again"
                  sleep "$SLOW_PAUSE"
                  continue
                fi
                [ "$first" = 1 ] || line="$line SLOW JOURNAL"
              fi
              line="$line journal $journal ms a sync"
              KEPT+=("$t/$c $journal $line")
            fi
            echo "$line"
            break
          done
        done
      done
      if [[ $SUBS == *" $c "* ]]
      then
        for t in $ctargets; do subsDelete "$t"; done
      fi
    done
  done
done

done
for k in "${KEPT[@]}"
do
  read -r tc j line <<< "$k"
  limit=${SLOW_SYNC_MS:-$(awk -v m="${SYNC_MIN[$tc]}" -v r="$SLOW_RATIO" 'BEGIN { printf "%.3f", m * r }')}
  awk -v j="$j" -v m="$limit" 'BEGIN { exit !(j > m) }' && echo "# SLOW JOURNAL against the run's fastest ($tc ${SYNC_MIN[$tc]} ms, limit $limit): $line"
done
for tc in "${!SYNC_MIN[@]}"; do echo "# $tc: the fastest journal sync of its points ${SYNC_MIN[$tc]} ms"; done
for t in $TARGETS mongo; do echo "$t memory: $(docker stats --no-stream --format '{{.MemUsage}}' "v2cmp-$t")"; done
echo "bodies: $WORK"
