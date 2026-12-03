#ifndef TEMPORAL_MONGOC_TROEMONGOCDOC_H_
#define TEMPORAL_MONGOC_TROEMONGOCDOC_H_

//
// FILE            troeMongocDoc.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// An attribute instance as a document of the time-series collection, and back:
//
//   {
//     t:    Date       the instance's modifiedAt (the timeField - milliseconds)
//     meta: { e, a }   the entity id, the attribute name (expanded) - the series
//     i:    string     instanceId
//     d:    string     datasetId - not there for the default instance
//     k:    int        the attribute's kind (LdAttrType)
//     op:   string     created | modified | replaced | deleted
//     c:    int64      createdAt, ns
//     m:    int64      modifiedAt, ns (t, to the nanosecond)
//     o:    int64      observedAt, ns - not there when the instance has none
//     v:    any        the value - not there for a deletion (or a null)
//     s:    object     the sub-attributes - not there when it has none
//   }
//
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // int64_t
#include <bson/bson.h>                                    // bson_t

#include "corAlloc/CorAlloc.h"                            // CorAlloc
#include "corTree/CorNode.h"                              // CorNode



// -----------------------------------------------------------------------------
//
// TroeMongocInst - one attribute instance, as written and as read
//
typedef struct TroeMongocInst
{
  const char*  entityId;
  const char*  attrName;
  const char*  instanceId;
  const char*  datasetId;         // NULL: the default instance
  int          kind;              // LdAttrType
  const char*  op;                // created | modified | replaced | deleted
  int64_t      createdAtNs;
  int64_t      modifiedAtNs;
  int64_t      observedAtNs;      // 0: none
  CorNode*     valueP;            // NULL: none
  CorNode*     subAttrsP;         // an object of the sub-attributes; NULL: none
  int          bytes;             // read: the document's size
  int          ix;                // read: the order it was read in
} TroeMongocInst;



// -----------------------------------------------------------------------------
//
// troeMongocInstFromNode - an instance of an attribute (as the broker holds it, or as the temporal API
// gives it) into *iP: its kind, value, observedAt, sub-attributes and the instanceId it carries
//
// The members of instP are read, never moved: it belongs to the caller.
//
extern void troeMongocInstFromNode(CorNode* instP, TroeMongocInst* iP);



// -----------------------------------------------------------------------------
//
// troeMongocInstToDoc - *iP as its document (bson_init'ed here), t by the tenant's layout (troeMongocTime)
//
extern void troeMongocInstToDoc(const TroeMongocInst* iP, bson_t* docP, bool tObserved);

// -----------------------------------------------------------------------------
//
// troeMongocTime - the time t holds for *iP: in layout 2 (tObserved) its observedAt, its modifiedAt when it has
// none or is a deletion - the timepoint's observedAt axis (troeMongocTimepoint.c's instanceTime); in layout 1
// its modifiedAt. In ns.
//
extern int64_t troeMongocTime(const TroeMongocInst* iP, bool tObserved);



// -----------------------------------------------------------------------------
//
// troeMongocInstFromDoc - a document read back; false: not an instance document
//
extern bool troeMongocInstFromDoc(CorAlloc* kaP, const bson_t* docP, TroeMongocInst* iP);



// -----------------------------------------------------------------------------
//
// troeMongocOpDeleted - the instance is a deletion (a tombstone)
//
extern bool troeMongocOpDeleted(const TroeMongocInst* iP);



// -----------------------------------------------------------------------------
//
// troeMongocInstanceIdNew - a new instanceId, "urn:ngsi-ld:Instance:<UUID v7>": unique across brokers writing
// one history database, and across restarts; its time (the first 48 bits) is the instance's t in ms
// (troeMongocTime), so an instance looked up by its id is found through the index (troeMongocInstanceIdTime)
//
extern const char* troeMongocInstanceIdNew(CorAlloc* kaP, int64_t tMs);

// -----------------------------------------------------------------------------
//
// troeMongocInstanceIdTime - the time in ms of an instanceId troeMongocInstanceIdNew made; -1 for any other id
// (an imported one, a UUID v4 of a history written before). The instance's t is that time unless a modify
// changed it since.
//
extern int64_t troeMongocInstanceIdTime(const char* instanceId);

// -----------------------------------------------------------------------------
//
// troeMongocInstToDbModel - *iP as the store holds an instance (the DB model: its type, its value under
// "value" - none for a deletion - observedAt, createdAt, modifiedAt in ns, its sub-attributes), named by its
// datasetId ("@none": the default instance). Cloned into kaP: *iP's nodes are left as they are.
//
extern CorNode* troeMongocInstToDbModel(TroeMongocInst* iP, CorAlloc* kaP);

// -----------------------------------------------------------------------------
//
// troeMongocTimeRangeAppend - a range on t, the timeField, from a range on m (modifiedAt in ns): t is m in ms
// (troeMongocInstToDoc), so loNs <= m <= hiNs keeps t in [loNs / 1e6, hiNs / 1e6] - the e_a_t index then
// bounds the read to the window, where a range on m alone reads every bucket of the series. Both inclusive,
// 0: no bound. Beside the range on m, never instead of it: t is m truncated.
//
extern void troeMongocTimeRangeAppend(bson_t* filterP, int64_t loNs, int64_t hiNs);



#endif  // TEMPORAL_MONGOC_TROEMONGOCDOC_H_
