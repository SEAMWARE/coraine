#ifndef SRC_PLUGINS_CURRENTSTATE_MONGOC_MONGOCCOSTREAM_H_
#define SRC_PLUGINS_CURRENTSTATE_MONGOC_MONGOCCOSTREAM_H_

//
// FILE            mongocCoStream.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                 // bool

#include <mongoc/mongoc.h>                           // mongoc_client_pool_t, mongoc_uri_t



// -----------------------------------------------------------------------------
//
// mongocCoStreamInstall - the pool's connections through a stream that waits with corRestWaitFd (--dbCoroutines)
//
// Before the pool's first mongoc_client_pool_pop. false: not for this URI (TLS, a Unix socket).
//
extern bool mongocCoStreamInstall(mongoc_client_pool_t* poolP, const mongoc_uri_t* uriP);



// -----------------------------------------------------------------------------
//
// mongocClientPop - mongoc_client_pool_pop that, in a coroutine, waits for a free client without blocking the thread
//
extern mongoc_client_t* mongocClientPop(mongoc_client_pool_t* poolP);

#endif  // SRC_PLUGINS_CURRENTSTATE_MONGOC_MONGOCCOSTREAM_H_
