//
// FILE            coraine.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                              // bool, true, false
#include <stdio.h>                                // snprintf, fprintf
#include <stdlib.h>                               // _exit, getenv
#include <malloc.h>                               // mallopt, M_ARENA_MAX
#include <unistd.h>                               // pause, write, _exit
#include <signal.h>                               // signal, SIGINT, SIGTERM, SIGPIPE, sig_atomic_t
#include <semaphore.h>                            // sem_t, sem_init, sem_post, sem_wait
#include <string.h>                               // strcmp, memcpy, strpbrk, strerror
#include <errno.h>                                // errno
#include <time.h>                                 // time
#include <stdint.h>                               // uint32_t
#include <regex.h>                                // regex_t, regcomp, regfree
#include <ifaddrs.h>                              // getifaddrs, freeifaddrs, struct ifaddrs
#include <net/if.h>                               // IFF_LOOPBACK, IFF_UP, IFF_RUNNING, IFF_POINTOPOINT
#include <sys/socket.h>                           // AF_INET
#include <netinet/in.h>                           // struct sockaddr_in
#include <arpa/inet.h>                            // inet_ntop, ntohl, INET_ADDRSTRLEN
#include <errno.h>                                // errno

#include "corAlloc/corAlloc.h"                    // CorAlloc, corAllocBufferInit, corAllocThreadSafe
#include "corLog/corLog.h"                        // COR_I, COR_V, COR_X
#include "corLog/corLogGlobals.h"                  // corLogInfo, corLogVerbose
#include "corLog/corLogRing.h"                     // corLogRingInit
#include "corBase/corMemory.h"                     // corMalloc, corStrdup
#include "corBase/corCpuCount.h"                   // corCpuCount
#include "corBase/corBaseInit.h"                   // corBaseInit, corBaseTraceLevelsSet
#include "corBase/corDaemonize.h"                  // corDaemonize
#include "corBase/corOpenFilesLimit.h"             // corOpenFilesLimit
#include "corBase/corSizeText.h"                   // corSizeText
#include "corArgs/corArgs.h"                      // corArgsInit, corArgsParse, corArgsPeek, CorArg, CorArgsStatus, corArgsStatus, CORARGS_END, corArgsUsage
#include "corPlugin/corPlugin.h"                    // corPluginSetBaseDir, corPluginBaseDir, corPluginArgUpdate, corPluginRefused
#include "corRest/corRest.h"                        // corRestPrepare, corRestStart, corRestSetPrettySpaces, corRestSetPreServiceHook, corRestParamExtAdd
#include "corRest/corRestBackend.h"                  // corRestHttpLoopsSet, corRestConnectionMemorySet
#include "corRest/corRestStop.h"                     // corRestStop
#include "corRest/corRestOutHeader.h"                // corRestOutHeaderAdd
#include "corRest/corRestClient.h"                  // corRestClientInit, corRestClientTlsInsecureSet
#include "corRest/corRestClientAsync.h"             // corRestClientAsyncInit, corRestClientAsyncStop, corRestClientAsyncOn
#include "corJsonld/corJsonld.h"                    // corLdConcurrencySet, CORJSONLD_VERSION
#include "corJsonld/CorLdContext.h"                 // CorLdContext, CorLdContextKind
#include "corJsonld/CorLdContextCache.h"            // CorLdContextCache
#include "corJsonld/corLdCache.h"                   // corLdCacheInsert
#include "corJsonld/corLdContextParse.h"            // corLdContextFromObject

#include "corJson/CorJson.h"                      // CorJson
#include "corJson/corJsonCreate.h"                // corJsonCreate
#include "corJson/corJsonParse.h"                 // corJsonParse
#include "corTree/corTreeLookup.h"                // corTreeLookup
#include "corTree/corTreeBuilder.h"               // corTreeChildAdd, corTreeObject, corTreeBoolean, corTreeString
#include "corTree/corTreeClone.h"                 // corTreeClone
#include "corAlloc/corAlloc.h"                    // corAlloc
#include "corAlloc/corAllocStrdup.h"              // corAllocStrdup
#include "corAlloc/corAllocBufferReset.h"         // corAllocBufferReset
#include "corNgsild/LdSnapshotCache.h"                // ldSnapshotCacheDestroyHookSet, ldSnapshotRequestRelease
#include "corNgsild/ldQueryBody.h"                    // ldEntitySelectorsRequestRelease
#include "corNgsild/ldEntityMap.h"                    // ldEntityMapRequestRelease, ldEntityMapMaxBytes
#include "corNgsild/corNgsild.h"                    // ldInit, CORNGSILD_VERSION, ldParamsInit
#include "corNgsild/ldUrlWildcardCheck.h"          // ldUrlWildcardCheck
#include "corNgsild/ldHooks.h"                      // ldAcceptPrecondition
#include "corNgsild/ldNotifyDefer.h"               // ldNotifyDispatchPending
#include "corNgsild/ldSubscriptionNotify.h"        // ldSubStatusHook
#include "corNgsild/LdSubStatus.h"                // ldSubStatusToString
#include "corNgsild/ldRegCache.h"                  // ldRegCacheProbePending
#include "corNgsild/ldNotifyStatsHook.h"           // ldNotifyStatsHookSet
#include "corNgsild/ldLinkedEntitiesHook.h"        // ldLinkedEntitiesHookSet
#include "corNgsild/ldNotifyEntityRead.h"          // ldNotifyEntityReadSet
#include "linkedEntities/ldLinkedEntities.h"      // ldLinkedEntitiesNotifApiArray
#include "corNgsild/LdPernotCache.h"               // LdPernotCache, LdPernotItem
#include "corNgsild/LdTypeExpr.h"                   // ldTypeExprParse
#include "corNgsild/ldEntityMatch.h"                // ldEntityMatchTypePattern
#include "corNgsild/LdVocab.h"                      // LD_VOCAB_ENTITIES, LD_VOCAB_IS_ACTIVE, LD_VOCAB_STATUS
#include "corNgsild/ldPernotLoop.h"                // ldPernotLoopStart
#include "corNgsild/ldPeriodicLoop.h"              // ldPeriodicLoopStart, ldPeriodicLoopStop
#include "corNgsild/ldContextHost.h"               // ldContextHostReaperStart
#include "corNgsild/ldCsrSubNotify.h"              // ldCsrSubPeriodicLoopRegister, ldCsrSubDispatchPending
#include "corNgsild/ldTenantCaches.h"              // LdTenantCaches, LdTenantCachesFn
#include "corNgsild/ldCheckSubscription.h"         // ldSubEntityTypeExprsRelease
#include "corNgsild/ldStatsFlushLoop.h"            // ldStatsFlushLoopStart, ldStatsFlushLoopStop
#include "db/subStatsFlushAll.h"             // subStatsFlushAll
#include "corNgsild/CorNgsild.h"                  // corNgsild, ldCsourceAliasBase
#include "corNgsild/ldError.h"                     // ldError
#include "corNgsild/LdProblem.h"                    // LD_ERROR_LD_CONTEXT_NOT_AVAILABLE

#include "db/snapshotTenant.h"                     // snapshotItemDestroy, snapshotTenantsVisit
#include "db/DbDriver.h"                          // db, DB_OK
#include "db/DbQueryFilter.h"                     // DbQueryFilter
#include "db/dbInit.h"                            // dbStart
#include "db/dbClose.h"                           // dbClose
#include "db/Tenant.h"                            // tenantPreServiceHook, tenantApiName
#include "db/contextCache.h"                      // contextCacheReload
#include "ha/haInit.h"                            // haInit, haChannel
#if COR_FEATURE_ENTITY_CACHE
#include "db/entityCache.h"                       // entityCacheStart
#endif
#include "ha/haPeers.h"                           // haAckTimeoutMs, haPeersStop
#include "serviceRoutines/ldSnapshotRead.h"       // ldSnapshotWriteGuard

#include "troe/TroeDriver.h"                      // troe
#include "troe/troeInit.h"                        // troeStart, troeStop
#include "troe/troeDispatch.h"                    // troeDispatchPending
#include "db/dbExpiredEntities.h"                 // dbExpiredEntityDispatchPending

#include "plugin/ApiPlugin.h"                     // ApiPlugin, apiPlugins, apiPluginCount
#include "startup/startupCoreContext.h"            // startupCoreContext
#include "startup/startupDefaultUserContext.h"     // startupDefaultUserContext
#include "startup/startupLog.h"                    // startupLog
#include "startup/startupArena.h"                  // startupArena
#include "plugin/pluginLoader.h"                  // pluginStoresLoad, pluginLoadApi, pluginLoadBridges, pluginArgsAdd
#include "bridge/bridgeNotify.h"                  // bridgeNotifyInit
#include "corBridge/BridgeDriver.h"                // BridgeDriver, bridges, bridgeCount, BRIDGES_MAX
#if COR_FEATURE_AUTH
#include "auth/auth.h"                             // authLoad, authArgs, authInit, authAuthorize, authRelease, authClose
#endif
#if COR_FEATURE_TRANSPORTS
#include "transport/transport.h"                   // transportLoad, transportInit, transportStop
#endif
#if COR_FEATURE_SSE
#include "sse/sse.h"                               // sseInit, sseStreamCreate, sseLeftoversDelete, sseStop, sseMetricValues
#endif

#include "bridge/bridgeService.h"                   // bridgeServiceUpdateIn, bridgeServiceApplySet
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
#include "bridge/bridgeHttpListen.h"                // bridgeHttpListen, bridgeHttpListenStop
#endif
#if COR_FEATURE_SERVICE_EXECUTION
#include "serviceExecution/seExecution.h"            // seExecutionTick, seExecutionRetentionNs
#include "serviceExecution/seRequest.h"              // SE_PARAM_*
#endif
#include "bridge/channelCache.h"                  // channelCacheInit, channelCacheFirst, Channel
#include "bridge/bridgeInstance.h"                // channelHandOver, bridgeInstance*
#if COR_FEATURE_BRIDGE_CRUD
#include "bridge/bridgeApi.h"                     // bridgeStoredLoad
#endif
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/DataChannel.h"                   // DataChannel
#include "bridge/dataChannelCache.h"              // dataChannelFirst, dataChannelStatusSet, dataChannelsRelease
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetChannel.h"                  // AssetChannel
#include "bridge/assetChannelCache.h"             // assetChannelFirst, assetChannelStatusSet, assetChannelsRelease
#endif
#include "bridge/channelConfigLoad.h"             // channelConfigLoad, channelConfigPath
#include "bridge/channelPrePopulate.h"            // channelPrePopulate
#if COR_FEATURE_CHANNEL_CRUD
#include "bridge/channelApi.h"                  // channelStoredLoad
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/dataChannelApi.h"              // dataChannelStoredLoad
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/assetChannelApi.h"             // assetChannelStoredLoad
#endif
#endif
#include "bridge/bridgeSampleIn.h"                // bridgeSampleIn, bridgeSampleQualifiedIn
#include "bridge/bridgeGoal.h"                        // bridgeGoalEventIn
#include "bridge/bridgeServiceSync.h"             // bridgeReplyIn, bridgeSyncDefault, bridgeSyncTimeoutMs, bridgeRequestsReleasePending
#include "coraineTraceLevels.h"                    // CtBridge

#if COR_FEATURE_REGISTRATIONS
#include "forwarding/forwardingHttp.h"            // forwardingHttpRegister
#if COR_FEATURE_COR_PROTOCOL
#include "forwarding/forwardingCor.h"             // forwardingCorRegister
#endif
#endif

#include "corBase/corCo.h"                      // corCoCurrent
#include "corRest/corRestWait.h"                // corRestWaitFd
#if COR_FEATURE_COR_PROTOCOL
#include "corRest/corRestCor.h"                   // corRestCorInit, corRestCorListen - cor:// serves with or without registrations
#include "corNgsild/ldBinCodec.h"                 // ldBinCodec, ldBinNamespaceV
#include "corNgsild/CorTerm.h"                    // CorTermLast
#endif

#if COR_FEATURE_METRICS
#include "metrics/metrics.h"                      // metricsInit, metricsPreService, metricsPostResponse, metricsNotificationSent, metricsCsrNotificationSent
#endif

#include "coraineFeatures.h"                      // coraineFeatures
#include "ngsildServices.h"                       // ngsildCoreServices, serviceBuild
#include "crashReport.h"                          // crashReportInstall
#include "inlineDispatch.h"                                  // inlineDispatchInit
#include "memoryBudget.h"                                    // memoryBudgetInit, memoryBudgetAdmit
#include "storePause.h"                                      // storePauseAdmit, storePauseValues
#if COR_FEATURE_LOG_TRIM
#include "logTrim/logTrim.h"                                 // logTrimInit, logTrimLimitsSet
#endif
#if COR_FEATURE_HEALTH
#include "health.h"                                          // healthStart, healthRequestEnd, ...
#endif
#if COR_FEATURE_POLICY_API
#include "policyApi/policyApi.h"                             // policyApiStart
#endif
#include "serviceRoutines/getEntities.h"                     // autoEntityMaps, AutoEntityMaps, GET_ENTITIES_PARAM_PAGE
#if COR_FEATURE_RESPONSE_BUDGET
#include "serviceRoutines/responseBudget.h"                  // responseBudgetBytes
#endif



// -----------------------------------------------------------------------------
//
// contextOwner / contextSleep - corLdConcurrencySet: who asks for an @context, and how to wait for it
//
// On a coroutine the asker is the request, not the thread - other requests run on the same thread
// (doc/coroutines.md) - and a wait for another's download must yield, not stop the thread the download
// runs on: corRestWaitFd with no fd is a timer, a yield inside a coroutine and a poll() elsewhere.
//
static uintptr_t contextOwner(void)
{
  CorCo* coP = corCoCurrent();

  return (coP != NULL) ? (uintptr_t) coP : (uintptr_t) pthread_self();
}

static void contextSleep(int ms)
{
  corRestWaitFd(-1, 0, ms, NULL);
}



#include "coraineVersion.h"                      // CORAINE_VERSION
#if !COR_FEATURE_GEOQ
#include "serviceRoutines/geoNotInThisBuild.h"       // geoQueryRefused, geoQRefused
#endif



