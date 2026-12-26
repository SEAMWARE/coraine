//
// FILE            mongocTypeList.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Discovery § 10.6.3 / § 10.6.4 / § 10.6.5:
// open a cursor over the tenant's entities collection, build per-type
// aggregation of attribute names, attribute types and entity counts.
//
// Could be done server-side with $group, but building in memory keeps
// the aggregation rules (type union handling, attribute-type detection
// via ldAttrTypeDetect) identical to the corDB plugin.
//

#include <mongoc/mongoc.h>                              // mongoc_collection_*
#include <string.h>                                     // strcmp

#include "corLog/corLog.h"                              // COR_E
#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeArray, corTreeObject, corTreeString, corTreeInteger, corTreeChildAdd
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corRest/CorRestState.h"                         // corRest

#include "corNgsild/ldIsEntityKeyword.h"                  // ldIsEntityKeyword
#include "corNgsild/LdAttrType.h"                        // LdAttrType
#include "corNgsild/ldAttrTypeDetect.h"                  // ldAttrTypeDetect
#include "corNgsild/ldTypes.h"                           // ldAttrTypeToString

#include "db/DbDriver.h"                                // DB_OK, DB_ERR
#include "db/Tenant.h"                                  // Tenant
#include "currentState/mongoc/mongocBsonToTree.h"       // mongocBsonToTree
#include "currentState/mongoc/mongocTypeList.h"         // Own interface
#include "currentState/mongoc/mongocCoStream.h"      // mongocClientPop



extern mongoc_client_pool_t* poolP;



// -----------------------------------------------------------------------------
//
// typeEntryLookup -
//
static CorNode* typeEntryLookup(CorNode* result, const char* typeIri, bool details)
{
  for (CorNode* entry = result->value.head; entry != NULL; entry = entry->next)
  {
    CorNode* iriP = corTreeLookup(entry, "typeIri");
    if (iriP != NULL && iriP->type == CorString && strcmp(iriP->value.s, typeIri) == 0)
      return entry;
  }

  CorNode* entry = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(entry, corTreeString(corRest.kallocP, "typeIri", typeIri));
  corTreeChildAdd(entry, corTreeArray(corRest.kallocP, "attrs"));
  if (details)
  {
    corTreeChildAdd(entry, corTreeObject(corRest.kallocP, "attrTypes"));
    corTreeChildAdd(entry, corTreeInteger(corRest.kallocP, "entityCount", 0));
  }

  corTreeChildAdd(result, entry);
  return entry;
}



static void stringArrayAddUnique(CorNode* arr, const char* s)
{
  for (CorNode* p = arr->value.head; p != NULL; p = p->next)
    if (p->type == CorString && strcmp(p->value.s, s) == 0)
      return;
  corTreeChildAdd(arr, corTreeString(corRest.kallocP, NULL, s));
}



static CorNode* firstInstance(CorNode* attrP)
{
  if (attrP == NULL || attrP->type != CorObject)
    return NULL;
  for (CorNode* instP = attrP->value.head; instP != NULL; instP = instP->next)
    if (instP->type == CorObject)
      return instP;
  return NULL;
}



static void recordAttr(CorNode* typeEntry, const char* attrName, CorNode* attrWrapper, bool details)
{
  CorNode* attrs = corTreeLookup(typeEntry, "attrs");
  stringArrayAddUnique(attrs, attrName);

  if (!details)
    return;

  CorNode* attrTypesObj = corTreeLookup(typeEntry, "attrTypes");

  CorNode* instP = firstInstance(attrWrapper);
  LdAttrType at = ldAttrTypeDetect(instP);
  if (at == LdAttrNone)
    return;

  const char* atStr = ldAttrTypeToString(at);
  if (atStr == NULL)
    return;

  CorNode* attrTypeArr = corTreeLookup(attrTypesObj, attrName);
  if (attrTypeArr == NULL)
  {
    attrTypeArr = corTreeArray(corRest.kallocP, attrName);
    corTreeChildAdd(attrTypesObj, attrTypeArr);
  }
  stringArrayAddUnique(attrTypeArr, atStr);
}



// -----------------------------------------------------------------------------
//
// mongocTypeList -
//
int mongocTypeList(Tenant* tenantP, bool details, CorNode** arrayPP)
{
  mongoc_client_t*     clientP = mongocClientPop(poolP);
  mongoc_collection_t* collP   = mongoc_client_get_collection(clientP, tenantP->dbName, "entities");

  bson_t filter;
  bson_init(&filter);
  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, NULL, NULL);

  CorNode* result = corTreeArray(corRest.kallocP, NULL);
  *arrayPP = result;

  const bson_t* doc;
  while (mongoc_cursor_next(cursorP, &doc))
  {
    CorNode* eP = mongocBsonToTree(&corRest.kalloc, doc);
    if (eP == NULL) continue;

    CorNode* typeP = corTreeLookup(eP, "type");
    if (typeP == NULL) continue;

    const char* typeV[16];
    int typeN = 0;
    if (typeP->type == CorString)
      typeV[typeN++] = typeP->value.s;
    else if (typeP->type == CorArray)
      for (CorNode* tN = typeP->value.head; tN != NULL && typeN < 16; tN = tN->next)
        if (tN->type == CorString)
          typeV[typeN++] = tN->value.s;

    for (int t = 0; t < typeN; t++)
    {
      CorNode* entry = typeEntryLookup(result, typeV[t], details);

      if (details)
      {
        CorNode* countP = corTreeLookup(entry, "entityCount");
        if (countP != NULL) countP->value.i++;
      }

      for (CorNode* attrP = eP->value.head; attrP != NULL; attrP = attrP->next)
      {
        if (ldIsEntityMember(attrP)) continue;
        recordAttr(entry, attrP->name, attrP, details);
      }
    }
  }

  bson_error_t error;
  int          rr = DB_OK;
  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc: typeList cursor failed: %s", error.message);
    rr = DB_ERR;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&filter);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(poolP, clientP);

  return rr;
}
