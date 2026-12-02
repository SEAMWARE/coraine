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

#include "corNgsild/LdQ.h"                             // LdQNode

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
} QItem;



// -----------------------------------------------------------------------------
//
// jsonStringLit - s as a JSON string inside an SQL literal: a quote and a backslash escaped for JSON, a single
// quote doubled for SQL
//
static int jsonStringLit(const char* s, char* dst, int max)
{
  int n = 0;

  dst[n++] = '"';
  for (const char* p = s; (*p != 0) && (n < max - 4); p++)
  {
    if ((*p == '"') || (*p == '\\'))   dst[n++] = '\\';
    if (*p == '\'')                    dst[n++] = '\'';
    dst[n++] = *p;
  }
  dst[n++] = '"';
  dst[n]   = 0;
  return n;
}



// -----------------------------------------------------------------------------
//
// isoLit - nanoseconds as an SQL timestamptz literal
//
static void isoLit(long long ns, char* dst, int max)
{
  time_t     secs = (time_t) (ns / 1000000000LL);
  long       rest = (long) (ns % 1000000000LL);
  struct tm  tmv;

  gmtime_r(&secs, &tmv);
  snprintf(dst, max, "'%04d-%02d-%02dT%02d:%02d:%02d.%06ldZ'::timestamptz",
           tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, rest / 1000);
}



// -----------------------------------------------------------------------------
//
// arrayElementsSql - "EXISTS (SELECT 1 FROM jsonb_array_elements(<arr>) x WHERE <cond on x>)"
//
static int arrayElementsSql(char* dst, int max, const char* arr, const char* xCond)
{
  return snprintf(dst, max, "EXISTS (SELECT 1 FROM jsonb_array_elements(%s) x WHERE %s)", arr, xCond);
}



// -----------------------------------------------------------------------------
//
// equalItemSql - the target value equal to one item (§ 7.2.3.4 condition 1): identical, or included in the
// target value, an array. path NULL: the attribute's own value (v_number, v_text, v_bool, v_datetime; an array
// in v_compound); else the JSONB at path. superset: the array part is "an array" - the candidates of an index,
// which q then checks (an array of the attribute is in no v_number / v_text index).
//
static int equalItemSql(char* dst, int max, const char* path, QItem* iP, bool superset)
{
  bool        plain = (path == NULL);
  const char* arr   = plain ? "v_compound" : path;
  char        lit[600];
  char        json[600];
  const char* col   = NULL;
  const char* jType = NULL;
  const char* cast  = "";

  switch (iP->type)
  {
  case LdQNumber:
    snprintf(lit,  sizeof(lit),  "%.17g", iP->n);
    snprintf(json, sizeof(json), "%.17g", iP->n);
    col = "v_number"; jType = "number"; cast = "::double precision";
    break;

  case LdQString:
  {
    char esc[512];
    escapeSqlLit(iP->s, esc, sizeof(esc));
    snprintf(lit, sizeof(lit), "'%s'", esc);
    jsonStringLit(iP->s, json, sizeof(json));
    col = "v_text"; jType = "string";
    break;
  }

  case LdQBool:
    snprintf(lit,  sizeof(lit),  "%s", iP->b ? "TRUE" : "FALSE");
    snprintf(json, sizeof(json), "%s", iP->b ? "true" : "false");
    col = "v_bool"; jType = "boolean"; cast = "::boolean";
    break;

  case LdQDateTime:                                         // a time: an array of times is not compared
    if (iP->s != NULL)
    {
      char esc[256];
      escapeSqlLit(iP->s, esc, sizeof(esc));
      snprintf(lit, sizeof(lit), "'%s'::timestamptz", esc);
    }
    else
      isoLit(iP->ns, lit, sizeof(lit));

    if (plain)
      return snprintf(dst, max, "v_datetime = %s", lit);
    return snprintf(dst, max, "(jsonb_typeof(%s) = 'string' AND (%s #>> '{}')::timestamptz = %s)", path, path, lit);

  default:
    return -1;
  }

  char arrPart[1400];

  if (superset)
    snprintf(arrPart, sizeof(arrPart), "jsonb_typeof(%s) = 'array'", arr);
  else
    snprintf(arrPart, sizeof(arrPart), "jsonb_typeof(%s) = 'array' AND %s @> '[%s]'", arr, arr, json);

  if (plain)
    return snprintf(dst, max, "(%s = %s OR (%s))", col, lit, arrPart);

  return snprintf(dst, max, "((jsonb_typeof(%s) = '%s' AND (%s #>> '{}')%s = %s) OR (%s))", path, jType, path, cast, lit, arrPart);
}



