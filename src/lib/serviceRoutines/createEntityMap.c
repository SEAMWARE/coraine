//
// FILE            createEntityMap.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /ngsi-ld/v1/entityMaps — § 14.5 / TS 104-176 § 11.2.3.1 "Create EntityMap for
// Query Entities". Spec binds this to GET (counterintuitive, since 201
// Created is returned and the semantic is creation — see spec-doubts #14).
//
// URL parameters are the same as for GET /entities (TS 104-176 § 7.2.3.1). Instead
// of returning the matched entities, this route builds an EntityMap
// from the distributed-query result (with per-entity provenance from
// srcMap) and returns the map body.
//
// Implementation: force ?entityMap=true semantics + entityMapOnly=true
// and delegate to getEntities, which short-circuits with the map body
// and a 201 status once the map is built.
//

#include <stdbool.h>                                 // bool

#include "corNgsild/corNgsild.h"                       // corNgsild

#include "serviceRoutines/getEntities.h"             // getEntities
#include "serviceRoutines/createEntityMap.h"         // Own interface



// -----------------------------------------------------------------------------
//
// createEntityMap -
//
bool createEntityMap(void)
{
  corNgsild.entityMapCreate = true;
  corNgsild.entityMapOnly   = true;
  return getEntities();
}
