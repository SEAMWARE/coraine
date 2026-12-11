//
// FILE            endpointPasswordMask.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#ifndef SERVICEROUTINES_ENDPOINTPASSWORDMASK_H_
#define SERVICEROUTINES_ENDPOINTPASSWORDMASK_H_

#include "corTree/CorNode.h"                         // CorNode



// -----------------------------------------------------------------------------
//
// endpointPasswordMask - in a response, the password of an endpoint URI's user information as "***"
// (mqtt://user:***@host/topic): a subscription's notification.endpoint.uri, a registration's endpoint. What is stored
// keeps it - the notifications and the forwarded requests use it.
//
extern void endpointPasswordMask(CorNode* treeP);

#endif  // SERVICEROUTINES_ENDPOINTPASSWORDMASK_H_
