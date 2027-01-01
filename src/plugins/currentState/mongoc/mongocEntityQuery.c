//
// FILE            mongocEntityQuery.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <mongoc/mongoc.h>                           // mongoc_collection_t, mongoc_collection_find_with_opts
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // strtod
#include <string.h>                                  // strlen, strcmp

#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/corAllocStrdup.h"                     // corAllocStrdup
#include "corAlloc/corAllocPrintf.h"                     // corAllocPrintf
#include "corLog/corLog.h"                               // COR_E
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeArray, corTreeChildAdd, corTreeFloat, corTreeChildRemove
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corRest/CorRestState.h"                      // corRest
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_SCOPE, LD_VOCAB_CREATED_AT
#include "corNgsild/LdGeoRel.h"                      // LdGeoRel, LdGeoRelType
#include "corNgsild/ldGeopropertyAny.h"              // ldGeopropertyAny
#include "corNgsild/ldCheckDateTime.h"              // ldIsoToNanoseconds
#include "corNgsild/ldTemporalValue.h"              // ldTemporalValueParse, LdTemporalTime
#include "currentState/mongoc/mongocGlobals.h"               // mongocDbGeoExact
#include "currentState/mongoc/mongocArrayBegin.h"    // mongocArrayBegin
#include "currentState/mongoc/mongocGeoIndex.h"    // mongocGeoIndexPaths
#include "corNgsild/LdQ.h"                           // LdQNode, LdQTermNode, ...
#include "corNgsild/LdScopeExpr.h"                    // LdScopeExpr
#include "corNgsild/LdEntitySelector.h"               // LdEntitySelector
#include "corNgsild/LdTypeExpr.h"                     // LdTypeExpr, LdTypeGroup
#include "corNgsild/ldScopeMatch.h"                    // ldScopeToRegex
#include "corNgsild/LdProblem.h"                       // LD_ERROR_BAD_REQUEST_DATA, LD_ERROR_INTERNAL_ERROR

#include "db/DbDriver.h"                             // DB_OK, DB_ERR
#include "currentState/mongoc/mongocDotEscape.h"                  // mongocEscapeDotsInKey
#include "currentState/mongoc/mongocBsonToTree.h"                 // mongocEntityBsonToTree
#include "shared/geoMatch.h"                                       // geoDistanceOrder, geoMatch
#include "currentState/mongoc/mongocEntityQuery.h"                // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop




// -----------------------------------------------------------------------------
//
// Shared state from mongocInit.c
//
extern mongoc_client_pool_t*  poolP;



// -----------------------------------------------------------------------------
//
// bsonInArray - append a $in array for a NULL-terminated string vector
//
static void bsonInArray(bson_t* filterP, const char* field, char** valV)
{
  bson_t in;
  bson_t array;

  bson_append_document_begin(filterP, field, -1, &in);
  mongocArrayBegin(&in, "$in", 3, &array);

  for (int ix = 0; valV[ix] != NULL; ix++)
  {
    char key[16];
    int  keyLen = snprintf(key, sizeof(key), "%d", ix);
    bson_append_utf8(&array, key, keyLen, valV[ix], -1);
  }

  bson_append_array_end(&in, &array);
  bson_append_document_end(filterP, &in);
}




// -----------------------------------------------------------------------------
//
// scopeRegex - a scope pattern as a regex, however long the pattern
//
// A character is at most five in the regex ('+' - "[^/]+"), "/#" is seven, and there are the '^', the '$' and the zero
//
static const char* scopeRegex(const char* pattern)
{
  int   size  = 5 * strlen(pattern) + 8;
  char* regex = corAlloc(corRest.kallocP, size);

  ldScopeToRegex(pattern, regex, size);
  return regex;
}



// -----------------------------------------------------------------------------
//
// bsonAppendScopeFilter - build BSON filter for scopeQ expression
//
static void bsonAppendScopeFilter(bson_t* filterP, LdScopeExpr* scopeExpr)
{
  const char* scopeKey = mongocEscapeDotsInKey(LD_VOCAB_SCOPE);

  //
  // Simple case: one group with one pattern
  //
  if (scopeExpr->groupCount == 1 && scopeExpr->groupV[0].count == 1)
  {
    const char* regex = scopeRegex(scopeExpr->groupV[0].scopeV[0]);

    bson_t regexDoc;
    bson_append_document_begin(filterP, scopeKey, -1, &regexDoc);
    bson_append_regex(&regexDoc, "$regex", 6, regex, "");
    bson_append_document_end(filterP, &regexDoc);
    return;
  }

  //
  // Simple case: all groups have count==1 - pure OR, use $or with $regex
  //
  if (scopeExpr->isSimple)
  {
    bson_t orArray;
    mongocArrayBegin(filterP, "$or", 3, &orArray);

    for (int gix = 0; gix < scopeExpr->groupCount; gix++)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", gix);

      const char* regex = scopeRegex(scopeExpr->groupV[gix].scopeV[0]);

      bson_t orElem;
      bson_append_document_begin(&orArray, key, keyLen, &orElem);

      bson_t regexDoc;
      bson_append_document_begin(&orElem, scopeKey, -1, &regexDoc);
      bson_append_regex(&regexDoc, "$regex", 6, regex, "");
      bson_append_document_end(&orElem, &regexDoc);

      bson_append_document_end(&orArray, &orElem);
    }

    bson_append_array_end(filterP, &orArray);
    return;
  }

  //
  // Complex case: OR of AND groups
  //
  bson_t orArray;
  mongocArrayBegin(filterP, "$or", 3, &orArray);

  for (int gix = 0; gix < scopeExpr->groupCount; gix++)
  {
    char key[16];
    int  keyLen = snprintf(key, sizeof(key), "%d", gix);

    LdScopeGroup* grp = &scopeExpr->groupV[gix];
    bson_t        orElem;
    bson_append_document_begin(&orArray, key, keyLen, &orElem);

    if (grp->count == 1)
    {
      const char* regex = scopeRegex(grp->scopeV[0]);

      bson_t regexDoc;
      bson_append_document_begin(&orElem, scopeKey, -1, &regexDoc);
      bson_append_regex(&regexDoc, "$regex", 6, regex, "");
      bson_append_document_end(&orElem, &regexDoc);
    }
    else
    {
      //
      // One $and element per pattern of the group.
      //
      // An entity carrying a single scope stores it as a string, not as an array of one, and
      // $elemMatch never matches a string - so $all + $elemMatch would drop exactly those
      // entities. A plain $regex on the field matches a string as well as any element of an
      // array, which is also what the in-broker matcher does for the very same expression.
      //
      bson_t andArray;

      mongocArrayBegin(&orElem, "$and", 4, &andArray);

      for (int six = 0; six < grp->count; six++)
      {
        char skey[16];
        int  skeyLen = snprintf(skey, sizeof(skey), "%d", six);

        const char* regex = scopeRegex(grp->scopeV[six]);

        bson_t andElem;
        bson_t regexDoc;

        bson_append_document_begin(&andArray, skey, skeyLen, &andElem);
        bson_append_document_begin(&andElem, scopeKey, -1, &regexDoc);
        bson_append_regex(&regexDoc, "$regex", 6, regex, "");
        bson_append_document_end(&andElem, &regexDoc);
        bson_append_document_end(&andArray, &andElem);
      }

      bson_append_array_end(&orElem, &andArray);
    }

    bson_append_document_end(&orArray, &orElem);
  }

  bson_append_array_end(filterP, &orArray);
}



// -----------------------------------------------------------------------------
//
// jsonEsc - s escaped for a JSON string literal, whole, in the request's allocator; NULL: no room
//
// EVERY client-given text that goes into the JSON of a $expr goes through here - the q value AND the field paths
// (attribute names, sub-attribute names, value-path members): a '"' left as it is ends the JSON string and what
// follows it is JSON of the client's - a $expr of the client's.
//
static char* jsonEsc(const char* src)
{
  if (src == NULL)
    return NULL;

  char* dst = (char*) corAlloc(corRest.kallocP, 6 * strlen(src) + 1);   // "\u001f": six for one, at the most

  if (dst == NULL)
    return NULL;

  int j = 0;
  for (int i = 0; src[i] != 0; i++)
  {
    unsigned char c = (unsigned char) src[i];
    if      (c == '"' || c == '\\') { dst[j++] = '\\'; dst[j++] = c;   }
    else if (c == '\n')             { dst[j++] = '\\'; dst[j++] = 'n'; }
    else if (c == '\r')             { dst[j++] = '\\'; dst[j++] = 'r'; }
    else if (c == '\t')             { dst[j++] = '\\'; dst[j++] = 't'; }
    else if (c < 0x20)              { snprintf(&dst[j], 7, "\\u%04x", c); j += 6; }
    else                             dst[j++] = c;
  }
  dst[j] = 0;

  return dst;
}



// -----------------------------------------------------------------------------
//
// pathSegAppend - path + "." + seg, the dots of seg escaped, in the request's allocator; NULL in, NULL out
//
// A field path is as long as the client's q made it: no fixed buffer.
//
static char* pathSegAppend(const char* path, const char* seg)
{
  if (path == NULL)
    return NULL;

  return corAllocPrintf(corRest.kallocP, "%s.%s", path, mongocEscapeDotsInKey(seg));
}



// -----------------------------------------------------------------------------
//
// bsonAppendLangWildcard - § 7.2.3.4 item 5 "[*]" (no natural language) match.
//
// MongoDB cannot wildcard the keys of an object in a plain field path, so the
// languageMap (an object at langPath) is turned into an array of {k,v} pairs
// with $objectToArray inside a $expr, and matched against ANY key's value —
// scalar or a single array element. Negative operators (!= / notPattern) require
// that NO key match, so the positive predicate is wrapped in $not. Relational
// operators are not meaningful over language text and are left to fall through
// (they resolve to a literal "*" key that never exists → no match), so this only
// handles == / != / pattern / notPattern. instPath names the instance object: its
// "type" must be LanguageProperty, for the negative operators too.
//
static void bsonAppendLangWildcard(bson_t* docP, const char* instPath, const char* langPath, LdQTerm* term)
{
  CorAlloc* kaP     = corRest.kallocP;
  char*     pred    = NULL;   // per-element positive predicate over "$$kv.v"
  bool      pattern = (term->op == LdQPattern) || (term->op == LdQNotPattern);

  if ((term->valueType == LdQString) || (term->valueType == LdQNoValue))
  {
    char* esc = jsonEsc(term->value.s);

    if (esc == NULL)
      return;

    if (pattern)
      pred = corAllocPrintf(kaP,
        "{\"$or\":["
          "{\"$and\":[{\"$eq\":[{\"$type\":\"$$kv.v\"},\"string\"]},{\"$regexMatch\":{\"input\":\"$$kv.v\",\"regex\":\"%s\"}}]},"
          "{\"$and\":[{\"$isArray\":\"$$kv.v\"},{\"$anyElementTrue\":{\"$map\":{\"input\":\"$$kv.v\",\"as\":\"e\",\"in\":{\"$and\":[{\"$eq\":[{\"$type\":\"$$e\"},\"string\"]},{\"$regexMatch\":{\"input\":\"$$e\",\"regex\":\"%s\"}}]}}}}]}"
        "]}", esc, esc);
    else
      pred = corAllocPrintf(kaP,
        "{\"$or\":[{\"$eq\":[\"$$kv.v\",\"%s\"]},{\"$and\":[{\"$isArray\":\"$$kv.v\"},{\"$in\":[\"%s\",\"$$kv.v\"]}]}]}", esc, esc);
  }
  else if (term->valueType == LdQNumber)
  {
    char num[64];
    snprintf(num, sizeof(num), "%.17g", term->value.n);
    pred = corAllocPrintf(kaP,
      "{\"$or\":[{\"$eq\":[\"$$kv.v\",%s]},{\"$and\":[{\"$isArray\":\"$$kv.v\"},{\"$in\":[%s,\"$$kv.v\"]}]}]}", num, num);
  }
  else if (term->valueType == LdQBool)
  {
    const char* b = term->value.b ? "true" : "false";
    pred = corAllocPrintf(kaP,
      "{\"$or\":[{\"$eq\":[\"$$kv.v\",%s]},{\"$and\":[{\"$isArray\":\"$$kv.v\"},{\"$in\":[%s,\"$$kv.v\"]}]}]}", b, b);
  }
  else
    return;   // unsupported value type for a "[*]" term

  bool  negative  = (term->op == LdQUnequal) || (term->op == LdQNotPattern);
  char* langPathJ = jsonEsc(langPath);
  char* instPathJ = jsonEsc(instPath);

  if ((pred == NULL) || (langPathJ == NULL) || (instPathJ == NULL))
    return;

  char* any = corAllocPrintf(kaP,
    "{\"$anyElementTrue\":{\"$map\":{\"input\":{\"$objectToArray\":\"$%s\"},\"as\":\"kv\",\"in\":%s}}}",
    langPathJ, pred);

  //
  // Only a LanguageProperty has a languageMap to look into (API call 2026-11-10) - for the negative
  // operators too: "no key equals" is no answer for an Attribute that has no keys. The type test goes
  // FIRST: $and stops at the first false, and an Entity without the Attribute must not reach
  // $objectToArray - of a missing field it gives null, and $anyElementTrue of null fails the whole
  // query (a 500 for every "[*]" query over a type where one Entity lacked the Attribute).
  //
  char* cond = (any == NULL) ? NULL :
               negative     ? corAllocPrintf(kaP, "{\"$and\":[{\"$eq\":[\"$%s.type\",\"LanguageProperty\"]},{\"$not\":[%s]}]}", instPathJ, any)
                            : corAllocPrintf(kaP, "{\"$and\":[{\"$eq\":[\"$%s.type\",\"LanguageProperty\"]},%s]}", instPathJ, any);

  if (cond == NULL)
    return;

  bson_error_t error;
  bson_t*      condP = bson_new_from_json((const uint8_t*) cond, -1, &error);
  if (condP != NULL)
  {
    bson_append_document(docP, "$expr", 5, condP);
    bson_destroy(condP);
  }
}



