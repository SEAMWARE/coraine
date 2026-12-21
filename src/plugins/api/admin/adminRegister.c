//
// FILE            adminRegister.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#ifndef CORAINE_VERSION
#define CORAINE_VERSION "unknown"
#endif

#include "corRest/corRest.h"                       // CorRestServiceSimplified, CorRestParam, CorRestVerb, CorVerb*
#include "plugin/ApiPlugin.h"                     // ApiPlugin

#include "api/admin/adminBridgeInventory.h"        // adminGetBridgeInventory, ADMIN_INVENTORY_PARAMS
#include "api/admin/adminConfig.h"                 // adminGetConfig
#if COR_FEATURE_PROBES
#include "api/admin/adminProbes.h"                 // adminGetProbes, adminGetProbe, adminDeleteProbes
#endif
#include "api/admin/adminIndexes.h"                // adminGetIndexes, adminPostIndexes, adminDeleteIndex, adminGetTroeIndexes, ...
#include "api/admin/adminVersion.h"               // adminGetVersion
#include "api/admin/adminHealth.h"                // adminGetHealth
#include "api/admin/adminLog.h"                   // adminGetLog, adminPutLog, adminPostLog, adminPatchLog, adminDeleteLog
#include "api/admin/adminTenants.h"               // adminGetTenants
#include "api/admin/adminPlugins.h"               // adminGetPlugins
#include "api/admin/adminMetrics.h"               // adminGetMetrics
#if COR_FEATURE_SUBSCRIPTIONS
#include "api/admin/adminSubStats.h"              // adminPostSubStatsFlush
#endif
#include "api/admin/adminTroeDump.h"              // adminGetTroeDump

#include "serviceRoutines/corNotInThisBuild.h"     // corNotInThisBuild
#include "shared/apiPluginAbi.h"                   // apiPluginAbiBrokerCheck



// -----------------------------------------------------------------------------
//
// SUBS - the same argument-discarding macro the broker's own table uses
//
// A plugin's service table is subject to the feature flags exactly as the core
// one is, and it answers the same way: 501 rather than 404, from the broker's
// corNotInThisBuild - which a plugin can reach because the broker is linked
// -rdynamic and the plugin resolves against it at dlopen.
//
// This one has teeth beyond tidiness. A plugin .so LINKS with unresolved
// symbols and only fails when it is dlopen'd, so leaving the handler referenced
// here would produce a build that looks clean and a broker that dies at
// startup - which is exactly how the registrations slice found this class of
// bug, on mongoc.so.
//
#if COR_FEATURE_SUBSCRIPTIONS
#  define SUBS(handler)  handler
#else
#  define SUBS(handler)  corNotInThisBuild
#endif

#if COR_FEATURE_BRIDGE_INVENTORY
#  define INVENTORY(handler)  handler
#else
#  define INVENTORY(handler)  corNotInThisBuild
#endif

#if COR_FEATURE_ADMIN_CONFIG
#  define CONFIG(handler)  handler
#else
#  define CONFIG(handler)  corNotInThisBuild
#endif

#if COR_FEATURE_PROBES
#  define PROBES(handler)  handler
#else
#  define PROBES(handler)  corNotInThisBuild
#endif

#if COR_FEATURE_DB_INDEXES
#  define INDEXES(handler)  handler
#else
#  define INDEXES(handler)  corNotInThisBuild
#endif

#if COR_FEATURE_LOG_LINES
#  include "api/admin/adminLogLines.h"            // adminGetLogLines
#  define LOG_LINES(handler)  handler
#else
#  define LOG_LINES(handler)  corNotInThisBuild
#endif

#if COR_FEATURE_LOG_TRIM
#  include "api/admin/adminLogTrim.h"             // adminPostLogTrim, adminGetLogTrimmed, adminGetLogTrimmedFile, ...
#  define LOG_TRIM(handler)  handler
#else
#  define LOG_TRIM(handler)  corNotInThisBuild
#endif



// -----------------------------------------------------------------------------
//
// URL parameter bits for the admin plugin
//
// Bits of corRest's extension field (corRestParamExtAdd: an API plugin's parameters are not NGSI-LD's), the broker's
// own list of them in seRequest.h. A bit another table already has there is refused at start-up.
//
// The parameters of /admin/log and /admin/log/lines share ONE bit: they are allowed on the same routes, always together,
// and read by name.
//
#define ADMIN_LOG_PARAMS          (1ULL << 62)



// -----------------------------------------------------------------------------
//
// adminParams - URL parameters contributed by the admin plugin
//
static CorRestParam adminParams[] =
{
  { "verbose",     ADMIN_LOG_PARAMS },
  { "info",        ADMIN_LOG_PARAMS },
  { "traceLevels", ADMIN_LOG_PARAMS },
  { "lines",       ADMIN_LOG_PARAMS },           // GET /admin/log/lines
  { "types",       ADMIN_LOG_PARAMS },
  { "match",       ADMIN_LOG_PARAMS },
  { "since",       ADMIN_LOG_PARAMS },
  { "trimAt",      ADMIN_LOG_PARAMS },           // PUT/POST/PATCH /admin/log - the log file's trim (doc/log-file.md)
  { "trimTo",      ADMIN_LOG_PARAMS },
  { "trimKeep",    ADMIN_LOG_PARAMS },
  { "trimKeepFor", ADMIN_LOG_PARAMS },
  { "from",        ADMIN_INVENTORY_PARAMS },
  { "depth",       ADMIN_INVENTORY_PARAMS },
  { NULL, 0 }
};