// -----------------------------------------------------------------------------
//
// Command line arguments
//
unsigned short port         = 1026;
#if COR_FEATURE_COR_PROTOCOL
unsigned short corPort      = 0;           // cor:// - the binary API (0: off)
#endif
char*          dbName       = COR_FEATURE_MONGOC ? "mongoc" : "corDB";   // the one built when only one is
char*          troeName     = "none";
char*          apiNames     = NULL;
char*          bridgeNames  = NULL;
char*          reservedTenants = NULL;
#if COR_FEATURE_TRANSPORTS
char*          transportNames = NULL;
#endif
#if COR_FEATURE_SSE
int            sseStreams     = 1000;
#endif
#if COR_FEATURE_NOTIFY_ASYNC
int            notifyThreads  = -1;     // --notifyThreads: the notification sender's threads (-1: one per two CPUs; 0: none - sent by the request's thread)
#if COR_FEATURE_NOTIFY_ASYNC
static bool    notifySenderLocal = false;   // the default (-1) on one CPU, the built-in server on one loop: the sender on that loop
#endif
int            notifyInFlight = 128;    // --notifyInFlight: a sender thread's notifications on their way at once
int            notifyQueue    = 20000;  // --notifyQueue: a sender thread's notifications held, waiting and on their way
#endif
#if COR_FEATURE_AUTH
char*          authName     = NULL;
#endif
char*          bridgeConfig = NULL;
unsigned int   prettySpaces = 0;
bool           notifyValueChangeOnly = false;
bool           fg           = false;   // -fg: removed in 0.8.0 (the foreground is the default) - refused at start, with the reason
bool           daemonMode   = false;   // --daemon/-bg: detach from the terminal (corDaemonize)
char*          logDir       = "/var/log/coraine";
char*          logTo        = "stdout";
#if COR_FEATURE_LOG_LINES
int            logLines     = 256;          // KiB of the log kept in memory for GET /admin/log/lines (0: none)
#endif
#if COR_FEATURE_LOG_TRIM
int            logTrimAt      = 90;         // % full the log file's disk may get before the log is trimmed (0: never)
int            logTrimTo      = 85;         // % full a trim brings the disk under (or the log to half its size)
int            logTrimKeep    = 10000;      // the newest lines a trim always keeps
int            logTrimKeepFor = 86400;      // seconds the trimmed-off lines are kept, gzipped (0: not kept)
#endif
bool           versionOnly  = false;   // --version: handled before corArgsInit; in the table so --usage lists it
int            poolSize     = 0;
int            httpLoops    = 0;   // 0: auto - see the corCpuCount call in main()
int            httpConnectionMemory = 12;   // kB - libmicrohttpd's pool per connection (doc/performance.md)
char*          corsOrigin   = NULL;
int            corsMaxAge   = 86400;
char*          defaultUserContext  = NULL;
char*          csourceAlias = NULL;
char*          httpEndpoint = NULL;
char*          contextSourceExtras = NULL;  // path to a JSON file (§ 5.2.6.5.6)
char*          traceLevels  = NULL;
bool           noSplitEntities = false;
bool           subSplitEntities = false;    // --subSplitEntities: a Subscription's splitEntities default (§ 5.2.6.5.2)
bool           orderDistributed = false;
bool           distributed     = false;     // --distributed: opt-in distributed operations (like TRoE)
bool           highPrecision   = false;     // --high-precision/-hp: 9-digit (ns) timestamps vs default 6 (µs, §5.2.2.4)
bool           asyncSnapshot   = false;
bool           insecureNotif   = false;     // accept self-signed certs on TLS notifications/forwards
bool           https           = false;     // --https: the API over TLS - libmicrohttpd's, with --key and --cert
char*          httpsKey        = NULL;      // --key: the server's private key, a PEM file
char*          httpsCert       = NULL;      // --cert: the server's certificate (chain), a PEM file
bool           noInline        = false;     // hand every request to a worker (see inlineDispatch.h)
#if COR_FEATURE_ENTITY_CACHE
int            entityCacheMiB  = 0;         // 0: no entity cache
#endif
int            memoryLimit     = 0;         // MiB; 0: 85% of the cgroup limit, or of the machine's RAM (see memoryBudget.h)
#if COR_FEATURE_POLICY_API
unsigned short policyApiPort   = 0;         // 0: no policy API (see policyApi.h)
char*          policyApiHost   = NULL;      // where it listens - 127.0.0.1: this machine only
#endif
#if COR_FEATURE_HEALTH
unsigned short healthPort      = 0;         // 0: no health port (see health.h)
int            healthStallTimeout = 30;     // seconds a request may be in flight with none finishing before /live answers 503
#endif
int            maxRequestSize  = 2;          // MiB; § 6.3.2 413 threshold (0 = no cap)
#if COR_FEATURE_RESPONSE_BUDGET
int            maxResponseSize = -1;         // MiB; the byte budget of an entity query (0 = none; -1 = 1/16 of the memory budget - see responseBudget.h)
#endif
#if COR_FEATURE_AUTO_ENTITY_MAP
char*          autoEntityMapsArg = (char*) "distributed";   // --autoEntityMaps: none | distributed | all (getEntities.h)
#endif
int            entityMapMemory = 64;         // MiB; the memory all EntityMaps may hold together (0 = no cap, and no automatic maps - see ldEntityMap.h)
int            subStatsFlushInterval = 60;   // seconds; 0 disables the timer
int            executionRetention = 3600;    // seconds an ended Service Execution is kept
int            executionMaxEnded  = 1000;    // ended Service Executions kept per tenant, at most (0: no cap)
int            cooldownMillis        = 0;     // --cooldownMillis; default endpoint cooldown after failure (0: none - the spec has no default)

static CorArg kargV[] =
{
  { "--traceLevels",        "-t",           CorArgString, _vp &traceLevels,  CorArgOpt, _vp NULL,  NULL,  NULL,      "trace levels to turn on: levels and ranges, comma-separated (220-226,403) - a release build has none" },
  { "--port",               "-p",           CorArgUShort, _vp &port,     CorArgOpt, _vp 1026, _vp 1, _vp 65535, "TCP port to listen on" },
#if COR_FEATURE_COR_PROTOCOL
  { "--corPort",            "-corPort",     CorArgUShort, _vp &corPort,  CorArgOpt, _vp 0,    _vp 0, _vp 65535, "TCP port for cor:// - the binary API (0: off)" },
#endif
  { "--database",           "-db",          CorArgString, _vp &dbName,   CorArgOpt, _vp (COR_FEATURE_MONGOC ? "mongoc" : "corDB"), NULL,  NULL,      "database plugin (short name or full path)" },
  { "--troe",               "-troe",        CorArgString, _vp &troeName, CorArgOpt, _vp "none",   NULL,  NULL,      "TRoE temporal-storage plugin: none (the default), timescale, ramDB (a ring of the latest events, for tests), corDB (the corDB store's own history - needs --database corDB), or the path of a .so" },
  { "--troeSync",           "-troeSync",    CorArgBool,   _vp &troeSync,    CorArgOpt, _vp false, _vp false, _vp true, "hand TRoE writes over BEFORE the response, so a temporal read sees them at once; default hands them over after it" },
  { "--apiPlugins",         "-api",         CorArgString, _vp &apiNames, CorArgOpt, _vp NULL,  NULL,  NULL,      "API plugins (comma-separated)" },
  { "--reservedTenants",    "-reservedTenants", CorArgString, _vp &reservedTenants, CorArgOpt, _vp NULL, NULL, NULL,  "reserved tenants (comma-separated, at most 8): each reached with NGSILD-Tenant as any other, its data in a database of its own, left out of /admin/tenants - corCep's rules tenant (cep.so reserves its own)" },
  { "--bridges",            "-br",          CorArgString, _vp &bridgeNames,  CorArgOpt, _vp NULL,  NULL,  NULL,      "bridge plugins - transports to non-NGSI-LD peers (comma-separated, at most 8)" },
#if COR_FEATURE_AUTH
  { "--auth",               "-auth",        CorArgString, _vp &authName,     CorArgOpt, _vp NULL,  NULL,  NULL,      "auth plugin - who sent a request and whether it may: oidc (an OpenID provider's tokens), fdsc (the FIWARE Data Space Connector's tokens and policies); left out, every request is let in" },
#endif
#if COR_FEATURE_NOTIFY_ASYNC
  { "--notifyThreads",      "-notifyThreads", CorArgInt,  _vp &notifyThreads,  CorArgOpt, _vp -1,    _vp -1, _vp 64,     "the notification sender's threads - HTTP notifications sent by them, many on their way at once, the thread that served the write not waiting for receivers (-1: one per two CPUs the process may run on, at most 64 - on one CPU with the built-in server on one loop, on that loop; 0: no sender - each notification sent, and waited for, by the thread that served the write)" },
  { "--notifyInFlight",     "-notifyInFlight", CorArgInt, _vp &notifyInFlight, CorArgOpt, _vp 128,   _vp 1, _vp 10000,   "notifications on their way at once, per sender thread - connections to receivers" },
  { "--notifyQueue",        "-notifyQueue", CorArgInt,    _vp &notifyQueue,    CorArgOpt, _vp 20000, _vp 1, _vp 10000000, "notifications a sender thread holds, waiting and on their way; a write whose notification finds it full waits for room (none is dropped)" },
#endif
#if COR_FEATURE_SSE
  { "--sseStreams",         "-sseStreams",  CorArgInt,    _vp &sseStreams,   CorArgOpt, _vp 1000, _vp 0, _vp 1000000, "event streams open at a time, at most - a subscription made on its stream (Server-Sent Events) over it is 503" },
#endif
#if COR_FEATURE_TRANSPORTS
  { "--transports",         "-transports",  CorArgString, _vp &transportNames, CorArgOpt, _vp NULL, NULL, NULL,      "transport plugins - the API over another protocol: ws (WebSocket, on GET /ngsi-ld/ex/v1/ws)" },
#endif
  { "--bridgeConfig",       "-brc",         CorArgString, _vp &bridgeConfig, CorArgOpt, _vp NULL,  NULL,  NULL,      "bridge configuration file (Channels, and each bridge's own settings); default $SEAMWARE_ETC_DIR/bridges.json if it exists; not read without --bridges" },
  { "--ddsSync",            "-ddsSync",     CorArgBool,   _vp &bridgeSyncDefault,   CorArgOpt, _vp false, _vp false, _vp true, "a one-attribute PATCH of a service attribute (any bridge's) waits for the service's reply by default (?ddsSync=false opts out); default: it does not wait (?ddsSync=true opts in)" },
  { "--ddsSyncTimeout",     "-ddsSyncTimeout", CorArgInt, _vp &bridgeSyncTimeoutMs, CorArgOpt, _vp 0, _vp 0, _vp 600000, "how long, in milliseconds, a bridge request waits for the other side: a waiting PATCH (ddsSync) for the service's reply, then 202 - the reply lands when it comes; a write to an action attribute for the goal's accept or reject, then 504 (0: the bridge configuration's syncTimeoutMs, else 200)" },
  { "--ddsSyncWaitMax",     "-ddsSyncWaitMax", CorArgInt, _vp &bridgeSyncWaitMax,   CorArgOpt, _vp -1,   _vp -1, _vp 200,   "at most this many requests wait for a service at once - the rest send without waiting (202), so a slow DDS network cannot take every worker (-1: a quarter of the workers, at least 1)" },
  { "--pretty-print",       "-pp",          CorArgUInt,   _vp &prettySpaces, CorArgOpt, _vp 0,     _vp 0, _vp 16,   "default JSON indentation (0=compact)" },
  { "--connectionPoolSize", "-cps",         CorArgInt,    _vp &poolSize,     CorArgOpt, _vp 0,     _vp 0, _vp 200,  "worker threads that run requests (0: one per CPU the process may run on, for a store that never waits; 32 otherwise)" },
  { "--httpLoops",          "-hl",          CorArgInt,    _vp &httpLoops,    CorArgOpt, _vp 0,     _vp 0, _vp 64,   "event loops sharing the HTTP port, 1-64 (0: one per CPU the process may run on, at most 4) - the built-in server's, and the cor:// listener's (at most 16) on any build" },
  { "--httpConnectionMemory", "-hcm",       CorArgInt,    _vp &httpConnectionMemory, CorArgOpt, _vp 12, _vp 4, _vp 1024, "kB of memory per HTTP connection: a request's line and headers must fit in it - a bigger one gets 414/431 (libmicrohttpd only)" },
  { "--httpServer",         "-hs",          CorArgString, _vp &coraineHttpServer, CorArgOpt, _vp (COR_HTTP_SERVER_MHD ? "mhd" : "builtin"), NULL, NULL, "the HTTP server to run: mhd (libmicrohttpd) or builtin (corHttp) - one this broker is built with (httpServers in --version and GET /build); default mhd when built, else the one built" },
  { "--notifyValueChangeOnly", "-nvco",     CorArgBool,   _vp &notifyValueChangeOnly, CorArgOpt, _vp false, _vp false, _vp true, "only notify when an attribute value changed (suppress value-neutral updates)" },
  { "--https",              "-https",       CorArgBool,   _vp &https,        CorArgOpt, _vp false, _vp false, _vp true, "serve the NGSI-LD API over HTTPS (TLS), with --key and --cert - a libmicrohttpd build only (httpServer: mhd)" },
  { "--key",                "-key",         CorArgString, _vp &httpsKey,     CorArgOpt, _vp NULL,  NULL,  NULL,      "--https: the server's private key, a PEM file" },
  { "--cert",               "-cert",        CorArgString, _vp &httpsCert,    CorArgOpt, _vp NULL,  NULL,  NULL,      "--https: the server's certificate, a PEM file - the chain, the server's first, when a CA issued it" },
  { "--corsOrigin",         "-corsOrigin",  CorArgString, _vp &corsOrigin,   CorArgOpt, _vp NULL,  NULL,  NULL,      "enable CORS with allowed origin ('__ALL' for any)" },
  { "--corsMaxAge",         "-corsMaxAge",  CorArgInt,    _vp &corsMaxAge,   CorArgOpt, _vp 86400, _vp 0, _vp 864000, "preflight cache max age in seconds" },
  { "--defaultUserContext", "-duc",         CorArgString, _vp &defaultUserContext, CorArgOpt, _vp NULL, NULL,  NULL,      "default user @context: a URL, or a file (hosted, as /ngsi-ld/v1/jsonldContexts/defaultUserContext)" },
  { "--csourceAlias",       "-csourceAlias",CorArgString, _vp &csourceAlias, CorArgOpt, _vp NULL,  NULL,  NULL,      "contextSourceAlias base for Via headers (default: the advertised endpoint authority)" },
  { "--httpEndpoint",       "-he",          CorArgString, _vp &httpEndpoint, CorArgOpt, _vp NULL,  NULL,  NULL,      "externally-reachable HTTP base URL (default: auto-detected LAN IP, else http://localhost:<port> - https:// with --https)" },
  { "--contextSourceExtras","-csx",         CorArgString, _vp &contextSourceExtras, CorArgOpt, _vp NULL, NULL, NULL,  "a JSON file rendered verbatim as contextSourceExtras on /info/sourceIdentity (§ 5.2.6.5.6); default $SEAMWARE_ETC_DIR/contextSourceExtras.json - missing, nothing is rendered" },
  { "--distributed",        "-dist",        CorArgBool,   _vp &distributed, CorArgOpt, _vp false, _vp false, _vp true, "enable distributed operations (forward to registered Context Sources); off by default — the Registry API works either way" },
  { "--noSplitEntities",    "-noSplitEntities",CorArgBool, _vp &noSplitEntities,CorArgOpt, _vp false, _vp false, _vp true, "disable split entities — each entity fully at one source" },
  { "--subSplitEntities",   "-sse",         CorArgBool,   _vp &subSplitEntities, CorArgOpt, _vp false, _vp false, _vp true, "a Subscription without splitEntities has split entities: its Context Sources get no q/geoQ/scopeQ and no notification attributes/pick/omit, and each entity they notify is assembled from every source before it is filtered; default: not split" },
  { "--orderDistributed",   "-od",          CorArgBool,   _vp &orderDistributed, CorArgOpt, _vp false, _vp false, _vp true, "accept orderBy on a query without local=true, and order the merged results of the Context Sources; default: such a query is 400 BadRequestData (TS 104-175 § 10.4.3.4, § 11.3.3.4)" },
  { "--high-precision",     "-hp",          CorArgBool,   _vp &highPrecision, CorArgOpt, _vp false, _vp false, _vp true, "render DateTime values (createdAt/modifiedAt/observedAt/expiresAt) at full nanosecond precision (9 digits); default is 6 (§5.2.2.4 µs)" },
  { "--asyncSnapshot",      "-asyncSnapshot",  CorArgBool, _vp &asyncSnapshot, CorArgOpt, _vp false, _vp false, _vp true, "run a Snapshot's queries on a thread of their own: the POST's 201 comes at once and the Snapshot reads snapshotStatus 'preparing' until they are done; default: the 201 comes once they are" },
  { "--maxRequestSize",     "-mrs",            CorArgInt,  _vp &maxRequestSize, CorArgOpt, _vp 2,    _vp 0,    _vp 4096,  "max request body size in MiB (0 = no cap; TS 104-176 § 6.3.2 413 threshold)" },
#if COR_FEATURE_RESPONSE_BUDGET
  { "--maxResponseSize",    "-maxResponseSize", CorArgInt, _vp &maxResponseSize, CorArgOpt, _vp -1, _vp -1,   _vp 4096,  "byte budget of an entity query in MiB - a page ends before the entity that would pass it, a query that needs more at once (orderBy) gets 403 TooManyResults (0 = no budget; -1 = 1/16 of the memory budget)" },
#endif
#if COR_FEATURE_AUTO_ENTITY_MAP
  { "--autoEntityMaps",     "-autoEntityMaps", CorArgString, _vp &autoEntityMapsArg, CorArgOpt, _vp "distributed", NULL, NULL, "which queries of more than one page get an EntityMap the client did not ask for: none, distributed (the queries forwarded to Context Sources - the default) or all (local ones too)" },
#endif
  { "--entityMapMemory",    "-entityMapMemory", CorArgInt, _vp &entityMapMemory, CorArgOpt, _vp 64, _vp 0,    _vp 65536, "memory all EntityMaps may hold together, in MiB - an automatic map that does not fit is not made (the least recently used ones give way first), a requested one gets 403 TooManyResults (0 = no cap, and no automatic EntityMaps)" },
  { "--subStatsFlushInterval","-ssfi",      CorArgInt,    _vp &subStatsFlushInterval, CorArgOpt, _vp 60, _vp 0, _vp 86400, "seconds between two writes of the subscriptions' and registrations' counters (timesSent, timesFailed, ...) to the database (0: only on POST /admin/subStats/flush and at a stop; a graceful stop always writes them)" },
  { "--executionRetention", "-executionRetention", CorArgInt, _vp &executionRetention, CorArgOpt, _vp 3600, _vp 1, _vp 2592000, "seconds an ended Service Execution is kept (a combined or grouped one with its children) - then deleted" },
  { "--executionMaxEnded",  "-executionMaxEnded",  CorArgInt, _vp &executionMaxEnded,  CorArgOpt, _vp 1000, _vp 0, _vp 10000000, "ended Service Executions kept per tenant, at most - one more ends, the oldest to end is deleted (a combined or grouped one with its children; 0: no cap, only --executionRetention)" },
  { "--distOpTimeout",      "-dtmo",        CorArgInt,    _vp &corRestClientDefaultRequestTimeoutMs, CorArgOpt, _vp 5000, _vp 1, _vp 600000, "timeout (ms) of a request forwarded to a Context Source whose registration has none of its own, and of any other outgoing request that sets none - not notifications (10 s) nor @context downloads (10 s)" },
  { "--cooldownMillis",     "-cms",         CorArgInt,    _vp &cooldownMillis, CorArgOpt, _vp 0,     _vp 0, _vp 86400000, "default cooldown (ms) of a subscription's endpoint after a failed notification - its notifications in that window are dropped (default 0: none, unless the subscription has one, as the spec has it); forwards cool down only by the registration's own" },
  { "--version",            "-V",           CorArgBool,   _vp &versionOnly,  CorArgOpt, _vp false,    _vp false, _vp true, "print version and exit" },
  { "--foreground",         "-fg",          CorArgBool,   _vp &fg,           CorArgHid, _vp false,    _vp false, _vp true, "removed in 0.8.0: the broker runs in the foreground by default - refused at start, with the reason" },
  { "--daemon",             "-bg",          CorArgBool,   _vp &daemonMode,   CorArgOpt, _vp false,    _vp false, _vp true, "run in the background: detach from the terminal (fork, setsid, chdir /, stdin/stdout/stderr on /dev/null), no pid file - the log says the pid; needs --logTo file, refused with --logTo stdout or both" },
  { "--logDir",             "-logDir",      CorArgString, _vp &logDir,       CorArgOpt, _vp "/var/log/coraine", NULL, NULL, "the directory of the log file <logDir>/coraine.log (default /var/log/coraine), with --logTo file or both - it must exist and be writable, else the broker does not start; a coraine.log already there is renamed coraine.log.old" },
#if COR_FEATURE_LOG_LINES
  { "--logLines",           "-logLines",    CorArgInt,    _vp &logLines,     CorArgOpt, _vp 256,   _vp 0,     _vp 65536, "KiB of the recent log kept in memory, for GET /admin/log/lines (the admin API) - whatever --logTo is (0: none)" },
#endif
#if COR_FEATURE_LOG_TRIM
  { "--logTrimAt",          "-logTrimAt",   CorArgInt,    _vp &logTrimAt,    CorArgOpt, _vp 90,    _vp 0,     _vp 100, "% full the log file's disk may get (as df says it, the blocks reserved for root not counted) - then the log file is trimmed, its oldest lines of least importance dropped (0: never - only on request, POST /admin/log/trim); with --logTo file or both" },
  { "--logTrimTo",          "-logTrimTo",   CorArgInt,    _vp &logTrimTo,    CorArgOpt, _vp 85,    _vp 1,     _vp 99,  "% full a trim for the disk brings it under - or the log to half its size, whichever comes first; under --logTrimAt" },
  { "--logTrimKeep",        "-logTrimKeep", CorArgInt,    _vp &logTrimKeep,  CorArgOpt, _vp 10000, _vp 0,     _vp 10000000, "the newest lines of the log file a trim always keeps, whatever their type" },
  { "--logTrimKeepFor",     "-logTrimKeepFor", CorArgInt, _vp &logTrimKeepFor, CorArgOpt, _vp 86400, _vp 0,   _vp 2592000, "seconds the lines a trim drops are kept, gzipped beside the log (GET /admin/log/trimmed) - unless deleted before (0: not kept)" },
#endif
  { "--logTo",              "-logTo",       CorArgString, _vp &logTo,        CorArgOpt, _vp "stdout", NULL, NULL,     "where the log goes: stdout (the default), file (<logDir>/coraine.log) or both (the file and stdout)" },
  { "--insecureNotif",      "-insecureNotif",CorArgBool,  _vp &insecureNotif, CorArgOpt, _vp false, _vp false, _vp true, "accept any TLS certificate (a self-signed one) on every outgoing HTTPS request - notifications, forwards, @context downloads, and mqtts:// with the MQTT bridge (endpoints inside a trusted network)" },
  { "--noInline",           "-noInline",    CorArgBool,  _vp &noInline,    CorArgOpt, _vp false, _vp false, _vp true, "hand every request to a worker thread - no request runs on the I/O thread that read it" },
  { "--memoryLimit",        "-memoryLimit", CorArgInt,   _vp &memoryLimit, CorArgOpt, _vp 0,     _vp 0,     _vp 1048576, "memory budget in MiB - over 90% of it writes are refused (503), over all of it everything but deletes and monitoring (0: 85% of the container's memory limit, or of the machine's RAM without one)" },
#if COR_FEATURE_ENTITY_CACHE
  { "--entityCache",        "-ec",          CorArgInt,   _vp &entityCacheMiB, CorArgOpt, _vp 0,   _vp 0,     _vp 1048576, "MiB of RAM for the entities read by id, in front of a database outside the broker (mongoc) - for ONE broker on the database: what another process writes is not seen (0: no cache)" },
#endif
#if COR_FEATURE_POLICY_API
  { "--policyApiPort",      "-policyApiPort", CorArgUShort, _vp &policyApiPort, CorArgOpt, _vp 0,  _vp 0,     _vp 65535, "TCP port for the ODRL-PAP's /policy API - the policies fdsc.so reads (--fdscPap), held by the broker; no authentication, as the PAP's (0: off)" },
  { "--policyApiHost",      "-policyApiHost", CorArgString, _vp &policyApiHost, CorArgOpt, _vp "127.0.0.1", NULL, NULL, "the address the policy API listens on - the default keeps it to this machine" },
#endif
#if COR_FEATURE_HEALTH
  { "--healthPort",         "-healthPort",  CorArgUShort, _vp &healthPort,   CorArgOpt, _vp 0,     _vp 0,     _vp 65535, "TCP port for the health probes - GET /live, GET /ready and a JSON report, served outside the HTTP server (0: off)" },
  { "--healthStallTimeout", "-healthStallTimeout", CorArgInt, _vp &healthStallTimeout, CorArgOpt, _vp 30, _vp 1, _vp 3600, "seconds a request may be in flight, with no request finishing, before GET /live on the health port answers 503" },
#endif
  { "--high-availability",  "-ha",          CorArgString, _vp &haChannel,    CorArgOpt, _vp NULL,  NULL,  NULL,      "keep the caches in sync with the other broker instances: 'mongo' (MongoDB change streams - a replica set), 'peers' (the broker that writes pushes the change to the others over cor://, and answers once they have it - any MongoDB, --corPort needed), or both: 'mongo,peers'" },
#if COR_FEATURE_HA_PEERS
  { "--haHost",             "-haHost",       CorArgString, _vp &haHost,        CorArgOpt, _vp NULL,  NULL,   NULL,       "the host (a name or an address, IPv4 or IPv6) the other brokers of the -ha peers group reach this one at, on its --corPort - default: the host of --httpEndpoint" },
  { "--haAckTimeout",       "-haAckTimeout", CorArgInt,   _vp &haAckTimeoutMs, CorArgOpt, _vp 100,   _vp 1,  _vp 60000,  "milliseconds a write waits, with -ha peers, for the other brokers to acknowledge its change before it answers its client anyway (a broker that did not is sent the change again when it answers)" },
#endif
  CORARGS_END
};