#if COR_FEATURE_Q_PREFILTER
// -----------------------------------------------------------------------------
//
// bsonAppendInstancePrefilter - what an index can serve, in front of the exact $expr of a positive term
//
// The $expr of bsonAppendMultiInstanceTerm looks into every instance of the Attribute, and no index can
// serve it: every query with a q value term read the whole collection. In front of it goes a condition
// that an index on <attr>.@none.value can serve, and that holds for every Entity the $expr matches:
//
//   { $and: [ { $or: [ { <attr>.@none[.sub...].value[.member...]: <the same comparison> },
//                      { <attr>.@datasetIds: true } ] } ] }
//
// An Attribute with an instance of a datasetId is marked so (@datasetIds, mongocTreeToBson.c) and always
// passes on to the $expr; one without has only the default instance, and the field path
// compares as the $expr does - type-bracketed, an array value by its elements - or wider (a Relationship,
// an array whose elements meet a range's bounds one each), never narrower. The $expr still decides.
//
// Only the positive operators: != and !~= match an Entity whose value is NOT the one compared, and that
// no index lists. A DateTime range matches nothing ($expr) - left as it is.
//
// In a $and of its own: a lone q term goes into the filter's top level, which may hold a $or (a type
// expression).
//
static void bsonAppendInstancePrefilter(bson_t* docP, const char* attrPath, LdQTerm* term)
{
  if ((term->op == LdQUnequal) || (term->op == LdQNotPattern) || (term->valueType == LdQDateRange))
    return;

  char* path = corAllocPrintf(corRest.kallocP, "%s.@none", attrPath);

  for (int i = 0; i < term->subPathN; i++)
    path = pathSegAppend(path, term->subPathV[i]);

  if (term->memberLeaf == false)                     // valueType, objectType, unitCode: the member is the value
    path = pathSegAppend(path, "value");

  for (int i = 0; i < term->valuePathN; i++)
    path = pathSegAppend(path, term->valuePathV[i]);

  char* dsPath = corAllocPrintf(corRest.kallocP, "%s.@datasetIds", attrPath);

  if ((path == NULL) || (dsPath == NULL))
    return;

  const char* relOp = NULL;

  switch (term->op)
  {
  case LdQGreater:   relOp = "$gt";  break;
  case LdQLess:      relOp = "$lt";  break;
  case LdQGreaterEq: relOp = "$gte"; break;
  case LdQLessEq:    relOp = "$lte"; break;
  default:                           break;
  }

  bson_t andArray, andElem, orArray, orElem, opDoc, inArray;

  mongocArrayBegin(docP, "$and", 4, &andArray);
  bson_append_document_begin(&andArray, "0", 1, &andElem);
  mongocArrayBegin(&andElem, "$or", 3, &orArray);
  bson_append_document_begin(&orArray, "0", 1, &orElem);

  if (term->valueType == LdQString)
  {
    if (term->op == LdQPattern)
    {
      bson_append_document_begin(&orElem, path, -1, &opDoc);
      bson_append_regex(&opDoc, "$regex", 6, term->value.s, "");
      bson_append_document_end(&orElem, &opDoc);
    }
    else if (relOp != NULL)
    {
      bson_append_document_begin(&orElem, path, -1, &opDoc);
      bson_append_utf8(&opDoc, relOp, -1, term->value.s, -1);
      bson_append_document_end(&orElem, &opDoc);
    }
    else
      bson_append_utf8(&orElem, path, -1, term->value.s, -1);
  }
  else if (term->valueType == LdQNumber)
  {
    if (relOp != NULL)
    {
      bson_append_document_begin(&orElem, path, -1, &opDoc);
      bson_append_double(&opDoc, relOp, -1, term->value.n);
      bson_append_document_end(&orElem, &opDoc);
    }
    else
      bson_append_double(&orElem, path, -1, term->value.n);
  }
  else if (term->valueType == LdQBool)
    bson_append_bool(&orElem, path, -1, term->value.b);
  else if (term->valueType == LdQRange)
  {
    bson_append_document_begin(&orElem, path, -1, &opDoc);
    bson_append_double(&opDoc, "$gte", 4, term->value.numRange.lo);
    bson_append_double(&opDoc, "$lte", 4, term->value.numRange.hi);
    bson_append_document_end(&orElem, &opDoc);
  }
  else if (term->valueType == LdQValueList)
  {
    bson_append_document_begin(&orElem, path, -1, &opDoc);
    mongocArrayBegin(&opDoc, "$in", 3, &inArray);

    for (int i = 0; i < term->value.list.count; i++)
    {
      char         key[16];
      int          keyLen   = snprintf(key, sizeof(key), "%d", i);
      LdQValueType itemType = term->value.list.itemTypeV[i];

      if (itemType == LdQNumber)
        bson_append_double(&inArray, key, keyLen, strtod(term->value.list.values[i], NULL));
      else if (itemType == LdQBool)
        bson_append_bool(&inArray, key, keyLen, strcmp(term->value.list.values[i], "true") == 0);
      else if (itemType == LdQDateTime)   // a time, stored as int64 - not its text
        bson_append_int64(&inArray, key, keyLen, ldIsoToNanoseconds(term->value.list.values[i]));
      else
        bson_append_utf8(&inArray, key, keyLen, term->value.list.values[i], -1);
    }

    bson_append_array_end(&opDoc, &inArray);
    bson_append_document_end(&orElem, &opDoc);
  }

  bson_append_document_end(&orArray, &orElem);

  bson_append_document_begin(&orArray, "1", 1, &orElem);
  bson_append_bool(&orElem, dsPath, -1, true);
  bson_append_document_end(&orArray, &orElem);

  bson_append_array_end(&andElem, &orArray);
  bson_append_document_end(&andArray, &andElem);
  bson_append_array_end(docP, &andArray);
}
#endif



// -----------------------------------------------------------------------------
//
// bsonAppendMultiInstanceTerm - one q term against EVERY instance of an Attribute
//
// Clause 7: with several instances and no datasetId addressed, the target value
// is "any Value of such instances". The field path we would otherwise build is
// <attr>.@none.value, which only ever reaches the DEFAULT instance - so a value
// living on a datasetId instance was invisible to q, and an Attribute with no
// default instance at all could not be matched by any comparison term.
//
// Instance keys are datasetIds, i.e. arbitrary and unknown at query-build time,
// and Mongo cannot wildcard object keys in a field path. That is the same
// obstacle the "[*]" languageMap term already has, so the same answer:
// $objectToArray over the attribute, then $anyElementTrue over a per-instance
// predicate. Sub-attribute and value-path segments just extend that predicate.
//
// Positive operators take ANY instance; the negative ones need EVERY instance to
// satisfy them, which is "no instance satisfies the positive form" - exactly how
// bsonAppendLangWildcard negates, and what the in-broker matcher does.
//
// Returns false when the term shape is not handled here, and the caller falls
// back to the plain field path.
//
static bool bsonAppendMultiInstanceTerm(bson_t* docP, const char* attrPath, LdQTerm* term)
{
  //
  // Where the value sits INSIDE one instance: $$kv.v[.sub...].value[.member...]
  // (the DB model renames every value key to "value" whatever the Attribute
  // type, so this one spelling covers a Relationship's object too).
  //
  CorAlloc* kaP   = corRest.kallocP;
  char*     vpath = corAllocStrdup(kaP, "$$kv.v");

  for (int i = 0; i < term->subPathN; i++)
    vpath = pathSegAppend(vpath, term->subPathV[i]);

  if (term->memberLeaf == false)                     // valueType, objectType, unitCode: the member is the value
    vpath = pathSegAppend(vpath, "value");

  //
  // § 7.2.3.3: "If the target element corresponds to a Relationship or
  // ListRelationship, the combination of such target element with any operator
  // different than equal or unequal shall result in NOT MATCHING."
  //
  // The instance object is $$kv.v and it carries its own `type`, so the rule is
  // one more conjunct on the operators that need it. A Relationship's target is
  // a URI and a URI has no order - `r>"mid"` was matching on the alphabetical
  // accident that "urn:x:14" sorts after "mid".
  //
  const char* notRel = "{\"$not\":[{\"$in\":[\"$$kv.v.type\",[\"Relationship\",\"ListRelationship\"]]}]},";

  for (int i = 0; i < term->valuePathN; i++)
  {
    if (strcmp(term->valuePathV[i], "*") == 0)
      return false;                                  // "[*]" keeps its own handling
    vpath = pathSegAppend(vpath, term->valuePathV[i]);
  }

  //
  // In the JSON of the $expr the paths are JSON-escaped: each is made of client-given names, a '"' in one included
  //
  char* vexpr     = jsonEsc(vpath);
  char* attrPathJ = jsonEsc(attrPath);

  if ((vexpr == NULL) || (attrPathJ == NULL))
    return false;

  //
  // The per-instance POSITIVE predicate. Negative operators reuse it and negate
  // the whole $anyElementTrue, so this only ever builds the positive form.
  //
  char*       pred    = NULL;
  bool        pattern = (term->op == LdQPattern) || (term->op == LdQNotPattern);
  const char* relOp   = NULL;

  switch (term->op)
  {
  case LdQGreater:   relOp = "$gt";  break;
  case LdQLess:      relOp = "$lt";  break;
  case LdQGreaterEq: relOp = "$gte"; break;
  case LdQLessEq:    relOp = "$lte"; break;
  default:                           break;
  }

  if (term->valueType == LdQString)
  {
    char* esc = jsonEsc(term->value.s);

    if (esc == NULL)
      return false;

    if (pattern)
      //
      // A string target, or ANY string element of an array target. The array
      // half is not a ListProperty nicety: a languageMap value may itself be an
      // array of strings (§ 5.2.6.4.6), so `description[*]~=pain` has to find
      // "pain" inside ["schmerz","pain"] - and the in-broker matcher has always
      // walked it, so without this the two backends answer differently for a
      // plain Property whose value is an array.
      //
      // Equality expresses the same idea one line below with $isArray + $in;
      // a regex needs the walk spelled out. Non-string elements are skipped
      // rather than compared, which is what keeps `!~=` - the negation of this
      // whole predicate - from reporting a NUMERIC array as "does not match".
      //
      pred = corAllocPrintf(kaP,
        "{\"$and\":[%s{\"$or\":["
          "{\"$and\":[{\"$eq\":[{\"$type\":\"%s\"},\"string\"]},"
                     "{\"$regexMatch\":{\"input\":\"%s\",\"regex\":\"%s\"}}]},"
          "{\"$and\":[{\"$isArray\":\"%s\"},"
                     "{\"$anyElementTrue\":{\"$map\":{\"input\":\"%s\",\"as\":\"e\","
                       "\"in\":{\"$and\":[{\"$eq\":[{\"$type\":\"$$e\"},\"string\"]},"
                                          "{\"$regexMatch\":{\"input\":\"$$e\",\"regex\":\"%s\"}}]}}}}]}"
        "]}]}",
        notRel, vexpr, vexpr, esc, vexpr, vexpr, esc);
    else if (relOp != NULL)
      // Guard the type: Mongo orders ACROSS BSON types, so an unguarded $gt
      // would let a number satisfy a string comparison.
      pred = corAllocPrintf(kaP,
        "{\"$and\":[%s{\"$eq\":[{\"$type\":\"%s\"},\"string\"]},{\"%s\":[\"%s\",\"%s\"]}]}",
        notRel, vexpr, relOp, vexpr, esc);
    else
      pred = corAllocPrintf(kaP,
        "{\"$or\":[{\"$eq\":[\"%s\",\"%s\"]},{\"$and\":[{\"$isArray\":\"%s\"},{\"$in\":[\"%s\",\"%s\"]}]}]}",
        vexpr, esc, vexpr, esc, vexpr);
  }
  else if (term->valueType == LdQNumber)
  {
    if (pattern)
      return false;

    char num[64];
    snprintf(num, sizeof(num), "%.17g", term->value.n);

    //
    // A user-defined TemporalProperty's time is an int64 too - and no number (a type mismatch, § 7.2.3.3)
    //
    const char* notTime = "{\"$ne\":[\"$$kv.v.type\",\"TemporalProperty\"]},";

    if (relOp != NULL)
      pred = corAllocPrintf(kaP,
        "{\"$and\":[%s%s{\"$in\":[{\"$type\":\"%s\"},[\"double\",\"int\",\"long\",\"decimal\"]]},{\"%s\":[\"%s\",%s]}]}",
        notRel, notTime, vexpr, relOp, vexpr, num);
    else
      pred = corAllocPrintf(kaP,
        "{\"$and\":[%s{\"$or\":[{\"$eq\":[\"%s\",%s]},{\"$and\":[{\"$isArray\":\"%s\"},{\"$in\":[%s,\"%s\"]}]}]}]}",
        notTime, vexpr, num, vexpr, num, vexpr);
  }
  else if (term->valueType == LdQBool)
  {
    if (pattern || (relOp != NULL))
      return false;

    const char* b = term->value.b ? "true" : "false";
    pred = corAllocPrintf(kaP,
      "{\"$or\":[{\"$eq\":[\"%s\",%s]},{\"$and\":[{\"$isArray\":\"%s\"},{\"$in\":[%s,\"%s\"]}]}]}",
      vexpr, b, vexpr, b, vexpr);
  }
  else if (term->valueType == LdQDateRange)
  {
    //
    // A DateTime range: unquoted, its bounds are DateTimes, and a DateTime compares with no stored
    // Value - a DateTime-valued Property holds { "@type": "DateTime", "@value": ... }, a String holds
    // a string. No instance matches, as with a single unquoted DateTime and as in the in-broker
    // matcher; observedAt / createdAt / modifiedAt took their own path above.
    //
    pred = corAllocStrdup(kaP, "{\"$eq\":[1,0]}");
  }
  else if (term->valueType == LdQRange)
  {
    //
    // § 7.2.3.4 condition 3 - the target value is within the range - on every instance, like any
    // other comparison (the old path saw <attr>.@none.value only). A range orders, so a Relationship's
    // URI is NOT MATCHING (§ 7.2.3.3), and the bounds compare only with a number. An array value is in
    // the range when one of its elements is, the field-path semantics of the old $gte/$lte.
    //
    char lo[64];
    char hi[64];

    snprintf(lo, sizeof(lo), "%.17g", term->value.numRange.lo);
    snprintf(hi, sizeof(hi), "%.17g", term->value.numRange.hi);

    char* elem = corAllocPrintf(kaP,
      "{\"$and\":[{\"$in\":[{\"$type\":\"%s\"},[\"double\",\"int\",\"long\",\"decimal\"]]},{\"$gte\":[\"%s\",%s]},{\"$lte\":[\"%s\",%s]}]}",
      vexpr, vexpr, lo, vexpr, hi);
    char* arr = corAllocPrintf(kaP,
      "{\"$and\":[{\"$isArray\":\"%s\"},{\"$anyElementTrue\":{\"$map\":{\"input\":\"%s\",\"as\":\"e\",\"in\":"
      "{\"$and\":[{\"$in\":[{\"$type\":\"$$e\"},[\"double\",\"int\",\"long\",\"decimal\"]]},{\"$gte\":[\"$$e\",%s]},{\"$lte\":[\"$$e\",%s]}]}}}}]}",
      vexpr, vexpr, lo, hi);

    // ... and no TemporalProperty: its time is an int64, and no number (§ 7.2.3.3)
    if ((elem == NULL) || (arr == NULL))
      return false;

    pred = corAllocPrintf(kaP, "{\"$and\":[%s{\"$ne\":[\"$$kv.v.type\",\"TemporalProperty\"]},{\"$or\":[%s,%s]}]}", notRel, elem, arr);
  }
  else if (term->valueType == LdQValueList)
  {
    //
    // § 7.2.3.4 condition 2 - the target value equals any of the list values - on every instance: one
    // equality per item, each the same as a single-value == (an array value holding the item matches).
    // Items keep their own type (LdQValue). Each item's text on its own, and all of them copied together
    // once: the list is as long as the client made it.
    //
    int    count    = term->value.list.count;
    char** itemV    = (char**) corAlloc(kaP, count * sizeof(char*));
    size_t itemsLen = 0;

    if (itemV == NULL)
      return false;

    for (int i = 0; i < count; i++)
    {
      char         lit[64];
      const char*  litP     = lit;
      LdQValueType itemType = term->value.list.itemTypeV[i];
      const char*  v        = term->value.list.values[i];

      if (itemType == LdQNumber)
        snprintf(lit, sizeof(lit), "%.17g", strtod(v, NULL));
      else if (itemType == LdQBool)
        snprintf(lit, sizeof(lit), "%s", (strcmp(v, "true") == 0) ? "true" : "false");
      else if (itemType == LdQDateTime)   // a time, stored as int64 - not its text
        snprintf(lit, sizeof(lit), "{\"$numberLong\":\"%lld\"}", (long long) ldIsoToNanoseconds(v));
      else
      {
        char* esc = jsonEsc(v);

        if ((esc == NULL) || ((litP = corAllocPrintf(kaP, "\"%s\"", esc)) == NULL))
          return false;
      }

      if (itemType == LdQNumber)   // a number is no TemporalProperty's time, an int64 too (§ 7.2.3.3)
        itemV[i] = corAllocPrintf(kaP,
          "%s{\"$and\":[{\"$ne\":[\"$$kv.v.type\",\"TemporalProperty\"]},{\"$or\":[{\"$eq\":[\"%s\",%s]},{\"$and\":[{\"$isArray\":\"%s\"},{\"$in\":[%s,\"%s\"]}]}]}]}",
          (i == 0) ? "" : ",", vexpr, litP, vexpr, litP, vexpr);
      else
        itemV[i] = corAllocPrintf(kaP,
          "%s{\"$eq\":[\"%s\",%s]},{\"$and\":[{\"$isArray\":\"%s\"},{\"$in\":[%s,\"%s\"]}]}",
          (i == 0) ? "" : ",", vexpr, litP, vexpr, litP, vexpr);

      if (itemV[i] == NULL)
        return false;
      itemsLen += strlen(itemV[i]);
    }

    pred = (char*) corAlloc(kaP, sizeof("{\"$or\":[") - 1 + itemsLen + sizeof("]}"));

    if (pred != NULL)
    {
      char* toP = pred;

      memcpy(toP, "{\"$or\":[", sizeof("{\"$or\":[") - 1);
      toP += sizeof("{\"$or\":[") - 1;

      for (int i = 0; i < count; i++)
      {
        size_t len = strlen(itemV[i]);

        memcpy(toP, itemV[i], len);
        toP += len;
      }
      memcpy(toP, "]}", sizeof("]}"));
    }
  }
  else
    return false;

  bool negative = (term->op == LdQUnequal) || (term->op == LdQNotPattern);

  if (pred == NULL)                                  // the allocator could not give that much: the plain path
    return false;

  char* any = corAllocPrintf(kaP,
    "{\"$and\":["
      "{\"$eq\":[{\"$type\":\"$%s\"},\"object\"]},"
      "{\"$anyElementTrue\":{\"$map\":{\"input\":{\"$objectToArray\":\"$%s\"},\"as\":\"kv\",\"in\":%s}}}"
    "]}",
    attrPathJ, attrPathJ, pred);

  char* cond = NULL;

  if (any == NULL)
    return false;

  if (negative)
  {
    //
    // EVERY instance must satisfy != / notPattern, i.e. none satisfies the
    // positive form - but the value under test must still be PRESENT, since an
    // Entity that does not have it does not "have a value different from X"
    // (§ 7.2.3: a term over an attrPath that is not in the Entity is false).
    //
    // Two guards, and both are needed. The $type check on attrPath says the
    // Attribute is there; it says nothing about the rest of the path, so on
    // `q=a.b.c!=1` an Entity holding `a` and no `a.b.c` used to pass it and
    // then match, because $not over a missing field is true. That answer also
    // contradicted the same backend's reply to `q=!a.b.c`, which correctly
    // listed the very same Entity as NOT having the path.
    //
    // The second guard requires the full per-instance expression - sub-path,
    // value and value-path included - to resolve in at least one instance. At
    // depth 0 it costs nothing: a stored Attribute always has its value.
    //
    // When the value is an array, a value-path that no element carries resolves
    // to an EMPTY array (Mongo maps the dot-path over the elements), whose $type
    // is "array", not "missing" - so the bare $type check would call the path
    // present and let an Entity that does not have it match != / !~=. An array
    // must therefore be non-empty to count as present; a scalar keeps the $type
    // check (a $size on it would error).
    //
    char* presence = corAllocPrintf(kaP,
      "{\"$anyElementTrue\":{\"$map\":{\"input\":{\"$objectToArray\":\"$%s\"},\"as\":\"kv\","
      "\"in\":{\"$cond\":[{\"$isArray\":\"%s\"},{\"$gt\":[{\"$size\":\"%s\"},0]},{\"$ne\":[{\"$type\":\"%s\"},\"missing\"]}]}}}}",
      attrPathJ, vexpr, vexpr, vexpr);

    //
    // notPattern needs one guard MORE, and it has to sit OUTSIDE the negation.
    // § 7.2.3.3 makes the two negatives asymmetric, deliberately:
    //
    //   !=   "if the data type of the target value and the data type of the
    //         Query Term value are different, they shall be considered UNEQUAL"
    //   !~=  "if the target value data type is different than String it shall be
    //         considered as NOT MATCHING"
    //
    // The positive predicate carries a string type-check inside it, so negating
    // the whole thing turns "wrong type" into "matches" - right for !=, wrong for
    // !~=. For a pattern the type-check is therefore asserted positively and only
    // the regex is negated: a numeric Property is not "a value that does not
    // match /alp/", it is a value the operator cannot be applied to.
    //
    char* strGuard = (char*) "";
    if (pattern)
      //
      // ...and it has to be a string that the operator may be applied to at all:
      // § 7.2.3.3 keeps a Relationship to equal and unequal, and a Relationship's
      // object IS a string, so without the second conjunct it sails through the
      // type check. Both belong OUTSIDE the negation for the same reason - the
      // positive predicate is false for an excluded target, and negating false
      // is a match.
      //
      strGuard = corAllocPrintf(kaP,
        "{\"$anyElementTrue\":{\"$map\":{\"input\":{\"$objectToArray\":\"$%s\"},\"as\":\"kv\","
        "\"in\":{\"$and\":["
          "{\"$or\":[{\"$eq\":[{\"$type\":\"%s\"},\"string\"]},"
                     "{\"$and\":[{\"$isArray\":\"%s\"},"
                                "{\"$anyElementTrue\":{\"$map\":{\"input\":\"%s\",\"as\":\"e\","
                                  "\"in\":{\"$eq\":[{\"$type\":\"$$e\"},\"string\"]}}}}]}]},"
          "{\"$not\":[{\"$in\":[\"$$kv.v.type\",[\"Relationship\",\"ListRelationship\"]]}]}]}}}},",
        attrPathJ, vexpr, vexpr, vexpr);

    if ((presence == NULL) || (strGuard == NULL))
      return false;

    cond = corAllocPrintf(kaP,
      "{\"$and\":[{\"$eq\":[{\"$type\":\"$%s\"},\"object\"]},%s,%s{\"$not\":[%s]}]}",
      attrPathJ, presence, strGuard, any);
  }
  else
    cond = any;

  if (cond == NULL)
    return false;

  bson_error_t error;
  bson_t*      condP = bson_new_from_json((const uint8_t*) cond, -1, &error);
  if (condP == NULL)
    return false;

#if COR_FEATURE_Q_PREFILTER
  bsonAppendInstancePrefilter(docP, attrPath, term);
#endif
  bson_append_document(docP, "$expr", 5, condP);
  bson_destroy(condP);

  return true;
}



