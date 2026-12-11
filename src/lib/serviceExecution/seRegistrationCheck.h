#ifndef SRC_LIB_SERVICEEXECUTION_SEREGISTRATIONCHECK_H_
#define SRC_LIB_SERVICEEXECUTION_SEREGISTRATIONCHECK_H_

//
// FILE            seRegistrationCheck.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode



// -----------------------------------------------------------------------------
//
// seRegistrationCheck - is this a Service Registration? false: a 400 has been raised (ldError)
//
// A whole registration - a POST's body, or a PATCH merged into the stored one:
//
//   type                 "ServiceRegistration"
//   id                   a URI - optional (generated)
//   endpoint             a URI - where the service is executed
//   entities             a non-empty array of { type, id | idPattern }
//   q, geoQ              optional - entities matching them only
//   executionTimeout     optional - an ISO 8601 duration
//   receiverInfo         optional - [ { key, value } ]: headers on every request to an http(s) or cor:// executor
//                        (its credentials: Authorization) - "executorInfo" to be proposed to ETSI
//   notification         optional - { endpoint: { uri, accept?, receiverInfo? } }: where its executions are notified
//                        (an execution's own notification wins); receiverInfo: headers on the notifications
//   serviceInformation   { serviceName, title?, description?, mode?, inputSchema?, outputSchema? }
//                        mode: "synchronous" (the default) or "asynchronous"
//   createdAt, modifiedAt  the broker's - a stored registration has them
//
// Any other member is refused: a typo, or the draft's `input` / `output` (here inputSchema /
// outputSchema), would otherwise be stored and silently mean nothing.
//
extern bool seRegistrationCheck(CorNode* regP);



// -----------------------------------------------------------------------------
//
// seReceiverInfoCheck - receiverInfo: an array of { key, value } strings, headers the broker adds to its requests -
//                       not the broker's own nor HTTP's. false: a 400 has been raised, naming 'what'
//
extern bool seReceiverInfoCheck(CorNode* riP, const char* what);

#endif  // SRC_LIB_SERVICEEXECUTION_SEREGISTRATIONCHECK_H_
