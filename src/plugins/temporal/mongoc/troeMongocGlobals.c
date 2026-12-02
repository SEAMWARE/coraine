//
// FILE            troeMongocGlobals.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                       // NULL

#include "corArgs/corArgs.h"                              // CORARGS_END
#include "corArgs/CorArg.h"                               // CorArg, _vp

#include "temporal/mongoc/troeMongocGlobals.h"            // Own interface



char*                  troeMongocHost           = NULL;
unsigned short         troeMongocPort           = 27017;
char*                  troeMongocName           = NULL;
char*                  troeMongocUser           = NULL;
char*                  troeMongocPwd            = NULL;
char*                  troeMongocURI            = NULL;
int                    troeMongocConnectTimeout = 30;
int                    troeMongocInstanceCap    = 1000000;
int                    troeMongocWriters        = 8;
int                    troeMongocDownExit       = 0;
char*                  troeMongocValueIndexes   = NULL;   // the declared indexes (--troeValueIndexes) - troeMongocValueIndexes.c
mongoc_client_pool_t*  troeMongocPoolP          = NULL;



// -----------------------------------------------------------------------------
//
// troeMongocArgV - the plugin's options
//
CorArg troeMongocArgV[] =
{
  { "--troeHost",           "-troeHost",           CorArgString, _vp &troeMongocHost,           CorArgOpt, _vp "localhost", NULL,   NULL,        "TRoE MongoDB host"                                                                                                          },
  { "--troePort",           "-troePort",           CorArgUShort, _vp &troeMongocPort,           CorArgOpt, _vp 27017,       _vp 1,  _vp 65535,   "TRoE MongoDB port"                                                                                                          },
  { "--troeName",           "-troeName",           CorArgString, _vp &troeMongocName,           CorArgOpt, _vp "corh",      NULL,   NULL,        "TRoE database of the default tenant, and the prefix of the others' (<troeName>-<tenant>)"                                   },
  { "--troeUser",           "-troeUser",           CorArgString, _vp &troeMongocUser,           CorArgOpt, NULL,            NULL,   NULL,        "TRoE MongoDB user - percent-encoded; used only with --troePwd"                                                              },
  { "--troePwd",            "-troePwd",            CorArgString, _vp &troeMongocPwd,            CorArgOpt, NULL,            NULL,   NULL,        "TRoE MongoDB password - percent-encoded; used only with --troeUser"                                                         },
  { "--troeURI",            "-troeURI",            CorArgString, _vp &troeMongocURI,            CorArgOpt, NULL,            NULL,   NULL,        "TRoE full MongoDB URI - replaces --troeHost, --troePort, --troeUser, --troePwd; the database names still come from --troeName" },
  { "--troeConnectTimeout", "-troeConnectTimeout", CorArgInt,    _vp &troeMongocConnectTimeout, CorArgOpt, _vp 30,          _vp 1,  _vp 3600,    "Seconds a start waits for the TRoE MongoDB server"                                                                          },
  { "--troeInstanceCap",    "-troeCap",            CorArgInt,    _vp &troeMongocInstanceCap,    CorArgOpt, _vp 1000000,     _vp 1,  _vp 1000000, "Default per-attribute temporal page limit when ?firstN/?lastN absent (§ 6.4.7.3)"                                             },
  { "--troeWriters",        "-troeWriters",        CorArgInt,    _vp &troeMongocWriters,        CorArgOpt, _vp 8,           _vp 0,  _vp 64,      "TRoE per-tenant writer threads - they write the history of concurrent requests in shared bulk inserts; 0: every request writes its own" },
  { "--troeDownExit",       "-troeDownExit",       CorArgInt,    _vp &troeMongocDownExit,       CorArgOpt, _vp 0,           _vp 0,  _vp 86400,   "Exit (code 1) once the TRoE server has been unreachable this many seconds, or at the first document of history that would be lost; 0: keep serving the current state and its subscriptions, the history held in memory (up to 8 MiB) and retried, past that lost" },
#if COR_FEATURE_DB_INDEXES
  { "--troeValueIndexes",   "-troeValueIndexes",   CorArgString, _vp &troeMongocValueIndexes,   CorArgOpt, _vp NULL,        NULL,   NULL,        "TRoE declared indexes: the attributes whose q value terms an index of the history serves, expanded (IRIs) - comma-separated, or a JSON array of { attribute, tenant? }. Each costs the writes of its attribute's history" },
#endif
  CORARGS_END
};