// -----------------------------------------------------------------------------
//
// equalSql - the target value equal to the term (§ 7.2.3.4): its value, its range (a number in it, or an array
// with one in it), any item of its list (the items of any types). NULL: not expressible.
//
static char* equalSql(LdQTerm* tP, const char* path, bool superset, CorAlloc* allocP)
{
  int         max   = 8192;
  char*       buf   = (char*) corAlloc(allocP, max);
  bool        plain = (path == NULL);
  const char* arr   = plain ? "v_compound" : path;

  if (tP->valueType == LdQRange)
  {
    char scalar[1200];
    char arrPart[2400];

    if (plain)
      snprintf(scalar, sizeof(scalar), "v_number BETWEEN %.17g AND %.17g", tP->value.numRange.lo, tP->value.numRange.hi);
    else
      snprintf(scalar, sizeof(scalar), "(jsonb_typeof(%s) = 'number' AND (%s #>> '{}')::double precision BETWEEN %.17g AND %.17g)",
               path, path, tP->value.numRange.lo, tP->value.numRange.hi);

    if (superset)
      snprintf(arrPart, sizeof(arrPart), "jsonb_typeof(%s) = 'array'", arr);
    else
    {
      char xCond[400];
      char elems[1200];

      snprintf(xCond, sizeof(xCond), "jsonb_typeof(x) = 'number' AND (x #>> '{}')::double precision BETWEEN %.17g AND %.17g",
               tP->value.numRange.lo, tP->value.numRange.hi);
      arrayElementsSql(elems, sizeof(elems), arr, xCond);
      snprintf(arrPart, sizeof(arrPart), "jsonb_typeof(%s) = 'array' AND %s", arr, elems);
    }

    snprintf(buf, max, "(%s OR (%s))", scalar, arrPart);
    return buf;
  }

  if (tP->valueType == LdQDateRange)
  {
    char lo[256];
    char hi[256];

    escapeSqlLit(tP->value.dateRange.lo, lo, sizeof(lo));
    escapeSqlLit(tP->value.dateRange.hi, hi, sizeof(hi));
    if (plain)
      snprintf(buf, max, "v_datetime BETWEEN '%s'::timestamptz AND '%s'::timestamptz", lo, hi);
    else
      snprintf(buf, max, "(jsonb_typeof(%s) = 'string' AND (%s #>> '{}')::timestamptz BETWEEN '%s'::timestamptz AND '%s'::timestamptz)",
               path, path, lo, hi);
    return buf;
  }

  if (tP->valueType == LdQValueList)
  {
    int p = snprintf(buf, max, "(");

    for (int i = 0; i < tP->value.list.count; i++)
    {
      QItem item;

      memset(&item, 0, sizeof(item));
      item.type = tP->value.list.itemTypeV[i];
      item.s    = tP->value.list.values[i];
      item.n    = strtod(tP->value.list.values[i], NULL);
      item.b    = (strcmp(tP->value.list.values[i], "true") == 0);

      if (i > 0)
        p += snprintf(buf + p, max - p, " OR ");

      int n = equalItemSql(buf + p, max - p, path, &item, superset);
      if ((n < 0) || (p + n >= max - 4))
        return NULL;
      p += n;
    }

    snprintf(buf + p, max - p, ")");
    return buf;
  }

  QItem item;

  memset(&item, 0, sizeof(item));
  item.type = tP->valueType;
  item.n    = (tP->valueType == LdQNumber)   ? tP->value.n  : 0;
  item.b    = (tP->valueType == LdQBool)     ? tP->value.b  : false;
  item.ns   = (tP->valueType == LdQDateTime) ? tP->value.ns : 0;
  item.s    = (tP->valueType == LdQString)   ? tP->value.s  : NULL;   // a union: .s of a DateTime is not a string

  if (equalItemSql(buf, max, path, &item, superset) < 0)
    return NULL;

  return buf;
}



