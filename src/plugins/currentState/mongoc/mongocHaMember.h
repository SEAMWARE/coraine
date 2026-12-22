#ifndef MONGOC_HA_MEMBER_H_
#define MONGOC_HA_MEMBER_H_

//
// FILE            mongocHaMember.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The members of an HA group (--high-availability peers), in the reserved global DB, collection "haMembers"
//

#include <stdint.h>                                   // uint64_t, int64_t

#include "corAlloc/CorAlloc.h"                        // CorAlloc
#include "db/DbDriver.h"                              // DbHaMember



// -----------------------------------------------------------------------------
//
// mongocHaMemberPut - upsert a member by its alias
//
extern int mongocHaMemberPut(const char* alias, const char* url, uint64_t bootId, int64_t leaseUntilMs);



// -----------------------------------------------------------------------------
//
// mongocHaMemberList - the members whose lease has not run out, the array allocated in allocP
//
extern int mongocHaMemberList(CorAlloc* allocP, DbHaMember** membersPP, int* countP);



// -----------------------------------------------------------------------------
//
// mongocHaMemberDelete - remove a member by its alias
//
extern int mongocHaMemberDelete(const char* alias);

#endif  // MONGOC_HA_MEMBER_H_
