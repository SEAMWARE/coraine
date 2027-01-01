//
// FILE            timescaleEvent.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Write path for the timescale TRoE plugin. Walks the attrSnapshot to
// extract typed values into the v_text / v_number / v_bool / v_compound
// columns and the sub_attrs JSONB. The rows of an event list are rendered
// into one unit (timescaleUnit.h) and handed to the tenant's TRoE writers
// (timescaleWriter.h), which record the units of concurrent requests in
// shared transactions.
//

#include <stdbool.h>                                      // bool
#include <stddef.h>                                       // NULL
#include <stdio.h>                                        // snprintf
#include <string.h>                                       // strcmp
#include <time.h>                                         // gmtime_r, time_t
#include <libpq-fe.h>                                     // PG*

#include "corLog/corLog.h"                                // COR_E

#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeLookup.h"                        // corTreeLookup
#include "corTree/corTreeBuilder.h"                       // corTreeObject, corTreeChildAdd
#include "corTree/corTreeClone.h"                         // corTreeClone
#include "corJson/corJsonRender.h"                        // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                    // corJsonFastRenderSize
#include "corBase/corTimeIso.h"                          // corTimeIso
#include "corAlloc/corAlloc.h"                            // corAlloc
#include "corAlloc/corAllocStrdup.h"                      // corAllocStrdup
#include "corAlloc/CorAlloc.h"                            // CorAlloc

#include "corRest/CorRestState.h"                           // corRest
#include "corNgsild/LdAttrType.h"                          // LdAttr*
#include "corNgsild/ldAttrTypeDetect.h"                    // ldAttrTypeDetect
#include "corNgsild/ldTermId.h"                            // ldTermId, CorTerm*

#include "troe/TroeDriver.h"                              // TroeEvent, TroeOp*
#include "troe/troeFromMerge.h"                           // troeScopeSnapshot, troeExpiresAtSnapshot

#include "temporal/timescale/timescaleGlobals.h"          // timescaleConn
#include "temporal/timescale/timescalePool.h"             // timescaleConnGet, timescaleConnRelease
#include "temporal/timescale/timescaleUnit.h"             // TsUnit, tsBuf*, timescaleUnitsExec
#include "temporal/timescale/timescaleWriter.h"           // timescaleWriterSubmit, timescaleHistoryLost, TsWait
#include "temporal/timescale/timescaleEvent.h"            // Own interface



// -----------------------------------------------------------------------------
//
// opName - map TroeOp → SQL string for the op column.
//
static const char* opName(TroeOp op)
{
  switch (op)
  {
    case TroeOpEntityCreated:  return "created";
    case TroeOpEntityReplaced: return "replaced";
    case TroeOpEntityDeleted:  return "deleted";
    case TroeOpAttrCreated:    return "created";
    case TroeOpAttrModified:   return "modified";
    case TroeOpAttrReplaced:   return "replaced";
    case TroeOpAttrDeleted:    return "deleted";
  }
  return "unknown";
}



// -----------------------------------------------------------------------------
//
// timescaleNsToSqlTimestamp - epoch nanoseconds → "to_timestamp(<seconds>)"
// SQL fragment. Exposed so timescaleHistoryWrite can format the broker's
// request-start timestamp into UPDATE statements without duplicating the
// conversion. Truncated to the microsecond, as nsToSecs - a double through
// "%.6f" rounded it.
//
void timescaleNsToSqlTimestamp(uint64_t ns, char* buf, int bufSize)
{
  snprintf(buf, bufSize, "to_timestamp(%llu.%06llu)", (unsigned long long) (ns / 1000000000), (unsigned long long) ((ns % 1000000000) / 1000));
}




