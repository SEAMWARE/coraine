#ifndef TEMPORAL_MONGOC_TROEMONGOCGLOBALS_H_
#define TEMPORAL_MONGOC_TROEMONGOCGLOBALS_H_

//
// FILE            troeMongocGlobals.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <mongoc/mongoc.h>                                // mongoc_client_pool_t

#include "corArgs/CorArg.h"                               // CorArg



// -----------------------------------------------------------------------------
//
// The plugin's options (troeMongocArgV) - the names of timescale's where the meaning is the same
//
extern char*                  troeMongocHost;
extern unsigned short         troeMongocPort;
extern char*                  troeMongocName;              // the default tenant's database, and the prefix of the others'
extern char*                  troeMongocUser;
extern char*                  troeMongocPwd;
extern char*                  troeMongocURI;
extern int                    troeMongocConnectTimeout;    // seconds
extern int                    troeMongocInstanceCap;       // § 6.4.7.3 default per-attribute page
extern int                    troeMongocWriters;           // per-tenant writer threads; 0: a request writes its own history
extern int                    troeMongocDownExit;          // seconds the server may be down before the broker exits; 0: never
extern char*                  troeMongocValueIndexes;      // the declared indexes (--troeValueIndexes) - troeMongocValueIndexes.c
extern CorArg                 troeMongocArgV[];



// -----------------------------------------------------------------------------
//
// troeMongocPoolP - the client pool, every tenant's database on the one server
//
extern mongoc_client_pool_t*  troeMongocPoolP;



// -----------------------------------------------------------------------------
//
// The collections of a tenant's history database
//
//   attrs     the attribute instances - a TIME-SERIES collection: timeField t (modifiedAt), metaField
//             meta { e: entity id, a: attribute name } - one series per (entity, attribute)
//   entities  the entity events (created, replaced, deleted) - a plain collection, one document each
//
#define TROE_MONGOC_ATTRS     "attrs"
#define TROE_MONGOC_ENTITIES  "entities"

#endif  // TEMPORAL_MONGOC_TROEMONGOCGLOBALS_H_
