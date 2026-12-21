#ifndef SERVICE_ROUTINES_GET_JSONLD_CONTEXTS_H_
#define SERVICE_ROUTINES_GET_JSONLD_CONTEXTS_H_

//
// FILE            getJsonldContexts.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdbool.h>                                   // bool



// -----------------------------------------------------------------------------
//
// getJsonldContexts - GET /ngsi-ld/v1/jsonldContexts
//
// TS 104-175 § 13.3 (Retrieve Available JSON-LD Contexts).
//
extern bool getJsonldContexts(void);

#endif  // SERVICE_ROUTINES_GET_JSONLD_CONTEXTS_H_