// -----------------------------------------------------------------------------
//
// AttrCols - column values extracted from one attribute snapshot.
//
// All `const char*` pointers — NULL means "DON'T BIND" (column stays
// NULL in SQL via DEFAULT). Strings live in corRest.kalloc, no free.
//
typedef struct
{
  int          kind;                // 0..8 — LdAttrType cast to int
  const char*  dsId;                // dataset_id ("" for default-instance)
  const char*  observedAtIso;       // ISO string passed straight to postgres
  const char*  v_text;
  const char*  v_number;
  const char*  v_bool;
  const char*  v_datetime;
  const char*  v_compound;          // JSONB text
  const char*  sub_attrs;           // JSONB text
} AttrCols;



// -----------------------------------------------------------------------------
//
// numberToText - render a number node as a decimal text string for v_number.
//
static const char* numberToText(CorNode* nP, CorAlloc* allocP)
{
  char buf[64];
  if (nP->type == CorInt)
    snprintf(buf, sizeof(buf), "%lld", (long long) nP->value.i);
  else
    snprintf(buf, sizeof(buf), "%.17g", nP->value.f);
  return corAllocStrdup(allocP, buf);
}



// -----------------------------------------------------------------------------
//
// renderJsonb - render a CorNode subtree as JSON text suitable for ::jsonb.
//
static const char* renderJsonb(CorNode* nP, CorAlloc* allocP)
{
  int   sz  = corJsonFastRenderSize(nP) + 1;
  char* buf = (char*) corAlloc(allocP, sz);
  corJsonFastRender(nP, buf);
  return buf;
}



