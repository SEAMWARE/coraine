#ifndef HA_HAPEERS_H_
#define HA_HAPEERS_H_

//
// FILE            haPeers.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// --high-availability peers - the brokers of an HA group keep each other's caches in step themselves
//
// The broker that writes a subscription, a registration or an @context tells every other broker of the group
// that it changed - over cor://, to all of them at once - and answers its client once they have it. A broker told
// re-reads the item from the database they share (haEventApplyHere), as the change stream channel does: what
// travels is "this item changed", never the item. Any MongoDB will do - a single mongod as well as a replica set.
//
// The group: the members collection of the shared database (DbDriver.haMember*), one entry per broker - its
// --csourceAlias, its cor:// address, the number it drew at its start, a lease it renews. A starting broker puts
// itself in, reads the others and says hello to each, then loads its caches (haInit's order, see haInit.h): every
// change made after its hello is pushed to it, every change made before is in the database it loads from.
//
// A push that does not arrive (a broker restarting, a network gone) is kept for that broker and sent again when it
// answers; a broker that started anew (another boot number) may have died between a write and its push, so the
// others resynchronise their caches with the database when it says hello again. No polling: standing connections,
// and a thread that only retries what failed and renews the lease.
//

#include <stdbool.h>                                     // bool
#include <stdint.h>                                      // uint64_t

#include "db/Tenant.h"                                   // Tenant
#include "ha/HaEvent.h"                                  // HaKind, HaOp



// -----------------------------------------------------------------------------
//
// haAckTimeoutMs - --haAckTimeout: how long a write waits for the other brokers to acknowledge its change
//
extern int haAckTimeoutMs;



// -----------------------------------------------------------------------------
//
// haHost - --haHost: the host the other brokers of the group reach this one at; NULL: the --httpEndpoint host
//
extern char* haHost;



// -----------------------------------------------------------------------------
//
// haPeersInit - join the group: put ourselves in, say hello to the others, start the thread; before the cache load
//
// alias: --csourceAlias (the broker's name in the group); endpoint: the advertised HTTP endpoint, whose host the
// others reach us at; corPort: --corPort. Exits (COR_X) on what cannot work: no cor:// port, a store the brokers
// cannot share.
//
extern bool haPeersInit(const char* alias, const char* endpoint, unsigned short corPort);



// -----------------------------------------------------------------------------
//
// haPeersPush - tell the other brokers that this item changed; returns once they have it, or --haAckTimeout is up
//
extern void haPeersPush(HaKind kind, HaOp op, Tenant* tenantP, const char* id);



// -----------------------------------------------------------------------------
//
// haPeersHello - a broker of the group says it exists (POST /ngsi-ld/ex/v1/ha/members)
//
// Accepted only from a member the shared database lists with that very url and boot number. False, with the
// reason in 'why', otherwise.
//
extern bool haPeersHello(const char* alias, const char* url, const char* bootIdHex, char* why, int whySize);



// -----------------------------------------------------------------------------
//
// haPeersResyncRequest - a broker says we may have missed its changes: the caches are resynchronised (in the background)
//
extern void haPeersResyncRequest(void);



// -----------------------------------------------------------------------------
//
// haPeersStop - leave the group (a graceful stop): the thread stopped, our entry removed from the members
//
extern void haPeersStop(void);

#endif  // HA_HAPEERS_H_
