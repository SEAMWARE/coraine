//
// FILE            troeMongocDoc.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // int64_t
#include <string.h>                                       // strcmp, memset, memcpy, strerror
#include <errno.h>                                        // errno, EINTR
#include <sys/types.h>                                    // ssize_t
#include <sys/random.h>                                   // getrandom
#include <bson/bson.h>                                    // bson_*

#include "corLog/corLog.h"                                // COR_E
#include "corAlloc/CorAlloc.h"                            // CorAlloc
#include "corAlloc/corAlloc.h"                            // corAlloc
#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeLookup.h"                        // corTreeLookup
#include "corTree/corTreeBuilder.h"                       // corTreeObject, corTreeString, corTreeInteger, corTreeChildAdd
#include "corTree/corTreeClone.h"                         // corTreeClone

#include "corNgsild/ldAttrTypeDetect.h"                   // ldAttrTypeDetect
#include "corNgsild/ldCheckDateTime.h"                    // ldIsoToNanoseconds
#include "corNgsild/ldTermId.h"                           // ldTermId, CorTerm*, ldNodeRename
#include "corNgsild/LdAttrType.h"                         // LdAttr*

#include "currentState/mongoc/mongocTreeToBson.h"         // mongocNodeAppend
#include "currentState/mongoc/mongocBsonToTree.h"         // mongocBsonToTree
#include "temporal/mongoc/troeMongocDoc.h"                // Own interface



// -----------------------------------------------------------------------------
//
// troeMongocInstFromNode -
//
// The value of an instance is under the member of its kind - value, object, languageMap, vocab,
// valueList, objectList, json - and the broker's own model holds them all as "value": either is taken.
// type, createdAt, modifiedAt and datasetId are the instance's, not sub-attributes; observedAt is ns in
// the broker's model, ISO text from the temporal API.
//
void troeMongocInstFromNode(CorNode* instP, TroeMongocInst* iP)
{
  iP->kind = (int) ldAttrTypeDetect(instP);

  for (CorNode* fP = instP->value.head; fP != NULL; fP = fP->next)
  {
    if (fP->name == NULL)
      continue;

    switch (ldTermId(fP))
    {
    case CorTermType:
    case CorTermCreatedAt:
    case CorTermModifiedAt:
    case CorTermDatasetId:
      continue;

    case CorTermObservedAt:
      if (fP->type == CorInt)
        iP->observedAtNs = fP->value.i;
      else if (fP->type == CorString)
        iP->observedAtNs = ldIsoToNanoseconds(fP->value.s);
      if (iP->observedAtNs < 0)
        iP->observedAtNs = 0;
      continue;

    case CorTermValue:
    case CorTermObject:
    case CorTermLanguageMap:
    case CorTermVocab:
    case CorTermValueList:
    case CorTermObjectList:
    case CorTermJson:
      iP->valueP = (fP->type != CorNull) ? fP : NULL;
      continue;

    default:
      break;
    }

    if ((strcmp(fP->name, "instanceId") == 0) && (fP->type == CorString))
    {
      iP->instanceId = fP->value.s;
      continue;
    }

    //
    // A sub-attribute - iP->subAttrsP is set to the instance itself: troeMongocInstToDoc writes its
    // members that are sub-attributes (the same test as here), so nothing is cloned or moved
    //
    iP->subAttrsP = instP;
  }
}



// -----------------------------------------------------------------------------
//
// subAttr - a member of an instance that is a sub-attribute (troeMongocInstFromNode)
//
static bool subAttr(CorNode* fP)
{
  if (fP->name == NULL)
    return false;

  switch (ldTermId(fP))
  {
  case CorTermType:
  case CorTermCreatedAt:
  case CorTermModifiedAt:
  case CorTermDatasetId:
  case CorTermObservedAt:
  case CorTermValue:
  case CorTermObject:
  case CorTermLanguageMap:
  case CorTermVocab:
  case CorTermValueList:
  case CorTermObjectList:
  case CorTermJson:
    return false;

  default:
    break;
  }

  return strcmp(fP->name, "instanceId") != 0;
}



