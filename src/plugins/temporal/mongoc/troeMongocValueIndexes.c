//
// FILE            troeMongocValueIndexes.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The declared indexes of the history, --troe mongoc (doc/installation.md, "MongoDB (the history)"): an
// attribute - narrowed to a tenant, if so declared - whose q value terms an index of the time-series
// collection attrs serves. Declared at start (--troeValueIndexes) or through the admin API
// (/admin/troeIndexes, kept in the default tenant's history database: metadata { _id: "troeIndexes",
// declarations: [ { attribute, tenant? } ] }).
//
// A declaration is three partial indexes of attrs in the history database of every tenant it covers, each
// partial on { meta.a: <attr> } - the fields a value is kept in (troeMongocDoc.c troeMongocInstToDoc):
//
//   cor_n_<id>   { meta.a: 1, vn: 1 }     a number
//   cor_t_<id>   { meta.a: 1, vs: 1 }     a string
//   cor_a_<id>   { meta.a: 1, va: 1 }     an array (partial on va: true too - the array instances only)
//
// MongoDB refuses to index a measurement field that holds an array, and once such an index is there it
// refuses every array written to that field: the instance is lost. vn and vs never hold one; an array is
// in v, never indexed, va marking it. An == also matches an array by an element (TS 104-175 § 7.2.3.4):
// the q prefilter (troeMongocRead.c termPrefilter) reads the attribute's array instances beside the
// column's, each its own branch of the $or, so MongoDB serves each by its index.
//
// Not narrowed to an entity type: a history document holds none (meta is { e, a }) - a declaration with a
// type is refused. <id>: 8 hex digits of a CRC-32C of the attribute and tenant. An index of this naming
// that no declaration names is dropped when a tenant's history is opened; an index made in the database
// on a field that may hold an array (v, a sub-attribute's) is reported then - it would refuse arrays.
//
#include <stdbool.h>                                 // bool
#include <stdint.h>                                  // uint32_t, int64_t
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // free
#include <string.h>                                  // strcmp, strdup, strncmp, strchr
#include <pthread.h>                                 // pthread_mutex_t

#include <mongoc/mongoc.h>                           // mongoc_*, bson_*

#include "corBase/corMemory.h"                       // corStrdup
#include "corBase/corCrc32c.h"                       // corCrc32c
#include "corBase/corStringSplit.h"                  // corStringSplit
#include "corAlloc/CorAlloc.h"                       // CorAlloc
#include "corAlloc/corAllocBufferInit.h"             // corAllocBufferInit
#include "corAlloc/corAllocBufferReset.h"            // corAllocBufferReset
#include "corAlloc/corAllocStrdup.h"                 // corAllocStrdup
#include "corLog/corLog.h"                           // COR_I, COR_E, COR_W
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeArray, corTreeObject, corTreeString, corTreeInteger, corTreeChildAdd
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/CorJson.h"                         // CorJson
#include "corJson/corJsonCreate.h"                   // corJsonCreate
#include "corJson/corJsonParse.h"                    // corJsonParse
#include "corRest/CorRestState.h"                    // corRest

#include "db/DbDriver.h"                             // DB_OK, DB_ERR, DB_NOT_FOUND, DB_ALREADY_EXISTS, DB_BAD_INPUT
#include "db/Tenant.h"                               // Tenant, tenant0, tenantList, tenantApiName
#include "currentState/mongoc/mongocArrayBegin.h"    // mongocArrayBegin
#include "temporal/mongoc/troeMongocGlobals.h"       // troeMongocPoolP, troeMongocName, troeMongocValueIndexes
#include "temporal/mongoc/troeMongocInit.h"          // TroeMongocTenant, TROE_MONGOC_ATTRS
#include "temporal/mongoc/troeMongocValueIndexes.h"  // Own interface



// -----------------------------------------------------------------------------
//
// IndexDecl - one declaration
//
typedef struct IndexDecl
{
  char   id[12];         // 8 hex digits
  char*  attr;           // expanded
  char*  tenant;         // NULL: every tenant
  bool   api;            // made through /admin/troeIndexes (kept in the database) - false: --troeValueIndexes
} IndexDecl;



