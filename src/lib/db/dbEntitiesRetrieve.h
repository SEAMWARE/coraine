#ifndef DB_DBENTITIESRETRIEVE_H_
#define DB_DBENTITIESRETRIEVE_H_

//
// FILE            dbEntitiesRetrieve.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode
#include "db/Tenant.h"                                // Tenant



// -----------------------------------------------------------------------------
//
// dbEntitiesRetrieve - the entities of 'idV' (n of them, no id twice), each what db.entityRetrieve returns
//
// entityV[i] the entity of idV[i] (NULL: none), resultV[i] DB_OK, DB_NOT_FOUND or DB_ERR. One call to the
// store where it has the bulk retrieve; false: the store retrieves no entities at all.
//
extern bool dbEntitiesRetrieve(Tenant* tenantP, const char** idV, int n, CorNode** entityV, int* resultV);

#endif  // DB_DBENTITIESRETRIEVE_H_
