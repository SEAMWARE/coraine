# SPDX-License-Identifier: Apache-2.0
CMAKE_MINIMUM_REQUIRED(VERSION 3.5)
PROJECT(coraine C)

#
# Build type - default to Release
#
if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

#
# Feature flags for embedded / minimal-footprint builds.
#
# The feature switches, in groups. "# Group: <name> - <what>" heads each group, and every option() below
# one is in it: coraine-build --list-features --json reports each switch's group (c3 shows them so). A new
# switch goes into the group it belongs to.
#
# Group: NGSI-LD API - what the API offers beyond entities and their attributes
option(COR_FEATURE_SUBSCRIPTIONS   "Enable Context Information Subscriptions + notifications"   ON)
option(COR_FEATURE_REGISTRATIONS   "Enable Context Source Registration CRUD (§ 12)"            ON)
option(COR_FEATURE_AUTO_ENTITY_MAP "Enable automatic EntityMaps: a query of more than one page - distributed by default, local too with --autoEntityMaps all - freezes its set of matches and serves its pages from it (--entityMapMemory)" ON)
option(COR_FEATURE_RESPONSE_BUDGET "Enable the byte budget of an entity query (--maxResponseSize): a shorter page, or 403 TooManyResults" ON)
option(COR_FEATURE_TIMEPOINT       "Enable the timepoint resources: an entity, a query, as it was at timeAt (/temporal/timepoint/..., from the TRoE's history)" ON)
option(COR_FEATURE_TEMPORAL_ENTITY_MAP "Enable /temporal/entityMaps - Create EntityMap for Query Temporal Evolution of Entities: GET, HEAD and POST (TS 104-176 § 11.3)" ON)
#
# OFF, alone among these. ON links libicu: three shared libraries and 39.2 MiB,
# of which libicudata is 31.6 MiB - nine times the size of the whole broker, for
# a collation table. Every other feature here costs kilobytes of our own .text.
# Must match corNgsild's COR_WITH_ICU (which selects the code path); the makefile
# drives both from one variable so they cannot drift.
#
option(COR_FEATURE_ICU_COLLATION   "orderBy string ordering via ICU root collation (needs libicu)" OFF)

# Group: Snapshots - writes and subscriptions on a Snapshot (§ 7.9.2)
option(COR_FEATURE_SNAPSHOT_WRITE "Enable writes on a Snapshot (NGSILD-Snapshot on an entity / temporal write, local scope - § 7.9.2)" ON)
option(COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS "Enable subscriptions on a Snapshot (NGSILD-Snapshot on /subscriptions, notified by writes on the snapshot - § 7.9.2)" ON)

# Group: JSON-LD @context - where the broker's @contexts come from
option(COR_FEATURE_CONTEXT_HOSTING "Enable /jsonldContexts CRUD endpoints + DB persistence"     ON)

# Group: Geo - geo-queries
option(COR_FEATURE_GEOQ            "Enable geo-query matching (requires GEOS)"                  ON)
option(COR_FEATURE_GEOPROPERTY_ANY "Enable geoproperty=* - a geo-query on any GeoProperty of an entity, not one named (doc/geo-queries.md)" ON)

# Group: Security - who sent a request, whether it may, and the policies that decide
option(COR_FEATURE_AUTH            "Enable auth plugins - who sent a request and whether it may (--auth; fdsc.so: the FIWARE Data Space Connector's tokens and policies, doc/authorization.md)" ON)
option(COR_FEATURE_AUTH_OIDC       "Enable oidc.so - an OpenID provider's access tokens (Keycloak, ...), their roles reading or writing (--auth oidc, doc/authorization.md)" ON)
option(COR_FEATURE_AUTH_METADATA   "Enable the resource's metadata (RFC 9728): GET /.well-known/oauth-protected-resource - how a client gets a token the auth plugin takes - and resource_metadata in every 401" ON)
option(COR_FEATURE_POLICY_API    "Enable the ODRL-PAP's /policy API on a port of its own (--policyApiPort): the policies fdsc.so reads, held by the broker (doc/authorization.md)" ON)