// shutdownSem - posted by the signal handler, waited on by main
//
static sem_t shutdownSem;



// -----------------------------------------------------------------------------
//
// onSignal - SIGINT / SIGTERM: wake main, which shuts down in order
//
// Once the broker serves, nothing but sem_post here. The handler runs in whichever thread
// the kernel picked - a request worker, quite possibly - and the shutdown joins those
// workers; a worker cannot join itself. sem_post is async-signal-safe.
//
// Before the HTTP server takes requests (serving false) there is nothing to shut down in order, and the
// start-up may be waiting for a while - for a TRoE or DB server that is not there, a try a second for
// --troeConnectTimeout seconds: the broker ends at once instead, saying so. write and _exit are
// async-signal-safe. corDB's log is written through a mapping: what start-up wrote is in it.
//
static volatile sig_atomic_t serving = 0;

static void onSignal(int sigNo)
{
  if (serving == 0)
  {
    static const char msg[] = "coraine: stopped during start-up (SIGTERM / SIGINT)\n";
    ssize_t           n     = write(2, msg, sizeof(msg) - 1);

    if (corLogFd > 2)                                          // a log file (--logTo file/both): there too - a daemon's stderr is /dev/null
      n = write(corLogFd, msg, sizeof(msg) - 1);

    (void) n;
    (void) sigNo;
    _exit(0);
  }

  (void) sigNo;
  sem_post(&shutdownSem);
}



// -----------------------------------------------------------------------------
//
// shutdownInOrder -
//
// bridgesClose is defined further down, beside bridgesInit and the rest of the
// bridge seam; this is the one caller that comes before it.
//
static void bridgesClose(void);

static void shutdownInOrder(void)
{
#if COR_FEATURE_HEALTH
  healthStopping();   // /ready answers 503 from here on: an orchestrator stops sending traffic
#endif

  //
  // The HTTP side FIRST: stop taking requests, let the queued ones finish, join
  // the request workers. Everything after this tears down what a request uses -
  // stopped with requests still in flight, a worker inside a PATCH was reading a
  // mongoc pool that dbClose had destroyed, and the broker died of SIGSEGV on its
  // way out (under load, one stop in two).
  //
#if COR_FEATURE_SSE
  sseStop();          // every event stream ended before the server goes: a stream is written through it
#endif

#if COR_FEATURE_TRANSPORTS
  //
  // The transports' connections too, before the server goes: an upgraded connection (a WebSocket) is the
  // server's handle until the transport hands it back (MHD_upgrade_action), and MHD_stop_daemon frees the
  // handles of the ones still open - the connection's thread then handed back a freed handle, and the broker
  // died of SIGSEGV on its way out (corhome001, 2026-11-12). A connection upgraded from here on is refused.
  //
  transportStop();                                  // its connections closed: their subscriptions deleted
#endif

#if COR_FEATURE_NOTIFY_ASYNC
  //
  // The sender on the HTTP loop finishes on that loop: stopped while it still runs
  //
  if ((notifySenderLocal == true) && (corRestClientAsyncOn() == true))
    corRestClientAsyncStop();
#endif

  corRestStop();

#if COR_FEATURE_NOTIFY_ASYNC
  //
  // The notifications on their way finished (each has its timeout) - their answers counted, a subscription a
  // limit of failures stopped stored - while the DB is still there
  //
  if (corRestClientAsyncOn() == true)
    corRestClientAsyncStop();
#endif

  //
  // Stop the periodic loop before the DB. Its dispatch thread calls into the DB
  // plugin (pernot re-queries the entities a periodic subscription watches), so
  // tearing the plugin down underneath it leaves whatever that thread had checked
  // out unreturned - a mongoc client and its guts, ~8.8 KB, which is what the
  // nightly valgrind run reported against subscription_pernot. Worse than the
  // leak: a thread still inside entityQuery would be reading a pool that
  // dbClose has already destroyed.
  //
  // ldPeriodicLoopStop clears the run flag and joins, so on return no other
  // thread can be inside the plugin.
  //
  //
  // Bridges before the periodic loop, and both before dbClose: a bridge thread
  // is an inbound writer the broker does not own, and close() is what joins it.
  //
#if COR_FEATURE_TRANSPORTS && COR_FEATURE_HA_RUNS
  transportRunsStop();                              // this run's document deleted
#endif
  bridgesClose();

  ldPeriodicLoopStop();

  //
  // The subscriptions' delivery counters (timesSent, timesFailed, lastNotification, ...) gathered since the last
  // periodic flush, written - after everything that sends a notification has stopped, before dbClose. Without it a
  // graceful stop lost up to --subStatsFlushInterval seconds of them. The flush thread joined first: no flush of its
  // own runs beside this one, or after dbClose
  //
  ldStatsFlushLoopStop();
  subStatsFlushAll();

#if COR_FEATURE_HA_PEERS
  //
  // Out of the HA group (--high-availability peers): after everything that may still write a subscription (the
  // transports delete theirs - pushed to the others), before dbClose - the entry in the members is removed with it
  //
  haPeersStop();
#endif

#if COR_FEATURE_HEALTH
  healthStop();       // the pingers stopped: they ping with what dbClose frees
#endif

#if COR_FEATURE_AUTH
  authClose();        // after the transports: closing them deletes subscriptions, through requests the plugin lets in
#endif

  //
  // The TRoE plugin after everything that records history - the requests, the transports, the
  // bridges, the periodic loop - and before the exit: a plugin may still hold writes it took
  // (--troe timescale queues them for its writers), and its close is what sends them.
  //
  troeStop();

  // Graceful stop: free DB-plugin resources before exit so an in-memory store
  // (corDB) is released rather than leaked — exit(0) then lets valgrind (--vt)
  // and any leak gate see a clean shutdown.
  dbClose();

  exit(0);
}



// -----------------------------------------------------------------------------
//
// pluginsLoad - load DB + API plugins, register their CLI args
//
// Called between corArgsInit and corArgsParse so that plugin-contributed args
// are known before parsing.
//
static bool pluginsLoad(int argC, char* argV[])
{
  bool startupError = false;

  //
  // Which plugins to load has to be known BEFORE corArgsParse, because the plugins
  // contribute options of their own to the table that parse then resolves. So
  // each of the four is taken from the command line by corArgsPeek, falling back
  // to the variable behind the option.
  //
  // That fallback is not "the default" - corArgsInit has already run (see main)
  // and has resolved CORAINE_DATABASE / CORAINE_TROE / CORAINE_APIPLUGINS /
  // CORAINE_BRIDGES into
  // these variables, so it is "the environment, or failing that the default".
  // corArgsPeek itself reads argv and nothing else - it has no idea an
  // environment exists.
  //
  // --apiPlugins had no fallback line, which is why it alone ignored its
  // environment variable. dbName and troeName carry compiled-in defaults that
  // made the omission invisible there ("mongoc"/"none" either way), while
  // apiNames starts NULL, so the `if (apiPeek != NULL)` guard below skipped
  // loading any API plugin at all. Found by a tutorial author configuring the
  // container by environment - which is what container users do, and what no
  // functest here does.
  //
  char* dbPeek = corArgsPeek(argC, argV, kargV, "--database");
  if (dbPeek == NULL)
    dbPeek = dbName;  // use default

  char* troePeek = corArgsPeek(argC, argV, kargV, "--troe");
  if (troePeek == NULL)
    troePeek = troeName;  // use default ("none")

  char* apiPeek = corArgsPeek(argC, argV, kargV, "--apiPlugins");
  if (apiPeek == NULL)
    apiPeek = apiNames;  // CORAINE_APIPLUGINS - corArgsInit ran above and has already resolved it

  char* bridgePeek = corArgsPeek(argC, argV, kargV, "--bridges");
  if (bridgePeek == NULL)
    bridgePeek = bridgeNames;  // CORAINE_BRIDGES - and it needs this line for the same reason --apiPlugins did

#if COR_FEATURE_AUTH
  char* authPeek = corArgsPeek(argC, argV, kargV, "--auth");
  if (authPeek == NULL)
    authPeek = authName;       // CORAINE_AUTH
#endif

  //
  // The DB and the TRoE plugin (dlopen + register, no connection yet) - as coraine-import loads them
  //
  if (pluginStoresLoad(dbPeek, troePeek) == true)
    startupError = true;

  //
  // Load API plugins (dlopen + apiRegister for each)
  //
  if (apiPeek != NULL)
  {
    char errBuf[1024];
    int  rc = pluginLoadApi(apiPeek, errBuf, sizeof(errBuf));

    if (rc != 0)
    {
      fprintf(stderr, "%s\n", errBuf);
      if (rc == -2)
        exit(1);                                     // refused: its message the last thing said
      startupError = true;
    }
    else
    {
      for (int i = 0; i < apiPluginCount; i++)
      {
        if (apiPlugins[i].args != NULL)
          pluginArgsAdd(apiPlugins[i].args);
      }
    }
  }

  //
  // Load bridge plugins (dlopen + bridgeRegister for each)
  //
  // Only the .so is loaded here. A bridge's init() - which is what actually
  // brings a transport up, and after which samples start arriving on threads
  // the broker does not own - runs much later, once there is somewhere for one
  // to land.
  //
  if (bridgePeek != NULL)
  {
    char errBuf[1024];
    if (pluginLoadBridges(bridgePeek, errBuf, sizeof(errBuf)) != 0)
    {
      fprintf(stderr, "%s\n", errBuf);
      startupError = true;
    }
    else
    {
      for (int i = 0; i < bridgeCount; i++)
      {
        if (bridges[i].args != NULL)
        {
          static char bridgeSepText[BRIDGES_MAX][128];
          if (bridges[i].alias != NULL)
            snprintf(bridgeSepText[i], sizeof(bridgeSepText[i]), "Bridge (%s) plugin options:", bridges[i].alias);
          else
            snprintf(bridgeSepText[i], sizeof(bridgeSepText[i]), "Bridge plugin options:");

          static CorArg bridgeSepArgV[BRIDGES_MAX][2];
          bridgeSepArgV[i][0] = (CorArg) CORARGS_SEPARATOR(NULL);
          bridgeSepArgV[i][1] = (CorArg) CORARGS_END;
          bridgeSepArgV[i][0].description = bridgeSepText[i];
          pluginArgsAdd(bridgeSepArgV[i]);
          pluginArgsAdd(bridges[i].args);
        }
      }
    }
  }

  //
  // The auth plugin (dlopen + authRegister) - its options under a separator of their own. It is
  // initialised after the parse (authInit), and a plugin that cannot load stops the broker: --auth asks
  // for security, and starting without it would be starting open.
  //
#if COR_FEATURE_AUTH
  if ((authPeek != NULL) && (authPeek[0] != 0))
  {
    char errBuf[1024];

    if (authLoad(authPeek, errBuf, sizeof(errBuf)) != 0)
    {
      fprintf(stderr, "%s\n", errBuf);
      startupError = true;
    }
    else if (authArgs() != NULL)
    {
      static char   authSepText[128];
      static CorArg authSepArgV[] = { CORARGS_SEPARATOR(NULL), CORARGS_END };

      snprintf(authSepText, sizeof(authSepText), "Auth (%s) plugin options:", (authPluginName() != NULL) ? authPluginName() : authPeek);
      authSepArgV[0].description = authSepText;
      pluginArgsAdd(authSepArgV);
      pluginArgsAdd(authArgs());
    }
  }
#endif

  //
  // Add available-plugin info (shown in -u usage output)
  //
  corPluginArgUpdate("--apiPlugins", "api");
  corPluginArgUpdate("--bridges", "bridge");
#if COR_FEATURE_AUTH
  corPluginArgUpdate("--auth", "auth");
#endif

  // Add footer showing plugin directory
  static char footerText[256];
  snprintf(footerText, sizeof(footerText), "Plugins are loaded from %s", corPluginBaseDir());
  static CorArg footerArgV[] = { CORARGS_SEPARATOR(NULL), CORARGS_END };
  footerArgV[0].description = footerText;
  pluginArgsAdd(footerArgV);

  return startupError;
}



