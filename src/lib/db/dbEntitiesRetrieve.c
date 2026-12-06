//
// FILE            dbEntitiesRetrieve.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                  // bool
#include <stddef.h>                                   // NULL
#include <string.h>                                   // memset

#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corTree/CorNode.h"                          // CorNode
#include "corTree/corTreeBuilder.h"                   // corTreeArray, corTreeObject, corTreeString, corTreeChildAdd
#include "corRest/CorRestState.h"                     // corRest
#include "db/DbDriver.h"                              // db, DB_OK, DB_NOT_FOUND, DB_ERR
#include "db/dbEntitiesRetrieve.h"                    // Own interface



// -----------------------------------------------------------------------------
//
// dbEntitiesRetrieve - the entities of 'idV' (n of them, no id twice), each what db.entityRetrieve returns
//
// A batch update or upsert of N entities read them one retrieve at a time: on corDB, N takes of the
// store's read lock for every write lock, each a hand-over glibc's rwlock makes to a sleeping thread -
// with fifty clients a woken thread waited on a busy core for milliseconds while the lock was kept for it.
// One bulk retrieve (corDB: one read lock; mongoc: one {_id: {$in: [...]}} query instead of N round trips)
// where the store has it, one retrieve per entity where it has not.
//
bool dbEntitiesRetrieve(Tenant* tenantP, const char** idV, int n, CorNode** entityV, int* resultV)
{
  memset(entityV, 0, sizeof(CorNode*) * n);

  if ((db.entityBulkRetrieve != NULL) && (n > 1))
  {
    CorNode* fragmentsP = corTreeArray(corRest.kallocP, NULL);

    for (int i = 0; i < n; i++)
    {
      CorNode* fragP = corTreeObject(corRest.kallocP, NULL);

      corTreeChildAdd(fragP, corTreeString(corRest.kallocP, "id", idV[i]));
      corTreeChildAdd(fragmentsP, fragP);
    }

    int r = db.entityBulkRetrieve(tenantP, fragmentsP, entityV);

    for (int i = 0; i < n; i++)
    {
      if (r != DB_OK)
      {
        entityV[i] = NULL;
        resultV[i] = DB_ERR;
      }
      else
        resultV[i] = (entityV[i] != NULL) ? DB_OK : DB_NOT_FOUND;
    }

    return true;
  }

  if (db.entityRetrieve == NULL)
    return false;

  for (int i = 0; i < n; i++)
  {
    resultV[i] = db.entityRetrieve(tenantP, idV[i], &entityV[i]);

    if (resultV[i] != DB_OK)
      entityV[i] = NULL;
  }

  return true;
}