// -----------------------------------------------------------------------------
//
// troeMongocTime -
//
int64_t troeMongocTime(const TroeMongocInst* iP, bool tObserved)
{
  if ((tObserved == true) && (iP->observedAtNs > 0) && (troeMongocOpDeleted(iP) == false))
    return iP->observedAtNs;

  return iP->modifiedAtNs;
}



// -----------------------------------------------------------------------------
//
// troeMongocInstToDoc -
//
// The meta document is { e, a } in that order, always: a series is its meta value, and a reordered one
// would be another series.
//
void troeMongocInstToDoc(const TroeMongocInst* iP, bson_t* docP, bool tObserved)
{
  bson_t meta;
  bool   deleted = troeMongocOpDeleted(iP);

  bson_init(docP);

  BSON_APPEND_DATE_TIME(docP, "t", troeMongocTime(iP, tObserved) / 1000000);   // troeMongocTimeRangeAppend relies on it

  BSON_APPEND_DOCUMENT_BEGIN(docP, "meta", &meta);
  BSON_APPEND_UTF8(&meta, "e", iP->entityId);
  BSON_APPEND_UTF8(&meta, "a", iP->attrName);
  bson_append_document_end(docP, &meta);

  BSON_APPEND_UTF8(docP, "i", iP->instanceId);

  if ((iP->datasetId != NULL) && (iP->datasetId[0] != 0))
    BSON_APPEND_UTF8(docP, "d", iP->datasetId);

  BSON_APPEND_INT32(docP, "k",  iP->kind);
  BSON_APPEND_UTF8(docP,  "op", iP->op);
  BSON_APPEND_INT64(docP, "c",  iP->createdAtNs);
  BSON_APPEND_INT64(docP, "m",  iP->modifiedAtNs);

  //
  // A deletion keeps no observedAt in layout 2: its t is its modifiedAt, and a window on the observedAt must not
  // take what its t range leaves out
  //
  if ((iP->observedAtNs != 0) && ((tObserved == false) || (deleted == false)))
    BSON_APPEND_INT64(docP, "o", iP->observedAtNs);

  //
  // The value, by its kind: a number in vn, a string in vs, anything else in v - an array also va: true.
  // A value index is on vn, vs and va (troeMongocValueIndexes.c): MongoDB refuses to index a measurement
  // field that holds an array, and once such an index exists it refuses every array written to it - so an
  // array never goes to an indexed field. Chosen per instance: a PATCH may change a value's kind any time.
  //
  if (iP->valueP != NULL)
  {
    CorValueType t = iP->valueP->type;

    if      ((t == CorInt) || (t == CorFloat))  mongocNodeAppend(docP, "vn", iP->valueP);
    else if (t == CorString)                    mongocNodeAppend(docP, "vs", iP->valueP);
    else
    {
      mongocNodeAppend(docP, "v", iP->valueP);
      if (t == CorArray)
        BSON_APPEND_BOOL(docP, "va", true);
    }
  }

  if (iP->subAttrsP != NULL)
  {
    //
    // Either an object of sub-attributes (a document read back, then rewritten) or the instance
    // itself (troeMongocInstFromNode): its members that are sub-attributes
    //
    bson_t s;
    bool   begun = false;

    for (CorNode* fP = iP->subAttrsP->value.head; fP != NULL; fP = fP->next)
    {
      if ((iP->subAttrsP->name == NULL) || (strcmp(iP->subAttrsP->name, "s") != 0))
      {
        if (subAttr(fP) == false)
          continue;
      }

      if (begun == false)
      {
        BSON_APPEND_DOCUMENT_BEGIN(docP, "s", &s);
        begun = true;
      }

      mongocNodeAppend(&s, fP->name, fP);
    }

    if (begun == true)
      bson_append_document_end(docP, &s);
  }
}



