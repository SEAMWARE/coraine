#!/usr/bin/env bash
#
# perfRun.sh - measure a few fixed request shapes and print one JSON object.
#
# Fixed on purpose: the point is comparability across runs, not coverage. Change a
# scenario and the history before it becomes meaningless, so add scenarios rather
# than editing them.
#
# RELEASE builds only. A debug broker measures the debug broker.
#
# Usage:  perfRun.sh <db> [port]
#   db:   mongoc | corDB
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
set -euo pipefail

DB=${1:?usage: perfRun.sh <mongoc|corDB|ramDB> [port]}
PORT=${2:-1029}
#
# PERF_LOAD_PORT - where every request goes (wrk, the fixture, the probes): a gateway in front of the broker
# (gatewayCompare.sh: APISIX on its own port, the broker behind it on $PORT). Unset: the broker's own port
#
LOAD_PORT=${PERF_LOAD_PORT:-$PORT}
HOST=${COR_MONGO_HOST:-localhost}
#
# PERF_MONGO_PORT - a MongoDB on a port of its own (a container pinned with the broker, say): the
# broker's --dbPort and the drop between repeats both go there
#
MONGO_PORT=${PERF_MONGO_PORT:-}
ENTITIES=${PERF_ENTITIES:-100}
SCRIPTDIR=$(cd "$(dirname "$0")" && pwd)
DURATION=${PERF_DURATION:-5s}
THREADS=${PERF_THREADS:-8}
REPEATS=${PERF_REPEATS:-3}
#
# Extra broker arguments. The reason this exists: the broker's own defaults move
# (--httpLoops became core-dependent), and a measurement that inherits a default
# is a measurement of whatever the default was that week. A documented number
# names its flags.
#
BROKER_ARGS=${PERF_BROKER_ARGS:-}
#
# PERF_AUTH - an access token: every request of the run (wrk's and the fixture's) carries it as
# "Authorization: Bearer <token>", for a broker started with an auth plugin (PERF_BROKER_ARGS
# --auth ...). Unset: no header - the run is the one it always was. A token the broker refuses is a 401,
# and wrkRun stops the run on the first one.
#
AUTH=${PERF_AUTH:-}
authH=()
[ -n "$AUTH" ] && authH=( -H "Authorization: Bearer $AUTH" )
#
# PERF_BROKER_CORES - pin the broker to this many PHYSICAL cores and the load
# generator to cores the broker was never given. Unset: no pinning at all, which
# is what the nightly wants (it compares runs of itself on the same runner).
#
# Set it to 1 and the run answers "per core", which is the number worth
# publishing: a throughput figure without a core count beside it says more about
# the machine than about the broker.
#
# SMT is the trap, and not a hypothetical - it cost a whole afternoon in
# coreScale.sh, where the load generator landed on the SIBLINGS of the broker's
# own cores and the scaling curve turned DOWN at the top, which reads exactly
# like a broker that fails to scale. So one logical CPU per physical core, read
# from sysfs rather than assumed.
#
BROKER_CORES=${PERF_BROKER_CORES:-}
#
# PERF_RESERVED_CORES - with PERF_BROKER_CORES: this many physical cores after the broker's are given to
# neither the broker nor the load - a gateway's (gatewayCompare.sh). Every configuration of a comparison
# reserves the same, so that the load generator is the same in each.
#
# It moves the load, and on a CPU of two dies that alone is 25 - 30 % on a cheap request: 7 of 16 cores reserved puts wrk
# on the other die, where every request crosses between them. Two runs compare only with the same broker_cpus and
# load_cpus - both are in the result (doc/performance.md, "The load generator is on the same machine").
#
RESERVED_CORES=${PERF_RESERVED_CORES:-0}
#
# PERF_BROKER_FIRST_CPU - with PERF_BROKER_CORES: the CPU the broker's cores start at (default: the first one, CPU 0).
# The reserved cores follow the broker's, and the load gets all others, those before it included. For a load that comes
# over a network card (PERF_LOAD_SSH): the card's interrupts land on one CPU (/proc/interrupts,
# /proc/irq/<n>/effective_affinity_list), and a broker on that one shares it with them.
#
BROKER_FIRST_CPU=${PERF_BROKER_FIRST_CPU:-}
if [ -n "$BROKER_FIRST_CPU" ] && [ -z "$BROKER_CORES" ]; then
  echo "perfRun.sh: PERF_BROKER_FIRST_CPU needs PERF_BROKER_CORES" >&2
  exit 1
fi
#
# PERF_LOAD_SSH - user@host: wrk runs on that machine, over ssh (a key, no password prompt), not beside the broker.
# PERF_LOAD_HOST - this machine's address as seen from there: where that wrk sends its requests. One needs the other.
# The other machine needs wrk; the Lua scripts are copied to a directory of its own there, removed at the end. The
# fixture, the subscriptions and the notification receiver stay on this machine, over the loopback.
#
# The other machine or the network can be the limit instead of the broker: PERF_CPU_LOG says how busy the broker was.
#
LOAD_SSH=${PERF_LOAD_SSH:-}
LOAD_HOST=${PERF_LOAD_HOST:-}
if [ -n "$LOAD_SSH" ] && [ -z "$LOAD_HOST" ]; then missing=PERF_LOAD_HOST; elif [ -z "$LOAD_SSH" ] && [ -n "$LOAD_HOST" ]; then missing=PERF_LOAD_SSH; else missing=""; fi
if [ -n "$missing" ]; then
  echo "perfRun.sh: PERF_LOAD_SSH and PERF_LOAD_HOST go together - $missing is not set" >&2
  exit 1
fi
brokerPin=() ; loadPin=()
brokerCpus="" ; loadCpus=""               # for the result: "" - not pinned
if [ -n "$BROKER_CORES" ]; then
  mapfile -t physCpus < <(
    for d in /sys/devices/system/cpu/cpu[0-9]*; do
      id=${d##*/cpu}
      sib=$(cut -d, -f1 < "$d/topology/thread_siblings_list" 2>/dev/null || echo "$id")
      [ "$sib" = "$id" ] && echo "$id"
    done | sort -n
  )
  physical=${#physCpus[@]}
  if [ -n "$BROKER_FIRST_CPU" ]; then
    first=-1
    for i in "${!physCpus[@]}"; do [ "${physCpus[i]}" = "$BROKER_FIRST_CPU" ] && first=$i; done
    [ "$first" -ge 0 ] || { echo "perfRun.sh: PERF_BROKER_FIRST_CPU=$BROKER_FIRST_CPU is not the first CPU of a physical core (${physCpus[*]})" >&2; exit 1; }
    physCpus=( "${physCpus[@]:first}" "${physCpus[@]:0:first}" )
  fi
  if [ $((BROKER_CORES + RESERVED_CORES)) -ge "$physical" ]; then
    echo "perfRun.sh: PERF_BROKER_CORES=$BROKER_CORES leaves nothing to drive the load ($physical physical cores)" >&2
    exit 1
  fi
  #
  # The load generator gets every physical core the broker did not get. It runs
  # on this same machine and competes for cache and memory bandwidth either way,
  # so the broker is if anything understated - never flattered.
  #
  brokerPin=( taskset -c "$(IFS=,; echo "${physCpus[*]:0:BROKER_CORES}")" )
  loadPin=(   taskset -c "$(IFS=,; echo "${physCpus[*]:BROKER_CORES+RESERVED_CORES}")" )
  brokerCpus=${brokerPin[2]} ; loadCpus=${loadPin[2]}
  if [ -n "$LOAD_SSH" ]; then
    echo "perfRun.sh: broker on ${brokerPin[2]}, load generator on $LOAD_SSH, notification receiver on ${loadPin[2]}" >&2
  else
    echo "perfRun.sh: broker on ${brokerPin[2]}, load generator on ${loadPin[2]}" >&2
  fi
  [ "$RESERVED_CORES" = 0 ] || echo "perfRun.sh: reserved: $(IFS=,; echo "${physCpus[*]:BROKER_CORES:RESERVED_CORES}")" >&2
fi

[ -z "$LOAD_SSH" ] || loadCpus="another machine"

case "$DB" in
  mongoc) dbArgs="--database mongoc --dbHost $HOST --dbName corperf${MONGO_PORT:+ --dbPort $MONGO_PORT}" ;;
  corDB)  dbArgs="--database corDB" ;;
  ramDB)  dbArgs="--database ramDB" ;;   # corDB in RAM only
  other)  dbArgs="" ;;   # PERF_BROKER_CMD supplies everything
  *)      echo "perfRun.sh: unknown db '$DB'" >&2; exit 1 ;;
esac

