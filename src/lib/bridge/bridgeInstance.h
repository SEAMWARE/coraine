#ifndef BRIDGE_BRIDGEINSTANCE_H_
#define BRIDGE_BRIDGEINSTANCE_H_

//
// FILE            bridgeInstance.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Bridges and the calls into them
//
// A plugin named on --bridges is ONE Bridge, its alias the plugin's name, brought up by init() from the
// configuration file. A Bridge created over the API (POST /ngsi-ld/ex/v1/bridges, COR_FEATURE_BRIDGE_CRUD) is
// another transport instance of a loaded plugin, its own alias, brought up by the plugin's bridgeAdd (bridge ABI
// 17) - a BridgeInstance.
//
// Everything that calls into a Bridge goes through the functions below, by the Bridge's name: the file Bridge's
// slot (channelTypedAdd, publish, ...) or the instance's (instChannelAdd, instPublish, ...), with its handle.
//
#include <stdbool.h>                                  // bool
#include <stdint.h>                                   // uint64_t
#include <pthread.h>                                  // pthread_rwlock_t

#include "corBridge/BridgeDriver.h"                   // BridgeDriver, BridgeChannelType, BridgeChannelKind, BridgeDirection



#if COR_FEATURE_BRIDGE_CRUD
// -----------------------------------------------------------------------------
//
// BridgeInstance - a Bridge created over the API: a transport instance of a loaded plugin
//
typedef struct BridgeInstance
{
  char*                   alias;                      // what its id ends in: urn:ngsi-ld:ContextBridge:<alias>
  char*                   plugin;                     // the plugin's name ("mqtt")
  BridgeDriver*           driverP;                    // the plugin; NULL: not loaded (--bridges) - the Bridge is unavailable
  char*                   options;                    // bridgeOptions, JSON text (malloc) - replaced by a PATCH, the old one retired - atomic
  void*                   handleP;                    // the plugin's handle; NULL: not up - atomic
  char*                   statusReason;               // why not up; NULL - atomic, the old one retired
  pthread_rwlock_t        callLock;                   // every call into the instance holds it shared; bridgeInstanceDown/Update wait on it
  uint64_t                samplesDropped;             // as a --bridges plugin's (bridgeSamplesDropped) - atomic

  struct BridgeInstance*  next;
  struct BridgeInstance*  retiredNext;                // deleted (DELETE): kept, never freed while the bridges run
} BridgeInstance;



// -----------------------------------------------------------------------------
//
// bridgeInstanceLookup - the BridgeInstance of this alias; NULL. No lock: the list is only appended to and
// unlinked from with one store
//
extern BridgeInstance* bridgeInstanceLookup(const char* alias);



// -----------------------------------------------------------------------------
//
// bridgeInstanceFirst - the list, for a walk (->next)
//
extern BridgeInstance* bridgeInstanceFirst(void);



// -----------------------------------------------------------------------------
//
// bridgeInstanceCreate - a BridgeInstance in the list, not up (bridgeInstanceUp); options taken over (malloc)
//
// NULL: out of memory. The caller has made sure the alias is no loaded plugin's and no other instance's.
//
extern BridgeInstance* bridgeInstanceCreate(const char* alias, const char* plugin, char* options);



// -----------------------------------------------------------------------------
//
// bridgeInstanceUp - the plugin's bridgeAdd: the transport instance up. BRIDGE_OK, or the plugin's refusal with
// its reason in errBuf (and as the Bridge's statusReason)
//
extern int bridgeInstanceUp(BridgeInstance* biP, char* errBuf, int errBufLen);



// -----------------------------------------------------------------------------
//
// bridgeInstanceUpdate - the plugin's bridgeUpdate with new options (malloc, taken over - kept on BRIDGE_OK,
// retired otherwise, the old ones back)
//
// No call reaches the instance meanwhile: they answer BRIDGE_ERR, as for an instance that is not up. One that is
// not up is brought up with the new options (bridgeAdd). On BRIDGE_OK the instance carries no channel: the
// caller hands them over again (bridgeChannelsHandOver). BRIDGE_UNSUPPORTED: the plugin has no bridgeUpdate.
//
extern int bridgeInstanceUpdate(BridgeInstance* biP, char* options, char* errBuf, int errBufLen);



