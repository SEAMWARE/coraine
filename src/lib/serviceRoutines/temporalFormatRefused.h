#ifndef SRC_LIB_SERVICEROUTINES_TEMPORALFORMATREFUSED_H_
#define SRC_LIB_SERVICEROUTINES_TEMPORALFORMATREFUSED_H_

//
// FILE            temporalFormatRefused.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The temporal API's format "shall be one of temporalValues, aggregatedValues" (TS 104-176 § 6.4.3), and so the
// deprecated options' keyword. The Entity representations - normalized, concise, simplified and its synonym
// keyValues (TS 104-175 § 5.3.2.2-5.3.2.4) - are not temporal ones: 400. No format at all is Temporal Normalized
// (§ 5.3.2.5), as always.
//
#include <stdbool.h>                                  // bool

#include "corNgsild/corNgsild.h"                      // corNgsild
#include "corNgsild/ldError.h"                        // ldError
#include "corNgsild/LdProblem.h"                      // LD_ERROR_INVALID_REQUEST
#include "corNgsild/LdFormat.h"                       // LdFormat*



// -----------------------------------------------------------------------------
//
// temporalFormatRefused - true (the error set) when the request asks the temporal API for an Entity representation
//
static inline bool temporalFormatRefused(void)
{
  const char* word;

  switch (corNgsild.format)
  {
  case LdFormatNormalized: word = "normalized";            break;
  case LdFormatConcise:    word = "concise";               break;
  case LdFormatSimplified: word = "simplified (keyValues)"; break;
  default:                 return false;
  }

  ldError(400, LD_ERROR_INVALID_REQUEST, "Invalid Request",
          "%s is an Entity representation; the temporal format shall be temporalValues or aggregatedValues (TS 104-176 § 6.4.3)", word);
  return true;
}

#endif  // SRC_LIB_SERVICEROUTINES_TEMPORALFORMATREFUSED_H_