// -----------------------------------------------------------------------------
//
// extractCols - walk an attr DB-format snapshot and fill the AttrCols.
//
// Snapshot shape (DB-model, post ldApiEntityToDbModel):
//   {
//     "@none":     { "type": "Property", "value": 42, "observedAt": "..." },
//     "urn:ds:1":  { ... }
//   }
//
// For v1 we only emit a row for the first dataset entry. Multi-instance
// expansion lands in a follow-up.
//
static void extractCols(CorNode* attrSnapshot, AttrCols* cP)
{
  memset(cP, 0, sizeof(*cP));
  cP->dsId = "";

  if (attrSnapshot == NULL || attrSnapshot->type != CorObject)
    return;

  // First child = first dataset instance.
  CorNode* instP = attrSnapshot->value.head;
  if (instP == NULL || instP->type != CorObject)
    return;

  if (instP->name != NULL && strcmp(instP->name, "@none") != 0)
    cP->dsId = instP->name;

  // Detect attr-kind. ldAttrTypeDetect inspects the explicit "type" string
  // and falls back to value-shape heuristics.
  cP->kind = (int) ldAttrTypeDetect(instP);

  // The value of an attribute may live under any of these keys depending on
  // its kind:
  //   Property / GeoProperty / VocabProperty / JsonProperty / ListProperty → "value"
  //   Relationship / ListRelationship                                       → "object"
  //   LanguageProperty                                                      → "languageMap"
  // (Note: after JSON-LD expansion via corLdExpandTree these stay as short
  //  names — they're core-context terms with the keep-short shortcut.)
  // ldApiEntityToDbModel normalises all of them to "value" before regular
  // POST /entities; the temporal POST path may feed us API-format directly,
  // so accept either form here.
  CorNode* valueP  = NULL;
  CorNode* observP = NULL;
  CorNode* subAttrs = corTreeObject(corRest.kallocP, NULL);

  // Read-only walk: nothing below re-homes a node out of instP (see the
  // sub-attribute branch), so the list stays whole. nextP is still captured up
  // front - it costs nothing and it is what keeps this loop correct if anyone
  // ever adds a step that does touch the list.
  CorNode* fP = instP->value.head;
  while (fP != NULL)
  {
    CorNode* nextP = fP->next;

    if (fP->name == NULL) { fP = nextP; continue; }

    if (ldTermId(fP) == CorTermType) { fP = nextP; continue; }
    if (ldTermId(fP) == CorTermCreatedAt) { fP = nextP; continue; }
    if (ldTermId(fP) == CorTermModifiedAt) { fP = nextP; continue; }
    if (ldTermId(fP) == CorTermDatasetId) { fP = nextP; continue; }

    if (ldTermId(fP) == CorTermObservedAt)   { observP = fP;       fP = nextP; continue; }
    if (ldTermId(fP) == CorTermValue ||
        ldTermId(fP) == CorTermObject ||
        ldTermId(fP) == CorTermLanguageMap ||
        ldTermId(fP) == CorTermVocab ||
        ldTermId(fP) == CorTermValueList ||
        ldTermId(fP) == CorTermObjectList ||
        ldTermId(fP) == CorTermJson)   { valueP  = fP;       fP = nextP; continue; }

    //
    // Sub-attribute. It belongs to the CALLER's entity tree, so it is CLONED
    // in - neither moved nor, as it was, spliced.
    //
    // corTreeChildAdd re-points the added node's ->next, and there being no
    // corTreeChildMove it left the two lists SHARING their tails: the first
    // sub-attribute's ->next was nulled, then the second sub-attribute relinked
    // it, so {type,value,unitCode,observedAt,accuracy} came back out of here as
    // {type,value,unitCode,accuracy} - whatever sat between two sub-attributes
    // spliced out of the attribute we were handed. observedAt is what sits
    // between them in the most ordinary attribute there is.
    //
    // corTreeChildRemove-then-corTreeChildAdd is the correct idiom for a MOVE and does
    // repair the lists, but a move is not what this wants: the sub-attributes
    // would then be gone from the caller's attribute instead, and the entity
    // would persist without its unitCode. extractCols READS an attribute into
    // columns. It owns none of what it is shown.
    //
    // Cloning the sub-attributes rather than instP as a whole is deliberate:
    // the value may be an arbitrarily large compound and is only read.
    //
    // Under the default deferred dispatch nobody could see it: the event is
    // handed to the plugin from brokerPostResponseHook, long after the entity
    // has been stored and rendered. --troeSync once ran the plugin where the
    // service routine produced the event - BEFORE the current-state write - and
    // the truncation reached the database. Eleven ETSI batch TPs went red the
    // first night the conformance broker took the flag.
    //
    // A temporal write READS the entity. It must not consume it.
    //
    corTreeChildAdd(subAttrs, corTreeClone(corRest.kallocP, fP));
    fP = nextP;
  }

  // observedAt:
  //   - CorString: ISO text, pass through.
  //   - CorInt:   epoch nanoseconds (ldApiEntityToDbModel normalises ISO → ns).
  //               Format as fractional-seconds for postgres ::timestamptz cast.
  if (observP != NULL)
  {
    if (observP->type == CorString)
    {
      cP->observedAtIso = observP->value.s;
    }
    else if (observP->type == CorInt)
    {
      char* buf = (char*) corAlloc(&corRest.kalloc, 64);
      double secs = (double) observP->value.i / 1e9;
      // ::timestamptz accepts "epoch" floats via to_timestamp(); for direct
      // cast we want an ISO string. Build it.
      time_t t = (time_t) (observP->value.i / 1000000000LL);
      long   ns = (long) (observP->value.i % 1000000000LL);
      struct tm tmv;
      gmtime_r(&t, &tmv);
      snprintf(buf, 64, "%04d-%02d-%02dT%02d:%02d:%02d.%06ldZ",
               tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
               tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ns / 1000);
      cP->observedAtIso = buf;
      (void) secs;
    }
  }

  //
  // A user-defined TemporalProperty's time (an int64 of nanoseconds): the TIMESTAMPTZ column v_datetime, at the
  // microsecond resolution of every time this store keeps; its form ("@form") went with the sub-attributes
  //
  if ((cP->kind == LdAttrTemporalProperty) && (valueP != NULL) && (valueP->type == CorInt))
  {
    char* buf = (char*) corAlloc(&corRest.kalloc, 40);

    corTimeIso(valueP->value.i, 6, false, buf);
    cP->v_datetime = buf;
    valueP         = NULL;
  }

  // Value column selection.
  if (valueP != NULL)
  {
    switch (valueP->type)
    {
      case CorString: cP->v_text     = valueP->value.s; break;
      case CorInt:
      case CorFloat:  cP->v_number   = numberToText(valueP, &corRest.kalloc); break;
      case CorBoolean: cP->v_bool    = valueP->value.b ? "t" : "f"; break;
      case CorObject:
      case CorArray:  cP->v_compound = renderJsonb(valueP, &corRest.kalloc); break;
      case CorNull:   /* leave all NULL */ break;
      default: break;
    }
  }

  // sub_attrs only emitted if non-empty.
  if (subAttrs->value.head != NULL)
    cP->sub_attrs = renderJsonb(subAttrs, &corRest.kalloc);
}




