#ifndef DIST_WRITE_RESPOND_H_
#define DIST_WRITE_RESPOND_H_

//
// FILE            distWriteRespond.h
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The answer of a distributed write of ONE entity (PATCH/PUT/DELETE /entities/{id}) or of one of its attributes
// (PATCH/PUT/DELETE /entities/{id}/attrs/{attrId}) when a Context Source failed - the failures gathered as
// EntityErrors (ldDistOpBatchErrorAdd), at least one. And the "not found"s of a distributed batch write.
//
#include <stdbool.h>                                  // bool

#include "corTree/CorNode.h"                          // CorNode

#include "corNgsild/LdRegCache.h"                     // LdRegCacheItem



// -----------------------------------------------------------------------------
//
// distWriteSingleSourceError - the error of the ONE source holding it all, as the answer; false: not that case
//
// TS 104 176 clause 6.3.5: "In the case of an exclusive or redirect registration, where all of the data is held
// outside of the Context Broker and held in a single registered source, the following errors shall be returned"
// - nothing succeeded, one exclusive/redirect source, nothing inclusive, and that source failed: a ProblemDetails,
// 504 when it did not answer in time, 502 when it failed otherwise, 409 when the registration does not support the
// operation. Not a BatchOperationResult or an UpdateResult: those are the bodies of a 207 only.
//
extern bool distWriteSingleSourceError(bool anySucceeded, CorNode* errorsArrayP, bool singleAuthoritative,
                                       int forwardFailCount, bool forwardTimedOut);



// -----------------------------------------------------------------------------
//
// attrWriteRespond - a write of ONE attribute: the single source's error, or 207 with an UpdateResult
//
// The UpdateResult (TS 104 175 clause 5.2.6.8.4; TS 104 176 tables 7.5.3.2, 7.5.3.3, 7.5.3.4) - not the
// BatchOperationResult of /entities/{id}: updated[] holds the attribute when a write of it succeeded anywhere,
// notUpdated[] one NotUpdatedDetails per failure.
//
extern void attrWriteRespond(const char* attrName, bool anySucceeded, CorNode* errorsArrayP,
                             bool singleAuthoritative, int forwardFailCount, bool forwardTimedOut);



// -----------------------------------------------------------------------------
//
// entityWriteRespond - a write of ONE entity: the single source's error, or 207 with a BatchOperationResult
//
extern void entityWriteRespond(const char* entityId, bool anySucceeded, CorNode* errorsArrayP,
                               bool singleAuthoritative, int forwardFailCount, bool forwardTimedOut);

// -----------------------------------------------------------------------------
//
// distWriteBatchNotFoundPrune - a batch write's 404s, once every result (local and the sources') is in
//
// An entity is "not found" only where nobody has it: a 404 of an entity under success[] (written locally or by a
// Context Source) is dropped, and of an entity found nowhere one 404 stays - the first, of the broker or of a
// source. Every other error stays.
//
extern void distWriteBatchNotFoundPrune(CorNode* errorsArrayP, CorNode* successArrayP);




// -----------------------------------------------------------------------------
//
// DistWriteJoin - how distWriteBatchEntityJoin joins the fragments of one Entity: the later Attribute replaces the
// earlier one (Update Attributes), the first one stays (Append Attributes with noOverwrite), an Attribute named twice
// keeps the earlier one's members the later one lacks (Merge Entity), or the last fragment alone (Replace Entity)
//
typedef enum DistWriteJoin
{
  DistWriteJoinLaterWins,
  DistWriteJoinFirstWins,
  DistWriteJoinMerge,
  DistWriteJoinLastOnly
} DistWriteJoin;



// -----------------------------------------------------------------------------
//
// distWriteTreeRender - a tree as JSON text, in the request's allocator
//
extern char* distWriteTreeRender(CorNode* treeP);



// -----------------------------------------------------------------------------
//
// distWriteBatchEntityJoin - the Entity idV[first] as a batch write forwards it to a CSR without the batch operation
// (TS 104-175 § 10.3.x.4 "Otherwise, if the ... operation is supported by CSR"), as a tree
//
// Every fragment the CSR got for that Entity (fragV[first..count-1] with its id), in batch order, joined by join into
// ONE Entity - one request per Entity, as the requests of one fan-out have no order among them. Compacted against the
// forward context, as the batch bodies are; "@context" leaves, "id" stays. The fragments are emptied.
//
extern CorNode* distWriteBatchEntityJoin(LdRegCacheItem* csr, CorNode** fragV, const char** idV, int count, int first, DistWriteJoin join);



// -----------------------------------------------------------------------------
//
// distWriteBatchEntityBody - distWriteBatchEntityJoin's Entity as the body of a request with the id in its URL
// (Update Attributes, Append Attributes, Merge Entity): "id" leaves too
//
extern char* distWriteBatchEntityBody(LdRegCacheItem* csr, CorNode** fragV, const char** idV, int count, int first, DistWriteJoin join);



// -----------------------------------------------------------------------------
//
// distWriteEntityRender - the body of a Create Entity a batch write forwards for one Entity (fragment): compacted
// against the forward context, as the batch bodies are, "@context" removed (the forward carries it in the Link header)
//
extern char* distWriteEntityRender(LdRegCacheItem* csr, CorNode* entityP);



// -----------------------------------------------------------------------------
//
// distWriteBatchEntityResult - the outcome of one single-Entity request of a batch write, in its success/errors
//
// 2xx with no UpdateResult = *okP true. A 207 UpdateResult: *okP when anything was updated, and the notUpdated
// Attributes are an error beside it (400 BadRequestData, title notUpdatedTitle). Anything else is an error of the
// Entity, with the source's own problem details when it sent them (a 404 included: distWriteBatchNotFoundPrune
// drops it where somebody else has the Entity).
//
extern void distWriteBatchEntityResult(int status, CorNode* respTreeP, const char* errorDetail, const char* csrRegId,
                                       CorNode* errorsP, const char* entityId, const char* notUpdatedTitle, bool* okP);



#endif  // DIST_WRITE_RESPOND_H_