// -----------------------------------------------------------------------------
//
// declV - the declarations, --troeValueIndexes's first. 20 at most: three indexes each, and MongoDB's limit is
// 64 indexes per collection, the broker's own among them
//
static IndexDecl        declV[20];
static int              declN       = 0;
static pthread_mutex_t  declMutex   = PTHREAD_MUTEX_INITIALIZER;
static const int        declMax     = sizeof(declV) / sizeof(declV[0]);

static const char       letterV[3]  = { 'n', 't', 'a' };
static const char*      fieldV[3]   = { "vn", "vs", "va" };



// -----------------------------------------------------------------------------
//
// declIdSet - the id of a declaration: its attribute and tenant
//
static void declIdSet(IndexDecl* dP)
{
  uint32_t crc = corCrc32c(0, dP->attr, strlen(dP->attr) + 1);

  crc = corCrc32c(crc, (dP->tenant != NULL)? dP->tenant : "", (dP->tenant != NULL)? strlen(dP->tenant) + 1 : 1);

  snprintf(dP->id, sizeof(dP->id), "%08x", crc);
}



// -----------------------------------------------------------------------------
//
// declLookup - the declaration of an id (declMutex held) - -1: none
//
static int declLookup(const char* id)
{
  for (int ix = 0; ix < declN; ix++)
  {
    if (strcmp(declV[ix].id, id) == 0)
      return ix;
  }

  return -1;
}



// -----------------------------------------------------------------------------
//
// declFree -
//
static void declFree(IndexDecl* dP)
{
  if (dP->attr   != NULL) free(dP->attr);
  if (dP->tenant != NULL) free(dP->tenant);
}



// -----------------------------------------------------------------------------
//
// declAdd - a declaration appended (declMutex held): its strings copied. DB_OK, DB_ALREADY_EXISTS (the
// same attribute and tenant), DB_BAD_INPUT (a type, more than declMax) - errorText says which
//
static int declAdd(const char* attr, const char* type, const char* tenant, bool api, char* errorText, int errorTextLen)
{
  if (type != NULL)
  {
    snprintf(errorText, errorTextLen, "'%s': --troe mongoc's declared indexes take no entity type - the history documents hold none (the index covers the attribute of every type)", attr);
    return DB_BAD_INPUT;
  }

  IndexDecl d = { "", corStrdup(attr), (tenant != NULL)? corStrdup(tenant) : NULL, api };

  declIdSet(&d);

  int ix = declLookup(d.id);
  if (ix >= 0)
  {
    snprintf(errorText, errorTextLen, "'%s' is declared already (%s, by %s)", attr, d.id, declV[ix].api? "the admin API" : "--troeValueIndexes");
    declFree(&d);
    return DB_ALREADY_EXISTS;
  }

  if (declN >= declMax)
  {
    snprintf(errorText, errorTextLen, "%d declared indexes at most (three indexes each - MongoDB's limit is 64 per collection)", declMax);
    declFree(&d);
    return DB_BAD_INPUT;
  }

  declV[declN++] = d;
  return DB_OK;
}



// -----------------------------------------------------------------------------
//
// declCovers - does a declaration cover a tenant?
//
static bool declCovers(IndexDecl* dP, Tenant* tenantP)
{
  return (dP->tenant == NULL) || (strcmp(dP->tenant, tenantApiName(tenantP)) == 0);
}



