//
// FILE            mongocGlobals.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "corArgs/CorArg.h"                          // CorArg, _vp, CORARGS_END

#include "currentState/mongoc/mongocGlobals.h"                      // Own interface



// -----------------------------------------------------------------------------
//
// DB connection variables (owned by the plugin)
//
char*           mongocDbHost = "localhost";
char*           mongocDbName = "cor";
unsigned short  mongocDbPort = 27017;
char*           mongocDbUser = NULL;
char*           mongocDbPwd  = NULL;
char*           mongocDbURI     = NULL;
unsigned short  mongocDbTimeout = 30;
bool            mongocDbGeoExact = false;      // --dbGeoExact (mongocEntityQuery.c)
#if COR_FEATURE_DB_COROUTINES
bool            mongocDbCoroutines = false;    // --dbCoroutines (mongocCoStream.c)
#endif
#if COR_FEATURE_DB_INDEXES && COR_FEATURE_Q_PREFILTER
char*           mongocDbIndexes = NULL;        // --dbValueIndexes (mongocIndexes.c)
#endif

// Reserved database for global (non-tenant) state — JSON-LD context
// persistence (§ 13). Independent of --dbName so it survives tenant
// churn; configurable so parallel brokers sharing one mongo can each own a
// private global DB instead of colliding on the default.
char*           mongocGlobalDb  = "coraine";



// -----------------------------------------------------------------------------
//
// mongocUriString - the connection URI, as built by mongocInit
//
// Kept so a client can be created outside the pool: the HA watch holds one for
// the lifetime of the broker, and a pool slot taken away from the request
// threads forever would be a poor trade for a thread that spends its life
// blocked on a cursor.
//
char            mongocUriString[512] = { 0 };



// -----------------------------------------------------------------------------
//
// mongocArgV - plugin-contributed CLI args
//
CorArg mongocArgV[] =
{
  { "--dbHost", "-dbHost", CorArgString, _vp &mongocDbHost, CorArgOpt, _vp "localhost", NULL,  NULL,      "database server host"  },
  { "--dbName", "-dbName", CorArgString, _vp &mongocDbName, CorArgOpt, _vp "cor",  NULL,  NULL,      "database of the default tenant, and the prefix of the others' (<dbName>-<tenant>)"         },
  { "--globalDb", "-globalDb", CorArgString, _vp &mongocGlobalDb, CorArgOpt, _vp "coraine", NULL, NULL, "reserved DB for global (non-tenant) state, e.g. JSON-LD contexts" },
  { "--dbPort", "-dbPort", CorArgUShort, _vp &mongocDbPort, CorArgOpt, _vp 27017,   _vp 1, _vp 65535, "database server port"  },
  { "--dbUser", "-dbUser", CorArgString, _vp &mongocDbUser, CorArgOpt, NULL,    NULL,  NULL,      "database user - percent-encoded; used only with --dbPwd"         },
  { "--dbPwd",  "-dbPwd",  CorArgString, _vp &mongocDbPwd,  CorArgOpt, NULL,        NULL,  NULL,      "database password - percent-encoded; used only with --dbUser"     },
  { "--dbURI",     "-dbURI",     CorArgString, _vp &mongocDbURI, CorArgOpt, NULL,  NULL,  NULL,      "full database URI - replaces --dbHost, --dbPort, --dbUser, --dbPwd; the database names still come from --dbName and --globalDb"              },
  { "--dbTimeout", "-dbTimeout", CorArgUShort, _vp &mongocDbTimeout, CorArgOpt, _vp 30,    _vp 1, _vp 3600,  "database connection timeout (s)" },
#if COR_FEATURE_GEOQ
  { "--dbGeoExact", "-dbGeoExact", CorArgBool, _vp &mongocDbGeoExact, CorArgOpt, _vp false, _vp false, _vp true, "geo-queries to the letter (OGC 06-103r4), as the other stores answer them: MongoDB preselects, the broker decides - slower (doc/geo-queries.md)" },
#endif
#if COR_FEATURE_DB_COROUTINES
  { "--dbCoroutines", "-dbCoroutines", CorArgBool, _vp &mongocDbCoroutines, CorArgOpt, _vp false, _vp false, _vp true, "a request that waits for MongoDB runs as a coroutine of its HTTP loop, not on a worker thread - with --httpServer builtin; not with TLS to MongoDB nor a Unix socket (doc/coroutines.md)" },
#endif
#if COR_FEATURE_DB_INDEXES && COR_FEATURE_Q_PREFILTER
  { "--dbValueIndexes", "-dbValueIndexes", CorArgString, _vp &mongocDbIndexes, CorArgOpt, NULL,  NULL,  NULL,      "declared indexes - the attributes whose q an index serves, expanded (IRIs): comma-separated, or a JSON array of {attribute, type, tenant}" },
#endif
  CORARGS_END
};
