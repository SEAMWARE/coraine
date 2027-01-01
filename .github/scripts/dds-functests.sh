#!/bin/bash
#
# FILE            dds-functests.sh
#
# AUTHOR          Ken Zangelin
#
# Copyright 2027 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# dds-functests.sh <stack dir> - the functional tests marked REQUIRE_DDS: the broker's DDS bridge against real ROS 2 nodes.
#
# <stack dir> holds the checkouts of coraine and corLibs. Needs docker, and nothing else of the machine: the broker is
# built and run in the CI image, which has the eProsima stack.
#
# The tests start the ROS 2 nodes with docker, each in a container on docker's default network, sharing the machine's
# memory (--ipc=host, ros2RunArgs in corTestFunctions.sh). Fast DDS finds a participant by multicast and talks to it over
# shared memory, so the broker needs both: its container is on the same network - not a job container, which GitHub puts
# on a network of its own - and shares the same memory. The tests reach docker through its socket.
#
# Exit 1 when a test fails, or when fewer tests run than are marked: corTest leaves out a test whose requirements are not
# met, without a word.
#
set -eu

STACK=$(cd "$1" && pwd)
CI_IMAGE=${CI_IMAGE:-$(sed -n 's/^ *image: *\(quay.io\/seamware\/coraine-ci:[0-9].*\)$/\1/p' "$STACK/coraine/.github/workflows/ci.yml" | head -1)}
TIMESCALE_IMAGE=${TIMESCALE_IMAGE:-quay.io/seamware/coraine-ci:mirror-timescaledb-ha-pg16}
COR_DDS_ROS2_IMAGE=${COR_DDS_ROS2_IMAGE:-quay.io/seamware/coraine-ci:mirror-vulcanexus-jazzy-desktop}

#
# Not in this run, each with its reason:
#
#   bridge_dds_service_ftclient_server  ftClient is the service's server, and the broker learns the service's types from
#                                       it. Needs eProsima/DDS-Pipe#204 and eProsima/DDS-Enabler#38, in no release yet;
#                                       the CI image has the releases.
#
LEFT_OUT="bridge_dds_service_ftclient_server"

[ -n "$CI_IMAGE" ] || { echo "dds-functests.sh: no CI image found in ci.yml" >&2; exit 1; }

#
# What this run left in the machine's shared memory goes too: it is root's, and Fast DDS's ports have well-known names -
# a later run of the tests on the host, as a user, could not open them (ros2RunArgs, corTestFunctions.sh).
#
stop() {
  docker exec coraine-dds find /dev/shm -maxdepth 1 -type f -user root -name '*fastdds*' -newer /.dockerenv -delete > /dev/null 2>&1 || true
  docker rm -f coraine-dds coraine-dds-timescale > /dev/null 2>&1 || true
}
trap stop EXIT
stop

for image in "$CI_IMAGE" "$TIMESCALE_IMAGE" "$COR_DDS_ROS2_IMAGE"; do       # a test never pulls: -dds would say no
  docker image inspect "$image" > /dev/null 2>&1 || docker pull -q "$image"
done

docker run -d --name coraine-dds-timescale -e POSTGRES_PASSWORD=password "$TIMESCALE_IMAGE" > /dev/null
TIMESCALE=$(docker inspect -f '{{.NetworkSettings.Networks.bridge.IPAddress}}' coraine-dds-timescale)

docker run -d --init --name coraine-dds --ipc=host -v "$STACK":/stack                                                 \
           -v "$(command -v docker)":/usr/bin/docker:ro -v /var/run/docker.sock:/var/run/docker.sock                  \
           -e COR_DDS_ROS2_IMAGE="$COR_DDS_ROS2_IMAGE" -e COR_TROE_HOST="$TIMESCALE" -e PGPASSWORD=password           \
           -e COR_LIBS_PIN="${COR_LIBS_PIN:-}" -e CORJSON=/stack/corJson/bin/corJson                                  \
           -e SEAMWARE_PLUGIN_DIR=/opt/seamware/plugins "$CI_IMAGE" sleep infinity > /dev/null

inside() { docker exec coraine-dds bash -c "$1"; }

inside "git config --global --add safe.directory '*'
        cd /stack/corLibs && ./bootstrap.sh && cd /stack/coraine && mkdir -p /opt/seamware/plugins /opt/seamware/etc && make di && coraine --version"

inside 'for i in $(seq 1 60); do psql -h $COR_TROE_HOST -U postgres -c "SELECT 1" > /dev/null 2>&1 && exit 0; sleep 1; done
        echo "timescale never became reachable"; exit 1'

tests=()
for t in $(cd "$STACK/coraine/test/funcTests" && grep -lE '^# *REQUIRE_DDS: *yes' cases/*.test); do
  name=$(basename "$t" .test)
  case " $LEFT_OUT " in *" $name "*) echo "left out: $name" ;; *) tests+=("$t") ;; esac
done

log=$(mktemp)
inside "cd /stack/coraine/test/funcTests && /stack/corLibs/bin/corTest -db corDB -dds yes --noColor ${tests[*]}" 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
ran=$(sed -n 's/^\([0-9][0-9]*\) tests: .*/\1/p' "$log" | tail -1)
rm -f "$log"

[ "$status" = 0 ] || exit 1
[ "${ran:-0}" = "${#tests[@]}" ] || { echo "dds-functests.sh: ${ran:-0} tests ran, not ${#tests[@]}" >&2; exit 1; }
echo "dds-functests.sh: all ${#tests[@]} ran and passed"