# Group: Beyond NGSI-LD - Service Execution, the user-defined TemporalProperty, and what a bridge plugin can do in the broker
option(COR_FEATURE_SERVICE_EXECUTION "Enable Service Execution - service registrations, executions, executors (ETSI GR CIM-055)" ON)
option(COR_FEATURE_DATA_CHANNELS "Enable DataChannels - a bridge endpoint whose samples are records (a CKAN row), each made into entities by its mapping (\"dataChannels\" in --bridgeConfig, GET /ngsi-ld/v1/dataChannels, doc/bridge-channels.md)" ON)
option(COR_FEATURE_ASSET_CHANNELS "Enable AssetChannels - a bridge endpoint whose data is a model (OPC UA objects, an AAS shell and its submodels), made into a graph of entities by its mapping (\"assetChannels\" in --bridgeConfig, GET /ngsi-ld/v1/assetChannels, doc/asset-channels.md)" ON)
option(COR_FEATURE_ASSET_CHANNEL_SERVICES "Enable an AssetChannel's operations as services - each operation of its model (an AAS Operation) a Service Registration of the entity it is in, executed by the bridge; kept as the model changes (doc/asset-channels.md)" ON)
option(COR_FEATURE_CHANNEL_STATUS_IN "Enable BridgeBroker.channelStatusIn (bridge ABI 12) - a bridge plugin reports whether a Channel carries, and why not, as the Channel's status and statusReason" ON)
option(COR_FEATURE_CHANNEL_CRUD "Enable Channel, DataChannel and AssetChannel CRUD - POST, PATCH and DELETE /ngsi-ld/ex/v1/channels, /ngsi-ld/ex/v1/dataChannels and /ngsi-ld/ex/v1/assetChannels, stored in the database and brought up at every start (doc/bridge-channels.md)" ON)
option(COR_FEATURE_BRIDGE_CRUD "Enable Bridge CRUD - POST, PATCH and DELETE /ngsi-ld/ex/v1/bridges: more Bridges of a loaded plugin (bridge ABI 17 bridgeAdd), stored in the database and brought up at every start; needs CHANNEL_CRUD (doc/bridge-channels.md)" ON)
option(COR_FEATURE_CHANNEL_CHECKS "Enable BridgeDriver.payloadCheck (bridge ABI 13) - a bridge plugin may refuse a client's write to an attribute one of its Channels or DataChannels maps (doc/bridge-channels.md)" ON)
option(COR_FEATURE_ADMIN_CONFIG "Enable GET /admin/config - every option the broker runs with: its value, default and where it came from, a secret masked (the admin API plugin)" ON)
option(COR_FEATURE_BRIDGE_INVENTORY "Enable GET /admin/bridges/{bridge}/inventory (bridge ABI 14) - what a bridge's transport can carry, for a mapping tool (c3's Configure)" ON)
option(COR_FEATURE_CHANNEL_WRITE_BACK "Enable DataChannel and AssetChannel write-back - channelDirection \"both\": a client's write to an attribute a DataChannel or an AssetChannel maps is published to the bridge first (a record fragment, a node's value), and stored only when the bridge takes it (doc/bridge-channels.md, doc/asset-channels.md)" ON)
option(COR_FEATURE_BRIDGE_HTTP_LISTEN "Enable BridgeBroker.httpListen (bridge ABI 16) - a port the broker serves for a bridge plugin, where a device is the client (an IoT Agent's southbound port): corHttp, in either HTTP server build" ON)
option(COR_FEATURE_TEMPORAL_PROPERTY "Enable the user-defined TemporalProperty - an Attribute whose value is a time: dateTime, date or time, stored as an int64 (doc/temporal-property.md)" ON)

# Group: Protocols - the API over something else than HTTP
#
# COR_PROTOCOL must match corRest's COR_WITH_COR_PROTOCOL (which leaves corRestCor.c out of the lib); the
# makefile drives both from that one variable, as it does ICU_COLLATION. The codec stays either way:
# corDB's log is written in it.
#
option(COR_FEATURE_COR_PROTOCOL    "Enable cor:// - the binary NGSI-LD protocol: served on --corPort, and forwarding to a registration whose endpoint is cor://" ON)
option(COR_FEATURE_TRANSPORTS      "Enable transport plugins - the API over another protocol (--transports; ws.so)" ON)
option(COR_FEATURE_HA_RUNS         "Enable the runs' heartbeat under --high-availability - each instance's run in the store's \"runs\" documents, and the WebSocket subscriptions of an instance gone deleted by the others (doc/high-availability.md)" ON)
option(COR_FEATURE_HA_PEERS        "Enable --high-availability peers - the broker that writes a subscription, registration or @context pushes the change to the other brokers of the group over cor:// and answers once they have it; any MongoDB, no change stream needed (doc/high-availability.md)" ON)
option(COR_FEATURE_SSE             "Enable Server-Sent Events - a subscription made on its own event stream (doc/sse.md)" ON)
option(COR_FEATURE_NOTIFY_ASYNC    "Enable the notification sender - HTTP notifications sent by threads of their own, many on their way at once, the thread that served the write not waiting for receivers (--notifyThreads, doc/options.md)" ON)

