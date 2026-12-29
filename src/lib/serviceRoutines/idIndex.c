//
// FILE            idIndex.c
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdint.h>                                      // uint32_t
#include <string.h>                                      // strcmp, memset

#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corRest/CorRestState.h"                        // corRest

#include "serviceRoutines/idIndex.h"                     // Own interface



// -----------------------------------------------------------------------------
//
// slotFind - the slot of id, or the free one where it goes. FNV-1a, linear probing; at most half of the slots are taken
//
static struct IdIndexSlot* slotFind(const IdIndex* indexP, const char* id, uint32_t* hashP)
{
  uint32_t hash = 2166136261u;

  for (const unsigned char* sP = (const unsigned char*) id; *sP != 0; sP++)
    hash = (hash ^ *sP) * 16777619u;

  *hashP = hash;

  uint32_t slot = hash & indexP->mask;
  while ((indexP->slotV[slot].id != NULL) && ((indexP->slotV[slot].hash != hash) || (strcmp(indexP->slotV[slot].id, id) != 0)))
    slot = (slot + 1) & indexP->mask;

  return &indexP->slotV[slot];
}



// -----------------------------------------------------------------------------
//
// idIndexInit -
//
void idIndexInit(IdIndex* indexP, int ids)
{
  uint32_t slots = 8;

  while (slots < 2 * (uint32_t) ids)
    slots *= 2;

  indexP->mask  = slots - 1;
  indexP->slotV = (struct IdIndexSlot*) corAlloc(&corRest.kalloc, slots * sizeof(struct IdIndexSlot));
  memset(indexP->slotV, 0, slots * sizeof(struct IdIndexSlot));
}



// -----------------------------------------------------------------------------
//
// idIndexAdd -
//
int idIndexAdd(IdIndex* indexP, const char* id, int ix)
{
  uint32_t            hash;
  struct IdIndexSlot* slotP = slotFind(indexP, id, &hash);

  if (slotP->id == NULL)
  {
    slotP->id   = id;
    slotP->hash = hash;
    slotP->ix   = ix;
  }

  return slotP->ix;
}



// -----------------------------------------------------------------------------
//
// idIndexLookup -
//
int idIndexLookup(const IdIndex* indexP, const char* id)
{
  uint32_t            hash;
  struct IdIndexSlot* slotP = slotFind(indexP, id, &hash);

  return (slotP->id == NULL)? -1 : slotP->ix;
}
