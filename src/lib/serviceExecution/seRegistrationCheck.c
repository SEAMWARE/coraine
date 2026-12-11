//
// FILE            seRegistrationCheck.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <string.h>                                   // strcmp
#include <strings.h>                                  // strcasecmp
#include <regex.h>                                    // regcomp, regfree

#include "corBase/corUriHasUserinfo.h"                // corUriHasUserinfo
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/corNgsild.h"                      // LD_ERROR_BAD_REQUEST_DATA
#include "corNgsild/ldCheckUri.h"                     // ldUriValid
#include "corNgsild/ldCheckGeo.h"                     // ldCheckGeoQuery
#include "corNgsild/ldQParse.h"                       // ldQParse
#include "corNgsild/LdScopeExpr.h"                    // ldScopeExprParse
#include "corNgsild/ldIso8601Duration.h"              // ldIso8601DurationParseNs
#include "corNgsild/CorNgsild.h"                      // corNgsild
#include "corJsonld/corLdCompact.h"                   // corLdCompact

#include "corNgsild/ldNotifyTransport.h"              // ldNotifyIsHttp
#include "corNgsild/ldHeaderIsTransport.h"            // ldHeaderIsTransport
#include "bridge/bridgeService.h"                     // bridgeServiceHas
#include "corNgsild/ldForwarding.h"                   // ldForwardingForEndpoint
#include "serviceExecution/seExecution.h"             // seRemoteExecutors
#include "serviceExecution/seRegistrationCheck.h"     // Own interface
#if !COR_FEATURE_GEOQ
#include "serviceRoutines/geoNotInThisBuild.h"       // geoQueryRefused, geoQRefused
#endif



// -----------------------------------------------------------------------------
//
// bad - a 400 BadRequestData, always false
//
#define bad(...)  (ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request Data", __VA_ARGS__), false)



// -----------------------------------------------------------------------------
//
// shortName - a member's name as the client wrote it: an unknown member arrives expanded
//
static const char* shortName(const char* name)
{
  return corLdCompact(corNgsild.contextP, name, &corRest.kalloc);
}



// -----------------------------------------------------------------------------
//
// isString -
//
static bool isString(CorNode* nodeP)
{
  return (nodeP != NULL) && (nodeP->type == CorString) && (nodeP->value.s[0] != 0);
}



