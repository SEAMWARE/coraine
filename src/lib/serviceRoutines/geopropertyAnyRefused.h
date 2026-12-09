#ifndef SRC_LIB_SERVICEROUTINES_GEOPROPERTYANYREFUSED_H_
#define SRC_LIB_SERVICEROUTINES_GEOPROPERTYANYREFUSED_H_

//
// FILE            geopropertyAnyRefused.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// geoproperty=* - a geo-query on ANY GeoProperty of an entity (COR_FEATURE_GEOPROPERTY_ANY, doc/geo-queries.md) -
// where it cannot be answered: a build without it (501, as a compiled-out route - matching nothing would be a wrong
// answer that looks right), and a temporal query (400: the history is not queried on any GeoProperty).
//
#include <stdbool.h>                                  // bool
#include <stddef.h>                                   // NULL

#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_BAD_REQUEST_DATA
#include "corNgsild/ldGeopropertyAny.h"               // ldGeopropertyAny

#include "serviceRoutines/corNotInThisBuild.h"       // LD_ERROR_NOT_IN_THIS_BUILD



// -----------------------------------------------------------------------------
//
// geopropertyAnyRefused - true (the error set) when geoproperty is "*" and this request cannot have it
//
static inline bool geopropertyAnyRefused(const char* geoproperty, bool temporal)
{
  if (ldGeopropertyAny(geoproperty) == false)
    return false;

#if COR_FEATURE_GEOPROPERTY_ANY
  if (temporal == false)
    return false;

  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid geo-query", "geoproperty=* (any GeoProperty) is for entity queries and subscriptions, not temporal queries");
#else
  (void) temporal;
  ldError(501, LD_ERROR_NOT_IN_THIS_BUILD, "Not Available In This Build", "geoproperty=* (any GeoProperty) is not included in this build of coraine");
#endif

  return true;
}



// -----------------------------------------------------------------------------
//
// geoQAnyRefused - a subscription's geoQ with geoproperty "*", in a build without it: true, the 501 set
//
static inline bool geoQAnyRefused(CorNode* bodyP)
{
  CorNode* geoQP  = ((bodyP != NULL) && (bodyP->type == CorObject))? corTreeLookup(bodyP, "geoQ") : NULL;
  CorNode* propP  = ((geoQP != NULL) && (geoQP->type == CorObject))? corTreeLookup(geoQP, "geoproperty") : NULL;

  if ((propP == NULL) || (propP->type != CorString))
    return false;

  return geopropertyAnyRefused(propP->value.s, false);
}

#endif  // SRC_LIB_SERVICEROUTINES_GEOPROPERTYANYREFUSED_H_
