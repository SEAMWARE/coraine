#ifndef SERVICEROUTINES_CHANNELCRUDCOMMON_H_
#define SERVICEROUTINES_CHANNELCRUDCOMMON_H_

//
// FILE            channelCrudCommon.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool

#include "bridge/Channel.h"                           // Channel
#include "bridge/channelApi.h"                        // ChannelSpec
#include "db/Tenant.h"                                // Tenant



// -----------------------------------------------------------------------------
//
// channelClashSay - the error for a channelCreate/channelReplace that did not make the Channel: 409 for a
// clash (the endpoint carried, the attribute written, by clashP), 400 for an endpoint that cannot be one
//
extern void channelClashSay(int r, ChannelSpec* specP, Channel* clashP);



// -----------------------------------------------------------------------------
//
// channelRefusedSay - 400: the bridge would not carry the endpoint - its own reason when it gave one
//
extern void channelRefusedSay(int r, const char* bridgeName, const char* endpoint, const char* reason);



// -----------------------------------------------------------------------------
//
// channelStoredOf - the request's Channel ({channelId}) when it is a stored one; NULL with the error set
// otherwise (404 no such Channel, 409 a Channel of the configuration file)
//
extern Channel* channelStoredOf(Tenant* tenantP, const char* channelId);



// -----------------------------------------------------------------------------
//
// channelUncarry - its bridge stops carrying a Channel (channelDel), dormant or not
//
extern void channelUncarry(Channel* channelP);

#endif  // SERVICEROUTINES_CHANNELCRUDCOMMON_H_
