#ifndef DIST_WRITE_FRAGMENT_H_
#define DIST_WRITE_FRAGMENT_H_

//
// FILE            distWriteFragment.h
//
// Copyright 2027 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// What of a written Entity goes to a Context Source: the types and scopes its registrations are matched with, and the
// part of the Entity that a registration has.
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode

#include "corNgsild/LdRegCache.h"                     // LdRegCacheItem



// -----------------------------------------------------------------------------
//
// distWriteTypeV  - every type of the Entity, NULL-terminated; NULL: it says none - a registration's type is then not looked at
// distWriteScopeV - every scope of the Entity, NULL-terminated; NULL: it has none
//
extern char** distWriteTypeV(CorNode* entityP);
extern char** distWriteScopeV(CorNode* entityP);



// -----------------------------------------------------------------------------
//
// distWriteHasAttribute - has the Entity anything but its id, its type and members that start with '@'?
//
extern bool distWriteHasAttribute(CorNode* entityP);



// -----------------------------------------------------------------------------
//
// distWriteGeoCovers - is the Entity, to be created, inside the area(s) of the registration? true if it has none
//
extern bool distWriteGeoCovers(LdRegCacheItem* csr, CorNode* entityP);



// -----------------------------------------------------------------------------
//
// distWriteFragment - what of the Entity the registration has, as ONE Entity; NULL: nothing
//
// The Attributes of every part of its information[] that covers the Entity, together: two requests for the same Entity,
// each with a part, and the source refuses the second create, or replaces the first part by the second.
//
// bare:   the Entity CAME without Attributes (not: its Attributes have all gone to other registrations). A registration of
//         whole Entities has it all the same, and the fragment is the Entity as it came.
// detach: the Attributes are moved out of entityP, not copied.
//
extern CorNode* distWriteFragment(CorNode* entityP, LdRegCacheItem* csr, const char* entityId, char** typeV, bool bare, bool detach);

#endif  // DIST_WRITE_FRAGMENT_H_