// -----------------------------------------------------------------------------
//
// typeNameQuoted - "name" at p, quote- and backslash-escaped: where it ends
//
static char* typeNameQuoted(const char* name, char* p)
{
  *p++ = '"';

  for (; *name != 0; name++)
  {
    if ((*name == '"') || (*name == '\\'))
      *p++ = '\\';
    *p++ = *name;
  }

  *p++ = '"';

  return p;
}



// -----------------------------------------------------------------------------
//
// troeTypeArrayLiteral - see timescaleEvent.h
//
const char* troeTypeArrayLiteral(CorNode* typeP, const char* single)
{
  size_t size = 3;                                         // {} and the zero

  if ((typeP != NULL) && (typeP->type == CorString))
    single = typeP->value.s;
  else if ((typeP != NULL) && (typeP->type == CorArray))
    single = NULL;

  //
  // As long as the list is: every character escaped at worst, two quotes and a comma around each name
  //
  if (single != NULL)
    size += 2 * strlen(single) + 3;
  else if ((typeP != NULL) && (typeP->type == CorArray))
  {
    for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
    {
      if ((tP->type == CorString) && (tP->value.s != NULL))
        size += 2 * strlen(tP->value.s) + 3;
    }
  }

  char* buf = (char*) corAlloc(&corRest.kalloc, size);

  if (buf == NULL)
    return NULL;

  char* p = buf;

  *p++ = '{';

  if (single != NULL)
  {
    if (single[0] != 0)
      p = typeNameQuoted(single, p);
  }
  else if ((typeP != NULL) && (typeP->type == CorArray))
  {
    for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
    {
      if ((tP->type != CorString) || (tP->value.s == NULL) || (tP->value.s[0] == 0))
        continue;
      if (p != &buf[1])
        *p++ = ',';
      p = typeNameQuoted(tP->value.s, p);
    }
  }

  *p++ = '}';
  *p   = 0;

  return buf;
}



// -----------------------------------------------------------------------------
//
// entityTypeArrayLiteral - the Entity's type(s) as a postgres text[] literal
//
// An Entity carries one type name or several (§ 5.2.6.4.2), and § 11.2.3.4 lets
// the Temporal API grow that list, so troe_entities/troe_attrs.entity_type is a
// TEXT[] (migration 2).
//
// The list is taken from the event's entity snapshot when there is one, because
// TroeEvent.entityType is a single string and the service routines leave it NULL
// for a multi-type Entity - which used to store an empty type in the temporal
// history and lose it. Without a snapshot the single name is all there is.
//
static const char* entityTypeArrayLiteral(const TroeEvent* evP)
{
  CorNode* typeP = (evP->entitySnapshot != NULL) ? corTreeLookup(evP->entitySnapshot, "type") : NULL;

  return troeTypeArrayLiteral(typeP, evP->entityType);
}



