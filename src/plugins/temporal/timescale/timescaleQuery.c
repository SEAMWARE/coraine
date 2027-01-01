//
// FILE            timescaleQuery.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Read path: single-entity retrieve and multi-entity query.
//
// § 6.4.7.3 temporal pagination: the per-attribute page limit is
// ?lastN (descending) or ?firstN (ascending) or the configured default
// (ascending); ?offsetN skips into the sequence. When instances remain
// beyond the returned page, TroeRangeInfo->hasMore is set so the
// service routine emits Link rel="intervalafter"/"intervalbefore"
// page pointers.
//
// Result tree shape (NGSI-LD § 11.3.3 TemporalEntity):
//   {
//     "id": "urn:V1",
//     "type": "Vehicle",
//     "speed": [
//        { "type": "Property", "value": 42, "observedAt": "...", "modifiedAt": "..." },
//        { "type": "Property", "value": 99, "observedAt": "...", "modifiedAt": "..." }
//     ],
//     "owner": [
//        { "type": "Relationship", "object": "urn:Person:1", "modifiedAt": "..." }
//     ]
//   }
//

#include <stddef.h>                                       // NULL
#include <stdint.h>                                       // uint64_t
#include <stdio.h>                                        // snprintf
#include <string.h>                                       // strcmp, strlen, memset
#include <stdlib.h>                                       // strtol, strtoll, strtod
#include <time.h>                                         // gmtime_r, time_t
#include <libpq-fe.h>                                     // PG*

#include "corBase/corStrAppendf.h"                        // corStrAppendf
#include "corLog/corLog.h"                                // COR_E, COR_T
#include "coraineTraceLevels.h"                            // CtTroeSql
#include "corTree/corTreeBuilder.h"                       // corTreeObject, corTreeArray, corTreeString, corTreeInteger, corTreeFloat, corTreeBoolean, corTreeChildAdd
#include "corTree/corTreeLookup.h"                        // corTreeLookup
#include "corJson/corJsonParse.h"                         // corJsonParse
#include "corJson/corJsonRenderSize.h"                    // corJsonFastRenderSize
#include "corAlloc/corAlloc.h"                            // corAlloc
#include "corAlloc/corAllocStrdup.h"                      // corAllocStrdup
#include "corAlloc/corAllocPrintf.h"                      // corAllocPrintf
#include "corAlloc/CorAlloc.h"                            // CorAlloc

#include "corRest/CorRestState.h"                           // corRest
#include "corNgsild/ldTemporalValue.h"                    // ldTemporalValueRender, ldTemporalKeyName, ldTemporalFormFromStore
#include "corNgsild/LdAttrType.h"                          // LdAttr*
#include "corNgsild/LdGeoRel.h"                            // LdGeoNear, LdGeoRelType
#include "corNgsild/CorNgsild.h"                           // corNgsild
#include "corNgsild/ldTermId.h"                            // ldTermId, CorTerm*
#include "corNgsild/ldCheckDateTime.h"                     // ldIsoToNanoseconds
#include "corNgsild/LdEntitySelector.h"                    // LdEntitySelector
#include "corNgsild/LdTypeExpr.h"                          // LdTypeExpr, LdTypeGroup

#include "troe/TroeDriver.h"                              // TroeQueryFilter, TROE_*
#include "probe/probe.h"                                 // PROBE_SET

#include "temporal/timescale/timescaleGlobals.h"          // timescaleConn
#include "temporal/timescale/timescalePool.h"             // timescaleConnGet, timescaleConnRelease
#if COR_FEATURE_DB_INDEXES
#include "temporal/timescale/timescaleValueIndexes.h"          // timescaleValueIndexesCandidates
#endif
#include "temporal/timescale/timescaleQuery.h"            // Own interface


// Default per-attribute page limit when neither ?firstN nor ?lastN is
// given (§ 6.4.7.3 "default maximum limit"). Configurable later via CLI;
// hardcoded for now so tests get a stable knob.
#define TROE_DEFAULT_INSTANCE_CAP 100

//
// What buildEntityTemporalDocLocked says when the byte budget decided (beside TROE_OK / TROE_ERR /
// TROE_NOT_FOUND): the entity's instances cut to fit, or the entity not built at all
//
#define TROE_BUDGET_CUT     10
#define TROE_BUDGET_NO_FIT  11



// -----------------------------------------------------------------------------
//
// kindToTypeString -
//
static const char* kindToTypeString(int kind)
{
  switch (kind)
  {
    case LdAttrProperty:         return "Property";
    case LdAttrRelationship:     return "Relationship";
    case LdAttrGeoProperty:      return "GeoProperty";
    case LdAttrLanguageProperty: return "LanguageProperty";
    case LdAttrVocabProperty:    return "VocabProperty";
    case LdAttrListProperty:     return "ListProperty";
    case LdAttrListRelationship: return "ListRelationship";
    case LdAttrJsonProperty:     return "JsonProperty";
    case LdAttrTemporalProperty: return "TemporalProperty";
    default:                     return "Property";
  }
}



// -----------------------------------------------------------------------------
//
// kindValueFieldName - which JSON field holds the value for this attr-kind.
//
static const char* kindValueFieldName(int kind)
{
  switch (kind)
  {
    case LdAttrRelationship:     return "object";
    case LdAttrLanguageProperty: return "languageMap";
    case LdAttrVocabProperty:    return "vocab";
    case LdAttrListProperty:     return "valueList";
    case LdAttrListRelationship: return "objectList";
    case LdAttrJsonProperty:     return "json";
    default:                     return "value";
  }
}



// -----------------------------------------------------------------------------
//
// makeValueNode - build the value-bearing field from typed columns.
//
static CorNode* makeValueNode(CorJson* corJsonP, const char* vfn,
                             const char* v_text, const char* v_number,
                             const char* v_bool, const char* v_compnd)
{
  if (v_compnd != NULL && v_compnd[0] != 0)
  {
    char*   dup    = corAllocStrdup(&corRest.kalloc, v_compnd);
    CorNode* parsed = corJsonParse(corJsonP, dup);
    if (parsed != NULL)
    {
      ldNodeRename(parsed, (char*) vfn);
      return parsed;
    }
  }
  if (v_number != NULL)
  {
    double n = strtod(v_number, NULL);
    if ((double)(long long) n == n)
      return corTreeInteger(corJsonP->kallocP, vfn, (long long) n);
    return corTreeFloat(corJsonP->kallocP, vfn, n);
  }
  if (v_bool != NULL)
    return corTreeBoolean(corJsonP->kallocP, vfn, (v_bool[0] == 't') ? true : false);
  if (v_text != NULL)
    return corTreeString(corJsonP->kallocP, vfn, corAllocStrdup(&corRest.kalloc, v_text));
  return NULL;
}



// -----------------------------------------------------------------------------
//
// isoTrim - the fraction's trailing zeros dropped, and the '.' with them when nothing is left: the
// rendering of the core API (corTimeIso with trim), so a time reads the same in /entities and in
// /temporal - '.290' was '.29' in one and '.290' in the other. Every time is rendered with microseconds
// (.US, postgres' precision) and trimmed here. The buffer is in-place rewritable: postgres' to_char
// output lives in PQgetvalue's libpq-owned storage, so the caller passes in a corAllocStrdup'd copy.
//
static char* isoTrim(char* s)
{
  if (s == NULL) return NULL;

  char* dotP = strrchr(s, '.');
  if ((dotP == NULL) || (strchr(dotP, 'Z') == NULL))
    return s;

  char* endP = strchr(dotP, 'Z');                    // the first character after the fraction
  char* lastP = endP - 1;

  while ((lastP > dotP) && (*lastP == '0'))
    --lastP;

  if (lastP == dotP)                                 // nothing left of the fraction: the '.' goes too
    lastP = dotP - 1;

  lastP[1] = 'Z';
  lastP[2] = '\0';

  return s;
}



// -----------------------------------------------------------------------------
//
// timeColumn - column-name for the requested ?timeproperty.
//
static const char* timeColumn(const char* timeProp)
{
  if (timeProp == NULL)                      return "observed_at";
  if (strcmp(timeProp, "observedAt") == 0)   return "observed_at";
  if (strcmp(timeProp, "createdAt") == 0)    return "modified_at";
  if (strcmp(timeProp, "modifiedAt") == 0)   return "modified_at";
  if (strcmp(timeProp, "deletedAt") == 0)    return "modified_at";
  return "observed_at";
}