// -----------------------------------------------------------------------------
//
// timeCompareAppend - a timestamp (int64 ns) compared: { <path>: <ns> } or { <path>: { $op: <ns> } }
// ($ne with $exists: true - a missing time is not "unequal")
//
static void timeCompareAppend(bson_t* docP, const char* path, LdQOperator op, int64_t ns)
{
  if (op == LdQEqual)
  {
    bson_append_int64(docP, path, -1, ns);
    return;
  }

  const char* mongoOp = NULL;
  switch (op)
  {
  case LdQUnequal:   mongoOp = "$ne";  break;
  case LdQGreater:   mongoOp = "$gt";  break;
  case LdQLess:      mongoOp = "$lt";  break;
  case LdQGreaterEq: mongoOp = "$gte"; break;
  case LdQLessEq:    mongoOp = "$lte"; break;
  default:           mongoOp = "$eq";  break;
  }

  bson_t opDoc;
  bson_append_document_begin(docP, path, -1, &opDoc);
  bson_append_int64(&opDoc, mongoOp, -1, ns);
  if (op == LdQUnequal)
    bson_append_bool(&opDoc, "$exists", 7, true);
  bson_append_document_end(docP, &opDoc);
}



// -----------------------------------------------------------------------------
//
// NearItem / nearCompare - an entity and its distance (its geoDistance; none: last), nearest first, the
// order the entities came in (createdAt, _id) between equal distances
//
typedef struct NearItem
{
  CorNode* entityP;
  double   distance;
  int      ix;
} NearItem;

static int nearCompare(const void* a, const void* b)
{
  const NearItem* aP = (const NearItem*) a;
  const NearItem* bP = (const NearItem*) b;

  if (aP->distance < bP->distance) return -1;
  if (aP->distance > bP->distance) return 1;

  return aP->ix - bP->ix;
}



// -----------------------------------------------------------------------------
//
// nearOrder - arrayP's entities nearest first (nearHere in mongocEntityQuery), then the page: offset entities
// skipped, up to limit kept (0: all), and no more than maxBytes of them (0: no such limit; docLenV: each one's BSON
// length, in arrayP's order). true: maxBytes ended the page
//
static bool nearOrder(CorNode* arrayP, int offset, int limit, int64_t maxBytes, const uint32_t* docLenV)
{
  bool    budgetHit = false;
  int64_t bytes     = 0;
  int n = 0;
  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next)
    n++;

  if (n == 0)
    return false;

  NearItem* itemV = (NearItem*) corAlloc(corRest.kallocP, n * sizeof(NearItem));
  int       ix    = 0;

  for (CorNode* eP = arrayP->value.head; eP != NULL; eP = eP->next, ix++)
  {
    CorNode* distP = corTreeLookup(eP, "geoDistance");

    itemV[ix].entityP  = eP;
    itemV[ix].distance = ((distP != NULL) && (distP->type == CorFloat)) ? distP->value.f : 1e300;
    itemV[ix].ix       = ix;
  }

  qsort(itemV, n, sizeof(NearItem), nearCompare);

  arrayP->value.head = NULL;
  arrayP->value.tail = NULL;

  int end = ((limit > 0) && (limit < n - offset)) ? offset + limit : n;
  for (ix = offset; ix < end; ix++)
  {
    if (maxBytes > 0)
    {
      bytes += docLenV[itemV[ix].ix];

      if (bytes > maxBytes)
      {
        budgetHit = true;
        break;
      }
    }

    itemV[ix].entityP->next = NULL;
    corTreeChildAdd(arrayP, itemV[ix].entityP);
  }

  return budgetHit;
}