// -----------------------------------------------------------------------------
//
// troeMongocInstFromDoc -
//
// The document as a tree (mongocBsonToTree - the Date t is left out of it, m has the time), then its
// members picked. The sub-attributes stay the object "s".
//
bool troeMongocInstFromDoc(CorAlloc* kaP, const bson_t* docP, TroeMongocInst* iP)
{
  CorNode* treeP = mongocBsonToTree(kaP, docP);

  memset(iP, 0, sizeof(*iP));
  iP->bytes = (int) docP->len;

  for (CorNode* fP = treeP->value.head; fP != NULL; fP = fP->next)
  {
    const char* n = fP->name;

    if (n == NULL)
      continue;

    if (strcmp(n, "meta") == 0)
    {
      CorNode* eP = corTreeLookup(fP, "e");
      CorNode* aP = corTreeLookup(fP, "a");

      if ((eP != NULL) && (eP->type == CorString)) iP->entityId = eP->value.s;
      if ((aP != NULL) && (aP->type == CorString)) iP->attrName = aP->value.s;
    }
    else if (n[1] == 0)
    {
      switch (n[0])
      {
      case 'i': if (fP->type == CorString) iP->instanceId   = fP->value.s; break;
      case 'd': if (fP->type == CorString) iP->datasetId    = fP->value.s; break;
      case 'k': if (fP->type == CorInt)    iP->kind         = (int) fP->value.i; break;
      case 'c': if (fP->type == CorInt)    iP->createdAtNs  = fP->value.i; break;
      case 'm': if (fP->type == CorInt)    iP->modifiedAtNs = fP->value.i; break;
      case 'o': if (fP->type == CorInt)    iP->observedAtNs = fP->value.i; break;
      case 'v': iP->valueP = fP; break;
      case 's': if (fP->type == CorObject) iP->subAttrsP    = fP; break;
      }
    }
    else if ((n[0] == 'o') && (n[1] == 'p') && (n[2] == 0) && (fP->type == CorString))
      iP->op = fP->value.s;
    else if ((n[0] == 'v') && ((n[1] == 'n') || (n[1] == 's')) && (n[2] == 0))     // vn, vs: the value, a number, a string
      iP->valueP = fP;
  }

  if ((iP->entityId == NULL) || (iP->attrName == NULL) || (iP->instanceId == NULL))
    return false;

  if (iP->op == NULL)
    iP->op = "modified";

  return true;
}



// -----------------------------------------------------------------------------
//
// troeMongocOpDeleted -
//
bool troeMongocOpDeleted(const TroeMongocInst* iP)
{
  return (iP->op != NULL) && (iP->op[0] == 'd') && (strcmp(iP->op, "deleted") == 0);
}



// -----------------------------------------------------------------------------
//
// troeMongocInstanceIdNew -
//
const char* troeMongocInstanceIdNew(CorAlloc* kaP, int64_t tMs)
{
  static const char  prefix[] = "urn:ngsi-ld:Instance:";
  static const char  hex[]    = "0123456789abcdef";
  unsigned char      r[16];
  size_t             got      = 0;

  while (got < sizeof(r))
  {
    ssize_t n = getrandom(&r[got], sizeof(r) - got, 0);

    if (n <= 0)
    {
      if ((n < 0) && (errno == EINTR))
        continue;
      COR_E("mongoc TRoE: getrandom: %s", strerror(errno));
      return NULL;
    }

    got += (size_t) n;
  }

  if (tMs < 0)
    tMs = 0;

  for (int ix = 0; ix < 6; ix++)                       // the time, 48 bits big-endian
    r[ix] = (unsigned char) ((uint64_t) tMs >> (8 * (5 - ix)));

  r[6] = (r[6] & 0x0F) | 0x70;                         // version 7
  r[8] = (r[8] & 0x3F) | 0x80;                         // the RFC 9562 variant

  char* idP = (char*) corAlloc(kaP, sizeof(prefix) - 1 + 36 + 1);

  if (idP == NULL)
    return NULL;

  memcpy(idP, prefix, sizeof(prefix) - 1);

  char* p = &idP[sizeof(prefix) - 1];

  for (int ix = 0; ix < 16; ix++)
  {
    if ((ix == 4) || (ix == 6) || (ix == 8) || (ix == 10))
      *p++ = '-';
    *p++ = hex[r[ix] >> 4];
    *p++ = hex[r[ix] & 0x0F];
  }
  *p = 0;

  return idP;
}