// -----------------------------------------------------------------------------
//
// bridgeInstanceDown - the plugin's bridgeDel: the instance down, after the calls inside it are out
//
extern void bridgeInstanceDown(BridgeInstance* biP);



// -----------------------------------------------------------------------------
//
// bridgeInstanceRetire - a BridgeInstance out of the list (DELETE, after bridgeInstanceDown): kept, freed when
// the broker stops
//
extern void bridgeInstanceRetire(BridgeInstance* biP);



// -----------------------------------------------------------------------------
//
// bridgeInstancesRelease - every BridgeInstance freed, retired ones too, when the broker stops (after the bridges)
//
extern void bridgeInstancesRelease(void);
#endif



// -----------------------------------------------------------------------------
//
// bridgeLookup - the plugin carrying the Bridge of this name - a --bridges plugin, or a Bridge created over the
// API whose plugin is loaded; NULL: no such Bridge here. Up or not: the calls below say that
//
extern BridgeDriver* bridgeLookup(const char* bridgeName);



// -----------------------------------------------------------------------------
//
// The calls into a Bridge, by its name - the file Bridge's slot or the instance's
//
// Each answers what the slot answers; BRIDGE_UNSUPPORTED when the Bridge has no such slot, BRIDGE_NOT_FOUND
// when there is no loaded Bridge of that name, BRIDGE_ERR when it is an instance that is not up.
//
// channelHandOver - one channel to its bridge: channelTypedAdd (ABI 15) when the plugin has it, else
// channelAddInfo (ABI 9), else channelAdd - a channelInfo the plugin cannot be given is said, not silently
// dropped (what: "", "DataChannel ", "AssetChannel " for that line). An instance: instChannelAdd.
//
extern int channelHandOver(const char* bridgeName, const char* endpoint, BridgeChannelType type, BridgeChannelKind kind, BridgeDirection direction, const char* info, const char* what);
extern int bridgeChannelDel(const char* bridgeName, const char* endpoint);
extern int bridgePublish(const char* bridgeName, const char* endpoint, const char* json);
extern int bridgeServiceInvoke(const char* bridgeName, const char* endpoint, const char* json, uint64_t token);    // serviceInvokeTracked
extern int bridgeServiceInvokeUntracked(const char* bridgeName, const char* endpoint, const char* json);         // serviceInvoke - a file Bridge only
extern int bridgeActionGoalSend(const char* bridgeName, const char* endpoint, const char* json, uint64_t token);
extern int bridgeActionGoalCancel(const char* bridgeName, const char* endpoint, uint64_t token);
extern int bridgePayloadCheck(const char* bridgeName, const char* endpoint, const char* attribute, const char* json, char* reasonBuf, int reasonBufLen);
extern int bridgeInventory(const char* bridgeName, const char* from, int depth, int timeoutMs, char** jsonP, char* errBuf, int errBufLen);



// -----------------------------------------------------------------------------
//
// bridgeChannelsHandOver - the Channels, DataChannels and AssetChannels to their Bridges
//
// bridgeName NULL: at startup, LAST, after every Bridge is up - each one that is available to its Bridge; a
// dormant one is only said in the log. bridgeName given: every one of that Bridge, dormant or not (it is up
// again, or rebuilt - bridgeInstanceUpdate - and carries none), available again when it takes it.
//
// One its Bridge refuses is dormant, with the plugin's reason when it gave one inside the call
// (channelStatusIn), else what the refusal says.
//
extern void bridgeChannelsHandOver(const char* bridgeName);



// -----------------------------------------------------------------------------
//
// bridgeHas - does the Bridge of this name have the slot a call needs? For a caller that decides before it
// builds the call (a payload check that costs nothing when there is none, a write-back that is not made)
//
typedef enum BridgeSlot
{
  BridgeSlotPublish,
  BridgeSlotServiceInvoke,
  BridgeSlotGoal,
  BridgeSlotPayloadCheck,
  BridgeSlotInventory
} BridgeSlot;

extern bool bridgeHas(const char* bridgeName, BridgeSlot slot);

#endif  // BRIDGE_BRIDGEINSTANCE_H_
