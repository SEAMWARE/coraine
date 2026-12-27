//
// FILE            endpointCredentialsMask.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#ifndef SERVICEROUTINES_ENDPOINTCREDENTIALSMASK_H_
#define SERVICEROUTINES_ENDPOINTCREDENTIALSMASK_H_

#include "corTree/CorNode.h"                         // CorNode



// -----------------------------------------------------------------------------
//
// endpointCredentialsMask - in a response, an endpoint's credentials as "***" - what is stored keeps them: the
//                           notifications, the forwarded requests and the invocations use them
//
// - the password of an endpoint URI's user information (mqtt://user:***@host/topic): notification.endpoint.uri, a
//   registration's endpoint, x-ngsiv2-httpCustom.url
// - the value of a credential header (corHeaderIsCredential: Authorization, Cookie, X-Auth-Token, Fiware-Token, ...):
//   notification.endpoint.receiverInfo, x-ngsiv2-httpCustom.headers, a registration's contextSourceInfo, a Service
//   Registration's receiverInfo
// - Kafka-Password in notification.endpoint.notifierInfo
//
// Subscriptions, csource subscriptions, registrations, Service Registrations and Service Executions - treeP a copy,
// the response's.
//
extern void endpointCredentialsMask(CorNode* treeP);

#endif  // SERVICEROUTINES_ENDPOINTCREDENTIALSMASK_H_