// -----------------------------------------------------------------------------
//
// troeMongocInstToDbModel - see troeMongocDoc.h
//
CorNode* troeMongocInstToDbModel(TroeMongocInst* iP, CorAlloc* kaP)
{
  CorNode* instP = corTreeObject(kaP, (iP->datasetId != NULL) ? iP->datasetId : "@none");

  switch (iP->kind)
  {
  case LdAttrRelationship:     corTreeChildAdd(instP, corTreeString(kaP, "type", "Relationship"));     break;
  case LdAttrGeoProperty:      corTreeChildAdd(instP, corTreeString(kaP, "type", "GeoProperty"));      break;
  case LdAttrLanguageProperty: corTreeChildAdd(instP, corTreeString(kaP, "type", "LanguageProperty")); break;
  case LdAttrVocabProperty:    corTreeChildAdd(instP, corTreeString(kaP, "type", "VocabProperty"));    break;
  case LdAttrListProperty:     corTreeChildAdd(instP, corTreeString(kaP, "type", "ListProperty"));     break;
  case LdAttrListRelationship: corTreeChildAdd(instP, corTreeString(kaP, "type", "ListRelationship")); break;
  case LdAttrJsonProperty:     corTreeChildAdd(instP, corTreeString(kaP, "type", "JsonProperty"));     break;
  case LdAttrTemporalProperty: corTreeChildAdd(instP, corTreeString(kaP, "type", "TemporalProperty")); break;   // "@form": a member
  default:                     corTreeChildAdd(instP, corTreeString(kaP, "type", "Property"));         break;
  }

  if ((troeMongocOpDeleted(iP) == false) && (iP->valueP != NULL))
  {
    CorNode* vP = corTreeClone(kaP, iP->valueP);
    ldNodeRename(vP, "value");
    corTreeChildAdd(instP, vP);
  }

  if (iP->observedAtNs != 0)
    corTreeChildAdd(instP, corTreeInteger(kaP, "observedAt", iP->observedAtNs));
  corTreeChildAdd(instP, corTreeInteger(kaP, "createdAt",  iP->createdAtNs));
  corTreeChildAdd(instP, corTreeInteger(kaP, "modifiedAt", iP->modifiedAtNs));

  if (iP->subAttrsP != NULL)
  {
    for (CorNode* sP = iP->subAttrsP->value.head; sP != NULL; sP = sP->next)
      corTreeChildAdd(instP, corTreeClone(kaP, sP));
  }

  return instP;
}



// -----------------------------------------------------------------------------
//
// troeMongocTimeRangeAppend -
//
void troeMongocTimeRangeAppend(bson_t* filterP, int64_t loNs, int64_t hiNs)
{
  if ((loNs <= 0) && (hiNs <= 0))
    return;

  bson_t range;

  BSON_APPEND_DOCUMENT_BEGIN(filterP, "t", &range);
  if (loNs > 0)
    BSON_APPEND_DATE_TIME(&range, "$gte", loNs / 1000000);
  if (hiNs > 0)
    BSON_APPEND_DATE_TIME(&range, "$lte", hiNs / 1000000);
  bson_append_document_end(filterP, &range);
}



// -----------------------------------------------------------------------------
//
// troeMongocInstanceIdTime -
//
int64_t troeMongocInstanceIdTime(const char* instanceId)
{
  static const char prefix[] = "urn:ngsi-ld:Instance:";

  if ((instanceId == NULL) || (strncmp(instanceId, prefix, sizeof(prefix) - 1) != 0))
    return -1;

  const char* u = &instanceId[sizeof(prefix) - 1];

  if ((strlen(u) != 36) || (u[8] != '-') || (u[13] != '-') || (u[14] != '7'))
    return -1;

  int64_t ms = 0;

  for (int ix = 0; ix < 13; ix++)                      // "xxxxxxxx-xxxx": 48 bits
  {
    char c = u[ix];

    if (ix == 8)
      continue;

    int d = ((c >= '0') && (c <= '9')) ? (c - '0') : (((c >= 'a') && (c <= 'f')) ? (c - 'a' + 10) : -1);

    if (d < 0)
      return -1;

    ms = (ms << 4) | d;
  }

  return ms;
}