// -----------------------------------------------------------------------------
//
// attrsInClause - " AND attr_name IN ('a','b',...)" or "" when attrV is NULL.
//
static const char* attrsInClause(char** attrV, CorAlloc* kaP)
{
  if (attrV == NULL || attrV[0] == NULL)
    return "";

  int needed = 32;
  for (int i = 0; attrV[i] != NULL; i++)
    needed += (int) strlen(attrV[i]) * 2 + 4;

  char* buf = (char*) corAlloc(kaP, needed);
  int   p   = 0;
  corStrAppendf(buf, needed, &p, " AND attr_name IN (");

  for (int i = 0; attrV[i] != NULL; i++)
  {
    if (i > 0) { buf[p++] = ','; }
    buf[p++] = '\'';
    for (const char* s = attrV[i]; *s; s++)
    {
      if (*s == '\'') { buf[p++] = '\''; buf[p++] = '\''; }
      else            buf[p++] = *s;
    }
    buf[p++] = '\'';
  }
  buf[p++] = ')';
  buf[p]   = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// datasetIdsInClause - " AND dataset_id IN ('','urn:..',..)" or "" when empty.
//
// "@none" in the URL param maps to the empty-string dataset_id we store for
// the default instance.
//
static const char* datasetIdsInClause(char** dsV, CorAlloc* kaP)
{
  if (dsV == NULL || dsV[0] == NULL)
    return "";

  int needed = 32;
  for (int i = 0; dsV[i] != NULL; i++)
    needed += (int) strlen(dsV[i]) * 2 + 4;

  char* buf = (char*) corAlloc(kaP, needed);
  int   p   = 0;
  corStrAppendf(buf, needed, &p, " AND dataset_id IN (");

  for (int i = 0; dsV[i] != NULL; i++)
  {
    if (i > 0) { buf[p++] = ','; }
    buf[p++] = '\'';
    if (strcmp(dsV[i], "@none") != 0)
    {
      for (const char* s = dsV[i]; *s; s++)
      {
        if (*s == '\'') { buf[p++] = '\''; buf[p++] = '\''; }
        else            buf[p++] = *s;
      }
    }
    buf[p++] = '\'';
  }
  buf[p++] = ')';
  buf[p]   = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// runQPreconditionLocked - returns true if the entity matches q, false if not.
// On DB error sets *errOut to true. NULL qPred → matches.
// Operates on the thread-local timescaleConn.
//
static bool runQPreconditionLocked(const char* qPred, const char* entityId,
                                   bool* errOut)
{
  if (qPred == NULL)
    return true;

  // troeQTreeToSql emits $1 for entity_id inside every EXISTS-subquery, so the
  // caller binds that one param here (the connection identifies the tenant).
  const char* idParam[1] = { entityId };
  int   sz  = (int) strlen(qPred) + 32;
  char* sql = (char*) corAlloc(&corRest.kalloc, sz);
  snprintf(sql, sz, "SELECT %s", qPred);

  PGresult* res = PQexecParams(timescaleConn, sql, 1, NULL, idParam, NULL, NULL, 0);
  if (PQresultStatus(res) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: q precondition SELECT failed: %s", PQerrorMessage(timescaleConn));
    PQclear(res);
    *errOut = true;
    return false;
  }
  bool matches = (PQntuples(res) == 1
                  && PQgetvalue(res, 0, 0) != NULL
                  && PQgetvalue(res, 0, 0)[0] == 't');
  PQclear(res);
  return matches;
}




// -----------------------------------------------------------------------------
//
// typeNodeFromJson - build the entity's "type" member from the JSON array the
// SELECT returns for the TEXT[] column, e.g. ["Vehicle","Car"].
//
// § 5.2.6.4.2: one type name renders as a JSON string, several as an array. A
// missing or empty list yields NULL and the member is left out entirely, which
// is what an Entity written before the column became an array looks like.
//
static CorNode* typeNodeFromJson(const char* json, CorJson* corJsonP, CorAlloc* kaP)
{
  if ((json == NULL) || (json[0] == 0))
    return NULL;

  char*   copy  = corAllocStrdup(kaP, json);
  CorNode* arrayP = corJsonParse(corJsonP, copy);

  if ((arrayP == NULL) || (arrayP->type != CorArray) || (arrayP->value.head == NULL))
    return NULL;

  CorNode* firstP = arrayP->value.head;

  if (firstP->next == NULL)
  {
    if ((firstP->type != CorString) || (firstP->value.s == NULL) || (firstP->value.s[0] == 0))
      return NULL;
    return corTreeString(corJsonP->kallocP, "type", firstP->value.s);
  }

  ldNodeRename(arrayP, (char*) "type");
  return arrayP;
}



// -----------------------------------------------------------------------------
//
// qWindowed - a compiled q-predicate with the window of the temporal query where
// troeQTreeToSql left /*W*/ in each EXISTS (§ 11.3.3: q is checked against the
// instances the temporal query lets through). NULL qPred → NULL.
//
static const char* qWindowed(const char* qPred, const char* window, CorAlloc* kaP)
{
  if (qPred == NULL)
    return NULL;

  int marks = 0;
  for (const char* s = strstr(qPred, "/*W*/"); s != NULL; s = strstr(s + 5, "/*W*/"))
    ++marks;

  int   sz  = (int) strlen(qPred) + marks * (int) strlen(window) + 1;
  char* buf = (char*) corAlloc(kaP, sz);
  int   p   = 0;

  for (const char* s = qPred; *s != 0; )
  {
    if (strncmp(s, "/*W*/", 5) == 0)
    {
      corStrAppendf(buf, sz, &p, "%s", window);
      s += 5;
    }
    else
      buf[p++] = *s++;
  }
  buf[p] = 0;

  return buf;
}



// -----------------------------------------------------------------------------
//
// qWindowLiteral - the window of the temporal query (timerel on the time column,
// the createdAt/deletedAt op restriction) with its times as literals - for the
// q precondition, whose only bind parameter is the entity id
//
static const char* qWindowLiteral(const char* timerel, const char* timeAt, const char* endTimeAt,
                                  const char* tCol, const char* opPred, CorAlloc* kaP);



// -----------------------------------------------------------------------------
//
// buildEntityTemporalDocLocked - build the EntityTemporal tree for one entity.
//
// budget (bytes, 0 = none; TroeQueryFilter.maxBytes): the entity's page of instances is measured in SQL
// before it is fetched. It fits: built as always, its size in *bytesP. It does not: with cutAllowed,
// its instances are cut to the K per attribute that fit (TROE_BUDGET_CUT, rangeOut size K, hasMore);
// without, or when not even K = 1 fits, nothing is built (TROE_BUDGET_NO_FIT).
//
// Mutex must be held. Returns:
//   TROE_OK         — *treePP set to the built tree
//   TROE_NOT_FOUND  — entity has no temporal data (or q didn't match)
//   TROE_ERR        — DB error
//
// entityType is optional; when NULL, the helper looks it up via troe_entities.
//
static int buildEntityTemporalDocLocked(const char* entityId,
                                        const char* entityTypeIn,
                                        TroeQueryFilter* fP, CorNode** treePP,
                                        TroeRangeInfo* rangeOut,
                                        int64_t budget, bool cutAllowed, int64_t* bytesP)
{
  *treePP = NULL;
  if (bytesP != NULL)
    *bytesP = 0;

  const char* timerel       = (fP != NULL) ? fP->timerel       : NULL;
  const char* timeAt        = (fP != NULL) ? fP->timeAtIso     : NULL;
  const char* endTimeAt     = (fP != NULL) ? fP->endTimeAtIso  : NULL;
  const char* timeProp      = (fP != NULL) ? fP->timeproperty  : NULL;
  char**      attrV         = (fP != NULL) ? fP->attrV         : NULL;
  char**      datasetIdV    = (fP != NULL) ? fP->datasetIdV    : NULL;
  int         lastN         = (fP != NULL) ? fP->lastN         : 0;
  int         firstN        = (fP != NULL) ? fP->firstN        : 0;
  int64_t     offsetN       = (fP != NULL) ? fP->offsetN       : 0;   // 64 bits: any int is a valid offsetN, and it is added to
  const char* qPred         = (fP != NULL) ? fP->qSqlPredicate : NULL;
  int         instanceCap   = (fP != NULL && fP->instanceCap > 0) ? fP->instanceCap
                              : (timescaleInstanceCap > 0 ? timescaleInstanceCap : TROE_DEFAULT_INSTANCE_CAP);

  const char* tCol          = timeColumn(timeProp);
  // § 11.3.2 / § 5.3.2.5 — when timeproperty selects a system temporal
  // property, the query is restricted to the rows that *carry* that
  // property: createdAt → only the creation row, deletedAt → only the
  // deletion row. modifiedAt and observedAt match every row.
  const char* opPred = "";
  if (timeProp != NULL && strcmp(timeProp, "createdAt") == 0)
    opPred = " AND op = 'created'";
  else if (timeProp != NULL && strcmp(timeProp, "deletedAt") == 0)
    opPred = " AND op = 'deleted'";
  const char* attrPred      = attrsInClause(attrV, &corRest.kalloc);
  const char* dsPred        = datasetIdsInClause(datasetIdV, &corRest.kalloc);

  // q precondition - over the instances in the window.
  bool qErr = false;
  const char* qWin = qWindowLiteral(timerel, timeAt, endTimeAt, tCol, opPred, &corRest.kalloc);
  if (!runQPreconditionLocked(qWindowed(qPred, qWin, &corRest.kalloc), entityId, &qErr))
    return qErr ? TROE_ERR : TROE_NOT_FOUND;

  // § 11.3.3, the last step: only the instances that meet q.
  const char* rowPred = "";
  if ((fP != NULL) && (fP->qRowPredicate != NULL))
  {
    int   sz = (int) strlen(fP->qRowPredicate) + 8;
    char* b  = (char*) corAlloc(&corRest.kalloc, sz);
    snprintf(b, sz, " AND %s", fP->qRowPredicate);
    rowPred = b;
  }

  // Entity type — caller may pass it in (multi-entity case fetches in one
  // go); single-entity look-up here.
  const char* entityType = entityTypeIn;
  if (entityType == NULL)
  {
    const char* idParam[1] = { entityId };
    PGresult* eRes = PQexecParams(timescaleConn,
      // array_to_json so the TEXT[] comes back as ["Vehicle","Car"], which
      // corJsonParse turns straight into the node the renderer wants.
      "SELECT array_to_json(entity_type)::text FROM troe_entities "
      "WHERE entity_id = $1 "
      "ORDER BY modified_at DESC LIMIT 1",
      1, NULL, idParam, NULL, NULL, 0);
    if (PQresultStatus(eRes) != PGRES_TUPLES_OK)
    {
      COR_E("timescale: troe_entities SELECT failed: %s", PQerrorMessage(timescaleConn));
      PQclear(eRes);
      return TROE_ERR;
    }
    if (PQntuples(eRes) > 0)
      entityType = corAllocStrdup(&corRest.kalloc, PQgetvalue(eRes, 0, 0));
    PQclear(eRes);
  }

  // Attribute query.
  // $1 = entity_id (the connection identifies the tenant). timeAt/endTimeAt
  // occupy $2 / $3 when set.
  const char* timePred = "";
  int         nParams  = 1;
  const char* paramV[3];
  paramV[0] = entityId;

  if (timerel != NULL)
  {
    // § 7.2.6 timerel bounds:
    //   before  — timeAt is EXCLUSIVE (strict less-than)
    //   after   — timeAt is INCLUSIVE (≥)
    //   between — [timeAt, endTimeAt): lower inclusive, upper exclusive
    if (strcmp(timerel, "before") == 0)
    {
      char* buf = (char*) corAlloc(&corRest.kalloc, 64);
      snprintf(buf, 64, " AND %s < $2::timestamptz", tCol);
      timePred = buf;
      paramV[1] = timeAt;
      nParams   = 2;
    }
    else if (strcmp(timerel, "after") == 0)
    {
      char* buf = (char*) corAlloc(&corRest.kalloc, 64);
      snprintf(buf, 64, " AND %s >= $2::timestamptz", tCol);
      timePred = buf;
      paramV[1] = timeAt;
      nParams   = 2;
    }
    else if (strcmp(timerel, "between") == 0)
    {
      char* buf = (char*) corAlloc(&corRest.kalloc, 96);
      snprintf(buf, 96, " AND %s >= $2::timestamptz AND %s < $3::timestamptz", tCol, tCol);
      timePred = buf;
      paramV[1] = timeAt;
      paramV[2] = endTimeAt;
      nParams   = 3;
    }
  }

  const char* selectCols =
    "attr_name, attr_kind, dataset_id, "
    "to_char(modified_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"') AS modified_at_iso, "
    "to_char(observed_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"') AS observed_at_iso, "
    "op, v_text, v_number, v_bool, v_compound, sub_attrs, "
    "modified_at, observed_at, instance_id, "
    "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"') AS created_at_iso, "
    "to_char(v_datetime AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"') AS v_datetime_iso";

  // § 6.4.7.3 temporal pagination: the per-attribute page limit N is
  // lastN (descending order) or firstN (ascending) or the configured
  // default limit (ascending); offsetN skips that many instances per
  // attribute in the chosen direction. The limit applies per
  // (attr_name, dataset_id) partition — the old v1.9.1 § 6.3.10
  // total-cap-with-attribute-boundary semantics are gone.
  int         pageLimit = (lastN > 0) ? lastN : ((firstN > 0) ? firstN : instanceCap);
  bool        backwards = (lastN > 0);
  const char* orderDir  = backwards ? "DESC" : "ASC";

  // Pre-pass: per-(attr_name, dataset_id) instance counts within the
  // window — used to detect whether instances remain beyond the current
  // page (hasMore → Link rel="intervalafter"/"intervalbefore" at the
  // API surface).
  char* groupSql = corAllocPrintf(&corRest.kalloc,
    "SELECT attr_name, dataset_id, COUNT(*)::int "
    "FROM troe_attrs WHERE entity_id = $1%s%s%s%s%s "
    "GROUP BY attr_name, dataset_id",
    timePred, opPred, attrPred, dsPred, rowPred);

  PGresult* gRes = PQexecParams(timescaleConn, groupSql, nParams, NULL, paramV, NULL, NULL, 0);
  if (PQresultStatus(gRes) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: troe_attrs group-pre-pass failed: %s", PQerrorMessage(timescaleConn));
    PQclear(gRes);
    return TROE_ERR;
  }

  int  groupN  = PQntuples(gRes);
  bool hasMore = false;
  for (int i = 0; i < groupN; i++)
  {
    int actual = (int) strtol(PQgetvalue(gRes, i, 2), NULL, 10);
    if (actual > offsetN + pageLimit)
      hasMore = true;
  }
  PQclear(gRes);

  if (groupN == 0 && entityType == NULL)
    return TROE_NOT_FOUND;

  bool budgetCut = false;

#if COR_FEATURE_RESPONSE_BUDGET
  //
  // The byte budget, measured before anything is fetched: the page's instances ranked as the page
  // query below ranks them (rn per attribute and datasetId), each counted as the text of its values
  // plus 128 bytes for its type, timestamps and member names, and summed per rank. The largest K
  // whose ranks 1..K fit in the budget is the cut - the same K for every attribute, so it is a
  // smaller instance limit and offsetN + K is where the next temporal page starts (§ 6.4.7.3).
  //
  if (budget > 0)
  {
    const char* bytesExpr =
      "128 + octet_length(instance_id) + octet_length(dataset_id)"
      " + COALESCE(octet_length(v_text), 0) + COALESCE(octet_length(v_number::text), 0)"
      " + COALESCE(octet_length(v_compound::text), 0) + COALESCE(octet_length(sub_attrs::text), 0)";

    char* bSql = corAllocPrintf(&corRest.kalloc,
      "SELECT COALESCE(SUM(rb), 0)::bigint, COALESCE(MAX(rn) FILTER (WHERE cum <= %lld), %lld)::int FROM ("
      "SELECT rn, rb, SUM(rb) OVER (ORDER BY rn) AS cum FROM ("
      "SELECT rn, SUM(b) AS rb FROM ("
      "SELECT ROW_NUMBER() OVER (PARTITION BY attr_name, dataset_id ORDER BY %s %s NULLS LAST, modified_at %s) AS rn, (%s) AS b "
      "FROM troe_attrs WHERE entity_id = $1%s%s%s%s%s) s "
      "WHERE rn > %lld AND rn <= %lld GROUP BY rn) g) c",
      (long long) budget, (long long) offsetN,
      tCol, orderDir, orderDir, bytesExpr, timePred, opPred, attrPred, dsPred, rowPred,
      (long long) offsetN, (long long) offsetN + pageLimit);

    PGresult* bRes = PQexecParams(timescaleConn, bSql, nParams, NULL, paramV, NULL, NULL, 0);

    if ((PQresultStatus(bRes) != PGRES_TUPLES_OK) || (PQntuples(bRes) != 1))
    {
      COR_E("timescale: troe_attrs byte-budget pre-pass failed: %s", PQerrorMessage(timescaleConn));
      PQclear(bRes);
      return TROE_ERR;
    }

    int64_t total = strtoll(PQgetvalue(bRes, 0, 0), NULL, 10) + (int64_t) strlen(entityId) + 64;   // + id, type, timestamps
    int     k     = (int) (strtoll(PQgetvalue(bRes, 0, 1), NULL, 10) - offsetN);                     // ranks that fit

    PQclear(bRes);

    if (total > budget)
    {
      if ((cutAllowed == false) || (k <= 0))
        return TROE_BUDGET_NO_FIT;

      pageLimit = k;                                     // the cut: K instances per attribute
      hasMore   = true;                                  // the rest is on the next temporal page
      budgetCut = true;
    }
    else if (bytesP != NULL)
      *bytesP = total;
  }
#else
  (void) budget;
  (void) cutAllowed;
#endif


  // Per-partition page clip. The window function ORDER BY follows the
  // pagination direction so rn=1 is the first instance of the page
  // sequence (earliest for ascending, latest for descending).
  //
  // NULLS LAST in BOTH directions. An instance need not carry the time
  // property - observedAt is the user's to give - and PostgreSQL sorts a NULL
  // as larger than any value: last ascending, but FIRST descending. So a lastN
  // page began with the instances that have no time at all, ahead of the
  // latest ones that do. An instance with no time is never the latest nor the
  // earliest of anything; it goes after every instance that has one.
  //
  // And equal times - instances without the time property, all of them NULL - in the order they were
  // written (modified_at), the reverse for lastN: PostgreSQL leaves the order of ties undefined, and
  // an answer then came back in whatever order the plan happened to produce.
  char rnClip[96];
  snprintf(rnClip, sizeof(rnClip), "rn > %lld AND rn <= %lld", (long long) offsetN, (long long) offsetN + pageLimit);

  char* sql = corAllocPrintf(&corRest.kalloc,
    "SELECT * FROM ("
    "SELECT %s, "
    "       ROW_NUMBER() OVER (PARTITION BY attr_name, dataset_id ORDER BY %s %s NULLS LAST, modified_at %s) AS rn "
    "FROM troe_attrs "
    "WHERE entity_id = $1%s%s%s%s%s) sub "
    "WHERE %s "
    "ORDER BY attr_name, dataset_id, %s %s NULLS LAST, modified_at %s",
    selectCols, tCol, orderDir, orderDir, timePred, opPred, attrPred, dsPred, rowPred, rnClip, tCol, orderDir, orderDir);

  PGresult* aRes = PQexecParams(timescaleConn, sql, nParams, NULL, paramV, NULL, NULL, 0);

  if (PQresultStatus(aRes) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: troe_attrs SELECT failed: %s", PQerrorMessage(timescaleConn));
    PQclear(aRes);
    return TROE_ERR;
  }

  int  rowN      = PQntuples(aRes);

  if (rowN == 0 && entityType == NULL)
  {
    PQclear(aRes);
    return TROE_NOT_FOUND;
  }

  CorJson* corJsonP = corRest.corJsonP;
  CorNode* root  = corTreeObject(corRest.kallocP, NULL);

  corTreeChildAdd(root, corTreeString(corRest.kallocP, "id", entityId));

  CorNode* typeNodeP = typeNodeFromJson(entityType, corJsonP, &corRest.kalloc);
  if (typeNodeP != NULL)
    corTreeChildAdd(root, typeNodeP);

  // § 5.2.4 / § 5.3.2.5 createdAt / modifiedAt at the entity level. createdAt =
  // the modified_at of the earliest 'created' row of troe_entities; modifiedAt =
  // the most recent write to the entity, its attributes' included - an
  // attribute update writes a troe_attrs row and no troe_entities row, so
  // troe_entities alone would leave modifiedAt at the last entity-level event.
  // Attached unconditionally; the
  // common renderHook strips them again when ?sysAttrs is not set, so only
  // sysAttrs-aware consumers (incl. ldOrderSort orderBy=createdAt /
  // modifiedAt) actually see them.
  {
    const char* idParam[1] = { entityId };
    PGresult* tRes = PQexecParams(timescaleConn,
      "SELECT to_char(MIN(modified_at) FILTER (WHERE op = 'created') "
      "       AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"'), "
      "       to_char(MAX(modified_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"'), "
      "       (ARRAY_AGG(op ORDER BY modified_at DESC))[1], "
      "       to_char(GREATEST(MAX(modified_at), (SELECT MAX(a.modified_at) FROM troe_attrs a WHERE a.entity_id = $1)) "
      "       AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"') "
      "FROM troe_entities WHERE entity_id = $1",
      1, NULL, idParam, NULL, NULL, 0);
    if (PQresultStatus(tRes) == PGRES_TUPLES_OK && PQntuples(tRes) > 0)
    {
      if (!PQgetisnull(tRes, 0, 0))
        corTreeChildAdd(root, corTreeString(corRest.kallocP, "createdAt",
                                   isoTrim(corAllocStrdup(&corRest.kalloc, PQgetvalue(tRes, 0, 0)))));
      if (!PQgetisnull(tRes, 0, 3))
        corTreeChildAdd(root, corTreeString(corRest.kallocP, "modifiedAt",
                                   isoTrim(corAllocStrdup(&corRest.kalloc, PQgetvalue(tRes, 0, 3)))));

      //
      // § 5.2.6.2: an Entity's deletedAt is used "in the temporal
      // representation of Entities". When the Entity's most recent row is its
      // deletion, that row's time - the same as modifiedAt above. Not a sysAttr
      // to strip: like an instance's deletedAt, it is what says the thing is gone.
      //
      if ((!PQgetisnull(tRes, 0, 1)) && (!PQgetisnull(tRes, 0, 2)) && (strcmp(PQgetvalue(tRes, 0, 2), "deleted") == 0))
        corTreeChildAdd(root, corTreeString(corRest.kallocP, "deletedAt",
                                   isoTrim(corAllocStrdup(&corRest.kalloc, PQgetvalue(tRes, 0, 1)))));
    }
    PQclear(tRes);
  }

  // Track min/max ts (in tCol axis) for Content-Range. ISO strings sort
  // lexically so straight strcmp is fine.
  const char* minIso = NULL;
  const char* maxIso = NULL;

  for (int r = 0; r < rowN; r++)
  {
    const char* attrName  = PQgetvalue(aRes, r, 0);
    int         attrKind  = (int) strtol(PQgetvalue(aRes, r, 1), NULL, 10);
    const char* dsId      = PQgetisnull(aRes, r, 2) ? NULL : PQgetvalue(aRes, r, 2);
    const char* modAtIso  = PQgetisnull(aRes, r, 3) ? NULL : PQgetvalue(aRes, r, 3);
    const char* obsAtIso  = PQgetisnull(aRes, r, 4) ? NULL : PQgetvalue(aRes, r, 4);

    // The chosen time-axis ISO for range tracking.
    const char* axisIso = (strcmp(tCol, "modified_at") == 0) ? modAtIso : obsAtIso;
    if (axisIso != NULL)
    {
      if (minIso == NULL || strcmp(axisIso, minIso) < 0) minIso = axisIso;
      if (maxIso == NULL || strcmp(axisIso, maxIso) > 0) maxIso = axisIso;
    }
    const char* opStr     = PQgetvalue(aRes, r, 5);
    const char* v_text    = PQgetisnull(aRes, r, 6)  ? NULL : PQgetvalue(aRes, r, 6);
    const char* v_number  = PQgetisnull(aRes, r, 7)  ? NULL : PQgetvalue(aRes, r, 7);
    const char* v_bool    = PQgetisnull(aRes, r, 8)  ? NULL : PQgetvalue(aRes, r, 8);
    const char* v_compnd  = PQgetisnull(aRes, r, 9)  ? NULL : PQgetvalue(aRes, r, 9);
    const char* subAttrs  = PQgetisnull(aRes, r, 10) ? NULL : PQgetvalue(aRes, r, 10);
    // Column indexes 11/12 are raw timestamps (referenced only by the inner
    // window-function ORDER BY); 13 is instance_id; 14 is created_at_iso.
    const char* instId    = PQgetisnull(aRes, r, 13) ? NULL : PQgetvalue(aRes, r, 13);
    const char* crAtIso   = PQgetisnull(aRes, r, 14) ? NULL : PQgetvalue(aRes, r, 14);
    const char* vDtIso    = PQgetisnull(aRes, r, 15) ? NULL : PQgetvalue(aRes, r, 15);   // a TemporalProperty's time

    CorNode* arr = corTreeLookup(root, attrName);
    if (arr == NULL)
    {
      arr = corTreeArray(corRest.kallocP, corAllocStrdup(&corRest.kalloc, attrName));
      corTreeChildAdd(root, arr);
    }
    else if (arr->type != CorArray)
    {
      //
      // A row named as an Entity member that is no Attribute - "createdAt",
      // "modifiedAt" - found that member, a string, and an instance added to
      // a string is a dead broker. No write path records such a row now; one
      // already in a database is skipped.
      //
      COR_W("timescale: '%s' of '%s' is no Attribute - history row skipped", attrName, entityId);
      continue;
    }

    CorNode* inst = corTreeObject(corRest.kallocP, NULL);
    corTreeChildAdd(inst, corTreeString(corRest.kallocP, "type", kindToTypeString(attrKind)));

    CorNode* subsP = NULL;                             // the sub-attributes, parsed once

    if ((subAttrs != NULL) && (subAttrs[0] != 0))
      subsP = corJsonParse(corJsonP, corAllocStrdup(&corRest.kalloc, subAttrs));

    // § 5.3.2.5: a deleted instance keeps the Attribute's type; its
    // value-field carries the NGSI-LD Null. LanguageProperty nulls take the
    // object form {"@none": "urn:ngsi-ld:null"} (§ 5.4.1).
    bool isDeleted = (strcmp(opStr, "deleted") == 0);

    if (isDeleted)
    {
      const char* vfn = kindValueFieldName(attrKind);
      if (attrKind == LdAttrLanguageProperty)
      {
        CorNode* lmP = corTreeObject(corRest.kallocP, vfn);
        corTreeChildAdd(lmP, corTreeString(corRest.kallocP, "@none", "urn:ngsi-ld:null"));
        corTreeChildAdd(inst, lmP);
      }
      else
        corTreeChildAdd(inst, corTreeString(corRest.kallocP, vfn, "urn:ngsi-ld:null"));
    }
    else if ((attrKind == LdAttrTemporalProperty) && (vDtIso != NULL))
    {
      //
      // A user-defined TemporalProperty: its time from v_datetime, rendered as its form ("@form", with the
      // sub-attributes) under the key of that form; "@form" itself is the store's - left out below
      //
      LdTemporalForm form = ldTemporalFormFromStore((subsP != NULL) ? corTreeLookup(subsP, "@form") : NULL);
      char*          text = (char*) corAlloc(&corRest.kalloc, 40);

      ldTemporalValueRender(form, ldIsoToNanoseconds(vDtIso), text);
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, ldTemporalKeyName(form), text));
    }
    else
    {
      const char* vfn = kindValueFieldName(attrKind);
      CorNode* vNode = makeValueNode(corJsonP, vfn, v_text, v_number, v_bool, v_compnd);
      if (vNode != NULL)
        corTreeChildAdd(inst, vNode);
    }

    // TS 104-176 § 6.4.5: createdAt / modifiedAt are sysAttrs and stripped by the
    // common renderHook when ?sysAttrs is not requested. We populate them
    // unconditionally so anything that runs BEFORE the strip — orderBy on
    // ?orderBy=name.createdAt, for instance — actually has values to sort
    // on. ldStripSysAttrs recurses into per-attribute instance arrays, so
    // these get cleaned up for non-sysAttr clients.
    // deletedAt is the marker that distinguishes a deletion-instance from
    // a regular one (§ 5.3.2.5) — it travels with the deleted row regardless
    // of sysAttrs (it's not in the strip list).
    if (crAtIso != NULL)
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, "createdAt", isoTrim(corAllocStrdup(&corRest.kalloc, crAtIso))));
    if (modAtIso != NULL)
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, "modifiedAt", isoTrim(corAllocStrdup(&corRest.kalloc, modAtIso))));
    if (isDeleted && modAtIso != NULL)
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, "deletedAt", isoTrim(corAllocStrdup(&corRest.kalloc, modAtIso))));
    if (obsAtIso != NULL)
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, "observedAt", isoTrim(corAllocStrdup(&corRest.kalloc, obsAtIso))));
    if (dsId != NULL && dsId[0] != 0)
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, "datasetId", corAllocStrdup(&corRest.kalloc, dsId)));
    if (instId != NULL)
      corTreeChildAdd(inst, corTreeString(corRest.kallocP, "instanceId", corAllocStrdup(&corRest.kalloc, instId)));

    {
      CorNode* parsed = subsP;
      if (parsed != NULL && parsed->type == CorObject)
      {
        // corTreeChildAdd sets the added node's ->next to NULL - the next one is taken first
        CorNode* sP = parsed->value.head;
        while (sP != NULL)
        {
          CorNode* nextP = sP->next;
          if ((sP->name == NULL) || (strcmp(sP->name, "@form") != 0))   // a TemporalProperty's form: the store's
            corTreeChildAdd(inst, sP);
          sP = nextP;
        }
      }
    }

    corTreeChildAdd(arr, inst);
  }

  // Accumulate range info for the caller (multi-entity unions, single-entity
  // takes its values straight). Only the first writer fills size — it stays
  // constant across entities for one request.
  // minIso / maxIso point straight into aRes' libpq-owned storage, so
  // corAllocStrdup BEFORE the PQclear that frees them.
  if (rangeOut != NULL)
  {
    if (hasMore)
      rangeOut->hasMore = true;

    if (minIso != NULL)
    {
      if (rangeOut->rangeStartIso == NULL || strcmp(minIso, rangeOut->rangeStartIso) < 0)
        rangeOut->rangeStartIso = isoTrim(corAllocStrdup(&corRest.kalloc, minIso));
    }
    if (maxIso != NULL)
    {
      if (rangeOut->rangeEndIso == NULL || strcmp(maxIso, rangeOut->rangeEndIso) > 0)
        rangeOut->rangeEndIso = isoTrim(corAllocStrdup(&corRest.kalloc, maxIso));
    }

    if ((rangeOut->size == 0) || budgetCut)            // cut: the page is the entity's K instances per attribute
      rangeOut->size = pageLimit;
  }

  PQclear(aRes);

  if ((bytesP != NULL) && budgetCut)
    *bytesP = budget;                                    // all of it, as far as the caller is concerned

  *treePP = root;
  return budgetCut ? TROE_BUDGET_CUT : TROE_OK;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalRetrieve - § 11.3.2 single-entity retrieve.
