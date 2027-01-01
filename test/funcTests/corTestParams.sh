# SPDX-License-Identifier: Apache-2.0
#
# corTestParams.sh - repo-specific CLI parameters for coraine test suite
#
# These are registered before argument parsing in corTest, so they
# appear in -u (usage) and are parsed alongside built-in options.
#

# The broker under test - corTest's run header shows its --version (corTestFunctions.sh sets the same)
export COR_BROKER="${COR_BROKER:-coraine}"

corCliParamAdd "-db"     "COR_DB_TYPE"      "mongoc" "Current-state DB: corDB|mongoc|ramDB"    "DB"
corCliParamAdd "-troeDb" "COR_TROE_DB_TYPE" "timescale" "TRoE store: timescale (the default), corDB, mongoc (the --troe timescale tests on --troe corDB / --troe mongoc); a test's REQUIRE_TROEDB names the stores it runs on"       "TROEDB"

#
# -ha: does this environment support the HA cache sync (--ha mongo)?
#
# It rides on a mongo CHANGE STREAM, which reads the oplog - so it needs a
# replica set, and a standalone mongod cannot run those tests at all. That is a
# property of the environment and not a choice, so it is DETECTED rather than
# defaulted: on a replica set the HA tests run without anyone having to remember
# a flag, and on a standalone they simply do not apply - they leave the run set
# rather than being reported as skipped, which they never were. Override with
# -ha yes|no.
#
corCliParamAdd "-ha" "COR_HA" \
              "$(mongosh --host ${COR_MONGO_HOST:-localhost} --port ${COR_MONGO_PORT:-27017} --quiet --eval 'db.adminCommand({isMaster:1}).setName ? "yes" : "no"' 2>/dev/null || echo no)" \
              "HA cache-sync tests: yes|no (yes needs a mongo replica set)" "HA"

#
# -traceLevels: what the brokers this suite starts write to their log.
#
# The logs are only ever COLLECTED on a failure (ci.yml uploads them then), so a
# run that goes green pays the write and nothing reads it - and a run that goes
# red is the one case where "the broker said nothing at all" is the worst
# possible answer. ha_cache_sync failed in CI with a missing notification and
# its artifact contained four EMPTY broker logs; that is what this is for.
#
# Not every level: the forwarded-request/response BODY traces (223, 226) and the
# notification body (233) render a full payload per distributed operation, which
# the distop and valgrind tests pay for by the hundred. Everything else is a
# line or two per decision.
#
corCliParamAdd "-traceLevels" "COR_TRACE_LEVELS" \
              "200-222,224,225,227,230,231,232,234,235,240-255" \
              "Broker trace levels (corArgs syntax); empty for none" "TRACELEVELS"


#
# COR_TEST_FEATURES - the optional capabilities compiled INTO the broker binary
#
# Detected, like -ha above, and for the same reason: it is a property of what is
# installed rather than a choice anyone should have to remember on a command
# line. A build with a feature compiled out is indistinguishable from the
# outside until asked, so the binary is asked - `coraine --version` prints one
#
#   features: SUBSCRIPTIONS=1 REGISTRATIONS=0 ...
#
# line, and the names that are ON become the set that a test file's
# REQUIRE_FEATURE: / SKIP_FEATURE: markers are matched against (corTest).
#
# awk rather than grep on purpose - this file is sourced into whatever shell the
# operator is running, and `grep` there may be a wrapper.
#
# Left UNSET if the broker is not on PATH or is too old to print the line. That
# is corTest's feature-blind mode: both markers go inert and every test runs, so
# a broken detection fails loudly instead of quietly skipping the suite.
#
COR_TEST_FEATURES=$("${COR_BROKER:-coraine}" --version 2>/dev/null | awk '/^features: /{ for (i = 2; i <= NF; i++) if ($i ~ /=1$/) { sub(/=1$/, "", $i); printf "%s%s", (n++ ? " " : ""), $i } }')
if [ -n "$COR_TEST_FEATURES" ]; then
  export COR_TEST_FEATURES
else
  unset COR_TEST_FEATURES
fi