// -----------------------------------------------------------------------------
//
// bsonAppendQTermOne - build BSON filter for a single Q term
//
static void bsonAppendQTermOne(bson_t* docP, LdQTerm* term)
{
  //
  // Field path. Mongo doc shape:
  //   attr.@none.value                      plain term
  //   attr.@none.sub1[...].value            § 7.2.3 attrPath — sub-attrs are
  //                                         flat objects inside the instance
  // Every path is as long as the client's q made it - in the request's allocator, no fixed buffer. A path that
  // goes into the JSON of a $expr is JSON-escaped there (jsonEsc); a path that is a BSON key needs nothing.
  //
  //
  // The timestamps — createdAt / modifiedAt / observedAt / expiresAt — are special:
  // they are stored as int64 (nanosecond) fields, NOT as {value:...} objects.
  // createdAt/modifiedAt/expiresAt sit at the entity top level; all four appear as
  // the int64 leaf of an attribute instance (e.g. <attr>.@none.observedAt). q over
  // them is a NUMERIC compare against term->value.ns.
  //
  // LdQValue is a union: for an LdQDateTime term the `ns` slot is live, so the
  // overlapping `.s` slot holds those bytes reinterpreted as a pointer — it must
  // NEVER be read as a string (bson_append_utf8 would strlen a wild address).
  //
  {
    const char* leaf = (term->subPathN > 0) ? term->subPathV[term->subPathN - 1] : term->attr;
    bool        isTimestamp = (term->valueType == LdQDateTime) && (term->valuePathN == 0) &&
                              ((strcmp(leaf, "observedAt") == 0) ||
                               (strcmp(leaf, "createdAt")  == 0) ||
                               (strcmp(leaf, "modifiedAt") == 0) ||
                               (strcmp(leaf, "expiresAt")  == 0));
    // observedAt is not an entity-level field — only an attribute-instance one.
    if (isTimestamp && (term->subPathN == 0) && (strcmp(term->attr, "observedAt") == 0))
      isTimestamp = false;

    if (isTimestamp)
    {
      char* tsPath = corAllocStrdup(corRest.kallocP, mongocEscapeDotsInKey(term->attr));
      if (term->subPathN > 0)
      {
        tsPath = pathSegAppend(tsPath, "@none");
        for (int i = 0; i < term->subPathN; i++)
          tsPath = pathSegAppend(tsPath, term->subPathV[i]);
      }

      if (tsPath == NULL)
        return;

      //
      // A createdAt / modifiedAt that is not there is the entity's createdAt (System timestamps,
      // mongocTreeToBson.h) - all but the entity's own createdAt, which is always there. An observedAt or
      // expiresAt that is not there is not there. Such a term is
      //   { $and: [ { $or: [ { <path>: <cmp> }, { <path>: absent, <its object>: there, createdAt: <cmp> } ] } ] }
      // - wrapped in a $and of its own: a lone q term goes into the filter's top level, which may already
      // hold a $or (a type expression) and has no $and.
      //
      bool inherits = (term->subPathN > 0) || (strcmp(term->attr, "createdAt") != 0);

      if ((inherits == true) && (strcmp(leaf, "observedAt") != 0) && (strcmp(leaf, "expiresAt") != 0))
      {
        char* objPath = corAllocStrdup(corRest.kallocP, tsPath);   // the leaf's object: the path without its last segment

        if (objPath == NULL)
          return;

        char* lastDot = strrchr(objPath, '.');           // a segment's own dots are escaped: the last '.' is a separator
        *((lastDot != NULL) ? lastDot : objPath) = 0;

        bson_t andArray, andElem, orArray, orElem;

        mongocArrayBegin(docP, "$and", 4, &andArray);
        bson_append_document_begin(&andArray, "0", 1, &andElem);
        mongocArrayBegin(&andElem, "$or", 3, &orArray);

        bson_append_document_begin(&orArray, "0", 1, &orElem);
        timeCompareAppend(&orElem, tsPath, term->op, term->value.ns);
        bson_append_document_end(&orArray, &orElem);

        bson_append_document_begin(&orArray, "1", 1, &orElem);
        {
          bson_t existsDoc;

          bson_append_document_begin(&orElem, tsPath, -1, &existsDoc);
          bson_append_bool(&existsDoc, "$exists", 7, false);
          bson_append_document_end(&orElem, &existsDoc);

          if (objPath[0] != 0)                        // an attribute's or sub-attribute's time: its object is there
          {
            bson_append_document_begin(&orElem, objPath, -1, &existsDoc);
            bson_append_bool(&existsDoc, "$exists", 7, true);
            bson_append_document_end(&orElem, &existsDoc);
          }

          timeCompareAppend(&orElem, "createdAt", term->op, term->value.ns);
        }
        bson_append_document_end(&orArray, &orElem);

        bson_append_array_end(&andElem, &orArray);
        bson_append_document_end(&andArray, &andElem);
        bson_append_array_end(docP, &andArray);
        return;
      }

      timeCompareAppend(docP, tsPath, term->op, term->value.ns);
      return;
    }
  }

  char* path     = corAllocStrdup(corRest.kallocP, mongocEscapeDotsInKey(term->attr));
  bool  atNone   = (term->subPathN > 0) || (term->defaultInstance == true);   // the path is in the default instance already
                                                                            // (NGSIv2, defaultInstance: it is the attribute)
  if (atNone)
  {
    path = pathSegAppend(path, "@none");
    for (int i = 0; i < term->subPathN; i++)
      path = pathSegAppend(path, term->subPathV[i]);
  }

  if (path == NULL)
    return;

  //
  // Existence check — the path so far names the attribute (or final
  // sub-attribute) object itself; with a "[...]" value path, existence
  // is of the FINAL value member.
  //
  if ((term->op == LdQExists || term->op == LdQNotExists) && term->valuePathN == 0)
  {
    bson_t existsDoc;
    bson_append_document_begin(docP, path, -1, &existsDoc);
    bson_append_bool(&existsDoc, "$exists", 7, (term->op == LdQExists));
    bson_append_document_end(docP, &existsDoc);
    return;
  }

  //
  // Value leaf. Before falling back to the fixed <attr>.@none.value path — which
  // sees the default instance and nothing else — try the any-instance form
  // (§ 8.5 + clause 7). It handles the comparison operators, ranges and
  // value-lists; what it declines ("[*]") drops through unchanged.
  //
  {
    const char* attrPath = corAllocStrdup(corRest.kallocP, mongocEscapeDotsInKey(term->attr));   // a copy: the escape's buffer is shared

    if (attrPath == NULL)
      return;

    if ((term->defaultInstance == false) && (bsonAppendMultiInstanceTerm(docP, attrPath, term) == true))
      return;
  }

  char* instPath = atNone ? path : pathSegAppend(path, "@none");   // the instance object - its "type" says LanguageProperty or not

  if (term->memberLeaf == false)                     // valueType, objectType, unitCode: the member is the value
    path = pathSegAppend(instPath, "value");

  if ((path == NULL) || (instPath == NULL))
    return;

  //
  // § 7.2.3.4 item 5 — "[*]" (no natural language specified): match ANY key of
  // the LanguageProperty's languageMap. MongoDB can't wildcard object keys in a
  // field path, so this compiles to a $expr over $objectToArray (path so far
  // names the languageMap object).
  //
  // "*" is for a LanguageProperty only (API call 2026-11-10): on any other Attribute the path does not
  // resolve - a not-exists term TRUE, every other term FALSE, as in the in-memory matcher. Hence the
  // instance's type in every form, and the not-exists form is the negation of the exists one.
  //
  if ((term->valuePathN == 1) && (strcmp(term->valuePathV[0], "*") == 0))
  {
    if ((term->op == LdQExists) || (term->op == LdQNotExists))
    {
      char* instPathJ = jsonEsc(instPath);
      char* pathJ     = jsonEsc(path);

      if ((instPathJ == NULL) || (pathJ == NULL))
        return;

      char* cond = corAllocPrintf(corRest.kallocP,
        "{\"$and\":[{\"$eq\":[\"$%s.type\",\"LanguageProperty\"]},{\"$eq\":[{\"$type\":\"$%s\"},\"object\"]}]}",
        instPathJ, pathJ);
      char* expr = (cond == NULL)              ? NULL :
                   (term->op == LdQExists)     ? cond : corAllocPrintf(corRest.kallocP, "{\"$not\":[%s]}", cond);

      if (expr == NULL)
        return;

      bson_error_t error;
      bson_t*      exprP = bson_new_from_json((const uint8_t*) expr, -1, &error);
      if (exprP != NULL)
      {
        bson_append_document(docP, "$expr", 5, exprP);
        bson_destroy(exprP);
      }
      return;
    }
    if ((term->op == LdQEqual) || (term->op == LdQUnequal) ||
        (term->op == LdQPattern) || (term->op == LdQNotPattern))
    {
      bsonAppendLangWildcard(docP, instPath, path, term);
      return;
    }
    // relational operators over "[*]" fall through (they never match — see helper)
  }

  //
  // § 7.2.3 "[...]" — descend INTO the value: opaque member names.
  //
  for (int i = 0; i < term->valuePathN; i++)
    path = pathSegAppend(path, term->valuePathV[i]);

  if (path == NULL)
    return;

  if (term->op == LdQExists || term->op == LdQNotExists)
  {
    bson_t existsDoc;
    bson_append_document_begin(docP, path, -1, &existsDoc);
    bson_append_bool(&existsDoc, "$exists", 7, (term->op == LdQExists));
    bson_append_document_end(docP, &existsDoc);
    return;
  }

  //
  // Simple equality / inequality with single value
  //
  if (term->valueType == LdQNumber)
  {
    if (term->op == LdQEqual)
    {
      bson_append_double(docP, path, -1, term->value.n);
    }
    else
    {
      const char* mongoOp = NULL;

      switch (term->op)
      {
      case LdQUnequal:   mongoOp = "$ne";  break;
      case LdQGreater:   mongoOp = "$gt";  break;
      case LdQLess:      mongoOp = "$lt";  break;
      case LdQGreaterEq: mongoOp = "$gte"; break;
      case LdQLessEq:    mongoOp = "$lte"; break;
      default:           mongoOp = "$eq";  break;
      }

      bson_t opDoc;
      bson_append_document_begin(docP, path, -1, &opDoc);
      bson_append_double(&opDoc, mongoOp, -1, term->value.n);
      if (term->op == LdQUnequal)
        bson_append_bool(&opDoc, "$exists", 7, true);
      bson_append_document_end(docP, &opDoc);
    }
  }
  else if (term->valueType == LdQString)
  {
    if (term->op == LdQEqual)
    {
      bson_append_utf8(docP, path, -1, term->value.s, -1);
    }
    else if (term->op == LdQUnequal)
    {
      bson_t opDoc;
      bson_append_document_begin(docP, path, -1, &opDoc);
      bson_append_utf8(&opDoc, "$ne", 3, term->value.s, -1);
      bson_append_bool(&opDoc, "$exists", 7, true);
      bson_append_document_end(docP, &opDoc);
    }
    else if (term->op == LdQPattern)
    {
      bson_t opDoc;
      bson_append_document_begin(docP, path, -1, &opDoc);
      bson_append_regex(&opDoc, "$regex", 6, term->value.s, "");
      bson_append_document_end(docP, &opDoc);
    }
    else if (term->op == LdQNotPattern)
    {
      bson_t notDoc;
      bson_t regexDoc;
      bson_append_document_begin(docP, path, -1, &notDoc);
      bson_append_document_begin(&notDoc, "$not", 4, &regexDoc);
      bson_append_regex(&regexDoc, "$regex", 6, term->value.s, "");
      bson_append_document_end(&notDoc, &regexDoc);
      bson_append_bool(&notDoc, "$exists", 7, true);
      bson_append_document_end(docP, &notDoc);
    }
    else
    {
      const char* mongoOp = NULL;

      switch (term->op)
      {
      case LdQGreater:   mongoOp = "$gt";  break;
      case LdQLess:      mongoOp = "$lt";  break;
      case LdQGreaterEq: mongoOp = "$gte"; break;
      case LdQLessEq:    mongoOp = "$lte"; break;
      default:           mongoOp = "$eq";  break;
      }

      bson_t opDoc;
      bson_append_document_begin(docP, path, -1, &opDoc);
      bson_append_utf8(&opDoc, mongoOp, -1, term->value.s, -1);
      bson_append_document_end(docP, &opDoc);
    }
  }
  else if (term->valueType == LdQBool)
  {
    if (term->op == LdQEqual)
    {
      bson_append_bool(docP, path, -1, term->value.b);
    }
    else if (term->op == LdQUnequal)
    {
      bson_t opDoc;
      bson_append_document_begin(docP, path, -1, &opDoc);
      bson_append_bool(&opDoc, "$ne", 3, term->value.b);
      bson_append_bool(&opDoc, "$exists", 7, true);
      bson_append_document_end(docP, &opDoc);
    }
  }
  else if (term->valueType == LdQDateTime)
  {
    //
    // A DateTime compared against a regular attribute value (the createdAt /
    // modifiedAt / observedAt timestamps are int64 and handled at the top of
    // this function). The value lives in the union's ns slot — compare as int64,
    // NEVER as a string (term->value.s aliases the ns bytes as a wild pointer).
    //
    // A user-defined TemporalProperty keeps its time as an int64 too, and its form beside it ("@form": "Time" for a
    // time of day, nanoseconds since midnight): an instant (a DateTime, a Date) compares with no time of day, and a
    // time of day (LdQTerm::timeOfDay, from an unquoted Time) with nothing but one.
    //
    char* formPath = pathSegAppend(instPath, "@form");

    if (formPath == NULL)
      return;

    if (term->op == LdQUnequal)
    {
      //
      // Not (a value of this form equal to it): another form, or another time - and the value there
      //
      bson_t andArray, existsDoc, existsOp, orDoc, orArray, formDoc, formOp, neDoc, neOp;

      mongocArrayBegin(docP, "$and", 4, &andArray);

      bson_append_document_begin(&andArray, "0", 1, &existsDoc);
      bson_append_document_begin(&existsDoc, path, -1, &existsOp);
      bson_append_bool(&existsOp, "$exists", 7, true);
      bson_append_document_end(&existsDoc, &existsOp);
      bson_append_document_end(&andArray, &existsDoc);

      bson_append_document_begin(&andArray, "1", 1, &orDoc);
      mongocArrayBegin(&orDoc, "$or", 3, &orArray);
      bson_append_document_begin(&orArray, "0", 1, &formDoc);
      bson_append_document_begin(&formDoc, formPath, -1, &formOp);
      bson_append_utf8(&formOp, term->timeOfDay ? "$ne" : "$eq", 3, "Time", 4);
      bson_append_document_end(&formDoc, &formOp);
      bson_append_document_end(&orArray, &formDoc);
      bson_append_document_begin(&orArray, "1", 1, &neDoc);
      bson_append_document_begin(&neDoc, path, -1, &neOp);
      bson_append_int64(&neOp, "$ne", 3, term->value.ns);
      bson_append_document_end(&neDoc, &neOp);
      bson_append_document_end(&orArray, &neDoc);
      bson_append_array_end(&orDoc, &orArray);
      bson_append_document_end(&andArray, &orDoc);

      bson_append_array_end(docP, &andArray);
      return;
    }

    {
      bson_t formOp;
      bson_append_document_begin(docP, formPath, -1, &formOp);
      bson_append_utf8(&formOp, term->timeOfDay ? "$eq" : "$ne", 3, "Time", 4);
      bson_append_document_end(docP, &formOp);
    }

    if (term->op == LdQEqual)
    {
      bson_append_int64(docP, path, -1, term->value.ns);
    }
    else
    {
      const char* mongoOp = NULL;

      switch (term->op)
      {
      case LdQUnequal:   mongoOp = "$ne";  break;
      case LdQGreater:   mongoOp = "$gt";  break;
      case LdQLess:      mongoOp = "$lt";  break;
      case LdQGreaterEq: mongoOp = "$gte"; break;
      case LdQLessEq:    mongoOp = "$lte"; break;
      default:           mongoOp = "$eq";  break;
      }

      bson_t opDoc;
      bson_append_document_begin(docP, path, -1, &opDoc);
      bson_append_int64(&opDoc, mongoOp, -1, term->value.ns);
      if (term->op == LdQUnequal)
        bson_append_bool(&opDoc, "$exists", 7, true);
      bson_append_document_end(docP, &opDoc);
    }
  }
  else if ((term->valueType == LdQRange) || (term->valueType == LdQDateRange))
  {
    //
    // § 7.2.3: a range is only meaningful for == and !=, and the negation has to
    // be built in — otherwise "p!=1..50" is assembled as the very same
    // $gte/$lte as "p==1..50" and selects exactly the Entities it should
    // exclude. Mongo's field-level $not takes an operator document, so the
    // bounds are wrapped rather than re-derived.
    //
    bool    negated = (term->op == LdQUnequal);
    bson_t  notDoc;
    bson_t  rangeDoc;

    if (negated)
      bson_append_document_begin(docP, path, -1, &notDoc);

    bson_append_document_begin(negated ? &notDoc : docP, negated ? "$not" : path,
                               negated ? 4 : -1, &rangeDoc);

    if (term->valueType == LdQRange)
    {
      bson_append_double(&rangeDoc, "$gte", 4, term->value.numRange.lo);
      bson_append_double(&rangeDoc, "$lte", 4, term->value.numRange.hi);
    }
    else
    {
      bson_append_utf8(&rangeDoc, "$gte", 4, term->value.dateRange.lo, -1);
      bson_append_utf8(&rangeDoc, "$lte", 4, term->value.dateRange.hi, -1);
    }

    bson_append_document_end(negated ? &notDoc : docP, &rangeDoc);

    if (negated)
    {
      bson_append_bool(&notDoc, "$exists", 7, true);
      bson_append_document_end(docP, &notDoc);
    }
  }
  else if (term->valueType == LdQValueList)
  {
    const char* mongoOp = (term->op == LdQEqual) ? "$in" : "$nin";
    int         mongoOpLen = (term->op == LdQEqual) ? 3 : 4;

    bson_t inDoc;
    bson_t array;
    bson_append_document_begin(docP, path, -1, &inDoc);
    mongocArrayBegin(&inDoc, mongoOp, mongoOpLen, &array);

    for (int i = 0; i < term->value.list.count; i++)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", i);

      //
      // Per ITEM. § 7.2.3.4 condition 2 asks whether the target equals ANY of
      // the list values and says nothing about them sharing a type, so
      // `q=a==1,"two"` is a legal list of two kinds of Value - and one $in
      // array holds both happily. Taking the whole list's type from the first
      // item put "two" into the array as the double 0.
      //
      LdQValueType itemType = term->value.list.itemTypeV[i];

      if (itemType == LdQNumber)
        bson_append_double(&array, key, keyLen, strtod(term->value.list.values[i], NULL));
      else if (itemType == LdQBool)
        bson_append_bool(&array, key, keyLen, strcmp(term->value.list.values[i], "true") == 0);
      else if (itemType == LdQDateTime)   // a time, stored as int64 - not its text
        bson_append_int64(&array, key, keyLen, ldIsoToNanoseconds(term->value.list.values[i]));
      else
        bson_append_utf8(&array, key, keyLen, term->value.list.values[i], -1);
    }

    bson_append_array_end(&inDoc, &array);

    if (term->op != LdQEqual)
      bson_append_bool(&inDoc, "$exists", 7, true);
    bson_append_document_end(docP, &inDoc);
  }
}



// -----------------------------------------------------------------------------
//
// timestampLeaf - the term is on one of the timestamps (createdAt, modifiedAt, expiresAt - the entity's or an
// attribute's - and an attribute's observedAt): always a time, int64 - bsonAppendQTermOne's timestamp branch
//
static bool timestampLeaf(LdQTerm* term)
{
  if (term->valuePathN != 0)
    return false;

  const char* leaf = (term->subPathN > 0) ? term->subPathV[term->subPathN - 1] : term->attr;

  if ((strcmp(leaf, "createdAt") != 0) && (strcmp(leaf, "modifiedAt") != 0) && (strcmp(leaf, "observedAt") != 0) && (strcmp(leaf, "expiresAt") != 0))
    return false;

  return !((term->subPathN == 0) && (strcmp(term->attr, "observedAt") == 0));   // observedAt: an attribute's only
}