//
int timescaleEntityTemporalRetrieve(Tenant* tenantP, const char* entityId,
                                    TroeQueryFilter* fP, CorNode** resultPP,
                                    TroeRangeInfo* rangeOut)
{
  if (entityId == NULL || resultPP == NULL)
    return TROE_ERR;

  *resultPP = NULL;

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  //
  // The byte budget: the entity's instances cut to what fits (fewer per attribute, the temporal
  // pagination Link to the rest), or - not even one per attribute fits - nothing and budgetHit
  //
  int64_t budget = (fP != NULL) ? fP->maxBytes : 0;
  int     r      = buildEntityTemporalDocLocked(entityId, NULL, fP, resultPP, rangeOut, budget, true, NULL);

  if ((r == TROE_BUDGET_CUT) || (r == TROE_BUDGET_NO_FIT))
  {
    fP->budgetHit = true;
    r             = TROE_OK;                             // NO_FIT: *resultPP NULL - the caller refuses it
  }

  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return r;
}



// -----------------------------------------------------------------------------
//
// idsInClause - " AND entity_id IN ('a','b',...)" or "" when idV is empty.
//
static const char* idsInClause(char** idV, CorAlloc* kaP)
{
  if (idV == NULL || idV[0] == NULL)
    return "";

  int needed = 32;
  for (int i = 0; idV[i] != NULL; i++)
    needed += (int) strlen(idV[i]) * 2 + 4;

  char* buf = (char*) corAlloc(kaP, needed);
  int   p   = 0;
  corStrAppendf(buf, needed, &p, " AND entity_id IN (");

  for (int i = 0; idV[i] != NULL; i++)
  {
    if (i > 0) { buf[p++] = ','; }
    buf[p++] = '\'';
    for (const char* s = idV[i]; *s; s++)
    {
      if (*s == '\'') { buf[p++] = '\''; buf[p++] = '\''; }
      else            buf[p++] = *s;
    }
    buf[p++] = '\'';
  }
  buf[p++] = ')';
  buf[p]   = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// typesInClause - " AND entity_type && ARRAY['a','b',...]" or "" when empty.
//
// entity_type is a TEXT[] (an Entity may hold several types, § 5.2.6.4.2), so
// the filter is an array-OVERLAP test: the Entity matches when ANY of its types
// is among the requested ones. The GIN index on entity_type serves &&.
//
static const char* typesInClause(char** typeV, CorAlloc* kaP)
{
  if (typeV == NULL || typeV[0] == NULL)
    return "";

  int needed = 32;
  for (int i = 0; typeV[i] != NULL; i++)
    needed += (int) strlen(typeV[i]) * 2 + 4;

  char* buf = (char*) corAlloc(kaP, needed);
  int   p   = 0;
  corStrAppendf(buf, needed, &p, " AND entity_type && ARRAY[");

  for (int i = 0; typeV[i] != NULL; i++)
  {
    if (i > 0) { buf[p++] = ','; }
    buf[p++] = '\'';
    for (const char* s = typeV[i]; *s; s++)
    {
      if (*s == '\'') { buf[p++] = '\''; buf[p++] = '\''; }
      else            buf[p++] = *s;
    }
    buf[p++] = '\'';
  }
  buf[p++] = ']';
  buf[p]   = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// idPatternClause - " AND entity_id ~ '<pattern>'" or "".
//
static const char* idPatternClause(const char* idPattern, CorAlloc* kaP)
{
  if (idPattern == NULL || idPattern[0] == 0)
    return "";

  int   sz  = (int) strlen(idPattern) * 2 + 32;
  char* buf = (char*) corAlloc(kaP, sz);
  int   p   = 0;
  corStrAppendf(buf, sz, &p, " AND entity_id ~ '");
  for (const char* s = idPattern; *s; s++)
  {
    if (*s == '\'') { buf[p++] = '\''; buf[p++] = '\''; }
    else            buf[p++] = *s;
  }
  buf[p++] = '\'';
  buf[p]   = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// sqlQuotedAppend - 'text' at buf[pos], quotes doubled; the position after it
//
static int sqlQuotedAppend(char* buf, int pos, const char* text)
{
  buf[pos++] = '\'';
  for (const char* s = text; *s != 0; s++)
  {
    if (*s == '\'') buf[pos++] = '\'';
    buf[pos++] = *s;
  }
  buf[pos++] = '\'';

  return pos;
}



// -----------------------------------------------------------------------------
//
// selectorsClause - " AND (<selector> OR <selector> ...)" or "" without selectors: the query's EntitySelectors (a
// POST Query, § 5.2.6.6.3), an entity matching ONE of them - its ids (entity_id IN) or, without ids, its idPattern
// (entity_id ~), and its type selection: one of its groups, the entity's types holding all of the group's
// (entity_type @> ARRAY[...])
//
static const char* selectorsClause(LdEntitySelector* selV, int n, CorAlloc* kaP)
{
  if ((selV == NULL) || (n <= 0))
    return "";

  int needed = 16;

  for (int six = 0; six < n; six++)
  {
    LdEntitySelector* selP = &selV[six];

    needed += 64;
    for (int ix = 0; (selP->idV != NULL) && (selP->idV[ix] != NULL); ix++)
      needed += (int) strlen(selP->idV[ix]) * 2 + 4;
    if (selP->idPattern != NULL)
      needed += (int) strlen(selP->idPattern) * 2 + 32;
    for (int gix = 0; (selP->typeExpr != NULL) && (gix < selP->typeExpr->groupCount); gix++)
    {
      needed += 48;
      for (int tix = 0; tix < selP->typeExpr->groupV[gix].count; tix++)
        needed += (int) strlen(selP->typeExpr->groupV[gix].typeV[tix]) * 2 + 4;
    }
  }

  char* buf = (char*) corAlloc(kaP, needed);
  int   pos = 0;

  memcpy(&buf[pos], " AND (", sizeof(" AND (") - 1);
  pos += sizeof(" AND (") - 1;

  for (int six = 0; six < n; six++)
  {
    LdEntitySelector* selP = &selV[six];

    if (six > 0)
    {
      memcpy(&buf[pos], " OR ", sizeof(" OR ") - 1);
      pos += sizeof(" OR ") - 1;
    }

    memcpy(&buf[pos], "(TRUE", sizeof("(TRUE") - 1);
    pos += sizeof("(TRUE") - 1;

    if (selP->idV != NULL)
    {
      memcpy(&buf[pos], " AND entity_id IN (", sizeof(" AND entity_id IN (") - 1);
      pos += sizeof(" AND entity_id IN (") - 1;
      for (int ix = 0; selP->idV[ix] != NULL; ix++)
      {
        if (ix > 0) buf[pos++] = ',';
        pos = sqlQuotedAppend(buf, pos, selP->idV[ix]);
      }
      buf[pos++] = ')';
    }
    else if (selP->idPattern != NULL)
    {
      memcpy(&buf[pos], " AND entity_id ~ ", sizeof(" AND entity_id ~ ") - 1);
      pos += sizeof(" AND entity_id ~ ") - 1;
      pos = sqlQuotedAppend(buf, pos, selP->idPattern);
    }

    if (selP->typeExpr != NULL)
    {
      memcpy(&buf[pos], " AND (", sizeof(" AND (") - 1);
      pos += sizeof(" AND (") - 1;

      for (int gix = 0; gix < selP->typeExpr->groupCount; gix++)
      {
        LdTypeGroup* groupP = &selP->typeExpr->groupV[gix];

        if (gix > 0)
        {
          memcpy(&buf[pos], " OR ", sizeof(" OR ") - 1);
          pos += sizeof(" OR ") - 1;
        }

        memcpy(&buf[pos], "entity_type @> ARRAY[", sizeof("entity_type @> ARRAY[") - 1);
        pos += sizeof("entity_type @> ARRAY[") - 1;
        for (int tix = 0; tix < groupP->count; tix++)
        {
          if (tix > 0) buf[pos++] = ',';
          pos = sqlQuotedAppend(buf, pos, groupP->typeV[tix]);
        }
        memcpy(&buf[pos], "]::text[]", sizeof("]::text[]") - 1);
        pos += sizeof("]::text[]") - 1;
      }

      buf[pos++] = ')';
    }

    buf[pos++] = ')';
  }

  buf[pos++] = ')';
  buf[pos]   = 0;

  return buf;
}



// -----------------------------------------------------------------------------
//
// correlateQPred - rewrite a compiled q-predicate for use as a correlated
// subquery in the entity-selector. troeQTreeToSql emits the outer entity_id
// as the bind parameter $1 (its only parameter — value literals are inlined);
// for the set query we correlate it to the selector's row instead, i.e.
// replace every "$1" with "latest.entity_id".
//
static const char* correlateQPred(const char* qPred, CorAlloc* kaP)
{
  int   sz  = (int) strlen(qPred) + 64;   // "latest.entity_id" is longer than "$1"
  // Each "$1" (2 chars) grows to 16 chars → +14 per occurrence; bound generously.
  for (const char* s = qPred; *s != 0; s++)
    if (s[0] == '$' && s[1] == '1')
      sz += 16;

  char* buf = (char*) corAlloc(kaP, sz);
  int   p   = 0;
  for (const char* s = qPred; *s != 0; )
  {
    if (s[0] == '$' && s[1] == '1')
    {
      corStrAppendf(buf, sz, &p, "latest.entity_id");
      s += 2;
    }
    else
      buf[p++] = *s++;
  }
  buf[p] = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// sqlQuote - append `s` to buf as an escaped single-quoted SQL literal body
// (no surrounding quotes added). Doubles embedded single quotes.
//
static int sqlQuote(char* buf, int bufSize, int p, const char* s)
{
  for (const char* c = s; *c != 0 && p < bufSize - 2; c++)
  {
    if (*c == '\'') { buf[p++] = '\''; buf[p++] = '\''; }
    else            buf[p++] = *c;
  }
  return p;
}



// -----------------------------------------------------------------------------
//
// qWindowLiteral -
//
static const char* qWindowLiteral(const char* timerel, const char* timeAt, const char* endTimeAt,
                                  const char* tCol, const char* opPred, CorAlloc* kaP)
{
  int   sz  = 256 + (int) strlen(opPred) + ((timeAt != NULL) ? 2 * (int) strlen(timeAt) : 0) +
              ((endTimeAt != NULL) ? 2 * (int) strlen(endTimeAt) : 0);
  char* buf = (char*) corAlloc(kaP, sz);
  int   p   = 0;

  buf[0] = 0;

  if ((timerel != NULL) && (timeAt != NULL))
  {
    // § 7.2.6: before - timeAt exclusive; after - inclusive; between - [timeAt, endTimeAt)
    if (strcmp(timerel, "before") == 0)
      corStrAppendf(buf, sz, &p, " AND %s < '", tCol);
    else
      corStrAppendf(buf, sz, &p, " AND %s >= '", tCol);

    p  = sqlQuote(buf, sz, p, timeAt);
    corStrAppendf(buf, sz, &p, "'::timestamptz");

    if ((strcmp(timerel, "between") == 0) && (endTimeAt != NULL))
    {
      corStrAppendf(buf, sz, &p, " AND %s < '", tCol);
      p  = sqlQuote(buf, sz, p, endTimeAt);
      corStrAppendf(buf, sz, &p, "'::timestamptz");
    }
  }

  snprintf(buf + p, sz - p, "%s", opPred);

  return buf;
}



// -----------------------------------------------------------------------------
//
// geoRefGeometry - append the reference geometry SQL expression for the planar
// (::geometry) relations: ST_SetSRID(ST_GeomFromGeoJSON('{...}'), 4326). The
// GeoJSON is assembled from geometry-type + the raw coordinates array string,
// exactly as the generated column is built, so the comparison is like-for-like.
//
static int geoRefGeometry(char* buf, int sz, int p, const char* geometry, const char* coords)
{
  corStrAppendf(buf, sz, &p, "ST_SetSRID(ST_GeomFromGeoJSON('{\"type\":\"");
  p  = sqlQuote(buf, sz, p, geometry);
  corStrAppendf(buf, sz, &p, "\",\"coordinates\":");
  p  = sqlQuote(buf, sz, p, coords);
  corStrAppendf(buf, sz, &p, "}'), 4326)");
  return p;
}



// -----------------------------------------------------------------------------
//
// geoNearWithin - near;maxDistance: the geometry WITHIN the buffer around the reference, not only reaching into it
//
// § 7.2.4 and OGC 06-103r4, as geoMatch.c's geoInBuffer does it. A Point is, when ST_DWithin says so. Of any other
// geometry (x), against the reference (g): every vertex; then, when the reference is not a Point, points along its
// segments as well (a 50th of the distance apart, 10000 of them at most) - between two vertices near two parts of the
// reference, there may be one near neither - and no hole of the buffer in a polygon (a park, seen from the road all
// around it; looked for up to 500 km). Half of the earth's circumference reaches everything.
//
static int geoNearWithin(char* buf, int sz, int p, TroeQueryFilter* fP, const char* maxDistance)
{
  if (fP->geoMaxDistance >= 20037508)
    return p;

  corStrAppendf(buf, sz, &p, " AND (SELECT CASE WHEN GeometryType(x) = 'POINT' THEN true"
                             " WHEN EXISTS (SELECT 1 FROM ST_DumpPoints(x) AS d WHERE NOT ST_DWithin(d.geom::geography, g::geography, %s)) THEN false",
                maxDistance);

  if (strcmp(fP->geoGeometry, "Point") != 0)
  {
    corStrAppendf(buf, sz, &p, " WHEN EXISTS (SELECT 1 FROM ST_DumpPoints(ST_Segmentize(x, GREATEST(%s / 5566000, (ST_Length(x) + ST_Perimeter(x)) / 10000, 1e-7))) AS d"
                               " WHERE NOT ST_DWithin(d.geom::geography, g::geography, %s)) THEN false", maxDistance, maxDistance);

    if (fP->geoMaxDistance < 500000)
      corStrAppendf(buf, sz, &p, " WHEN ST_Dimension(x) = 2 AND EXISTS (SELECT 1 FROM ST_Dump(ST_Buffer(g::geography, %s * 1.003, 'quad_segs=32')::geometry) AS b,"
                                 " ST_DumpRings(b.geom) AS h WHERE h.path[1] > 0 AND ST_Intersects(h.geom, x)) THEN false", maxDistance);
  }

  corStrAppendf(buf, sz, &p, " ELSE true END FROM (SELECT ST_Force2D(geo::geometry) AS x, ");
  p  = geoRefGeometry(buf, sz, p, fP->geoGeometry, fP->geoCoordinates);
  corStrAppendf(buf, sz, &p, " AS g) AS near)");

  return p;
}



// -----------------------------------------------------------------------------
//
// geoPredicateCorrelated - § 11.3.3 geoquery as a correlated EXISTS.
//
// Restricts to entities that have a GeoProperty instance which (a) carries the
// queried geoproperty name, (b) falls within the temporal window (the same
// timePred/op restriction the instance-match uses), and (c) satisfies the
// georel against the reference geometry. ANY in-window instance that matches
// keeps the entity (§ 11.3.3) — the natural semantics of EXISTS.
//
// Relation mapping (parity with the broker-side GEOS matcher, geoMatch.c — the
// engine the temporal store used before this pushdown; PostGIS uses GEOS for
// these predicates, so results are identical):
//   near       → maxDistance: ST_DWithin(geo, ref, metres) and, for a geometry
//                that is not a Point, all of it within (geoNearWithin).
//                minDistance: NOT ST_DWithin(...). (geography; metres)
//   within     → ST_Within   (entity within reference)
//   contains   → ST_Contains (entity contains reference)
//   intersects → ST_Intersects
//   overlaps   → ST_Overlaps  (§ 7.2.4's OGC 06-103r4 overlap: equal dimension,
//                interiors meeting, neither containing the other. The mongoc
//                current-state store cannot express this and approximates it —
//                see bsonAppendGeoFilter — so it is the looser one there)
//   equals     → ST_Equals
//   disjoint   → ST_Disjoint
// The topological relations run on geo::geometry (planar) — the same plane GEOS
// works in. 2D only: Z is stored and returned (from v_compound) but ignored in
// the predicate, exactly as the current-state store does.
//
// Returns "" when there is nothing to push down.
//
static const char* geoPredicateCorrelated(TroeQueryFilter* fP, const char* tCol,
                                          const char* timePred, const char* opPred,
                                          CorAlloc* kaP)
{
  if (fP->geoRelType == LdGeoNone)
    return "";
  if (fP->geoGeometry == NULL || fP->geoCoordinates == NULL)
    return "";

  const char* geoProp = (fP->geoProperty != NULL) ? fP->geoProperty : "location";

  int   sz  = (int) strlen(geoProp) * 2
            + (int) strlen(fP->geoGeometry) * 6
            + (int) strlen(fP->geoCoordinates) * 6
            + (int) strlen(timePred) + (int) strlen(opPred) + 2048;

  //
  // The distances as text first, and their length in the size: a distance is the client's number, and "%f" of 1e308
  // is 309 digits - beyond any allowance
  //
  char* maxDistance = corAllocPrintf(kaP, "%f", fP->geoMaxDistance);
  char* minDistance = corAllocPrintf(kaP, "%f", fP->geoMinDistance);

  if ((maxDistance == NULL) || (minDistance == NULL))
    return NULL;

  sz += (int) strlen(maxDistance) * 6 + (int) strlen(minDistance);

  char* buf = (char*) corAlloc(kaP, sz);

  if (buf == NULL)
    return NULL;
  int   p   = 0;

  corStrAppendf(buf, sz, &p,
    " AND EXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = latest.entity_id"
    " AND attr_name = '");
  p  = sqlQuote(buf, sz, p, geoProp);
  corStrAppendf(buf, sz, &p, "' AND attr_kind = 3 AND geo IS NOT NULL%s%s", timePred, opPred);

  switch (fP->geoRelType)
  {
  case LdGeoNear:
    // geography column, spherical metres — matches the current-state 2dsphere.
    if (fP->geoMaxDistance >= 0)
    {
      corStrAppendf(buf, sz, &p, " AND ST_DWithin(geo, geography(");
      p  = geoRefGeometry(buf, sz, p, fP->geoGeometry, fP->geoCoordinates);
      corStrAppendf(buf, sz, &p, "), %s)", maxDistance);
      p  = geoNearWithin(buf, sz, p, fP, maxDistance);
    }
    if (fP->geoMinDistance >= 0)
    {
      corStrAppendf(buf, sz, &p, " AND NOT ST_DWithin(geo, geography(");
      p  = geoRefGeometry(buf, sz, p, fP->geoGeometry, fP->geoCoordinates);
      corStrAppendf(buf, sz, &p, "), %s)", minDistance);
    }
    break;

  case LdGeoWithin:
  case LdGeoContains:
  case LdGeoIntersects:
  case LdGeoOverlaps:
  case LdGeoEquals:
  case LdGeoDisjoint:
  {
    const char* fn = "ST_Intersects";
    switch (fP->geoRelType)
    {
      case LdGeoWithin:     fn = "ST_Within";     break;
      case LdGeoContains:   fn = "ST_Contains";   break;
      case LdGeoIntersects: fn = "ST_Intersects"; break;
      case LdGeoOverlaps:   fn = "ST_Overlaps";   break;
      case LdGeoEquals:     fn = "ST_Equals";     break;
      case LdGeoDisjoint:   fn = "ST_Disjoint";   break;
      default:                                    break;
    }
    corStrAppendf(buf, sz, &p, " AND %s(geo::geometry, ", fn);
    p  = geoRefGeometry(buf, sz, p, fP->geoGeometry, fP->geoCoordinates);
    corStrAppendf(buf, sz, &p, ")");
    break;
  }

  default:
    break;
  }

  corStrAppendf(buf, sz, &p, ")");
  buf[p] = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// AGGR_DECLINED - aggregatedDocsLocked cannot reproduce this aggregation
// exactly; the caller builds the raw-instance docs and the renderHook
// aggregates them, as for any query without aggrPushdown.
//
#define AGGR_DECLINED  2



// -----------------------------------------------------------------------------
//
// aggrNsToIso - epoch-ns to ISO 8601 (UTC), `.SSS` only when the milliseconds
// are non-zero.
//
// The bucket bounds must render exactly as ldToAggregatedValues renders them -
// the two paths answer the same query, depending only on where it was
// aggregated.
//
static char* aggrNsToIso(uint64_t ns, CorAlloc* kaP)
{
  char*     buf = (char*) corAlloc(kaP, 64);
  time_t    t   = (time_t) (ns / 1000000000ULL);
  long      ms  = (long) ((ns % 1000000000ULL) / 1000000);
  struct tm tmv;

  gmtime_r(&t, &tmv);

  if (ms == 0)
    snprintf(buf, 64, "%04d-%02d-%02dT%02d:%02d:%02dZ",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  else
    snprintf(buf, 64, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms);

  return buf;
}



// -----------------------------------------------------------------------------
//
// aggrPushdownOk - can this query be aggregated in SQL, with the very answer
// the renderHook would give?
//
// ldToAggregatedValues buckets the rendered observedAt/modifiedAt, which carry
// milliseconds (created_at/modified_at microseconds, truncated to ms when
// rendered as observedAt). SQL sees the microseconds. The two agree on every
// bucket as long as each bucket boundary sits on a whole millisecond - hence
// the ms alignment of timeAt and of the period. Calendar periods (months,
// years) have no constant width, so they stay with the renderHook, as do the
// createdAt/deletedAt axes (not the column the renderHook reads) and temporal
// pagination (which aggregates one page, not the window).
//
static bool aggrPushdownOk(TroeQueryFilter* fP)
{
  if (!fP->aggrPushdown || (fP->aggrMethodsV == NULL))                      return false;
  if ((fP->timerel == NULL) || (strcmp(fP->timerel, "between") != 0))       return false;
  if ((fP->timeAtNs == 0) || (fP->endTimeAtNs <= fP->timeAtNs))             return false;
  if ((fP->timeAtNs % 1000000) != 0)                                        return false;
  if ((fP->aggrPeriodMonths != 0) || ((fP->aggrPeriodNs % 1000000) != 0))   return false;
  if ((fP->lastN != 0) || (fP->firstN != 0) || (fP->offsetN != 0))          return false;

  const char* tp = fP->timeproperty;
  if ((tp != NULL) && (strcmp(tp, "observedAt") != 0) && (strcmp(tp, "modifiedAt") != 0))
    return false;

  return true;
}



// -----------------------------------------------------------------------------
//
// aggrPageIndex - index of entityId in the page (PQ result column 0), -1 if absent.
//
// Every result walked here is ORDER BY entity_id like the page, so the next
// match is almost always at or right after *hintP - which makes the walk
// linear. The wrap-around only guards against the two orders disagreeing.
//
static int aggrPageIndex(PGresult* pageRes, int pageN, const char* entityId, int* hintP)
{
  for (int n = 0; n < pageN; n++)
  {
    int i = (*hintP + n) % pageN;

    if (strcmp(PQgetvalue(pageRes, i, 0), entityId) == 0)
    {
      *hintP = i;
      return i;
    }
  }

  return -1;
}



// -----------------------------------------------------------------------------
//
// aggrTuple - [value, bucket-start, bucket-end]
//
static CorNode* aggrTuple(CorAlloc* allocP, double v, uint64_t startNs, uint64_t endNs)
{
  CorNode* tupleP = corTreeArray(allocP, NULL);

  corTreeChildAdd(tupleP, corTreeFloat(allocP, NULL, v));
  corTreeChildAdd(tupleP, corTreeString(allocP, NULL, aggrNsToIso(startNs, &corRest.kalloc)));
  corTreeChildAdd(tupleP, corTreeString(allocP, NULL, aggrNsToIso(endNs, &corRest.kalloc)));

  return tupleP;
}



// -----------------------------------------------------------------------------
//
// aggrAttribute - one dataset of an aggregated Attribute, from its bucket rows [r0, r1) of sRes, into wrapperP
//
// Same methods, same formulas and the same empty-bucket rules as
// ldToAggregatedValues::emitValueArray for a numeric Property. The wrapper is
// keyed by datasetId ({"@none": {...}, "urn:ds:1": {...}}): the storage shape, that
// ldEntityToApi unwraps back into a plain Attribute, or into an array of them -
// "separated by datasetId" (§ 5.3.2.7).
//
// sRes columns: 0 entity_id, 1 attr_name, 2 bucket start (epoch us), 3 total, 4 distinct, 5 sum, 6 sumsq, 7 min, 8 max, 9 ok,
//               10 dataset_id, 11 stddev
//
static void aggrAttribute(CorNode* wrapperP, PGresult* sRes, int r0, int r1, TroeQueryFilter* fP, CorAlloc* allocP)
{
  const char* datasetId = PQgetvalue(sRes, r0, 10);
  bool        isDefault = (datasetId[0] == 0);
  CorNode*    attrP     = corTreeObject(allocP, (isDefault == true) ? "@none" : corAllocStrdup(&corRest.kalloc, datasetId));

  corTreeChildAdd(attrP, corTreeString(allocP, "type", "Property"));

  bool     zeroPeriod = (fP->aggrPeriodNs == 0);
  uint64_t endNs      = fP->endTimeAtNs;

  for (int m = 0; fP->aggrMethodsV[m] != NULL; m++)
  {
    const char* method = fP->aggrMethodsV[m];
    CorNode*    arrP   = corTreeArray(allocP, method);

    for (int r = r0; r < r1; r++)
    {
      uint64_t  bStart  = (uint64_t) strtoll(PQgetvalue(sRes, r, 2), NULL, 10) * 1000;
      double    n       = strtod(PQgetvalue(sRes, r, 3), NULL);
      double    sum     = strtod(PQgetvalue(sRes, r, 5), NULL);
      double    sumsq   = strtod(PQgetvalue(sRes, r, 6), NULL);
      uint64_t  bEnd    = zeroPeriod ? endNs : bStart + fP->aggrPeriodNs;
      double    v;

      if (bEnd > endNs)   // clipped to the explicit endTimeAt
        bEnd = endNs;

      if      ((strcmp(method, "totalCount") == 0) || (strcmp(method, "count") == 0))  v = n;
      else if (strcmp(method, "distinctCount") == 0)                                  v = strtod(PQgetvalue(sRes, r, 4), NULL);
      else if (strcmp(method, "sum")           == 0)                                  v = sum;
      else if (strcmp(method, "sumsq")         == 0)                                  v = sumsq;
      else if (strcmp(method, "avg")           == 0)                                  v = sum / n;
      else if (strcmp(method, "min")           == 0)                                  v = strtod(PQgetvalue(sRes, r, 7), NULL);
      else if (strcmp(method, "max")           == 0)                                  v = strtod(PQgetvalue(sRes, r, 8), NULL);
      else if (strcmp(method, "stddev")        == 0)
      {
        if (n < 2)
          continue;

        v = strtod(PQgetvalue(sRes, r, 11), NULL);
      }
      else
        continue;

      corTreeChildAdd(arrP, aggrTuple(allocP, v, bStart, bEnd));
    }

    corTreeChildAdd(attrP, arrP);
  }

  corTreeChildAdd(wrapperP, attrP);
}



// -----------------------------------------------------------------------------
//
// aggregatedDocsLocked - the page's EntityTemporal docs, already aggregated.
//
// Three statements for the whole page, where the raw-instance path runs three
// PER ENTITY and ships every instance to the broker: the Entities' system
// timestamps, and one GROUP BY (entity, attribute, dataset, bucket) that leaves only the
// accumulators - count, distinct count, sum, sum of squares, min, max, stddev - to cross
// the wire. The methods are computed from those exactly as ldToAggregatedValues
// computes them.
//
// Returns AGGR_DECLINED when any instance in the window is something other than
// a Number or Boolean Property value (strings, compounds, Relationships,
// deletions, ...) or when an attribute holds more instances than the instance
// cap - that path aggregates only the capped page. The caller then takes the
// raw-instance path for the whole request.
//
static int aggregatedDocsLocked(PGresult*        pageRes,
                                int              pageN,
                                TroeQueryFilter* fP,
                                const char*      whereTail,
                                int              nParams,
                                const char**     paramV,
                                CorNode*         arrP,
                                TroeRangeInfo*   rangeOut)
{
  if (pageN == 0)
    return TROE_OK;

  char** idV = (char**) corAlloc(&corRest.kalloc, (pageN + 1) * sizeof(char*));
  for (int i = 0; i < pageN; i++)
    idV[i] = PQgetvalue(pageRes, i, 0);
  idV[pageN] = NULL;

  const char* idPred      = idsInClause(idV, &corRest.kalloc);
  const char* tCol        = timeColumn(fP->timeproperty);
  int         instanceCap = (fP->instanceCap > 0) ? fP->instanceCap : (timescaleInstanceCap > 0 ? timescaleInstanceCap : TROE_DEFAULT_INSTANCE_CAP);

  //
  // The bucket, as its start: date_bin with timeAt as origin is exactly the
  // renderHook's timeAt + k * period. Plain postgres (14+), as this plugin also
  // runs without the TimescaleDB extension - time_bucket is the same thing,
  // only not always there. Zero period: one bucket, starting at timeAt.
  //
  char bucketExpr[160];
  if (fP->aggrPeriodNs == 0)
    snprintf(bucketExpr, sizeof(bucketExpr), "$1::timestamptz");
  else
    snprintf(bucketExpr, sizeof(bucketExpr), "date_bin('%llu microseconds'::interval, %s, $1::timestamptz)",
             (unsigned long long) (fP->aggrPeriodNs / 1000), tCol);

  //
  // COUNT(DISTINCT) only when asked for: it sorts every instance and keeps the
  // query from running in parallel - five times the cost of all the rest.
  //
  bool distinct = false;
  for (int m = 0; fP->aggrMethodsV[m] != NULL; m++)
  {
    if (strcmp(fP->aggrMethodsV[m], "distinctCount") == 0)
      distinct = true;
  }

  //
  // num: the value as the renderHook's numeric accumulator sees it - a Boolean
  // counts as 1 / 0 (§ 5.3.2.7). ok: the instance is one of those two kinds.
  // STDDEV_POP: from the sums, the difference of two large numbers loses the digits of a small deviation.
  //
  // SUM adds in whatever order the scan (or the parallel workers) deliver, the
  // renderHook in time order - floating point, so a sum can differ in its last
  // bit. Forcing the order (SUM(num ORDER BY ...)) would forbid the parallel
  // plan, which is most of the gain.
  //
  int   sSize = (int) strlen(idPred) + (int) strlen(whereTail) + 2048;
  char* sSql  = (char*) corAlloc(&corRest.kalloc, sSize);

  snprintf(sSql, sSize,
    "SELECT entity_id, attr_name, (EXTRACT(EPOCH FROM bucket) * 1000000)::bigint, COUNT(*), %s, SUM(num), SUM(num * num), MIN(num), MAX(num), BOOL_AND(ok), dataset_id, STDDEV_POP(num) "
    "FROM (SELECT entity_id, attr_name, dataset_id, %s AS bucket, "
    "             COALESCE(v_number, CASE WHEN v_bool THEN 1.0::float8 WHEN NOT v_bool THEN 0.0::float8 END) AS num, "
    "             (attr_kind = %d AND op <> 'deleted' AND v_compound IS NULL AND (v_number IS NOT NULL OR v_bool IS NOT NULL)) AS ok "
    "      FROM troe_attrs WHERE TRUE%s%s) s "
    "GROUP BY entity_id, attr_name, dataset_id, bucket "
    "ORDER BY entity_id, attr_name, dataset_id, bucket",
    distinct ? "COUNT(DISTINCT num)" : "0", bucketExpr, LdAttrProperty, idPred, whereTail);

  PGresult* sRes = PQexecParams(timescaleConn, sSql, nParams, NULL, (nParams > 0) ? paramV : NULL, NULL, NULL, 0);
  if (PQresultStatus(sRes) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: aggregation SELECT failed: %s", PQerrorMessage(timescaleConn));
    PQclear(sRes);
    return TROE_ERR;
  }

  int rowN = PQntuples(sRes);

  // Anything the renderHook would aggregate differently: decline, before any doc is built
  {
    long long   attrTotal = 0;
    const char* prevE     = NULL;
    const char* prevA     = NULL;

    for (int r = 0; r < rowN; r++)
    {
      if (PQgetvalue(sRes, r, 9)[0] != 't')
      {
        PQclear(sRes);
        return AGGR_DECLINED;
      }

      const char* e = PQgetvalue(sRes, r, 0);
      const char* a = PQgetvalue(sRes, r, 1);

      if ((prevE == NULL) || (strcmp(e, prevE) != 0) || (strcmp(a, prevA) != 0))
        attrTotal = 0;

      attrTotal += strtoll(PQgetvalue(sRes, r, 3), NULL, 10);
      if (attrTotal > instanceCap)
      {
        PQclear(sRes);
        return AGGR_DECLINED;
      }

      prevE = e;
      prevA = a;
    }
  }

  // The Entities' system timestamps - see buildEntityTemporalDocLocked
  int   tSize = (int) strlen(idPred) + 1024;
  char* tSql  = (char*) corAlloc(&corRest.kalloc, tSize);

  snprintf(tSql, tSize,
    "SELECT entity_id, "
    "       to_char(MIN(modified_at) FILTER (WHERE op = 'created') AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"'), "
    "       to_char(MAX(modified_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"'), "
    "       (ARRAY_AGG(op ORDER BY modified_at DESC))[1], "
    "       to_char(GREATEST(MAX(modified_at), (SELECT MAX(a.modified_at) FROM troe_attrs a WHERE a.entity_id = troe_entities.entity_id)) "
    "       AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"') "
    "FROM troe_entities WHERE TRUE%s GROUP BY entity_id ORDER BY entity_id",
    idPred);

  PGresult* tRes = PQexecParams(timescaleConn, tSql, 0, NULL, NULL, NULL, NULL, 0);
  if (PQresultStatus(tRes) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: entity-timestamps SELECT failed: %s", PQerrorMessage(timescaleConn));
    PQclear(tRes);
    PQclear(sRes);
    return TROE_ERR;
  }

  CorAlloc* allocP = corRest.kallocP;
  CorNode** docV   = (CorNode**) corAlloc(&corRest.kalloc, pageN * sizeof(CorNode*));
  int       hint   = 0;

  for (int i = 0; i < pageN; i++)
  {
    CorNode* docP = corTreeObject(allocP, NULL);

    corTreeChildAdd(docP, corTreeString(allocP, "id", corAllocStrdup(&corRest.kalloc, PQgetvalue(pageRes, i, 0))));

    if (!PQgetisnull(pageRes, i, 1))
    {
      CorNode* typeNodeP = typeNodeFromJson(corAllocStrdup(&corRest.kalloc, PQgetvalue(pageRes, i, 1)), corRest.corJsonP, &corRest.kalloc);
      if (typeNodeP != NULL)
        corTreeChildAdd(docP, typeNodeP);
    }

    docV[i] = docP;
  }

  for (int r = 0; r < PQntuples(tRes); r++)
  {
    int i = aggrPageIndex(pageRes, pageN, PQgetvalue(tRes, r, 0), &hint);
    if (i < 0)
      continue;

    if (!PQgetisnull(tRes, r, 1))
      corTreeChildAdd(docV[i], corTreeString(allocP, "createdAt", isoTrim(corAllocStrdup(&corRest.kalloc, PQgetvalue(tRes, r, 1)))));
    if (!PQgetisnull(tRes, r, 4))
      corTreeChildAdd(docV[i], corTreeString(allocP, "modifiedAt", isoTrim(corAllocStrdup(&corRest.kalloc, PQgetvalue(tRes, r, 4)))));
    if (!PQgetisnull(tRes, r, 2) && !PQgetisnull(tRes, r, 3) && (strcmp(PQgetvalue(tRes, r, 3), "deleted") == 0))
      corTreeChildAdd(docV[i], corTreeString(allocP, "deletedAt", isoTrim(corAllocStrdup(&corRest.kalloc, PQgetvalue(tRes, r, 2)))));
  }
  PQclear(tRes);

  // One Attribute per (entity, attr_name) run of bucket rows, in it one object per run of its dataset_id
  bool* hasAttrsV = (bool*) corAlloc(&corRest.kalloc, pageN * sizeof(bool));
  memset(hasAttrsV, 0, pageN * sizeof(bool));

  hint = 0;
  for (int r0 = 0; r0 < rowN; )
  {
    const char* e  = PQgetvalue(sRes, r0, 0);
    const char* a  = PQgetvalue(sRes, r0, 1);
    int         r1 = r0 + 1;

    while ((r1 < rowN) && (strcmp(PQgetvalue(sRes, r1, 0), e) == 0) && (strcmp(PQgetvalue(sRes, r1, 1), a) == 0))
      r1++;

    int i = aggrPageIndex(pageRes, pageN, e, &hint);
    if (i >= 0)
    {
      CorNode* wrapperP = corTreeObject(allocP, corAllocStrdup(&corRest.kalloc, a));

      for (int d0 = r0, d1; d0 < r1; d0 = d1)
      {
        for (d1 = d0 + 1; (d1 < r1) && (strcmp(PQgetvalue(sRes, d1, 10), PQgetvalue(sRes, d0, 10)) == 0); d1++)
          ;
        aggrAttribute(wrapperP, sRes, d0, d1, fP, allocP);
      }

      corTreeChildAdd(docV[i], wrapperP);
      hasAttrsV[i] = true;
    }

    r0 = r1;
  }
  PQclear(sRes);

  // Page order; an Entity without an Attribute in the window is left out, as in the raw path
  for (int i = 0; i < pageN; i++)
  {
    if (hasAttrsV[i])
      corTreeChildAdd(arrP, docV[i]);
  }

  if (rangeOut->size == 0)
    rangeOut->size = instanceCap;

  rangeOut->aggregated = true;
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// existsMany - is q more than 16 subqueries (EXISTS)?
//
// PostgreSQL makes a join of every EXISTS that is ANDed at the top of a WHERE, and plans the joins against each other: the
// plan of 128 took 2 seconds, of 256 26 seconds, of 512 more than 2 GB. "(...) IS TRUE" around them keeps them what they
// are, subqueries tested entity by entity. Of a few the joins are the better plan.
//
static bool existsMany(const char* sql)
{
  int n = 0;

  for (const char* p = strstr(sql, "EXISTS"); p != NULL; p = strstr(&p[6], "EXISTS"))
  {
    if (++n > 16)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalQuery - § 11.3.3 multi-entity query.
//
// One set query selects exactly the matching entities — entity-level
// selectors (id / idPattern / type), a correlated EXISTS that the entity
// has at least one instance inside the time window (timerel / attrs /
// datasetId / timeproperty), and the correlated q predicate — paginated
// server-side (ORDER BY entity_id, LIMIT/OFFSET). Only the page's entities
// have their EntityTemporal doc built. ?count adds a COUNT(*) over the same
// WHERE for NGSILD-Results-Count.
//
int timescaleEntityTemporalQuery(Tenant* tenantP, TroeQueryFilter* fP,
                                 CorNode** resultPP, TroeRangeInfo* rangeOut)
{
  if (fP == NULL || resultPP == NULL)
    return TROE_ERR;

  *resultPP = NULL;
  rangeOut->entityCount = -1;     // not computed unless ?count

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  CorAlloc* allocP = corRest.kallocP;
  CorNode* arrP  = corTreeArray(allocP, NULL);

  // limitGiven distinguishes an explicit limit=0 (count-only page) from an
  // absent limit (broker default). limit=0 → fetch LIMIT 1 (to set
  // moreEntities) but build 0 docs; the COUNT(*) still runs under ?count.
  int limit  = fP->limitGiven ? fP->limit : 1000;
  int offset = (fP->offset > 0) ? fP->offset : 0;

  // Entity-level selectors.
  const char* idClause      = idsInClause(fP->idV, &corRest.kalloc);
  const char* typeClause    = typesInClause(fP->typeV, &corRest.kalloc);
  const char* patternClause = idPatternClause(fP->idPattern, &corRest.kalloc);

  //
  // Several EntitySelectors (a POST Query): typeClause holds all their types in OR (a superset); the selectors decide
  //
  if (fP->selectorCount > 0)
  {
    const char* selClause = selectorsClause(fP->selectorV, fP->selectorCount, &corRest.kalloc);
    int         pLen      = strlen(patternClause);
    int         sLen      = strlen(selClause);
    char*       both      = (char*) corAlloc(&corRest.kalloc, pLen + sLen + 1);

    memcpy(both, patternClause, pLen);
    memcpy(&both[pLen], selClause, sLen + 1);
    patternClause = both;
  }

  // Instance-match predicate (mirrors buildEntityTemporalDocLocked's attr
  // query): timerel window on the timeproperty column, attrs/datasetId
  // IN-clauses, and the createdAt/deletedAt op restriction. timeAt/endTimeAt
  // bind to the selector's $1/$2.
  const char* timeProp = fP->timeproperty;
  const char* tCol     = timeColumn(timeProp);
  const char* opPred   = "";
  if (timeProp != NULL && strcmp(timeProp, "createdAt") == 0)
    opPred = " AND op = 'created'";
  else if (timeProp != NULL && strcmp(timeProp, "deletedAt") == 0)
    opPred = " AND op = 'deleted'";
  const char* attrPred = attrsInClause(fP->attrV, &corRest.kalloc);
  const char* dsPred   = datasetIdsInClause(fP->datasetIdV, &corRest.kalloc);

  const char* timePred = "";
  int         nParams  = 0;
  const char* paramV[2];
  if (fP->timerel != NULL)
  {
    if (strcmp(fP->timerel, "before") == 0)
    {
      char* b = (char*) corAlloc(&corRest.kalloc, 64);
      snprintf(b, 64, " AND %s < $1::timestamptz", tCol);
      timePred = b; paramV[0] = fP->timeAtIso; nParams = 1;
    }
    else if (strcmp(fP->timerel, "after") == 0)
    {
      char* b = (char*) corAlloc(&corRest.kalloc, 64);
      snprintf(b, 64, " AND %s >= $1::timestamptz", tCol);
      timePred = b; paramV[0] = fP->timeAtIso; nParams = 1;
    }
    else if (strcmp(fP->timerel, "between") == 0)
    {
      char* b = (char*) corAlloc(&corRest.kalloc, 96);
      snprintf(b, 96, " AND %s >= $1::timestamptz AND %s < $2::timestamptz", tCol, tCol);
      timePred = b; paramV[0] = fP->timeAtIso; paramV[1] = fP->endTimeAtIso; nParams = 2;
    }
  }

  // Correlated q predicate (entity-level precondition) - over the instances in
  // the window: the window's own bind parameters, in the same statement.
  const char* qCorr = "";
  if (fP->qSqlPredicate != NULL)
  {
    int         wsz = (int) (strlen(timePred) + strlen(opPred)) + 1;
    char*       win = (char*) corAlloc(&corRest.kalloc, wsz);

    snprintf(win, wsz, "%s%s", timePred, opPred);

    // Correlate first: the window's own $1 is timeAt, not the entity id
    const char* c  = qWindowed(correlateQPred(fP->qSqlPredicate, &corRest.kalloc), win, &corRest.kalloc);

    qCorr = corAllocPrintf(&corRest.kalloc, (existsMany(c) == true) ? " AND (%s) IS TRUE" : " AND %s", c);
  }

  //
  // The entities q can match, from the indexes that serve its terms (timescaleValueIndexes.c): the latest rows of
  // those only - without such an index, of every entity, each then checked by q
  //
  const char* candidates = "";
#if COR_FEATURE_DB_INDEXES
  if (fP->qSqlPredicate != NULL)
  {
    const char* cand = timescaleValueIndexesCandidates(timescaleConn, tenantP, fP, &corRest.kalloc);

    if (cand != NULL)
    {
      int         wsz = (int) (strlen(timePred) + strlen(opPred)) + 1;
      char*       win = (char*) corAlloc(&corRest.kalloc, wsz);

      snprintf(win, wsz, "%s%s", timePred, opPred);

      const char* c  = qWindowed(cand, win, &corRest.kalloc);

      candidates = corAllocPrintf(&corRest.kalloc, (existsMany(c) == true) ? " WHERE (%s) IS TRUE" : " WHERE %s", c);
    }
  }
#endif

  // Correlated geo predicate (§ 11.3.3) — pushes ?georel near into SQL.
  const char* geoPred = geoPredicateCorrelated(fP, tCol, timePred, opPred, &corRest.kalloc);

  if (geoPred == NULL)                                 // a geometry beyond the allocator (256 KiB)
  {
    COR_E("timescale: no room for the geo-query predicate");
    return TROE_ERR;
  }

  //
  // An Entity's own createdAt, modifiedAt and deletedAt are Temporal Properties a temporal query tests (§ 7.2.6):
  // an entity with a life event (troe_entities: created / replaced / deleted) on the axis in the window is in the
  // answer with no instance there too - createdAt its creations, deletedAt its deletions, modifiedAt every one.
  // An Entity has no observedAt: on that axis only the instances select.
  //
  // The page query returns it as its third column (life): such an entity is answered with no attribute too.
  //
  const char* lifePred = "";
  const char* lifeCol  = "false";
  if ((timeProp != NULL) && (strcmp(timeProp, "observedAt") != 0))
  {
    int   lSize = (int) (strlen(timePred) + strlen(opPred)) + 128;
    char* colP  = (char*) corAlloc(&corRest.kalloc, lSize);
    char* predP = (char*) corAlloc(&corRest.kalloc, lSize + 8);

    snprintf(colP, lSize, "EXISTS (SELECT 1 FROM troe_entities le WHERE le.entity_id = latest.entity_id%s%s)", timePred, opPred);
    snprintf(predP, lSize + 8, " OR %s", colP);
    lifeCol  = colP;
    lifePred = predP;
  }

  // WHERE body shared by the page query and the count query.
  char* where = corAllocPrintf(&corRest.kalloc,
    "FROM (SELECT DISTINCT ON (entity_id) entity_id, entity_type, modified_at "
    "FROM troe_entities%s ORDER BY entity_id, modified_at DESC) latest "
    "WHERE TRUE%s%s%s "
    "AND (EXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = latest.entity_id%s%s%s%s)%s)%s%s",
    candidates, idClause, typeClause, patternClause, timePred, opPred, attrPred, dsPred, lifePred, qCorr, geoPred);

  // Page query — fetch limit+1 so we can tell whether more entities remain.
  char* pageSql = corAllocPrintf(&corRest.kalloc,
    "SELECT entity_id, array_to_json(entity_type)::text, %s %s ORDER BY entity_id LIMIT %d OFFSET %d",
    lifeCol, where, limit + 1, offset);

  COR_T(CtTroeSql, "entity selector: %s", pageSql);
  PROBE_SET("timescale.entitySelector", (candidates[0] != 0)? "candidates" : "every entity");

  PGresult* eRes = PQexecParams(timescaleConn, pageSql, nParams, NULL,
                                (nParams > 0) ? paramV : NULL, NULL, NULL, 0);
  if (PQresultStatus(eRes) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: entity-selector SELECT failed: %s", PQerrorMessage(timescaleConn));
    PQclear(eRes);
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_ERR;
  }

  int rowN  = PQntuples(eRes);
  int pageN = (rowN > limit) ? limit : rowN;     // the extra row only signals "more"
  rangeOut->moreEntities = (rowN > limit);

  // § 5.3.2.7 aggregatedValues aggregated here, in SQL - else the raw instances, one Entity at a time
  int aggrRc = AGGR_DECLINED;

  if (aggrPushdownOk(fP))
  {
    const char* rowPred  = "";
    if (fP->qRowPredicate != NULL)                // § 11.3.3: only the instances that meet q are aggregated
    {
      int   sz = (int) strlen(fP->qRowPredicate) + 8;
      char* b  = (char*) corAlloc(&corRest.kalloc, sz);
      snprintf(b, sz, " AND %s", fP->qRowPredicate);
      rowPred = b;
    }

    int   tailSize = (int) (strlen(timePred) + strlen(opPred) + strlen(attrPred) + strlen(dsPred) + strlen(rowPred)) + 1;
    char* tail     = (char*) corAlloc(&corRest.kalloc, tailSize);

    snprintf(tail, tailSize, "%s%s%s%s%s", timePred, opPred, attrPred, dsPred, rowPred);

    aggrRc = aggregatedDocsLocked(eRes, pageN, fP, tail, nParams, paramV, arrP, rangeOut);
    if (aggrRc == TROE_ERR)
    {
      PQclear(eRes);
      timescaleConn = NULL;
      timescaleConnRelease(cP);
      return TROE_ERR;
    }

#if COR_FEATURE_RESPONSE_BUDGET
    //
    // The byte budget over aggregated Entities: a bucket per period is no longer an instance that can
    // be cut, so each Entity whole or not at all, measured as rendered - after the store's aggregation,
    // which holds a few values per bucket rather than the instances. The page ends before the one
    // that does not fit; a first one that does not is refused by the caller (budgetHit, nothing).
    //
    if ((aggrRc != AGGR_DECLINED) && (fP->maxBytes > 0))
    {
      int64_t sum = 0;
      int     ix  = 0;

      for (CorNode* docP = arrP->value.head; docP != NULL; docP = docP->next, ix++)
      {
        sum += corJsonFastRenderSize(docP);

        if (sum > fP->maxBytes)
        {
          fP->budgetHit          = true;
          // Where the page stops in the result set: this Entity's position (one without an Attribute in the window is not in arrP)
          CorNode* idP  = corTreeLookup(docP, "id");
          int      hint = 0;
          int      pos  = ((idP != NULL) && (idP->type == CorString)) ? aggrPageIndex(eRes, pageN, idP->value.s, &hint) : -1;

          fP->budgetFetched      = (pos >= 0) ? pos : ix;
          rangeOut->moreEntities = true;

          // Cut the array before docP
          if (ix == 0)
          {
            arrP->value.head = NULL;
            arrP->value.tail = NULL;
          }
          else
          {
            CorNode* prevP = arrP->value.head;
            for (int j = 1; j < ix; j++)
              prevP = prevP->next;
            prevP->next = NULL;
            arrP->value.tail = prevP;
          }
          break;
        }
      }
    }
#endif
  }

  //
  // The byte budget (TroeQueryFilter.maxBytes): each entity whole or not at all, in the page's order -
  // the page ends before the one that does not fit. Only the first entity of the page may instead be
  // cut to fewer instances per attribute (it then ends the page): a page of whole entities can always
  // go on where it stopped, an entity on its own cannot be skipped.
  //
  int64_t budget    = fP->maxBytes;
  int64_t budgetSum = 0;

  for (int r = 0; (aggrRc == AGGR_DECLINED) && (r < pageN); r++)
  {
    const char* entityId   = corAllocStrdup(&corRest.kalloc, PQgetvalue(eRes, r, 0));
    const char* entityType = PQgetisnull(eRes, r, 1) ? NULL : corAllocStrdup(&corRest.kalloc, PQgetvalue(eRes, r, 1));
    bool        life       = (PQgetisnull(eRes, r, 2) == false) && (PQgetvalue(eRes, r, 2)[0] == 't');

    if (fP->idsOnly)                                   // an EntityMap's ids - the selector chose the entity, its history is not read
    {
      CorNode* docP = corTreeObject(allocP, NULL);
      corTreeChildAdd(docP, corTreeString(allocP, "id", entityId));
      corTreeChildAdd(arrP, docP);
      continue;
    }

    CorNode* docP       = NULL;
    int64_t  docBytes   = 0;
    bool     first      = (arrP->value.head == NULL);
    int64_t  remaining  = (budget > 0) ? ((budget > budgetSum) ? budget - budgetSum : 1) : 0;
    int      rc         = buildEntityTemporalDocLocked(entityId, entityType, fP, &docP, rangeOut, remaining, first, &docBytes);

    if (rc == TROE_ERR)
    {
      PQclear(eRes);
      timescaleConn = NULL;
      timescaleConnRelease(cP);
      return TROE_ERR;
    }

    if (rc == TROE_BUDGET_NO_FIT)                      // the page ends before this entity
    {
      fP->budgetHit          = true;
      fP->budgetFetched      = r;
      rangeOut->moreEntities = true;
      break;
    }

    if (rc == TROE_BUDGET_CUT)                         // the first entity, cut - and the page ends with it
    {
      fP->budgetHit     = true;
      fP->budgetFetched = r + 1;
      if (r + 1 < pageN)
        rangeOut->moreEntities = true;
      corTreeChildAdd(arrP, docP);
      break;
    }

    budgetSum += docBytes;

    if (rc != TROE_OK || docP == NULL)
      continue;

    // The selector already guarantees matching content; this guards only the
    // pathological case where a large per-attribute offsetN pages out every
    // instance, leaving an empty doc.
    bool hasAttrs = false;
    for (CorNode* c = docP->value.head; c != NULL; c = c->next)
    {
      if (c->name == NULL)                         continue;
      if (ldTermId(c) == CorTermId)          continue;
      if (ldTermId(c) == CorTermType)        continue;
      if (ldTermId(c) == CorTermScope)       continue;
      if (ldTermId(c) == CorTermCreatedAt)   continue;
      if (ldTermId(c) == CorTermModifiedAt)  continue;
      hasAttrs = true;
      break;
    }
    if ((hasAttrs == false) && (life == false))
      continue;

    corTreeChildAdd(arrP, docP);
  }

  PQclear(eRes);

  // § 6.4.6 count — total matching entities over the same WHERE (no LIMIT).
  if (fP->count)
  {
    char* countSql = corAllocPrintf(&corRest.kalloc, "SELECT COUNT(*) %s", where);

    PGresult* nRes = PQexecParams(timescaleConn, countSql, nParams, NULL,
                                  (nParams > 0) ? paramV : NULL, NULL, NULL, 0);
    if (PQresultStatus(nRes) == PGRES_TUPLES_OK && PQntuples(nRes) > 0)
      rangeOut->entityCount = strtol(PQgetvalue(nRes, 0, 0), NULL, 10);
    else
      COR_E("timescale: entity-count SELECT failed: %s", PQerrorMessage(timescaleConn));
    PQclear(nRes);
  }

  timescaleConn = NULL;
  timescaleConnRelease(cP);

  *resultPP = arrP;
  return TROE_OK;
}
