#ifndef SHARED_APIPLUGINABI_H_
#define SHARED_APIPLUGINABI_H_

//
// FILE            apiPluginAbi.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The API plugin interface stamp, the plugin's side (doc/plugin-architecture.md, "The API plugin
// interface stamp"). Compiled into every API plugin - admin.so here, ngsiv2.so in the corNgsiV2 repo.
//
// An API plugin and its broker share state by layout: the per-request corNgsild (its hooks, set by the
// plugin and called by the broker's service routines), corRest, ApiPlugin. Built against other headers,
// the plugin writes a field the broker reads as another - an ngsiv2.so built before CorNgsild grew had
// the broker call a heap address as attrsAppendHook. A mismatch is refused, both directions, as for the
// DB / TRoE plugins (dbPluginAbi.h):
//
//   - the broker looks up the plugin's apiPluginAbi before it calls apiRegister, and refuses a plugin
//     without it or with another stamp (pluginLoader.c)
//   - apiRegister calls apiPluginAbiBrokerCheck first, which refuses a broker without coraineApiAbi - one
//     older than the check, which would load the plugin unchecked - or with another stamp
//



// -----------------------------------------------------------------------------
//
// apiPluginAbi - this plugin's stamp: tools/dbAbiStamp.sh --api run on the headers it was built against
//
// Exported for the broker's dlsym. A char array, so the symbol's address IS the string.
//
extern const char apiPluginAbi[];



// -----------------------------------------------------------------------------
//
// apiPluginAbiBrokerCheck - the broker's stamp (coraineApiAbi) against this plugin's; exit(1) on a mismatch
//
// The first thing every apiRegister does. It exits rather than returning a failure: apiRegister returns
// nothing, and a broker built before the check would go on with the plugin loaded.
//
extern void apiPluginAbiBrokerCheck(void);

#endif  // SHARED_APIPLUGINABI_H_