// -----------------------------------------------------------------------------
//
// nsToSecs - epoch nanoseconds as seconds with six decimals, the element to_timestamp() takes
// (timescaleUnitsExec), truncated to the microsecond - as the core API renders a time (corTimeIso). It
// was rounded, and /temporal said '.64813' where /entities said '.648129' for every other write
//
// Integers only: a double through "%.6f" is glibc's multi-precision float printer, and it was more
// than half of what a request's history cost the broker - two timestamps a row.
//
static const char* nsToSecs(uint64_t ns, char* buf, int bufSize)
{
  uint64_t secs = ns / 1000000000;
  uint64_t us   = (ns % 1000000000) / 1000;

  char  digits[24];
  int   n    = 0;
  char* outP = buf;

  do
  {
    digits[n++] = '0' + (char) (secs % 10);
    secs       /= 10;
  } while ((secs != 0) && (n < (int) sizeof(digits)));

  if (n + 8 > bufSize)
  {
    buf[0] = 0;
    return buf;
  }

  while (n > 0)
    *outP++ = digits[--n];

  *outP++ = '.';
  for (int ix = 5; ix >= 0; ix--)
  {
    outP[ix] = '0' + (char) (us % 10);
    us      /= 10;
  }
  outP[6] = 0;

  return buf;
}



// -----------------------------------------------------------------------------
//
// entityRowAdd - one row of troe_entities, into the unit
//
static void entityRowAdd(TsUnit* uP, const TroeEvent* evP)
{
  char   secs[64];
  bool   first = (uP->entityRowN == 0);
  TsBuf* colV  = uP->entityCol;
  bool   ok;

  ok =       tsBufElement(&colV[0], first, (evP->entityId != NULL) ? evP->entityId : "");
  ok = ok && tsBufElement(&colV[1], first, entityTypeArrayLiteral(evP));
  ok = ok && tsBufElement(&colV[2], first, nsToSecs(evP->modifiedAtNs, secs, sizeof(secs)));
  ok = ok && tsBufElement(&colV[3], first, opName(evP->op));

  uP->entityRowN += 1;
  if (ok == false)
    uP->oom = true;
}