// -----------------------------------------------------------------------------
//
// bsonAppendGroup - the terms in a $and (all: true) or a $or of their own: { $and|$or: [ {t0}, {t1}, ... ] }
//
static void bsonAppendGroup(bson_t* docP, LdQTerm* termV, int termN, bool all)
{
  bson_t andArray, andElem, orArray, termDoc;
  bson_t* arrayP = all ? &andArray : &orArray;

  mongocArrayBegin(docP, "$and", 4, &andArray);
  if (all == false)
  {
    bson_append_document_begin(&andArray, "0", 1, &andElem);
    mongocArrayBegin(&andElem, "$or", 3, &orArray);
  }

  for (int ix = 0; ix < termN; ix++)
  {
    char key[16];
    int  keyLen = snprintf(key, sizeof(key), "%d", ix);

    bson_append_document_begin(arrayP, key, keyLen, &termDoc);
    bsonAppendQTermOne(&termDoc, &termV[ix]);
    bson_append_document_end(arrayP, &termDoc);
  }

  if (all == false)
  {
    bson_append_array_end(&andElem, &orArray);
    bson_append_document_end(&andArray, &andElem);
  }
  bson_append_array_end(docP, &andArray);
}



// -----------------------------------------------------------------------------
//
// bsonAppendQTerm - build BSON filter for a single Q term
//
// A QUOTED DateTime (LdQTerm::quotedTime, a list's quotedTimeV) is two terms: the string it is, and the same
// term as an unquoted DateTime - a time, stored as int64. MongoDB compares within a type, so each half finds
// only its own: == and the orderings take either ($or), != both ($and: unequal as a string AND as a time).
// Each half then goes every way a term goes (datasetId instances, lists).
//
// On a timestamp (timestampLeaf) a value is always a time: a quoted DateTime is just that, a list of times
// is one scalar term per item ($or for ==, $and for !=), and a range of times its two ends - the timestamp
// branch takes scalars only (and a createdAt / modifiedAt that is not there is the entity's).
//
static void bsonAppendQTerm(bson_t* docP, LdQTerm* term)
{
  bool    isList     = (term->valueType == LdQValueList);
  bool    quotedList = isList && (term->value.list.quotedTimeV != NULL);
  bool    onTime     = timestampLeaf(term);
  LdQTerm asTime     = *term;

  asTime.quotedTime = false;

  if (onTime && isList)
  {
    bool allTimes = true;

    for (int ix = 0; ix < term->value.list.count; ix++)
    {
      if ((term->value.list.itemTypeV[ix] != LdQDateTime) && !(quotedList && term->value.list.quotedTimeV[ix]))
        allTimes = false;
    }

    if (allTimes == true)
    {
      LdQTerm* itemV = (LdQTerm*) corAlloc(corRest.kallocP, term->value.list.count * sizeof(LdQTerm));   // as long as the client's list: not on the stack

      for (int ix = 0; ix < term->value.list.count; ix++)
      {
        itemV[ix]            = asTime;
        itemV[ix].valueType  = LdQDateTime;
        itemV[ix].value.ns   = ldIsoToNanoseconds(term->value.list.values[ix]);
      }

      bsonAppendGroup(docP, itemV, term->value.list.count, term->op == LdQUnequal);
      return;
    }
  }

  //
  // A range of times: two scalar times - lo <= t AND t <= hi for ==, t < lo OR t > hi for !=. On a timestamp, and on
  // any other attribute, where only a time stored as an int64 (a user-defined TemporalProperty's) answers it.
  //
  if (term->valueType == LdQDateRange)
  {
    LdQTerm endV[2] = { asTime, asTime };
    bool    equal   = (term->op == LdQEqual);

    endV[0].valueType = LdQDateTime;
    endV[0].value.ns  = term->value.dateRange.loNs;
    endV[0].op        = equal ? LdQGreaterEq : LdQLess;
    endV[1].valueType = LdQDateTime;
    endV[1].value.ns  = term->value.dateRange.hiNs;
    endV[1].op        = equal ? LdQLessEq : LdQGreater;

    bsonAppendGroup(docP, endV, 2, equal);
    return;
  }

  //
  // An unquoted Time (LdQTerm::timeOfDay): the string it is, or a TemporalProperty's time of day - either half for a
  // positive operator, both for != (each half's != is "not this, of my kind")
  //
  if ((term->timeOfDay == true) && (onTime == false) && (term->valuePathN == 0) && (term->memberLeaf == false))
  {
    LdQTerm dayV[2] = { *term, *term };

    dayV[0].timeOfDay = false;
    dayV[1].valueType = LdQDateTime;
    dayV[1].value.ns  = term->timeOfDayNs;

    bsonAppendGroup(docP, dayV, 2, term->op == LdQUnequal);
    return;
  }

  //
  // A list with a Time in it (quoted or not): each item a term of its own - the value it is, and, a quoted Date or
  // DateTime, the time too; a Time, a TemporalProperty's time of day too - any of them for ==, all for !=
  //
  if (isList && (onTime == false) && (term->valuePathN == 0) && (term->memberLeaf == false))
  {
    int     count = term->value.list.count;
    int64_t dayNs;
    bool    withTime = false;

    for (int ix = 0; (ix < count) && (withTime == false); ix++)
      withTime = (term->value.list.itemTypeV[ix] == LdQString) && ldTemporalValueParse(LdTemporalTime, term->value.list.values[ix], &dayNs);

    if (withTime == true)
    {
      LdQTerm* itemV = (LdQTerm*) corAlloc(corRest.kallocP, 2 * count * sizeof(LdQTerm));
      int      itemN = 0;

      for (int ix = 0; ix < count; ix++)
      {
        const char*  item = term->value.list.values[ix];
        LdQValueType type = term->value.list.itemTypeV[ix];
        LdQTerm*     tP   = &itemV[itemN++];

        *tP            = asTime;
        tP->timeOfDay  = false;
        tP->valueType  = type;

        if      (type == LdQNumber)    tP->value.n  = strtod(item, NULL);
        else if (type == LdQBool)      tP->value.b  = (strcmp(item, "true") == 0);
        else if (type == LdQDateTime)  tP->value.ns = ldIsoToNanoseconds(item);
        else
        {
          tP->value.s = (char*) item;

          if (quotedList && term->value.list.quotedTimeV[ix])
          {
            tP            = &itemV[itemN++];
            *tP           = asTime;
            tP->timeOfDay = false;
            tP->valueType = LdQDateTime;
            tP->value.ns  = ldIsoToNanoseconds(item);
          }
          else if (ldTemporalValueParse(LdTemporalTime, item, &dayNs) == true)
          {
            tP            = &itemV[itemN++];
            *tP           = asTime;
            tP->timeOfDay = true;
            tP->valueType = LdQDateTime;
            tP->value.ns  = dayNs;
          }
        }
      }

      bsonAppendGroup(docP, itemV, itemN, term->op == LdQUnequal);
      return;
    }
  }

  if ((term->quotedTime == false) && (quotedList == false))
  {
    bsonAppendQTermOne(docP, term);
    return;
  }

  LdQTerm      halfV[2]  = { *term, asTime };
  LdQValueType* itemTypeV = (LdQValueType*) corAlloc(corRest.kallocP, (quotedList ? term->value.list.count : 1) * sizeof(LdQValueType));

  halfV[0].quotedTime = false;

  if (quotedList)
  {
    halfV[0].value.list.quotedTimeV = NULL;
    halfV[1].value.list.quotedTimeV = NULL;

    for (int ix = 0; ix < term->value.list.count; ix++)
      itemTypeV[ix] = term->value.list.quotedTimeV[ix] ? LdQDateTime : term->value.list.itemTypeV[ix];
    halfV[1].value.list.itemTypeV = itemTypeV;
  }
  else
  {
    halfV[1].valueType = LdQDateTime;
    halfV[1].value.ns  = term->quotedNs;
  }

  if (onTime == true)                            // a timestamp: the time half only
  {
    bsonAppendQTermOne(docP, &halfV[1]);
    return;
  }

  bsonAppendGroup(docP, halfV, 2, term->op == LdQUnequal);
}



// -----------------------------------------------------------------------------
//
// bsonAppendQNode - recursively build BSON filter from Q expression tree
//
static void bsonAppendQNode(bson_t* docP, LdQNode* nodeP)
{
  if (nodeP->type == LdQTermNode)
  {
    bsonAppendQTerm(docP, &nodeP->term);
  }
  else if (nodeP->type == LdQAndNode)
  {
    bson_t andArray;
    mongocArrayBegin(docP, "$and", 4, &andArray);

    for (int i = 0; i < nodeP->group.count; i++)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", i);

      bson_t childDoc;
      bson_append_document_begin(&andArray, key, keyLen, &childDoc);
      bsonAppendQNode(&childDoc, nodeP->group.childV[i]);
      bson_append_document_end(&andArray, &childDoc);
    }

    bson_append_array_end(docP, &andArray);
  }
  else if (nodeP->type == LdQOrNode)
  {
    bson_t orArray;
    mongocArrayBegin(docP, "$or", 3, &orArray);

    for (int i = 0; i < nodeP->group.count; i++)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", i);

      bson_t childDoc;
      bson_append_document_begin(&orArray, key, keyLen, &childDoc);
      bsonAppendQNode(&childDoc, nodeP->group.childV[i]);
      bson_append_document_end(&orArray, &childDoc);
    }

    bson_append_array_end(docP, &orArray);
  }
}



// -----------------------------------------------------------------------------
//
// bsonAppendQFilter - add Q expression filter to a BSON document
//
static void bsonAppendQFilter(bson_t* filterP, LdQNode* qExpr)
{
  bsonAppendQNode(filterP, qExpr);
}



// -----------------------------------------------------------------------------
//
// bsonAppendCoordinates - recursively append a JSON coordinate array to BSON
//
static const char* bsonAppendCoordValue(bson_t* arrayP, int* indexP, const char* p);

static const char* bsonAppendCoordArray(bson_t* parentP, const char* key, int keyLen, const char* p)
{
  bson_t array;
  mongocArrayBegin(parentP, key, keyLen, &array);

  int index = 0;

  // Skip '['
  p++;

  while (*p != 0 && *p != ']')
  {
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
      p++;

    if (*p == ']')
      break;

    p = bsonAppendCoordValue(&array, &index, p);

    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
      p++;

    if (*p == ',')
      p++;
  }

  if (*p == ']')
    p++;

  bson_append_array_end(parentP, &array);
  return p;
}

static const char* bsonAppendCoordValue(bson_t* arrayP, int* indexP, const char* p)
{
  char key[16];
  int  keyLen = snprintf(key, sizeof(key), "%d", *indexP);
  (*indexP)++;

  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')
    p++;

  if (*p == '[')
  {
    // Nested array
    return bsonAppendCoordArray(arrayP, key, keyLen, p);
  }
  else
  {
    // Number - anything else ends the array (ldCheckGeoQuery refuses such coordinates before they get
    // here; were one to slip through, a non-number would leave p where it was, and the loop would never end)
    char* end;
    double val = strtod(p, &end);

    if (end == p)
      return p + strlen(p);

    bson_append_double(arrayP, key, keyLen, val);
    return end;
  }
}



// -----------------------------------------------------------------------------
//
// bsonAppendCircle - near;maxDistance of a Point as a circle: { fieldPath: { "$geoWithin": { "$centerSphere": [ [lon,lat], radius ] } } }
//
// $geoWithin: the whole geometry is in the circle - § 7.2.4's "within the buffer". The radius in radians, as
// $centerSphere takes it: metres over MongoDB's earth radius - the one its $geoNear measures with - so a distance means
// the same in both.
//
static void bsonAppendCircle(bson_t* docP, const char* fieldPath, DbQueryFilter* f)
{
  const char* p = f->coordinates;
  char*       end;

  while ((*p == ' ') || (*p == '['))
    ++p;

  double lon = strtod(p, &end);

  p = end;
  while ((*p == ' ') || (*p == ','))
    ++p;

  double lat = strtod(p, NULL);

  bson_t fieldDoc;
  bson_t withinDoc;
  bson_t sphereArray;
  bson_t centerArray;

  bson_append_document_begin(docP, fieldPath, -1, &fieldDoc);
  bson_append_document_begin(&fieldDoc, "$geoWithin", 10, &withinDoc);
  mongocArrayBegin(&withinDoc, "$centerSphere", 13, &sphereArray);
  mongocArrayBegin(&sphereArray, "0", 1, &centerArray);
  bson_append_double(&centerArray, "0", 1, lon);
  bson_append_double(&centerArray, "1", 1, lat);
  bson_append_array_end(&sphereArray, &centerArray);
  bson_append_double(&sphereArray, "1", 1, f->geoRel->maxDistance / 6378100.0);
  bson_append_array_end(&withinDoc, &sphereArray);
  bson_append_document_end(&fieldDoc, &withinDoc);
  bson_append_document_end(docP, &fieldDoc);
}



// -----------------------------------------------------------------------------
//
// bsonAppendWithinStage - after a $geoNear with a maxDistance: what is WITHIN the circle, not only reaches into it
//
// $geoNear's distance is to a geometry's nearest point. A Point has no other, so only the other geometries are asked the
// $geoWithin. Half of the earth's circumference reaches everything: no stage. Only with --dbGeoExact: the condition costs
// (doc/geo-queries.md), on Points too.
//
static void bsonAppendWithinStage(bson_t* stagesP, int* stageIxP, const char* fieldPath, DbQueryFilter* f)
{
  if ((mongocDbGeoExact == false) || (f->geoRel->maxDistance < 0) || (f->geoRel->maxDistance >= 3.14159 * 6378100.0))
    return;

  char* typePath = corAllocPrintf(corRest.kallocP, "%s.type", fieldPath);

  if (typePath == NULL)
    return;                                         // over the allocator's 256 KiB: a field no Entity has

  char   key[16];
  int    keyLen = snprintf(key, sizeof(key), "%d", (*stageIxP)++);
  bson_t stageDoc;
  bson_t matchDoc;
  bson_t orArray;
  bson_t elem;

  bson_append_document_begin(stagesP, key, keyLen, &stageDoc);
  bson_append_document_begin(&stageDoc, "$match", 6, &matchDoc);
  mongocArrayBegin(&matchDoc, "$or", 3, &orArray);
  bson_append_document_begin(&orArray, "0", 1, &elem);
  bson_append_utf8(&elem, typePath, -1, "Point", 5);
  bson_append_document_end(&orArray, &elem);
  bson_append_document_begin(&orArray, "1", 1, &elem);
  bsonAppendCircle(&elem, fieldPath, f);
  bson_append_document_end(&orArray, &elem);
  bson_append_array_end(&matchDoc, &orArray);
  bson_append_document_end(&stageDoc, &matchDoc);
  bson_append_document_end(stagesP, &stageDoc);
}



// -----------------------------------------------------------------------------
//
// GeoPaths - the fields a geo-query is on: every instance of its GeoProperty the database has had (§ 10.4.3.4: any of them is
// enough), or of every GeoProperty (geoproperty=*)
//
// multi: more than one field, or "*": an $or of the operator on each, near as circles. Else the operator on the one field, near
// as MongoDB's $geoNear. "*" always as multi: what a near matches must not depend on how many GeoProperties others have.
//
typedef struct GeoPaths
{
  const char** pathV;
  int          paths;
  bool         multi;
} GeoPaths;



