#!/usr/bin/env bash
#
# v2KeptMetadata.sh - NGSIv2 updates that keep metadata, two builds against each other (doc/performance.md, "Updates
#                     that keep metadata")
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
#   test/perf/v2KeptMetadata.sh <dirA> <dirB>
#
# A build directory holds a RELEASE `coraine` and its plugins as SEAMWARE_PLUGIN_DIR wants them: plugins/api/ngsiv2.so,
# plugins/db/currentState/mongoc.so, plugins/troe/temporal/none.so. Each start: 1 000 entities, 5 attributes of 3
# metadata each (created with one /v2/op/update append per 100), then three consecutive 10 s wrk windows of
#
#   v2   PATCH /v2/entities/{id}/attrs           two attributes, new values: their metadata kept (NGSIv2)
#   ld   PATCH /ngsi-ld/v1/entities/{id}/attrs   the same two, replaced whole (NGSI-LD): the control
#
# 32 connections, a random entity a request; then the documents' size (average, largest) and the broker's RSS. Starts
# in A B B A order, per scenario (a start differs from the next by up to 6 %). The broker on 4 physical cores, wrk on 4
# others; MongoDB as it runs (PERF_MONGO_PORT, default 27017; database perf<A|B><scenario>, dropped at each start).
#
# Needs: wrk, mongosh, curl, taskset.
#
set -u
[ $# -eq 2 ] || { echo "usage: $0 <dirA> <dirB>" >&2; exit 1; }
declare -A DIR=([A]=$(cd "$1" && pwd) [B]=$(cd "$2" && pwd))
PORT=${PERF_PORT:-4040}
MP=${PERF_MONGO_PORT:-27017}
S=$(mktemp -d)
trap '\rm -rf "$S"' EXIT

mapfile -t phys < <(for d in /sys/devices/system/cpu/cpu[0-9]*; do id=${d##*/cpu}; sib=$(cut -d, -f1 < "$d/topology/thread_siblings_list"); [ "$sib" = "$id" ] && echo "$id"; done | sort -n)
bc=$(IFS=,; echo "${phys[*]:0:4}"); wc=$(IFS=,; echo "${phys[*]:4:4}")

for sc in v2 ld; do
  if [ $sc = v2 ]; then path="/v2/entities/urn:ngsi-ld:R:\" .. id .. \"/attrs"; t=Number; else path="/ngsi-ld/v1/entities/urn:ngsi-ld:R:\" .. id .. \"/attrs"; t=Property; fi
  cat > "$S/$sc.lua" <<EOF
local n = 0
request = function()
  n = n + 1
  local id = math.random(0, 999)
  local body = '{"a1":{"type":"$t","value":' .. n .. '},"a2":{"type":"$t","value":' .. (n % 97) .. '}}'
  return wrk.format("PATCH", "$path", {["Content-Type"] = "application/json"}, body)
end
EOF
done

md='"metadata":{"unitCode":{"type":"Text","value":"CEL"},"accuracy":{"type":"Number","value":0.5},"source":{"type":"Text","value":"sensor"}}'

start() {   # start <variant> <scenario>
  local v=$1 sc=$2 db=perf$1$2 bp b n a attrs ents out w r sz rss
  mongosh --port "$MP" --quiet --eval "db.getSiblingDB('$db').dropDatabase()" > /dev/null
  SEAMWARE_PLUGIN_DIR=${DIR[$v]}/plugins taskset -c "$bc" "${DIR[$v]}/coraine" --port "$PORT" --corPort 0 --database mongoc \
    --dbPort "$MP" --dbName "$db" --apiPlugins ngsiv2 > "$S/broker.log" 2>&1 &
  bp=$!
  for _ in $(seq 100); do curl -s -o /dev/null "localhost:$PORT/version" && break; sleep 0.1; done
  for b in $(seq 0 9); do
    ents=""
    for n in $(seq $((b * 100)) $((b * 100 + 99))); do
      attrs=""; for a in 1 2 3 4 5; do attrs="$attrs${attrs:+,}\"a$a\":{\"type\":\"Number\",\"value\":$a,$md}"; done
      ents="$ents${ents:+,}{\"id\":\"urn:ngsi-ld:R:$n\",\"type\":\"R\",$attrs}"
    done
    curl -s -o /dev/null "localhost:$PORT/v2/op/update" -H 'Content-Type: application/json' -d "{\"actionType\":\"append\",\"entities\":[$ents]}"
  done
  out="$v $sc"
  for w in 1 2 3; do
    r=$(taskset -c "$wc" wrk -t4 -c32 -d10s -s "$S/$sc.lua" "http://localhost:$PORT" 2>&1 | awk '/Requests\/sec/ {print int($2)} /Non-2xx/ {print "non-2xx:" $NF}' | tr '\n' ' ')
    out="$out | window $w: $r"
  done
  sz=$(mongosh --port "$MP" --quiet --eval "const r = db.getSiblingDB('$db').entities.aggregate([{\$group: {_id: null, avg: {\$avg: {\$bsonSize: '\$\$ROOT'}}, max: {\$max: {\$bsonSize: '\$\$ROOT'}}}}]).next(); print(Math.round(r.avg), r.max)")
  rss=$(awk '/VmRSS/ {print $2}' "/proc/$bp/status")
  echo "$out| documents avg/max $sz B | RSS $rss kB"
  kill "$bp"; wait "$bp" 2> /dev/null
}

for sc in v2 ld; do
  for v in A B B A; do start $v $sc; done
done