// -----------------------------------------------------------------------------
//
// bridgeParams - the URL parameters the broker itself adds to NGSI-LD's
//
// ?ddsSync - accepted on every route (see main), acted on by the three entity
// PATCH routes - see bridgeServiceSync.h.
//
static CorRestParam bridgeParams[] =
{
  { "ddsSync", BRIDGE_PARAM_DDS_SYNC },
  { NULL,      0                     }
};



// -----------------------------------------------------------------------------
//
// pageParams - the page position of GET /entities (getEntities.h): the links of a local query name
// the entity a page starts after (or ends before) instead of an offset
//
static CorRestParam pageParams[] =
{
  { "pageAfter",  GET_ENTITIES_PARAM_PAGE },
  { "pageBefore", GET_ENTITIES_PARAM_PAGE },
  { NULL,         0                       }
};



#if COR_FEATURE_SERVICE_EXECUTION
// -----------------------------------------------------------------------------
//
// serviceParams - the URL parameters of GET /ngsi-ld/v1/services (Service Execution)
//
static CorRestParam serviceParams[] =
{
  { "entityId",        SE_PARAM_SERVICES_QUERY   },
  { "serviceName",     SE_PARAM_SERVICES_QUERY   },
  { "executionStatus", SE_PARAM_SERVICES_QUERY   },
  { "includeServices", SE_PARAM_INCLUDE_SERVICES },
  { "serviceDetails",  SE_PARAM_SERVICE_DETAILS  },
  { "reportTo",        SE_PARAM_REPORT_TO        },
  { NULL,              0                         }
};
#endif



// -----------------------------------------------------------------------------
//
// apiPluginsInit - register API plugin params and call init()
//
static void apiPluginsInit(void)
{
  for (int i = 0; i < apiPluginCount; i++)
  {
    ApiPlugin* p = &apiPlugins[i];

    if (p->params != NULL)
    {
      if (corRestParamExtAdd(p->params) == false)   // an API plugin's parameters are not NGSI-LD's: the extension field
        COR_X(1, "corRestParamExtAdd failed for API plugin '%s'", p->alias ? p->alias : "?");
    }

    if (p->init != NULL)
    {
      if (p->init() != 0)
        COR_X(1, "init failed for API plugin '%s'", p->alias ? p->alias : "?");
    }
  }
}



// -----------------------------------------------------------------------------
//
// bridgeLogFunction - the broker's side of BridgeBroker::logFunction
//
// ⚠ The file/line/function are the PLUGIN's, so they are passed to corLogOut rather
// than captured here. The KT_* macros record their own position, which inside a
// log helper is this file, every time.
//
static void bridgeLogFunction(int severity, const char* fileName, int lineNo, const char* funcName, const char* msg)
{
  char sev;

  switch (severity)
  {
  case BRIDGE_LOG_ERROR:    sev = 'E';  break;
  case BRIDGE_LOG_WARNING:  sev = 'W';  break;
  case BRIDGE_LOG_INFO:     sev = 'I';  break;
  case BRIDGE_LOG_DEBUG:    sev = 'V';  break;   // corLog has no debug lines - a verbose one
  default:                  sev = 'T';  break;
  }

  corLogOut((char*) fileName, lineNo, (char*) funcName, sev, -1, "%s", msg);
}



// -----------------------------------------------------------------------------
//
// bridgeBroker - what every loaded bridge plugin is handed
//
static BridgeBroker bridgeBroker =
{
  BRIDGE_ABI_VERSION,
  bridgeSampleIn,
  bridgeLogFunction,
  bridgeSampleQualifiedIn,
  bridgeReplyIn,
  bridgeGoalEventIn,
  bridgeGoalEventPartIn,
  bridgeSampleMetaIn,
  bridgeReplyMetaIn,
  bridgeGoalEventMetaIn,
  bridgeReplyExchangeIn,
  bridgeEndpointDiscoveredIn,
  bridgeServiceUpdateIn,
#if COR_FEATURE_CHANNEL_STATUS_IN
  bridgeChannelStatusIn,
#else
  NULL,                                               // channelStatusIn: not in this build
#endif
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
  bridgeHttpListen
#else
  NULL                                                // httpListen: not in this build
#endif
};



// -----------------------------------------------------------------------------
//
// bridgesInit - bring every loaded bridge's transport up
//
// Called LATE in startup, deliberately: the moment a transport is up, samples
// arrive on threads of its own, and they must have somewhere to land. The DB is
// open, the caches are loaded and the hooks are set by the time this runs.
//
// -----------------------------------------------------------------------------
//
// bridgeChannelsInit - build the Channels, and the entities they write into
//
// ⚠ RUNS WHILE THE STARTUP ALLOCATOR IS STILL ALIVE, and that is why it is not
// part of bridgesInit below. The DB plugins allocate what they read through
// corRest.kalloc, and the startup buffer is torn down - corAllocBufferReset with
// reuse false, which frees every block and leaves allocList pointing at them -
// once the caches are loaded. Touching the database after that point means
// allocating from an arena that has been freed.
//
// Splitting it this way is also the right shape on its own terms: every
// endpoint and every entity exists before a single transport is opened, so
// there is no window in which arriving samples are dropped as unclaimed.
//
static void bridgeChannelsInit(void)
{
#if COR_FEATURE_CHANNEL_CRUD
  //
  // With no bridge loaded the configuration file makes no Channel, but a stored one is still there: dormant,
  // shown, and its bridge's when it is loaded again
  //
  if (channelCacheInit() != CHANNEL_OK)
    COR_X(1, "unable to create the channel cache");

#if COR_FEATURE_BRIDGE_CRUD
  int storedBridges = bridgeStoredLoad();             // FIRST: a channel's Bridge must be known for it to be available

  if (storedBridges > 0)
    COR_I("%d stored Bridge%s loaded", storedBridges, (storedBridges == 1) ? "" : "s");
#endif

  int channels = (bridgeCount > 0) ? channelConfigLoad(bridgeConfig, (bridgeConfig != NULL), &tenant0) : 0;
#else
  if (bridgeCount == 0)
    return;

  if (channelCacheInit() != CHANNEL_OK)
    COR_X(1, "unable to create the channel cache");

  int channels = channelConfigLoad(bridgeConfig, (bridgeConfig != NULL), &tenant0);
#endif

  if (channels > 0)
  {
    int attrs = channelPrePopulate(&tenant0);

    if (attrs > 0)
      COR_I("%d channel attribute%s created as placeholders", attrs, (attrs == 1) ? "" : "s");
  }

  if (channels > 0)
    COR_I("%d channel%s configured", channels, (channels == 1) ? "" : "s");

#if COR_FEATURE_CHANNEL_CRUD
  int stored = channelStoredLoad();                   // after the file's: a clash leaves the stored one out, not the file's

  if (stored > 0)
    COR_I("%d stored channel%s loaded", stored, (stored == 1) ? "" : "s");

#if COR_FEATURE_DATA_CHANNELS
  int storedData = dataChannelStoredLoad();           // after the file's, as Channels

  if (storedData > 0)
    COR_I("%d stored DataChannel%s loaded", storedData, (storedData == 1) ? "" : "s");
#endif

#if COR_FEATURE_ASSET_CHANNELS
  int storedAsset = assetChannelStoredLoad();         // after the file's, as Channels

  if (storedAsset > 0)
    COR_I("%d stored AssetChannel%s loaded", storedAsset, (storedAsset == 1) ? "" : "s");
#endif
#endif
}



// -----------------------------------------------------------------------------
//
// bridgesInit - open the transports, and hand each Channel to its Bridge
//
// LAST in startup: from here on, samples arrive on threads of the transports'
// own making, and everything one needs - the store, the caches, the hooks, and
// the Channels themselves - is already up.
//
static void bridgesInit(void)
{
  if (bridgeCount == 0)
    return;

  for (int i = 0; i < bridgeCount; i++)
  {
    BridgeDriver* driverP = &bridges[i];

    if (driverP->init == NULL)
      continue;

    //
    // The file the Channels came from - the default location too, when --bridgeConfig is not given.
    // Handing the plugin NULL then left it without its own settings (mqtt.server) while the broker
    // had made its Channels from that very file.
    //
    if (driverP->init(channelConfigPath(bridgeConfig), &bridgeBroker) != BRIDGE_OK)
      COR_X(1, "init failed for bridge plugin '%s'", (driverP->alias != NULL) ? driverP->alias : "?");

    COR_I("bridge '%s' up%s%s",
          (driverP->alias != NULL) ? driverP->alias : "?",
          (driverP->versionInfo != NULL) ? ": " : "",
          (driverP->versionInfo != NULL) ? driverP->versionInfo() : "");
  }

#if COR_FEATURE_BRIDGE_CRUD
  //
  // The stored Bridges - more transport instances of the plugins just brought up. One its plugin will not bring
  // up stays, not up, with the plugin's reason (GET /bridges); its channels go dormant below, saying so
  //
  for (BridgeInstance* biP = bridgeInstanceFirst(); biP != NULL; biP = biP->next)
  {
    char errBuf[256];

    if ((biP->driverP != NULL) && (bridgeInstanceUp(biP, errBuf, sizeof(errBuf)) != BRIDGE_OK))
      COR_W("bridge '%s' (plugin '%s') not up: %s", biP->alias, biP->plugin, errBuf);
  }
#endif

  //
  // And only now is each Channel handed to its Bridge. A driver cannot subscribe before its transport exists, so
  // this cannot move above init() - which is the whole reason the cache is filled first and the wire opened last.
  //
  bridgeChannelsHandOver(NULL);
}



// -----------------------------------------------------------------------------
//
// bridgesClose - take every bridge's transport down
//
// ⭐ Must run BEFORE the DB plugin is closed, and for the same reason the
// periodic loop is stopped first: a bridge thread inside sampleIn is on its way
// into the store, and dbClose underneath it is a read of a pool that has
// already been destroyed. A driver's close() does not return until its threads
// have stopped, which is what makes the ordering sufficient.
//
static void bridgesClose(void)
{
#if COR_FEATURE_BRIDGE_CRUD
  for (BridgeInstance* biP = bridgeInstanceFirst(); biP != NULL; biP = biP->next)
  {
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
    bridgeHttpListenStop(biP->alias);                 // as for a plugin's own Bridge below
#endif
    bridgeInstanceDown(biP);                          // before its plugin's close()
  }
#endif

  for (int i = 0; i < bridgeCount; i++)
  {
#if COR_FEATURE_BRIDGE_HTTP_LISTEN
    if (bridges[i].alias != NULL)
      bridgeHttpListenStop(bridges[i].alias);         // no handler of the bridge runs once close() begins
#endif

    if (bridges[i].close != NULL)
      bridges[i].close();
  }

#if COR_FEATURE_BRIDGE_CRUD
  bridgeInstancesRelease();
#endif
#if COR_FEATURE_DATA_CHANNELS
  dataChannelsRelease();                              // no bridge thread is left to deliver a record
#endif
#if COR_FEATURE_ASSET_CHANNELS
  assetChannelsRelease();                             // no bridge thread is left to deliver a model
#endif
}



// -----------------------------------------------------------------------------
//
// pernotQueryCallback - query entities for a periodic notification subscription
//
// Called by the pernot loop thread. Builds a DbQueryFilter from the
// pernot item's entity selectors and calls db.entityQuery.
//
// db.entityQuery (mongoc, corDB) allocates through corRest.kallocP.
// corRest is __thread; the pernot thread's copy is zero-initialised so we
// bring it up to working state on first call. Between pernot cycles we
// reset it — the produced entity array is cloned by the caller (through
// ldEntityToApi onto its own kaBuffer) before we return, so nothing
// outside this function holds pointers into corRest afterwards.
//
static CorNode* pernotQueryCallback(void* tenantP, LdPernotItem* itemP, void* allocP)
{
  if (db.entityQuery == NULL)
    return NULL;

  static __thread bool pernotCorRestInited = false;
  if (!pernotCorRestInited)
  {
    corAllocBufferInit(&corRest.kalloc, corRest.kallocBuffer, sizeof(corRest.kallocBuffer), 256 * 1024, NULL, "pernot");
    corRest.corJsonP = corJsonCreate(&corRest.corJson, &corRest.kalloc);
    corRest.kallocP  = &corRest.kalloc;
    pernotCorRestInited = true;
  }
  else
  {
    //
    // true = reuse. false frees the extra blocks and leaves the list that
    // holds them dangling, so the NEXT cycle frees them a second time - a
    // double free that only shows up once a cycle has outgrown the inline
    // buffer twice.
    //
    corAllocBufferReset(&corRest.kalloc, true);
  }

  //
  // One query per entity selector, the results merged without duplicates - a subscription's
  // entities[] is an OR of selectors, each an AND of its own type / id / idPattern, which one
  // filter cannot say. And the rest of the subscription's query - q, scopeQ, geoQ - on every one.
  //
  // It used to be one query, from the FIRST selector's type (and id) alone: the other selectors,
  // idPattern, scopeQ and geoQ were ignored (the last two were never even parsed), and it was
  // capped at 20 entities - a notification silently left the rest out. The selectors are read
  // from the stored subscription (the item is pinned by the loop), where their idPattern text is.
  //
  CorNode* entitiesP = corTreeLookup(itemP->subTree, LD_VOCAB_ENTITIES);
  CorNode* resultP   = NULL;

  for (CorNode* selP = (entitiesP != NULL) ? entitiesP->value.head : NULL; selP != NULL; selP = selP->next)
  {
    if (selP->type != CorObject)
      continue;

    CorNode* typeP      = corTreeLookup(selP, "type");
    CorNode* idP        = corTreeLookup(selP, "id");
    CorNode* idPatternP = corTreeLookup(selP, "idPattern");

    DbQueryFilter filter = {0};
    char*         typeV[2];
    char*         idV[2];

    if ((typeP != NULL) && (typeP->type == CorString))
    {
      if (strpbrk(typeP->value.s, "|&!(),;") != NULL)   // a type-selection expression (§ 7.2.2)
        filter.typeExpr = ldTypeExprParse(typeP->value.s, &corRest.kalloc);
      else
      {
        typeV[0] = typeP->value.s;
        typeV[1] = NULL;
        filter.typeV = typeV;
      }
    }

    if ((idP != NULL) && (idP->type == CorString))
    {
      idV[0] = idP->value.s;
      idV[1] = NULL;
      filter.idV = idV;
    }

    if ((idPatternP != NULL) && (idPatternP->type == CorString))
      filter.idPattern = idPatternP->value.s;

    //
    // x-ngsiv2-typePattern, in place of type: no store takes a regular expression on the type - every type is
    // queried, and the pattern then sees each entity's type as the subscription's @context names it
    //
    CorNode* typePatternP = corTreeLookup(selP, "x-ngsiv2-typePattern");
    regex_t  typeRe;

    if ((typePatternP != NULL) && ((typePatternP->type != CorString) || (regcomp(&typeRe, typePatternP->value.s, REG_EXTENDED | REG_NOSUB) != 0)))
      continue;   // checked when the subscription was made - never here

    filter.qExpr       = itemP->qExpr;
    filter.scopeExpr   = itemP->scopeExpr;
    filter.geoRel      = itemP->geoRel;
    filter.geometry    = itemP->geoGeometry;
    filter.coordinates = itemP->geoCoordinates;
    filter.geoproperty = itemP->geoProperty;
    filter.unpaged     = true;                     // every match - a notification is not a page

    CorNode* arrayP = NULL;
    bool     ok     = (db.entityQuery((Tenant*) tenantP, &filter, &arrayP) == DB_OK) && (arrayP != NULL);

    if (typePatternP != NULL)
    {
      if (ok == true)   // the entities whose type the pattern does not match unlinked, in one pass
      {
        CorNode* keptP = NULL;

        for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
        {
          if (ldEntityMatchTypePattern(&typeRe, corTreeLookup(eP, "type"), itemP->contextUrl, &corRest.kalloc) == false)
            continue;

          if (keptP == NULL)
            arrayP->value.head = eP;
          else
            keptP->next = eP;
          keptP = eP;
        }

        if (keptP == NULL)
          arrayP->value.head = NULL;
        else
          keptP->next = NULL;
        arrayP->value.tail = keptP;
      }

      regfree(&typeRe);
    }

    if (ok == false)
      continue;

    if (resultP == NULL)
    {
      resultP = arrayP;
      continue;
    }

    // Merge: an entity two selectors both match goes out once
    CorNode* nextP;
    for (CorNode* eP = arrayP->value.head; eP != NULL; eP = nextP)
    {
      nextP = eP->next;

      CorNode* eIdP = corTreeLookup(eP, "id");
      bool     dup  = false;

      if ((eIdP != NULL) && (eIdP->type == CorString))
      {
        for (CorNode* rP = resultP->value.head; (rP != NULL) && (dup == false); rP = rP->next)
        {
          CorNode* rIdP = corTreeLookup(rP, "id");
          dup = (rIdP != NULL) && (rIdP->type == CorString) && (strcmp(rIdP->value.s, eIdP->value.s) == 0);
        }
      }

      if (dup == false)
      {
        eP->next = NULL;
        corTreeChildAdd(resultP, eP);
      }
    }
  }

  return resultP;
}



