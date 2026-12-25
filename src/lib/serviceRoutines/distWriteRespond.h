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



#endif  // DIST_WRITE_RESPOND_H_
