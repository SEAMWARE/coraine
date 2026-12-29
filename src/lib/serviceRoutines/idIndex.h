#ifndef SRC_LIB_SERVICEROUTINES_IDINDEX_H_
#define SRC_LIB_SERVICEROUTINES_IDINDEX_H_

//
// FILE            idIndex.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdint.h>



// -----------------------------------------------------------------------------
//
// IdIndex - where in a batch is this Entity? From Entity id to its index in an array
//
// A batch looks each of its ids up a few times: in the array itself that is one strcmp per Entity before it, half a
// million of them for a batch of 1000.
//
typedef struct IdIndex
{
  struct IdIndexSlot
  {
    const char* id;       // NULL: free
    uint32_t    hash;
    int         ix;
  }*       slotV;
  uint32_t mask;          // slots - 1, a power of two minus one
} IdIndex;



// -----------------------------------------------------------------------------
//
// idIndexInit - an empty index for up to 'ids' ids, from the request's memory
//
extern void idIndexInit(IdIndex* indexP, int ids);



// -----------------------------------------------------------------------------
//
// idIndexAdd - id is at ix, unless it is there already: the index of the first one is what it returns
//
// The id is not copied.
//
extern int idIndexAdd(IdIndex* indexP, const char* id, int ix);



// -----------------------------------------------------------------------------
//
// idIndexLookup - the index id was added with, -1: it was not
//
extern int idIndexLookup(const IdIndex* indexP, const char* id);

#endif  // SRC_LIB_SERVICEROUTINES_IDINDEX_H_