// -----------------------------------------------------------------------------
//
// seReceiverInfoCheck - receiverInfo: an array of { key, value } strings, headers the broker adds to its requests
//
// Not the broker's own headers (Service-Execution, Content-Type, Link, NGSILD-Tenant) nor HTTP's (Content-Length,
// Host, the connection's - ldHeaderIsTransport). 'what' names the member in the 400.
//
bool seReceiverInfoCheck(CorNode* riP, const char* what)
{
  if ((riP->type != CorArray) || (riP->value.head == NULL))
    return bad("'%s' must be a non-empty array of { key, value }", what);

  for (CorNode* kvP = riP->value.head; kvP != NULL; kvP = kvP->next)
  {
    CorNode* keyP   = (kvP->type == CorObject) ? corTreeLookup(kvP, "key")   : NULL;
    CorNode* valueP = (kvP->type == CorObject) ? corTreeLookup(kvP, "value") : NULL;

    if ((isString(keyP) == false) || (valueP == NULL) || (valueP->type != CorString) || (kvP->value.head->next->next != NULL))
      return bad("'%s' items must be { key: string, value: string }", what);

    const char* key = keyP->value.s;

    if ((strcasecmp(key, "Service-Execution") == 0) || (strcasecmp(key, "Content-Type") == 0) || (strcasecmp(key, "Link") == 0) ||
        (strcasecmp(key, "NGSILD-Tenant") == 0) || (ldHeaderIsTransport(key) == true))
      return bad("'%s' must not set the broker-managed header '%s'", what, key);
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// entitiesCheck - a non-empty array of { type, id | idPattern }
//
static bool entitiesCheck(CorNode* entitiesP)
{
  if ((entitiesP == NULL) || (entitiesP->type != CorArray) || (entitiesP->value.head == NULL))
    return bad("a Service Registration needs 'entities': a non-empty array of { type, id | idPattern }");

  for (CorNode* eP = entitiesP->value.head; eP != NULL; eP = eP->next)
  {
    if (eP->type != CorObject)
      return bad("a member of 'entities' must be an object");

    CorNode* typeP      = NULL;
    CorNode* idP        = NULL;
    CorNode* idPatternP = NULL;

    for (CorNode* mP = eP->value.head; mP != NULL; mP = mP->next)
    {
      if      (strcmp(mP->name, "type")      == 0) typeP      = mP;
      else if (strcmp(mP->name, "id")        == 0) idP        = mP;
      else if (strcmp(mP->name, "idPattern") == 0) idPatternP = mP;
      else
        return bad("'entities' member: '%s' is not one of type, id, idPattern", shortName(mP->name));
    }

    if (isString(typeP) == false)
      return bad("a member of 'entities' needs a 'type'");

    if ((idP != NULL) && (idPatternP != NULL))
      return bad("a member of 'entities' has an 'id' or an 'idPattern', not both");

    if ((idP != NULL) && ((isString(idP) == false) || (ldUriValid(idP->value.s) == false)))
      return bad("'entities' member: 'id' must be a URI");

    if (idPatternP != NULL)
    {
      regex_t re;

      if ((isString(idPatternP) == false) || (regcomp(&re, idPatternP->value.s, REG_EXTENDED | REG_NOSUB) != 0))
        return bad("'entities' member: 'idPattern' must be a regular expression");

      regfree(&re);
    }
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// serviceInformationCheck -
//
static bool serviceInformationCheck(CorNode* siP)
{
  if ((siP == NULL) || (siP->type != CorObject))
    return bad("a Service Registration needs 'serviceInformation': an object naming the service");

  CorNode* nameP = NULL;

  for (CorNode* mP = siP->value.head; mP != NULL; mP = mP->next)
  {
    if (strcmp(mP->name, "serviceName") == 0)
      nameP = mP;
    else if ((strcmp(mP->name, "title") == 0) || (strcmp(mP->name, "description") == 0))
    {
      if (mP->type != CorString)
        return bad("serviceInformation: '%s' must be a string", mP->name);
    }
    else if (strcmp(mP->name, "mode") == 0)
    {
      if ((mP->type != CorString) || ((strcmp(mP->value.s, "synchronous") != 0) && (strcmp(mP->value.s, "asynchronous") != 0)))
        return bad("serviceInformation: 'mode' is \"synchronous\" or \"asynchronous\"");
    }
    else if ((strcmp(mP->name, "inputSchema") == 0) || (strcmp(mP->name, "outputSchema") == 0))
    {
      if ((mP->type != CorObject) && (mP->type != CorBoolean))
        return bad("serviceInformation: '%s' must be a JSON Schema", mP->name);
    }
    else if ((strcmp(shortName(mP->name), "input") == 0) || (strcmp(shortName(mP->name), "output") == 0))
      return bad("serviceInformation: '%s' - a service's JSON Schemas are 'inputSchema' and 'outputSchema'", shortName(mP->name));
    else
      return bad("serviceInformation: '%s' is not a member of a service's information", shortName(mP->name));
  }

  if (isString(nameP) == false)
    return bad("serviceInformation needs a 'serviceName'");

  return true;
}



// -----------------------------------------------------------------------------
//
// seRegistrationCheck -
//
bool seRegistrationCheck(CorNode* regP)
{
  if ((regP == NULL) || (regP->type != CorObject))
    return bad("a Service Registration is a JSON object");

#if !COR_FEATURE_GEOQ
  if (geoQRefused(regP))
    return false;
#endif

  CorNode* typeP     = NULL;
  CorNode* endpointP = NULL;
  CorNode* entitiesP = NULL;
  CorNode* siP       = NULL;

  for (CorNode* mP = regP->value.head; mP != NULL; mP = mP->next)
  {
    if      (strcmp(mP->name, "type")               == 0) typeP     = mP;
    else if (strcmp(mP->name, "endpoint")           == 0) endpointP = mP;
    else if (strcmp(mP->name, "entities")           == 0) entitiesP = mP;
    else if (strcmp(mP->name, "serviceInformation") == 0) siP       = mP;
    else if (strcmp(mP->name, "id") == 0)
    {
      if ((isString(mP) == false) || (ldUriValid(mP->value.s) == false))
        return bad("'id' must be a URI");
    }
    else if (strcmp(mP->name, "q") == 0)
    {
      if ((isString(mP) == false) || (ldQParse(mP->value.s, &corRest.kalloc) == NULL))
        return bad("'q' must be a valid NGSI-LD query");
    }
    else if (strcmp(mP->name, "scopeQ") == 0)
    {
      //
      // A filter on the target entity's scope - the subscription's scopeQ: the same syntax, the same matching
      //
      if (isString(mP) == false)
        return bad("'scopeQ' must be a non-empty string: a scope query");

      if (ldScopeExprParse(mP->value.s, &corRest.kalloc) == NULL)
        return false;                                 // ldScopeExprParse has raised the 400
    }
    else if (strcmp(mP->name, "scope") == 0)
      return bad("'scope' is not a member of a Service Registration - 'scopeQ' selects the entities by their scope");
    else if (strcmp(mP->name, "geoQ") == 0)
    {
      CorNode* geometryP    = (mP->type == CorObject) ? corTreeLookup(mP, "geometry")    : NULL;
      CorNode* coordinatesP = (mP->type == CorObject) ? corTreeLookup(mP, "coordinates") : NULL;
      CorNode* georelP      = (mP->type == CorObject) ? corTreeLookup(mP, "georel")      : NULL;

      if ((isString(geometryP) == false) || (coordinatesP == NULL) || (isString(georelP) == false))
        return bad("'geoQ' needs geometry, coordinates and georel");
    }
    else if (strcmp(mP->name, "executionTimeout") == 0)
    {
      if ((isString(mP) == false) || (ldIso8601DurationParseNs(mP->value.s) <= 0))
        return bad("'executionTimeout' must be an ISO 8601 duration");
    }
    else if (strcmp(mP->name, "notification") == 0)
    {
      CorNode* endpointP = (mP->type == CorObject) ? corTreeLookup(mP, "endpoint") : NULL;
      CorNode* uriP      = ((endpointP != NULL) && (endpointP->type == CorObject)) ? corTreeLookup(endpointP, "uri") : NULL;

      if ((isString(uriP) == false) || (ldUriValid(uriP->value.s) == false))
        return bad("'notification' - where the executions are notified - needs an endpoint with a uri");

      if ((ldNotifyIsHttp(uriP->value.s) == true) && (corUriHasUserinfo(uriP->value.s) == true))
        return bad("'notification.endpoint.uri': an http(s) URI has no user information (RFC 9110 4.2.4)");

      CorNode* riP = corTreeLookup(endpointP, "receiverInfo");

      if ((riP != NULL) && (seReceiverInfoCheck(riP, "notification.endpoint.receiverInfo") == false))
        return false;
    }
    else if (strcmp(mP->name, "receiverInfo") == 0)
    {
      if (seReceiverInfoCheck(mP, "receiverInfo") == false)
        return false;
    }
    else if ((strcmp(mP->name, "createdAt") == 0) || (strcmp(mP->name, "modifiedAt") == 0))
      continue;                                       // the broker's own, on a stored registration
    else if (strcmp(mP->name, "mode") == 0)
      return bad("'mode' belongs in serviceInformation");
    else
      return bad("'%s' is not a member of a Service Registration", shortName(mP->name));
  }

  if ((isString(typeP) == false) || (strcmp(typeP->value.s, "ServiceRegistration") != 0))
    return bad("a Service Registration's 'type' is \"ServiceRegistration\"");

  if ((isString(endpointP) == false) || (ldUriValid(endpointP->value.s) == false))
    return bad("a Service Registration needs an 'endpoint': the URI of the service's executor");

  //
  // http(s):// - an HTTP executor; cor:// - the same requests over the cor:// transport (another coraine,
  // say); any other scheme: the broker executes the service itself, through the bridge that claims it
  //
  if (strncmp(endpointP->value.s, "cor://", 6) == 0)
  {
    if (ldForwardingForEndpoint(endpointP->value.s) == NULL)
      return bad("'endpoint': no cor:// transport loaded");
    seRemoteExecutors = true;
  }
  else if (ldNotifyIsHttp(endpointP->value.s) == true)
  {
    if (corUriHasUserinfo(endpointP->value.s) == true)   // RFC 9110 4.2.4 - nothing would send it
      return bad("'endpoint': an http(s) URI has no user information (RFC 9110 4.2.4)");
    seRemoteExecutors = true;                         // an invocation now may wait for the network (inlineDispatch.c)
  }
  else if ((ldNotifyIsHttp(endpointP->value.s) == false) && (bridgeServiceHas(endpointP->value.s) == false))
    return bad("'endpoint': no loaded bridge executes services of that scheme");

  return entitiesCheck(entitiesP) && serviceInformationCheck(siP);
}