// -----------------------------------------------------------------------------
//
// pernotTenantVisit - one tenant's pernot cache, and its Snapshots' own
//
#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
typedef struct PernotVisit
{
  LdPernotCacheVisitFn  visit;
  void*                 arg;
} PernotVisit;

//
// A Snapshot's own pernot cache: its notifications name the snapshot (NGSILD-Snapshot) - the item
// carries its tenant, the visit sets the snapshot. Pinned by snapshotTenantsVisit.
//
static void pernotSnapshotVisit(Tenant* snapTenantP, void* arg)
{
  PernotVisit* pvP = (PernotVisit*) arg;

  if (snapTenantP->pernotCacheP == NULL)
    return;

  corNgsild.snapshotId = snapTenantP->snapshotId;
  pvP->visit((LdPernotCache*) snapTenantP->pernotCacheP, pvP->arg);
  corNgsild.snapshotId = NULL;
}
#endif

static void pernotTenantVisit(Tenant* tP, LdPernotCacheVisitFn visit, void* arg)
{
  if (tP->pernotCacheP != NULL)
    visit((LdPernotCache*) tP->pernotCacheP, arg);

#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
  PernotVisit pv = { visit, arg };
  snapshotTenantsVisit(tP, pernotSnapshotVisit, &pv);
#endif
}



// -----------------------------------------------------------------------------
//
// brokerPernotCaches - every tenant's pernot cache, for the periodic loop
//
// The tenants: tenant0, then the list - published with a release store and never freed, so it
// is walked here without the tenant mutex, tenants created after startup included.
//
static void brokerPernotCaches(LdPernotCacheVisitFn visit, void* arg)
{
  pernotTenantVisit(&tenant0, visit, arg);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
    pernotTenantVisit(tP, visit, arg);
}



// -----------------------------------------------------------------------------
//
// entityReadLocal - one entity's latest LOCAL state by id, from a tenant (storage shape; NULL if there is none), for
// the notifier: the § 5.2.6.5.2 throttling flush (ldThrottleFlushStart: the coalesce-to-latest flush materializes the
// current state at flush time) and an entity read while a notification is built (ldNotifyEntityReadSet: NGSIv2's
// contextReferences).
//
// LOCAL view only: whether a notification must ASSEMBLE a distributed/split
// entity is the open spec-doubt #105 — until that resolves, the flush sends the
// triggering broker's local view (a distributed assemble per notification would
// be unaffordable on the write path; here it would be once-per-window, but the
// requirement itself is unsettled). From the SUBSCRIPTION's tenant - it was tenant0's,
// whatever the subscription's.
//
static CorNode* entityReadLocal(void* tenantP, const char* entityId, void* allocP)
{
  (void) allocP;
  if (db.entityRetrieve == NULL)
    return NULL;

  CorNode* entityP = NULL;
  if (db.entityRetrieve((tenantP != NULL) ? (Tenant*) tenantP : &tenant0, entityId, &entityP) != DB_OK)
    return NULL;

  return entityP;
}



// -----------------------------------------------------------------------------
//
// brokerTenantCaches - every tenant's caches, for the periodic ticks (throttle flush, CSR-subs)
//
// tenant0, then the list - published with a release store and never freed, so it is walked
// without the tenant mutex, tenants created after startup included.
//
static void tenantCachesVisit(Tenant* tP, LdTenantCachesVisitFn visit, void* arg)
{
  LdTenantCaches tc = { tP, (LdSubCache*) tP->subCacheP, (LdSubCache*) tP->regSubCacheP, (LdRegCache*) tP->regCacheP };

  //
  // The tick runs AS the visited tenant, as a request runs as its own: what it sends goes out
  // tagged with it (NGSILD-Tenant - and NGSILD-Snapshot for a Snapshot's own tenant), and it has
  // no request to take the tenant from.
  //
  corNgsild.tenantP    = tP;
  corNgsild.tenantName = tenantApiName(tP);
  corNgsild.snapshotId = tP->snapshotId;

  visit(&tc, arg);

  corNgsild.tenantP    = NULL;
  corNgsild.tenantName = NULL;
  corNgsild.snapshotId = NULL;
}

#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
typedef struct TenantCachesVisit
{
  LdTenantCachesVisitFn  visit;
  void*                  arg;
} TenantCachesVisit;

static void tenantCachesSnapshotVisit(Tenant* snapTenantP, void* arg)
{
  TenantCachesVisit* tvP = (TenantCachesVisit*) arg;

  tenantCachesVisit(snapTenantP, tvP->visit, tvP->arg);
}
#endif

static void brokerTenantCaches(LdTenantCachesVisitFn visit, void* arg)
{
#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
  TenantCachesVisit tv = { visit, arg };
#endif

  for (Tenant* tP = &tenant0; tP != NULL; tP = (tP == &tenant0)? __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE) : tP->next)
  {
    tenantCachesVisit(tP, visit, arg);
#if COR_FEATURE_SNAPSHOT_SUBSCRIPTIONS
    snapshotTenantsVisit(tP, tenantCachesSnapshotVisit, &tv);   // the subscriptions on its Snapshots (throttle flush)
#endif
  }
}



#if COR_FEATURE_METRICS
// -----------------------------------------------------------------------------
//
// storePauseMetricValues - storePauseValues as the metrics read them (metricsStorePauseValuesSet)
//
static void storePauseMetricValues(bool* pausedP, uint64_t* refusedP)
{
  char     reason[8];
  uint64_t sinceNs;

  *pausedP = storePauseValues(&sinceNs, reason, sizeof(reason), refusedP);
}
#endif



// -----------------------------------------------------------------------------
//
// deprecatedPathWarning - NGSILD-Warning 299 on a resource under its path before /ngsi-ld/ex/v1 (deprecated in 0.11.0)
//
// The Bridges, Channels, DataChannels, AssetChannels and timepoint resources are answered under /ngsi-ld/v1 as well
// (doc/ex-prefix.md); a client using those paths is told so in every response, its refusals included. Matched on
// the service the request was routed to, not on the URL.
//
static void deprecatedPathWarning(void)
{
  const char* url = (corRest.serviceP != NULL) ? corRest.serviceP->url : NULL;

  if ((url == NULL) || (strncmp(url, "/ngsi-ld/v1/", sizeof("/ngsi-ld/v1/") - 1) != 0))
    return;

  const char*        resource    = &url[sizeof("/ngsi-ld/v1/") - 1];
  static const char* resourceV[] = { "bridges", "channels", "dataChannels", "assetChannels", "temporal/timepoint" };

  for (unsigned int ix = 0; ix < sizeof(resourceV) / sizeof(resourceV[0]); ix++)
  {
    int len = strlen(resourceV[ix]);

    if ((strncmp(resource, resourceV[ix], len) != 0) || ((resource[len] != 0) && (resource[len] != '/')))
      continue;

    // 299 coraine "/ngsi-ld/v1/<resource> is deprecated - use /ngsi-ld/ex/v1/<resource>"
    char* warning = (char*) corAlloc(&corRest.kalloc, 2 * len + 96);

    if (warning == NULL)
      return;

    int pos = 0;
    memcpy(&warning[pos], "299 coraine \"/ngsi-ld/v1/", sizeof("299 coraine \"/ngsi-ld/v1/") - 1);  pos += sizeof("299 coraine \"/ngsi-ld/v1/") - 1;
    memcpy(&warning[pos], resourceV[ix], len);                                                    pos += len;
    memcpy(&warning[pos], " is deprecated - use /ngsi-ld/ex/v1/", sizeof(" is deprecated - use /ngsi-ld/ex/v1/") - 1);  pos += sizeof(" is deprecated - use /ngsi-ld/ex/v1/") - 1;
    memcpy(&warning[pos], resourceV[ix], len);                                                    pos += len;
    memcpy(&warning[pos], "\"", sizeof("\""));                                                 // with its NUL

    corRestOutHeaderAdd("NGSILD-Warning", warning);
    return;
  }
}



// -----------------------------------------------------------------------------
//
// brokerPreServiceHook - chain the tenant + metrics pre-service work
//
// Tenant hook goes first; on its failure we skip the metric bump — a
// request that failed tenant resolution is effectively rejected before
// it hits a service routine.
//
static bool brokerPreServiceHook(void)
{
  deprecatedPathWarning();   // first: a refusal below carries it too

  // Over the memory budget: refused before anything is resolved or downloaded for it (memoryBudget.h)
  if (memoryBudgetAdmit() == false)
    return false;

  // The store paused - it cannot keep a write: every request that writes is refused (storePause.h)
  if (storePauseAdmit() == false)
    return false;

  // § 6.2.2 Accept-header precondition FIRST — a Not Acceptable media type is a
  // 406 that must trump any other 4xx (e.g. an unacceptable Accept on a retrieve
  // of a missing entity is 406, not 404) and, being a precondition, must reject
  // BEFORE the service routine runs so an unacceptable Accept on a write has no
  // side effect (spec-doubt #109).
#if COR_FEATURE_SSE
  if ((sseStreamCreate() == false) && (ldAcceptPrecondition() == false))
    return false;
#else
  if (!ldAcceptPrecondition())
    return false;
#endif

  // Resolve @context unconditionally so service routines see corNgsild.contextP
  // populated whether the request had URL params, a body, or neither
  // (e.g. GET /types/Building with just a Link header).
  //
  // It answers false when the request NAMED an @context that could not be
  // retrieved. It does not raise the error itself - only here is it known
  // whether the operation uses the context at all - so the 504 is raised here,
  // for GET and HEAD, whose response body is compacted against it. Carrying on
  // would compact against core and advertise core in the response Link header:
  // self-consistent, wrong, and silent.
  //
  // Scope: GET and HEAD, whose response body is compacted against the context.
  // A request that named a context we cannot fetch cannot be answered honestly
  // there - and answering it against core instead, while advertising core, is
  // what this fixes.
  //
  // ⚠️ Deliberately NOT wider, though wider is arguably more correct.
  // entity_delete_with_unresolvable_context asserts that DELETE /entities/{id}
  // with an undownloadable Link @context SUCCEEDS: no body either way and the id
  // is already a full URI. That test cites no clause - it is a decision of ours,
  // not a spec rule - and widening this would silently change it.
  //
  // ❓ OPEN, with ETSI TC DATA (asked 2026-09-17), because the spec does not say
  // and TP 043_01 covers only the five CREATE cases - nothing for reads or
  // deletes. Three positions: (a) silently ignore a context the operation cannot
  // use, (c) 400 for naming one an endpoint never uses, (b) always fetch and
  // fail. What the answer has to settle first is whether the requirement is a
  // property of the ENDPOINT or of the REQUEST, because these all use the
  // context invisibly and none of them is a GET:
  //
  //   DELETE /entities/{id}?type=T          - `type` is expanded (registration matching)
  //   DELETE /entities/{id}/attrs/{attr}    - the attribute name is expanded
  //   DELETE /entities (purge)              - carries many name-carrying params
  //
  // and one goes the other way: POST /entityOperations/delete is 504'd by the
  // parse hook today, though its body is an array of ids with nothing to expand.
  //
  // A per-REQUEST rule (reject iff the context is really used) is precise and
  // makes one endpoint's contract depend on which params came with the call. A
  // per-ENDPOINT rule is predictable and over-rejects. Not guessing: the narrow
  // fix lands, the rest waits for the answer.
  //
  // If corJsonld's error callback already named WHY (a cyclic @context, say),
  // contextError is set and that answer stands - it is one the client can act
  // on, where "unable to retrieve" is vaguer and wrong.
  //
  bool contextOk = ldContextResolve();

  //
  // An error corNgsild has already RAISED is unconditional, whatever the verb:
  // a malformed Link header is a malformed request even for an operation that
  // would never have used the @context, and a cyclic @context has already been
  // named more precisely than anything decided here could name it.
  //
  // Checked explicitly rather than left to fall out of the 504 branch below.
  // It did fall out - ldError sets the response error immediately, so the 400
  // stood anyway - but only by accident, and an accident is not a rule.
  //
  if (corNgsild.contextError == true)
    return false;

  //
  // Retrievability is the conditional half: the @context was named and could
  // not be fetched, which only matters if this request uses it.
  //
  if (!contextOk && (corRest.in.verb == CorVerbGet || corRest.in.verb == CorVerbHead))
  {
    ldError(504, LD_ERROR_LD_CONTEXT_NOT_AVAILABLE, "Context Not Available",
            "unable to retrieve @context from '%s'", corNgsild.contextUnavailableUrl);
    corNgsild.contextError = true;
    return false;
  }

  if (!ldUrlWildcardCheck())
    return false;
#if COR_FEATURE_AUTH
  //
  // May it - BEFORE the tenant is resolved: resolving it creates it, for a create operation, and a
  // request that may not must leave nothing behind
  //
  if (!authAuthorize())
    return false;
#endif
#if !COR_FEATURE_GEOQ
  //
  // No geo-queries in this build: a georel in the URL is refused, before the tenant (which a create would make)
  //
  if (geoQueryRefused())
    return false;
#endif
  if (!tenantPreServiceHook())
    return false;
  if (!ldSnapshotWriteGuard())
    return false;
#if COR_FEATURE_METRICS
  metricsPreService();
#endif
  return true;
}



// -----------------------------------------------------------------------------
//
// brokerPostResponseHook - metrics first (captures status), then notify dispatch
//
static void brokerPostResponseHook(void)
{
#if COR_FEATURE_METRICS
  metricsPostResponse();
#endif
  ldNotifyDispatchPending();
  ldCsrSubDispatchPending();
  troeDispatchPending();
  bridgeRequestsReleasePending();     // after the notifications - a goal's events must not overtake them
  dbExpiredEntityDispatchPending();   // transient Entities a read found expired
  ldRegCacheProbePending();
  ldSubEntityTypeExprsRelease();   // free the per-request subscription type-expr scratch
  ldSnapshotRequestRelease();      // the Snapshot a read was routed to (NGSILD-Snapshot), pinned till now
  ldEntityMapRequestRelease();     // the EntityMap the request created or paged, pinned till now
  ldEntitySelectorsRequestRelease();  // a POST Query's EntitySelectors: their compiled idPatterns
#if COR_FEATURE_AUTH
  authRelease();                   // the sender's identity back to the auth plugin
#endif
#if COR_FEATURE_HEALTH
  healthRequestEnd();              // last: a request stuck in its post-response work is still in flight
#endif
}