// -----------------------------------------------------------------------------
//
// attrRowAdd - one row of troe_attrs per instance, into the unit
//
static void attrRowAdd(TsUnit* uP, const TroeEvent* evP, const char* typeLitP)
{
  AttrCols cols;

  //
  // A snapshot is a wrapper keyed by datasetId - { "@none": {...}, "urn:ds:1": {...} }
  // - and a row is ONE instance. A wrapper with several instances (a create or
  // replace of a multi-instance Attribute, a deleteAll) is a row per instance:
  // each goes through here again, in a one-instance wrapper of its own. The
  // wrapper is a copy on the stack, so no list is touched - only the head
  // is ever read from it.
  //
  CorNode* wrapperP = (CorNode*) evP->attrSnapshot;

  if ((evP->datasetId == NULL) && (wrapperP != NULL) && (wrapperP->type == CorObject) &&
      (wrapperP->value.head != NULL) && (wrapperP->value.head->next != NULL))
  {
    for (CorNode* instP = wrapperP->value.head; instP != NULL; instP = instP->next)
    {
      if (instP->type != CorObject)
        continue;

      CorNode    one   = *wrapperP;
      TroeEvent  oneEv = *evP;

      one.value.head        = instP;
      one.value.tail        = instP;
      oneEv.attrSnapshot    = &one;
      oneEv.datasetId       = ((instP->name != NULL) && (strcmp(instP->name, "@none") != 0)) ? instP->name : "";

      attrRowAdd(uP, &oneEv, typeLitP);
    }

    return;
  }

  if (evP->op == TroeOpAttrDeleted)
  {
    // Tombstone row: no value columns are bound, but attr_kind must survive —
    // the read side derives the instance's "type" and value-field name from
    // it (§ 5.3.2.5: a deleted instance keeps the Attribute's type). For
    // deletes, attrSnapshot is the PRE-delete wrapper ({dsKey: instance}),
    // shared with the notification renderer (showChanges previousValue), so
    // detect the kind without extractCols' destructive sub-attr migration.
    // (A deleted scope's snapshot is troeScopeSnapshot's Property, or the bare
    // string/array - kind 0: either way it renders as a Property, which is
    // what § 5.3.2.5 mandates for scope.)
    memset(&cols, 0, sizeof(cols));
    CorNode* wrapP = (CorNode*) evP->attrSnapshot;
    CorNode* instP = (wrapP != NULL && wrapP->type == CorObject) ? wrapP->value.head : NULL;

    // The kind of the instance the event names, when it names one
    if ((evP->datasetId != NULL) && (wrapP != NULL) && (wrapP->type == CorObject))
    {
      CorNode* namedP = corTreeLookup(wrapP, (evP->datasetId[0] != 0) ? evP->datasetId : "@none");
      if (namedP != NULL)
        instP = namedP;
    }
    if (instP != NULL && instP->type == CorObject)
      cols.kind = (int) ldAttrTypeDetect(instP);
  }
  else
    extractCols((CorNode*) evP->attrSnapshot, &cols);

  cols.dsId = (cols.dsId != NULL) ? cols.dsId : "";

  //
  // created_at is modified_at - unless the event is an imported instance (coraine-import) that
  // carries a creation time of its own, and an instance id of its own (TroeDriver.h). Without one,
  // the instance id is generated (timescaleUnitsExec). created_at and modified_at are seeded to the
  // same instant on insert; Modify-Instance later bumps modified_at while leaving created_at fixed.
  //
  char        createdSecs[64];
  char        modifiedSecs[64];
  char        kindBuf[16];
  bool        first = (uP->attrRowN == 0);
  TsBuf*      colV  = uP->attrCol;
  bool        ok;

  snprintf(kindBuf, sizeof(kindBuf), "%d", cols.kind);

  ok =       tsBufElement(&colV[0],  first, ((evP->instanceId != NULL) && (evP->instanceId[0] != 0)) ? evP->instanceId : NULL);
  ok = ok && tsBufElement(&colV[1],  first, (evP->entityId != NULL) ? evP->entityId : "");
  ok = ok && tsBufElement(&colV[2],  first, (typeLitP != NULL) ? typeLitP : entityTypeArrayLiteral(evP));
  ok = ok && tsBufElement(&colV[3],  first, (evP->attrName != NULL) ? evP->attrName : "");
  ok = ok && tsBufElement(&colV[4],  first, (evP->datasetId != NULL && evP->datasetId[0] != 0) ? evP->datasetId : cols.dsId);
  ok = ok && tsBufElement(&colV[5],  first, nsToSecs((evP->createdAtNs != 0) ? evP->createdAtNs : evP->modifiedAtNs, createdSecs, sizeof(createdSecs)));
  ok = ok && tsBufElement(&colV[6],  first, nsToSecs(evP->modifiedAtNs, modifiedSecs, sizeof(modifiedSecs)));
  ok = ok && tsBufElement(&colV[7],  first, opName(evP->op));
  ok = ok && tsBufElement(&colV[8],  first, kindBuf);
  ok = ok && tsBufElement(&colV[9],  first, cols.observedAtIso);
  ok = ok && tsBufElement(&colV[10], first, cols.v_text);
  ok = ok && tsBufElement(&colV[11], first, cols.v_number);
  ok = ok && tsBufElement(&colV[12], first, cols.v_bool);
  ok = ok && tsBufElement(&colV[13], first, cols.v_datetime);
  ok = ok && tsBufElement(&colV[14], first, cols.v_compound);
  ok = ok && tsBufElement(&colV[15], first, cols.sub_attrs);

  uP->attrRowN += 1;
  if (ok == false)
    uP->oom = true;
}



