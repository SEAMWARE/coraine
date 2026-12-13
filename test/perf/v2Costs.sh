#!/usr/bin/env bash
#
# v2Costs.sh - where an NGSIv2 request's time goes, Orion against coraine (doc/performance.md, "Why Orion is slower")
#
# Orion 4.3.0 with -reqMutexPolicy all, the same with none, and coraine-mongo, one after the other on one MongoDB 9.0
# (a one-member replica set), the stack on 5 cores and wrk on the others - as v2Compare.sh. Each point is 10 s of wrk;
# around it the script reads the CPU time the broker's and MongoDB's containers used (their cgroup's cpu.stat) and
# MongoDB's operation counters (serverStatus().opcounters), and prints them per request:
#
#   byId    GET /v2/entities/urn:ngsi-ld:Room:R500          16 connections
#   patch   PATCH /v2/entities/<id>/attrs, every value new  16 connections
#   subs10  patch with 10 subscriptions matching every update, to 4 receivers (corTestClient --discard), on Orion
#           (-reqMutexPolicy all, notification mode transient) and coraine-mongo - also the TCP connections the host
#           opened during the point (/proc/net/snmp ActiveOpens), against the notifications received
#
# Usage: test/perf/v2Costs.sh   (needs docker, mongosh, wrk, the coraine:perf-v2 image of v2Compare.sh, corTestClient)
# Ports: MongoDB 27091, the brokers 4081-4084, the receivers 4090-4093.
#
set -u
cd "$(dirname "$0")/../.."
S=$(mktemp -d)
MP=27091
RCV=${RECEIVER:-../corLibs/bin/corTestClient}
mapfile -t phys < <(for d in /sys/devices/system/cpu/cpu[0-9]*; do id=${d##*/cpu}; sib=$(cut -d, -f1 < "$d/topology/thread_siblings_list"); [ "$sib" = "$id" ] && echo "$id"; done | sort -n)
bc=$(IFS=,; echo "${phys[*]:0:5}"); oc=$(IFS=,; echo "${phys[*]:5}")
cs=(); pids=()
cleanup() { for c in "${cs[@]}"; do docker rm -f "$c" > /dev/null 2>&1; done; for p in "${pids[@]}"; do kill "$p" 2> /dev/null; done; }
trap 'cleanup; rm -rf "$S"' EXIT
cpu() { awk '/usage_usec/ {print $2}' /sys/fs/cgroup/system.slice/docker-$(docker inspect -f '{{.Id}}' "$1").scope/cpu.stat; }
ops() { mongosh --port $MP --quiet --eval 'const o = db.serverStatus().opcounters; print(Number(o.query), Number(o.getmore), Number(o.command), Number(o.update), Number(o.insert))'; }

docker rm -f why-mongo why-orion why-orionnm why-cmongo > /dev/null 2>&1
docker run -d --name why-mongo --network host --cpuset-cpus "$bc" "${MONGO_IMAGE:-mongo:9.0}" --replSet rs0 --port $MP --bind_ip 127.0.0.1 > /dev/null; cs+=(why-mongo)
for _ in $(seq 100); do mongosh --port $MP --quiet --eval 1 > /dev/null 2>&1 && break; sleep 0.2; done
mongosh --port $MP --quiet --eval 'rs.initiate({_id: "rs0", members: [{_id: 0, host: "127.0.0.1:'$MP'"}]})' > /dev/null
for _ in $(seq 100); do [ "$(mongosh --port $MP --quiet --eval 'db.hello().isWritablePrimary')" = true ] && break; sleep 0.2; done
for db in why-o why-onm; do mongosh --port $MP --quiet --eval 'const e = db.getSiblingDB("'$db'").entities; e.createIndex({ "_id.id": 1 }); e.createIndex({ "_id.type": 1, creDate: 1, "_id.id": 1 }); e.createIndex({ creDate: 1, "_id.id": 1 });' > /dev/null; done

declare -A PORT=([orion]=4081 [orion-nomutex]=4082 [coraine-mongo]=4083) CT=([orion]=why-orion [orion-nomutex]=why-orionnm [coraine-mongo]=why-cmongo)
U="mongodb://127.0.0.1:$MP/?directConnection=true"
docker run -d --name why-orion --network host --cpuset-cpus "$bc" "${ORION_IMAGE:-telefonicaiot/fiware-orion:4.3.0}" -port 4081 -dbURI "$U" -db why-o -logLevel ERROR > /dev/null; cs+=(why-orion)
docker run -d --name why-orionnm --network host --cpuset-cpus "$bc" "${ORION_IMAGE:-telefonicaiot/fiware-orion:4.3.0}" -port 4082 -dbURI "$U" -db why-onm -logLevel ERROR -reqMutexPolicy none > /dev/null; cs+=(why-orionnm)
docker run -d --name why-cmongo --network host --cpuset-cpus "$bc" "${CORAINE_IMAGE:-coraine:perf-v2}" --port 4083 --corPort 4084 --database mongoc --dbHost 127.0.0.1 --dbPort $MP --dbName why-c --troe none --apiPlugins ngsiv2 --httpLoops 5 > /dev/null; cs+=(why-cmongo)
for t in orion orion-nomutex coraine-mongo; do for _ in $(seq 100); do curl -s -o /dev/null localhost:${PORT[$t]}/version && break; sleep 0.1; done; done

# 1000 Rooms each
for t in orion orion-nomutex coraine-mongo; do
  for b in $(seq 0 9); do
    body=""; for n in $(seq $((b * 100)) $((b * 100 + 99))); do
      if [ "$t" = coraine-mongo ]; then e="{\"id\":\"urn:ngsi-ld:Room:R$n\",\"type\":\"Room\",\"temperature\":{\"type\":\"Property\",\"value\":$((n % 100))},\"humidity\":{\"type\":\"Property\",\"value\":50},\"name\":{\"type\":\"Property\",\"value\":\"Room $n\"}}"
      else e="{\"id\":\"urn:ngsi-ld:Room:R$n\",\"type\":\"Room\",\"temperature\":{\"type\":\"Number\",\"value\":$((n % 100))},\"humidity\":{\"type\":\"Number\",\"value\":50},\"name\":{\"type\":\"Text\",\"value\":\"Room $n\"}}"; fi
      body="$body${body:+,}$e"; done
    if [ "$t" = coraine-mongo ]; then curl -s -o /dev/null localhost:${PORT[$t]}/ngsi-ld/v1/entityOperations/create -H 'Content-Type: application/json' -d "[$body]"
    else curl -s -o /dev/null localhost:${PORT[$t]}/v2/op/update -H 'Content-Type: application/json' -d "{\"actionType\":\"append\",\"entities\":[$body]}"; fi
  done
done

cat > $S/why-get.lua <<'EOF'
request = function() return wrk.format("GET", "/v2/entities/urn:ngsi-ld:Room:R500") end
EOF
cat > $S/why-patch.lua <<'EOF'
local threads, n = 0, 0
tid = 0
function setup(thread) thread:set("tid", threads); threads = threads + 1 end
function init(args) n = tid * 7919 end
local json = { ["Content-Type"] = "application/json" }
request = function() n = n + 1
  return wrk.format("PATCH", "/v2/entities/urn:ngsi-ld:Room:R" .. (n % 1000) .. "/attrs", json, '{"temperature":{"value":' .. ((tid + 1) * 10000000000 + n) .. ',"type":"Number"}}') end
EOF

point() {   # point <target> <case> <lua> <conns>
  local t=$1 c=$2 lua=$3 conns=$4 b0 m0 o0 b1 m1 o1 req
  b0=$(cpu ${CT[$t]}); m0=$(cpu why-mongo); o0=$(ops)
  taskset -c "$oc" wrk -t4 -c$conns -d10s --latency -s $S/$lua http://localhost:${PORT[$t]}/ > $S/why.wrk 2>&1
  b1=$(cpu ${CT[$t]}); m1=$(cpu why-mongo); o1=$(ops)
  req=$(awk '/requests in/ {print $1}' $S/why.wrk)
  [ -n "$req" ] || { echo "$t $c: wrk gave no count:"; cat $S/why.wrk; return; }
  python3 - "$t" "$c" "$conns" "$req" "$b0" "$b1" "$m0" "$m1" "$o0" "$o1" "$(awk '/Non-2xx/ {print $NF}' $S/why.wrk)" "$(awk '$1 == "50%" {print $2}' $S/why.wrk)" <<'PY'
import sys
t, c, conns, req, b0, b1, m0, m1, o0, o1, non2xx, p50 = sys.argv[1:]
req = int(req); o0 = list(map(int, o0.split())); o1 = list(map(int, o1.split()))
d = [(b - a) / req for a, b in zip(o0, o1)]
print("%-14s %-7s conns %3s  req/s %8.0f  p50 %-8s  broker CPU %6.1f us/req (%4.2f cores)  mongo CPU %6.1f us/req (%4.2f cores)  mongo ops/req query %.2f getmore %.2f command %.2f update %.2f insert %.2f  non2xx %s" % (
    t, c, conns, req / 10, p50, (int(b1) - int(b0)) / req, (int(b1) - int(b0)) / 1e7, (int(m1) - int(m0)) / req, (int(m1) - int(m0)) / 1e7, *d, non2xx or 0))
PY
}

for conns in 16; do
  for t in orion orion-nomutex coraine-mongo; do point $t byId why-get.lua $conns; done
  for t in orion orion-nomutex coraine-mongo; do point $t patch why-patch.lua $conns; done
done

# 10 subscriptions to 4 receivers, on orion and coraine-mongo; new connections a notification
for k in 0 1 2 3; do taskset -c "$oc" $RCV --port $((4090 + k)) --discard --traceLevels "" --foreground > /dev/null 2>&1 & pids+=($!); done
sleep 0.5
for t in orion coraine-mongo; do
  for i in $(seq 0 9); do
    curl -s -o /dev/null localhost:${PORT[$t]}/v2/subscriptions -H 'Content-Type: application/json' -d '{"subject":{"entities":[{"idPattern":".*","type":"Room"}],"condition":{"attrs":["temperature"]}},"notification":{"http":{"url":"http://localhost:'$((4090 + i % 4))'/notify"},"attrs":["temperature"]}}'
  done
  sleep 1
  tw0=$(ss -Htan state time-wait '( dport >= :4090 and dport <= :4093 )' | wc -l)
  est0=$(awk '/^Tcp:/ && $2 ~ /^[0-9]+$/ {print $7}' /proc/net/snmp)   # ActiveOpens
  point $t subs10 why-patch.lua 16
  est1=$(awk '/^Tcp:/ && $2 ~ /^[0-9]+$/ {print $7}' /proc/net/snmp)
  tw1=$(ss -Htan state time-wait '( dport >= :4090 and dport <= :4093 )' | wc -l)
  echo "  $t subs10: TCP connections opened on the host during the point $((est1 - est0)), TIME-WAIT to the receivers $tw0 -> $tw1, notifications received $(for k in 0 1 2 3; do curl -s localhost:$((4090 + k))/count; echo; done | paste -sd+ | bc)"
  for k in 0 1 2 3; do curl -s -o /dev/null -X DELETE localhost:$((4090 + k))/dump 2> /dev/null; done
  curl -s "localhost:${PORT[$t]}/v2/subscriptions?limit=50" | python3 -c 'import sys,json; [print(s["id"]) for s in json.load(sys.stdin)]' | while read -r id; do curl -s -o /dev/null -X DELETE "localhost:${PORT[$t]}/v2/subscriptions/$id"; done
done
docker exec why-orion sh -c 'ls /proc/1/task | wc -l' 2> /dev/null | sed 's/^/  orion threads now: /'
