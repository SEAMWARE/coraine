#!/usr/bin/env bash
#
# splitNotifyPerf.sh - what split entities cost a distributed subscription, per notification (doc/performance.md)
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
#   test/perf/splitNotifyPerf.sh
#
# Three brokers on corDB (CB, CP1, CP2) and a receiver (corTestClient --discard). The entity urn:R1 in parts:
# temperature on CP1, humidity on CP2, floor on CB. Two subscriptions on CB, fanned out to CP1 and CP2:
#
#   split      splitEntities true, q temperature>20;floor==3
#   no split   splitEntities false, no q (its subordinates would carry a q a part cannot match)
#
# wrk POSTs CP2's notification of humidity - what CP2 sends for the subordinate - straight to CB's
# /ngsi-ld/ex/v1/notifications/<sub>: CB's whole cost of one notification, and nothing of CP2's. Split: the
# local part, a GET to CP1, the merge, the q, the notification rendered as the subscription's own, the POST to
# the receiver. No split: the notification compacted and POSTed to the receiver.
#
# CB on PERF_BROKER_CORES physical cores (default 1); CP1, the receiver and wrk on the others.
#
# Env: PERF_DURATION (10s) PERF_REPEATS (3) PERF_CONCURRENCY ("1 16") PERF_PORT (4040: CB; CP1, CP2 and the
#      receiver the next three)
#
set -u
PORT=${PERF_PORT:-4040}
CP1=$((PORT + 1))
CP2=$((PORT + 2))
RCV=$((PORT + 3))
DURATION=${PERF_DURATION:-10s}
REPEATS=${PERF_REPEATS:-3}
CONCURRENCY=${PERF_CONCURRENCY:-1 16}
CORES=${PERF_BROKER_CORES:-1}
SCRIPTDIR=$(cd "$(dirname "$0")" && pwd)
WORK=${PERF_WORK:-/tmp/splitNotifyPerf.$$}

if pgrep -x chrome >/dev/null || pgrep -x chromium >/dev/null; then echo "Chrome is running - no perf"; exit 1; fi