// -----------------------------------------------------------------------------
//
// unitExecLocked - send a unit on the thread-local timescaleConn and free it
//
static int unitExecLocked(TsUnit* uP, bool* downP)
{
  int rc = TROE_ERR;

  *downP = false;

  if (uP == NULL)
    COR_E("timescale: TRoE INSERT: out of memory");
  else if (uP->oom == true)
    COR_E("timescale: TRoE INSERT: out of memory");
  else
    rc = timescaleUnitsExec(timescaleConn, &uP, 1, downP);

  tsUnitFree(uP);
  return rc;
}



// -----------------------------------------------------------------------------
//
// timescaleExecEntityInsertLocked - INSERT one row into troe_entities.
// Operates on the thread-local timescaleConn (set by the entry point).
//
int timescaleExecEntityInsertLocked(const TroeEvent* evP)
{
  TsUnit* uP = tsUnitNew();

  if (uP != NULL)
    entityRowAdd(uP, evP);

  bool down;
  return unitExecLocked(uP, &down);
}



// -----------------------------------------------------------------------------
//
// timescaleExecAttrInsertLocked - INSERT the row(s) of one attribute event into troe_attrs.
// Operates on the thread-local timescaleConn (set by the entry point).
//
int timescaleExecAttrInsertLocked(const TroeEvent* evP)
{
  TsUnit* uP = tsUnitNew();

  if (uP != NULL)
    attrRowAdd(uP, evP, NULL);

  bool down;
  return unitExecLocked(uP, &down);
}



// -----------------------------------------------------------------------------
//
// fanOutAttrsFromEntity - on entityCreated, write a per-attr row for each
// top-level attr in entitySnapshot.
//
// The create routines defer one entity-level event (vs N attr events, which
// would force every routine to walk its own write). The timescale plugin owns
// the per-attr expansion at write time so a temporal-query GET sees the
// initial state too. A Replace is not expanded here - it defers its own
// per-Attribute events.
//
static void fanOutAttrsFromEntity(TsUnit* uP, const TroeEvent* evP)
{
  if (evP->entitySnapshot == NULL) return;

  TroeOp attrOp = TroeOpAttrCreated;

  const char* typeLitP = entityTypeArrayLiteral(evP);      // the Entity's, the same for each of its Attributes

  for (CorNode* attrP = evP->entitySnapshot->value.head; attrP != NULL; attrP = attrP->next)
  {
    if (attrP->name == NULL)                       continue;
    if (attrP->name[0] == '@')                     continue;
    if (ldTermId(attrP) == CorTermId)  continue;
    if (strcmp(attrP->name, "_id")        == 0)    continue;
    if (ldTermId(attrP) == CorTermType)        continue;
    if (ldTermId(attrP) == CorTermCreatedAt)   continue;
    if (ldTermId(attrP) == CorTermModifiedAt)  continue;

    CorNode*    snapshotP = attrP;
    const char* attrName  = attrP->name;

    if (ldTermId(attrP) == CorTermScope)                   // the Scope's first instance, a Property's (§ 5.3.2.5)
    {
      snapshotP = troeScopeSnapshot(attrP, evP->modifiedAtNs);
      if (snapshotP == NULL)
        continue;
    }
    else if (ldTermId(attrP) == CorTermExpiresAt)          // the entity's, no Attribute: expiresAtHistory's first instance
    {
      snapshotP = troeExpiresAtSnapshot(attrP, evP->modifiedAtNs);
      attrName  = "expiresAtHistory";
      if (snapshotP == NULL)
        continue;
    }

    TroeEvent attrEv;
    memset(&attrEv, 0, sizeof(attrEv));
    attrEv.op             = attrOp;
    attrEv.tenantP        = evP->tenantP;
    attrEv.entityId       = evP->entityId;
    attrEv.entityType     = evP->entityType;
    attrEv.attrName       = attrName;
    attrEv.modifiedAtNs   = evP->modifiedAtNs;
    attrEv.attrSnapshot   = snapshotP;
    attrEv.entitySnapshot = evP->entitySnapshot;

    attrRowAdd(uP, &attrEv, typeLitP);
  }
}