# Group: Operations - running the broker: its admin API, metrics and health probes
option(COR_FEATURE_ADMIN_API       "Build the admin API plugin"                                 ON)
option(COR_FEATURE_METRICS         "Enable Prometheus metrics via corProm (adds /admin/metrics)"  ON)
option(COR_FEATURE_LOG_LINES       "Enable the log kept in memory (--logLines) and GET /admin/log/lines - the broker's recent log through the admin API, whatever --logTo is (the admin API plugin)" ON)
option(COR_FEATURE_LOG_TRIM        "Enable the log file kept in bounds (--logTrimAt, --logTrimTo, --logTrimKeep, --logTrimKeepFor): trimmed when its disk is full to a limit and on request (POST /admin/log/trim), the trimmed-off lines kept gzipped (GET /admin/log/trimmed) - doc/log-file.md; zlib" ON)
option(COR_FEATURE_PROBES          "Enable probes - what the code decided, for the functional tests: GET /admin/probes (the admin API plugin), src/lib/probe/probe.h" ON)
option(COR_FEATURE_HEALTH        "Enable the health port (--healthPort): /live, /ready and a report, on a thread of its own" ON)

# Group: Stores and tools - the plugins and programs built beside the broker
option(COR_FEATURE_MONGOC          "Build the mongoc DB plugin"                                 ON)
option(COR_FEATURE_CORDB           "Build the corDB DB plugins: corDB.so (--database corDB, the store in the broker's process) and ramDB.so (--database ramDB, corDB in RAM only) - the corDB repository, built by the makefile (COR_WITH_CORDB); off, the broker refuses --database corDB and ramDB" ON)
option(COR_FEATURE_TROE_CORDB      "corDB's own temporal history (--troe corDB, with --database corDB): corDB.so with its TRoE part - off, corDB keeps no history and --troe corDB is not offered" ON)
option(COR_FEATURE_TROE_TIMESCALE  "Build the timescale TRoE plugin: the temporal history in PostgreSQL/TimescaleDB (--troe timescale; libpq) - off, --troe timescale is not offered" ON)
option(COR_FEATURE_TROE_MONGOC     "Build the mongoc TRoE plugin: the temporal history in MongoDB, its attribute instances in a time-series collection (--troe mongoc; libmongoc) - off, --troe mongoc is not offered" ON)
option(COR_FEATURE_Q_PREFILTER     "Enable the q pre-filter of the mongoc plugin: a value term is served by an index on <attr>.@none.value, the entities with a datasetId instance marked (@dsAttrs, storage format 2)" ON)
option(COR_FEATURE_DB_COROUTINES  "Enable --dbCoroutines (mongoc): a request that waits for MongoDB runs as a coroutine of the builtin HTTP server's loop, its waits through corRestWaitFd (doc/coroutines.md)" ON)
option(COR_FEATURE_ENTITY_CACHE    "Enable --entityCache: entities read by id kept in RAM in front of a store that is not in the broker (mongoc)" ON)
option(COR_FEATURE_DB_INDEXES     "Enable declared indexes: the attributes whose q an index of the store serves - the store plugin's --dbValueIndexes (mongoc, corDB) and the admin API's /admin/indexes; timescale's --troeValueIndexes and /admin/troeIndexes" ON)
option(COR_FEATURE_MIGRATE           "Build coraine-import - a migration stream (from another broker's database) written into the stores (doc/migration.md)" ON)

