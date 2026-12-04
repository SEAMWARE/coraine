#ifndef SHARED_MONGOCSERVERVERSION_H_
#define SHARED_MONGOCSERVERVERSION_H_

//
// FILE            mongocServerVersion.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The MongoDB server's version, read at start by both mongoc plugins (the current state, the history), and the
// warning for a version with known trouble.
//
#include <stdbool.h>                                       // bool

#include <mongoc/mongoc.h>                                 // mongoc_client_t, bson_error_t



// -----------------------------------------------------------------------------
//
// mongocServerVersionRead - the server's version (the buildinfo command's "version") into buf; false: not read
// (*errorP says why)
//
extern bool mongocServerVersionRead(mongoc_client_t* clientP, char* buf, int bufLen, bson_error_t* errorP);



// -----------------------------------------------------------------------------
//
// mongocServerVersionLog - the server's version as an I line, and a W line for a version with known trouble:
// MongoDB 8.0, on a Linux kernel 6.19 or newer (doc/installation.md, "MongoDB server"). who: the plugin, as its
// log lines name it ("mongoc", "mongoc TRoE")
//
extern void mongocServerVersionLog(const char* who, const char* version);

#endif  // SHARED_MONGOCSERVERVERSION_H_