# one logical CPU per physical core, from sysfs
mapfile -t phys < <(for d in /sys/devices/system/cpu/cpu[0-9]*; do id=${d##*/cpu}; sib=$(cut -d, -f1 < "$d/topology/thread_siblings_list"); [ "$sib" = "$id" ] && echo "$id"; done | sort -n)
brokerCpus=$(IFS=,; echo "${phys[*]:0:CORES}")
otherCpus=$(IFS=,; echo "${phys[*]:CORES}")

pids=()
stopAll() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; wait "$p" 2>/dev/null; done; pids=(); }
trap stopAll EXIT

mkdir -p "$WORK"/cb "$WORK"/cp1 "$WORK"/cp2

taskset -c "$otherCpus" corTestClient --port "$RCV" --foreground --discard --status 201 --traceLevels "" > "$WORK"/rcv.log 2>&1 &
pids+=($!)
taskset -c "$otherCpus" coraine --database corDB --dbDir "$WORK"/cp1 --distributed --port "$CP1" > "$WORK"/cp1.log 2>&1 &
pids+=($!)
taskset -c "$otherCpus" coraine --database corDB --dbDir "$WORK"/cp2 --distributed --port "$CP2" > "$WORK"/cp2.log 2>&1 &
pids+=($!)
taskset -c "$brokerCpus" coraine --database corDB --dbDir "$WORK"/cb --distributed --port "$PORT" --httpEndpoint "http://localhost:$PORT" > "$WORK"/cb.log 2>&1 &
pids+=($!)

for p in "$PORT" "$CP1" "$CP2" "$RCV"
do
  for _ in $(seq 50); do curl -s -o /dev/null "localhost:$p/ngsi-ld/v1/types" && break; curl -s -o /dev/null "localhost:$p/count" && break; sleep 0.1; done
done

post() { curl -s -o /dev/null -w '%{http_code} ' "localhost:$1$2" -H 'Content-Type: application/json' -d "$3"; }

post "$CP1" /ngsi-ld/v1/entities '{"id":"urn:R1","type":"Room","temperature":{"type":"Property","value":25}}'
post "$CP2" /ngsi-ld/v1/entities '{"id":"urn:R1","type":"Room","humidity":{"type":"Property","value":60}}'
post "$PORT" /ngsi-ld/v1/entities '{"id":"urn:R1","type":"Room","floor":{"type":"Property","value":3}}'

for cp in "$CP1" "$CP2"
do
  post "$PORT" /ngsi-ld/v1/csourceRegistrations '{"id":"urn:CSR:'$cp'","type":"ContextSourceRegistration","endpoint":"http://localhost:'$cp'","mode":"inclusive","operations":["retrieveEntity","queryEntity","createSubscription","updateSubscription","deleteSubscription"],"information":[{"entities":[{"type":"Room"}]}]}'
done

post "$PORT" /ngsi-ld/v1/subscriptions '{"id":"urn:Split","type":"Subscription","entities":[{"type":"Room"}],"q":"temperature>20;floor==3","splitEntities":true,"notification":{"endpoint":{"uri":"http://localhost:'$RCV'/split"}}}'
post "$PORT" /ngsi-ld/v1/subscriptions '{"id":"urn:NoSplit","type":"Subscription","entities":[{"type":"Room"}],"splitEntities":false,"notification":{"endpoint":{"uri":"http://localhost:'$RCV'/nosplit"}}}'
echo

#
# The subordinates' ids on CP2 - the subscriptionId CP2 notifies with
#
subs=$(curl -s "localhost:$CP2/ngsi-ld/v1/subscriptions")
splitRemote=$(echo "$subs" | grep -o '"id":"urn:Split:[0-9]*"' | cut -d'"' -f4)
noSplitRemote=$(echo "$subs" | grep -o '"id":"urn:NoSplit:[0-9]*"' | cut -d'"' -f4)

if [ -z "$splitRemote" ] || [ -z "$noSplitRemote" ]; then echo "no subordinates on CP2: $subs"; exit 1; fi

body() {
  # what CP2 notifies: normalized, with sysAttrs for the split one (its subordinate asks for them)
  echo '{"id":"urn:ngsi-ld:Notification:1","type":"Notification","subscriptionId":"'$1'","notifiedAt":"2026-12-11T20:00:00.000Z","data":[{"id":"urn:R1","type":"Room","humidity":{"type":"Property","value":40,"createdAt":"2026-12-11T20:00:00.000Z","modifiedAt":"2026-12-11T20:00:00.000Z"}}]}'
}

body "$splitRemote"   > "$WORK"/split.json
body "$noSplitRemote" > "$WORK"/nosplit.json

cat > "$WORK"/post.lua <<EOF
wrk.method = "POST"
wrk.headers["Content-Type"] = "application/json"
local f = io.open(os.getenv("BODY_FILE"), "r")
wrk.body = f:read("*a")
f:close()
EOF
cat "$SCRIPTDIR"/latency.lua >> "$WORK"/post.lua

printf "%-9s %5s %12s %10s %10s %10s\n" case conns "req/s" "p50 us" "p95 us" "p99 us"
for c in $CONCURRENCY
do
  for r in $(seq "$REPEATS")
  do
    for case in nosplit split
    do
      sub=urn:NoSplit
      [ $case == split ] && sub=urn:Split
      out=$(BODY_FILE="$WORK"/$case.json taskset -c "$otherCpus" wrk -t1 -c"$c" -d"$DURATION" -s "$WORK"/post.lua "http://localhost:$PORT/ngsi-ld/ex/v1/notifications/$sub")
      rps=$(echo "$out" | awk '/Requests\/sec/ {print $2}')
      read -r p50 p95 p99 < <(echo "$out" | awk '/^PCTL/ {print $2, $3, $4}')
      non2xx=$(echo "$out" | awk '/Non-2xx/ {print $NF}')
      printf "%-9s %5s %12s %10s %10s %10s %s\n" $case "$c" "$rps" "$p50" "$p95" "$p99" "${non2xx:+non-2xx $non2xx}"
    done
  done
done

echo "receiver: $(curl -s localhost:$RCV/count) notifications"
\rm -rf "$WORK"
