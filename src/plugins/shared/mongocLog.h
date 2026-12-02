#ifndef SHARED_MONGOCLOG_H_
#define SHARED_MONGOCLOG_H_

//
// FILE            mongocLog.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//



// -----------------------------------------------------------------------------
//
// mongocLogInit - the MongoDB C driver's log through the broker's: its errors and warnings as the broker's
// E and W lines, the rest (message, info, debug, trace) dropped
//
// The driver's own handler writes every level but trace to stderr - a server that cannot be reached at
// start printed its monitor's DEBUG lines after the broker's exit line. Both mongoc plugins (the current
// state, the history) install it; the driver has one handler, and theirs are the same.
//
extern void mongocLogInit(void);

#endif  // SHARED_MONGOCLOG_H_