#
# PERF_BROKER_CMD - the command that starts the broker to be measured.
#
# The binary is not hardcoded any more so that a COMPARISON can use this exact
# script for both sides. Comparing two brokers with two scripts compares the
# scripts as much as the brokers: same fixture, same URLs, same wrk arguments,
# same median of the same number of repeats, same core pinning, and the only
# thing that differs is which process is listening. Anything less is an
# anecdote.
#
# It must run in the FOREGROUND. A broker that daemonises hands back a pid that
# exits immediately, and then nothing here can stop it: stopBroker kills a pid
# already gone, the port stays held, and the next run measures a broker nobody
# started. coraine runs in the foreground by default; Orion-LD needs -fg.
#
#
# PERF_DB_DIR - a persistent corDB (--dbDir) in this directory, EMPTIED at every reset. A reset
# restarts the broker to start from an empty store, and a persistent store comes back from its
# files - the fixture then got 409 for every entity it creates.
#
# corDB is always on disk (--dbDir defaults to /var/lib/coraine/db - a store perfRun.sh would empty). Without
# PERF_DB_DIR, perfRun.sh corDB gives the broker a directory of its own under ${TMPDIR:-/tmp}, removed at
# the end. A PERF_DB_DIR goes outside $HOME or below a .trackerignore (doc/performance.md, the file
# indexer). corDB in RAM is ramDB. mongoc has no --dbDir: there PERF_DB_DIR counts only with --troe corDB
# (PERF_TROE), so one environment serves a run of each database.
#
DB_DIR=${PERF_DB_DIR:-}
[ "$DB" = mongoc ] && [ "${PERF_TROE:-none}" != corDB ] && DB_DIR=""
OWN_DB_DIR=""
if [ "$DB" = corDB ] && [ -z "$DB_DIR" ] && [ -z "${PERF_BROKER_CMD:-}" ]; then
  OWN_DB_DIR=$(mktemp -d "${TMPDIR:-/tmp}/perfRun-corDB.XXXXXX")
  DB_DIR="$OWN_DB_DIR/db"
fi
[ -n "$DB_DIR" ] && BROKER_ARGS="$BROKER_ARGS --dbDir $DB_DIR"