#
# Emit a compile-time define for EVERY feature - 1 when on, 0 when off, never
# absent. So the source says `#if COR_FEATURE_X`, not `#ifdef`, and combined
# with -Wundef (below) a misspelt feature name is a compile error instead of a
# silently-false test that quietly compiles the code out.
#
# The same 0/1 also makes a feature usable as a plain C value - which is how
# coraineFeatures.c reports the build's feature set on --version and /version
# without fifteen #ifdefs.
#
set(COR_FEATURES ENTITY_CACHE SUBSCRIPTIONS REGISTRATIONS GEOQ GEOPROPERTY_ANY TEMPORAL_PROPERTY CONTEXT_HOSTING MONGOC CORDB TROE_CORDB TROE_TIMESCALE TROE_MONGOC ADMIN_API METRICS AUTH POLICY_API COR_PROTOCOL TRANSPORTS HA_RUNS HA_PEERS SERVICE_EXECUTION SNAPSHOT_WRITE SNAPSHOT_SUBSCRIPTIONS MIGRATE HEALTH RESPONSE_BUDGET AUTO_ENTITY_MAP CHANNEL_STATUS_IN CHANNEL_CHECKS CHANNEL_CRUD BRIDGE_CRUD CHANNEL_WRITE_BACK BRIDGE_INVENTORY BRIDGE_HTTP_LISTEN ADMIN_CONFIG DATA_CHANNELS ASSET_CHANNELS ASSET_CHANNEL_SERVICES ICU_COLLATION TIMEPOINT TEMPORAL_ENTITY_MAP AUTH_OIDC AUTH_METADATA SSE NOTIFY_ASYNC Q_PREFILTER DB_INDEXES DB_COROUTINES PROBES LOG_LINES LOG_TRIM)
#
# A subscription on a Snapshot is a subscription (SUBSCRIPTIONS), notified by the writes on the
# snapshot (SNAPSHOT_WRITE) - without either it is off, and reported off.
#
if (NOT COR_FEATURE_SUBSCRIPTIONS OR NOT COR_FEATURE_SNAPSHOT_WRITE)
  set(COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS OFF)
endif()

#
# A Bridge's DELETE takes its Channels with it: Bridge CRUD is Channel CRUD's.
#
if (NOT COR_FEATURE_CHANNEL_CRUD)
  set(COR_FEATURE_BRIDGE_CRUD OFF)
endif()

#
# corDB's history is kept in the corDB store: without corDB, no --troe corDB.
#
if (NOT COR_FEATURE_CORDB)
  set(COR_FEATURE_TROE_CORDB OFF)
endif()

#
# A broker keeps its entities in a current-state store - mongoc or corDB: one of them is built.
#
if ((NOT COR_FEATURE_MONGOC) AND (NOT COR_FEATURE_CORDB))
  message(FATAL_ERROR "MONGOC=OFF and CORDB=OFF: no current-state store - the broker keeps its entities in mongoc (MongoDB) or corDB; build at least one")
endif()

#
# The runs' heartbeat is about the WebSocket connections' subscriptions: without TRANSPORTS, no runs.
#
if (NOT COR_FEATURE_TRANSPORTS)
  set(COR_FEATURE_HA_RUNS OFF)
endif()

#
# The peers push over cor://, and keep the group's members in MongoDB: without either, no peers.
#
if ((NOT COR_FEATURE_COR_PROTOCOL) OR (NOT COR_FEATURE_MONGOC))
  set(COR_FEATURE_HA_PEERS OFF)
endif()

#
# A subscription on its event stream is a subscription: without SUBSCRIPTIONS, no event streams.
#
if (NOT COR_FEATURE_SUBSCRIPTIONS)
  set(COR_FEATURE_SSE OFF)
endif()

#
# The notification sender sends notifications: without SUBSCRIPTIONS, no sender.
#
if (NOT COR_FEATURE_SUBSCRIPTIONS)
  set(COR_FEATURE_NOTIFY_ASYNC OFF)
endif()

#
# The metrics (GET /admin/metrics, GET /metrics), the configuration (GET /admin/config), a bridge's
# inventory (GET /admin/bridges/{bridge}/inventory), the probes (GET /admin/probes) and the log lines (GET
# /admin/log/lines) are served by the admin
# API plugin and by nothing else: without it, their code is not built - and they are reported off.
#
if (NOT COR_FEATURE_ADMIN_API)
  set(COR_FEATURE_METRICS OFF)
  set(COR_FEATURE_ADMIN_CONFIG OFF)
  set(COR_FEATURE_BRIDGE_INVENTORY OFF)
  set(COR_FEATURE_PROBES OFF)
  set(COR_FEATURE_LOG_LINES OFF)
endif()

#
# Write-back is a DataChannel's and an AssetChannel's: without either there is nothing to write back through.
#
if ((NOT COR_FEATURE_DATA_CHANNELS) AND (NOT COR_FEATURE_ASSET_CHANNELS))
  set(COR_FEATURE_CHANNEL_WRITE_BACK OFF)
endif()

#
# An AssetChannel's operations as services: an AssetChannel's (ASSET_CHANNELS), as Service Registrations (SERVICE_EXECUTION).
#
if (NOT COR_FEATURE_ASSET_CHANNELS OR NOT COR_FEATURE_SERVICE_EXECUTION)
  set(COR_FEATURE_ASSET_CHANNEL_SERVICES OFF)
endif()