// -----------------------------------------------------------------------------
//
// geoRelInBroker - is the georel one MongoDB cannot answer exactly, so geoMatch decides here?
//
// overlaps, contains, equals: no MongoDB operator. within: $geoWithin takes only a Polygon or a MultiPolygon as
// the reference; within any other geometry (§ 7.2.4: every GeoJSON type but GeometryCollection - a line within
// a line, a point within a MultiPoint) is decided here. MongoDB is asked for a superset ($geoIntersects).
//
// near: $geoNear and $centerSphere measure from a Point. The distance from any other geometry (§ 7.2.4: the buffer
// around the reference) is taken here, and so is minDistance on more than one field: "disjoint from the buffer" is not the
// opposite of $geoWithin. MongoDB is asked for the entities that have the GeoProperty.
//
// --dbGeoExact: within, intersects and disjoint too. MongoDB calculates on the globe - a side is a great circle, and what is
// on the boundary is on either side of it - OGC in the plane.
//
static bool geoRelInBroker(DbQueryFilter* f, const GeoPaths* geoPathsP)
{
  if ((f == NULL) || (f->geoRel == NULL))
    return false;

  switch (f->geoRel->rel)
  {
  case LdGeoOverlaps:
  case LdGeoContains:
  case LdGeoEquals:
    return true;

  case LdGeoIntersects:
  case LdGeoDisjoint:
    return mongocDbGeoExact;

  case LdGeoWithin:
    return (mongocDbGeoExact == true) || (f->geometry == NULL) || ((strcmp(f->geometry, "Polygon") != 0) && (strcmp(f->geometry, "MultiPolygon") != 0));

  case LdGeoNear:
    return (f->geometry != NULL) && ((strcmp(f->geometry, "Point") != 0) ||
                                     ((geoPathsP->multi == true) && (f->geoRel->minDistance >= 0)));

  default:
    return false;
  }
}



// -----------------------------------------------------------------------------
//
// bsonAppendGeoClause - the geo-query on ONE field path (a GeoProperty's default instance), in filterP
//
// near is not here: on one field it is the $geoNear pipeline's (mongocEntityQuery), on several it is
// a circle on each (bsonAppendCircle), $geoNear being for one field, and the pipeline's first stage.
//
// geometryP NULL: the broker decides, and there is no geometry to preselect with - every entity that has the GeoProperty
//
static void bsonAppendGeoClause(bson_t* filterP, const char* fieldPath, DbQueryFilter* f, const GeoPaths* geoPathsP, bson_t* geometryP)
{
  if (geometryP == NULL)
  {
    bson_t fieldDoc;

    bson_append_document_begin(filterP, fieldPath, -1, &fieldDoc);
    bson_append_bool(&fieldDoc, "$exists", 7, true);
    bson_append_document_end(filterP, &fieldDoc);
    return;
  }

  switch (f->geoRel->rel)
  {
  case LdGeoWithin:
    if (geoRelInBroker(f, geoPathsP) == false)      // an areal reference: $geoWithin is the relation
    {
      bson_t fieldDoc;
      bson_t withinDoc;
      bson_append_document_begin(filterP, fieldPath, -1, &fieldDoc);
      bson_append_document_begin(&fieldDoc, "$geoWithin", 10, &withinDoc);
      bson_append_document(&withinDoc, "$geometry", 9, geometryP);
      bson_append_document_end(&fieldDoc, &withinDoc);
      bson_append_document_end(filterP, &fieldDoc);
      break;
    }
    // FALLTHROUGH - within a Point, a LineString, a MultiPoint, ...: $geoIntersects, then geoMatch

  case LdGeoIntersects:
  case LdGeoOverlaps:
  case LdGeoContains:
  case LdGeoEquals:
  {
    //
    // intersects is $geoIntersects. For the others MongoDB has no operator (no $geoOverlaps, no
    // $geoContains, no geometric equality; $geoWithin takes only a Polygon or a MultiPolygon as the
    // reference), and each of them implies that the two geometries intersect: $geoIntersects is the
    // superset, and mongocEntityQuery keeps the entities geoMatch (GEOS, exact - § 7.2.4's Simple
    // Features relations) says match, and pages them itself (geoRelInBroker).
    //
    bson_t fieldDoc;
    bson_t intersectsDoc;
    bson_append_document_begin(filterP, fieldPath, -1, &fieldDoc);
    bson_append_document_begin(&fieldDoc, "$geoIntersects", 14, &intersectsDoc);
    bson_append_document(&intersectsDoc, "$geometry", 9, geometryP);
    bson_append_document_end(&fieldDoc, &intersectsDoc);
    bson_append_document_end(filterP, &fieldDoc);
    break;
  }

  case LdGeoDisjoint:
  {
    //
    // $exists is what keeps § 7.2.4's closing rule — "Entities which do not
    // convey the target GeoProperty of the query shall be considered as
    // non-matching" — true here. Mongo's $not matches a MISSING field, so
    // without it every geoproperty-less Entity would come back as disjoint.
    //
    bson_t fieldDoc;
    bson_t notDoc;
    bson_t intersectsDoc;
    bson_append_document_begin(filterP, fieldPath, -1, &fieldDoc);
    bson_append_document_begin(&fieldDoc, "$not", 4, &notDoc);
    bson_append_document_begin(&notDoc, "$geoIntersects", 14, &intersectsDoc);
    bson_append_document(&intersectsDoc, "$geometry", 9, geometryP);
    bson_append_document_end(&notDoc, &intersectsDoc);
    bson_append_document_end(&fieldDoc, &notDoc);
    bson_append_bool(&fieldDoc, "$exists", 7, true);
    bson_append_document_end(filterP, &fieldDoc);
    break;
  }

  case LdGeoNear:                                    // from a geometry other than a Point: geoMatch decides (geoRelInBroker)
  {
    bson_t fieldDoc;

    bson_append_document_begin(filterP, fieldPath, -1, &fieldDoc);
    bson_append_bool(&fieldDoc, "$exists", 7, true);
    bson_append_document_end(filterP, &fieldDoc);
    break;
  }

  case LdGeoNone:
    break;
  }
}



// -----------------------------------------------------------------------------
//
// bsonAppendGeoFilter - build BSON geo-query filter from DbQueryFilter geo fields
//
// More than one field (GeoPaths): an $or of the clause on each, near included, as circles.
//
static void bsonAppendGeoFilter(bson_t* filterP, DbQueryFilter* f, const GeoPaths* geoPathsP)
{
  if (f->geoRel == NULL || f->geometry == NULL || f->coordinates == NULL)
    return;

  //
  // The broker decides (geoRelInBroker): MongoDB is asked for no less than the matches, with the reference 100 metres larger -
  // for disjoint, which asks for what does NOT intersect it, 100 metres smaller. That covers what is on the boundary, and the
  // bend of an entity's own sides, up to some 60 km long. near has no preselection by geometry.
  //
  const char* geomType   = f->geometry;
  const char* coordStr   = f->coordinates;
  char*       grown      = NULL;
  bson_t      geometry;
  bson_t*     geometryP  = &geometry;

  if ((geoRelInBroker(f, geoPathsP) == true) && (f->geoRel->rel != LdGeoNear))
  {
    grown = geoGrown(f->geometry, f->coordinates, (f->geoRel->rel == LdGeoDisjoint) ? -100 : 100, &geomType);

    if (grown != NULL)
      coordStr = grown;
    else
      geometryP = NULL;
  }

  // Build reference geometry BSON
  bson_init(&geometry);
  bson_append_utf8(&geometry, "type", 4, geomType, -1);

  // Parse coordinates JSON string into BSON array
  while (*coordStr == ' ') coordStr++;

  if (*coordStr == '[')
    bsonAppendCoordArray(&geometry, "coordinates", 11, coordStr);

  if (grown != NULL)
    free(grown);

  if (geoPathsP->multi == false)
    bsonAppendGeoClause(filterP, geoPathsP->pathV[0], f, geoPathsP, geometryP);
  else
  {
    bson_t orArray;

    mongocArrayBegin(filterP, "$or", 3, &orArray);
    for (int ix = 0; ix < geoPathsP->paths; ix++)
    {
      char   key[16];
      int    keyLen = snprintf(key, sizeof(key), "%d", ix);
      bson_t elem;

      bson_append_document_begin(&orArray, key, keyLen, &elem);
      if ((f->geoRel->rel == LdGeoNear) && (geoRelInBroker(f, geoPathsP) == false))
        bsonAppendCircle(&elem, geoPathsP->pathV[ix], f);
      else
        bsonAppendGeoClause(&elem, geoPathsP->pathV[ix], f, geoPathsP, geometryP);
      bson_append_document_end(&orArray, &elem);
    }
    bson_append_array_end(filterP, &orArray);
  }

  bson_destroy(&geometry);
}



// -----------------------------------------------------------------------------
//
// bsonAppendTypeSelection - a type selection (§ 7.2.2) as a filter clause on "type": { $in } for types in OR, else an
// $or of its AND groups ($all)
//
static void bsonAppendTypeSelection(bson_t* docP, LdTypeExpr* typeExpr)
{
  if (typeExpr->isSimple == true)
  {
    char** typeV = (char**) corAlloc(corRest.kallocP, (typeExpr->groupCount + 1) * sizeof(char*));

    for (int gix = 0; gix < typeExpr->groupCount; gix++)
      typeV[gix] = typeExpr->groupV[gix].typeV[0];

    typeV[typeExpr->groupCount] = NULL;
    bsonInArray(docP, "type", typeV);
    return;
  }

  bson_t orArray;
  mongocArrayBegin(docP, "$or", 3, &orArray);

  for (int gix = 0; gix < typeExpr->groupCount; gix++)
  {
    char         key[16];
    int          keyLen = snprintf(key, sizeof(key), "%d", gix);
    LdTypeGroup* grp    = &typeExpr->groupV[gix];
    bson_t       orElem;
    bson_t       allDoc;
    bson_t       allArray;

    bson_append_document_begin(&orArray, key, keyLen, &orElem);
    bson_append_document_begin(&orElem, "type", 4, &allDoc);
    mongocArrayBegin(&allDoc, "$all", 4, &allArray);

    for (int tix = 0; tix < grp->count; tix++)
    {
      char tkey[16];
      int  tkeyLen = snprintf(tkey, sizeof(tkey), "%d", tix);
      bson_append_utf8(&allArray, tkey, tkeyLen, grp->typeV[tix], -1);
    }

    bson_append_array_end(&allDoc, &allArray);
    bson_append_document_end(&orElem, &allDoc);
    bson_append_document_end(&orArray, &orElem);
  }

  bson_append_array_end(docP, &orArray);
}



// -----------------------------------------------------------------------------
//
// bsonAppendSelectors - a query's EntitySelectors (several, a POST Query - DbQueryFilter.selectorV): an $or, one
// element per selector - its ids ($in) or, without ids, its idPattern ($regex), and its type selection. Inside an
// $and of its own: the filter may have an $or at its top level already (a type selection, a geoproperty=*)
//
static void bsonAppendSelectors(bson_t* docP, DbQueryFilter* filterP)
{
  bson_t andArray;
  bson_t andElem;
  bson_t orArray;

  mongocArrayBegin(docP, "$and", 4, &andArray);
  bson_append_document_begin(&andArray, "0", 1, &andElem);
  mongocArrayBegin(&andElem, "$or", 3, &orArray);

  for (int six = 0; six < filterP->selectorCount; six++)
  {
    LdEntitySelector* selP = &filterP->selectorV[six];
    char              key[16];
    int               keyLen = snprintf(key, sizeof(key), "%d", six);
    bson_t            selDoc;

    bson_append_document_begin(&orArray, key, keyLen, &selDoc);

    if (selP->idV != NULL)
      bsonInArray(&selDoc, "_id", selP->idV);
    else if (selP->idPattern != NULL)
    {
      bson_t regexDoc;
      bson_append_document_begin(&selDoc, "_id", 3, &regexDoc);
      bson_append_regex(&regexDoc, "$regex", 6, selP->idPattern, "");
      bson_append_document_end(&selDoc, &regexDoc);
    }

    if (selP->typeExpr != NULL)
      bsonAppendTypeSelection(&selDoc, selP->typeExpr);

    bson_append_document_end(&orArray, &selDoc);
  }

  bson_append_array_end(&andElem, &orArray);
  bson_append_document_end(&andArray, &andElem);
  bson_append_array_end(docP, &andArray);
}



// -----------------------------------------------------------------------------
//
// bsonAppendNonGeoMatch - append the non-geo filter clauses (id / idPattern /
// type / scope / q) to a $match document. Shared by the $geoNear pipeline's
// $match stage and the dist-sort $unionWith non-geo sub-pipeline.
//
static void bsonAppendNonGeoMatch(bson_t* matchFilter, DbQueryFilter* filterP)
{
  if (filterP->idV != NULL)
    bsonInArray(matchFilter, "_id", filterP->idV);
  if (filterP->idPattern != NULL)
  {
    bson_t regexDoc;
    bson_append_document_begin(matchFilter, "_id", 3, &regexDoc);
    bson_append_regex(&regexDoc, "$regex", 6, filterP->idPattern, "");
    bson_append_document_end(matchFilter, &regexDoc);
  }
  if (filterP->typeExpr != NULL && !filterP->typeExpr->isSimple)
  {
    bson_t orArray;
    mongocArrayBegin(matchFilter, "$or", 3, &orArray);
    for (int gix = 0; gix < filterP->typeExpr->groupCount; gix++)
    {
      char key2[16];
      int  keyLen2 = snprintf(key2, sizeof(key2), "%d", gix);
      LdTypeGroup* grp = &filterP->typeExpr->groupV[gix];
      bson_t orElem;
      bson_append_document_begin(&orArray, key2, keyLen2, &orElem);
      if (grp->count == 1)
        bson_append_utf8(&orElem, "type", 4, grp->typeV[0], -1);
      else
      {
        bson_t allDoc, allArray;
        bson_append_document_begin(&orElem, "type", 4, &allDoc);
        mongocArrayBegin(&allDoc, "$all", 4, &allArray);
        for (int tix = 0; tix < grp->count; tix++)
        {
          char tkey[16];
          int  tkeyLen = snprintf(tkey, sizeof(tkey), "%d", tix);
          bson_append_utf8(&allArray, tkey, tkeyLen, grp->typeV[tix], -1);
        }
        bson_append_array_end(&allDoc, &allArray);
        bson_append_document_end(&orElem, &allDoc);
      }
      bson_append_document_end(&orArray, &orElem);
    }
    bson_append_array_end(matchFilter, &orArray);
  }
  else if (filterP->typeV != NULL)
    bsonInArray(matchFilter, "type", filterP->typeV);
  if (filterP->selectorCount > 0)
    bsonAppendSelectors(matchFilter, filterP);
  if (filterP->scopeExpr != NULL)
    bsonAppendScopeFilter(matchFilter, filterP->scopeExpr);
  if (filterP->qExpr != NULL)
    bsonAppendQFilter(matchFilter, filterP->qExpr);
}