// -----------------------------------------------------------------------------
//
// patternSql - ~= / !~= (§ 7.2.3.3): a string target; an array by its strings - ~= any of them matches, !~=
// none does and it has one (KZ 2026-12-02: as == takes an array by an element). Anything else matches neither.
//
static char* patternSql(LdQTerm* tP, const char* path, CorAlloc* allocP)
{
  int         max   = 8192;
  char*       buf   = (char*) corAlloc(allocP, max);
  bool        plain = (path == NULL);
  const char* arr   = plain ? "v_compound" : path;
  bool        pos   = (tP->op == LdQPattern);
  char        re[1024];
  char        scalar[2400];
  char        anyStr[1400];
  char        anyMatch[2400];
  char        xCond[1400];

  escapeSqlLit(tP->value.s, re, sizeof(re));

  if (plain)
    snprintf(scalar, sizeof(scalar), "v_text %s '%s'", pos ? "~" : "!~", re);
  else
    snprintf(scalar, sizeof(scalar), "(jsonb_typeof(%s) = 'string' AND (%s #>> '{}') %s '%s')", path, path, pos ? "~" : "!~", re);

  snprintf(xCond, sizeof(xCond), "jsonb_typeof(x) = 'string' AND (x #>> '{}') ~ '%s'", re);
  arrayElementsSql(anyMatch, sizeof(anyMatch), arr, xCond);

  if (pos)
    snprintf(buf, max, "(%s OR (jsonb_typeof(%s) = 'array' AND %s))", scalar, arr, anyMatch);
  else
  {
    arrayElementsSql(anyStr, sizeof(anyStr), arr, "jsonb_typeof(x) = 'string'");
    snprintf(buf, max, "(%s OR (jsonb_typeof(%s) = 'array' AND %s AND NOT %s))", scalar, arr, anyStr, anyMatch);
  }

  return buf;
}



