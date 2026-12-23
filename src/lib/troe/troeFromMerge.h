#ifndef TROE_TROEFROMMERGE_H_
#define TROE_TROEFROMMERGE_H_

//
// FILE            troeFromMerge.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Helper: walk an LdMergeReport's "changes" array and defer one
// TroeEvent per top-level attribute change. Maps the report's
// "attributeCreated"/"attributeModified"/"attributeDeleted" reasons
// to TroeOpAttrCreated/Modified/Deleted respectively.
//
// Allocates each TroeEvent from corRest.kalloc; lifetime is until the
// post-response dispatch.
//

#include <stdint.h>                                       // uint64_t

#include "corTree/CorNode.h"                              // CorNode
#include "corNgsild/ldEntityMerge.h"                       // LdMergeReport
#include "db/Tenant.h"                                    // Tenant


extern void troeDeferAttrEventsFromMerge(Tenant*         tenantP,
                                         const char*     entityId,
                                         const char*     entityType,
                                         CorNode*        mergedEntity,
                                         LdMergeReport*  reportP,
                                         uint64_t        modifiedAtNs);




// -----------------------------------------------------------------------------
//
// troeDeferRemovedByReplace - a deletion event for every instance a Replace removed
//
// A Replace Entity writes the Attributes of its body - each has its row from
// the caller - and removes whatever else the entity had: a whole Attribute,
// or instances of one it kept. Those are deletions (§ 5.3.2.5: an instance
// with value urn:ngsi-ld:null and deletedAt), one per instance, each naming
// its datasetId. Both entities dataset-keyed (DB model).
//
extern void troeDeferRemovedByReplace(Tenant*      tenantP,
                                      const char*  entityId,
                                      const char*  entityType,
                                      CorNode*     oldEntity,
                                      CorNode*     newEntity,
                                      uint64_t     modifiedAtNs);

// -----------------------------------------------------------------------------
//
// troeDeferMembersReplaced - the history of the Scope and of expiresAt for a Replace that took the entity from
// oldEntity to newEntity
//
// A Replace's change report has no entity members, so the Scope or expiresAt it set, changed or removed is no event
// of it: a new or changed one is an instance (troeScopeSnapshot, troeExpiresAtSnapshot), a removed one a deletion
// (value urn:ngsi-ld:null), the same as a merge makes of it. An unchanged one: nothing.
//
extern void troeDeferMembersReplaced(Tenant*      tenantP,
                                     const char*  entityId,
                                     const char*  entityType,
                                     CorNode*     oldEntity,
                                     CorNode*     newEntity,
                                     uint64_t     modifiedAtNs);

// -----------------------------------------------------------------------------
//
// troeScopeSnapshot - the Scope as its temporal evolution records it, an attribute snapshot (DB model, the instance
// under "@none") of a Property (TS 104-175 § 5.3.2.5) whose value is the Scope (a string or an array), its observedAt
// a copy of the write's time, atNs ("should be set as a copy of the modifiedAt"). NULL: scopeP is no Scope.
//
extern CorNode* troeScopeSnapshot(CorNode* scopeP, uint64_t atNs);

// -----------------------------------------------------------------------------
//
// troeExpiresAtSnapshot - the entity's expiresAt as its history records it: an attribute snapshot (DB model, the
// instance under "@none") named expiresAtHistory, of a Property whose value is the DateTime (an ISO string), its
// observedAt a copy of the write's time, atNs - as the Scope's (the instances keep their time on the default axis).
// expiresAtP: the DB model's epoch nanoseconds, or a string (urn:ngsi-ld:null for a deletion). NULL: neither.
//
// expiresAt is no system attribute (it is the user's), and in a temporal entity it stays the spec's DateTime string
// (TS 104-175 § 5.2.4): its history is a member of its own, expiresAtHistory.
//
extern CorNode* troeExpiresAtSnapshot(CorNode* expiresAtP, uint64_t atNs);



#endif  // TROE_TROEFROMMERGE_H_