// -----------------------------------------------------------------------------
//
// brokerRenderHook - --troeSync: the request's TRoE events handed over before the response, then
// corNgsild's render hook (chained on - it runs once the service routine is done)
//
static CorRestHook renderNext = NULL;

static void brokerRenderHook(void)
{
  troeDispatchPending();
  renderNext();
}



#if COR_FEATURE_METRICS
// -----------------------------------------------------------------------------
//
// brokerNotifyStatsHook - called by corNgsild when any notification is POSTed
//
static void brokerNotifyStatsHook(bool csrSub, bool success)
{
  if (csrSub) metricsCsrNotificationSent(success);
  else        metricsNotificationSent(success);
}
#endif



// -----------------------------------------------------------------------------
//
// subStatusStore - corNgsild gave a subscription a status itself - stopped (x-ngsiv2-maxFailsLimit reached) or paused
//                  (oneshot notified): its stored document says so, isActive false and the status - read again by a
//                  PATCH, a restart, GET from another broker
//
static void subStatusStore(LdSubCacheItem* itemP, void* tenantP)
{
  if ((tenantP == NULL) || (itemP->subId == NULL) || (db.subscriptionUpdate == NULL))
    return;

  //
  // An allocator of its own: on the notification sender's thread (an answer counted there) no request is bound
  //
  char      kaBuffer[1024];
  CorAlloc  kalloc;

  corAllocBufferInit(&kalloc, kaBuffer, sizeof(kaBuffer), 1024, NULL, "sub-status");

  CorNode* fragP = corTreeObject(&kalloc, NULL);

  corTreeChildAdd(fragP, corTreeBoolean(&kalloc, LD_VOCAB_IS_ACTIVE, false));
  corTreeChildAdd(fragP, corTreeString(&kalloc, LD_VOCAB_STATUS, ldSubStatusToString(itemP->status)));

  if (db.subscriptionUpdate((Tenant*) tenantP, itemP->subId, fragP) != DB_OK)
    COR_E("subscription %s: %s, and not stored - notified again after a restart", itemP->subId, ldSubStatusToString(itemP->status));

  corAllocBufferReset(&kalloc, false);
}



// -----------------------------------------------------------------------------
//
// brokerLinkedEntitiesHook - called by corNgsild when notification.join is set
//
static void brokerLinkedEntitiesHook(CorNode* dataArrayP, const char* mode, int joinLevel, bool sysAttrs, void* tenantP)
{
  ldLinkedEntitiesNotifApiArray(dataArrayP, mode, joinLevel, sysAttrs, (Tenant*) tenantP);
}



// -----------------------------------------------------------------------------
//
// contextSourceExtrasLoad - parse the file into ldContextSourceExtras (§ 5.2.6.5.6)
//
// `cliPath` is the value of --contextSourceExtras (NULL if not supplied).
// On no CLI override, falls back to the install-time default at
// /opt/seamware/etc/contextSourceExtras.json (regenerated on every build) - or in the
// directory SEAMWARE_ETC_DIR names, as for the default bridges.json.
//
// Parses with the startup pool (corRest.kalloc) so the raw text and the
// transient parse tree are freed by the pool reset that the caller does
// right after; corTreeClone(NULL, parsed) deep-copies into the tree heap,
// which persists for the broker's lifetime.
//
// CLI override: parse / open / read errors are fatal — misconfiguration
// must surface now, not later via a 500 on /info/sourceIdentity.
// Install-time default: missing file is silently OK (no extras rendered).
//
static void contextSourceExtrasLoad(const char* cliPath)
{
  const char* path        = cliPath;
  bool        cliSupplied = (cliPath != NULL);
  char        defaultPath[1024];

  if (path == NULL)
  {
    const char* etcDir = getenv("SEAMWARE_ETC_DIR");

    if ((etcDir == NULL) || (*etcDir == 0))
      etcDir = "/opt/seamware/etc";

    snprintf(defaultPath, sizeof(defaultPath), "%s/contextSourceExtras.json", etcDir);
    path = defaultPath;
  }

  FILE* fp = fopen(path, "r");
  if (fp == NULL)
  {
    if (cliSupplied)
      COR_X(1, "--contextSourceExtras: cannot open '%s'", path);
    return;
  }

  fseek(fp, 0, SEEK_END);
  long fsz = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  if (fsz <= 0 || fsz > 1024 * 1024)
  {
    fclose(fp);
    COR_X(1, "contextSourceExtras: '%s' empty or too large (max 1 MiB)", path);
  }

  char* buf = (char*) corAlloc(&corRest.kalloc, fsz + 1);
  if (fread(buf, 1, fsz, fp) != (size_t) fsz)
  {
    fclose(fp);
    COR_X(1, "contextSourceExtras: read failed on '%s'", path);
  }
  fclose(fp);
  buf[fsz] = 0;

  CorNode* parsed = corJsonParse(corRest.corJsonP, buf);
  if (parsed == NULL)
    COR_X(1, "contextSourceExtras: '%s' is not valid JSON", path);

  ldContextSourceExtras = corTreeClone(NULL, parsed);
}



// -----------------------------------------------------------------------------
//
// pemFileRead - the whole of a PEM file (--key, --cert), for libmicrohttpd's in-memory TLS credentials
//
// The text stays allocated for the broker's life: libmicrohttpd keeps the pointers it is given. A file that
// cannot be read, is empty or larger than 1 MiB, or has no PEM block in it stops the start - a broker asked
// for HTTPS does not start without it.
//
static char* pemFileRead(const char* option, const char* path)
{
  FILE* fp = fopen(path, "r");
  if (fp == NULL)
    COR_X(1, "%s: cannot open '%s': %s", option, path, strerror(errno));

  fseek(fp, 0, SEEK_END);
  long fsz = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  if ((fsz <= 0) || (fsz > 1024 * 1024))
  {
    fclose(fp);
    COR_X(1, "%s: '%s' is empty or too large (max 1 MiB)", option, path);
  }

  char* pem = (char*) corMalloc(fsz + 1);
  if (pem == NULL)
    COR_X(1, "%s: out of memory reading '%s'", option, path);

  if (fread(pem, 1, fsz, fp) != (size_t) fsz)
  {
    fclose(fp);
    COR_X(1, "%s: cannot read '%s'", option, path);
  }
  fclose(fp);
  pem[fsz] = 0;

  if (strstr(pem, "-----BEGIN ") == NULL)
    COR_X(1, "%s: '%s' is not a PEM file (no -----BEGIN line)", option, path);

  return pem;
}



// -----------------------------------------------------------------------------
//
// httpEndpointDetect - discover the LAN address peers can actually use to reach us
//
// The forwarded Link header, distributed-subscription callbacks, and served
// @context URLs all embed ldBrokerHttpEndpoint, so it must resolve to an address
// reachable from the OTHER brokers on the network — not "localhost".
//
// The naive route trick (connect a UDP socket to a public IP, read getsockname)
// returns whatever interface owns the default route. On a host running a VPN such
// as CloudflareWARP that is the tunnel address (a /32, POINTOPOINT), which peers on
// the LAN cannot reach. So we scan the interfaces directly and pick the best one:
//
//   hard reject   loopback, admin-down, no-carrier, point-to-point (VPN tun), /32 host addr
//   deprioritize  container/virtual/VPN interface names (docker*, veth*, br-*, tun*, ...)
//   prefer        physical-looking names (en*, eth*, wl*) and RFC-1918 private ranges
//
// The winner becomes the DEFAULT for --httpEndpoint; an explicit --httpEndpoint
// always overrides. Returns true and fills endpoint[] on success.
//
static bool httpEndpointDetect(char* endpoint, size_t endpointLen, unsigned short port)
{
  static const char* virtualPrefix[] =
  {
    "docker", "veth", "br-", "virbr", "vnet", "vmnet", "vbox",
    "tun", "tap", "wg", "tailscale", "zt", "cni", "flannel", "cali", "warp"
  };

  struct ifaddrs* ifList = NULL;
  if (getifaddrs(&ifList) != 0)
    return false;

  char bestIp[INET_ADDRSTRLEN] = { 0 };
  int  bestScore               = -1000000;

  for (struct ifaddrs* ifP = ifList; ifP != NULL; ifP = ifP->ifa_next)
  {
    if (ifP->ifa_addr == NULL)                        continue;
    if (ifP->ifa_addr->sa_family != AF_INET)          continue;   // IPv4 only

    unsigned int flags = ifP->ifa_flags;
    if (flags & IFF_LOOPBACK)                         continue;   // 127.0.0.0/8
    if ((flags & IFF_UP) == 0)                        continue;   // administratively down
    if ((flags & IFF_RUNNING) == 0)                   continue;   // no carrier
    if (flags & IFF_POINTOPOINT)                      continue;   // VPN tunnel (WARP, ppp, ...)

    // A /32 host address is not a usable LAN prefix — another VPN/tunnel tell.
    if (ifP->ifa_netmask != NULL)
    {
      uint32_t mask = ntohl(((struct sockaddr_in*) ifP->ifa_netmask)->sin_addr.s_addr);
      if (mask == 0xffffffff)                         continue;
    }

    struct sockaddr_in* sa = (struct sockaddr_in*) ifP->ifa_addr;
    char                ip[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof(ip)) == NULL)  continue;

    const char* name  = (ifP->ifa_name != NULL) ? ifP->ifa_name : "";
    int         score = 0;

    for (unsigned int i = 0; i < sizeof(virtualPrefix) / sizeof(virtualPrefix[0]); i++)
    {
      if (strncmp(name, virtualPrefix[i], strlen(virtualPrefix[i])) == 0)
      {
        score -= 1000;   // last resort only
        break;
      }
    }

    if ((strncmp(name, "en", 2) == 0) || (strncmp(name, "eth", 3) == 0) ||
        (strncmp(name, "wl", 2) == 0) || (strncmp(name, "em", 2) == 0))
      score += 100;      // physical-looking name

    uint32_t a = ntohl(sa->sin_addr.s_addr);
    if (((a & 0xff000000) == 0x0a000000) ||           // 10.0.0.0/8
        ((a & 0xfff00000) == 0xac100000) ||           // 172.16.0.0/12
        ((a & 0xffff0000) == 0xc0a80000))             // 192.168.0.0/16
      score += 10;       // RFC-1918 private — a LAN broker's reachable address

    if (score > bestScore)
    {
      bestScore = score;
      strncpy(bestIp, ip, sizeof(bestIp) - 1);
      bestIp[sizeof(bestIp) - 1] = 0;
    }
  }

  freeifaddrs(ifList);

  if (bestIp[0] == 0)
    return false;

  snprintf(endpoint, endpointLen, "%s://%s:%u", https ? "https" : "http", bestIp, (unsigned) port);
  return true;
}