// -----------------------------------------------------------------------------
//
// indexesCreate - the three indexes of a declaration in a tenant's attrs, over every instance of its history:
// false on an error, said in errorText
//
static bool indexesCreate(mongoc_collection_t* collP, IndexDecl* dP, char* errorText, int errorTextLen)
{
  bson_t                 keysV[3];
  bson_t                 optsV[3];
  mongoc_index_model_t*  modelV[3];

  for (int ix = 0; ix < 3; ix++)
  {
    char    name[32];
    bson_t  filter;

    bson_init(&keysV[ix]);
    BSON_APPEND_INT32(&keysV[ix], "meta.a", 1);
    BSON_APPEND_INT32(&keysV[ix], fieldV[ix], 1);

    bson_init(&optsV[ix]);
    snprintf(name, sizeof(name), "cor_%c_%s", letterV[ix], dP->id);
    BSON_APPEND_UTF8(&optsV[ix], "name", name);
    BSON_APPEND_DOCUMENT_BEGIN(&optsV[ix], "partialFilterExpression", &filter);
    BSON_APPEND_UTF8(&filter, "meta.a", dP->attr);
    if (ix == 2)
      BSON_APPEND_BOOL(&filter, "va", true);
    bson_append_document_end(&optsV[ix], &filter);

    modelV[ix] = mongoc_index_model_new(&keysV[ix], &optsV[ix]);
  }

  bson_error_t  error;
  bool          ok = mongoc_collection_create_indexes_with_opts(collP, modelV, 3, NULL, NULL, &error);

  if (ok == false)
    snprintf(errorText, errorTextLen, "%s", error.message);

  for (int ix = 0; ix < 3; ix++)
  {
    mongoc_index_model_destroy(modelV[ix]);
    bson_destroy(&keysV[ix]);
    bson_destroy(&optsV[ix]);
  }

  return ok;
}



// -----------------------------------------------------------------------------
//
// indexesDrop - the three indexes of a declaration id dropped (one not there is fine)
//
static void indexesDrop(mongoc_collection_t* collP, const char* id, const char* dbName)
{
  char          name[32];
  bson_error_t  error;

  for (int ix = 0; ix < 3; ix++)
  {
    snprintf(name, sizeof(name), "cor_%c_%s", letterV[ix], id);

    if ((mongoc_collection_drop_index_with_opts(collP, name, NULL, &error) == false) && (error.code != 27))   // 27: IndexNotFound
      COR_W("mongoc TRoE: db '%s': dropping the declared index %s: %s", dbName, name, error.message);
  }
}



// -----------------------------------------------------------------------------
//
// metadataColl - the collection the admin API's declarations are kept in: the default tenant's history database
//
static mongoc_collection_t* metadataColl(mongoc_client_t* clientP)
{
  return mongoc_client_get_collection(clientP, troeMongocName, "metadata");
}



// -----------------------------------------------------------------------------
//
// declsSave - the admin API's declarations written to the default tenant's history database (declMutex held)
//
static bool declsSave(char* errorText, int errorTextLen)
{
  mongoc_client_t*      clientP = mongoc_client_pool_pop(troeMongocPoolP);
  mongoc_collection_t*  collP   = metadataColl(clientP);
  bson_t                selector, update, set, array, elem, opts;
  bson_error_t          error;
  int                   aix     = 0;

  bson_init(&selector);
  BSON_APPEND_UTF8(&selector, "_id", "troeIndexes");

  bson_init(&update);
  BSON_APPEND_DOCUMENT_BEGIN(&update, "$set", &set);
  mongocArrayBegin(&set, "declarations", -1, &array);

  for (int ix = 0; ix < declN; ix++)
  {
    char key[16];

    if (declV[ix].api == false)
      continue;

    snprintf(key, sizeof(key), "%d", aix++);
    BSON_APPEND_DOCUMENT_BEGIN(&array, key, &elem);
    BSON_APPEND_UTF8(&elem, "attribute", declV[ix].attr);
    if (declV[ix].tenant != NULL)
      BSON_APPEND_UTF8(&elem, "tenant", declV[ix].tenant);
    bson_append_document_end(&array, &elem);
  }

  bson_append_array_end(&set, &array);
  bson_append_document_end(&update, &set);

  bson_init(&opts);
  BSON_APPEND_BOOL(&opts, "upsert", true);

  bool ok = mongoc_collection_update_one(collP, &selector, &update, &opts, NULL, &error);

  if (ok == false)
    snprintf(errorText, errorTextLen, "keeping the declarations in '%s': %s", troeMongocName, error.message);

  bson_destroy(&opts);
  bson_destroy(&update);
  bson_destroy(&selector);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(troeMongocPoolP, clientP);

  return ok;
}