#
# -httpServer: which HTTP server the broker under test carries
#
# Detected from the binary, like COR_TEST_FEATURES above, and a REQUIRE_<TAG>
# rather than a feature: the features are a SET a test asks for membership of,
# and this is ONE current value out of alternatives. `REQUIRE_FEATURE: A B`
# means "A and B", which is the right reading for features and the wrong one
# here - "REQUIRE_HTTPSERVER: mhd builtin" has to mean "either".
#
# Only one test needs it today: the built-in server has no TLS, so the HTTPS
# notification receiver cannot be raised against it.
#
# NONE when the binary cannot be asked - corTest's own "not configured" value,
# which makes the marker inert rather than filtering out every test that has it.
# And COR_TEST_HTTP_SERVER, not COR_HTTP_SERVER: that name is the BUILD variable
# (make / cmake), and an operator who still has it exported from a build would
# otherwise override the detection with it.
#
corCliParamAdd "-httpServer" "COR_TEST_HTTP_SERVER" \
              "$("${COR_BROKER:-coraine}" --version 2>/dev/null | awk '/^httpServer: /{ print $2; found = 1 } END { if (!found) print "NONE" }')" \
              "HTTP server the broker runs: mhd|builtin (--httpServer / CORAINE_HTTPSERVER in a build with both)" "HTTPSERVER"

#
# -httpServers: the HTTP servers the broker is BUILT with - both (COR_HTTP_SERVER=both, the broker choosing at
# its start), or the one: mhd|builtin. -httpServer above is the one it runs. A broker from before "both" has
# no httpServers line: its one server is the one it runs.
#
corCliParamAdd "-httpServers" "COR_TEST_HTTP_SERVERS" \
              "$("${COR_BROKER:-coraine}" --version 2>/dev/null | awk '/^httpServers: /{ print (NF > 2) ? "both" : $2; found = 1 } /^httpServer: /{ one = $2 } END { if (!found) print (one != "") ? one : "NONE" }')" \
              "HTTP servers the broker is built with: both|mhd|builtin" "HTTPSERVERS"


#
# -buildTests: run the case that COMPILES the broker in reduced configurations?
#
# Off by default because it is minutes rather than seconds - five cmake builds
# against the two seconds every other case takes - and because it is the one
# test that needs a build tree rather than a running broker. It answers a
# question the rest of the suite structurally cannot: the suite runs against ONE
# installed binary, so it can only test the configuration that binary was built
# with, and "does REGISTRATIONS=OFF still link and start" is invisible to it.
#
# A REQUIRE_ tag rather than a --TAGS-- entry: --tags SELECTS from the run set,
# and this needs to be OUT of the run set unless asked for. CI gives it its own
# job with -buildTests yes.
#
corCliParamAdd "-buildTests" "COR_BUILD_TESTS" "no" "Compile-the-broker tests: yes|no" "BUILDTESTS"


#
# -dds: can this environment run the REAL DDS tests?
#
# Two things have to be here, and neither is a choice:
#
#   the bridge plugin     - dds.so is built only where the eProsima stack is
#                           installed (make -C corDdsBridge COR_BRIDGE_DDS=ON),
#                           which a GA runner has not got and will not get: the
#                           stack is 21.4 MiB over nine libraries and builds
#                           from source in about eight minutes.
#   a real publisher      - the ROS 2 demo nodes in eprosima/vulcanexus, a 6.5
#                           GiB image. Present or not; never pulled by a test.
#                           In CI: the nightly's job dds-functests
#                           (.github/scripts/dds-functests.sh).
#
# And a real publisher is the point. Two instances of our own plugin cannot
# bootstrap each other - a DDS participant's topics are compiled into it, so
# nobody subscribes to a topic the broker invents - which is why the loopback
# bridge proves the SHAPE of a sample crossing and nothing about the transport.
# It took a ROS 2 talker to show that the Enabler hands over an envelope rather
# than the sample.
#
# Detected rather than defaulted, like -ha above and for the same reason: where
# both are present the DDS tests simply run, and where they are not the tests
# leave the run set rather than being reported as skipped. Nobody decided to
# pass on them. Override with -dds yes|no.
#
corCliParamAdd "-dds" "COR_DDS" \
              "$([ -f "${COR_PLUGIN_DIR:-/opt/seamware/plugins}/bridge/dds.so" ] \
                 && docker image inspect "${COR_DDS_ROS2_IMAGE:-eprosima/vulcanexus:jazzy-desktop}" >/dev/null 2>&1 \
                 && echo yes || echo no)" \
              "Real DDS tests: yes|no (yes needs dds.so and the ROS 2 image)" "DDS"
