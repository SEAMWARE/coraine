//
// FILE            troeQTreeToSql.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stddef.h>                                   // NULL
#include <stdio.h>                                    // snprintf
#include <time.h>                                      // gmtime_r, struct tm
#include <string.h>                                   // strlen, memcpy, strchr, strrchr
#include <stdbool.h>                                  // bool
#include <stdlib.h>                                   // strtod

#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corAlloc/corAllocPrintf.h"                 // corAllocPrintf

#include "corNgsild/LdQ.h"                             // LdQNode
#include "corNgsild/ldTemporalValue.h"                  // ldTemporalValueParse, LdTemporalTime
#include "corNgsild/ldCheckDateTime.h"                  // ldIsoToNanoseconds

#include "troe/troeQTreeToSql.h"                      // Own interface



// -----------------------------------------------------------------------------
//
// opSqlSymbol - LdQOperator → SQL operator string. NULL if unsupported.
//
static const char* opSqlSymbol(LdQOperator op)
{
  switch (op)
  {
    case LdQEqual:      return "=";
    case LdQUnequal:    return "<>";
    case LdQGreater:    return ">";
    case LdQLess:       return "<";
    case LdQGreaterEq:  return ">=";
    case LdQLessEq:     return "<=";
    default:            return NULL;  // pattern, etc.
  }
}



// -----------------------------------------------------------------------------
//
// escapeSqlLit - copy s to dst escaping single quotes as ''. Returns chars written.
//
static int escapeSqlLit(const char* s, char* dst, int max)
{
  int n = 0;
  for (const char* p = s; *p && n < max - 2; p++)
  {
    if (*p == '\'') { dst[n++] = '\''; dst[n++] = '\''; }
    else            dst[n++] = *p;
  }
  dst[n] = 0;
  return n;
}


// -----------------------------------------------------------------------------
//
// QItem - one value a term compares with: the term's own, or one item of its list
//
typedef struct QItem
{
  LdQValueType  type;
  double        n;
  const char*   s;        // a string - or, LdQDateTime of a list, its ISO text
  bool          b;
  long long     ns;       // LdQDateTime of the term itself
  bool          quotedTime;   // LdQString: a quoted Date or DateTime - a time too (LdQTerm::quotedTime)
} QItem;



// -----------------------------------------------------------------------------
//
// The pieces below are each allocated at their size - the lengths of their parts and the literal text around
// them (the "+ 96" of each) - none cut off: a long path or pattern makes a long condition, never a broken one.
//



// -----------------------------------------------------------------------------
//
// sqlLit - s as an SQL literal, '...' with a single quote doubled
//
static char* sqlLit(const char* s, CorAlloc* allocP)
{
  int   sz  = (int) strlen(s) * 2 + 4;             // every char a quote: 2 each; the quotes around; the NUL
  char* buf = (char*) corAlloc(allocP, sz);

  if (buf == NULL)
    return NULL;

  buf[0] = '\'';
  escapeSqlLit(s, buf + 1, sz - 1);
  strcat(buf, "'");
  return buf;
}



// -----------------------------------------------------------------------------
//
// jsonStringLit - s as a JSON string inside an SQL literal: a quote and a backslash escaped for JSON, a single
// quote doubled for SQL
//
static char* jsonStringLit(const char* s, CorAlloc* allocP)
{
  char* dst = (char*) corAlloc(allocP, (int) strlen(s) * 2 + 3);
  int   n   = 0;

  dst[n++] = '"';
  for (const char* p = s; *p != 0; p++)
  {
    if ((*p == '"') || (*p == '\\'))   dst[n++] = '\\';
    if (*p == '\'')                    dst[n++] = '\'';
    dst[n++] = *p;
  }
  dst[n++] = '"';
  dst[n]   = 0;
  return dst;
}



// -----------------------------------------------------------------------------
//
// isoLit - nanoseconds as an SQL timestamptz literal
//
static char* isoLit(long long ns, CorAlloc* allocP)
{
  time_t     secs = (time_t) (ns / 1000000000LL);
  long       rest = (long) (ns % 1000000000LL);
  struct tm  tmv;
  char*      buf  = (char*) corAlloc(allocP, 64);

  gmtime_r(&secs, &tmv);
  snprintf(buf, 64, "'%04d-%02d-%02dT%02d:%02d:%02d.%06ldZ'::timestamptz",
           tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, rest / 1000);
  return buf;
}



// -----------------------------------------------------------------------------
//
// A user-defined TemporalProperty's time is in v_datetime - a Time as the time of day on 1970-01-01 - its form in
// sub_attrs' "@form" (none: DateTime). An instant (a DateTime, a Date) compares with the instants, a time of day with
// the Times: any other pair is a type mismatch.
//
#define NOT_TIME_FORM  "COALESCE(sub_attrs->>'@form', '') <> 'Time'"
#define TIME_FORM      "sub_attrs->>'@form' = 'Time'"



