#ifndef HA_HAEVENTAPPLY_H_
#define HA_HAEVENTAPPLY_H_

//
// FILE            haEventApply.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool

#include "db/Tenant.h"                                   // Tenant
#include "ha/HaEvent.h"                                  // HaEvent



// -----------------------------------------------------------------------------
//
// haEventApply - bring our caches in line with what another instance did
//
// Channel-agnostic: every HA channel builds an HaEvent and calls this. Safe to
// call from a channel's own thread - the per-thread state it needs is brought up
// on first use.
//
extern bool haEventApply(HaEvent* eventP);



// -----------------------------------------------------------------------------
//
// haEventApplyHere - the same, on a thread whose request state is in order already
//
// For an event that arrives as a request (a peer's push, --high-availability peers): the thread's allocator
// and tenant are the request's, and are left alone. The thread must not be a channel's own.
//
extern bool haEventApplyHere(HaEvent* eventP);




// -----------------------------------------------------------------------------
//
// haStateBind - bring a thread of an HA channel's own into working order: an allocator, reset per call, and the tenant
//
// A thread with no request behind it (a channel's, the peers' resync) - never a request's own.
//
extern void haStateBind(Tenant* tenantP);

#endif  // HA_HAEVENTAPPLY_H_
