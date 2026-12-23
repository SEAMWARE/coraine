#ifndef TROE_TROEPROJECTIONMEMBERS_H_
#define TROE_TROEPROJECTIONMEMBERS_H_
//
// FILE            troeProjectionMembers.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//



// -----------------------------------------------------------------------------
//
// troeProjectionMembers - pick and omit of a temporal entity's own member expiresAtHistory
//
// The history of the entity's expiresAt (troeExpiresAtSnapshot) is kept under the bare name expiresAtHistory - no
// @context term, so a name in pick or omit, expanded with the request's @context (ldExpandParams), never matches it.
// A pick or omit that names it (its expansion with the request's @context) gets the bare name as well - a user's
// attribute of that name stays picked/omitted. Temporal routes only: no other answer has the member.
//
extern void troeProjectionMembers(void);

#endif  // TROE_TROEPROJECTIONMEMBERS_H_
