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
// troeDeferScopeReplaced - the Scope's history for a Replace that took the entity from oldEntity to newEntity
//
// A Replace's change report has no entity members, so the Scope it set, changed or removed is no event of it: a new
// or changed Scope is an instance (troeScopeSnapshot), a removed one a deletion (value urn:ngsi-ld:null), the same
// as a merge makes of it. An unchanged Scope: nothing.
//
extern void troeDeferScopeReplaced(Tenant*      tenantP,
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



#endif  // TROE_TROEFROMMERGE_H_
