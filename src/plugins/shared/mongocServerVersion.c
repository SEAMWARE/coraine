//
// FILE            mongocServerVersion.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                       // bool
#include <string.h>                                        // strncmp, memcpy

#include <mongoc/mongoc.h>                                 // mongoc_client_command_simple, bson_*

#include "corLog/corLog.h"                                 // COR_I, COR_W

#include "shared/mongocServerVersion.h"                    // Own interface



// -----------------------------------------------------------------------------
//
// mongocServerVersionRead - see mongocServerVersion.h
//
bool mongocServerVersionRead(mongoc_client_t* clientP, char* buf, int bufLen, bson_error_t* errorP)
{
  bson_t command;
  bson_t reply;

  bson_init(&command);
  BSON_APPEND_INT32(&command, "buildinfo", 1);

  bool ok = mongoc_client_command_simple(clientP, "admin", &command, NULL, &reply, errorP);

  bson_destroy(&command);

  if (ok == true)
  {
    bson_iter_t it;

    ok = bson_iter_init_find(&it, &reply, "version") && BSON_ITER_HOLDS_UTF8(&it);

    if (ok == true)
    {
      uint32_t    len = 0;
      const char* v   = bson_iter_utf8(&it, &len);

      if ((int) len >= bufLen)
        len = bufLen - 1;

      memcpy(buf, v, len);
      buf[len] = 0;
    }
    else
      bson_set_error(errorP, 0, 0, "buildinfo: no version in the reply");
  }

  bson_destroy(&reply);
  return ok;
}



// -----------------------------------------------------------------------------
//
// mongocServerVersionLog - see mongocServerVersion.h
//
// MongoDB 8.0 on a Linux kernel 6.19 or newer - MongoDB's SERVER-121912 (its allocator, tcmalloc, and the kernel's
// rseq), SERVER-125742, SERVER-136848: up to 8.0.20 it crashes about a minute after its start on 6.19 to 7.0.13;
// later releases check the kernel at start and refuse to, on kernels they take for unfixed - an Ubuntu kernel
// whose number reads 7.0.0 among them (8.0.32). A server that is up now can fail to start after its host's
// kernel is upgraded. 8.0.38 runs on Ubuntu's 7.0.0-43 (2026-12-04).
//
void mongocServerVersionLog(const char* who, const char* version)
{
  COR_I("%s: MongoDB server %s", who, version);

  if (strncmp(version, "8.0.", 4) != 0)
    return;

  COR_W("%s: the MongoDB server is %s - MongoDB 8.0 on a Linux kernel 6.19 or newer: up to 8.0.20 it crashes about a "
        "minute after its start, later 8.0 releases may refuse to start (MongoDB SERVER-121912, SERVER-136848) - see "
        "the installation guide, 'MongoDB server'", who, version);
}
