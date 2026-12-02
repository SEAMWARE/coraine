//
// FILE            mongocLog.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <mongoc/mongoc.h>                                // mongoc_log_set_handler, mongoc_log_level_t

#include "corLog/corLog.h"                                // COR_E, COR_W

#include "shared/mongocLog.h"                             // Own interface



// -----------------------------------------------------------------------------
//
// mongocLogHandler -
//
static void mongocLogHandler(mongoc_log_level_t level, const char* domain, const char* message, void* userData)
{
  (void) userData;

  switch (level)
  {
  case MONGOC_LOG_LEVEL_ERROR:
  case MONGOC_LOG_LEVEL_CRITICAL:
    COR_E("libmongoc %s: %s", domain, message);
    break;

  case MONGOC_LOG_LEVEL_WARNING:
    COR_W("libmongoc %s: %s", domain, message);
    break;

  default:
    break;
  }
}



// -----------------------------------------------------------------------------
//
// mongocLogInit -
//
void mongocLogInit(void)
{
  mongoc_log_set_handler(mongocLogHandler, NULL);
}