// -----------------------------------------------------------------------------
//
// adminServices - flat array of all services (verb included in each entry)
//
static CorRestServiceSimplified adminServices[] =
{
  // GET
  { CorVerbGet,    "/admin/version", adminGetVersion, 0,                0 },
  { CorVerbGet,    "/admin/health",  adminGetHealth,  0,                0 },
  { CorVerbGet,    "/admin/log",     adminGetLog,     0,                0 },
  { CorVerbGet,    "/admin/log/lines", LOG_LINES(adminGetLogLines), 0, 0, .supportedExtParams = ADMIN_LOG_PARAMS },
  { CorVerbGet,    "/admin/log/trimmed",   LOG_TRIM(adminGetLogTrimmed),     0, 0 },
  { CorVerbGet,    "/admin/log/trimmed/*", LOG_TRIM(adminGetLogTrimmedFile), 0, 0 },
  { CorVerbGet,    "/admin/tenants", adminGetTenants, 0,                0 },
  { CorVerbGet,    "/admin/plugins", adminGetPlugins, 0,                0 },
  { CorVerbGet,    "/admin/metrics", adminGetMetrics, 0,                0 },
  { CorVerbGet,    "/metrics",       adminGetMetrics, 0,                0 },  // Prometheus default scrape path (metrics_path)
  { CorVerbGet,    "/admin/troe/dump", adminGetTroeDump, 0,             0 },
  { CorVerbGet,    "/admin/bridges/*/inventory", INVENTORY(adminGetBridgeInventory), 0, 0, .supportedExtParams = ADMIN_INVENTORY_PARAMS },
  { CorVerbGet,    "/admin/config",  CONFIG(adminGetConfig), 0,         0 },
  { CorVerbGet,    "/admin/indexes", INDEXES(adminGetIndexes), 0,       0 },
  { CorVerbGet,    "/admin/troeIndexes", INDEXES(adminGetTroeIndexes), 0, 0 },
  { CorVerbGet,    "/admin/probes",  PROBES(adminGetProbes), 0,         0 },
  { CorVerbGet,    "/admin/probes/*", PROBES(adminGetProbe), 0,         0 },
  // PUT
  { CorVerbPut,    "/admin/log",     adminPutLog,     0, 0, .supportedExtParams = ADMIN_LOG_PARAMS },
  // POST
  { CorVerbPost,   "/admin/log",             adminPostLog,             0, 0, .supportedExtParams = ADMIN_LOG_PARAMS },
  { CorVerbPost,   "/admin/log/trim",        LOG_TRIM(adminPostLogTrim),   0,            0 },
  { CorVerbPost,   "/admin/subStats/flush",  SUBS(adminPostSubStatsFlush), 0,            0 },
  { CorVerbPost,   "/admin/indexes",         INDEXES(adminPostIndexes),    0,            0, NULL, { .features = { .plainJsonBody = 1 } } },  // the body is the admin API's own JSON
  { CorVerbPost,   "/admin/troeIndexes",     INDEXES(adminPostTroeIndexes), 0,           0, NULL, { .features = { .plainJsonBody = 1 } } },
  // DELETE
  { CorVerbDelete, "/admin/log",     adminDeleteLog,  0, 0, .supportedExtParams = ADMIN_LOG_PARAMS },
  { CorVerbDelete, "/admin/log/trimmed/*", LOG_TRIM(adminDeleteLogTrimmedFile), 0, 0 },
  { CorVerbDelete, "/admin/indexes/*", INDEXES(adminDeleteIndex), 0,    0 },
  { CorVerbDelete, "/admin/troeIndexes/*", INDEXES(adminDeleteTroeIndex), 0, 0 },
  { CorVerbDelete, "/admin/probes",  PROBES(adminDeleteProbes), 0,      0 },
  // PATCH
  { CorVerbPatch,  "/admin/log",     adminPatchLog,   0, 0, .supportedExtParams = ADMIN_LOG_PARAMS }
};



// -----------------------------------------------------------------------------
//
// apiRegister - called by corPluginLoadApi after dlopen
//
void apiRegister(ApiPlugin* pluginP)
{
  apiPluginAbiBrokerCheck();                         // exits on a broker built against another interface

  pluginP->alias        = "admin";
  pluginP->version      = CORAINE_VERSION;
  pluginP->services     = adminServices;
  pluginP->serviceCount = sizeof(adminServices) / sizeof(CorRestServiceSimplified);
  pluginP->params       = adminParams;
}