// -----------------------------------------------------------------------------
//
// poolDbName - the tenant's history database, for the log
//
static const char* poolDbName(Tenant* tenantP)
{
  if (tenantP == NULL)
    tenantP = &tenant0;

  TimescalePool* poolP = (TimescalePool*) tenantP->troePoolP;

  return (poolP != NULL) ? poolP->dbName : ((timescaleDbName != NULL) ? timescaleDbName : "corh");
}



// -----------------------------------------------------------------------------
//
// eventListRecord - the rows of an event list as one unit: to the tenant's writers, or sent here
//
// The event list is built per request (troeDispatchPending drains the per-request queue), so every
// event in one list shares the request's tenant.
//
// wait: what the caller waits for (TsWait). TsWaitNone: the unit is the writers' once submitted,
// and this returns at once - a request's history, after the response or (--troeSync) before it.
//
// With no writers, a unit the database is down for is lost (timescaleHistoryLost) - but for an
// import's: the import is told.
//
static int eventListRecord(const TroeEvent* listHead, TsWait wait)
{
  if (listHead == NULL) return TROE_ERR;

  TsUnit* uP = tsUnitNew();

  if (uP == NULL)
  {
    COR_E("timescale: TRoE INSERT: out of memory");
    return TROE_ERR;
  }

  for (const TroeEvent* evP = listHead; evP != NULL; evP = evP->next)
  {
    if (evP->op >= TroeOpAttrCreated)
      attrRowAdd(uP, evP, NULL);
    else
    {
      entityRowAdd(uP, evP);

      // Entity-level create / replace fan out into per-attr rows so
      // the initial state is queryable on the temporal-attrs side.
      //
      // Created only: a Replace defers an event of its own per Attribute of its
      // body (and a deletion per instance it removed), so fanning out its entity
      // event too wrote every one of its rows TWICE.
      //
      if (evP->op == TroeOpEntityCreated)
        fanOutAttrsFromEntity(uP, evP);
    }
  }

  if (uP->oom == true)
  {
    COR_E("timescale: TRoE INSERT: out of memory");
    tsUnitFree(uP);
    return TROE_ERR;
  }

  int rc = TROE_OK;

  if (timescaleWriterSubmit(listHead->tenantP, uP, wait, &rc) == true)
    return rc;

  // No writers (--troeWriters 0, or shutting down): one transaction of its own, here
  TimescaleConn* cP   = timescaleConnGet(listHead->tenantP);
  int            rowN = tsUnitRows(uP);
  bool           down = true;

  if (cP != NULL)
  {
    timescaleConn = cP->conn;
    rc            = unitExecLocked(uP, &down);
    timescaleConn = NULL;
    timescaleConnRelease(cP);
  }
  else
  {
    tsUnitFree(uP);
    rc = TROE_ERR;
  }

  if ((rc != TROE_OK) && (down == true) && (wait != TsWaitResult))
    timescaleHistoryLost(poolDbName(listHead->tenantP), rowN, "the history database cannot be reached");

  return rc;
}



// -----------------------------------------------------------------------------
//
// timescaleEventList - record a list of events, as one transaction
//
// Never waited for: with --troeSync the list is queued before the response, and a temporal read
// waits for what is queued (timescaleWriterBarrier) - no response waits for the database.
//
int timescaleEventList(const TroeEvent* listHead, int count)
{
  (void) count;
  return eventListRecord(listHead, TsWaitNone);
}



// -----------------------------------------------------------------------------
//
// timescaleHistoryImport - the events of an import (coraine-import): as an event list, waited for -
// the import reports what did not make it, and exits when it is done
//
int timescaleHistoryImport(const TroeEvent* listHead, int count)
{
  (void) count;
  return eventListRecord(listHead, TsWaitResult);
}
