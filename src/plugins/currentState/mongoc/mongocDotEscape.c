//
// FILE            mongocDotEscape.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool
#include <stdlib.h>                                      // realloc
#include <string.h>                                      // strchr, strlen

#include "corBase/corMemory.h"                           // corRealloc
#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/corAllocStrdup.h"                     // corAllocStrdup
#include "corRest/CorRestState.h"                        // corRest

#include "currentState/mongoc/mongocDotEscape.h"         // Own interface



// -----------------------------------------------------------------------------
//
// mongocEscapeDotsInKey - replace '.' with fullwidth period U+FF0E (3 bytes: EF BC 8E)
//
// Returns the original key if no dots, else the escaped key - whole, however long - valid until the next call in the
// thread (or until the end of the request).
//
const char* mongocEscapeDotsInKey(const char* key)
{
  if (key == NULL || strchr(key, '.') == NULL)
    return key;

  //
  // Three bytes for a dot: a key of n bytes needs 3n + 1 at the most - 3n + 4 is asked for, so that both buffers stop
  // the same way: a character is written while 4 bytes are left (a dot's 3 and the NUL). Short keys - nearly all - in the thread's own
  // buffer; a longer one in the request's allocator, or, outside a request, in a buffer of the thread's that grows.
  // Never cut: a cut key names another field - a wrong attribute written, a wrong path queried.
  //
  static __thread char  buf[1024];
  static __thread char* bigP    = NULL;
  static __thread int   bigSize = 0;
  int                   need    = 3 * (int) strlen(key) + 4;
  char*                 outP    = buf;

  if (need > (int) sizeof(buf))
  {
    outP = (corRest.kallocP != NULL) ? (char*) corAlloc(corRest.kallocP, need) : NULL;

    if (outP == NULL)
    {
      if (need > bigSize)
      {
        char* newP = (char*) corRealloc(bigP, need);

        if (newP != NULL)
        {
          bigP    = newP;
          bigSize = need;
        }
      }

      outP = (need <= bigSize) ? bigP : buf;          // no memory at all: the short buffer, the key cut - as it always was
    }
  }

  char* out    = outP;
  char* outEnd = outP + ((outP == buf) ? (int) sizeof(buf) : need) - 4;   // the last place a character may start

  for (const char* p = key; (*p != '\0') && (out <= outEnd); ++p)
  {
    if (*p == '.')
    {
      *out++ = (char) 0xEF;
      *out++ = (char) 0xBC;
      *out++ = (char) 0x8E;
    }
    else
    {
      *out++ = *p;
    }
  }

  *out = '\0';
  return outP;
}



// -----------------------------------------------------------------------------
//
// mongocUnescapeDotsInKey - replace fullwidth period U+FF0E back to '.'
//
// Returns the original key if no fullwidth periods, or a kaP-allocated copy.
//
const char* mongocUnescapeDotsInKey(CorAlloc* kaP, const char* key)
{
  // Quick scan for the 0xEF byte that starts U+FF0E
  bool hasEscaped = false;

  for (const char* p = key; *p != '\0'; ++p)
  {
    if ((unsigned char) p[0] == 0xEF &&
        (unsigned char) p[1] == 0xBC &&
        (unsigned char) p[2] == 0x8E)
    {
      hasEscaped = true;
      break;
    }
  }

  if (!hasEscaped)
    return key;

  char* buf = corAllocStrdup(kaP, key);
  char* out = buf;

  for (const char* p = key; *p != '\0'; )
  {
    if ((unsigned char) p[0] == 0xEF &&
        (unsigned char) p[1] == 0xBC &&
        (unsigned char) p[2] == 0x8E)
    {
      *out++ = '.';
      p += 3;
    }
    else
    {
      *out++ = *p++;
    }
  }

  *out = '\0';
  return buf;
}