// -----------------------------------------------------------------------------
//
// mongocEntityQuery -
//
int mongocEntityQuery(Tenant* tenantP, DbQueryFilter* filterP, CorNode** arrayPP)
{
  if (filterP != NULL)
    filterP->seekable = true;          // a page from a position (DbQueryFilter.seekId) - see the find below

  //
  // A geoquery on a GeoProperty that has no 2dsphere index matches NOTHING - the indexes are
  // driven entirely by the data (mongocGeoIndex.c), so no index means no Entity here has ever
  // had that GeoProperty, and an Entity without it cannot be near/within/anything.
  //
  // The answer is therefore an empty array, and it has to be produced WITHOUT asking mongo:
  // '$geoNear' is the one geo operator that REQUIRES its index and errors instead of returning
  // nothing ("unable to find index for $geoNear query"), which surfaced as a 500 on any 'near'
  // against a database that simply had no geo data yet.  ('within'/'intersects' scan happily
  // and already answered [].)
  //
  // For a distributed query this is the LOCAL contribution being empty - the forwards still go
  // out and the merge is unaffected.
  //
  GeoPaths geoPaths = { NULL, 0, false };

  if ((filterP != NULL) && (filterP->geoRel != NULL) && (filterP->geoproperty != NULL))
  {
    bool any = ldGeopropertyAny(filterP->geoproperty);

    geoPaths.pathV = (const char**) corAlloc(corRest.kallocP, 512 * sizeof(char*));
    geoPaths.paths = (geoPaths.pathV == NULL) ? 0 : mongocGeoIndexPaths(tenantP, any ? NULL : filterP->geoproperty, geoPaths.pathV, 512);
    geoPaths.multi = any || (geoPaths.paths > 1);

    if (geoPaths.paths == 0)
    {
      //
      // A failed index BUILD lands here too (geoIndexCreate caches only on success), and there
      // Entities do have the GeoProperty - so say so, or the miss is completely silent.
      //
      COR_W("mongoc: no 2dsphere index for geoproperty '%s' in db '%s' - the geoquery matches nothing. "
            "Expected when no Entity has that GeoProperty; if some do, look for an earlier index-build error",
            filterP->geoproperty, tenantP->dbName);

      *arrayPP = corTreeArray(corRest.kallocP, NULL);
      return DB_OK;
    }
  }

  mongoc_client_t*      clientP = mongocClientPop(poolP);
  mongoc_collection_t*  collP   = mongoc_client_get_collection(clientP, tenantP->dbName, "entities");

  //
  // Build BSON filter from DbQueryFilter
  //
  bson_t filter;
  bson_init(&filter);

  bool geoMulti = geoPaths.multi;                    // no $geoNear, an $or

  if (filterP != NULL)
  {
    if (filterP->idV != NULL)
      bsonInArray(&filter, "_id", filterP->idV);

    if (filterP->idPattern != NULL)
    {
      bson_t regexDoc;
      bson_append_document_begin(&filter, "_id", 3, &regexDoc);
      bson_append_regex(&regexDoc, "$regex", 6, filterP->idPattern, "");
      bson_append_document_end(&filter, &regexDoc);
    }

    if (filterP->typeExpr != NULL && !filterP->typeExpr->isSimple)
    {
      bson_t orArray;
      mongocArrayBegin(&filter, "$or", 3, &orArray);

      for (int gix = 0; gix < filterP->typeExpr->groupCount; gix++)
      {
        char key[16];
        int  keyLen = snprintf(key, sizeof(key), "%d", gix);

        LdTypeGroup* grp = &filterP->typeExpr->groupV[gix];
        bson_t       orElem;
        bson_append_document_begin(&orArray, key, keyLen, &orElem);

        if (grp->count == 1)
        {
          bson_append_utf8(&orElem, "type", 4, grp->typeV[0], -1);
        }
        else
        {
          bson_t allDoc;
          bson_t allArray;

          bson_append_document_begin(&orElem, "type", 4, &allDoc);
          mongocArrayBegin(&allDoc, "$all", 4, &allArray);

          for (int tix = 0; tix < grp->count; tix++)
          {
            char tkey[16];
            int  tkeyLen = snprintf(tkey, sizeof(tkey), "%d", tix);
            bson_append_utf8(&allArray, tkey, tkeyLen, grp->typeV[tix], -1);
          }

          bson_append_array_end(&allDoc, &allArray);
          bson_append_document_end(&orElem, &allDoc);
        }

        bson_append_document_end(&orArray, &orElem);
      }

      bson_append_array_end(&filter, &orArray);
    }
    else if (filterP->typeV != NULL)
      bsonInArray(&filter, "type", filterP->typeV);

    if (filterP->selectorCount > 0)
      bsonAppendSelectors(&filter, filterP);

    if (filterP->scopeExpr != NULL)
      bsonAppendScopeFilter(&filter, filterP->scopeExpr);

    if (filterP->qExpr != NULL)
      bsonAppendQFilter(&filter, filterP->qExpr);

    // For georel=near, the $geoNear aggregation stage handles the geo filter (but near on several fields, circles in
    // an $or, and the near of a geometry other than a Point). For other geo relations, add the filter to the find() query.
    if (filterP->geoRel != NULL && (filterP->geoRel->rel != LdGeoNear || geoMulti == true || geoRelInBroker(filterP, &geoPaths) == true))
      bsonAppendGeoFilter(&filter, filterP, &geoPaths);
  }

  //
  // Build query options (limit + skip)
  //
  bson_t opts;
  bson_init(&opts);

  //
  // limit=0 means "count only, no results" - unless the caller asked for every
  // match, which is a different thing entirely (see DbQueryFilter::unpaged).
  //
  bool unpaged   = (filterP != NULL && filterP->unpaged);
  bool countOnly = (filterP != NULL && filterP->limit == 0 && filterP->count && !unpaged);

  //
  // A georel MongoDB answers with a superset (geoRelInBroker - with --dbGeoExact all but near, else overlaps, contains, equals, within a non-areal
  // geometry, near a geometry other than a Point): every candidate is read, geoMatch keeps the matches, and the page
  // and the count are taken here, of the matches. No position paging (seekable): the store's order holds, but the page
  // is cut here.
  //
  bool geoInBroker = geoRelInBroker(filterP, &geoPaths);

  //
  // georel=near without $geoNear - on several fields (a GeoProperty's instances, geoproperty=*: it takes one, so an $or), or from a
  // geometry other than a Point - so no order by distance from MongoDB. As the other stores (dbEntityQuery.c), the
  // entities come nearest first: every match is read, each one's distance taken here (its nearest
  // instance's - geoMatch), sorted, and paged here. Not under a distance order (§ 7.6.2: distGeoproperty), which
  // orders by its own reference.
  //
  bool nearHere  = (filterP != NULL) && (filterP->geoRel != NULL) && (filterP->geoRel->rel == LdGeoNear) &&
                   ((geoMulti == true) || (geoInBroker == true)) && (filterP->distGeoproperty == NULL) && (countOnly == false);
  bool countHere   = geoInBroker && (filterP->count == true);

  if (geoInBroker)
  {
    countOnly           = false;                    // the count is the matches': the cursor is read for it
    filterP->seekable   = false;
  }

  if (filterP != NULL && filterP->limit > 0 && !unpaged && !nearHere && !geoInBroker)
    BSON_APPEND_INT64(&opts, "limit", filterP->limit);

  if (filterP != NULL && filterP->offset > 0 && !unpaged && !nearHere && !geoInBroker)
    BSON_APPEND_INT64(&opts, "skip", filterP->offset);

  //
  // Sort by createdAt (ascending), with _id as a unique tiebreak. createdAt
  // alone is NOT unique — entities created in one batch share it — and Mongo's
  // sort is unstable for equal keys, so paginating (skip/limit) across separate
  // queries would overlap and skip rows. _id (the entity id) is unique, making
  // the order total and pagination deterministic.
  //
  // A page before a position (DbQueryFilter.seekBefore) reads the order backwards, nearest first
  //
  bool seek       = (filterP != NULL) && (filterP->seekId != NULL);
  int  sortDir    = (seek && filterP->seekBefore) ? -1 : 1;

  bson_t sort;
  bson_init(&sort);
  BSON_APPEND_INT32(&sort, "createdAt", sortDir);
  BSON_APPEND_INT32(&sort, "_id", sortDir);
  BSON_APPEND_DOCUMENT(&opts, "sort", &sort);
  bson_destroy(&sort);

  //
  // The ids of the matches and nothing else (DbQueryFilter.idsOnly - an EntityMap): with the index
  // on {type, createdAt, _id} a type query is then answered from the index alone.
  //
  bool idsOnly = (filterP != NULL) && filterP->idsOnly;

  if (idsOnly && !geoInBroker && !nearHere)         // geoMatch needs the GeoProperty, not only the _id
  {
    bson_t projection;
    bson_init(&projection);
    BSON_APPEND_INT32(&projection, "_id", 1);
    BSON_APPEND_DOCUMENT(&opts, "projection", &projection);
    bson_destroy(&projection);
  }

  //
  // Count total matching documents (before limit/offset) if requested.
  //
  // For georel=near, `$near` inside a regular filter cannot survive
  // mongoc_collection_count_documents (Mongo silently ignores it in
  // the synthetic aggregate it builds), so the count would come back
  // as the unfiltered total. Build a dedicated $geoNear→$count
  // pipeline instead. All other geo predicates ($geoIntersects /
  // $geoWithin / etc.) work fine inside count_documents.
  //
  bool useGeoNearForCount = (filterP != NULL && filterP->geoRel != NULL && filterP->geoRel->rel == LdGeoNear && geoMulti == false && geoInBroker == false);

  bool countFailed = false;                            // no count: the query fails - a count of 0 would be a false answer

  if (filterP != NULL && filterP->count && !countHere)
  {
    if (useGeoNearForCount)
    {
      const char* fieldPath = geoPaths.pathV[0];

      bson_t pipeline;
      bson_init(&pipeline);

      bson_t stages;
      mongocArrayBegin(&pipeline, "pipeline", 8, &stages);
      int stageIx = 0;

      // $geoNear stage — mirrors the body pipeline below, sans
      // distanceField (we only need to count the survivors).
      {
        char key[16];
        int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
        bson_t stageDoc, geoNearDoc;
        bson_append_document_begin(&stages, key, keyLen, &stageDoc);
        bson_append_document_begin(&stageDoc, "$geoNear", 8, &geoNearDoc);

        bson_t nearGeometry;
        bson_init(&nearGeometry);
        bson_append_utf8(&nearGeometry, "type", 4, filterP->geometry, -1);
        const char* coordStr = filterP->coordinates;
        while (*coordStr == ' ') coordStr++;
        if (*coordStr == '[')
          bsonAppendCoordArray(&nearGeometry, "coordinates", 11, coordStr);
        bson_append_document(&geoNearDoc, "near", 4, &nearGeometry);
        bson_destroy(&nearGeometry);

        bson_append_utf8(&geoNearDoc, "distanceField", 13, "geoDistance", 11);
        bson_append_utf8(&geoNearDoc, "key", 3, fieldPath, -1);
        bson_append_bool(&geoNearDoc, "spherical", 9, true);

        if (filterP->geoRel->maxDistance >= 0)
          bson_append_double(&geoNearDoc, "maxDistance", 11, filterP->geoRel->maxDistance);
        if (filterP->geoRel->minDistance >= 0)
          bson_append_double(&geoNearDoc, "minDistance", 11, filterP->geoRel->minDistance);

        bson_append_document_end(&stageDoc, &geoNearDoc);
        bson_append_document_end(&stages, &stageDoc);
      }

      // $match stage - the type, id, scope and q filters, as the body pipeline has them: without it
      // the count was of every Entity near the point, of any type, matching the q or not
      {
        bson_t matchFilter;
        bson_init(&matchFilter);
        bsonAppendNonGeoMatch(&matchFilter, filterP);
        if (!bson_empty(&matchFilter))
        {
          char key[16];
          int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
          bson_t stageDoc;
          bson_append_document_begin(&stages, key, keyLen, &stageDoc);
          bson_append_document(&stageDoc, "$match", 6, &matchFilter);
          bson_append_document_end(&stages, &stageDoc);
        }
        bson_destroy(&matchFilter);
      }

      bsonAppendWithinStage(&stages, &stageIx, fieldPath, filterP);

      // $count stage — emits a single document { n: <total> }.
      {
        char key[16];
        int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
        bson_t stageDoc;
        bson_append_document_begin(&stages, key, keyLen, &stageDoc);
        bson_append_utf8(&stageDoc, "$count", 6, "n", 1);
        bson_append_document_end(&stages, &stageDoc);
      }

      bson_append_array_end(&pipeline, &stages);

      mongoc_cursor_t* countCursor = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, &pipeline, NULL, NULL);
      bson_destroy(&pipeline);

      filterP->totalCount = 0;
      const bson_t* cdoc;
      if (mongoc_cursor_next(countCursor, &cdoc))
      {
        bson_iter_t iter;
        if (bson_iter_init_find(&iter, cdoc, "n") && BSON_ITER_HOLDS_NUMBER(&iter))
          filterP->totalCount = bson_iter_as_int64(&iter);
      }
      bson_error_t cerr;
      if (mongoc_cursor_error(countCursor, &cerr))
      {
        COR_E("mongoc: $geoNear count aggregation failed: %s", cerr.message);
        countFailed = true;
      }
      mongoc_cursor_destroy(countCursor);
    }
    else
    {
      bson_error_t countError;
      int64_t      total = mongoc_collection_count_documents(collP, &filter, NULL, NULL, NULL, &countError);

      if (total < 0)
      {
        COR_E("mongoc: count_documents failed: %s", countError.message);
        filterP->totalCount = 0;
        countFailed         = true;
      }
      else
      {
        filterP->totalCount = total;
      }
    }
  }

  //
  // For count-only mode, skip the query entirely and return an empty array
  //
  if (countOnly || countFailed)
  {
    *arrayPP = (countFailed == false)? corTreeArray(corRest.kallocP, NULL) : NULL;
    bson_destroy(&opts);
    bson_destroy(&filter);
    mongoc_collection_destroy(collP);
    mongoc_client_pool_push(poolP, clientP);
    return (countFailed == false)? DB_OK : DB_ERR;
  }

  //
  // For georel=near, use $geoNear aggregation pipeline to get distance.
  // For all other queries, use find().
  //
  //
  // A distance order (§ 7.6.2) is $geoNear's when it can be: from a Point (MongoDB's $geoNear takes
  // nothing else) and with no georel (the georel is the query's own filter, and $geoNear can be only one
  // stage). Any other distance order - from a LineString, a Polygon, ..., or beside a georel - takes each
  // entity's distance from the reference here, as the entities come in (distInPlugin): an orderBy query
  // is unpaged (getEntities.c: the broker orders and paginates), so every match comes in.
  //
  bool distPoint    = (filterP != NULL) && ((filterP->distGeometry == NULL) || (strcmp(filterP->distGeometry, "Point") == 0));
  bool useGeoNear   = (filterP != NULL && filterP->geoRel != NULL && filterP->geoRel->rel == LdGeoNear && geoMulti == false && geoInBroker == false);
  bool useDistSort  = (filterP != NULL && filterP->geoRel == NULL && filterP->distGeoproperty != NULL && distPoint);
  bool distInPlugin = (filterP != NULL && filterP->distGeoproperty != NULL && useDistSort == false);

  mongoc_cursor_t* cursorP;

  if (useGeoNear || useDistSort)
  {
    //
    // Build aggregation pipeline: $geoNear -> $match [-> $sort -> $unionWith] -> $skip -> $limit
    //
    // $geoNear must be the first stage. It handles the geo reference and adds a
    // "geoDistance" field (metres) to each document. § 7.6.2.2 sort-by-distance
    // reuses this with the orderFrom Point as the reference, no distance cutoff,
    // then appends the entities that lack the GeoProperty ($unionWith, ranked
    // last) and paginates across both.
    //
    const char* nearGeomType = useDistSort ? "Point"                  : filterP->geometry;
    const char* nearCoords   = useDistSort ? filterP->distFrom        : filterP->coordinates;

    //
    // The order is by the default instance's distance
    //
    const char* fieldPath    = useDistSort ? corAllocPrintf(corRest.kallocP, "%s.@none.value", mongocEscapeDotsInKey(filterP->distGeoproperty))   // the whole name, however long
                                           : geoPaths.pathV[0];

    if (fieldPath == NULL)                            // over the allocator's 256 KiB: a field no Entity has (no Attribute is "@none")
      fieldPath = "@none.value";

    bson_t pipeline;
    bson_init(&pipeline);

    bson_t stages;
    mongocArrayBegin(&pipeline, "pipeline", 8, &stages);
    int stageIx = 0;

    // --- $geoNear stage ---
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);

      bson_t stageDoc;
      bson_t geoNearDoc;

      bson_append_document_begin(&stages, key, keyLen, &stageDoc);
      bson_append_document_begin(&stageDoc, "$geoNear", 8, &geoNearDoc);

      // Build reference geometry inline
      bson_t nearGeometry;
      bson_init(&nearGeometry);
      bson_append_utf8(&nearGeometry, "type", 4, nearGeomType, -1);

      const char* coordStr = nearCoords;
      while (*coordStr == ' ') coordStr++;
      if (*coordStr == '[')
        bsonAppendCoordArray(&nearGeometry, "coordinates", 11, coordStr);

      bson_append_document(&geoNearDoc, "near", 4, &nearGeometry);
      bson_destroy(&nearGeometry);

      bson_append_utf8(&geoNearDoc, "distanceField", 13, "geoDistance", 11);
      bson_append_utf8(&geoNearDoc, "key", 3, fieldPath, -1);
      bson_append_bool(&geoNearDoc, "spherical", 9, true);

      // dist-sort has no distance cutoff (geoRel is NULL).
      if (useGeoNear && filterP->geoRel->maxDistance >= 0)
        bson_append_double(&geoNearDoc, "maxDistance", 11, filterP->geoRel->maxDistance);
      if (useGeoNear && filterP->geoRel->minDistance >= 0)
        bson_append_double(&geoNearDoc, "minDistance", 11, filterP->geoRel->minDistance);

      bson_append_document_end(&stageDoc, &geoNearDoc);
      bson_append_document_end(&stages, &stageDoc);
    }

    // --- $match stage (non-geo filters) ---
    // The filter was built with the $near clause too, but $geoNear handles that.
    // Rebuild a filter without the geo part for $match.
    {
      bson_t matchFilter;
      bson_init(&matchFilter);

      bsonAppendNonGeoMatch(&matchFilter, filterP);

      // Only add $match if there are non-geo filters
      if (!bson_empty(&matchFilter))
      {
        char key[16];
        int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
        bson_t stageDoc;
        bson_append_document_begin(&stages, key, keyLen, &stageDoc);
        bson_append_document(&stageDoc, "$match", 6, &matchFilter);
        bson_append_document_end(&stages, &stageDoc);
      }
      bson_destroy(&matchFilter);
    }

    // --- $match stage: within maxDistance, all of it ---
    if (useGeoNear)
      bsonAppendWithinStage(&stages, &stageIx, fieldPath, filterP);

    // --- dist-sort tail: reverse to farthest-first for dist-desc, then append
    //     the entities that lack the GeoProperty ($unionWith), ranked last.
    //     $geoNear already yields nearest-first, so dist-asc needs no $sort. ---
    if (useDistSort)
    {
      if (filterP->distDesc)
      {
        char key[16];
        int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
        bson_t stageDoc, sortDoc;
        bson_append_document_begin(&stages, key, keyLen, &stageDoc);
        bson_append_document_begin(&stageDoc, "$sort", 5, &sortDoc);
        BSON_APPEND_INT32(&sortDoc, "geoDistance", -1);
        bson_append_document_end(&stageDoc, &sortDoc);
        bson_append_document_end(&stages, &stageDoc);
      }

      // $unionWith: the entities matching the same non-geo filters but WITHOUT
      // the GeoProperty — appended after the distance-sorted ones, so they rank
      // last (§ 7.6.2.2) while $skip/$limit still page across the whole stream.
      {
        char key[16];
        int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
        bson_t stageDoc, unionDoc, subPipe, subStage, subMatch, existsDoc;

        bson_append_document_begin(&stages, key, keyLen, &stageDoc);
        bson_append_document_begin(&stageDoc, "$unionWith", 10, &unionDoc);
        bson_append_utf8(&unionDoc, "coll", 4, "entities", 8);
        mongocArrayBegin(&unionDoc, "pipeline", 8, &subPipe);
        bson_append_document_begin(&subPipe, "0", 1, &subStage);
        bson_append_document_begin(&subStage, "$match", 6, &subMatch);

        bsonAppendNonGeoMatch(&subMatch, filterP);
        bson_append_document_begin(&subMatch, fieldPath, -1, &existsDoc);
        bson_append_bool(&existsDoc, "$exists", 7, false);
        bson_append_document_end(&subMatch, &existsDoc);

        bson_append_document_end(&subStage, &subMatch);
        bson_append_document_end(&subPipe, &subStage);
        bson_append_array_end(&unionDoc, &subPipe);
        bson_append_document_end(&stageDoc, &unionDoc);
        bson_append_document_end(&stages, &stageDoc);
      }
    }

    // --- $skip stage ---
    if (filterP->offset > 0)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
      bson_t stageDoc;
      bson_append_document_begin(&stages, key, keyLen, &stageDoc);
      BSON_APPEND_INT64(&stageDoc, "$skip", filterP->offset);
      bson_append_document_end(&stages, &stageDoc);
    }

    // --- $limit stage ---
    if (filterP->limit > 0)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
      bson_t stageDoc;
      bson_append_document_begin(&stages, key, keyLen, &stageDoc);
      BSON_APPEND_INT64(&stageDoc, "$limit", filterP->limit);
      bson_append_document_end(&stages, &stageDoc);
    }

    // --- $project stage: the ids only (an EntityMap) ---
    if (idsOnly)
    {
      char key[16];
      int  keyLen = snprintf(key, sizeof(key), "%d", stageIx++);
      bson_t stageDoc, projectDoc;
      bson_append_document_begin(&stages, key, keyLen, &stageDoc);
      bson_append_document_begin(&stageDoc, "$project", 8, &projectDoc);
      BSON_APPEND_INT32(&projectDoc, "_id", 1);
      bson_append_document_end(&stageDoc, &projectDoc);
      bson_append_document_end(&stages, &stageDoc);
    }

    bson_append_array_end(&pipeline, &stages);

    cursorP = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, &pipeline, NULL, NULL);
    bson_destroy(&pipeline);
  }
  else if (seek)
  {
    //
    // A page from a position (DbQueryFilter.seekId): the query's filter AND the position -
    //
    //   after:  createdAt >= c, and not (createdAt == c and _id <= id)
    //   before: createdAt <= c, and not (createdAt == c and _id >= id)
    //
    // The range on createdAt is what bounds the index scan ({type, createdAt, _id} after an equality
    // on the type, else {createdAt, _id}); the $nor only takes out the entities that share the
    // position's createdAt (one batch) up to the position itself. No $or at the top: an $or is
    // planned branch by branch, and the sort then needs a merge. The filter goes in whole, as the
    // first member of an $and - it may hold its own $or / $and / $nor.
    //
    bson_t seekFilter, andArray, filterDoc, posDoc, rangeDoc, norArray, norDoc, idDoc;

    bson_init(&seekFilter);
    mongocArrayBegin(&seekFilter, "$and", 4, &andArray);

    bson_append_document_begin(&andArray, "0", 1, &filterDoc);
    bson_concat(&filterDoc, &filter);
    bson_append_document_end(&andArray, &filterDoc);

    bson_append_document_begin(&andArray, "1", 1, &posDoc);
    bson_append_document_begin(&posDoc, "createdAt", 9, &rangeDoc);
    BSON_APPEND_INT64(&rangeDoc, filterP->seekBefore ? "$lte" : "$gte", filterP->seekCreatedAt);
    bson_append_document_end(&posDoc, &rangeDoc);

    mongocArrayBegin(&posDoc, "$nor", 4, &norArray);
    bson_append_document_begin(&norArray, "0", 1, &norDoc);
    BSON_APPEND_INT64(&norDoc, "createdAt", filterP->seekCreatedAt);
    bson_append_document_begin(&norDoc, "_id", 3, &idDoc);
    BSON_APPEND_UTF8(&idDoc, filterP->seekBefore ? "$gte" : "$lte", filterP->seekId);
    bson_append_document_end(&norDoc, &idDoc);
    bson_append_document_end(&norArray, &norDoc);
    bson_append_array_end(&posDoc, &norArray);
    bson_append_document_end(&andArray, &posDoc);

    bson_append_array_end(&seekFilter, &andArray);

    cursorP = mongoc_collection_find_with_opts(collP, &seekFilter, &opts, NULL);
    bson_destroy(&seekFilter);
  }
  else
  {
    cursorP = mongoc_collection_find_with_opts(collP, &filter, &opts, NULL);
  }

  //
  // Build result array
  //
  CorNode*      arrayP = corTreeArray(corRest.kallocP, NULL);
  const bson_t* doc;