// -----------------------------------------------------------------------------
//
// main -
//
int main(int argC, char* argV[])
{
  // Strip path from program name (use basename only)
  char* progName = strrchr(argV[0], '/');
  progName = (progName != NULL) ? progName + 1 : argV[0];

  crashReportInstall(argC, argV);

  //
  // SIGPIPE ignored: a write to a socket whose peer has gone (an HTTP client, a WebSocket, a notification
  // receiver, a TLS connection through OpenSSL) fails with EPIPE, handled where it is made - the signal's
  // default action would end the broker. Before any thread or plugin starts, so every one inherits it.
  //
  signal(SIGPIPE, SIG_IGN);

#if COR_OPTIMIZE_SIZE
  //
  // One malloc arena for the process. glibc gives each thread an arena of its own, and an arena keeps the
  // peak of the largest request its thread ran: ~5.5 MB after a 1000-entity batch, per thread - up to 32 such
  // peaks with mongoc's 32 workers (doc/building-details.md#cor_optimize). The threads then share one
  // arena's lock. MALLOC_ARENA_MAX in the environment still decides, when set. Before any thread starts.
  //
  if (getenv("MALLOC_ARENA_MAX") == NULL)
    mallopt(M_ARENA_MAX, 1);
#endif

  //
  // --version is answered before kargs is initialized and before any plugin is
  // loaded: asking a binary what it is must not depend on a plugin directory
  // being present, nor on a DB plugin being loadable. It is the one question a
  // broken installation still has to be able to answer.
  //
  // corArgsPeek is what makes that possible without hand-parsing argV - it reads
  // the option table directly, answers "SET" for a CorArgBool, and matches the short
  // name too. It is the same mechanism the plugin peek below uses.
  //
  if (corArgsPeek(argC, argV, kargV, "--version") != NULL)
  {
    printf("%s %s\n", progName, CORAINE_VERSION);

    //
    // The feature set belongs here for the same reason the version does: it is
    // a property of the BINARY, not of a running broker, and a build with an
    // endpoint compiled out looks identical from the outside until asked. Every
    // feature is listed with its value - a missing name would be ambiguous
    // between "off" and "this build is too old to know the name".
    //
    printf("features:");
    for (int ix = 0; coraineFeatures[ix].name != NULL; ix++)
      printf(" %s=%d", coraineFeatures[ix].name, coraineFeatures[ix].on ? 1 : 0);
    printf("\n");

    //
    // The HTTP server, on a line of its own and NOT in the feature set above.
    // Those are booleans - is this capability in the build - and this is a
    // choice between two implementations of a capability that is always in it.
    // Folding it in would mean inventing a feature name whose "off" meant
    // nothing, and it is also read differently: a test file asks
    // REQUIRE_HTTPSERVER for one current value out of alternatives, where
    // REQUIRE_FEATURE asks for membership of a set.
    //
    // GET /build reports the same thing to a RUNNING broker; this line is what
    // answers before one has started, which is when the test harness asks.
    //
    // The one this broker runs - --httpServer, or its environment variable, as the start would read them (the
    // environment is not read yet here); a name it is not built with is the start's error, and the default is
    // said then. httpServers: every one it is built with.
    //
    const char* runs = corArgsPeek(argC, argV, kargV, "--httpServer");
    if (runs == NULL)
      runs = getenv("CORAINE_HTTPSERVER");
    if ((runs == NULL) || (coraineHttpServerBuilt(runs) == false))
      runs = coraineHttpServers[0];

    printf("httpServer: %s\n", runs);
    printf("httpServers:");
    for (int ix = 0; coraineHttpServers[ix] != NULL; ix++)
      printf(" %s", coraineHttpServers[ix]);
    printf("\n");

    // What the defaults spend RAM on (COR_OPTIMIZE) - a choice of two too, so a line of its own
    printf("optimize: %s\n", CORAINE_OPTIMIZE);

    //
    // The plugins this broker would find and take, per kind, as its options name them (pluginsFound): what a
    // start can be given. The plugin directory is the one a start uses - SEAMWARE_PLUGIN_DIR, else the
    // default. Last, so a reader of the five lines above reads them as before.
    //
    static const char* const kindV[] = { "db", "troe", "api", "auth", "bridges", "transports", NULL };
    char                     found[1024];

    corPluginSetBaseDir("/opt/seamware/plugins", "SEAMWARE_PLUGIN_DIR");
    printf("plugins:");
    for (int ix = 0; kindV[ix] != NULL; ix++)
      printf(" %s=%s", kindV[ix], pluginsFound(kindV[ix], ',', found, sizeof(found)));
    printf("\n");

    exit(0);
  }

  CorArgsStatus ks = corArgsInit(progName, kargV, "CORAINE");
  if (ks != CorArgsOk)
    COR_X(1, "corArgsInit failed: %s", corArgsStatus(ks));

  corPluginSetBaseDir("/opt/seamware/plugins", "SEAMWARE_PLUGIN_DIR");

  bool startupError = pluginsLoad(argC, argV);

  //
  // A plugin built against another CorNode layout: its refusal is the last thing said - not the usage,
  // nor one of its options reported unknown
  //
  if (corPluginRefused() == true)
    exit(1);

  ks = corArgsParse(argC, argV);
  if (ks != CorArgsOk)
    COR_X(1, "corArgsParse failed: %s", corArgsStatus(ks));

  if (startupError)
  {
    corArgsUsage();
    exit(1);
  }

  //
  // The HTTP server: one this broker is built with. With both (COR_HTTP_SERVER=both) the one asked for is
  // selected now, before anything of corRest's is called.
  //
  if (coraineHttpServerBuilt(coraineHttpServer) == false)
    COR_X(1, "--httpServer %s: this broker is built with %s (httpServers in --version) - mhd is libmicrohttpd, builtin corHttp",
          coraineHttpServer, (coraineHttpServers[1] != NULL) ? "both, mhd and builtin" : (strcmp(coraineHttpServers[0], "mhd") == 0) ? "mhd only" : "builtin only");
#if COR_HTTP_SERVER_MHD && COR_HTTP_SERVER_BUILTIN
  corRestBackendSelect(coraineHttpServer);
#endif

#if COR_FEATURE_POLICY_API
  //
  // POLICY_API needs libmicrohttpd: its port is a second listener, and only libmicrohttpd serves one. In a build
  // with both servers it is in, and refused here with the built-in one rather than started without its port.
  //
  if ((policyApiPort != 0) && (strcmp(coraineHttpServer, "mhd") != 0))
    COR_X(1, "--policyApiPort: the policy API (POLICY_API) is served on a port of its own, which only libmicrohttpd has - start with --httpServer mhd, or without --policyApiPort");
#endif

  //
  // HTTPS: --key and --cert go with --https, and --https with a server that has TLS. The credentials are read
  // now, before anything else is started - a broker asked for HTTPS stops here rather than serve in the clear
  // or fail later; corRestStart hands them to libmicrohttpd (MHD_USE_TLS).
  //
  if (https)
  {
    if ((httpsKey == NULL) || (httpsCert == NULL))
      COR_X(1, "--https needs --key (the server's private key) and --cert (its certificate), PEM files");
    if (strcmp(coraineHttpServer, "mhd") != 0)
      COR_X(1, "--https: the %s HTTP server has no TLS - libmicrohttpd has (--httpServer mhd, in a broker built with it: httpServers in --version)", coraineHttpServer);

    char* keyPem  = pemFileRead("--key",  httpsKey);
    char* certPem = pemFileRead("--cert", httpsCert);

    corRestHttpsServerCredentialsSet(keyPem, certPem);
  }
  else if ((httpsKey != NULL) || (httpsCert != NULL))
    COR_X(1, "--key and --cert are the HTTPS server's - they need --https");

  ldNotifyValueChangeOnly = notifyValueChangeOnly;
  ldSplitEntities       = !noSplitEntities;  // default: true (split entities is standard NGSI-LD behavior)
  ldSubSplitEntities    = subSplitEntities;  // default: false - a Subscription's own default, not a query's
  ldOrderDistributed    = orderDistributed;  // default: false - orderBy needs local=true (§ 10.4.3.4, § 11.3.3.4)
  ldDistributed         = distributed;      // default: false — every entity operation stays local until asked otherwise
  ldTimestampHighPrecision = highPrecision;  // default false → 6 fractional digits (§5.2.2.4); -hp → 9
  ldBrokerStartTimeSec  = (long long) time(NULL);

  //
  // Externally-reachable HTTP base URL — embedded in forwarded Link headers,
  // the callback root of derived (distributed) subscriptions (§ 10.5.2.4), and
  // served @context URLs. Peers on other hosts must be able to reach it, so the
  // default is auto-discovered from the LAN interfaces (httpEndpointDetect);
  // --httpEndpoint overrides, and http://localhost:<port> is the last-resort
  // fallback when no usable interface is found.
  //
  const char* endpointSource;
  if (httpEndpoint != NULL)
  {
    ldBrokerHttpEndpoint = httpEndpoint;
    endpointSource       = "--httpEndpoint";
  }
  else
  {
    static char defaultEndpoint[64];
    if (httpEndpointDetect(defaultEndpoint, sizeof(defaultEndpoint), port))
      endpointSource = "auto-detected LAN IP";
    else
    {
      snprintf(defaultEndpoint, sizeof(defaultEndpoint), "%s://localhost:%u", https ? "https" : "http", (unsigned) port);
      endpointSource = "fallback (no LAN interface found)";
    }
    ldBrokerHttpEndpoint = defaultEndpoint;
  }

  //
  // contextSourceAlias base for Via headers and /info/sourceIdentity
  // (NGSI-LD TS 104-176 § 6.4.11, § 9.7). It has to be UNIQUE PER BROKER: loop detection
  // treats a registration whose probed alias equals ours as pointing back at
  // us, and drops the forward — silently, for an inclusive registration.
  //
  // It is therefore derived from the broker's own advertised endpoint, whose
  // authority (host[:port]) is exactly "who I am on the network": an explicit
  // --httpEndpoint when given, else the auto-detected LAN address.
  //
  // The old default was "<argv0-basename>:<port>", which is unique only when
  // brokers differ by PORT. Two brokers on separate hosts or containers both
  // listening on 1026 — the ordinary deployment — both called themselves
  // "coraine:1026", so neither would forward to the other. Ports differing is
  // exactly the test topology, which is why no test ever caught it.
  //
  // --csourceAlias still wins, and the basename form remains the last resort.
  //
  if (csourceAlias != NULL)
    ldCsourceAliasBase = csourceAlias;
  else
  {
    static char defaultAlias[128];
    const char* authority = strstr(ldBrokerHttpEndpoint, "://");

    authority = (authority != NULL) ? authority + 3 : ldBrokerHttpEndpoint;

    if (authority[0] != 0)
    {
      const char* slash = strchr(authority, '/');
      int         len   = (slash != NULL) ? (int) (slash - authority) : (int) strlen(authority);

      if (len > (int) sizeof(defaultAlias) - 1)
        len = sizeof(defaultAlias) - 1;

      memcpy(defaultAlias, authority, len);
      defaultAlias[len] = 0;
    }
    else
    {
      const char* basename = argV[0];
      for (const char* p = argV[0]; *p != 0; p++)
        if (*p == '/') basename = p + 1;

      snprintf(defaultAlias, sizeof(defaultAlias), "%s:%u", basename, (unsigned) port);
    }

    ldCsourceAliasBase = defaultAlias;
  }


  //
  // The log: stdout (the default - a container, systemd and a terminal all take it from there), a file
  // (<logDir>/coraine.log), or both. Checked before the log exists, so said on stderr.
  //
  bool logFile;
  bool logStdout;

  if      (strcmp(logTo, "stdout") == 0) { logFile = false; logStdout = true;  }
  else if (strcmp(logTo, "file")   == 0) { logFile = true;  logStdout = false; }
  else if (strcmp(logTo, "both")   == 0) { logFile = true;  logStdout = true;  }
  else
  {
    fprintf(stderr, "%s: --logTo '%s' is none of stdout, file, both\n", progName, logTo);
    exit(1);
  }

  //
  // -fg: removed in 0.8.0 - refused, so that a script or unit still passing it is fixed rather than silently accepted
  //
  if (fg == true)
  {
    fprintf(stderr, "%s: -fg / --foreground was removed in 0.8.0: the broker runs in the foreground by default (--daemon detaches) - drop the option\n", progName);
    exit(1);
  }

  //
  // A daemon's stdout is /dev/null: a log there is no log at all
  //
  if ((daemonMode == true) && (logStdout == true))
  {
    fprintf(stderr, "%s: --daemon with --logTo %s: a daemon's stdout is /dev/null - use --logTo file\n", progName, logTo);
    exit(1);
  }


  startupLog("coraine", traceLevels, (logFile == true) ? logDir : NULL, logStdout);   // the log, and the libraries' log through it - as coraine-import's

#if COR_FEATURE_LOG_LINES
  if ((logLines > 0) && (corLogRingInit((size_t) logLines * 1024) == false))
    COR_X(1, "--logLines %d: no memory for it", logLines);
#endif

  //
  // --daemon: detached here - after the log file is open (a --logDir that cannot be written is said on
  // the terminal), and before the first thread and the first store lock (a fork copies one thread, and
  // a POSIX record lock is not inherited)
  //
  if (daemonMode == true)
  {
    if (corDaemonize() != 0)
      COR_X(1, "--daemon: cannot detach from the terminal: %s", strerror(errno));

    //
    // There is no pid file: this line is where the daemon's pid is found, so it is written always, not
    // only with -v (one thread so far - the switch is nobody else's to see)
    //
    bool info = corLogInfo;

    corLogInfo = true;
    COR_I("--daemon: detached, pid %d", (int) getpid());
    corLogInfo = info;
  }

#if COR_FEATURE_LOG_TRIM
  //
  // The log file kept in bounds (doc/log-file.md) - its thread started after --daemon's fork
  //
  if ((logTrimAt > 0) && (logTrimTo >= logTrimAt))
    COR_X(1, "--logTrimTo %d: must be under --logTrimAt %d", logTrimTo, logTrimAt);

  if (logFile == true)
    logTrimInit(logDir, "coraine", logTrimAt, logTrimTo, logTrimKeep, logTrimKeepFor);
  else
    logTrimLimitsSet(logTrimAt, logTrimTo, logTrimKeep, logTrimKeepFor);   // no file: GET /admin/log says the limits all the same
#endif

  COR_V("coraine  %s", CORAINE_VERSION);
  COR_I("Advertised HTTP endpoint: %s (%s)", ldBrokerHttpEndpoint, endpointSource);

  sem_init(&shutdownSem, 0, 0);
  signal(SIGINT,  onSignal);
  signal(SIGTERM, onSignal);

  // User-Agent uses the <product>/<version> form — a bare
  // product name (e.g. "coraine") is blocked by some @context CDNs
  // (uri.etsi.org via Cloudflare) but slash-versioned tokens pass.
  //
  // The idle connections kept a host: 4, and as many as one sender thread has notifications on their way at once -
  // a connection each, back to the pool when answered, the next notification to the receiver on it
  //
  int idlePerHost = 4;

  //
  // A descriptor per client connection, per notification on its way, per forwarded request: as many as the process may
  // have, not the 1024 of a shell or of a container nobody gave a limit
  //
  int openFiles = corOpenFilesLimit(1048576);

  COR_V("open files: %d at most", openFiles);

#if COR_FEATURE_NOTIFY_ASYNC
  if (notifyQueue < notifyInFlight)
    COR_X(1, "--notifyQueue (%d) is less than --notifyInFlight (%d)", notifyQueue, notifyInFlight);

  //
  // The default on one CPU, with the built-in server on one loop and no cor:// listener: the sender on that loop,
  // as a coroutine of it (corRestClientAsyncInitLocal) - one thread of its own would only share the CPU with the
  // loop, every notification handed from one to the other. --notifyThreads 1 asks for the thread.
  //
  int loopsAuto = (corCpuCount() < 4) ? corCpuCount() : 4;     // --httpLoops 0, as resolved below
  int loops     = (httpLoops != 0) ? httpLoops : loopsAuto;

#if COR_FEATURE_COR_PROTOCOL
  bool corListens = (corPort != 0);
#else
  bool corListens = false;                       // no cor:// in this build
#endif

  if ((notifyThreads == -1) && (corCpuCount() == 1) && (strcmp(coraineHttpServer, "builtin") == 0) && (loops == 1) && (corListens == false))
    notifySenderLocal = true;

  //
  // One per two CPUs the process may run on (its affinity, its cgroup). With one per CPU the notifications are spread
  // over so many threads that each is woken for one or two of them: on four CPUs, a fifth fewer PATCHes
  //
  if (notifyThreads == -1)
    notifyThreads = (corCpuCount() < 128) ? (corCpuCount() + 1) / 2 : 64;

  //
  // At most half of the descriptors for notifications on their way, a connection each: the rest is for clients, other
  // brokers and the database. With none left, notifications failed and no client was accepted.
  //
  if ((notifyThreads > 0) && (openFiles > 0) && ((int64_t) notifyThreads * notifyInFlight > openFiles / 2))
  {
    int inFlight = openFiles / 2 / notifyThreads;

    if (inFlight < 1)
      inFlight = 1;
    COR_W("--notifyInFlight: %d, not %d - the process may have %d files open (ulimit -Hn), and half of them are for %d threads' notifications",
          inFlight, notifyInFlight, openFiles, notifyThreads);
    notifyInFlight = inFlight;
  }

  if ((notifyThreads > 0) && (notifyThreads * notifyInFlight > idlePerHost))   // the pool is the threads' together
    idlePerHost = notifyThreads * notifyInFlight;
#endif

  if (corRestClientInit(idlePerHost, 60, "Coraine/" CORAINE_VERSION) != 0)
    COR_X(1, "corRestClientInit failed");

#if COR_FEATURE_NOTIFY_ASYNC
  if (notifySenderLocal == true)
  {
    if (corRestClientAsyncInitLocal(notifyInFlight, notifyQueue) != 0)
      COR_X(1, "the notification sender did not start (on the HTTP loop)");
    COR_V("notification sender: on the HTTP loop (one CPU, the built-in server, one loop)");
  }
  else if ((notifyThreads > 0) && (corRestClientAsyncInit(notifyThreads, notifyInFlight, notifyQueue) != 0))
    COR_X(1, "the notification sender did not start (--notifyThreads %d)", notifyThreads);
#endif

  // --insecureNotif → notifications/forwards to TLS endpoints accept self-signed
  // certificates (set before the first TLS handshake, i.e. before corRestClientTlsInit)
  if (insecureNotif)
    corRestClientTlsInsecureSet(true);

  //
  // Notifications to anything but HTTP - mqtt://, mqtts:// - go through the bridge plugin claiming the
  // scheme (--bridges mqtt), and --insecureNotif goes with them for mqtts://
  //
  bridgeNotifyInit(insecureNotif);

#if COR_FEATURE_SSE
  if (sseInit(sseStreams) == false)
    COR_X(1, "cannot serve event streams");
#endif

  static CorAlloc  contextAlloc;
  static char      contextBuffer[64 * 1024];

  // allocSize must be non-zero — corAlloc falls back to calloc(1, allocSize)
  // when the static 64 KiB initial buffer runs out, and calloc(1, 0) returns
  // NULL/empty, leading to a SEGV on the next memset. 256 KiB matches the
  // pernot/corRest convention for "ample headroom for normal growth".
  corAllocBufferInit(&contextAlloc, contextBuffer, sizeof(contextBuffer), 256 * 1024, NULL, "jsonld-context");

  //
  // The context store is SHARED: every thread that downloads or parses an @context allocates
  // into it, outside the context cache's own mutex. Two different uncached @contexts arriving
  // at once raced on its allocation pointer - overlapping allocations, a corrupted block list.
  //
  corAllocThreadSafe(&contextAlloc);

  corLdConcurrencySet(contextOwner, contextSleep);

  //
  // The core context with every term the broker adds to it, the CorTerm ids, the NGSI-LD library -
  // as coraine-import sets them up
  //
  const char* coreContextError = startupCoreContext(&contextAlloc);
  if (coreContextError != NULL)
    COR_X(1, "%s", coreContextError);

  //
  // The default user @context: a URL as it is, or a file (Orion-LD's -duc, the DDS mapping tool's
  // dds-context.jsonld) - hosted, and its URL the default
  //
  const char* ducError = NULL;

  ldDefaultContextUrl = (char*) startupDefaultUserContext(defaultUserContext, ldBrokerHttpEndpoint, &ducError);

  if (ducError != NULL)
    COR_X(1, "%s", ducError);

  ldDefaultCooldownNs = (uint64_t) cooldownMillis * 1000000ULL;

#if COR_FEATURE_REGISTRATIONS
  forwardingHttpRegister();
#if COR_FEATURE_COR_PROTOCOL
  forwardingCorRegister();
#endif
#endif

#if COR_FEATURE_COR_PROTOCOL
  //
  // cor:// - the codec both directions use, as a client (forwarding) and as a server (--corPort)
  //
  corRestCorInit(&ldBinCodec, ldBinNamespaceV, ldBinNamespaces, CorTermLast);
#endif

  if (prettySpaces > 0)
    corRestSetPrettySpaces(prettySpaces);

  // § 6.3.2 413 threshold. 0 in --maxRequestSize disables the cap.
  corRestSetMaxRequestSize(((unsigned long long) maxRequestSize) * 1024ULL * 1024ULL);

  if (corsOrigin != NULL)
  {
    const char* origin = (strcmp(corsOrigin, "__ALL") == 0) ? "*" : corsOrigin;

    CorRestCorsConfig corsConf = {
      .allowOrigin   = origin,
      .allowHeaders  = "Content-Type, Accept, Link, NGSILD-Tenant, NGSILD-Path, Authorization, Service-Execution",
      .exposeHeaders = "Location, NGSILD-Results-Count, Link, NGSILD-Tenant, NGSILD-Warning, Service-Execution",
      .maxAge        = corsMaxAge
    };
    corRestCorsConfig(&corsConf);
  }

  //
  // The broker's own URL parameters are not NGSI-LD's: corRest's extension field, a 64 bits of their own
  //
  if (corRestParamExtAdd(bridgeParams) == false)
    COR_X(1, "corRestParamExtAdd failed for the broker's own URL parameters");

  if (corRestParamExtAdd(pageParams) == false)
    COR_X(1, "corRestParamExtAdd failed for the page position parameters");

#if COR_FEATURE_SERVICE_EXECUTION
  if (corRestParamExtAdd(serviceParams) == false)
    COR_X(1, "corRestParamExtAdd failed for the Service Execution URL parameters");
#endif

  apiPluginsInit();
  //
  // Before any snapshot is loaded: a snapshot's stores and tenant are destroyed by whoever
  // releases its last reference (see snapshotItemDestroy), which is not always the DELETE.
  //
  ldSnapshotCacheDestroyHookSet(snapshotItemDestroy);

  tenantInit("cor");
#if COR_FEATURE_METRICS
  metricsInit();
  ldNotifyStatsHookSet(brokerNotifyStatsHook);
#endif
  ldLinkedEntitiesHookSet(brokerLinkedEntitiesHook);
  ldNotifyEntityReadSet(entityReadLocal);
  ldSubStatusHook = subStatusStore;
  corRestSetServiceInitHook(ldUrlWildcardOptionsInit);
  corRestSetPreServiceHook(brokerPreServiceHook);
  corRestSetPostResponseHook(brokerPostResponseHook);
  if (troeSync == true)
  {
    renderNext = corRestPayloadRenderHookGet();
    corRestSetPayloadRenderHook(brokerRenderHook);
  }
  inlineDispatchInit(dbName, troeName, noInline);
  memoryBudgetInit(memoryLimit);
#if COR_FEATURE_METRICS
  metricsMemoryValuesSet(memoryBudgetValues);
  metricsStorePauseValuesSet(storePauseMetricValues);
#if COR_FEATURE_SSE
  metricsSseValuesSet(sseMetricValues);
#endif
#endif

  //
  // The memory of the EntityMaps (ldEntityMap.h) - automatic ones and the ones clients ask for
  //
  ldEntityMapMaxBytes = ((int64_t) entityMapMemory) * 1024 * 1024;
  COR_V("EntityMap memory: %d MiB%s", entityMapMemory, (entityMapMemory == 0)? " (no cap, no automatic EntityMaps)" : "");

#if COR_FEATURE_AUTO_ENTITY_MAP
  //
  // Which queries get an automatic EntityMap (getEntities.h): the distributed ones by default - a local
  // one pages by offset/limit in the store, cheaper than a map (doc/installation.md#entitymaps)
  //
  if      (strcmp(autoEntityMapsArg, "none")        == 0) autoEntityMaps = AutoEntityMapsNone;
  else if (strcmp(autoEntityMapsArg, "distributed") == 0) autoEntityMaps = AutoEntityMapsDistributed;
  else if (strcmp(autoEntityMapsArg, "all")         == 0) autoEntityMaps = AutoEntityMapsAll;
  else
    COR_X(1, "--autoEntityMaps: '%s' is none of none, distributed, all", autoEntityMapsArg);

  COR_V("automatic EntityMaps: %s", autoEntityMapsArg);
#endif

#if COR_FEATURE_RESPONSE_BUDGET
  //
  // The byte budget of an entity query (responseBudget.h): --maxResponseSize when given (0: none),
  // else 1/16 of the memory budget (memoryBudget.h). A
  // response holds more than its bytes (the fetched entities, the rendered body, its send buffer)
  // and several run at once, so a sixteenth leaves the memory budget room for them.
  //
  if (maxResponseSize >= 0)
    responseBudgetBytes = ((int64_t) maxResponseSize) * 1024 * 1024;
  else
  {
    uint64_t budget, used, resident, refused;

    memoryBudgetValues(&budget, &used, &resident, &refused);
    responseBudgetBytes = (int64_t) (budget / 16);
  }

  if (responseBudgetBytes > 0)
  {
    char sizeText[32];   // KiB below 1 MiB: a 1 MiB --memoryLimit leaves 64 KiB, and ">> 20" said 0 MiB

    COR_V("response size budget: %s (%s)", corSizeText((uint64_t) responseBudgetBytes, sizeText, sizeof(sizeText)),
          (maxResponseSize >= 0)? "--maxResponseSize" : "1/16 of the memory budget");
  }
  else
    COR_V("response size budget: none");
#endif

#if COR_FEATURE_HEALTH
  //
  // The health port BEFORE the store loads: /live answers through a long load (a persistent corDB),
  // /ready only once the broker serves (healthServing, below)
  //
  if ((healthPort != 0) && (healthStart(healthPort, healthStallTimeout) == false))
    COR_X(1, "cannot listen for the health probes on port %u: %s", healthPort, strerror(errno));
#endif

  //
  // The reserved tenants BEFORE the store loads: a tenant's database is chosen when it is created, and the
  // store creates the tenants it finds
  //
  if (reservedTenants != NULL)
  {
    char* list = corStrdup(reservedTenants);
    char* save = NULL;

    for (char* name = strtok_r(list, ",", &save); name != NULL; name = strtok_r(NULL, ",", &save))
    {
      if ((name[0] != 0) && (tenantReserve(name) == false))
        COR_X(1, "--reservedTenants: '%s' cannot be reserved (the log says why)", name);
    }

    free(list);
  }

  if (dbStart() != 0)
    COR_X(1, "dbStart failed");

#if COR_FEATURE_ENTITY_CACHE
  if (entityCacheMiB > 0)
  {
    if ((strcmp(db.alias, "corDB") == 0) || (strcmp(db.alias, "ramDB") == 0))
      COR_X(1, "--entityCache: %s has every entity in RAM already", db.alias);
    if (haChannel != NULL)
      COR_X(1, "--entityCache is for one broker on the database - not with --high-availability");

    uint64_t budget, used, resident, refused;

    memoryBudgetValues(&budget, &used, &resident, &refused);
    if ((budget != 0) && (((uint64_t) entityCacheMiB) * 1024 * 1024 > budget / 2))
      COR_W("--entityCache %d MiB is more than half the memory budget (%llu MiB) - a full cache can make the broker refuse writes",
            entityCacheMiB, (unsigned long long) (budget / (1024 * 1024)));

    entityCacheStart(entityCacheMiB);
  }
#endif

  inlineDispatchDbStarted(coraineHttpServer);

#if COR_FEATURE_HEALTH
  healthStoreLoaded();
#endif

  if (troeStart() != 0)
    COR_X(1, "troeStart failed");

#if COR_FEATURE_HEALTH
  healthTroeLoaded();
#endif

  //
  // Load subscriptions from DB into cache.
  // mongoc uses corRest.kalloc internally — set up a startup buffer for it.
  // Cache items get cloned into persistent (malloc) storage, so this is short-lived.
  //
  startupArena();

  //
  // "Now", for anything written before the first request arrives.
  //
  // corRest.requestStartTime is what stamps createdAt/modifiedAt, and the HTTP
  // backends set it as each request lands. Nothing sets it before that, so
  // every write the broker performs during startup - pre-populated channel
  // entities today, whatever else later - is stamped zero and reads back as
  // 1970 for the life of the deployment. Startup is a perfectly good moment to
  // know what time it is.
  //
  {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    corRest.requestStartTime = (uint64_t) ts.tv_sec * 1000000000ULL + (uint64_t) ts.tv_nsec;
  }
  //
  // -ha: from here on, what another broker instance writes reaches our caches
  // too. BEFORE the reload below, not after - see haInit.h: listening only after
  // reading the database leaves a window whose changes are missed for good.
  // Nothing is applied until haApplyEnable() below.
  //
#if COR_FEATURE_COR_PROTOCOL
  if (haInit(corPort) == false)
#else
  if (haInit(0) == false)                             // no cor:// in this build, so no -ha peers (COR_FEATURE_HA_PEERS off with it)
#endif
    COR_X(1, "unable to start the HA channel '%s'", haChannel);

  tenantSubCacheReload();
  tenantRegCacheReload();
  tenantSnapshotCacheReload();
  contextCacheReload();

  haApplyEnable();

  contextSourceExtrasLoad(contextSourceExtras);

  //
  // Channels and their placeholder entities, while corRest.kalloc is still a
  // live arena - see bridgeChannelsInit. The transports themselves come up much
  // later, once everything else is running.
  //
  bridgeChannelsInit();
  bridgeSyncTimeoutSettle();   // --ddsSyncTimeout, else the bridge configuration's syncTimeoutMs, else 200

  corAllocBufferReset(&corRest.kalloc, false);

  // Register the pernot subsystem with the shared periodic-dispatch
  // engine. The engine itself is launched once below.
  ldPernotLoopStart(brokerPernotCaches, pernotQueryCallback);   // every tenant, not only tenant0

  // § 5.2.6.5.2 throttling — register the coalesce-to-latest flush (sole sender for
  // throttled subs; the synchronous path only buffers into the dirty set).
  ldThrottleFlushStart(brokerTenantCaches, entityReadLocal);   // every tenant, not only tenant0

  // § 12.4.7 — register the CSR-Sub periodic ticker. Skips items with
  // timeInterval == 0 (change-driven) by design.
  ldCsrSubPeriodicLoopRegister(brokerTenantCaches);   // every tenant, not only tenant0

  // Register the volatile-context reaper — drops never-fetched one-shot
  // hosted contexts (response / forward Link targets) past their TTL.
  ldContextHostReaperStart();

#if COR_FEATURE_SERVICE_EXECUTION
  // Service Executions: time-outs (failed) and retention (deleted), every tenant
  seExecutionRetentionSet(executionRetention, executionMaxEnded);
  ldPeriodicLoopRegister(seExecutionTick, NULL);

  // ... and the reports of the bridges that execute services (the broker as Service Executor)
  bridgeServiceApplySet(seExecutionApplyBridge);
#endif

  // Start the shared periodic dispatch thread (1-Hz tick over all
  // registered consumers).
  ldPeriodicLoopStart();

  // Start the sub-stats periodic flush loop. --subStatsFlushInterval
  // defaults to 60s; 0 disables. The admin endpoint remains available
  // regardless.
  ldStatsFlushLoopStart(subStatsFlushInterval, subStatsFlushAll);

  bridgesInit();

  //
  // Transport plugins (--transports): the API over another protocol - a WebSocket upgraded from
  // GET /ngsi-ld/ex/v1/ws (doc/websocket.md). Before the REST server starts: the upgrade hook is set here.
  //
#if COR_FEATURE_AUTH
  //
  // The auth plugin up before the first request can arrive - and if it cannot be, no broker (fail closed)
  //
  if (authInit() == false)
  {
    fprintf(stderr, "the auth plugin did not start - see the log\n");
    exit(1);
  }
#endif

#if COR_FEATURE_TRANSPORTS
  if (transportNames != NULL)
  {
    char errBuf[1024] = "";

    if ((transportLoad(transportNames, errBuf, sizeof(errBuf)) != 0) || (transportInit() == false))
    {
      fprintf(stderr, "%s\n", (errBuf[0] != 0) ? errBuf : "a transport plugin did not start - see the log");
      exit(1);
    }
  }
#endif

  //
  // Build combined service array (core + plugins) and start the REST server
  //
  int totalServices = 0;
  CorRestServiceSimplified* allServices = serviceBuild(&totalServices);
  if (allServices == NULL)
    COR_X(1, "serviceBuild failed (out of memory)");

  //
  // ?ddsSync on EVERY route, as Orion-LD takes it: a client that sends it
  // everywhere is not refused (400) where there is nothing to wait for. Only
  // the three entity PATCH forms act on it - see bridgeServiceSync.h. A route
  // that takes any parameter at all (~0) needs nothing.
  //
  for (int ix = 0; ix < totalServices; ix++)
  {
    if (allServices[ix].supportedParams != ~(uint64_t) 0)
      allServices[ix].supportedExtParams |= BRIDGE_PARAM_DDS_SYNC;
  }

  //
  // How many event loops the built-in server runs. A no-op on a libmicrohttpd
  // build, which has a thread per connection and no loop of ours to multiply -
  // the option is accepted either way so that a deployment does not have to
  // know which server its binary carries.
  //
  // Four by default, measured on 8 cores with 319-byte responses:
  //
  //   loops   req/s     p99       cores
  //     1     72 054    970 us     1.8
  //     2    135 189    587 us     3.6
  //     4    210 496    437 us     7.1
  //     8    245 271    3.21 ms    8.0
  //
  // Eight buys 16% more throughput for SEVEN TIMES the tail, because at 245k
  // the box is saturated and the queue is what is being measured. Four scales
  // near-linearly, keeps the tail under half a millisecond and leaves headroom.
  //
  // So: one loop per core, capped at four. The cap is the table above; the
  // per-core part is because four loops on one core is four loops competing
  // for it, which measured SLOWER than one (6 211 req/s against 7 199). A
  // container with --cpus=1 is a normal deployment and must not pay for that.
  //
  // corCpuCount() is what the process may actually run on: its CPU affinity
  // intersected with any cgroup quota, not the host's core count, which is
  // what every "nproc" in a container gets wrong.
  //
  // A deployment that wants the saturation peak, or one loop, says so with
  // --httpLoops; only 0 asks us to decide.
  //
  if (httpLoops == 0)
  {
    httpLoops = corCpuCount();
    if (httpLoops > 4)
      httpLoops = 4;
  }

  corRestHttpLoopsSet(httpLoops);
  corRestConnectionMemorySet(httpConnectionMemory);

  //
  // The worker pool. A request that waits - on mongod, on a forwarded request - holds its worker for the
  // wait, so a store that waits needs more workers than cores: 32. One that never waits (corDB, ramDB, and
  // no distributed operations) keeps every worker busy - and one whose waits yield (mongoc --dbCoroutines) runs
  // its requests as coroutines, a worker only for what cannot (?ddsSync) - and more of them than cores is the kernel taking
  // them off the CPU in turn: 32 on 8 cores was 74 000 involuntary context switches a second and a p95 of
  // 0.81 ms on a retrieve; 8 was 522 a second, 0.20 ms, and 6 % more requests (doc/history/performance.md).
  //
  // A size build (COR_OPTIMIZE=size) keeps the same pool: its RAM is the malloc arena, not the workers -
  // with mongoc on 4 CPUs a worker per CPU saved another 1.5 MB after 100 000 entities and cost 34-46 % of
  // the requests at 50 connections (doc/building-details.md#cor_optimize).
  //
  if (poolSize == 0)
    poolSize = ((inlineDispatchNeverWaits() == true) && (distributed == false)) ? corCpuCount() : 32;

  //
  // The requests that may wait for a bridge service at once: a quarter of the workers, at least one - the rest
  // are kept for everything else, whatever the pool (8 of the 32 a waiting store gets, 1 of 4)
  //
  if (bridgeSyncWaitMax == -1)
    bridgeSyncWaitMax = (poolSize / 4 > 0) ? poolSize / 4 : 1;

  if (corRestPrepare(allServices, totalServices, poolSize) != 0)
    COR_X(1, "corRestPrepare failed");
  free(allServices);   // corRestPrepare copied every entry into its per-verb tables

  //
  // What a killed broker left in the store, deleted through the service routines - and BEFORE the HTTP
  // server accepts its first connection: a client must not see them, nor have a notification of theirs
  // matched for it.
  //
#if COR_FEATURE_TRANSPORTS
  //
  // The WebSocket subscriptions. With --high-availability they may be another instance's, alive: there,
  // the runs' heartbeats say which instances are gone (doc/websocket.md)
  //
  if (haChannel == NULL)
    transportLeftoversDelete();
#if COR_FEATURE_HA_RUNS
  else if (transportRunsStart() == false)
    COR_X(1, "HA: the runs' heartbeat could not be started");
#endif
#endif

#if COR_FEATURE_SSE
  //
  // The subscriptions on an event stream - no stream outlives its broker. With --high-availability
  // another instance may be serving them.
  //
  if (haChannel == NULL)
    sseLeftoversDelete();
#endif

  serving = 1;    // a signal from here on shuts down in order (onSignal)

  if (corRestStart((unsigned short) port, poolSize) != 0)
    COR_X(1, "corRestStart failed on port %u", port);

  COR_I("coraine running on port %u%s", port, https ? " (HTTPS)" : "");

#if COR_FEATURE_POLICY_API
  if ((policyApiPort != 0) && (policyApiStart(policyApiHost, policyApiPort) == false))
    COR_X(1, "cannot serve the policy API on %s port %u", policyApiHost, policyApiPort);
#endif

#if COR_FEATURE_COR_PROTOCOL
  //
  // cor:// last, like HTTP: every service is registered and every cache loaded by now
  //
  if ((corPort != 0) && (corRestCorListen(corPort, httpLoops) == false))
    COR_X(1, "cannot listen for cor:// on port %u", corPort);
#endif

#if COR_FEATURE_HEALTH
  healthServing();   // every cache loaded, every port open: /ready may answer 200
#endif

  // Until SIGINT / SIGTERM (onSignal) - sem_wait returns early on EINTR, so wait again
  while (sem_wait(&shutdownSem) != 0)
    ;

  shutdownInOrder();

  return 0;
}
