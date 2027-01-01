//
// FILE            mongocIdTable.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2027 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool
#include <string.h>                                      // strcmp

#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corHash/corHash.h"                             // CorHashTable, corHashTableCreate, corHashItemAdd, corHashItemLookup
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corRest/CorRestState.h"                        // corRest (kalloc)

#include "currentState/mongoc/mongocIdTable.h"           // Own interface



// -----------------------------------------------------------------------------
//
// idHash, idCompare - the table's functions
//
static unsigned int idHash(const char* name)
{
  unsigned int h = 5381;

  while (*name != 0)
    h = (h * 33) ^ (unsigned char) *name++;

  return h;
}

static int idCompare(const char* name, void* itemP)
{
  return strcmp(name, ((MongocIdEntry*) itemP)->id);
}



// -----------------------------------------------------------------------------
//
// mongocIdTable -
//
CorHashTable* mongocIdTable(const char** idV, int n, bool* duplicatesP)
{
  CorHashTable*  tableP = corHashTableCreate(&corRest.kalloc, idHash, idCompare, n + 1);
  MongocIdEntry* entryV = (MongocIdEntry*) corAlloc(&corRest.kalloc, (n + 1) * sizeof(MongocIdEntry));

  if ((tableP == NULL) || (entryV == NULL))
    return NULL;

  if (duplicatesP != NULL)
    *duplicatesP = false;

  for (int ix = 0; ix < n; ix++)
  {
    if (idV[ix] == NULL)
      continue;

    MongocIdEntry* entryP = &entryV[ix];
    MongocIdEntry* firstP = (MongocIdEntry*) corHashItemLookup(tableP, idV[ix]);

    entryP->id    = idV[ix];
    entryP->ix    = ix;
    entryP->nextP = NULL;

    if (firstP != NULL)
    {
      entryP->nextP = firstP->nextP;
      firstP->nextP = entryP;

      if (duplicatesP != NULL)
        *duplicatesP = true;
    }
    else if (corHashItemAdd(tableP, entryP->id, entryP) != 0)
      return NULL;
  }

  return tableP;
}



// -----------------------------------------------------------------------------
//
// mongocBatchVectors -
//
bool mongocBatchVectors(CorNode* arrayP, int n, CorNode*** entityVP, const char*** idVP)
{
  CorNode**    entityV = (CorNode**)    corAlloc(&corRest.kalloc, (n + 1) * sizeof(CorNode*));
  const char** idV     = (const char**) corAlloc(&corRest.kalloc, (n + 1) * sizeof(char*));

  if ((entityV == NULL) || (idV == NULL))
    return false;

  int ix = 0;

  for (CorNode* entityP = arrayP->value.head; (entityP != NULL) && (ix < n); entityP = entityP->next, ix++)
  {
    CorNode* idP = corTreeLookup(entityP, "id");

    entityV[ix] = entityP;
    idV[ix]     = ((idP != NULL) && (idP->type == CorString)) ? idP->value.s : NULL;
  }

  *entityVP = entityV;
  *idVP     = idV;

  return true;
}