#
# oidc.so is an auth plugin, and the resource's metadata is the auth plugins' (src/lib/auth): without
# them, nothing would load the one or serve the other.
#
if (NOT COR_FEATURE_AUTH)
  set(COR_FEATURE_AUTH_OIDC OFF)
  set(COR_FEATURE_AUTH_METADATA OFF)
endif()

#
# The policy API listens on a port of its own, and only libmicrohttpd has a second listener (corRestListen):
# with the built-in HTTP server alone it is off. With both (COR_HTTP_SERVER=both) it is in, and the broker
# refuses to start with it on the built-in one (--httpServer builtin with --policyApiPort). COR_HTTP_SERVER is
# read here before its block below gives it its default - unset is mhd.
#
if (DEFINED COR_HTTP_SERVER AND COR_HTTP_SERVER STREQUAL "builtin")
  set(COR_FEATURE_POLICY_API OFF)
endif()

foreach(feature ${COR_FEATURES})
  if (COR_FEATURE_${feature})
    add_compile_definitions(COR_FEATURE_${feature}=1)
    message(STATUS "Feature ${feature}: ON")
  else()
    add_compile_definitions(COR_FEATURE_${feature}=0)
    message(STATUS "Feature ${feature}: OFF")
  endif()
endforeach()

#
# What cmake knows about this build that the makefile cannot: the flavour and the
# compiler it actually chose. GET /build reports both. The git sha and the build
# timestamp come the other way, from the makefile, in coraineBuild.h - each fact
# from whoever knows it rather than one of them guessing.
#
add_compile_definitions(CORAINE_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
add_compile_definitions(CORAINE_BUILD_COMPILER="${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}")

#
# Compiler flags
#
#
# -Wvla: a request runs on a coroutine's stack (256 KiB) - an array as long as something a client sent does not go there
#
set(CMAKE_C_FLAGS         "-Wall -Werror -Wundef -Wvla -fPIC -DLOG_ON")
#
# A release build's flags - COR_C_FLAGS_RELEASE where the caller gives them (`make pgo` adds the
# profile flags there). Not CMAKE_C_FLAGS_RELEASE: the set() below shadows whatever -D gives that
# one, and `make pgo` had been passing its profile flags there - linked with -fprofile-generate, the
# broker's own objects were compiled without it, so neither instrumented nor profile-guided.
#
if (NOT DEFINED COR_C_FLAGS_RELEASE)
  set(COR_C_FLAGS_RELEASE "-O2 -g")
endif()
set(CMAKE_C_FLAGS_RELEASE  "${COR_C_FLAGS_RELEASE}")
set(CMAKE_C_FLAGS_DEBUG    "-g -DDEBUG -DCOR_T_ON")
#
# COR_T_ON: traces (COR_T, and the libraries' COR_LIB_T) are compiled in - Debug and
# Coverage. A Release build has none: they are compiled away (corLog.h), and a trace
# level asked for there has nothing to turn on (coraine.c says so at start).
#
#
# -fprofile-update=atomic, because this broker is thread-per-connection.
#
# gcov's counters are ordinary non-atomic increments by default. Two connections
# executing the same line at the same time then race on one counter: increments are
# LOST, and a counter can end up NEGATIVE, which is not a curiosity - gcovr treats a
# negative count as fatal, and the nightly of 2026-08-25 spent fifty minutes and
# produced no report because of one negative BRANCH count.
#
# The pinned gcovr (>= 8.3, see corLibs/docker/Dockerfile.ci-nightly) survives that
# with --gcov-ignore-parse-errors, but surviving is not the same as being right: the
# lost increments are silent, and they only ever bias coverage DOWNWARDS. Atomic
# updates make the numbers correct, which is the point of measuring them.
#
# It is not free - an atomic add costs more than an add - but it is confined to this
# build type. Release and Debug never see it, and the nightly's performance job
# measures a release build, so no recorded figure can move.
#
set(CMAKE_C_FLAGS_COVERAGE "-g -O0 --coverage -fprofile-update=atomic -DCOR_T_ON")

#
# Cor-Libs / k-libs live in sibling repos (one .a per repo), linked statically.
#
#
# The version lives in ONE place: src/app/coraine/coraineVersion.h, which is
# what the broker itself compiles in. Everything that needs to report a version
# reads it from here. Hand-kept copies drift - this project had four, and the
# broker was announcing 0.3 in its User-Agent while /admin/version said 0.2.0.
#
FILE(STRINGS ${PROJECT_SOURCE_DIR}/src/app/coraine/coraineVersion.h _cor_version_line
     REGEX "^#define[ \t]+CORAINE_VERSION[ \t]+\"")
STRING(REGEX REPLACE "^#define[ \t]+CORAINE_VERSION[ \t]+\"([^\"]+)\".*" "\\1"
       CORAINE_VERSION "${_cor_version_line}")
IF(NOT CORAINE_VERSION)
  MESSAGE(FATAL_ERROR "could not read CORAINE_VERSION from src/app/coraine/coraineVersion.h")
ENDIF()
MESSAGE(STATUS "coraine version: ${CORAINE_VERSION}")

set(COR_LIBS_DIR ${PROJECT_SOURCE_DIR}/..)

include_directories(${COR_LIBS_DIR})
include_directories(${PROJECT_SOURCE_DIR}/src/lib)
include_directories(${PROJECT_SOURCE_DIR}/src/app/coraine)
include_directories(${PROJECT_SOURCE_DIR}/src/plugins)

#
# The DB / TRoE plugin interface stamp (tools/dbAbiStamp.sh; doc/plugin-architecture.md, "The DB plugin
# interface stamp"): a hash of the headers the broker and its DB / TRoE plugins share structs through.
# Generated into the build tree on EVERY build - a header edit needs no reconfigure - and rewritten only
# when it changed, so only what includes it recompiles. The broker's pluginLoader.c (coraineDbAbi) and
# every DB / TRoE plugin's shared/dbPluginAbi.c (dbPluginAbi) include it; their targets depend on this one.
#
set(COR_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
include_directories(${COR_GENERATED_DIR})
add_custom_target(dbAbiStamp
  COMMAND ${CMAKE_COMMAND} -E env COR_LIBS=${COR_LIBS_DIR} ${PROJECT_SOURCE_DIR}/tools/dbAbiStamp.sh --header ${COR_GENERATED_DIR}/dbAbiStamp.h
  BYPRODUCTS ${COR_GENERATED_DIR}/dbAbiStamp.h
  VERBATIM
)

#
# The API plugin interface stamp: the same script with --api, on the headers the broker and its API plugins
# share state through (CorNgsild, CorRestState, ApiPlugin). pluginLoader.c (coraineApiAbi) and every API
# plugin's shared/apiPluginAbi.c (apiPluginAbi) include it.
#
add_custom_target(apiAbiStamp
  COMMAND ${CMAKE_COMMAND} -E env COR_LIBS=${COR_LIBS_DIR} ${PROJECT_SOURCE_DIR}/tools/dbAbiStamp.sh --api --header ${COR_GENERATED_DIR}/apiAbiStamp.h
  BYPRODUCTS ${COR_GENERATED_DIR}/apiAbiStamp.h
  VERBATIM
)

set(COR_STATIC_LIBS
  ${COR_LIBS_DIR}/corRest/libcorRest.a
  ${COR_LIBS_DIR}/corNgsild/libcorNgsild.a
  ${COR_LIBS_DIR}/corJsonld/libcorJsonld.a
  ${COR_LIBS_DIR}/corPlugin/libcorPlugin.a
  ${COR_LIBS_DIR}/corBridge/libcorBridge.a
  ${COR_LIBS_DIR}/corProm/libcorProm.a
  ${COR_LIBS_DIR}/corJson/libcorJson.a
  ${COR_LIBS_DIR}/corTree/libcorTree.a
  ${COR_LIBS_DIR}/corArgs/libcorArgs.a
  ${COR_LIBS_DIR}/corLog/libcorLog.a
  ${COR_LIBS_DIR}/corHash/libcorHash.a
  ${COR_LIBS_DIR}/corAlloc/libcorAlloc.a
  ${COR_LIBS_DIR}/corBase/libcorBase.a
)

#
# System libraries
#
#
# COR_HTTP_SERVER - which HTTP server this build carries.
#
#   mhd      libmicrohttpd, an external shared library built from source in the
#            Dockerfile and mapped by every broker process
#   builtin  the epoll server in corRest, no external dependency
#   both     the two, the broker running one of them: --httpServer mhd|builtin (CORAINE_HTTPSERVER),
#            libmicrohttpd by default. corRest calls through the table of the one selected
#            (corRestBackendTable.h); a build with one server calls it directly.
#
# NOT a COR_FEATURE_* boolean: those answer "is this capability in the build",
# and this is a choice between two implementations of a capability that is
# always in it. A boolean would have to be read as "MHD = off means... what?"
# and would have nowhere to go if a third implementation ever arrives.
#
# It still emits a 0/1 PAIR rather than a name, so the source reads
# `#if COR_HTTP_SERVER_MHD` and -Wundef catches a misspelling - the same
# discipline as the feature flags.
#
set(COR_HTTP_SERVER "mhd" CACHE STRING "HTTP server implementation: mhd | builtin | both")
set_property(CACHE COR_HTTP_SERVER PROPERTY STRINGS mhd builtin both)

if (COR_HTTP_SERVER STREQUAL "mhd")
  add_compile_definitions(COR_HTTP_SERVER_MHD=1 COR_HTTP_SERVER_BUILTIN=0)
elseif (COR_HTTP_SERVER STREQUAL "builtin")
  add_compile_definitions(COR_HTTP_SERVER_MHD=0 COR_HTTP_SERVER_BUILTIN=1)

  #
  # corHttp is a static archive of its own and NOT folded into libcorRest.a - an
  # archive cannot contain another one - so the built-in flavour links both.
  # Appended AFTER corRest, because corRest is what calls into it and the linker
  # resolves an archive against what is still undefined when it reaches it.
  #
  list(APPEND COR_STATIC_LIBS ${COR_LIBS_DIR}/corHttp/libcorHttp.a)
elseif (COR_HTTP_SERVER STREQUAL "both")
  add_compile_definitions(COR_HTTP_SERVER_MHD=1 COR_HTTP_SERVER_BUILTIN=1)
  list(APPEND COR_STATIC_LIBS ${COR_LIBS_DIR}/corHttp/libcorHttp.a)   # after corRest, as for builtin
else()
  message(FATAL_ERROR "COR_HTTP_SERVER must be 'mhd', 'builtin' or 'both', not '${COR_HTTP_SERVER}'")
endif()

#
# A bridge's port (COR_FEATURE_BRIDGE_HTTP_LISTEN) is a corHttp server of its own, whichever server the
# API is on: the libmicrohttpd build links corHttp for it too
#
if (COR_FEATURE_BRIDGE_HTTP_LISTEN AND COR_HTTP_SERVER STREQUAL "mhd")
  list(APPEND COR_STATIC_LIBS ${COR_LIBS_DIR}/corHttp/libcorHttp.a)
endif()
message(STATUS "HTTP server: ${COR_HTTP_SERVER}")

# GET /build and --version report the servers built and the one running from COR_HTTP_SERVER_MHD/_BUILTIN
# (coraineFeatures.c: coraineHttpServers, coraineHttpServer).

#
# COR_OPTIMIZE - what the build spends its RAM on. One or the other, speed the default.
#
#   speed  one malloc arena per thread (glibc's default)
#   size   one malloc arena for the process, for small hardware (doc/building-details.md#cor_optimize);
#          MALLOC_ARENA_MAX, when set, still decides
#
# The worker pool is the same in both. A choice between two, as COR_HTTP_SERVER, so a
# 0/1 pair for #if, and the name for --version and GET /build.
#
set(COR_OPTIMIZE "speed" CACHE STRING "What the defaults spend RAM on: speed | size")
set_property(CACHE COR_OPTIMIZE PROPERTY STRINGS speed size)

if (COR_OPTIMIZE STREQUAL "speed")
  add_compile_definitions(COR_OPTIMIZE_SPEED=1 COR_OPTIMIZE_SIZE=0)
elseif (COR_OPTIMIZE STREQUAL "size")
  add_compile_definitions(COR_OPTIMIZE_SPEED=0 COR_OPTIMIZE_SIZE=1)
else()
  message(FATAL_ERROR "COR_OPTIMIZE must be 'speed' or 'size', not '${COR_OPTIMIZE}'")
endif()
message(STATUS "Optimized for: ${COR_OPTIMIZE}")
add_compile_definitions(CORAINE_OPTIMIZE="${COR_OPTIMIZE}")

set(COR_DYNAMIC_LIBS ssl crypto pthread dl m)
if (COR_FEATURE_LOG_TRIM)
  list(APPEND COR_DYNAMIC_LIBS z)                 # the trimmed-off log lines, gzipped (src/lib/logTrim)
endif()

# The one library the builtin server exists to remove. Linked only when the build
# carries libmicrohttpd (mhd, both) - which is what makes `ldd coraine` the check
# that the switch actually worked.
if (NOT COR_HTTP_SERVER STREQUAL "builtin")
  list(APPEND COR_DYNAMIC_LIBS microhttpd)
endif()

#
# The link half of COR_FEATURE_ICU_COLLATION, declared with the other features
# above (it has to be, to reach the COR_FEATURES loop that emits its 0/1 and
# reports it on --version). This adds the ICU libs to the final broker link when
# it is on; corNgsild's COR_WITH_ICU selects the code path that calls them.
#
if (COR_FEATURE_ICU_COLLATION)
  find_package(ICU REQUIRED COMPONENTS i18n uc data)
  list(APPEND COR_DYNAMIC_LIBS ICU::i18n ICU::uc ICU::data)
  message(STATUS "  ICU_COLLATION is ON - linking ICU ${ICU_VERSION}")
endif()

if (CMAKE_BUILD_TYPE STREQUAL "Coverage")
  set(CMAKE_EXE_LINKER_FLAGS    "${CMAKE_EXE_LINKER_FLAGS} --coverage")
  set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} --coverage")
endif()

#
# Subdirectories
#
ADD_SUBDIRECTORY(src/lib/db)
ADD_SUBDIRECTORY(src/lib/ha)
ADD_SUBDIRECTORY(src/lib/troe)
ADD_SUBDIRECTORY(src/lib/plugin)
ADD_SUBDIRECTORY(src/lib/startup)
ADD_SUBDIRECTORY(src/lib/bridge)
if (COR_FEATURE_TRANSPORTS)
  ADD_SUBDIRECTORY(src/lib/transport)
endif()
if (COR_FEATURE_SSE)
  ADD_SUBDIRECTORY(src/lib/sse)
endif()
if (COR_FEATURE_AUTH)
  ADD_SUBDIRECTORY(src/lib/auth)
endif()
if (COR_FEATURE_POLICY_API)
  ADD_SUBDIRECTORY(src/lib/policyApi)
endif()
if (COR_FEATURE_METRICS)
  ADD_SUBDIRECTORY(src/lib/metrics)
endif()
if (COR_FEATURE_PROBES)
  ADD_SUBDIRECTORY(src/lib/probe)
endif()
if (COR_FEATURE_LOG_TRIM)
  ADD_SUBDIRECTORY(src/lib/logTrim)
endif()
if (COR_FEATURE_SERVICE_EXECUTION)
  ADD_SUBDIRECTORY(src/lib/serviceExecution)
endif()
ADD_SUBDIRECTORY(src/lib/serviceRoutines)
if (COR_FEATURE_MIGRATE)
  ADD_SUBDIRECTORY(src/lib/migrate)
endif()
ADD_SUBDIRECTORY(src/lib/linkedEntities)
if (COR_FEATURE_REGISTRATIONS)
  ADD_SUBDIRECTORY(src/lib/forwarding)
endif()
ADD_SUBDIRECTORY(src/plugins/temporal/none)
if (COR_FEATURE_TROE_TIMESCALE)
  ADD_SUBDIRECTORY(src/plugins/temporal/timescale)
endif()
if (COR_FEATURE_TROE_MONGOC)
  ADD_SUBDIRECTORY(src/plugins/temporal/mongoc)
endif()

if (COR_FEATURE_MONGOC)
  ADD_SUBDIRECTORY(src/plugins/currentState/mongoc)
endif()

if (COR_FEATURE_ADMIN_API)
  ADD_SUBDIRECTORY(src/plugins/api/admin)
endif()

#
# The loopback bridge. Not a transport - it hands back what it is given, from a
# thread of its own, which is the one property of a real bridge the broker has
# to survive. It is what lets the bridge seam be tested with no transport
# library present, and it is the reference a new bridge is written against.
#
ADD_SUBDIRECTORY(src/plugins/bridge/loopback)

#
# ws - WebSocket as a transport of the broker's API (--transports ws, doc/websocket.md)
#
if (COR_FEATURE_TRANSPORTS)
  ADD_SUBDIRECTORY(src/plugins/transport/ws)
endif()

#
# The auth plugins (an access token checked by corRest's corRestJwt, in the broker): fdsc - the FIWARE Data Space Connector's
# security inside the broker (--auth fdsc); oidc - an OpenID provider's tokens and roles (--auth oidc).
# doc/authorization.md
#
if (COR_FEATURE_AUTH)
  ADD_SUBDIRECTORY(src/plugins/auth/fdsc)
endif()
if (COR_FEATURE_AUTH_OIDC)
  ADD_SUBDIRECTORY(src/plugins/auth/oidc)
endif()

ADD_SUBDIRECTORY(src/app/coraine)
if (COR_FEATURE_MIGRATE)
  ADD_SUBDIRECTORY(src/app/coraineImport)
endif()

#
# The test tools - corTestClient (was ftClient) and corRequest - are corTools' (a sibling repo), built
# by corLibs and installed into corLibs/bin, beside corTest.
#
