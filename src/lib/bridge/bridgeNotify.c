//
// FILE            bridgeNotify.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <string.h>                                   // strstr, strchr, strncmp

#include "corBridge/BridgeDriver.h"                   // BridgeDriver, bridges, bridgeCount
#include "corBridge/BridgeBroker.h"                   // BRIDGE_OK
#include "corNgsild/ldNotifyTransport.h"              // ldNotifyTransportSet, ldNotifyMessageSet, LdNotifyMessage
#if COR_FEATURE_TRANSPORTS
#include "transport/transport.h"                       // transportNotifyHas, transportNotifySend
#endif

#include "bridge/bridgeNotify.h"                      // Own interface



// -----------------------------------------------------------------------------
//
// tlsInsecure - --insecureNotif, handed to every notify()
//
static bool tlsInsecure = false;



// -----------------------------------------------------------------------------
//
// schemeIn - is the URI's scheme (what precedes "://") one of a comma-separated list?
//
static bool schemeIn(const char* uri, const char* schemes)
{
  const char* sep = strstr(uri, "://");

  if (sep == NULL)
    return false;

  int len = sep - uri;

  const char* s = schemes;

  while ((s != NULL) && (*s != 0))
  {
    const char* comma = strchr(s, ',');
    int         sLen  = (comma != NULL) ? (int) (comma - s) : (int) strlen(s);

    if ((sLen == len) && (strncmp(s, uri, len) == 0))
      return true;

    s = (comma != NULL) ? &comma[1] : NULL;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// messageDriver - does the bridge take a notification as a message with headers and a key (notifyMessage, ABI 18)?
//
static bool messageDriver(BridgeDriver* driverP)
{
  return (driverP->abiVersion >= 18) && (driverP->notifyMessage != NULL);
}



// -----------------------------------------------------------------------------
//
// notifyBridge - the loaded bridge that delivers notifications to this URI's scheme, or NULL
//
static BridgeDriver* notifyBridge(const char* uri)
{
  for (int i = 0; i < bridgeCount; i++)
  {
    BridgeDriver* driverP = &bridges[i];

    //
    // ABI 10 or later: an older plugin's struct ends before these slots - the host zeroed them, but
    // the plugin's own ABI is what says whether it meant anything by them
    //
    if ((driverP->abiVersion < 10) || (driverP->notifySchemes == NULL) || ((driverP->notify == NULL) && (messageDriver(driverP) == false)))
      continue;

    if (schemeIn(uri, driverP->notifySchemes) == true)
      return driverP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// transportHas - corNgsild's question at Subscription create/update
//
static bool transportHas(const char* uri)
{
#if COR_FEATURE_TRANSPORTS
  if (transportUri(uri) == true)                    // a transport's connection: only the one this request came over
    return transportEndpointOwn(uri);
#endif

  return notifyBridge(uri) != NULL;                 // a bridge's scheme
}



// -----------------------------------------------------------------------------
//
// transportSend - corNgsild's delivery of one notification
//
// A Subscription stored before a restart without its bridge still names the scheme: no bridge, a
// failed notification - counted on the Subscription like any other.
//
static bool transportSend(const char* uri, const char* payload, const char* notifierInfoJson)
{
#if COR_FEATURE_TRANSPORTS
  if (transportNotifyHas(uri) == true)
    return transportNotifySend(uri, payload);       // a WebSocket connection: the envelope, as is
#endif

  BridgeDriver* driverP = notifyBridge(uri);

  if ((driverP == NULL) || (driverP->notify == NULL))
    return false;

  return driverP->notify(uri, payload, notifierInfoJson, tlsInsecure) == BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// messageHas / messageSend - corNgsild's, for a scheme whose messages have headers and a key (kafka://)
//
static bool messageHas(const char* uri)
{
  BridgeDriver* driverP = notifyBridge(uri);

  return (driverP != NULL) && (messageDriver(driverP) == true);
}

static bool messageSend(const LdNotifyMessage* messageP)
{
  BridgeDriver* driverP = notifyBridge(messageP->uri);
  BridgeMessage message = { messageP->uri, messageP->body, messageP->key, messageP->headersJson, messageP->notifierInfoJson, tlsInsecure };

  return driverP->notifyMessage(&message) == BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// bridgeNotifyInit -
//
void bridgeNotifyInit(bool _tlsInsecure)
{
  tlsInsecure = _tlsInsecure;
  ldNotifyTransportSet(transportHas, transportSend);
  ldNotifyMessageSet(messageHas, messageSend);
}
