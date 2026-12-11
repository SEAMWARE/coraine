//
// FILE            subscriptionPickOmit.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The values of notification.pick and notification.omit are attribute names, as those of notification.attributes
// are: stored expanded, returned compacted with the request's @context. JSON-LD does not do it for them (the core
// @context gives attributes "@type": "@vocab", pick and omit not), so it is done here, as for q (subscriptionQExpand).
//
#include <stddef.h>                                  // NULL
#include <string.h>                                  // strcmp

#include "corRest/CorRestState.h"                    // corRest
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJsonld/corLdExpand.h"                   // corLdExpand, corLdAlreadyExpanded
#include "corJsonld/corLdCompact.h"                  // corLdCompact

#include "corNgsild/CorNgsild.h"                     // corNgsild

#include "serviceRoutines/subscriptionPickOmit.h"    // Own interface



// -----------------------------------------------------------------------------
//
// isKeyword - id, type and scope: no attribute, as they are
//
static bool isKeyword(const char* name)
{
  return (strcmp(name, "id") == 0) || (strcmp(name, "type") == 0) || (strcmp(name, "scope") == 0);
}



// -----------------------------------------------------------------------------
//
// subscriptionPickOmitConvert -
//
void subscriptionPickOmitConvert(CorNode* subP, bool expand)
{
  CorNode* notifP = corTreeLookup(subP, "notification");

  if ((notifP == NULL) || (notifP->type != CorObject))
    return;

  const char* memberV[] = { "pick", "omit" };

  for (int mix = 0; mix < 2; mix++)
  {
    CorNode* listP = corTreeLookup(notifP, memberV[mix]);

    if ((listP == NULL) || (listP->type != CorArray))
      continue;

    for (CorNode* nameP = listP->value.head; nameP != NULL; nameP = nameP->next)
    {
      if ((nameP->type != CorString) || isKeyword(nameP->value.s))
        continue;

      if (expand == true)
      {
        if (corLdAlreadyExpanded(nameP->value.s) == false)
        {
          char* longName = corLdExpand(corNgsild.contextP, nameP->value.s, &corRest.kalloc, NULL, NULL);

          if (longName != NULL)
            nameP->value.s = longName;
        }
      }
      else
      {
        const char* shortName = corLdCompact(corNgsild.contextP, nameP->value.s, &corRest.kalloc);

        if (shortName != NULL)
          nameP->value.s = (char*) shortName;
      }
    }
  }
}