#
# A desktop's file indexer (GNOME's localsearch, tracker-miner-fs before it) reads every new file in
# the directories it watches - all of $HOME by default - and a corDB snapshot is a new file every
# 64 MiB of log: read on the broker's cores while it is measured. It skips a directory holding
# .trackerignore, .git, .hg or .nomedia, and everything below it. The --dbDir itself takes no file
# of a stranger (corDB counts it as data): the marker goes in a directory above it.
#
indexerWatches() {
  pgrep -x localsearch-3 > /dev/null || pgrep -x localsearch > /dev/null || pgrep -x tracker-miner-f > /dev/null || return 1
  local d
  d=$(realpath -m "$1")
  case "$d" in "$HOME"/*) ;; *) return 1 ;; esac
  while [ "$d" != "$HOME" ] && [ "$d" != / ]; do
    for m in .trackerignore .git .hg .nomedia; do [ -e "$d/$m" ] && return 1; done
    d=$(dirname "$d")
  done
  return 0
}

if [ -n "$DB_DIR" ] && indexerWatches "$DB_DIR"; then
  echo "perfRun.sh: WARNING: the file indexer watches PERF_DB_DIR ($DB_DIR) - it reads every corDB snapshot on the" \
       "broker's cores (batch update -25 %, p99 x3.9). Put a .trackerignore in a directory above it." >&2
fi

#
# PERF_TROE - the temporal store (default none: current state only). corDB: history in the corDB
# store itself (needs PERF_DB corDB - the db argument).
#
TROE=${PERF_TROE:-none}

BROKER_CMD=${PERF_BROKER_CMD:-coraine --port $PORT $dbArgs --troe $TROE $BROKER_ARGS}

#
# {CPUS} in PERF_BROKER_CMD - the command pins the broker ITSELF, to the CPUs PERF_BROKER_CORES chose.
#
# For a broker in a container: `taskset -c ... docker run ...` pins the docker CLIENT, and the
# container runs wherever the daemon puts it - so the "pinned" run was not, and the load generator
# fought the broker for the same CPUs. It cost the container ~40% on large query responses on a
# 32-thread laptop (2026-09-30) - against ~11% with both pinned. So a container gets
# `--cpuset-cpus {CPUS}`, and perfRun's own taskset steps aside.
#
if [[ "$BROKER_CMD" == *"{CPUS}"* ]]; then
  [ -n "$BROKER_CORES" ] || { echo "perfRun.sh: PERF_BROKER_CMD has {CPUS} but PERF_BROKER_CORES is not set" >&2; exit 1; }
  BROKER_CMD=${BROKER_CMD//\{CPUS\}/${brokerPin[2]}}
  brokerPin=()
fi

[ -n "$LOAD_SSH" ] || command -v wrk >/dev/null || { echo "perfRun.sh: wrk is not installed" >&2; exit 1; }

#
# The notification receiver of the PATCH-with-subscriptions scenarios: corTestClient of the corLibs
# beside this checkout, else the one on the PATH. Looked for here, before any measuring - a missing one
# found at those scenarios ended the run 11 minutes in, and with nothing printed (set -e and a failed
# cd inside the assignment).
#
if [ -n "${PERF_RECEIVER:-}" ]; then
  RECEIVER=$PERF_RECEIVER
elif [ -x "$SCRIPTDIR/../../../corLibs/bin/corTestClient" ]; then
  RECEIVER=$SCRIPTDIR/../../../corLibs/bin/corTestClient
else
  RECEIVER=$(command -v corTestClient || true)
fi
[ -n "$RECEIVER" ] && [ -x "$RECEIVER" ] || { echo "perfRun.sh: no notification receiver (corTestClient) at '$RECEIVER' - set PERF_RECEIVER" >&2; exit 1; }

#
# The caller measures one database after another on the SAME port, and a broker
# does not release its port the instant it is signalled: SIGTERM starts a
# shutdown that closes the store and the database connection first. The nightly
# runs corDB and then mongoc, and the second broker reached MHD_start_daemon
# while the first still held the port:
#
#   corRestInit: MHD_start_daemon failed on port 1029
#
# It exited, the readiness probe below then talked to the DYING first broker,
# and the fixture loop's first POST was reset mid-request - which is curl's exit
# 56, and with `set -e` that is what the whole run exited with. No message: the
# caller reads this script's stdout as the result, so anything printed there is
# swallowed rather than shown.
#
# Both halves of the handover are fixed: this run waits for the port before it
# starts, and gives it back before it exits. Diagnostics go to stderr.
#
portInUse() { (exec 3<>/dev/tcp/127.0.0.1/"$PORT") 2>/dev/null; }

awaitPortFree() {
  local i
  for i in $(seq 1 100); do
    portInUse || return 0
    sleep 0.1
  done
  echo "perfRun.sh: port $PORT is still in use after 10s, held by:" >&2
  ss -ltnp "sport = :$PORT" 2>/dev/null | tail -n +2 >&2 || fuser -n tcp "$PORT" >&2 2>/dev/null || true
  return 1
}

stopBroker() {
  local i
  [ -n "${brokerPid:-}" ] || return 0
  #
  # `|| return 0` used to be here, so a broker that had already exited took the
  # whole teardown with it - including the wait for the port to come back, which
  # is the part the NEXT run depends on.
  #
  kill "$brokerPid" 2>/dev/null || true
  for i in $(seq 1 100); do
    kill -0 "$brokerPid" 2>/dev/null || break
    sleep 0.1
  done
  kill -9 "$brokerPid" 2>/dev/null || true
  awaitPortFree || true
}

startBroker() {
  #
  # A port that is not free is FATAL, and it took a stale broker to notice that
  # it had not been. The sequence, all of it silent:
  #
  #   - something was still listening on $PORT
  #   - this broker could not bind, and exited
  #   - the readiness probe below got its 200 from the STALE broker
  #   - the fixture got 409, because that broker already had these entities
  #   - and at exit, stopBroker killed a pid that was already gone, so the
  #     stale broker outlived the run to do it all again to the next one
  #
  # awaitPortFree said so on stderr and returned 1 the whole time. Nothing
  # looked. The old comment below was right about the danger and guarded the
  # wrong half of it: asking the process is no use if the process is dead and
  # somebody else answers.
  #
  awaitPortFree || exit 1

  # shellcheck disable=SC2086  # BROKER_CMD is a command line, word splitting is the point
  "${brokerPin[@]}" $BROKER_CMD > /tmp/perf-broker.log 2>&1 &
  brokerPid=$!
  local i
  for i in $(seq 1 60); do
    #
    # Ask the process BEFORE the port. A readiness probe that only asks "does
    # something answer on $PORT" passes against a broker this script did not
    # start, and then every number below belongs to the wrong binary.
    #
    kill -0 "$brokerPid" 2>/dev/null \
      || { echo "perfRun.sh: the broker exited during startup" >&2; cat /tmp/perf-broker.log >&2; exit 1; }
    curl "${authH[@]}" -sf "http://localhost:$LOAD_PORT/ngsi-ld/v1/types" > /dev/null && return 0
    sleep 0.5
  done
  echo "perfRun.sh: broker never came up" >&2; cat /tmp/perf-broker.log >&2; exit 1
}

#
# The fixture: five-attribute entities of ~550 bytes, so a limit=20 query returns
# about 11 KB - a realistic page rather than a toy.
#
# Created in batches. One POST per entity is 100 000 sequential round trips for
# the large-store runs, which is minutes of setup per measurement and made the
# big stores something nobody would measure twice - which is how a linear
# retrieve survived in corDB for months. The entities are byte-for-byte the ones
# the loop created, so numbers stay comparable across the change; only the
# transport that puts them there is different.
#
FIXTURE_CHUNK=${PERF_FIXTURE_CHUNK:-500}

entityJson() {
  printf '{"id":"urn:ngsi-ld:Vehicle:%d","type":"Vehicle",
         "brand":{"type":"Property","value":"Mercedes"},
         "speed":{"type":"Property","value":%d,"observedAt":"2026-08-20T10:00:00Z"},
         "location":{"type":"GeoProperty","value":{"type":"Point","coordinates":[13.4,52.5]}},
         "isParked":{"type":"Relationship","object":"urn:ngsi-ld:OffStreetParking:%d"},
         "description":{"type":"Property","value":"a five-attribute vehicle used for throughput measurement, padded to roughly five hundred bytes so the numbers mean something ------------------------------------------------"}}' \
         "$1" "$(( $1 % 120 ))" "$1"
}

fixture() {
  local i from to body first
  for (( from=1; from<=ENTITIES; from+=FIXTURE_CHUNK )); do
    to=$(( from + FIXTURE_CHUNK - 1 ))
    [ "$to" -gt "$ENTITIES" ] && to=$ENTITIES
    body="[" ; first=1
    for (( i=from; i<=to; i++ )); do
      [ "$first" = 1 ] && first=0 || body+=","
      body+=$(entityJson "$i")
    done
    body+="]"
    #
    # 201 with a body listing the ids, or 207 if any of them existed. Anything
    # else and the store is short of what the numbers below will claim it is -
    # and curl exits 0 on a 400, so the status has to be looked at.
    #
    local code
    code=$(curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST \
                "http://localhost:$LOAD_PORT/ngsi-ld/v1/entityOperations/create" \
                -H 'Content-Type: application/json' --data-binary "$body")
    case "$code" in
      201|207) ;;
      *) echo "perfRun.sh: the fixture got HTTP $code creating entities $from-$to" >&2; exit 1 ;;
    esac
  done

  #
  # And then count them. A fixture that half worked is the worst case: every
  # number below is real, reproducible, and about a store nobody described.
  #
  local have
  have=$(curl "${authH[@]}" -s -D - -o /dev/null "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Vehicle&limit=0&count=true" \
         | awk 'BEGIN{IGNORECASE=1} /^NGSILD-Results-Count:/{gsub(/\r/,""); print $2}')
  if [ "${have:-0}" != "$ENTITIES" ]; then
    echo "perfRun.sh: the store holds ${have:-0} entities, not $ENTITIES" >&2
    exit 1
  fi
}

#
# Emptying the store, for the scenarios that fill it.
#
# corDB keeps its entities in RAM, so a restart is the whole of it. mongoc needs
# the database dropped, or the next repeat starts on top of what the last one
# made - which is exactly the drift being avoided.
#
MONGO_DB=${PERF_MONGO_DB:-corperf}

dropMongo() {
  #
  # ramDB keeps its entities in RAM, so the restart above is the whole of it; corDB's
  # --dbDir is emptied by dropDbDir. Anything else is asked by name, because a broker being COMPARED against
  # keeps its entities in its own database and would otherwise pile each
  # repeat onto the last one's work.
  #
  [ "$DB" = "corDB" ] && return 0
  [ "$DB" = "ramDB" ] && return 0
  mongosh --quiet --host "$HOST" ${MONGO_PORT:+--port $MONGO_PORT} \
          --eval "db.getSiblingDB(\"$MONGO_DB\").dropDatabase()" > /dev/null 2>&1 \
    || { echo "perfRun.sh: could not drop mongo database '$MONGO_DB' - a create scenario would measure a growing store" >&2; exit 1; }
}

dropDbDir() {
  [ -n "$DB_DIR" ] && rm -rf "$DB_DIR"
  return 0
}

#
# PERF_RESET_HOOK - a command run at every reset, the broker stopped: what else holds the store's state
# empties it there too - a TRoE database, which would otherwise grow from one scenario to the next
#
RESET_HOOK=${PERF_RESET_HOOK:-}

resetStore() {
  stopBroker
  dropMongo
  dropDbDir
  [ -n "$RESET_HOOK" ] && eval "$RESET_HOOK"
  startBroker
  fixture
}

#
# loadWrk - wrk, with the arguments given: beside the broker on the load generator's CPUs, or on PERF_LOAD_SSH. There, the
# Lua scripts' directory and the broker's address are that machine's, and the scripts' environment (PERF_*) goes along.
# One ssh connection serves the whole run, so a wrk run is not also a login.
#
sshDir="" ; remoteDir=""
loadSsh() { ssh -n -o BatchMode=yes -o ConnectTimeout=10 -o ControlPath="$sshDir/s" "$LOAD_SSH" "$@"; }

loadWrk() {
  if [ -z "$LOAD_SSH" ]; then
    "${loadPin[@]}" wrk "$@"
    return
  fi
  local cmd="env" v a
  for v in $(compgen -e PERF_); do cmd+=" $v=$(printf %q "${!v}")"; done
  cmd+=" wrk"
  for a in "$@"; do
    a=${a/#"$SCRIPTDIR/"/"$remoteDir/"}
    a=${a/#"http://localhost:$LOAD_PORT"/"http://$LOAD_HOST:$LOAD_PORT"}
    cmd+=" $(printf %q "$a")"
  done
  loadSsh "$cmd"
}

loadSetup() {
  [ -n "$LOAD_SSH" ] || return 0
  sshDir=$(mktemp -d)
  ssh -fN -M -o BatchMode=yes -o ConnectTimeout=10 -o ControlPath="$sshDir/s" "$LOAD_SSH" 2> "$sshDir/err" \
    || { echo "perfRun.sh: no ssh to $LOAD_SSH without a password: $(cat "$sshDir/err")" >&2; exit 1; }
  loadSsh 'command -v wrk > /dev/null' || { echo "perfRun.sh: wrk is not installed on $LOAD_SSH" >&2; exit 1; }
  remoteDir=$(loadSsh 'mktemp -d /tmp/perfRun.XXXXXX')
  scp -q -o ControlPath="$sshDir/s" "$SCRIPTDIR"/*.lua "$LOAD_SSH:$remoteDir/"
}

loadTeardown() {
  [ -n "$sshDir" ] || return 0
  [ -z "$remoteDir" ] || loadSsh "rm -rf $remoteDir" || true
  ssh -O exit -o ControlPath="$sshDir/s" "$LOAD_SSH" 2> /dev/null || true
  rm -rf "$sshDir"
}

trap 'stopBroker; loadTeardown; [ -n "$OWN_DB_DIR" ] && rm -rf "$OWN_DB_DIR"' EXIT
loadSetup
dropMongo          # whatever a previous run left behind is not this run's store
dropDbDir
startBroker
fixture
if [ -n "$LOAD_SSH" ]; then
  reach=$(loadWrk -t1 -c1 -d1s "http://localhost:$LOAD_PORT/ngsi-ld/v1/types" 2>&1) || true
  [[ "$reach" == *Requests/sec* ]] || { echo "perfRun.sh: the broker does not answer $LOAD_SSH on $LOAD_HOST:$LOAD_PORT: $reach" >&2; exit 1; }
fi

#
# wrk refuses -c below -t ("number of connections must be >= threads") and says
# so on stdout with exit status 0, so the awk below simply found nothing and the
# scenario printed as `"patch_c1":,` - invalid JSON, no error anywhere. Any
# scenario with fewer connections than threads needs the thread count brought
# down to meet it.
#
wrkThreads() {
  local conns="$1"
  [ "$conns" -lt "$THREADS" ] && echo "$conns" || echo "$THREADS"
}

#
# And the reason that bug was invisible: a scenario that produces nothing still
# prints, as an empty field in a JSON object nobody validates. Every number goes
# through here, so a missing one stops the run where it happened.
#
median() {                      # median <label> "<rps> <p99>"...  -> the median LINE
  local what="$1" line; shift
  line=$(printf '%s\n' "$@" | sort -n -k1,1 | awk '{a[NR]=$0} END{print a[int((NR+1)/2)]}')
  case "${line%% *}" in
    ''|*[!0-9]*) echo "perfRun.sh: no requests/s from: $what" >&2
                 echo "perfRun.sh: the run collected [$*] - re-run that wrk by hand to see why" >&2
                 return 1 ;;
  esac
  echo "$line"
}

#
# ⚠️ wrk counts a 409 as a request.
#
# createEntity.lua shadowed the thread slot it was given, so all eight threads
# built the same entity ids and seven of every eight requests came back 409 -
# and the scenario reported 166 036 creates/s, faster than a PATCH, which is
# impossible and looked like a triumph. 316 644 of 351 124 responses were
# errors. Nothing in the run said so, because "Requests/sec" does not care what
# the answer was.
#
# So every wrk run goes through here, and a single non-2xx answer stops the run.
# No scenario measured by this script has a legitimate one: reads answer 200,
# a PATCH 204, a batch 201/204/207.
#
wrkRun() {                      # wrkRun <label> <wrk args...>  -> "<requests/s> <p99> <p50> <p95>", in us
  local label="$1"; shift
  local out
  out=$("$@" 2>&1) || true
  local bad
  bad=$(printf '%s' "$out" | awk '/Non-2xx or 3xx responses:/{print $NF}')
  if [ -n "$bad" ]; then
    echo "perfRun.sh: $bad requests were answered with an error in: $label" >&2
    echo "perfRun.sh: a rate measured over error responses is not a rate - fix the scenario" >&2
    printf '%s\n' "$out" | sed 's/^/    /' >&2
    exit 1
  fi
  if [[ "$out" != *Requests/sec* ]]; then
    echo "perfRun.sh: no result from wrk in: $label" >&2
    printf '%s\n' "$out" | sed 's/^/    /' >&2
    exit 1
  fi
  #
  # Rate and tail from the SAME run. Two medians taken independently can report
  # a rate from one run beside a latency from another, which is a pair of
  # numbers that never happened together - and the whole point of quoting p99
  # beside throughput is to say what the throughput cost.
  #
  # wrk prints the 99th percentile in whatever unit suits it (us, ms, s), so it
  # is normalised to microseconds here rather than wherever it is read.
  #
  #
  # Consumed/sec, when a script prints it, IS the rate: a consuming scenario (deleteEntity.lua,
  # batchDelete.lua) stops its threads when its pool is gone, and wrk's Requests/sec divides by the
  # -d ceiling regardless.
  #
  printf '%s' "$out" | awk '
    /Requests\/sec/ { if (cons == "") rps = $2 }
    /^Consumed\/sec/ { cons = $2; rps = $2 }
    /^PCTL / { p50 = $2; p95 = $3; p99x = $4 }
    /^ *99%/ {
      v = $2
      if      (v ~ /us$/) { sub(/us$/, "", v); p99 = v }
      else if (v ~ /ms$/) { sub(/ms$/, "", v); p99 = v * 1000 }
      else if (v ~ /m$/)  { sub(/m$/,  "", v); p99 = v * 60000000 }
      else if (v ~ /s$/)  { sub(/s$/,  "", v); p99 = v * 1000000 }
    }
    END { if (p99x != "") p99 = p99x; printf "%.0f %.0f %.0f %.0f", rps, p99, p50, p95 }'
}

#
# PERF_CPU_LOG - a file: for every measured scenario, one line with the CPU the broker and the database
# used over its timed repeats, as cores busy (CPU seconds / wall seconds):
#
#   <label> broker <cores> db <cores> wall <seconds>
#
# "What the database costs" divides the two: the cores of deployment behind one saturated broker core.
# The broker's CPU from /proc/<pid>/stat; the database's from its container's cgroup (PERF_CPU_CONTAINER,
# a docker container name - its cpu.stat), "-" without one. Unset: nothing is measured.
#
CPU_LOG=${PERF_CPU_LOG:-}
CPU_CGROUP=
if [ -n "$CPU_LOG" ] && [ -n "${PERF_CPU_CONTAINER:-}" ]; then
  CPU_CGROUP=/sys/fs/cgroup/system.slice/docker-$(docker inspect -f '{{.Id}}' "$PERF_CPU_CONTAINER").scope/cpu.stat
  [ -r "$CPU_CGROUP" ] || { echo "perfRun.sh: no cgroup cpu.stat for container $PERF_CPU_CONTAINER ($CPU_CGROUP)" >&2; exit 1; }
fi
cpuMark() {                     # "<broker CPU us> <db CPU us> <wall us>"
  local b d
  b=$(awk '{print ($14 + $15) * 1000000 / '"$(getconf CLK_TCK)"'}' "/proc/$brokerPid/stat" 2>/dev/null || echo 0)
  d=$([ -n "$CPU_CGROUP" ] && awk '/^usage_usec/{print $2}' "$CPU_CGROUP" || echo 0)
  echo "$b $d $(( $(date +%s%N) / 1000 ))"
}
cpuLog() {                      # cpuLog <label> <mark before>
  [ -n "$CPU_LOG" ] || return 0
  local now; now=$(cpuMark)
  awk -v l="$1" -v a="$2" -v z="$now" -v c="$CPU_CGROUP" 'BEGIN {
    split(a, x, " "); split(z, y, " "); w = y[3] - x[3]
    printf "%s broker %.3f db %s wall %.1f\n", l, (y[1] - x[1]) / w, (c == "") ? "-" : sprintf("%.3f", (y[2] - x[2]) / w), w / 1000000 }' >> "$CPU_LOG"
}

# median of REPEATS runs - a single wrk run on a shared runner is a rumour
measure() {
  local url="$1" conns="$2" rpsList=() t mark
  t=$(wrkThreads "$conns")
  wrkRun "warmup $url" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d2s -s "$SCRIPTDIR/latency.lua" "$url" > /dev/null
  [ -z "$CPU_LOG" ] || mark=$(cpuMark)
  for _ in $(seq 1 "$REPEATS"); do
    rpsList+=( "$(wrkRun "-t$t -c$conns $url" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d"$DURATION" -s "$SCRIPTDIR/latency.lua" "$url")" )
  done
  cpuLog "-c$conns ${url#*/ngsi-ld/v1}" "${mark:-}"
  median "-t$t -c$conns $url" "${rpsList[@]}"
}