// -----------------------------------------------------------------------------
//
// timeItemSql - one literal's time: an instant (*instantP true) or a time of day, as a timestamptz literal; NULL: no
// time. unquoted: an LdQDateTime item; quoted: a string that is a quoted Date or DateTime (quotedTime); a Time
// (quoted or not): a time of day. allocP NULL: only whether it is a time ("" when it is).
//
static char* timeItemSql(const char* text, LdQValueType type, bool quotedTime, bool* instantP, CorAlloc* allocP)
{
  int64_t dayNs;

  if ((type == LdQDateTime) || ((type == LdQString) && (quotedTime == true)))
  {
    *instantP = true;
    return (allocP == NULL) ? (char*) "" : isoLit(ldIsoToNanoseconds(text), allocP);
  }

  if ((type == LdQString) && (ldTemporalValueParse(LdTemporalTime, text, &dayNs) == true))
  {
    *instantP = false;
    return (allocP == NULL) ? (char*) "" : isoLit(dayNs, allocP);
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// timeTermSql - an ordering (<, <=, >, >=) of an attribute's own value by a time, against a TemporalProperty too:
// NULL when the term is no such ordering (the caller's own translation)
//
//   an unquoted DateTime or Date       v_datetime, not a Time
//   a quoted Date or DateTime, a Time  the string it is (v_text), or the time (v_datetime, of the form that fits)
//
// == and != are equalSql's (equalItemSql: the same halves per item).
//
static char* timeTermSql(LdQTerm* tP, CorAlloc* allocP)
{
  if ((tP->op != LdQGreater) && (tP->op != LdQGreaterEq) && (tP->op != LdQLess) && (tP->op != LdQLessEq))
    return NULL;

  const char* op  = opSqlSymbol(tP->op);
  bool        instant;

  if (tP->valueType == LdQDateTime)
    return corAllocPrintf(allocP, "(v_datetime %s %s AND " NOT_TIME_FORM ")", op, isoLit(tP->value.ns, allocP));

  if (tP->valueType != LdQString)
    return NULL;

  const char* t = timeItemSql(tP->value.s, LdQString, tP->quotedTime, &instant, allocP);

  if (t == NULL)
    return NULL;

  const char* lit = sqlLit(tP->value.s, allocP);

  if (lit == NULL)
    return NULL;

  return corAllocPrintf(allocP, "(v_text %s %s OR (v_datetime %s %s AND %s))", op, lit, op, t, instant ? NOT_TIME_FORM : TIME_FORM);
}



// -----------------------------------------------------------------------------
//
// timeTerm - does the term compare a time (a DateTime, a Date, a Time, quoted or not, or a list with one): it matches
// a TemporalProperty too, which no index of v_number or v_text holds
//
static bool timeTerm(LdQTerm* tP)
{
  bool instant;

  if ((tP->valueType == LdQDateTime) || (tP->valueType == LdQDateRange) || (tP->quotedTime == true) || (tP->timeOfDay == true))
    return true;

  if (tP->valueType != LdQValueList)
    return false;

  for (int ix = 0; ix < tP->value.list.count; ix++)
  {
    bool quoted = (tP->value.list.quotedTimeV != NULL) && tP->value.list.quotedTimeV[ix];

    if (timeItemSql(tP->value.list.values[ix], tP->value.list.itemTypeV[ix], quoted, &instant, NULL) != NULL)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// arrayElementsSql - "EXISTS (SELECT 1 FROM jsonb_array_elements(<arr>) x WHERE <cond on x>)"
//
static char* arrayElementsSql(const char* arr, const char* xCond, CorAlloc* allocP)
{
  int   sz  = (int) (strlen(arr) + strlen(xCond)) + 96;
  char* buf = (char*) corAlloc(allocP, sz);

  snprintf(buf, sz, "EXISTS (SELECT 1 FROM jsonb_array_elements(%s) x WHERE %s)", arr, xCond);
  return buf;
}



// -----------------------------------------------------------------------------
//
// equalItemSql - the target value equal to one item (§ 7.2.3.4 condition 1): identical, or included in the
// target value, an array. path NULL: the attribute's own value (v_number, v_text, v_bool, v_datetime; an array
// in v_compound); else the JSONB at path. superset: the array part is "an array" - the candidates of an index,
// which q then checks (an array of the attribute is in no v_number / v_text index). NULL: not expressible.
//
static char* equalItemSql(const char* path, QItem* iP, bool superset, CorAlloc* allocP)
{
  bool        plain = (path == NULL);
  const char* arr   = plain ? "v_compound" : path;
  const char* lit;
  const char* json;
  const char* col;
  const char* jType;
  const char* cast  = "";
  int         sz;
  char*       buf;

  switch (iP->type)
  {
  case LdQNumber:
  {
    char* n = (char*) corAlloc(allocP, 32);

    snprintf(n, 32, "%.17g", iP->n);
    lit = n; json = n; col = "v_number"; jType = "number"; cast = "::double precision";
    break;
  }

  case LdQString:
    lit = sqlLit(iP->s, allocP); json = jsonStringLit(iP->s, allocP); col = "v_text"; jType = "string";
    break;

  case LdQBool:
    lit = iP->b ? "TRUE" : "FALSE"; json = iP->b ? "true" : "false"; col = "v_bool"; jType = "boolean"; cast = "::boolean";
    break;

  case LdQDateTime:                                         // a time: an array of times is not compared
  {
    if (iP->s != NULL)
    {
      const char* q = sqlLit(iP->s, allocP);

      sz  = (int) strlen(q) + 16;
      buf = (char*) corAlloc(allocP, sz);
      snprintf(buf, sz, "%s::timestamptz", q);
      lit = buf;
    }
    else
      lit = isoLit(iP->ns, allocP);

    sz  = (int) (strlen(lit) + (plain ? 0 : 2 * strlen(path))) + 160;
    buf = (char*) corAlloc(allocP, sz);
    if (plain)
      snprintf(buf, sz, "(v_datetime = %s AND " NOT_TIME_FORM ")", lit);
    else
      snprintf(buf, sz, "(jsonb_typeof(%s) = 'string' AND (%s #>> '{}')::timestamptz = %s)", path, path, lit);
    return buf;
  }

  default:
    return NULL;
  }

  sz  = (int) (3 * strlen(arr) + strlen(json) + strlen(lit) + (plain ? 0 : 2 * strlen(path))) + 160;
  buf = (char*) corAlloc(allocP, sz);

  if (superset && plain)
    snprintf(buf, sz, "(%s = %s OR (jsonb_typeof(%s) = 'array'))", col, lit, arr);
  else if (plain)
    snprintf(buf, sz, "(%s = %s OR (jsonb_typeof(%s) = 'array' AND %s @> '[%s]'))", col, lit, arr, arr, json);
  else if (superset)
    snprintf(buf, sz, "((jsonb_typeof(%s) = '%s' AND (%s #>> '{}')%s = %s) OR (jsonb_typeof(%s) = 'array'))", path, jType, path, cast, lit, arr);
  else
    snprintf(buf, sz, "((jsonb_typeof(%s) = '%s' AND (%s #>> '{}')%s = %s) OR (jsonb_typeof(%s) = 'array' AND %s @> '[%s]'))",
             path, jType, path, cast, lit, arr, arr, json);

  //
  // A string that is a time too - a quoted Date or DateTime, a Time: a TemporalProperty's time of the form that fits
  //
  bool        instant;
  const char* t = (plain && (iP->type == LdQString)) ? timeItemSql(iP->s, LdQString, iP->quotedTime, &instant, allocP) : NULL;

  if (t != NULL)
  {
    int   tsz = (int) (strlen(buf) + strlen(t)) + 128;
    char* tb  = (char*) corAlloc(allocP, tsz);

    snprintf(tb, tsz, "(%s OR (v_datetime = %s AND %s))", buf, t, instant ? NOT_TIME_FORM : TIME_FORM);
    buf = tb;
  }

  return buf;
}



// -----------------------------------------------------------------------------
//
// equalSql - the target value equal to the term (§ 7.2.3.4): its value, its range (a number in it, or an array
// with one in it), any item of its list (the items of any types). NULL: not expressible.
//
static char* equalSql(LdQTerm* tP, const char* path, bool superset, CorAlloc* allocP)
{
  bool        plain = (path == NULL);
  const char* arr   = plain ? "v_compound" : path;
  int         pathN = plain ? 0 : (int) strlen(path);
  int         sz;
  char*       buf;

  if (tP->valueType == LdQRange)
  {
    char lo[32];
    char hi[32];

    snprintf(lo, sizeof(lo), "%.17g", tP->value.numRange.lo);
    snprintf(hi, sizeof(hi), "%.17g", tP->value.numRange.hi);

    const char* arrPart;

    if (superset)
      arrPart = "";
    else
    {
      int   xsz   = 160;
      char* xCond = (char*) corAlloc(allocP, xsz);

      snprintf(xCond, xsz, "jsonb_typeof(x) = 'number' AND (x #>> '{}')::double precision BETWEEN %s AND %s", lo, hi);
      arrPart = arrayElementsSql(arr, xCond, allocP);
    }

    sz  = (int) (2 * pathN + strlen(arr) + strlen(arrPart)) + 192;
    buf = (char*) corAlloc(allocP, sz);

    if (plain)
      snprintf(buf, sz, "(v_number BETWEEN %s AND %s OR (jsonb_typeof(%s) = 'array'%s%s))", lo, hi, arr, superset ? "" : " AND ", arrPart);
    else
      snprintf(buf, sz, "((jsonb_typeof(%s) = 'number' AND (%s #>> '{}')::double precision BETWEEN %s AND %s) OR (jsonb_typeof(%s) = 'array'%s%s))",
               path, path, lo, hi, arr, superset ? "" : " AND ", arrPart);
    return buf;
  }

  if (tP->valueType == LdQDateRange)
  {
    const char* lo = sqlLit(tP->value.dateRange.lo, allocP);
    const char* hi = sqlLit(tP->value.dateRange.hi, allocP);

    sz  = (int) (2 * pathN + strlen(lo) + strlen(hi)) + 224;
    buf = (char*) corAlloc(allocP, sz);

    if (plain)
      snprintf(buf, sz, "(v_datetime BETWEEN %s::timestamptz AND %s::timestamptz AND " NOT_TIME_FORM ")", lo, hi);
    else
      snprintf(buf, sz, "(jsonb_typeof(%s) = 'string' AND (%s #>> '{}')::timestamptz BETWEEN %s::timestamptz AND %s::timestamptz)", path, path, lo, hi);
    return buf;
  }

  if (tP->valueType == LdQValueList)
  {
    int    count = tP->value.list.count;
    char** partV = (char**) corAlloc(allocP, sizeof(char*) * (count + 1));

    sz = 4;
    for (int i = 0; i < count; i++)
    {
      QItem item;

      memset(&item, 0, sizeof(item));
      item.type = tP->value.list.itemTypeV[i];
      item.s    = tP->value.list.values[i];
      item.n    = strtod(tP->value.list.values[i], NULL);
      item.b    = (strcmp(tP->value.list.values[i], "true") == 0);
      item.quotedTime = (tP->value.list.quotedTimeV != NULL) && tP->value.list.quotedTimeV[i];

      if ((partV[i] = equalItemSql(path, &item, superset, allocP)) == NULL)
        return NULL;
      sz += (int) strlen(partV[i]) + 4;            // " OR "
    }

    buf = (char*) corAlloc(allocP, sz);
    strcpy(buf, "(");
    for (int i = 0; i < count; i++)
    {
      if (i > 0)
        strcat(buf, " OR ");
      strcat(buf, partV[i]);
    }
    strcat(buf, ")");
    return buf;
  }

  QItem item;

  memset(&item, 0, sizeof(item));
  item.type = tP->valueType;
  item.n    = (tP->valueType == LdQNumber)   ? tP->value.n  : 0;
  item.b    = (tP->valueType == LdQBool)     ? tP->value.b  : false;
  item.ns   = (tP->valueType == LdQDateTime) ? tP->value.ns : 0;
  item.s    = (tP->valueType == LdQString)   ? tP->value.s  : NULL;   // a union: .s of a DateTime is not a string
  item.quotedTime = tP->quotedTime;

  return equalItemSql(path, &item, superset, allocP);
}



// -----------------------------------------------------------------------------
//
// patternSql - ~= / !~= (§ 7.2.3.3): a string target; an array by its strings - ~= any of them matches, !~=
// none does and it has one (KZ 2026-12-02: as == takes an array by an element). Anything else matches neither.
//
static char* patternSql(LdQTerm* tP, const char* path, CorAlloc* allocP)
{
  bool        plain = (path == NULL);
  const char* arr   = plain ? "v_compound" : path;
  bool        pos   = (tP->op == LdQPattern);
  const char* re    = sqlLit(tP->value.s, allocP);
  int         pathN = plain ? 0 : (int) strlen(path);
  int         sz    = (int) strlen(re) + 2 * pathN + 96;
  char*       scalar = (char*) corAlloc(allocP, sz);
  char*       xCond  = (char*) corAlloc(allocP, (int) strlen(re) + 64);

  if (plain)
    snprintf(scalar, sz, "v_text %s %s", pos ? "~" : "!~", re);
  else
    snprintf(scalar, sz, "(jsonb_typeof(%s) = 'string' AND (%s #>> '{}') %s %s)", path, path, pos ? "~" : "!~", re);

  snprintf(xCond, (int) strlen(re) + 64, "jsonb_typeof(x) = 'string' AND (x #>> '{}') ~ %s", re);

  const char* anyMatch = arrayElementsSql(arr, xCond, allocP);
  const char* anyStr   = pos ? "" : arrayElementsSql(arr, "jsonb_typeof(x) = 'string'", allocP);

  sz = (int) (strlen(scalar) + strlen(arr) + strlen(anyStr) + strlen(anyMatch)) + 96;

  char* buf = (char*) corAlloc(allocP, sz);

  if (pos)
    snprintf(buf, sz, "(%s OR (jsonb_typeof(%s) = 'array' AND %s))", scalar, arr, anyMatch);
  else
    snprintf(buf, sz, "(%s OR (jsonb_typeof(%s) = 'array' AND %s AND NOT %s))", scalar, arr, anyStr, anyMatch);

  return buf;
}



// -----------------------------------------------------------------------------
//
// jsonbPath - render a JSONB path expression for a § 7.2.3 attrPath term.
//
// The row's own columns only describe the ATTRIBUTE. Everything below it lives
// in the sub_attrs JSONB, which holds each sub-attribute verbatim in NGSI-LD
// form:
//
//   {"accuracy": {"type": "Property", "value": 9},
//    "meta":     {"type": "Property", "value": {"x": {"y": 7}}}}
//
// So a.b       → sub_attrs -> 'b' -> 'value'
//    a.b.c     → sub_attrs -> 'b' -> 'c' -> 'value'    (c is a member of b)
//    a[x.y]    → v_compound -> 'x' -> 'y'              (into the attr's value)
//    a.b[x.y]  → sub_attrs -> 'b' -> 'value' -> 'x' -> 'y'
//
// Written with #> and a text[] of SQL literals - ARRAY['b','value','x'] - each member name through sqlLit: a
// member name is opaque (§ 7.2.3) and any text, a "'" included; written as it is, a "'" ended the literal and what
// followed it was SQL. Allocated at its size, as long as the path; NULL: no room in the allocator.
//
static char* jsonbPath(LdQTerm* tP, CorAlloc* allocP)
{
  bool  sub  = (tP->subPathN > 0);
  char* path = corAllocPrintf(allocP, "(%s #> ARRAY[", sub ? "sub_attrs" : "v_compound");
  int   segN = 0;

  // Sub-attribute segments, then "value" to step from the NGSI-LD node into
  // what it holds. A value path continues from there.
  for (int i = 0; (i < tP->subPathN) && (path != NULL); i++)
    path = corAllocPrintf(allocP, "%s%s%s", path, (segN++ > 0) ? "," : "", sqlLit(tP->subPathV[i], allocP));

  if (sub && (path != NULL))
    path = corAllocPrintf(allocP, "%s,'value'", path);

  for (int i = 0; (i < tP->valuePathN) && (path != NULL); i++)
    path = corAllocPrintf(allocP, "%s%s%s", path, (sub || (i > 0)) ? "," : "", sqlLit(tP->valuePathV[i], allocP));

  return (path != NULL) ? corAllocPrintf(allocP, "%s]::text[])", path) : NULL;
}



// -----------------------------------------------------------------------------
//
// termToSql - one LdQTermNode → "EXISTS (SELECT 1 FROM troe_attrs WHERE
// entity_id = $1 AND attr_name = '<iri>' AND <lhs> <op> <lit>/*W*/)".
//
// /*W*/ is where the store puts the window of the temporal query (§ 11.3.3: q
// is checked against the instances the temporal query lets through); left as
// it is, it is a comment.
//
// row: the term for ONE row of troe_attrs instead - "(attr_name <> '<iri>' OR
// (<lhs> <op> <lit>))": a row of the term's attribute meets the term, a row of
// another attribute is not restricted by it (§ 11.3.3, the last step: only the
// instances that meet the query are returned).
//
// Returns NULL when the term cannot be expressed in SQL. The caller must then
// refuse the query rather than run it unfiltered — an ignored filter answers
// with entities that do not match, which is worse than an error.
//
// MODE_CANDIDATES: the entities with an instance that meets the term, for a
// term an index of the store serves (servedF) - "entity_id IN (SELECT
// entity_id FROM troe_attrs WHERE attr_name = '<iri>'<extra> AND <cond>/*W*/)";
// NULL for a term none serves.
//
#define MODE_EXISTS      0
#define MODE_ROW         1
#define MODE_CANDIDATES  2

static const char* termToSql(LdQTerm* tP, int mode, TroeServedFunc servedF, void* servedData, CorAlloc* allocP)
{
  bool  row     = (mode == MODE_ROW);
  char* attrLit = sqlLit(tP->attr, allocP);           // '<attr>' - the whole name, a "'" doubled

  if (attrLit == NULL)
    return NULL;

  bool        deep  = (tP->subPathN > 0) || (tP->valuePathN > 0);
  const char* extra = NULL;

  if (mode == MODE_CANDIDATES)
  {
    //
    // Served: a value of the attribute itself (number or string) - ==, a range or a list of one type,
    // <, <=, >, >=. Not !=, ~=, existence: they match by a value an instance does not have, or every one.
    //
    const char* column = NULL;

    if ((deep == false) && (timeTerm(tP) == false))      // a time term matches TemporalProperties too: not served
    {
      LdQValueType vType = tP->valueType;

      if ((vType == LdQValueList) && (tP->value.list.count > 0))
      {
        vType = tP->value.list.itemTypeV[0];
        for (int i = 1; i < tP->value.list.count; i++)
        {
          if (tP->value.list.itemTypeV[i] != vType)
            vType = LdQNoValue;
        }
        if ((vType != LdQNumber) && (vType != LdQString))
          vType = LdQNoValue;
        else if (tP->op != LdQEqual)
          vType = LdQNoValue;
      }
      else if (vType == LdQRange)
      {
        if (tP->op != LdQEqual)
          vType = LdQNoValue;
      }
      else if ((vType == LdQNumber) || (vType == LdQString))
      {
        if ((tP->op != LdQEqual) && (tP->op != LdQGreater) && (tP->op != LdQLess) && (tP->op != LdQGreaterEq) && (tP->op != LdQLessEq))
          vType = LdQNoValue;
      }
      else
        vType = LdQNoValue;

      if      ((vType == LdQNumber) || (vType == LdQRange)) column = "v_number";
      else if (vType == LdQString)                          column = "v_text";
    }

    if ((column == NULL) || (servedF == NULL) || ((extra = servedF(tP->attr, column, servedData)) == NULL))
      return NULL;

    //
    // ==, a range, a list: the indexed column, or an array of the attribute (an array matches by an element,
    // § 7.2.3.4, and is in no v_number / v_text index - the declaration's array-rows index serves it)
    //
    if (tP->op == LdQEqual)
    {
      const char* arrExtra = servedF(tP->attr, "v_compound", servedData);   // the array rows of the attribute
      const char* eq;

      if (arrExtra == NULL)                              // no index of them: the term walks
        return NULL;
      if (arrExtra[0] != 0)                              // narrowed to the query's type: the subquery is too
        extra = arrExtra;

      if ((eq = equalSql(tP, NULL, true, allocP)) == NULL)
        return NULL;

      int   sz  = (int) strlen(attrLit) + (int) strlen(extra) + (int) strlen(eq) + 128;
      char* buf = (char*) corAlloc(allocP, sz);

      snprintf(buf, sz, "entity_id IN (SELECT entity_id FROM troe_attrs WHERE attr_name = %s%s AND %s/*W*/)", attrLit, extra, eq);
      return buf;
    }
  }

  //
  // observedAt is NOT in sub_attrs — timescaleEvent.c lifts it into its own
  // column on the way in. A path of exactly ".observedAt" is therefore a
  // column comparison, and the only one of the timestamps that q can reach:
  // createdAt/modifiedAt/datasetId are dropped from sub_attrs the same way,
  // but § 7.2.3 does not put them in an attrPath.
  //
  bool observedAtPath = (tP->subPathN == 1) && (tP->valuePathN == 0) &&
                        (strcmp(tP->subPathV[0], "observedAt") == 0);

  // Existence / non-existence check (no operator).
  if ((tP->op == LdQExists || tP->op == LdQNotExists) && tP->valueType == LdQNoValue)
  {
    const char* pathBuf = "";
    if (deep && !observedAtPath)
    {
      if ((pathBuf = jsonbPath(tP, allocP)) == NULL)
        return NULL;
    }

    int   sz  = (int) strlen(attrLit) + (int) strlen(pathBuf) + 192;
    char* buf = (char*) corAlloc(allocP, sz);

    if (row)
    {
      const char* exists = observedAtPath ? "observed_at IS NOT NULL" : (deep ? pathBuf : "TRUE");

      snprintf(buf, sz, "(attr_name <> %s OR %s(%s%s))", attrLit, (tP->op == LdQNotExists) ? "NOT " : "",
               exists, (deep && !observedAtPath) ? " IS NOT NULL" : "");
    }
    else if (observedAtPath)
      snprintf(buf, sz,
               "%sEXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = %s"
               " AND observed_at IS NOT NULL/*W*/)",
               (tP->op == LdQNotExists) ? "NOT " : "", attrLit);
    else if (deep)
      snprintf(buf, sz,
               "%sEXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = %s"
               " AND %s IS NOT NULL/*W*/)",
               (tP->op == LdQNotExists) ? "NOT " : "", attrLit, pathBuf);
    else
      snprintf(buf, sz,
               "%sEXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = %s/*W*/)",
               (tP->op == LdQNotExists) ? "NOT " : "", attrLit);
    return buf;
  }

  //
  // ==, != (§ 7.2.3.3, § 7.2.3.4) and the patterns: an array matches by its elements; != holds when the target is
  // there and meets none of the conditions of == - a value of another type is unequal. A deletion has no value:
  // it meets no comparison (KZ 2026-12-02). The orderings below compare a value of the term's own type only.
  //
  if ((observedAtPath == false) && ((tP->op == LdQEqual) || (tP->op == LdQUnequal) || (tP->op == LdQPattern) || (tP->op == LdQNotPattern)))
  {
    const char* path = NULL;
    const char* c    = NULL;

    if (deep)
    {
      if ((path = jsonbPath(tP, allocP)) == NULL)
        return NULL;
    }

    if ((tP->op == LdQPattern) || (tP->op == LdQNotPattern))
    {
      if (tP->valueType != LdQString)
        return NULL;

      c = patternSql(tP, path, allocP);

      if (c == NULL)
        return NULL;

      if (deep == false)                                 // a Relationship's object answers == and != only (§ 7.2.3.3)
      {
        int   sz = (int) strlen(c) + 64;
        char* g  = (char*) corAlloc(allocP, sz);

        snprintf(g, sz, "(attr_kind NOT IN (2, 7) AND %s)", c);
        c = g;
      }
    }
    else
    {
      const char* eq = equalSql(tP, path, false, allocP);

      if (eq == NULL)
        return NULL;

      if (tP->op == LdQEqual)
        c = eq;
      else
      {
        int   sz = (int) strlen(eq) + 1200;
        char* u  = (char*) corAlloc(allocP, sz);

        if (deep)
          snprintf(u, sz, "(%s IS NOT NULL AND NOT COALESCE(%s, false))", path, eq);
        else
          snprintf(u, sz, "(op <> 'deleted' AND NOT COALESCE(%s, false))", eq);
        c = u;
      }
    }

    int   sz  = (int) strlen(attrLit) + (int) strlen(c) + 192;
    char* buf = (char*) corAlloc(allocP, sz);

    if (row)
      snprintf(buf, sz, "(attr_name <> %s OR %s)", attrLit, c);
    else
      snprintf(buf, sz, "EXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = %s AND %s/*W*/)", attrLit, c);
    return buf;
  }

  //
  // Left-hand side.
  //
  // A plain attribute compares against the typed column that its value was
  // stored in. Anything deeper has to come back out of JSONB, and JSONB is
  // untyped until it is cast — so each cast is guarded by jsonb_typeof(), both
  // to make the comparison mean what it says and to keep a cast from erroring
  // on a row where that member happens to hold something else.
  //
  const char* lhs   = NULL;
  const char* guard = "";

  if (observedAtPath)
    lhs = "observed_at";
  else if (deep)
  {
    const char* pathBuf = jsonbPath(tP, allocP);

    if (pathBuf == NULL)
      return NULL;

    const char* jType = NULL;
    const char* cast  = NULL;

    switch (tP->valueType)
    {
      case LdQNumber:
      case LdQRange:      jType = "number";  cast = "::double precision"; break;
      case LdQString:     jType = "string";  cast = "";                   break;
      case LdQBool:       jType = "boolean"; cast = "::boolean";          break;
      case LdQDateTime:
      case LdQDateRange:  jType = "string";  cast = "::timestamptz";      break;
      case LdQValueList:  jType = NULL;      cast = NULL;                 break;   // per-item below
      default:            return NULL;
    }

    if (tP->valueType == LdQValueList)
    {
      // The list decides its own type; jsonb_typeof is applied per item type
      // in the list branch, which needs the raw text either way.
      lhs = corAllocPrintf(allocP, "(%s #>> '{}')", pathBuf);
      (void) jType;
    }
    else
    {
      guard = corAllocPrintf(allocP, "jsonb_typeof(%s) = '%s' AND ", pathBuf, jType);
      lhs   = corAllocPrintf(allocP, "(%s #>> '{}')%s", pathBuf, cast);
    }

    if ((lhs == NULL) || (guard == NULL))
      return NULL;
  }
  else
  {
    switch (tP->valueType)
    {
      case LdQNumber:
      case LdQRange:      lhs = "v_number";   break;
      case LdQString:     lhs = "v_text";     break;
      case LdQBool:       lhs = "v_bool";     break;
      case LdQDateTime:
      case LdQDateRange:  lhs = "v_datetime"; break;
      case LdQValueList:  lhs = "";           break;   // set in the list branch
      default:            return NULL;
    }
  }

  //
  // Right-hand side + operator. Every piece at its size; every client string an SQL literal (sqlLit), whole.
  //
  char*       cond     = NULL;
  const char* timeCond = ((deep == false) && (observedAtPath == false)) ? timeTermSql(tP, allocP) : NULL;

  if (timeCond != NULL)
    cond = (char*) timeCond;
  else if ((tP->valueType == LdQRange) || (tP->valueType == LdQDateRange))
  {
    // § 7.2.3: a range is only meaningful for equality and its negation.
    if ((tP->op != LdQEqual) && (tP->op != LdQUnequal))
      return NULL;

    const char* neg = (tP->op == LdQUnequal) ? "NOT " : "";

    if (tP->valueType == LdQRange)
      cond = corAllocPrintf(allocP, "%s%s BETWEEN %.17g AND %.17g", neg, lhs, tP->value.numRange.lo, tP->value.numRange.hi);
    else
    {
      const char* lo = sqlLit(tP->value.dateRange.lo, allocP);
      const char* hi = sqlLit(tP->value.dateRange.hi, allocP);

      if ((lo == NULL) || (hi == NULL))
        return NULL;

      cond = corAllocPrintf(allocP, "%s%s BETWEEN %s::timestamptz AND %s::timestamptz", neg, lhs, lo, hi);
    }
  }
  else if (tP->valueType == LdQValueList)
  {
    if ((tP->op != LdQEqual) && (tP->op != LdQUnequal))
      return NULL;

    // Every item is rendered as text and compared against the column that
    // matches the list's item type, so "speed==10,77" stays numeric and
    // "name=='a','b'" stays textual.
    const char* col  = NULL;
    bool        quot = false;

    //
    // One column per list, so every item has to be the same kind of Value. A
    // mixed list - legal per § 7.2.3.4 condition 2, which never asks the values
    // to share a type - has no single column to compare against, so decline the
    // translation: the caller turns a NULL predicate into 501 "this 'q' cannot
    // be evaluated against the temporal store", which is the honest answer.
    // Before per-item types this could not even be detected, and a `1,"two"`
    // list took v_number from the first item and emitted `v_number IN (1,two)`.
    //
    for (int i = 1; i < tP->value.list.count; i++)
    {
      if (tP->value.list.itemTypeV[i] != tP->value.list.itemTypeV[0])
        return NULL;
    }

    LdQValueType listType = tP->value.list.itemTypeV[0];

    switch (listType)
    {
      case LdQNumber:   col = deep ? lhs : "v_number";   quot = false; break;
      case LdQString:   col = deep ? lhs : "v_text";     quot = true;  break;
      case LdQBool:     col = deep ? lhs : "v_bool";     quot = false; break;
      case LdQDateTime: col = deep ? lhs : "v_datetime"; quot = true;  break;
      default:          return NULL;
    }

    //
    // The items' literals first, then all of them copied together once: the list is as long as the client made it
    //
    int          count   = tP->value.list.count;
    const char*  cast    = (listType == LdQDateTime) ? "::timestamptz" : "";
    size_t       castLen = strlen(cast);
    const char** litV    = (const char**) corAlloc(allocP, count * sizeof(char*));
    size_t       size    = 1;

    if (litV == NULL)
      return NULL;

    for (int i = 0; i < count; i++)
    {
      litV[i] = quot ? sqlLit(tP->value.list.values[i], allocP) : tP->value.list.values[i];   // a number, a Boolean: checked by the parser - as it is
      if (litV[i] == NULL)
        return NULL;
      size += strlen(litV[i]) + castLen + 1;
    }

    char* items = (char*) corAlloc(allocP, size);

    if (items == NULL)
      return NULL;

    char* toP = items;

    for (int i = 0; i < count; i++)
    {
      size_t len = strlen(litV[i]);

      if (i > 0)
        *toP++ = ',';
      memcpy(toP, litV[i], len);
      toP += len;
      memcpy(toP, cast, castLen);
      toP += castLen;
    }
    *toP = 0;

    cond = corAllocPrintf(allocP, "%s%s IN (%s)", (tP->op == LdQUnequal) ? "NOT " : "", col, items);
  }
  else if ((tP->op == LdQPattern) || (tP->op == LdQNotPattern))
  {
    // ~= is a POSIX regular expression, which is postgres' own ~ operator.
    const char* re = sqlLit(tP->value.s, allocP);

    if (re == NULL)
      return NULL;

    cond = corAllocPrintf(allocP, "%s %s %s", lhs, (tP->op == LdQPattern) ? "~" : "!~", re);
  }
  else
  {
    const char* opSym = opSqlSymbol(tP->op);
    if (opSym == NULL)
      return NULL;

    char        lit[128];
    const char* litP = lit;

    switch (tP->valueType)
    {
      case LdQNumber:   snprintf(lit, sizeof(lit), "%.17g", tP->value.n); break;
      case LdQBool:     snprintf(lit, sizeof(lit), "%s", tP->value.b ? "TRUE" : "FALSE"); break;

      case LdQString:
        if ((litP = sqlLit(tP->value.s, allocP)) == NULL)
          return NULL;
        break;

      case LdQDateTime:
      {
        // Held as nanoseconds since the epoch; postgres wants an ISO literal.
        long long  ns   = tP->value.ns;
        time_t     secs = (time_t) (ns / 1000000000LL);
        long       rest = (long) (ns % 1000000000LL);
        struct tm  tmv;

        gmtime_r(&secs, &tmv);
        snprintf(lit, sizeof(lit), "'%04d-%02d-%02dT%02d:%02d:%02d.%06ldZ'::timestamptz",
                 tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                 tmv.tm_hour, tmv.tm_min, tmv.tm_sec, rest / 1000);
        break;
      }

      default: return NULL;
    }

    cond = corAllocPrintf(allocP, "%s %s %s", lhs, opSym, litP);
  }

  if (cond == NULL)
    return NULL;

  if ((deep == false) && (observedAtPath == false))      // a Relationship's object answers == and != only (§ 7.2.3.3)
    guard = "attr_kind NOT IN (2, 7) AND ";             // a candidate is a superset: q checks it

  int   sz  = (int) strlen(attrLit) + (int) strlen(guard) + (int) strlen(cond) + ((extra != NULL)? (int) strlen(extra) : 0) + 128;
  char* buf = (char*) corAlloc(allocP, sz);

  if (mode == MODE_CANDIDATES)
    snprintf(buf, sz, "entity_id IN (SELECT entity_id FROM troe_attrs WHERE attr_name = %s%s AND %s/*W*/)", attrLit, extra, cond);
  else if (row)
    snprintf(buf, sz, "(attr_name <> %s OR (%s%s))", attrLit, guard, cond);
  else
    snprintf(buf, sz,
             "EXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = %s AND %s%s/*W*/)",
             attrLit, guard, cond);
  return buf;
}



// -----------------------------------------------------------------------------
//
// nodeToSql - recursive walker.
//
static const char* nodeToSql(LdQNode* qP, int mode, TroeServedFunc servedF, void* servedData, CorAlloc* allocP)
{
  if (qP == NULL) return NULL;

  if (qP->type == LdQTermNode)
    return termToSql(&qP->term, mode, servedF, servedData, allocP);

  if (qP->type == LdQAndNode || qP->type == LdQOrNode)
  {
    if (qP->group.count == 0) return NULL;

    // Recurse children, joining with AND/OR.
    const char* sep = (qP->type == LdQAndNode) ? " AND " : " OR ";

    //
    // Compile children first to know total size. The candidates of an AND: those of the children that
    // have them (each of the others is still checked by the q itself); of an OR: none unless every child
    // has them.
    //
    bool         someOk   = (mode == MODE_CANDIDATES) && (qP->type == LdQAndNode);
    const char** parts    = (const char**) corAlloc(allocP, sizeof(char*) * qP->group.count);
    int          totalLen = 4;  // "(" + ")" + slack
    int          partN    = 0;
    for (int i = 0; i < qP->group.count; i++)
    {
      const char* part = nodeToSql(qP->group.childV[i], mode, servedF, servedData, allocP);

      if (part == NULL)
      {
        if (someOk == true)
          continue;
        return NULL;  // unsupported child → bail
      }
      parts[partN++] = part;
      totalLen += (int) strlen(part) + (int) strlen(sep);
    }

    if (partN == 0)
      return NULL;

    char* buf = (char*) corAlloc(allocP, totalLen);
    int   p   = 0;
    buf[p++] = '(';
    for (int i = 0; i < partN; i++)
    {
      if (i > 0)
      {
        memcpy(buf + p, sep, strlen(sep));
        p += (int) strlen(sep);
      }
      int len = (int) strlen(parts[i]);
      memcpy(buf + p, parts[i], len);
      p += len;
    }
    buf[p++] = ')';
    buf[p]   = 0;
    return buf;
  }

  // LdQLinkedNode → not yet.
  return NULL;
}



// -----------------------------------------------------------------------------
//
// troeQTreeToSql -
//
const char* troeQTreeToSql(LdQNode* qTree, CorAlloc* allocP)
{
  return nodeToSql(qTree, MODE_EXISTS, NULL, NULL, allocP);
}



// -----------------------------------------------------------------------------
//
// troeQTreeToRowSql -
//
const char* troeQTreeToRowSql(LdQNode* qTree, CorAlloc* allocP)
{
  return nodeToSql(qTree, MODE_ROW, NULL, NULL, allocP);
}



// -----------------------------------------------------------------------------
//
// troeQTreeToCandidateSql -
//
const char* troeQTreeToCandidateSql(LdQNode* qTree, TroeServedFunc servedF, void* servedData, CorAlloc* allocP)
{
  return nodeToSql(qTree, MODE_CANDIDATES, servedF, servedData, allocP);
}
