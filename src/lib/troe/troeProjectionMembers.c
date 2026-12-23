//
// FILE            troeProjectionMembers.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdbool.h>                                  // bool
#include <stddef.h>                                   // NULL
#include <string.h>                                   // strcmp

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corJsonld/corLdExpand.h"                    // corLdExpand

#include "corRest/CorRestState.h"                     // corRest
#include "corNgsild/CorNgsild.h"                      // corNgsild

#include "troe/troeProjectionMembers.h"               // Own interface



// -----------------------------------------------------------------------------
//
// withBareName - nameV, with "expiresAtHistory" added when it holds expanded (the name expanded) and not the bare
// name already
//
static char** withBareName(char** nameV, const char* expanded)
{
  if ((nameV == NULL) || (expanded == NULL))
    return nameV;

  int  n     = 0;
  bool named = false;

  for (; nameV[n] != NULL; n++)
  {
    if (strcmp(nameV[n], "expiresAtHistory") == 0)
      return nameV;
    if (strcmp(nameV[n], expanded) == 0)
      named = true;
  }

  if (named == false)
    return nameV;

  char** newV = (char**) corAlloc(corRest.kallocP, (n + 2) * sizeof(char*));

  if (newV == NULL)
    return nameV;

  memcpy(newV, nameV, n * sizeof(char*));
  newV[n]     = (char*) "expiresAtHistory";
  newV[n + 1] = NULL;

  return newV;
}



// -----------------------------------------------------------------------------
//
// troeProjectionMembers -
//
void troeProjectionMembers(void)
{
  if ((corNgsild.pickV == NULL) && (corNgsild.omitV == NULL))
    return;

  const char* expanded = corLdExpand(corNgsild.contextP, "expiresAtHistory", corRest.kallocP, NULL, NULL);

  corNgsild.pickV = withBareName(corNgsild.pickV, expanded);
  corNgsild.omitV = withBareName(corNgsild.omitV, expanded);
}