#
# measureScript - the same, for a request wrk cannot express as a URL
#
# Anything that is not a GET needs a Lua script, because wrk's command line has
# no way to say "PATCH, with this body".
#
measureScript() {
  local script="$1" conns="$2" rpsList=() t mark
  t=$(wrkThreads "$conns")
  PERF_ENTITIES="$ENTITIES" PERF_BATCH="${PERF_BATCH:-20}" wrkRun "warmup $(basename "$script")" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d2s -s "$script" "http://localhost:$LOAD_PORT" > /dev/null
  [ -z "$CPU_LOG" ] || mark=$(cpuMark)
  for _ in $(seq 1 "$REPEATS"); do
    rpsList+=( "$(PERF_ENTITIES="$ENTITIES" PERF_BATCH="${PERF_BATCH:-20}" wrkRun "-t$t -c$conns -s $(basename "$script")" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d"$DURATION" -s "$script" "http://localhost:$LOAD_PORT")" )
  done
  cpuLog "-c$conns $(basename "$script")" "${mark:-}"
  median "-t$t -c$conns -s $(basename "$script")" "${rpsList[@]}"
}

#
# ⚠️ `scen measure ... ; read -r a b <<< "$SCEN"` SWALLOWS a failed measurement.
#
# read's exit status is read's own; the command substitution's is thrown away.
# So a scenario that died - the very thing median() was added to catch - would
# leave both variables empty and the run would print a malformed object again,
# which is how this script got here in the first place.
#
# An ASSIGNMENT does propagate the substitution's status, so the value lands in
# SCEN first and set -e can do its job. Then the pair is split.
#
scen() { SCEN=$("$@"); }

scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Vehicle&limit=20" 50 ; read -r queryC50    queryC50P99 queryC50P50 queryC50P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Vehicle&limit=20" 200 ; read -r queryC200   queryC200P99 queryC200P50 queryC200P95 <<< "$SCEN"
scen measure  "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities/urn:ngsi-ld:Vehicle:7" 50 ; read -r retrieve    retrieveP99 retrieveP50 retrieveP95 <<< "$SCEN"

#
# THE PAGE SIZE, held at one concurrency so the three are comparable.
#
# query_c50 above is limit=20, and for months every throughput number quoted
# anywhere was that one - read by everybody as "requests per second" with the
# 20 left off. It is also 20 ENTITIES per second times twenty, which is a
# different and much larger claim, and neither number is useful without the
# other.
#
# So all three page sizes, and entities/s is rps x the page size:
#
#   limit=1     the worst case for us - all per-request cost, no amortisation
#   limit=20    a realistic page
#   limit=100   where per-entity serialisation dominates and the servers diverge
#
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Vehicle&limit=1" 50 ; read -r queryL1C50   queryL1C50P99 queryL1C50P50 queryL1C50P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Vehicle&limit=100" 50 ; read -r queryL100C50 queryL100C50P99 queryL100C50P50 queryL100C50P95 <<< "$SCEN"

#
# WRITES. Until 2026-09-15 this script measured three request shapes and every
# one of them was a read - so half of what a context broker does was unmeasured,
# and it was the half that was broken: corDB had no locking at all and twenty
# concurrent PATCHes killed the broker. Nothing here would ever have noticed.
#
# patch_c50 is the characteristic write - a device reporting a new value for an
# entity that already exists - at the same concurrency as query_c50, so the two
# are directly comparable.
#
# patch_c1 is the same write with ONE connection. The pair is the point: a
# server that is fast alone and collapses in company says so in the ratio, and
# that is exactly the shape the corDB bug had (30 433 req/s at c1, dead at c20).
#
scen measureScript "$SCRIPTDIR/patchAttr.lua" 50 ; read -r patchC50 patchC50P99 patchC50P50 patchC50P95 <<< "$SCEN"
scen measureScript "$SCRIPTDIR/patchAttr.lua" 1 ; read -r patchC1  patchC1P99 patchC1P50 patchC1P95 <<< "$SCEN"

#
# The same write, twenty at a time. Per ENTITY it should be far cheaper - one
# HTTP request, one URL-param parse, one @context resolution and one lock
# acquisition amortised over twenty instead of paid twenty times.
#
# batch20_c50 x 20 against patch_c50 is the ratio worth watching: it says what
# batching is actually worth, and a ratio near 1 would say the per-request
# overhead is not where the time goes.
#
PERF_BATCH=20 scen measureScript "$SCRIPTDIR/batchUpdate.lua" 50 ; read -r batch20C50 batch20C50P99 batch20C50P50 batch20C50P95 <<< "$SCEN"

#
# CREATES. Everything above leaves the store the size it found it: a query reads,
# a patch and a batch update change entities that are already there. A create
# does not, and a five-second run at 40 000/s puts 200 000 entities in - so the
# second repeat would start from a store three times the size of the first, the
# third from five times, and the median of the three would be the median of
# three different experiments.
#
# So the store is emptied before every repeat. That costs a broker restart and a
# fixture rebuild per repeat, which is why the fixture goes in as batches now.
#
#
# ⚠️ measureGrowing does NOT print its result, and that is not a style choice.
#
# It restarts the broker, and $( ) is a SUBSHELL: a reset inside one sets
# brokerPid in the subshell, so the parent went on holding the pid of a broker
# four resets dead, the last broker each subshell started was orphaned with
# nobody to kill it, and the next run found the port taken by a broker that no
# longer had a parent. Twenty minutes went into that, with every symptom -
# "port still in use", a fixture answering 409 - pointing somewhere else.
#
# So the result comes back in MEASURED, and the broker stays the main shell's
# business. measure() and measureScript() may print, because they never touch it.
#
MEASURED=
measureGrowing() {
  local script="$1" conns="$2" rpsList=() t
  t=$(wrkThreads "$conns")
  resetStore
  PERF_ENTITIES="$ENTITIES" PERF_BATCH="${PERF_BATCH:-20}" wrkRun "warmup $(basename "$script")" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d2s -s "$script" "http://localhost:$LOAD_PORT" > /dev/null
  for _ in $(seq 1 "$REPEATS"); do
    resetStore
    rpsList+=( "$(PERF_ENTITIES="$ENTITIES" PERF_BATCH="${PERF_BATCH:-20}" wrkRun "-t$t -c$conns -s $(basename "$script")" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d"$DURATION" -s "$script" "http://localhost:$LOAD_PORT")" )
  done
  #
  # And once more afterwards, so whatever runs next sees the store this script
  # says it set up rather than the wreckage of a create benchmark.
  #
  resetStore
  MEASURED=$(median "-t$t -c$conns -s $(basename "$script") (store reset per repeat)" "${rpsList[@]}")
}

measureGrowing "$SCRIPTDIR/createEntity.lua" 50 ; read -r createC50 createC50P99 createC50P50 createC50P95 <<< "$MEASURED"
measureGrowing "$SCRIPTDIR/createEntity.lua" 1  ; read -r createC1  createC1P99 createC1P50 createC1P95 <<< "$MEASURED"
PERF_BATCH=20 measureGrowing "$SCRIPTDIR/batchCreate.lua" 50 ; read -r batch20CreateC50 batch20CreateC50P99 batch20CreateC50P50 batch20CreateC50P95 <<< "$MEASURED"

#
# MERGE. PATCH /entities/{id} - the other way a device's new value reaches an entity: the stored
# entity is read, the fragment merged into it and the result written back. Added 2026-09-30 with
# the deletes below; patch_c50 (PATCH .../attrs) is a different write path in both stores.
#
scen measureScript "$SCRIPTDIR/mergeEntity.lua" 50 ; read -r mergeC50 mergeC50P99 mergeC50P50 mergeC50P95 <<< "$SCEN"

#
# DELETES. A delete CONSUMES what it measures - the second DELETE of an id is a 404, and wrkRun
# stops the run on the first one. So every repeat starts from the fixture plus a POOL of entities
# that exist only to be deleted (urn:ngsi-ld:Vehicle:del-<n>), each wrk thread deletes its own
# slice and stops when it is gone, and wrk divides by the time that actually took. -d is only a
# ceiling. 40 000 lasts a second or more on both stores (2026-09-30: corDB ~35k deletes/s, mongoc
# ~28k); PERF_POOL overrides. The pool IS part of the store being measured - a delete that costs
# more in a bigger store says so only against the same pool size.
#
POOL=${PERF_POOL:-40000}

#
# One awk pass prints the pool as batches, one JSON array per line - a subshell per entity, as the
# fixture can afford for its hundred, would take minutes for a pool this size. The same
# five-attribute ~550-byte entity as the fixture, id urn:ngsi-ld:Vehicle:del-<n>.
#
poolFill() {
  local code line from=1
  while IFS= read -r line; do
    code=$(printf '%s' "$line" | curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST \
                "http://localhost:$LOAD_PORT/ngsi-ld/v1/entityOperations/create" \
                -H 'Content-Type: application/json' --data-binary @-)
    [ "$code" = 201 ] || { echo "perfRun.sh: the delete pool got HTTP $code creating a batch from del-$from" >&2; exit 1; }
    from=$(( from + FIXTURE_CHUNK ))
  done < <(awk -v n="$POOL" -v chunk="$FIXTURE_CHUNK" 'BEGIN {
    for (from = 1; from <= n; from += chunk) {
      to = from + chunk - 1; if (to > n) to = n
      line = "["
      for (i = from; i <= to; i++) {
        if (i > from) line = line ","
        line = line sprintf("{\"id\":\"urn:ngsi-ld:Vehicle:del-%d\",\"type\":\"Vehicle\",\"brand\":{\"type\":\"Property\",\"value\":\"Mercedes\"},\"speed\":{\"type\":\"Property\",\"value\":%d,\"observedAt\":\"2026-08-20T10:00:00Z\"},\"location\":{\"type\":\"GeoProperty\",\"value\":{\"type\":\"Point\",\"coordinates\":[13.4,52.5]}},\"isParked\":{\"type\":\"Relationship\",\"object\":\"urn:ngsi-ld:OffStreetParking:%d\"},\"description\":{\"type\":\"Property\",\"value\":\"a five-attribute vehicle used for throughput measurement, padded to roughly five hundred bytes so the numbers mean something ------------------------------------------------\"}}", i, i % 120, i)
      }
      print line "]"
    }
  }')
}

measureConsuming() {
  local script="$1" conns="$2" rpsList=() t
  t=$(wrkThreads "$conns")
  for _ in $(seq 1 "$REPEATS"); do
    resetStore
    poolFill
    rpsList+=( "$(PERF_POOL="$POOL" PERF_THREADS="$t" PERF_BATCH="${PERF_BATCH:-20}" wrkRun "-t$t -c$conns -s $(basename "$script") (pool $POOL)" loadWrk "${authH[@]}" --latency -t"$t" -c"$conns" -d60s -s "$script" "http://localhost:$LOAD_PORT")" )
  done
  resetStore
  MEASURED=$(median "-t$t -c$conns -s $(basename "$script") (pool $POOL, refilled per repeat)" "${rpsList[@]}")
}

measureConsuming "$SCRIPTDIR/deleteEntity.lua" 50 ; read -r deleteC50 deleteC50P99 deleteC50P50 deleteC50P95 <<< "$MEASURED"
PERF_BATCH=20 measureConsuming "$SCRIPTDIR/batchDelete.lua" 50 ; read -r batch20DeleteC50 batch20DeleteC50P99 batch20DeleteC50P50 batch20DeleteC50P95 <<< "$MEASURED"

#
# PATCH WITH SUBSCRIPTIONS. What a deployment that SUBSCRIBES does all day: devices report new values,
# and every change is notified. One subscription per fixture entity (watchedAttributes speed), so each
# PATCH of patchAttr.lua notifies exactly one subscriber: the write, the match and the notification's
# HTTP POST, all in the number. The receiver is corTestClient --discard - it counts the notifications
# and keeps none (a receiver that kept them would grow until it measured itself) - pinned with the load
# generator. Unless notifications arrived, the scenario failed: a PATCH that notified nobody is the
# number of patch_c50 under another name.
#
RECEIVER_PORT=${PERF_RECEIVER_PORT:-7799}

"${loadPin[@]}" "$RECEIVER" --port "$RECEIVER_PORT" --discard --traceLevels "" --foreground > /dev/null 2>&1 &
receiverPid=$!
for _ in $(seq 1 50); do curl "${authH[@]}" -s -o /dev/null "http://localhost:$RECEIVER_PORT/count" && break; sleep 0.1; done

for (( i=1; i<=ENTITIES; i++ )); do
  code=$(curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST "http://localhost:$LOAD_PORT/ngsi-ld/v1/subscriptions" \
              -H 'Content-Type: application/json' \
              --data-binary '{"id":"urn:ngsi-ld:Subscription:perf-'"$i"'","type":"Subscription","entities":[{"id":"urn:ngsi-ld:Vehicle:'"$i"'","type":"Vehicle"}],"watchedAttributes":["speed"],"notification":{"endpoint":{"uri":"http://localhost:'"$RECEIVER_PORT"'/notify"}}}')
  [ "$code" = 201 ] || { kill "$receiverPid"; echo "perfRun.sh: subscription $i got HTTP $code" >&2; exit 1; }
done

scen measureScript "$SCRIPTDIR/patchAttr.lua" 50 ; read -r patchSubsC50 patchSubsC50P99 patchSubsC50P50 patchSubsC50P95 <<< "$SCEN"

notified=$(curl "${authH[@]}" -s "http://localhost:$RECEIVER_PORT/count")
[ "${notified:-0}" -gt 0 ] || { kill "$receiverPid"; echo "perfRun.sh: patch_subs_c50 notified nobody" >&2; exit 1; }
echo "perfRun.sh: patch_subs_c50: $notified notifications received" >&2

#
# PATCH AMONG MANY SUBSCRIPTIONS. The subscriptions of a deployment mostly select by TYPE, with a
# simple q, and most of them concern other types than the one written. On top of patch_subs_c50's
# one-subscription-per-entity: 100 subscriptions to 100 other types, each with q=temp>25 (the type
# rejects them), and 10 to Vehicle with q=speed>200 (the type matches, the q - on the entity - does
# not: patchAttr.lua writes 42). Each PATCH still notifies one subscriber, past ~200 that do not match.
#
for (( i=1; i<=100; i++ )); do
  code=$(curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST "http://localhost:$LOAD_PORT/ngsi-ld/v1/subscriptions" \
              -H 'Content-Type: application/json' \
              --data-binary '{"id":"urn:ngsi-ld:Subscription:perf-type-'"$i"'","type":"Subscription","entities":[{"type":"Sensor'"$i"'"}],"q":"temp>25","notification":{"endpoint":{"uri":"http://localhost:'"$RECEIVER_PORT"'/notify"}}}')
  [ "$code" = 201 ] || { kill "$receiverPid"; echo "perfRun.sh: type subscription $i got HTTP $code" >&2; exit 1; }
done
for (( i=1; i<=10; i++ )); do
  code=$(curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST "http://localhost:$LOAD_PORT/ngsi-ld/v1/subscriptions" \
              -H 'Content-Type: application/json' \
              --data-binary '{"id":"urn:ngsi-ld:Subscription:perf-q-'"$i"'","type":"Subscription","entities":[{"type":"Vehicle"}],"q":"speed>200","notification":{"endpoint":{"uri":"http://localhost:'"$RECEIVER_PORT"'/notify"}}}')
  [ "$code" = 201 ] || { kill "$receiverPid"; echo "perfRun.sh: q subscription $i got HTTP $code" >&2; exit 1; }
done

before=$(curl "${authH[@]}" -s "http://localhost:$RECEIVER_PORT/count")
scen measureScript "$SCRIPTDIR/patchAttr.lua" 50 ; read -r patchManySubsC50 patchManySubsC50P99 patchManySubsC50P50 patchManySubsC50P95 <<< "$SCEN"

notified=$(( $(curl "${authH[@]}" -s "http://localhost:$RECEIVER_PORT/count") - ${before:-0} ))
[ "${notified:-0}" -gt 0 ] || { kill "$receiverPid"; echo "perfRun.sh: patch_manysubs_c50 notified nobody" >&2; exit 1; }
echo "perfRun.sh: patch_manysubs_c50: $notified notifications received" >&2

#
# PATCH NOTIFYING TEN. On top of patch_manysubs_c50's subscriptions: 9 to the type Vehicle on speed, so
# each PATCH notifies TEN subscribers - its entity's own and these 9 - past the ~110 that do not match.
# The rate is the PATCHes'; the log says how many notifications per PATCH arrived (ten, or the scenario
# did not measure what it says), and none at all stops the run.
#
for (( i=1; i<=9; i++ )); do
  code=$(curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST "http://localhost:$LOAD_PORT/ngsi-ld/v1/subscriptions" \
              -H 'Content-Type: application/json' \
              --data-binary '{"id":"urn:ngsi-ld:Subscription:perf-ten-'"$i"'","type":"Subscription","entities":[{"type":"Vehicle"}],"watchedAttributes":["speed"],"notification":{"endpoint":{"uri":"http://localhost:'"$RECEIVER_PORT"'/notify"}}}')
  [ "$code" = 201 ] || { kill "$receiverPid"; echo "perfRun.sh: ten-subscriber subscription $i got HTTP $code" >&2; exit 1; }
done

before=$(curl "${authH[@]}" -s "http://localhost:$RECEIVER_PORT/count")
scen measureScript "$SCRIPTDIR/patchAttr.lua" 50 ; read -r patch10SubsC50 patch10SubsC50P99 patch10SubsC50P50 patch10SubsC50P95 <<< "$SCEN"
sleep 2                                                               # the last notifications' delivery
notified=$(( $(curl "${authH[@]}" -s "http://localhost:$RECEIVER_PORT/count") - ${before:-0} ))
kill "$receiverPid"; wait "$receiverPid" 2>/dev/null || true          # 143: killed - as meant
[ "${notified:-0}" -gt 0 ] || { echo "perfRun.sh: patch_10subs_c50 notified nobody" >&2; exit 1; }
secs=$(( ${DURATION%s} * REPEATS + 2 ))                               # the measured repeats and the warm-up
echo "perfRun.sh: patch_10subs_c50: $notified notifications received, $(awk -v n="$notified" -v r="${patch10SubsC50%.*}" -v t="$secs" 'BEGIN{printf "%.1f", n / (r * t)}') per PATCH" >&2

#
# A RARE TYPE IN A LARGE STORE. Every scenario above queries the fixture's one type, so the store's
# order of entities and the type's share of them never mattered. A query by type in the default order
# (createdAt, _id) is answered from an index - and which one decides how many documents are read for a
# page: an order index walked and filtered by type reads (page / the type's share) documents. So: the
# store emptied, then PERF_RARE_ENTITIES (default 100 000) of the same ~550-byte entity, one in a
# hundred of type Rare (urn:ngsi-ld:Vehicle:rare-<n>, spread evenly through creation order) and the rest
# of type Common - and the first page of Rare (limit=20, limit=100) and a deeper one (offset=500).
# Last, so that nothing above runs on this store. Added 2026-10-08 with mongoc's {type, createdAt, _id}
# index.
#
RARE_ENTITIES=${PERF_RARE_ENTITIES:-100000}

rareFill() {
  local code line from=1
  while IFS= read -r line; do
    code=$(printf '%s' "$line" | curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST \
                "http://localhost:$LOAD_PORT/ngsi-ld/v1/entityOperations/create" \
                -H 'Content-Type: application/json' --data-binary @-)
    [ "$code" = 201 ] || { echo "perfRun.sh: the rare-type store got HTTP $code creating a batch from entity $from" >&2; exit 1; }
    from=$(( from + FIXTURE_CHUNK ))
  done < <(awk -v n="$RARE_ENTITIES" -v chunk="$FIXTURE_CHUNK" 'BEGIN {
    for (from = 1; from <= n; from += chunk) {
      to = from + chunk - 1; if (to > n) to = n
      line = "["
      for (i = from; i <= to; i++) {
        if (i > from) line = line ","
        if (i % 100 == 0) { id = "rare-" (i / 100); type = "Rare" } else { id = "common-" i; type = "Common" }
        line = line sprintf("{\"id\":\"urn:ngsi-ld:Vehicle:%s\",\"type\":\"%s\",\"brand\":{\"type\":\"Property\",\"value\":\"Mercedes\"},\"speed\":{\"type\":\"Property\",\"value\":%d,\"observedAt\":\"2026-08-20T10:00:00Z\"},\"location\":{\"type\":\"GeoProperty\",\"value\":{\"type\":\"Point\",\"coordinates\":[13.4,52.5]}},\"isParked\":{\"type\":\"Relationship\",\"object\":\"urn:ngsi-ld:OffStreetParking:%d\"},\"description\":{\"type\":\"Property\",\"value\":\"a five-attribute vehicle used for throughput measurement, padded to roughly five hundred bytes so the numbers mean something ------------------------------------------------\"}}", id, type, i % 120, i)
      }
      print line "]"
    }
  }')
}

resetStore
rareFill
have=$(curl "${authH[@]}" -s -D - -o /dev/null "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Rare&limit=0&count=true" \
       | awk 'BEGIN{IGNORECASE=1} /^NGSILD-Results-Count:/{gsub(/\r/,""); print $2}')
[ "${have:-0}" = "$(( RARE_ENTITIES / 100 ))" ] || { echo "perfRun.sh: the rare-type store holds ${have:-0} Rare entities, not $(( RARE_ENTITIES / 100 ))" >&2; exit 1; }

scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Rare&limit=20" 50 ; read -r rareL20C50 rareL20C50P99 rareL20C50P50 rareL20C50P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Rare&limit=100" 50 ; read -r rareL100C50 rareL100C50P99 rareL100C50P50 rareL100C50P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=Rare&limit=20&offset=500" 50 ; read -r rareO500C50 rareO500C50P99 rareO500C50P50 rareO500C50P95 <<< "$SCEN"

#
# RARE TYPES IN A LARGER STORE. With the rare-type store above (100 000 entities, 1 % Rare) mongoc's old
# index on {type} alone read the whole type and sorted it in memory for every page. Which plan MongoDB
# picks for `type=X` in the default order depends on the type's share AND the store's size, and the
# worst one is the other: in a larger store a 1 % type is answered by walking the {createdAt,_id} index
# and filtering on the type - (skip + limit) / 1 % documents for a page, so a deep page reads most of
# the store. So: the store emptied, PERF_BIG_ENTITIES (default 300 000) of the same entity, one in a
# hundred of type R1 (1 %) and one in a thousand of type R01 (0.1 %), the rest Common - a first page and
# a deep page of each. Added 2026-10-08, after mongoc's {type, createdAt, _id} index.
#
BIG_ENTITIES=${PERF_BIG_ENTITIES:-300000}

bigFill() {
  local code line from=1
  while IFS= read -r line; do
    code=$(printf '%s' "$line" | curl "${authH[@]}" -s -o /dev/null -w '%{http_code}' -X POST \
                "http://localhost:$LOAD_PORT/ngsi-ld/v1/entityOperations/create" \
                -H 'Content-Type: application/json' --data-binary @-)
    [ "$code" = 201 ] || { echo "perfRun.sh: the larger store got HTTP $code creating a batch from entity $from" >&2; exit 1; }
    from=$(( from + FIXTURE_CHUNK ))
  done < <(awk -v n="$BIG_ENTITIES" -v chunk="$FIXTURE_CHUNK" 'BEGIN {
    for (from = 1; from <= n; from += chunk) {
      to = from + chunk - 1; if (to > n) to = n
      line = "["
      for (i = from; i <= to; i++) {
        if (i > from) line = line ","
        if      (i % 100  == 0)  { id = "r1-" i;  type = "R1" }
        else if (i % 1000 == 50) { id = "r01-" i; type = "R01" }
        else                     { id = "big-" i; type = "Common" }
        line = line sprintf("{\"id\":\"urn:ngsi-ld:Vehicle:%s\",\"type\":\"%s\",\"brand\":{\"type\":\"Property\",\"value\":\"Mercedes\"},\"speed\":{\"type\":\"Property\",\"value\":%d,\"observedAt\":\"2026-08-20T10:00:00Z\"},\"location\":{\"type\":\"GeoProperty\",\"value\":{\"type\":\"Point\",\"coordinates\":[13.4,52.5]}},\"isParked\":{\"type\":\"Relationship\",\"object\":\"urn:ngsi-ld:OffStreetParking:%d\"},\"description\":{\"type\":\"Property\",\"value\":\"a five-attribute vehicle used for throughput measurement, padded to roughly five hundred bytes so the numbers mean something ------------------------------------------------\"}}", id, type, i % 120, i)
      }
      print line "]"
    }
  }')
}

resetStore
bigFillStart=$(date +%s.%N)
bigFill
bigFillSecs=$(awk -v a="$bigFillStart" -v b="$(date +%s.%N)" 'BEGIN{printf "%.1f", b - a}')
for t in R1:100 R01:1000; do
  have=$(curl "${authH[@]}" -s -D - -o /dev/null "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=${t%%:*}&limit=0&count=true" \
         | awk 'BEGIN{IGNORECASE=1} /^NGSILD-Results-Count:/{gsub(/\r/,""); print $2}')
  [ "${have:-0}" = "$(( BIG_ENTITIES / ${t##*:} ))" ] || { echo "perfRun.sh: the larger store holds ${have:-0} ${t%%:*} entities, not $(( BIG_ENTITIES / ${t##*:} ))" >&2; exit 1; }
done

# what holding the store costs, read before any scenario adds to it (see READS AND WRITES below)
rssKib() { awk '/^VmRSS:/{print $2}' "/proc/$1/status" 2>/dev/null || echo 0; }
bigBrokerRss=$(rssKib "$brokerPid")
bigMongodRss=0
if [ "$DB" = mongoc ]; then
  # asked of the mongod this run uses (its host and port): a pgrep found the first mongod on the machine - another
  # one's (a test container's) as often as this one's
  bigMongodRss=$(mongosh --quiet --host "$HOST" ${MONGO_PORT:+--port $MONGO_PORT} \
      --eval 'print(db.serverStatus().mem.resident * 1024)' 2>/dev/null || echo 0)
fi
#
# mongod's RSS holds its cache of everything this run did before, a dropped database included - the store's
# own size is what MongoDB says of it: data (uncompressed), storage (on disk, compressed) and indexes -
# after an fsync, as the on-disk sizes otherwise wait for its next checkpoint (up to 60 s).
# corDB's on disk: its --dbDir (PERF_DB_DIR). 0 for what does not apply.
#
bigDataKib=0 ; bigStorageKib=0 ; bigIndexKib=0
if [ "$DB" = mongoc ]; then
  read -r bigDataKib bigStorageKib bigIndexKib < <(mongosh --quiet --host "$HOST" ${MONGO_PORT:+--port $MONGO_PORT} \
      --eval "db.adminCommand({fsync: 1}); const s = db.getSiblingDB(\"$MONGO_DB\").stats(1024); print(Math.round(s.dataSize), Math.round(s.storageSize), Math.round(s.indexSize))" 2>/dev/null || echo "0 0 0")
elif [ -n "$DB_DIR" ]; then
  bigStorageKib=$(du -sk "$DB_DIR" 2>/dev/null | cut -f1)
fi
echo "perfRun.sh: the larger store ($BIG_ENTITIES entities): filled in ${bigFillSecs} s; broker RSS ${bigBrokerRss} KiB, mongod RSS ${bigMongodRss} KiB; data ${bigDataKib} KiB, storage ${bigStorageKib} KiB, indexes ${bigIndexKib} KiB" >&2

scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=R1&limit=20" 50 ; read -r bigR1L20 bigR1L20P99 bigR1L20P50 bigR1L20P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=R1&limit=20&offset=1000" 50 ; read -r bigR1O1000 bigR1O1000P99 bigR1O1000P50 bigR1O1000P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=R01&limit=20" 50 ; read -r bigR01L20 bigR01L20P99 bigR01L20P50 bigR01L20P95 <<< "$SCEN"
scen measure "http://localhost:$LOAD_PORT/ngsi-ld/v1/entities?type=R01&limit=20&offset=200" 50 ; read -r bigR01O200 bigR01O200P99 bigR01O200P50 bigR01O200P95 <<< "$SCEN"

#
# READS AND WRITES IN THE LARGER STORE. Every scenario above that reads or writes ONE entity does it in the
# fixture's hundred, so it measures the request and never the store: an id lookup in a hundred, a hundred
# entities' memory always in cache. On the same larger store: a retrieve and a PATCH of a random one of
# PERF_BIG_ENTITIES, and a create into it (bigCreate.lua's ids are its own per run - this store is not
# emptied between repeats; the create runs last, as it grows the store - by its rate times the warm-up and
# the repeats, which at 1 000 000 entities is of the store's own size). Before the type queries above:
# what holding the store costs - the time bigFill took (batches of PERF_FIXTURE_CHUNK over one connection,
# so what loading takes this way, not the broker's best load rate), the broker's resident memory, and
# mongod's when the store is mongoc (0 when there is no mongod process to read, a container on another
# host say). Added 2026-10-19, for "can it hold millions".
#
PERF_BIG_ENTITIES="$BIG_ENTITIES" scen measureScript "$SCRIPTDIR/bigRetrieve.lua" 50 ; read -r bigRetrieveC50 bigRetrieveC50P99 bigRetrieveC50P50 bigRetrieveC50P95 <<< "$SCEN"
PERF_BIG_ENTITIES="$BIG_ENTITIES" scen measureScript "$SCRIPTDIR/bigPatch.lua" 50    ; read -r bigPatchC50 bigPatchC50P99 bigPatchC50P50 bigPatchC50P95 <<< "$SCEN"
scen measureScript "$SCRIPTDIR/bigCreate.lua" 50                                     ; read -r bigCreateC50 bigCreateC50P99 bigCreateC50P50 bigCreateC50P95 <<< "$SCEN"


#
# Every rate carries the tail it was measured with. A throughput number on its
# own says nothing about whether the requests behind it were answered promptly
# or queued: libmicrohttpd reaches a higher peak than corHttp and pays for it in
# p99, and a table with only the rate column makes that look like a clean win.
#
printf '{"db":"%s","broker_cpus":"%s","load_cpus":"%s"'    "$DB" "$brokerCpus" "$loadCpus"
printf ',"query_c50":%s,"query_c50_p50us":%s,"query_c50_p95us":%s,"query_c50_p99us":%s' "$queryC50" "$queryC50P50" "$queryC50P95" "$queryC50P99"
printf ',"query_c200":%s,"query_c200_p50us":%s,"query_c200_p95us":%s,"query_c200_p99us":%s' "$queryC200" "$queryC200P50" "$queryC200P95" "$queryC200P99"
printf ',"query_l1_c50":%s,"query_l1_c50_p50us":%s,"query_l1_c50_p95us":%s,"query_l1_c50_p99us":%s' "$queryL1C50" "$queryL1C50P50" "$queryL1C50P95" "$queryL1C50P99"
printf ',"query_l100_c50":%s,"query_l100_c50_p50us":%s,"query_l100_c50_p95us":%s,"query_l100_c50_p99us":%s' "$queryL100C50" "$queryL100C50P50" "$queryL100C50P95" "$queryL100C50P99"
printf ',"retrieve_c50":%s,"retrieve_c50_p50us":%s,"retrieve_c50_p95us":%s,"retrieve_c50_p99us":%s' "$retrieve" "$retrieveP50" "$retrieveP95" "$retrieveP99"
printf ',"patch_c50":%s,"patch_c50_p50us":%s,"patch_c50_p95us":%s,"patch_c50_p99us":%s' "$patchC50" "$patchC50P50" "$patchC50P95" "$patchC50P99"
printf ',"patch_c1":%s,"patch_c1_p50us":%s,"patch_c1_p95us":%s,"patch_c1_p99us":%s' "$patchC1" "$patchC1P50" "$patchC1P95" "$patchC1P99"
printf ',"batch20_c50":%s,"batch20_c50_p50us":%s,"batch20_c50_p95us":%s,"batch20_c50_p99us":%s' "$batch20C50" "$batch20C50P50" "$batch20C50P95" "$batch20C50P99"
printf ',"create_c50":%s,"create_c50_p50us":%s,"create_c50_p95us":%s,"create_c50_p99us":%s' "$createC50" "$createC50P50" "$createC50P95" "$createC50P99"
printf ',"create_c1":%s,"create_c1_p50us":%s,"create_c1_p95us":%s,"create_c1_p99us":%s' "$createC1" "$createC1P50" "$createC1P95" "$createC1P99"
printf ',"batch20create_c50":%s,"batch20create_c50_p50us":%s,"batch20create_c50_p95us":%s,"batch20create_c50_p99us":%s' "$batch20CreateC50" "$batch20CreateC50P50" "$batch20CreateC50P95" "$batch20CreateC50P99"
printf ',"merge_c50":%s,"merge_c50_p50us":%s,"merge_c50_p95us":%s,"merge_c50_p99us":%s' "$mergeC50" "$mergeC50P50" "$mergeC50P95" "$mergeC50P99"
printf ',"delete_c50":%s,"delete_c50_p50us":%s,"delete_c50_p95us":%s,"delete_c50_p99us":%s' "$deleteC50" "$deleteC50P50" "$deleteC50P95" "$deleteC50P99"
printf ',"batch20delete_c50":%s,"batch20delete_c50_p50us":%s,"batch20delete_c50_p95us":%s,"batch20delete_c50_p99us":%s' "$batch20DeleteC50" "$batch20DeleteC50P50" "$batch20DeleteC50P95" "$batch20DeleteC50P99"
printf ',"patch_subs_c50":%s,"patch_subs_c50_p50us":%s,"patch_subs_c50_p95us":%s,"patch_subs_c50_p99us":%s' "$patchSubsC50" "$patchSubsC50P50" "$patchSubsC50P95" "$patchSubsC50P99"
printf ',"patch_manysubs_c50":%s,"patch_manysubs_c50_p50us":%s,"patch_manysubs_c50_p95us":%s,"patch_manysubs_c50_p99us":%s' "$patchManySubsC50" "$patchManySubsC50P50" "$patchManySubsC50P95" "$patchManySubsC50P99"
printf ',"patch_10subs_c50":%s,"patch_10subs_c50_p50us":%s,"patch_10subs_c50_p95us":%s,"patch_10subs_c50_p99us":%s' "$patch10SubsC50" "$patch10SubsC50P50" "$patch10SubsC50P95" "$patch10SubsC50P99"
printf ',"rare_l20_c50":%s,"rare_l20_c50_p50us":%s,"rare_l20_c50_p95us":%s,"rare_l20_c50_p99us":%s' "$rareL20C50" "$rareL20C50P50" "$rareL20C50P95" "$rareL20C50P99"
printf ',"rare_l100_c50":%s,"rare_l100_c50_p50us":%s,"rare_l100_c50_p95us":%s,"rare_l100_c50_p99us":%s' "$rareL100C50" "$rareL100C50P50" "$rareL100C50P95" "$rareL100C50P99"
printf ',"rare_l20_o500_c50":%s,"rare_l20_o500_c50_p50us":%s,"rare_l20_o500_c50_p95us":%s,"rare_l20_o500_c50_p99us":%s' "$rareO500C50" "$rareO500C50P50" "$rareO500C50P95" "$rareO500C50P99"
printf ',"big_r1_l20_c50":%s,"big_r1_l20_c50_p50us":%s,"big_r1_l20_c50_p95us":%s,"big_r1_l20_c50_p99us":%s' "$bigR1L20" "$bigR1L20P50" "$bigR1L20P95" "$bigR1L20P99"
printf ',"big_r1_l20_o1000_c50":%s,"big_r1_l20_o1000_c50_p50us":%s,"big_r1_l20_o1000_c50_p95us":%s,"big_r1_l20_o1000_c50_p99us":%s' "$bigR1O1000" "$bigR1O1000P50" "$bigR1O1000P95" "$bigR1O1000P99"
printf ',"big_r01_l20_c50":%s,"big_r01_l20_c50_p50us":%s,"big_r01_l20_c50_p95us":%s,"big_r01_l20_c50_p99us":%s' "$bigR01L20" "$bigR01L20P50" "$bigR01L20P95" "$bigR01L20P99"
printf ',"big_r01_l20_o200_c50":%s,"big_r01_l20_o200_c50_p50us":%s,"big_r01_l20_o200_c50_p95us":%s,"big_r01_l20_o200_c50_p99us":%s' "$bigR01O200" "$bigR01O200P50" "$bigR01O200P95" "$bigR01O200P99"
printf ',"big_retrieve_c50":%s,"big_retrieve_c50_p50us":%s,"big_retrieve_c50_p95us":%s,"big_retrieve_c50_p99us":%s' "$bigRetrieveC50" "$bigRetrieveC50P50" "$bigRetrieveC50P95" "$bigRetrieveC50P99"
printf ',"big_patch_c50":%s,"big_patch_c50_p50us":%s,"big_patch_c50_p95us":%s,"big_patch_c50_p99us":%s' "$bigPatchC50" "$bigPatchC50P50" "$bigPatchC50P95" "$bigPatchC50P99"
printf ',"big_create_c50":%s,"big_create_c50_p50us":%s,"big_create_c50_p95us":%s,"big_create_c50_p99us":%s' "$bigCreateC50" "$bigCreateC50P50" "$bigCreateC50P95" "$bigCreateC50P99"
printf ',"big_entities":%s,"big_fill_s":%s,"big_broker_rss_kib":%s,"big_mongod_rss_kib":%s' "$BIG_ENTITIES" "$bigFillSecs" "$bigBrokerRss" "$bigMongodRss"
printf ',"big_data_kib":%s,"big_storage_kib":%s,"big_index_kib":%s}\n' "${bigDataKib:-0}" "${bigStorageKib:-0}" "${bigIndexKib:-0}"
