#ifndef MONGOC_MONGOCIDTABLE_H_
#define MONGOC_MONGOCIDTABLE_H_

//
// FILE            mongocIdTable.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2027 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool

#include "corHash/corHash.h"                             // CorHashTable, corHashItemLookup
#include "corTree/CorNode.h"                             // CorNode



// -----------------------------------------------------------------------------
//
// MongocIdEntry - where in a batch an Entity id is; what corHashItemLookup(<the table>, <id>) gives
//
typedef struct MongocIdEntry
{
  const char*            id;
  int                    ix;
  struct MongocIdEntry*  nextP;                          // the same id again, later in the batch
} MongocIdEntry;



// -----------------------------------------------------------------------------
//
// mongocIdTable - the ids of a batch (NULL: none at that index), each with its index; in the request's memory
//
// The documents of a batch come back in any order, and a batch is as long as the client made it: each document's place
// in it is looked up, not searched for. *duplicatesP (may be NULL): is any id there twice? NULL: out of memory.
//
extern CorHashTable* mongocIdTable(const char** idV, int n, bool* duplicatesP);



// -----------------------------------------------------------------------------
//
// mongocBatchVectors - the n Entities of a batch and their ids (NULL: one without), by index; false: out of memory
//
extern bool mongocBatchVectors(CorNode* arrayP, int n, CorNode*** entityVP, const char*** idVP);

#endif  // MONGOC_MONGOCIDTABLE_H_