// -----------------------------------------------------------------------------
//
// jsonbPath - render a JSONB path expression for a § 4.9 attrPath term.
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
// Written with #> and a path array so a member name never has to be escaped
// into the operator chain. Returns the number of chars written, or -1 if the
// path does not fit.
//
static int jsonbPath(LdQTerm* tP, char* dst, int max)
{
  int  n    = 0;
  bool sub  = (tP->subPathN > 0);

  n += snprintf(dst + n, max - n, "%s #> '{", sub ? "sub_attrs" : "v_compound");

  // Sub-attribute segments, then "value" to step from the NGSI-LD node into
  // what it holds. A value path continues from there.
  for (int i = 0; i < tP->subPathN; i++)
    n += snprintf(dst + n, max - n, "%s\"%s\"", (i > 0) ? "," : "", tP->subPathV[i]);

  if (sub)
    n += snprintf(dst + n, max - n, ",\"value\"");

  for (int i = 0; i < tP->valuePathN; i++)
    n += snprintf(dst + n, max - n, "%s\"%s\"", (i > 0 || sub) ? "," : "", tP->valuePathV[i]);

  n += snprintf(dst + n, max - n, "}'");

  return (n >= max) ? -1 : n;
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
  bool row = (mode == MODE_ROW);
  char attrEsc[1024];
  escapeSqlLit(tP->attr, attrEsc, sizeof(attrEsc));

  bool        deep  = (tP->subPathN > 0) || (tP->valuePathN > 0);
  const char* extra = NULL;

  if (mode == MODE_CANDIDATES)
  {
    //
    // Served: a value of the attribute itself (number or string) - ==, a range or a list of one type,
    // <, <=, >, >=. Not !=, ~=, existence: they match by a value an instance does not have, or every one.
    //
    const char* column = NULL;

    if (deep == false)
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

      int   sz  = (int) strlen(attrEsc) + (int) strlen(extra) + (int) strlen(eq) + 128;
      char* buf = (char*) corAlloc(allocP, sz);

      snprintf(buf, sz, "entity_id IN (SELECT entity_id FROM troe_attrs WHERE attr_name = '%s'%s AND %s/*W*/)", attrEsc, extra, eq);
      return buf;
    }
  }

  //
  // observedAt is NOT in sub_attrs — timescaleEvent.c lifts it into its own
  // column on the way in. A path of exactly ".observedAt" is therefore a
  // column comparison, and the only one of the timestamps that q can reach:
  // createdAt/modifiedAt/datasetId are dropped from sub_attrs the same way,
  // but § 4.9 does not put them in an attrPath.
  //
  bool observedAtPath = (tP->subPathN == 1) && (tP->valuePathN == 0) &&
                        (strcmp(tP->subPathV[0], "observedAt") == 0);

  // Existence / non-existence check (no operator).
  if ((tP->op == LdQExists || tP->op == LdQNotExists) && tP->valueType == LdQNoValue)
  {
    char  pathBuf[1024] = { 0 };
    if (deep && !observedAtPath)
    {
      if (jsonbPath(tP, pathBuf, sizeof(pathBuf)) < 0)
        return NULL;
    }

    int   sz  = (int) strlen(attrEsc) + (int) strlen(pathBuf) + 192;
    char* buf = (char*) corAlloc(allocP, sz);

    if (row)
    {
      const char* exists = observedAtPath ? "observed_at IS NOT NULL" : (deep ? pathBuf : "TRUE");

      snprintf(buf, sz, "(attr_name <> '%s' OR %s(%s%s))", attrEsc, (tP->op == LdQNotExists) ? "NOT " : "",
               exists, (deep && !observedAtPath) ? " IS NOT NULL" : "");
    }
    else if (observedAtPath)
      snprintf(buf, sz,
               "%sEXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = '%s'"
               " AND observed_at IS NOT NULL/*W*/)",
               (tP->op == LdQNotExists) ? "NOT " : "", attrEsc);
    else if (deep)
      snprintf(buf, sz,
               "%sEXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = '%s'"
               " AND %s IS NOT NULL/*W*/)",
               (tP->op == LdQNotExists) ? "NOT " : "", attrEsc, pathBuf);
    else
      snprintf(buf, sz,
               "%sEXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = '%s'/*W*/)",
               (tP->op == LdQNotExists) ? "NOT " : "", attrEsc);
    return buf;
  }

  //
  // ==, != (§ 7.2.3.3, § 7.2.3.4) and the patterns: an array matches by its elements; != holds when the target is
  // there and meets none of the conditions of == - a value of another type is unequal. A deletion has no value:
  // it meets no comparison (KZ 2026-12-02). The orderings below compare a value of the term's own type only.
  //
  if ((observedAtPath == false) && ((tP->op == LdQEqual) || (tP->op == LdQUnequal) || (tP->op == LdQPattern) || (tP->op == LdQNotPattern)))
  {
    char        pathBuf[1024];
    const char* path = NULL;
    const char* c    = NULL;

    if (deep)
    {
      if (jsonbPath(tP, pathBuf, sizeof(pathBuf)) < 0)
        return NULL;
      path = pathBuf;
    }

    if ((tP->op == LdQPattern) || (tP->op == LdQNotPattern))
    {
      if (tP->valueType != LdQString)
        return NULL;

      c = patternSql(tP, path, allocP);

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

    int   sz  = (int) strlen(attrEsc) + (int) strlen(c) + 192;
    char* buf = (char*) corAlloc(allocP, sz);

    if (row)
      snprintf(buf, sz, "(attr_name <> '%s' OR %s)", attrEsc, c);
    else
      snprintf(buf, sz, "EXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = '%s' AND %s/*W*/)", attrEsc, c);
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
  char lhs[1200];
  char guard[1200];

  guard[0] = 0;

  if (observedAtPath)
    snprintf(lhs, sizeof(lhs), "observed_at");
  else if (deep)
  {
    char pathBuf[1024];
    if (jsonbPath(tP, pathBuf, sizeof(pathBuf)) < 0)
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
      snprintf(lhs, sizeof(lhs), "(%s #>> '{}')", pathBuf);
      (void) jType;
    }
    else
    {
      snprintf(guard, sizeof(guard), "jsonb_typeof(%s) = '%s' AND ", pathBuf, jType);
      snprintf(lhs, sizeof(lhs), "(%s #>> '{}')%s", pathBuf, cast);
    }
  }
  else
  {
    switch (tP->valueType)
    {
      case LdQNumber:
      case LdQRange:      snprintf(lhs, sizeof(lhs), "v_number");   break;
      case LdQString:     snprintf(lhs, sizeof(lhs), "v_text");     break;
      case LdQBool:       snprintf(lhs, sizeof(lhs), "v_bool");     break;
      case LdQDateTime:
      case LdQDateRange:  snprintf(lhs, sizeof(lhs), "v_datetime"); break;
      case LdQValueList:  snprintf(lhs, sizeof(lhs), "%s", "");     break;   // set in the list branch
      default:            return NULL;
    }
  }

  //
  // Right-hand side + operator.
  //
  char cond[4096];

  if ((tP->valueType == LdQRange) || (tP->valueType == LdQDateRange))
  {
    // § 4.9: a range is only meaningful for equality and its negation.
    if ((tP->op != LdQEqual) && (tP->op != LdQUnequal))
      return NULL;

    const char* neg = (tP->op == LdQUnequal) ? "NOT " : "";

    if (tP->valueType == LdQRange)
      snprintf(cond, sizeof(cond), "%s%s BETWEEN %.17g AND %.17g",
               neg, lhs, tP->value.numRange.lo, tP->value.numRange.hi);
    else
    {
      char lo[256], hi[256];
      escapeSqlLit(tP->value.dateRange.lo, lo, sizeof(lo));
      escapeSqlLit(tP->value.dateRange.hi, hi, sizeof(hi));
      snprintf(cond, sizeof(cond), "%s%s BETWEEN '%s'::timestamptz AND '%s'::timestamptz",
               neg, lhs, lo, hi);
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

    int p = snprintf(cond, sizeof(cond), "%s%s IN (",
                     (tP->op == LdQUnequal) ? "NOT " : "", col);

    for (int i = 0; i < tP->value.list.count; i++)
    {
      char esc[256];
      escapeSqlLit(tP->value.list.values[i], esc, sizeof(esc));

      if (quot)
        p += snprintf(cond + p, sizeof(cond) - p, "%s'%s'%s", (i > 0) ? "," : "", esc,
                      (listType == LdQDateTime) ? "::timestamptz" : "");
      else
        p += snprintf(cond + p, sizeof(cond) - p, "%s%s", (i > 0) ? "," : "", esc);

      if (p >= (int) sizeof(cond) - 4)
        return NULL;
    }
    snprintf(cond + p, sizeof(cond) - p, ")");
  }
  else if ((tP->op == LdQPattern) || (tP->op == LdQNotPattern))
  {
    // ~= is a POSIX regular expression, which is postgres' own ~ operator.
    char esc[512];
    escapeSqlLit(tP->value.s, esc, sizeof(esc));
    snprintf(cond, sizeof(cond), "%s %s '%s'", lhs, (tP->op == LdQPattern) ? "~" : "!~", esc);
  }
  else
  {
    const char* opSym = opSqlSymbol(tP->op);
    if (opSym == NULL)
      return NULL;

    char lit[512];

    switch (tP->valueType)
    {
      case LdQNumber:   snprintf(lit, sizeof(lit), "%.17g", tP->value.n); break;
      case LdQBool:     snprintf(lit, sizeof(lit), "%s", tP->value.b ? "TRUE" : "FALSE"); break;

      case LdQString:
      {
        char esc[256];
        escapeSqlLit(tP->value.s, esc, sizeof(esc));
        snprintf(lit, sizeof(lit), "'%s'", esc);
        break;
      }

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

    snprintf(cond, sizeof(cond), "%s %s %s", lhs, opSym, lit);
  }

  if ((deep == false) && (observedAtPath == false))      // a Relationship's object answers == and != only (§ 7.2.3.3)
    snprintf(guard, sizeof(guard), "attr_kind NOT IN (2, 7) AND ");   // a candidate is a superset: q checks it

  int   sz  = (int) strlen(attrEsc) + (int) strlen(guard) + (int) strlen(cond) + ((extra != NULL)? (int) strlen(extra) : 0) + 128;
  char* buf = (char*) corAlloc(allocP, sz);

  if (mode == MODE_CANDIDATES)
    snprintf(buf, sz, "entity_id IN (SELECT entity_id FROM troe_attrs WHERE attr_name = '%s'%s AND %s/*W*/)", attrEsc, extra, cond);
  else if (row)
    snprintf(buf, sz, "(attr_name <> '%s' OR (%s%s))", attrEsc, guard, cond);
  else
    snprintf(buf, sz,
             "EXISTS (SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = '%s' AND %s%s/*W*/)",
             attrEsc, guard, cond);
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
