//
// FILE            subscriptionPickOmit.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#ifndef SERVICEROUTINES_SUBSCRIPTIONPICKOMIT_H_
#define SERVICEROUTINES_SUBSCRIPTIONPICKOMIT_H_

#include <stdbool.h>                                 // bool

#include "corTree/CorNode.h"                         // CorNode



// -----------------------------------------------------------------------------
//
// subscriptionPickOmitConvert - the attribute names of notification.pick and notification.omit, with the request's
// @context (corNgsild.contextP): expanded (expand true) - their STORED form - or compacted, for a response. id,
// type and scope as they are.
//
extern void subscriptionPickOmitConvert(CorNode* subP, bool expand);

#define subscriptionPickOmitExpand(subP)   subscriptionPickOmitConvert(subP, true)
#define subscriptionPickOmitCompact(subP)  subscriptionPickOmitConvert(subP, false)

#endif  // SERVICEROUTINES_SUBSCRIPTIONPICKOMIT_H_