#if COR_FEATURE_RESPONSE_BUDGET
  //
  // The byte budget (DbQueryFilter.maxBytes): each document's BSON length, counted
  // BEFORE it is turned into a tree - the tree is the memory the budget is there
  // to bound. The page ends before the document that does not fit, so it stays a
  // prefix of the result set, and the cursor is read no further.
  //
  int64_t maxBytes = (filterP != NULL) ? filterP->maxBytes : 0;
  int64_t bytes    = 0;

  int     docLenVSize = 0;                          // docLenV: allocated
  int     docLens     = 0;                          // docLenV: in use
#else
  int64_t maxBytes = 0;
#endif
  uint32_t* docLenV = NULL;                         // nearHere under a byte budget: each match's BSON length

  int      geoMatchN  = 0;                          // geoInBroker: the matches so far
  int      geoKeptN   = 0;                          // geoInBroker: the matches on the page
  bool     pageFull   = false;                      // geoInBroker: the page has all it takes - only counting from here
  bool     pageHere   = geoInBroker && !unpaged && !nearHere;               // nearHere: the page is cut after the ordering
  int      geoOffset  = pageHere ? filterP->offset : 0;
  int      geoLimit   = pageHere ? filterP->limit  : 0;                     // 0: no limit
  bool     geoNone    = geoInBroker && !unpaged && (filterP->limit == 0);  // limit=0 and count: the count alone

  while (mongoc_cursor_next(cursorP, &doc))
  {
    CorNode* treeP    = NULL;                       // the document as a tree, when geoMatch needed it
    double   distance = -1;                         // nearHere: from the reference

    if (geoInBroker || nearHere)
    {
      treeP = mongocEntityBsonToTree(&corRest.kalloc, doc);

      if ((geoMatch(treeP, filterP, nearHere ? &distance : NULL) == false) && geoInBroker)
        continue;

      geoMatchN++;

      if ((pageFull == true) || (geoNone == true) || (geoMatchN <= geoOffset))
        continue;

      if ((geoLimit > 0) && (geoKeptN >= geoLimit))
      {
        pageFull = true;

        if (countHere == false)
          break;
        continue;
      }
    }

#if COR_FEATURE_RESPONSE_BUDGET
    if ((maxBytes > 0) && nearHere)                 // the page is cut after the ordering: the length, for nearOrder
    {
      if (docLens == docLenVSize)
      {
        docLenVSize = (docLenVSize == 0) ? 256 : docLenVSize * 2;
        docLenV     = (uint32_t*) bson_realloc(docLenV, docLenVSize * sizeof(uint32_t));
      }
      docLenV[docLens++] = doc->len;
    }
    else if (maxBytes > 0)
    {
      if (bytes + doc->len > maxBytes)
      {
        filterP->budgetHit = true;

        if (countHere == false)
          break;

        pageFull = true;                            // the page ends here; the rest only counted
        continue;
      }

      bytes += doc->len;
    }
#endif

    if (geoInBroker)
      geoKeptN++;

    if (idsOnly)
    {
      bson_iter_t idIter;

      if (bson_iter_init_find(&idIter, doc, "_id") && BSON_ITER_HOLDS_UTF8(&idIter))
      {
        CorNode* entityP = corTreeObject(corRest.kallocP, NULL);
        corTreeChildAdd(entityP, corTreeString(corRest.kallocP, "id", bson_iter_utf8(&idIter, NULL)));
        if (nearHere && (distance >= 0))
          corTreeChildAdd(entityP, corTreeFloat(corRest.kallocP, "geoDistance", distance));   // for nearOrder, and removed after it
        corTreeChildAdd(arrayP, entityP);
      }
      continue;
    }

    CorNode* entityP = (treeP != NULL) ? treeP : mongocEntityBsonToTree(&corRest.kalloc, doc);

    if (nearHere && (distance >= 0))
      corTreeChildAdd(entityP, corTreeFloat(corRest.kallocP, "geoDistance", distance));

    if (distInPlugin)
    {
      //
      // Its distance from the reference of the order - a georel=near's $geoNear distance (from the
      // georel's reference) replaced. None: the entity has no such GeoProperty, and ranks last.
      //
      CorNode* distP    = corTreeLookup(entityP, "geoDistance");
      bool     has      = geoDistanceOrder(entityP, filterP, &distance);

      if (distP != NULL)
        corTreeChildRemove(entityP, distP);
      if (has)
        corTreeChildAdd(entityP, corTreeFloat(corRest.kallocP, "geoDistance", distance));
    }

    corTreeChildAdd(arrayP, entityP);
  }

  //
  // Check for cursor error
  //
  bson_error_t error;
  int          result = DB_OK;

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc: entityQuery failed: %s", error.message);
    // mongo's PCRE regex validator rejects patterns POSIX regcomp
    // accepted (e.g. `**`). Distinguish bad-user-input (400) from
    // genuine 500-class errors so the service routine doesn't have
    // to know storage-engine specifics.
    if (strstr(error.message, "Regular expression is invalid") != NULL)
    {
      result             = DB_BAD_INPUT;
      filterP->errStatus = 400;
      filterP->errType   = LD_ERROR_BAD_REQUEST_DATA;
      filterP->errTitle  = "Invalid Query";
      snprintf(filterP->errDetail, sizeof(filterP->errDetail), "%s", error.message);
    }
    else
    {
      result             = DB_ERR;
      filterP->errStatus = 500;
      filterP->errType   = LD_ERROR_INTERNAL_ERROR;
      filterP->errTitle  = "Internal Error";
      snprintf(filterP->errDetail, sizeof(filterP->errDetail), "%s", error.message);
    }
  }
  else
  {
    if (nearHere && geoNone)                        // limit=0 and count
      arrayP = corTreeArray(corRest.kallocP, NULL);
    else if (nearHere)
    {
      if (nearOrder(arrayP, unpaged ? 0 : filterP->offset, unpaged ? 0 : filterP->limit, maxBytes, docLenV) == true)
        filterP->budgetHit = true;

      for (CorNode* eP = arrayP->value.head; idsOnly && (eP != NULL); eP = eP->next)
      {
        CorNode* distP = corTreeLookup(eP, "geoDistance");

        if (distP != NULL)
          corTreeChildRemove(eP, distP);
      }
    }

    if (countHere)
      filterP->totalCount = geoMatchN;

    *arrayPP = arrayP;
  }

  bson_free(docLenV);
  bson_destroy(&opts);
  bson_destroy(&filter);
  mongoc_cursor_destroy(cursorP);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return result;
}
