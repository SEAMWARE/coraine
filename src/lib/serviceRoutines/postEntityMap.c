//
// FILE            postEntityMap.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entityMaps — § 14.5 / TS 104-176 § 11.2.3.2. Accepts a Query
// object (§ 5.2.6.5.1). Translation to the query pipeline is shared with
// POST /entityOperations/query via ldQueryBodyToParams.
//

#include <stddef.h>                                  // NULL

#include "corRest/CorRestState.h"                      // corRest

#include "corTree/CorNode.h"                         // CorNode

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldQueryBody.h"                    // ldQueryBodyToParams

#include "serviceRoutines/createEntityMap.h"         // createEntityMap
#include "serviceRoutines/postEntityMap.h"           // Own interface
#if !COR_FEATURE_GEOQ
#include "serviceRoutines/geoNotInThisBuild.h"       // geoQueryRefused, geoQRefused
#endif



bool postEntityMap(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  if (!ldQueryBodyToParams(bodyP))
    return true;

#if !COR_FEATURE_GEOQ
  if (geoQueryRefused())                              // the body's geoQ, now in the request's georel
    return true;
#endif

  return createEntityMap();
}
