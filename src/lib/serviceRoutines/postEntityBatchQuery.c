//
// FILE            postEntityBatchQuery.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/entityOperations/query — TS 104-176 § 7.12.3.1. Mirrors the
// GET /entities behaviour (§ 10.4.3) but moves all filter parameters
// from the URL into a § 5.2.6.5.1 Query object in the body. Useful when
// the query is too big to fit in a URL or contains characters that
// would need aggressive URL-encoding.
//
// The route's payload check (ldQueryBodyCheck) validates the body and makes it the request's params, expanded
// as the URL's are (ldQueryBodyToParams) - this routine delegates to getEntities.
//

#include <stddef.h>                                  // NULL

#include "corRest/CorRestState.h"                      // corRest

#include "corTree/CorNode.h"                         // CorNode

#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild

#include "serviceRoutines/getEntities.h"             // getEntities
#include "serviceRoutines/postEntityBatchQuery.h"    // Own interface
#if !COR_FEATURE_GEOQ
#include "serviceRoutines/geoNotInThisBuild.h"       // geoQueryRefused, geoQRefused
#endif



bool postEntityBatchQuery(void)
{
  //
  // The body is params already, expanded: the payload check (ldQueryBodyCheck) made them
  //
#if !COR_FEATURE_GEOQ
  if (geoQueryRefused())                              // the body's geoQ, now in the request's georel
    return true;
#endif

  return getEntities();
}