// -----------------------------------------------------------------------------
//
// declsLoad - the admin API's declarations read from the default tenant's history database
//
static bool declsLoad(void)
{
  mongoc_client_t*      clientP = mongoc_client_pool_pop(troeMongocPoolP);
  mongoc_collection_t*  collP   = metadataColl(clientP);
  bson_t                filter;
  const bson_t*         docP;
  bson_error_t          error;
  bool                  ok      = true;
  char                  errorText[256];

  bson_init(&filter);
  BSON_APPEND_UTF8(&filter, "_id", "troeIndexes");

  mongoc_cursor_t* cursorP = mongoc_collection_find_with_opts(collP, &filter, NULL, NULL);

  if (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t  iter;
    bson_iter_t  arrayIter;

    if (bson_iter_init_find(&iter, docP, "declarations") && BSON_ITER_HOLDS_ARRAY(&iter) && bson_iter_recurse(&iter, &arrayIter))
    {
      while (bson_iter_next(&arrayIter))
      {
        bson_iter_t  declIter;
        const char*  attr   = NULL;
        const char*  tenant = NULL;

        if ((BSON_ITER_HOLDS_DOCUMENT(&arrayIter) == false) || (bson_iter_recurse(&arrayIter, &declIter) == false))
          continue;

        while (bson_iter_next(&declIter))
        {
          const char* key = bson_iter_key(&declIter);

          if (BSON_ITER_HOLDS_UTF8(&declIter) == false)
            continue;

          if      (strcmp(key, "attribute") == 0) attr   = bson_iter_utf8(&declIter, NULL);
          else if (strcmp(key, "tenant")    == 0) tenant = bson_iter_utf8(&declIter, NULL);
        }

        if ((attr != NULL) && (declAdd(attr, NULL, tenant, true, errorText, sizeof(errorText)) == DB_BAD_INPUT))
          COR_W("mongoc TRoE: the declared index of '%s' in '%s' is left out: %s", attr, troeMongocName, errorText);
      }
    }
  }

  if (mongoc_cursor_error(cursorP, &error))
  {
    COR_E("mongoc TRoE: reading the declared indexes in '%s': %s", troeMongocName, error.message);
    ok = false;
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(&filter);
  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(troeMongocPoolP, clientP);

  return ok;
}



// -----------------------------------------------------------------------------
//
// optionDeclare - one declaration of --troeValueIndexes: its attribute is an IRI. The option has no @context,
// and the core one is not necessarily the one the clients' names are expanded with: a short name (no ':')
// is an error, not a guess
//
static bool optionDeclare(const char* attr, const char* type, const char* tenant)
{
  char        errorText[512];
  const char* shortName = (strchr(attr, ':') == NULL)? attr : ((type != NULL) && (strchr(type, ':') == NULL))? type : NULL;

  if (shortName != NULL)
  {
    COR_E("mongoc TRoE: --troeValueIndexes: '%s' is not an IRI - the option takes attributes expanded (the core @context's: https://uri.etsi.org/ngsi-ld/default-context/%s)", shortName, shortName);
    return false;
  }

  if (declAdd(attr, type, tenant, false, errorText, sizeof(errorText)) != DB_OK)
  {
    COR_E("mongoc TRoE: --troeValueIndexes: %s", errorText);
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// optionParse - --troeValueIndexes: attribute IRIs, comma-separated - or a JSON array of
// { "attribute": , "tenant"?: } (a "type" is refused: declAdd)
//
static bool optionParse(const char* option)
{
  static char  buf[4096];
  CorAlloc     alloc;
  bool         ok = true;

  corAllocBufferInit(&alloc, buf, sizeof(buf), 16 * 1024, NULL, "troeIndexes");

  char* text = corAllocStrdup(&alloc, option);

  while ((*text == ' ') || (*text == '\t'))
    text++;

  if (*text == '[')
  {
    CorJson  cj;

    corJsonCreate(&cj, &alloc);

    CorNode* treeP = corJsonParse(&cj, text);

    if ((treeP == NULL) || (treeP->type != CorArray))
    {
      COR_E("mongoc TRoE: --troeValueIndexes: not a JSON array of { \"attribute\", \"tenant\" }");
      ok = false;
    }

    for (CorNode* declP = (treeP != NULL)? treeP->value.head : NULL; (ok == true) && (declP != NULL); declP = declP->next)
    {
      CorNode* attrP   = (declP->type == CorObject)? corTreeLookup(declP, "attribute") : NULL;
      CorNode* typeP   = (declP->type == CorObject)? corTreeLookup(declP, "type")      : NULL;
      CorNode* tenantP = (declP->type == CorObject)? corTreeLookup(declP, "tenant")    : NULL;

      if ((attrP == NULL) || (attrP->type != CorString) || ((typeP != NULL) && (typeP->type != CorString)) || ((tenantP != NULL) && (tenantP->type != CorString)))
      {
        COR_E("mongoc TRoE: --troeValueIndexes: each declaration is { \"attribute\": <string>, \"tenant\"?: <string> }");
        ok = false;
      }
      else
        ok = optionDeclare(attrP->value.s, (typeP != NULL)? typeP->value.s : NULL, (tenantP != NULL)? tenantP->value.s : NULL);
    }
  }
  else
  {
    char* nameV[64];
    int   nameN = corStringSplit(text, ',', nameV, sizeof(nameV) / sizeof(nameV[0]));

    for (int ix = 0; (ok == true) && (ix < nameN); ix++)
    {
      if (nameV[ix][0] != 0)
        ok = optionDeclare(nameV[ix], NULL, NULL);
    }
  }

  corAllocBufferReset(&alloc, false);
  return ok;
}



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexesInit - --troeValueIndexes's declarations, then the admin API's: before any tenant's
// history is opened
//
int troeMongocValueIndexesInit(void)
{
  pthread_mutex_lock(&declMutex);

  bool ok = ((troeMongocValueIndexes == NULL) || (optionParse(troeMongocValueIndexes) == true)) && (declsLoad() == true);

  pthread_mutex_unlock(&declMutex);

  if (declN > 0)
    COR_I("mongoc TRoE: %d declared index(es)", declN);

  return ok? 0 : -1;
}



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexesClose - the declarations' strings freed, at close
//
void troeMongocValueIndexesClose(void)
{
  pthread_mutex_lock(&declMutex);

  while (declN > 0)
    declFree(&declV[--declN]);

  pthread_mutex_unlock(&declMutex);
}



// -----------------------------------------------------------------------------
//
// arrayKeyOf - the first key of an index's key document that names a field that may hold an array - NULL:
// none. Those that cannot: t, meta and its members, the instance's own scalars, vn, vs, va
//
static const char* arrayKeyOf(const bson_t* docP)
{
  static const char* scalarV[] = { "t", "meta", "i", "d", "k", "op", "c", "m", "o", "vn", "vs", "va", NULL };
  bson_iter_t        iter;
  bson_iter_t        keyIter;

  if ((bson_iter_init_find(&iter, docP, "key") == false) || (BSON_ITER_HOLDS_DOCUMENT(&iter) == false) || (bson_iter_recurse(&iter, &keyIter) == false))
    return NULL;

  while (bson_iter_next(&keyIter))
  {
    const char* key = bson_iter_key(&keyIter);
    bool        ok  = (strncmp(key, "meta.", 5) == 0);

    for (int ix = 0; (ok == false) && (scalarV[ix] != NULL); ix++)
      ok = (strcmp(key, scalarV[ix]) == 0);

    if (ok == false)
      return key;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexesApply - the declared indexes of a tenant's history: the ones of the declarations that
// cover it created, every other cor_n_* / cor_t_* / cor_a_* index of its attrs dropped. An index on a field
// that may hold an array is reported: MongoDB refuses every array instance written to it
//
void troeMongocValueIndexesApply(Tenant* tenantP, const char* dbName)
{
  char                  errorText[256];
  const bson_t*         docP;
  bson_error_t          error;
  char*                 staleV[64];
  int                   staleN  = 0;
  mongoc_client_t*      clientP = mongoc_client_pool_pop(troeMongocPoolP);
  mongoc_collection_t*  collP   = mongoc_client_get_collection(clientP, dbName, TROE_MONGOC_ATTRS);

  pthread_mutex_lock(&declMutex);

  mongoc_cursor_t* cursorP = mongoc_collection_find_indexes_with_opts(collP, NULL);

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t  iter;
    const char*  name;
    const char*  arrayKey;

    if ((bson_iter_init_find(&iter, docP, "name") == false) || (BSON_ITER_HOLDS_UTF8(&iter) == false))
      continue;

    name = bson_iter_utf8(&iter, NULL);

    if ((arrayKey = arrayKeyOf(docP)) != NULL)
      COR_W("mongoc TRoE: db '%s': the index '%s' is on '%s', which may hold an array - MongoDB refuses every array value written to an indexed field of a time-series collection: that history is LOST. Drop the index; declare the attribute instead (--troeValueIndexes, /admin/troeIndexes)",
            dbName, name, arrayKey);

    if ((strncmp(name, "cor_n_", 6) != 0) && (strncmp(name, "cor_t_", 6) != 0) && (strncmp(name, "cor_a_", 6) != 0))
      continue;

    int ix = declLookup(&name[6]);
    if (((ix < 0) || (declCovers(&declV[ix], tenantP) == false)) && (staleN < (int) (sizeof(staleV) / sizeof(staleV[0]))))
      staleV[staleN++] = corStrdup(&name[6]);
  }

  if (mongoc_cursor_error(cursorP, &error))
    COR_W("mongoc TRoE: db '%s': listing its indexes: %s", dbName, error.message);
  mongoc_cursor_destroy(cursorP);

  for (int ix = 0; ix < staleN; ix++)
  {
    bool dup = false;

    for (int jx = 0; (jx < ix) && (dup == false); jx++)
      dup = (strcmp(staleV[jx], staleV[ix]) == 0);

    if (dup == false)
    {
      COR_I("mongoc TRoE: db '%s': the indexes of declaration %s dropped - it is no longer declared", dbName, staleV[ix]);
      indexesDrop(collP, staleV[ix], dbName);
    }
  }

  for (int ix = 0; ix < staleN; ix++)
    free(staleV[ix]);

  for (int ix = 0; ix < declN; ix++)
  {
    if (declCovers(&declV[ix], tenantP) && (indexesCreate(collP, &declV[ix], errorText, sizeof(errorText)) == false))
      COR_E("mongoc TRoE: db '%s': the declared index of '%s' (%s): %s", dbName, declV[ix].attr, declV[ix].id, errorText);
  }

  pthread_mutex_unlock(&declMutex);

  mongoc_collection_destroy(collP);
  mongoc_client_pool_push(troeMongocPoolP, clientP);
}



// -----------------------------------------------------------------------------
//
// tenantsEach - every tenant whose history is open, the default one first, its attrs: f returns false to stop
//
typedef bool (*TenantFunc)(Tenant* tenantP, const char* dbName, mongoc_collection_t* collP, void* dataP);

static bool tenantsEach(TenantFunc f, void* dataP)
{
  mongoc_client_t*  clientP = mongoc_client_pool_pop(troeMongocPoolP);
  bool              go      = true;

  for (Tenant* tP = &tenant0; (tP != NULL) && (go == true); tP = (tP == &tenant0)? tenantList : tP->next)
  {
    TroeMongocTenant* mtP = (TroeMongocTenant*) tP->troePoolP;

    if (mtP == NULL)
      continue;

    mongoc_collection_t* collP = mongoc_client_get_collection(clientP, mtP->dbName, TROE_MONGOC_ATTRS);
    go = f(tP, mtP->dbName, collP, dataP);
    mongoc_collection_destroy(collP);
  }

  mongoc_client_pool_push(troeMongocPoolP, clientP);
  return go;
}



// -----------------------------------------------------------------------------
//
// IndexWork - what tenantsEach's functions below share
//
typedef struct IndexWork
{
  IndexDecl*  declP;
  char*       errorText;
  int         errorTextLen;
  CorNode*    tenantsP;          // statsIn: the array to fill
} IndexWork;



static bool createIn(Tenant* tenantP, const char* dbName, mongoc_collection_t* collP, void* dataP)
{
  IndexWork* wP = (IndexWork*) dataP;

  if (declCovers(wP->declP, tenantP) == false)
    return true;

  if (indexesCreate(collP, wP->declP, wP->errorText, wP->errorTextLen) == false)
  {
    COR_E("mongoc TRoE: db '%s': the declared index of '%s' (%s): %s", dbName, wP->declP->attr, wP->declP->id, wP->errorText);
    return false;
  }

  COR_I("mongoc TRoE: db '%s': the declared index of '%s' (%s) created", dbName, wP->declP->attr, wP->declP->id);
  return true;
}



static bool dropIn(Tenant* tenantP, const char* dbName, mongoc_collection_t* collP, void* dataP)
{
  IndexWork* wP = (IndexWork*) dataP;

  (void) tenantP;
  indexesDrop(collP, wP->declP->id, dbName);
  return true;
}



// -----------------------------------------------------------------------------
//
// indexNumber - the int64 at a dotted path of a document - 0 if not there
//
static int64_t indexNumber(const bson_t* docP, const char* path)
{
  bson_iter_t iter;
  bson_iter_t found;

  if (bson_iter_init(&iter, docP) && bson_iter_find_descendant(&iter, path, &found) && BSON_ITER_HOLDS_NUMBER(&found))
    return bson_iter_as_int64(&found);

  return 0;
}



// -----------------------------------------------------------------------------
//
// statsIn - a declaration's three indexes in a tenant: built (all three there), their bytes ($collStats) and
// the times a query used them ($indexStats, since the database server started)
//
static bool statsIn(Tenant* tenantP, const char* dbName, mongoc_collection_t* collP, void* dataP)
{
  IndexWork*     wP = (IndexWork*) dataP;
  char           nameV[3][32];
  int64_t        bytes    = 0;
  int64_t        accesses = 0;
  int            found    = 0;
  const bson_t*  docP;
  bson_error_t   error;

  if (declCovers(wP->declP, tenantP) == false)
    return true;

  for (int ix = 0; ix < 3; ix++)
    snprintf(nameV[ix], sizeof(nameV[ix]), "cor_%c_%s", letterV[ix], wP->declP->id);

  bson_t*          pipelineP = BCON_NEW("pipeline", "[", "{", "$indexStats", "{", "}", "}", "]");
  mongoc_cursor_t* cursorP   = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);

  while (mongoc_cursor_next(cursorP, &docP))
  {
    bson_iter_t iter;

    if (bson_iter_init_find(&iter, docP, "name") && BSON_ITER_HOLDS_UTF8(&iter))
    {
      const char* name = bson_iter_utf8(&iter, NULL);

      for (int ix = 0; ix < 3; ix++)
      {
        if (strcmp(name, nameV[ix]) == 0)
        {
          accesses += indexNumber(docP, "accesses.ops");
          ++found;
        }
      }
    }
  }

  if (mongoc_cursor_error(cursorP, &error))
    COR_W("mongoc TRoE: db '%s': $indexStats: %s", dbName, error.message);
  mongoc_cursor_destroy(cursorP);
  bson_destroy(pipelineP);

  pipelineP = BCON_NEW("pipeline", "[", "{", "$collStats", "{", "storageStats", "{", "}", "}", "}", "]");
  cursorP   = mongoc_collection_aggregate(collP, MONGOC_QUERY_NONE, pipelineP, NULL, NULL);

  if (mongoc_cursor_next(cursorP, &docP))
  {
    char path[128];                                    // "storageStats.indexSizes." and a name of nameV

    for (int ix = 0; ix < 3; ix++)
    {
      snprintf(path, sizeof(path), "storageStats.indexSizes.%s", nameV[ix]);
      bytes += indexNumber(docP, path);
    }
  }

  mongoc_cursor_destroy(cursorP);
  bson_destroy(pipelineP);

  CorNode* tP = corTreeObject(corRest.kallocP, NULL);

  corTreeChildAdd(tP, corTreeString(corRest.kallocP, "tenant", tenantApiName(tenantP)));
  corTreeChildAdd(tP, corTreeBoolean(corRest.kallocP, "built", found == 3));
  corTreeChildAdd(tP, corTreeInteger(corRest.kallocP, "bytes", bytes));
  corTreeChildAdd(tP, corTreeInteger(corRest.kallocP, "accesses", accesses));
  corTreeChildAdd(wP->tenantsP, tP);

  return true;
}



// -----------------------------------------------------------------------------
//
// declToTree - a declaration as the admin API shows it (declMutex held); its tenants with stats
//
static CorNode* declToTree(IndexDecl* dP, bool stats)
{
  CorNode* declP = corTreeObject(corRest.kallocP, NULL);

  corTreeChildAdd(declP, corTreeString(corRest.kallocP, "id", dP->id));
  corTreeChildAdd(declP, corTreeString(corRest.kallocP, "attribute", dP->attr));
  if (dP->tenant != NULL)
    corTreeChildAdd(declP, corTreeString(corRest.kallocP, "tenant", dP->tenant));
  corTreeChildAdd(declP, corTreeString(corRest.kallocP, "declaredBy", dP->api? "api" : "troeValueIndexes"));

  if (stats == true)
  {
    IndexWork w = { dP, NULL, 0, corTreeArray(corRest.kallocP, "tenants") };

    tenantsEach(statsIn, &w);
    corTreeChildAdd(declP, w.tenantsP);
  }

  return declP;
}



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexList -
//
int troeMongocValueIndexList(CorNode** arrayPP)
{
  CorNode* arrayP = corTreeArray(corRest.kallocP, NULL);

  pthread_mutex_lock(&declMutex);

  for (int ix = 0; ix < declN; ix++)
    corTreeChildAdd(arrayP, declToTree(&declV[ix], true));

  pthread_mutex_unlock(&declMutex);

  *arrayPP = arrayP;
  return DB_OK;
}



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexAdd - a declaration of the admin API: its indexes created in every tenant whose history
// is open and it covers, then kept. An index that cannot be created: none of them kept, the declaration not
// made (DB_ERR)
//
int troeMongocValueIndexAdd(const char* attr, const char* type, const char* tenant, CorNode** declPP, char* errorText, int errorTextLen)
{
  pthread_mutex_lock(&declMutex);

  int rc = declAdd(attr, type, tenant, true, errorText, errorTextLen);

  if (rc == DB_OK)
  {
    IndexWork w = { &declV[declN - 1], errorText, errorTextLen, NULL };

    if ((tenantsEach(createIn, &w) == false) || (declsSave(errorText, errorTextLen) == false))
    {
      tenantsEach(dropIn, &w);
      declFree(&declV[--declN]);
      rc = DB_ERR;
    }
    else
      *declPP = declToTree(&declV[declN - 1], false);
  }

  pthread_mutex_unlock(&declMutex);
  return rc;
}



// -----------------------------------------------------------------------------
//
// troeMongocValueIndexDelete - a declaration of the admin API taken away: its indexes dropped in every tenant.
// One of --troeValueIndexes is not (DB_BAD_INPUT): it is the start's, and comes back with it
//
int troeMongocValueIndexDelete(const char* id, char* errorText, int errorTextLen)
{
  int rc = DB_OK;

  pthread_mutex_lock(&declMutex);

  int ix = declLookup(id);

  if (ix < 0)
  {
    snprintf(errorText, errorTextLen, "no declared index '%s'", id);
    rc = DB_NOT_FOUND;
  }
  else if (declV[ix].api == false)
  {
    snprintf(errorText, errorTextLen, "'%s' is declared by --troeValueIndexes - taken out of it, it is gone at the next start", id);
    rc = DB_BAD_INPUT;
  }
  else
  {
    IndexDecl  d = declV[ix];
    IndexWork  w = { &d, errorText, errorTextLen, NULL };

    for (int jx = ix; jx < declN - 1; jx++)
      declV[jx] = declV[jx + 1];
    declN--;

    if (declsSave(errorText, errorTextLen) == false)
    {
      for (int jx = declN; jx > ix; jx--)
        declV[jx] = declV[jx - 1];
      declV[ix] = d;
      declN++;
      rc = DB_ERR;
    }
    else
    {
      tenantsEach(dropIn, &w);
      declFree(&d);
    }
  }

  pthread_mutex_unlock(&declMutex);
  return rc;
}
