//
// FILE            deleteCsourceRegistration.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/v1/csourceRegistrations/{registrationId}  (NGSI-LD § 12.2.4)
//
#include <stddef.h>                                  // NULL

#include "corRest/CorRestState.h"                      // corRest
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild
#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem
#include "corNgsild/ldRegCache.h"                     // ldRegCacheItemRemove, ldRegCacheItemLookup
#include "corNgsild/LdSubCache.h"                     // LdSubCache
#include "corNgsild/ldCsrSubNotify.h"                 // ldCsrSubOnRegDelete
#include "corNgsild/ldDistSub.h"                      // ldDistSubOnRegDelete
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "db/Tenant.h"                               // Tenant

#include "corTree/CorNode.h"                           // CorNode

#include "serviceRoutines/distSubPersist.h"          // distSubPersist
#include "serviceRoutines/deleteCsourceRegistration.h" // Own interface



// -----------------------------------------------------------------------------
//
// deleteCsourceRegistration -
//
bool deleteCsourceRegistration(void)
{
  const char* regId = corRest.in.wildcard[0];

  if (db.registrationDelete == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database", "registration CRUD not supported by this DB plugin");
    return true;
  }

  int r = db.registrationDelete((Tenant*) corNgsild.tenantP, regId);

  if (r == DB_NOT_FOUND)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Registration not found", "registration '%s' not found", regId);
    return true;
  }

  if (r != DB_OK)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error deleting registration '%s'", regId);
    return true;
  }

  Tenant* tenantP = (Tenant*) corNgsild.tenantP;

  //
  // § 12.4.7 — fan out "noLongerMatching" CsourceNotifications to
  // any CSR-sub that matched the CSR being deleted.
  //
  // Out of the cache first, under its lock, and pinned - retired, not freed: what follows waits for others (the
  // receivers of the notifications, the Context Source), and no other request waits for that.
  //
  LdRegCache* regCacheP = (LdRegCache*) tenantP->regCacheP;
  ldRegCacheSubordinatesWrLock(regCacheP);
  if (regCacheP != NULL)
  {
    ldRegCacheWrLock(regCacheP);
    LdRegCacheItem* regItemP = ldRegCacheItemLookup(regCacheP, regId);
    ldRegCacheItemPin(regItemP);
    ldRegCacheItemRemove(regCacheP, regId);
    ldRegCacheUnlock(regCacheP);

    if (regItemP != NULL && tenantP->regSubCacheP != NULL)
      ldCsrSubOnRegDelete((LdSubCache*) tenantP->regSubCacheP, regItemP);

    // § 10.5.2.4 — drop any subordinate (derived) subs that were forwarded
    // to this CSR. Best-effort remote DELETE is sent before unlinking the
    // local mapping.
    if (regItemP != NULL && tenantP->subCacheP != NULL)
    {
      const char* ownAlias = ldCsourceAliasForTenant(tenantP->name, &corRest.kalloc);
      ldDistSubOnRegDelete((LdSubCache*) tenantP->subCacheP, regItemP, ownAlias,
                           distSubPersist, tenantP);
    }

    ldRegCacheItemUnpin(regItemP);
  }
  ldRegCacheSubordinatesUnlock(regCacheP);

  corRest.out.httpStatusCode = 204;
  return true;
}
