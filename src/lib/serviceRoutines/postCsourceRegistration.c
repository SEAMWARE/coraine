//
// FILE            postCsourceRegistration.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/csourceRegistrations  (NGSI-LD § 12.2.2)
//

#include <string.h>                                  // strlen, strcpy, strcat, strcmp
#include <stdio.h>                                   // snprintf
#include <time.h>                                    // time

#include "corRest/CorRestState.h"                      // corRest
#include "corRest/corRestOutHeader.h"                  // corRestOutHeaderAdd
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corTree/corTreeBuilder.h"                  // corTreeString, corTreeChildAdd
#include "corTree/CorNode.h"                         // CorNode
#include "corAlloc/CorAlloc.h"                       // CorAlloc
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/ldCheckRegistration.h"            // ldCheckRegistration
#include "corNgsild/LdOp.h"                           // LdOpCreateRegistration
#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                     // ldRegCacheItemAdd, ldRegCountersStrip
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldCsrSubNotify.h"                 // ldCsrSubOnRegCreate
#include "corNgsild/ldDistSub.h"                      // ldDistSubOnRegCreate
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampCreate
#include "corNgsild/ldTermId.h"                          // ldNodeRename

#include "db/DbDriver.h"                             // db, DB_OK, DB_ALREADY_EXISTS
#include "db/Tenant.h"                               // Tenant

#include "serviceRoutines/regConflictCheck.h"        // regConflictCheck, regModeOf
#include "corNgsild/ldIdGenerate.h"                  // ldIdGenerate
#include "serviceRoutines/distSubPersist.h"          // distSubPersist
#include "serviceRoutines/postCsourceRegistration.h" // Own interface



// -----------------------------------------------------------------------------
//
// regIdGenerate - generate a registration id when none is provided
//
static char* regIdGenerate(CorAlloc* allocP)
{
  return ldIdGenerate(allocP, "ContextSourceRegistration");   // shared, atomic counter - see corNgsild ldIdGenerate.c
}


// -----------------------------------------------------------------------------
//
// postCsourceRegistration -
//
bool postCsourceRegistration(void)
{
  CorNode* regP = corRest.in.requestTree;

  //
  // The read-only members of § 5.2.6.5.3 (status, timesSent, ...) a client sent: ignored ("shall ignore them") - the
  // stored ones are this broker's counters (ldRegStatsFlush), loaded with the registration
  //
  if ((regP != NULL) && (regP->type == CorObject))
    ldRegCountersStrip(regP);

  // Validate the registration
  if (ldCheckRegistration(regP, LdOpCreateRegistration, /*merged*/false, &corRest.kalloc) == false)
    return true;

  // Extract or generate registration id
  CorNode* idP = corTreeLookup(regP, "id");

  if (idP == NULL)
  {
    char* generatedId = regIdGenerate(&corRest.kalloc);

    idP = corTreeString(corRest.kallocP, "id", generatedId);
    corTreeChildAdd(regP, idP);
  }
  else if (idP->type != CorString)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value", "registration 'id' must be a string");
    return true;
  }
  else if (idP->value.s[0] == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid Field Value", "registration 'id' must not be empty");
    return true;
  }
  else if (ldCheckUri(idP->value.s) == false)
  {
    return true;  // ldCheckUri already raised the ldError
  }

  // § 12.2.2.4 mode-specific creation conflicts (exclusive / redirect): another
  // overlapping reg in the cache, or a local entity holding the to-be-claimed
  // attrs. inclusive / auxiliary skip these checks per spec. The new reg isn't
  // cached yet, so passing its own id as the self-skip is harmless here.
  //
  // The WRITE lock from here until the registration is in the cache - as
  // patchCsourceRegistration does. The check walked the cache with no lock at
  // all (while a DELETE could free items), and check-then-add with the lock
  // taken only for the add let two conflicting exclusive registrations, POSTed
  // at the same moment, both pass the check. Registration writes are rare;
  // holding the lock across the insert is the price of the § 12.2.2.4 check
  // meaning anything.
  //
  Tenant*     tenantP   = (Tenant*) corNgsild.tenantP;
  LdRegCache* regCacheP = (LdRegCache*) tenantP->regCacheP;

  ldRegCacheSubordinatesWrLock(regCacheP);
  ldRegCacheWrLock(regCacheP);

  if (regConflictCheck(regP, regModeOf(regP), idP->value.s, &corRest.kalloc))
  {
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    return true;
  }

  // § 6.4.5 — system-generated createdAt/modifiedAt (nanosecond integers in
  // the persisted tree; rendered to ISO only when the client asks for sysAttrs)
  ldSysTimestampCreate(regP);

  // Create registration in the database
  if (db.registrationCreate == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database", "registration CRUD not supported by this DB plugin");
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    return true;
  }

  int r = db.registrationCreate((Tenant*) corNgsild.tenantP, idP->value.s, regP);

  if (r == DB_ALREADY_EXISTS)
  {
    ldError(409, LD_ERROR_ALREADY_EXISTS, "Already Exists", "registration '%s' already exists", idP->value.s);
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    return true;
  }

  if (r != DB_OK)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error creating registration '%s'", idP->value.s);
    ldRegCacheUnlock(regCacheP);
    ldRegCacheSubordinatesUnlock(regCacheP);
    return true;
  }

  // Restore "id" key if mongocTreeToBson renamed it to "_id" in-place
  if (idP->name[0] == '_')
    ldNodeRename(idP, "id");

  //
  // Into the tenant's registration cache - and its lock is let go: what is left waits for others (the receivers of the
  // notifications, the Context Source). The item is pinned for it: a DELETE of the registration meanwhile only retires it.
  //
  LdRegCacheItem* regItemP = NULL;

  if (regCacheP != NULL)
    regItemP = ldRegCacheItemAdd(regCacheP, regP, &corRest.kalloc);

  ldRegCacheItemPin(regItemP);
  ldRegCacheUnlock(regCacheP);

  // § 12.4.7 — fan out "newlyMatching" CsourceNotifications to any CSR-
  // sub whose filter matches this new registration.
  if (regItemP != NULL && tenantP->regSubCacheP != NULL)
    ldCsrSubOnRegCreate((LdSubCache*) tenantP->regSubCacheP, regItemP);

  // § 10.5.2.4 — entity-sub side: scan the entity-sub cache and forward
  // a derived sub to the new CSR for every existing local sub whose
  // filter overlaps. Symmetrical to the create-time fanout that runs
  // when the sub is created BEFORE the CSR.
  if (regItemP != NULL && tenantP->subCacheP != NULL)
  {
    const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);
    ldDistSubOnRegCreate((LdSubCache*) tenantP->subCacheP, regItemP, ownAlias,
                         distSubPersist, tenantP);
  }

  ldRegCacheSubordinatesUnlock(regCacheP);
  ldRegCacheItemUnpin(regItemP);

  // 201 Created — set Location and Link headers, no body
  corRest.out.httpStatusCode = 201;

  const char* prefix = "/ngsi-ld/v1/csourceRegistrations/";
  int         locLen = strlen(prefix) + strlen(idP->value.s) + 1;
  char*       locBuf = corAlloc(&corRest.kalloc, locLen);

  strcpy(locBuf, prefix);
  strcat(locBuf, idP->value.s);
  corRestOutHeaderAdd("Location", locBuf);

  // TS 104-176 § 6.2.3: no Link header on no-body responses.

  return true;
}
