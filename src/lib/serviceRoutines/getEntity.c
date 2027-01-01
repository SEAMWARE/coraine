//
// FILE            getEntity.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stddef.h>                                  // NULL
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // free
#include <string.h>                                  // strlen, strcpy, strcmp
#include <strings.h>                                 // strcasecmp
#include <stdint.h>                                  // int64_t, uint64_t
#include <time.h>                                    // clock_gettime
#include <regex.h>                                   // regexec

#include "corAlloc/CorAlloc.h"                       // CorAlloc
#include "corAlloc/corAlloc.h"                       // corAlloc
#include "corBase/corStringInArray.h"                // corStringInArray
#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeObject, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeChildReplace.h"             // corTreeChildReplace
#include "corTree/corTreeLookup.h"                   // corTreeLookup
#include "corJson/corJsonParse.h"                    // corJsonParse

#include "corRest/CorRestState.h"                      // corRest
#include "corJsonld/corLdExpandTree.h"                 // corLdExpandTree
#include "corJsonld/corLdExpand.h"                     // corLdExpand
#include "corJsonld/corLdCompact.h"                    // corLdCompact
#include "corJsonld/corLdInit.h"                       // corLdCoreContext
#include "corJsonld/corLdDownload.h"                   // corLdContextFromUrl
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild, ldPickOmit
#include "corNgsild/ldParamsValidate.h"               // ldParamsValidate
#include "corRest/CorRestIn.h"                  // corAcceptParse, CorMimeGeoJson
#include "corRest/corRestOutHeader.h"                  // corRestOutHeaderAdd (§ 6.3.5 NGSILD-Warning)
#include "corNgsild/LdVocab.h"                        // LD_VOCAB_*
#include "corNgsild/ldStripAtContext.h"              // ldStripAtContext
#include "corNgsild/ldExpiresAtPropagate.h"          // ldExpiresAtPropagate
#include "corNgsild/ldDistMerge.h"                   // ldDistMergeSourceInto
#include "corNgsild/ldCheckDateTime.h"                // ldIsoToNanoseconds
#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem, LdRegMode
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForRetrieve
#include "corNgsild/ldEntityMatch.h"                   // ldEntityMatchType
#include "corNgsild/ldCsourceAlias.h"                 // ldCsourceAliasForTenant, ldViaHasAlias
#include "corNgsild/ldDistOp.h"                       // ldDistOpLoopDetected, ldDistOpSendReceive, ldDistOpForwardContext
#include "corNgsild/ldEntityMap.h"                    // ldEntityMapLinkedMapLookup
#include "corNgsild/ldQRender.h"                      // ldCompactOrEncode
#include "corNgsild/ldIsEntityKeyword.h"            // ldIsEntityMember
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "db/DbDriver.h"                             // db, DB_OK, DB_NOT_FOUND
#include "serviceRoutines/timepoint.h"               // timepointEntityRetrieve
#include "db/dbExpiredEntities.h"                 // dbExpiredEntityIs
#include "db/Tenant.h"                               // Tenant

#include "linkedEntities/ldLinkedEntities.h"         // ldLinkedEntitiesFlat

#include "serviceRoutines/ldSnapshotRead.h"          // ldSnapshotItemFromHeader, snapshotGetEntity
#if COR_FEATURE_SERVICE_EXECUTION
#include "serviceExecution/seEntityServices.h"      // seEntityServicesAdd
#endif
#if COR_FEATURE_AUTH
#include "auth/auth.h"                               // authEntityStoredCheck, authEntityArrayFilter, authEntityAttrsFilter, authEntityWanted, authEntityDeny
#endif
#include "serviceRoutines/getEntity.h"               // Own interface



// -----------------------------------------------------------------------------
//
// stripInfoAttrsFromLocal - remove from localP every attr covered by one RegistrationInfo
//
// For exclusive/redirect: the broker cannot hold registered attrs locally.
// If the RegistrationInfo has no attr restriction (wildcard), ALL non-keyword
// attrs are stripped.
//
static void stripInfoAttrsFromLocal(CorNode* localP, LdRegInfo* riP)
{
  if (localP == NULL || localP->type != CorObject)
    return;

  bool wildcard = (riP->attributeNamesV == NULL);

  CorNode* curP = localP->value.head;
  while (curP != NULL)
  {
    CorNode* nextP = curP->next;

    if (curP->name != NULL && curP->name[0] != '@' &&
        ldTermId(curP) != CorTermId &&
        ldTermId(curP) != CorTermType &&
        (wildcard ||
         corStringInArray(curP->name, riP->attributeNamesV)))
    {
      corTreeChildRemove(localP, curP);
    }

    curP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// nowNanoseconds - current time as epoch nanoseconds (for expiresAt checks)
//
static int64_t nowNanoseconds(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (int64_t) ts.tv_sec * 1000000000LL + (int64_t) ts.tv_nsec;
}



// -----------------------------------------------------------------------------
//
// mergeAuxiliaryInto - graft auxiliary source attrs into dest, fill gaps only
//
// Auxiliary registrations (§ 9.3.2) never override existing data. For every
// (attrName, dsKey) in srcP, add it to destP ONLY if destP doesn't already
// have that combination. No conflict resolution, no timestamp comparison.
//
static void mergeAuxiliaryInto(CorNode* destP, CorNode* srcP)
{
  if (destP == NULL || srcP == NULL || srcP->type != CorObject)
    return;

  CorNode* srcAttrP = srcP->value.head;
  while (srcAttrP != NULL)
  {
    CorNode* nextSrcAttr = srcAttrP->next;

    if (srcAttrP->name == NULL || srcAttrP->name[0] == '@' ||
        ldTermId(srcAttrP) == CorTermId ||
        ldTermId(srcAttrP) == CorTermType ||
        srcAttrP->type != CorObject)
    {
      srcAttrP = nextSrcAttr;
      continue;
    }

    CorNode* destAttrP = corTreeLookup(destP, srcAttrP->name);

    if ((destAttrP != NULL) && (destAttrP->type != CorObject))    // not an Attribute there: nothing to add to
    {
      srcAttrP = nextSrcAttr;
      continue;
    }

    CorNode* srcInstP = srcAttrP->value.head;
    while (srcInstP != NULL)
    {
      CorNode* nextSrcInst = srcInstP->next;

      // Only add if dest doesn't already have this (attrName, dsKey)
      CorNode* destInstP = (destAttrP != NULL) ? corTreeLookup(destAttrP, srcInstP->name) : NULL;
      if (destInstP != NULL)
      {
        srcInstP = nextSrcInst;
        continue;
      }

      // Detach from src
      corTreeChildRemove(srcAttrP, srcInstP);
      srcInstP->next = NULL;

      if (destAttrP == NULL)
      {
        destAttrP = corTreeObject(corRest.kallocP, srcAttrP->name);
        corTreeChildAdd(destP, destAttrP);
      }
      corTreeChildAdd(destAttrP, srcInstP);

      srcInstP = nextSrcInst;
    }

    srcAttrP = nextSrcAttr;
  }
}



// -----------------------------------------------------------------------------
//
// apiAttrToStorageWrap - wrap upstream API-format entity into storage format
//
// Upstream gives us  "speed": { "type":"Property", "value":42 }
// Storage wants      "speed": { "@none": { "type":"Property", "value":42 } }
//
// We don't add timestamps (those are an authoritative-broker concept; for
// forwarded data we let the renderer's sysAttrs strip do its thing). We
// don't normalize value-keys either: upstream is parsed-then-expanded and
// "value" stays "value" (compaction would have renamed an LD_VOCAB_HAS_*
// IRI back to "value" anyway).
//
// Sub-attributes are not handled in this slice.
//
// What the source sent is not checked as a client's Entity is, and whoever takes the tree counts on its form. So an Entity
// member that is an object (createdAt, scope ...) goes: it is no Attribute and no such member either. And so does an
// Attribute whose datasetId is no string: it has no instance to be.
//
void apiAttrToStorageWrap(CorNode* entityP, CorAlloc* allocP)
{
  if (entityP == NULL || entityP->type != CorObject)
    return;

  CorNode* curP = entityP->value.head;
  while (curP != NULL)
  {
    CorNode* nextP = curP->next;

    if ((curP->name != NULL) && (curP->type == CorObject) && ldIsEntityMember(curP) && (strcmp(curP->name, "@context") != 0))
    {
      corTreeChildRemove(entityP, curP);
      curP = nextP;
      continue;
    }

    if (curP->name == NULL || curP->name[0] == '@' ||
        ldTermId(curP) == CorTermId ||
        ldTermId(curP) == CorTermType ||
        curP->type != CorObject)
    {
      curP = nextP;
      continue;
    }

    CorNode*    dsP   = corTreeLookup(curP, LD_VOCAB_DATASET_ID);
    const char* dsKey = "@none";
    if ((dsP != NULL) && (dsP->type != CorString))
    {
      corTreeChildRemove(entityP, curP);
      curP = nextP;
      continue;
    }

    if (dsP != NULL)
    {
      dsKey = dsP->value.s;
      corTreeChildRemove(curP, dsP);
    }

    CorNode* wrapperP = corTreeObject(allocP, curP->name);
    corTreeChildReplace(entityP, curP, wrapperP);
    ldNodeRename(curP, (char*) dsKey);
    curP->next = NULL;
    corTreeChildAdd(wrapperP, curP);

    curP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// entityInfoMatchesId - does this EntityInfo cover the given entityId?
//
static bool entityInfoMatchesId(LdRegEntityInfo* eiP, const char* entityId)
{
  if (eiP->id != NULL)
    return (strcmp(eiP->id, entityId) == 0);

  if (eiP->idPatternList != NULL)
  {
    for (LdRegIdPattern* patP = eiP->idPatternList; patP != NULL; patP = patP->next)
      if (regexec(&patP->regex, entityId, 0, NULL, 0) == 0)
        return true;
    return false;
  }

  // No id and no pattern → matches any entity of this type
  return true;
}



// infoEntryMatchesEntity - does this RegistrationInfo entry match entityId?
//
static bool infoEntryMatchesEntity(LdRegInfo* riP, const char* entityId)
{
  for (LdRegEntityInfo* eiP = riP->entityInfoV; eiP != NULL; eiP = eiP->next)
    if (entityInfoMatchesId(eiP, entityId))
      return true;
  return false;
}



// -----------------------------------------------------------------------------
//
// forwardAndParse - forward retrieveEntity to a CSR and parse the upstream tree
//
// On success, *upstreamPP holds the expanded entity tree. On any HTTP
// failure (network error, non-2xx status, malformed body), returns the
// upstream's HTTP status (or 502 for transport errors) and *upstreamPP
// is set to NULL. Transport-level errors (no HTTP exchange) populate
// *errorDetailPP for the caller's diagnostic.
//
// userWantsField - does the user's pick/omit allow `name` to survive?
//
// Pick wins if present (only listed members survive). Omit wins if pick
// is absent (everything except listed members survives). Both absent
// means no user restriction → everything survives.
//
static bool userWantsField(const char* name)
{
  if (corNgsild.pickV != NULL)
  {
    for (int i = 0; corNgsild.pickV[i] != NULL; i++)
      if (strcmp(corNgsild.pickV[i], name) == 0)
        return true;
    return false;
  }
  if (corNgsild.omitV != NULL)
  {
    for (int i = 0; corNgsild.omitV[i] != NULL; i++)
      if (strcmp(corNgsild.omitV[i], name) == 0)
        return false;
    return true;
  }
  return true;
}



// buildInfoPickParam - build "&pick=type,scope,a,b,c" from a single RegistrationInfo's attrs
//
// Returns "" if the RegistrationInfo has no attr restriction (wildcard)
// — the CS will return the full entity, no projection needed.
//
// `type` and `scope` are entity-level members that the spec (§ 5.2.6.4.1)
// requires on every entity representation (type) or that can be
// distributed across multiple Context Sources (scope). The broker
// cannot reconstruct either from its own knowledge:
//   - type: an entity can carry multiple types; the CSR only pins the
//     one used for matching.
//   - scope: a part of the entity held in another CS may carry a
//     different slice of the total scope, and the merge has to add them
//     together (no-split retrieve aggregates from every claiming CS).
// Both are included in the forward `pick` unless the user's request
// would have stripped them anyway (explicit `omit` or a `pick` that
// doesn't list them) — no point fetching what we'll throw away.
//
// `id` is NOT included — the broker knows the id (it's the URL it
// forwarded to) and reinjects it via ensureEntityId on the way back.
//
static const char* buildInfoPickParam(LdRegCacheItem* csr, LdRegInfo* riP, CorAlloc* kaP, bool forceTypeScope)
{
  if (riP->attributeNamesV == NULL)
    return "";

  // forceTypeScope: a whole-entity fetch (e.g. a linked-entity assemble)
  // always needs type + scope back so the merge is complete — it has no
  // request pick/omit to consult. The request-driven retrieve consults
  // userWantsField so it doesn't fetch members it would strip anyway.
  bool wantType  = forceTypeScope || userWantsField("type");
  bool wantScope = forceTypeScope || userWantsField("scope");

  // The CS will interpret the URL params via the same @context that
  // accompanies the forward (Link header for application/json, body
  // @context for application/ld+json). Both resolve to
  // ldDistOpForwardContext(csr) — csi.jsonldContext > incoming request
  // context > core. Compacting against any other context would emit
  // short names the CS expands differently than we intended; IRIs with
  // no short form there are %-encoded (ldCompactOrEncode).
  CorLdContext* forwardCtx = (csr != NULL) ? ldDistOpForwardContext(csr) : corLdCoreContext();

  int totalLen = 0;
  int count    = 0;

  for (int i = 0; riP->attributeNamesV[i] != NULL; i++)
  {
    totalLen += strlen(ldCompactOrEncode(riP->attributeNamesV[i], forwardCtx, kaP, false)) + 1;
    count++;
  }

  if (count == 0)
    return "";

  // Header room: "&pick=" + "type," (5) + "scope," (6) = up to 17 chars.
  char* buf = (char*) corAlloc(kaP, 6 + 11 + totalLen + 1);
  strcpy(buf, "&pick=");
  int pos = 6;

  if (wantType)  { memcpy(buf + pos, "type", 4);  pos += 4; buf[pos++] = ','; }
  if (wantScope) { memcpy(buf + pos, "scope", 5); pos += 5; buf[pos++] = ','; }

  // After the type/scope prefix `pos` is just past the trailing comma
  // (or still at 6 if neither was included). Either way, the first attr
  // writes directly; subsequent attrs prepend a comma.
  int firstAttrPos = pos;

  for (int i = 0; riP->attributeNamesV[i] != NULL; i++)
  {
    if (pos > firstAttrPos) buf[pos++] = ',';
    const char* n = ldCompactOrEncode(riP->attributeNamesV[i], forwardCtx, kaP, false);
    int nlen = strlen(n);
    strcpy(buf + pos, n);
    pos += nlen;
  }

  buf[pos] = 0;
  return buf;
}



// buildQueryFormUrl - § 9.2 ops-aware conversion: the CSR supports
// queryEntity but not retrieveEntity, so the by-id retrieve forwards as
// GET /entities?id=<entityId> (+ sysAttrs for the merge + the
// RegistrationInfo's pick narrowing, same as the by-id form). No type=
// — the registration's types are expanded IRIs that need not compact
// for the receiver, and the pinned id alone identifies the entity.
//
static char* buildQueryFormUrl(LdRegCacheItem* csr, LdRegInfo* riP, const char* entityId, bool forceTypeScope)
{
  const char* base    = csr->endpoint;
  const char* path    = "/ngsi-ld/v1/entities?id=";
  const char* qs      = "&sysAttrs=true";
  const char* pickRaw = buildInfoPickParam(csr, riP, &corRest.kalloc, forceTypeScope);

  int baseLen = strlen(base);
  int pathLen = strlen(path);
  int idLen   = strlen(entityId);
  int qsLen   = strlen(qs);
  int pickLen = strlen(pickRaw);
  char* url   = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + qsLen + pickLen + 1);

  char* p = url;
  memcpy(p, base, baseLen);       p += baseLen;
  memcpy(p, path, pathLen);       p += pathLen;
  memcpy(p, entityId, idLen);     p += idLen;
  memcpy(p, qs, qsLen);           p += qsLen;
  memcpy(p, pickRaw, pickLen);    p += pickLen;
  *p = 0;
  return url;
}



// buildQueryBatchForm - § 9.2 ops-aware conversion: queryBatch-only CSR.
// The retrieve forwards as POST /entityOperations/query with a § 5.2.6.5.1
// Query body selecting the one entity id; attribute narrowing rides in
// the body's "attrs" (mirroring the GET form's pick).
//
static void buildQueryBatchForm(LdRegCacheItem* csr, LdRegInfo* riP, const char* entityId,
                                LdDistOpBatchItem* itemP)
{
  const char* path    = "/ngsi-ld/v1/entityOperations/query?sysAttrs=true";
  int   baseLen = strlen(csr->endpoint);
  char* url     = (char*) corAlloc(&corRest.kalloc, baseLen + strlen(path) + 1);
  strcpy(url, csr->endpoint);
  strcpy(url + baseLen, path);

  // Body: {"type":"Query","entities":[{"id":"<entityId>"}]}
  static const char bodyPre[]  = "{\"type\":\"Query\",\"entities\":[{\"id\":\"";
  static const char bodyPost[] = "\"}]}";
  int   idLen = strlen(entityId);
  char* body  = (char*) corAlloc(&corRest.kalloc, sizeof(bodyPre) - 1 + idLen + sizeof(bodyPost));
  char* p     = body;
  memcpy(p, bodyPre, sizeof(bodyPre) - 1);  p += sizeof(bodyPre) - 1;
  memcpy(p, entityId, idLen);               p += idLen;
  memcpy(p, bodyPost, sizeof(bodyPost));    // includes the NUL

  itemP->csr     = csr;
  itemP->url     = url;
  itemP->body    = body;
  itemP->bodyLen = (int) (p - body) + (int) sizeof(bodyPost) - 1;
  itemP->hasVerb = true;
  itemP->verb    = CorVerbPost;
}



// buildForwardUrl - compose retrieveEntity URL for one (csr, riP) pair
//
static char* buildForwardUrl(LdRegCacheItem* csr, LdRegInfo* riP, const char* entityId, bool forceTypeScope)
{
  const char* base = csr->endpoint;
  const char* path = "/ngsi-ld/v1/entities/";

  // URL composition, distop forwarding:
  //   * `?type=` is dropped for ALL modes — type-narrowing the forward is
  //     unsound for multi-typed entities (same id can be Vehicle on one
  //     broker and Habitation on another); the type filter is a LOCAL
  //     concern (applied client-side when building the response / entity
  //     map). The upstream knows only the entity id.
  //   * `&pick=` from the RegistrationInfo is included for ALL modes
  //     (including aux): the registering source advertised a limited
  //     attribute set, so we must not over-query — the upstream knows
  //     nothing about our registration of it.
  //   * `?sysAttrs=true` is required for the timestamp-based merge of
  //     inclusive/redirect, and conservatively kept for exclusive.
  //     Auxiliary doesn't need it internally (gap-fill is structural),
  //     so for aux we pass through the user's own `sysAttrs` flag —
  //     forwarded only if the original GET asked for it.
  bool isAux = (csr->mode == LdRegModeAuxiliary);

  const char* qs       = (isAux && !corNgsild.sysAttrs) ? "" : "?sysAttrs=true";
  const char* pickRaw  = buildInfoPickParam(csr, riP, &corRest.kalloc, forceTypeScope);
  const char* pick     = pickRaw;
  if (qs[0] == '\0' && pickRaw[0] == '&')
  {
    // First param: convert leading "&pick=" to "?pick=" in the mutable
    // buildInfoPickParam buffer. (The empty `""` case returns a literal
    // and is excluded by `pickRaw[0] == '&'`.)
    char* pb = (char*) pickRaw;
    pb[0] = '?';
    pick = pb;
  }

  int baseLen = strlen(base);
  int pathLen = strlen(path);
  int idLen   = strlen(entityId);
  int qsLen   = strlen(qs);
  int pickLen = strlen(pick);
  char* url   = (char*) corAlloc(&corRest.kalloc, baseLen + pathLen + idLen + qsLen + pickLen + 1);

  strcpy(url, base);
  strcpy(url + baseLen, path);
  strcpy(url + baseLen + pathLen, entityId);
  strcpy(url + baseLen + pathLen + idLen, qs);
  strcpy(url + baseLen + pathLen + idLen + qsLen, pick);
  return url;
}



// ensureEntityId - inject id into the upstream tree if pick stripped it.
//
// For retrieveEntity the broker knows the id (it's literally the URL it
// forwarded to) so there is no value in adding `id` to the forward `pick=`
// — re-add it here after the response comes back. `type` is NOT
// reconstructible (entities may carry multiple types and the CSR only
// pins the one used for matching), so it must come back from upstream:
// see buildInfoPickParam, which prepends `type` to the forward pick list
// for the same reason.
//
static void ensureEntityId(CorNode* treeP, const char* entityId)
{
  if (treeP == NULL || treeP->type != CorObject) return;
  if (corTreeLookup(treeP, "id") != NULL)       return;
  corTreeChildAdd(treeP, corTreeString(corRest.kallocP, "id", (char*) entityId));
}



// -----------------------------------------------------------------------------
//
// distributedRetrieveOne - § 10.4.2.4 single-entity distributed assemble
//
// Reads the local copy and merges every type-matched registration's
// contribution per § 8.5.3: exclusive/redirect strip the locally-held
// registered attrs then forward; inclusive merges (newest wins);
// auxiliary fills gaps only. Returns the merged storage-shape entity (in
// the request arena), or NULL when no source has it.
//
// `typeV` (NULL-terminated expanded type IRIs, or NULL) scopes the
// exclusive/redirect/inclusive reg match — only registrations serving the
// type are forwarded to, instead of every registration covering the id.
// Auxiliary is matched by id regardless of type (it only ever fills gaps).
//
// `typeExpr` (the request's ?type, or NULL) narrows the local copy: a local
// entity with none of the requested types contributes nothing (§ 10.4.2.4,
// "where specified type"), as a local query with that type would not see it.
//
// `*matchedP` is set true when at least one registration matched: the
// caller uses it to tell "no distributed handling, fall through to a plain
// local read" (false) from "distributed result is authoritative" (true).
//
// `wholeForward` forces type+scope into each forward pick so the merged
// entity is complete even with no request projection to consult — used by
// the linked-entity assemble, which always wants the whole target.
//
// On an exclusive-source failure the merge aborts: returns NULL with
// *errP populated (status 502). The caller decides whether that is fatal
// (retrieveEntity → 502) or merely a missed link (join → leave unfollowed).
// DistRetrieveErr + this prototype live in getEntity.h.
//
// `rmP` (NULL: none) - the EntityMap of the retrieval (§ 10.4.2.4). A map in use: only the registrations
// its entry for the entity names are asked, each with the map it used (linked maps) in NGSILD-EntityMap.
// Either way the sources that answered with the entity, and the maps they used, are recorded in it.
//
// `skipRegId` (NULL: none) - a registration not to ask: the one whose Context Source notified the entity
// (split entities, postExNotification), which the caller merges itself.
//
CorNode* distributedRetrieveOne(const char* entityId, char** typeV, LdTypeExpr* typeExpr, Tenant* tP,
                               bool wholeForward, bool* matchedP, DistRetrieveErr* errP, RetrieveMap* rmP, const char* skipRegId)
{
  if (matchedP != NULL) *matchedP = false;
  if (errP != NULL) { errP->status = 0; errP->noEndpoint = false; errP->upstreamDetail = NULL; errP->regId = NULL; errP->upstreamCode = 0; errP->storeFailed = false; }
  if (entityId == NULL || tP == NULL)
    return NULL;

  LdRegCacheItem**  exclV  = NULL;
  LdRegCacheItem**  redirV = NULL;
  LdRegCacheItem**  inclV  = NULL;
  LdRegCacheItem**  auxV   = NULL;
  int               exclN  = 0;
  int               redirN = 0;
  int               inclN  = 0;
  int               auxN   = 0;

  if (tP->regCacheP != NULL)
  {
    exclN  = ldRegCacheMatchForRetrieve((LdRegCache*) tP->regCacheP, entityId, typeV, LdRegModeExclusive, &exclV);
    redirN = ldRegCacheMatchForRetrieve((LdRegCache*) tP->regCacheP, entityId, typeV, LdRegModeRedirect,  &redirV);
    inclN  = ldRegCacheMatchForRetrieve((LdRegCache*) tP->regCacheP, entityId, typeV, LdRegModeInclusive, &inclV);
    auxN   = ldRegCacheMatchForRetrieve((LdRegCache*) tP->regCacheP, entityId, NULL,  LdRegModeAuxiliary, &auxV);
  }

  // Loop detection per § 9.7 — our own Via alias already inbound → serve
  // locally, suppress forwards.
  //
  // TS 104-176 § 6.3: where an exclusive or redirect registration holds the data, "508 Loop Detected - if the
  // single registered source and tenant is registered to redirect back on to the Context Broker" (TS 104-175
  // § 9.7). Such a registration matching here, on a request that already went through this broker, is that
  // loop: what the local store does not have is a 508, not a 404 (loopBlocked508, the post-response hook).
  //
  const char* ownAlias = ldCsourceAliasForTenant(tP->name, &corRest.kalloc);
  if (ldDistOpLoopDetected(ownAlias))
  {
    if ((exclN > 0) || (redirN > 0))
      corNgsild.loopBlocked508 = true;

    ldRegCacheMatchRelease(exclV,  exclN);  exclV  = NULL; exclN  = 0;
    ldRegCacheMatchRelease(redirV, redirN); redirV = NULL; redirN = 0;
    ldRegCacheMatchRelease(inclV,  inclN);  inclV  = NULL; inclN  = 0;
    ldRegCacheMatchRelease(auxV,   auxN);   auxV   = NULL; auxN   = 0;
  }

  if (exclN == 0 && redirN == 0 && inclN == 0 && auxN == 0)
    return NULL;   // no distributed handling — *matchedP stays false

  if (matchedP != NULL) *matchedP = true;

  // Local lookup (always — per § 10.4.2.4)
  CorNode* destP = NULL;
  int      r     = db.entityRetrieve(tP, entityId, &destP);

  // The store could not say: the sources' parts alone would pass for the whole entity, and nothing for a 404
  if ((r != DB_OK) && (r != DB_NOT_FOUND))
  {
    ldRegCacheMatchRelease(exclV,  exclN);
    ldRegCacheMatchRelease(redirV, redirN);
    ldRegCacheMatchRelease(inclV,  inclN);
    ldRegCacheMatchRelease(auxV,   auxN);

    if (errP != NULL)
    {
      errP->status      = 500;
      errP->storeFailed = true;
    }

    return NULL;
  }

  // § 5.2.6.4.1: an expired local copy contributes nothing to the merge — the
  // registered sources may still hold the Entity, and expiresAt "only applies
  // to the local storage". Queued for deletion once the response is out.
  if (dbExpiredEntityIs(tP, destP, NULL))
    destP = NULL;

  // § 10.4.2.4: a local copy of another type is not the requested entity - only the sources may contribute
  if ((destP != NULL) && (typeExpr != NULL) && !ldEntityMatchType(corTreeLookup(destP, "type"), typeExpr))
    destP = NULL;

  if (destP != NULL)
    retrieveMapSource(rmP, "@none", NULL);

  int64_t nowNs = nowNanoseconds();

  LdRegCacheItem** groups[]  = { exclV, redirV, inclV, auxV };
  int              counts[]  = { exclN, redirN, inclN, auxN };
  bool             stripG[]  = { true,  true,   false, false };

  // Exclusive endpoint check: fail-fast 502 BEFORE we batch.
  for (int i = 0; i < exclN; i++)
  {
    if (exclV[i]->endpoint == NULL)
    {
      if (errP != NULL) { errP->status = 502; errP->noEndpoint = true; errP->regId = exclV[i]->regId; }
      ldRegCacheMatchRelease(exclV,  exclN);
      ldRegCacheMatchRelease(redirV, redirN);
      ldRegCacheMatchRelease(inclV,  inclN);
      ldRegCacheMatchRelease(auxV,   auxN);
      return NULL;
    }
  }

  int total = 0;
  for (int g = 0; g < 4; g++)
    for (int i = 0; i < counts[g]; i++)
      for (LdRegInfo* riP = groups[g][i]->infoV; riP != NULL; riP = riP->next) total++;

  LdDistOpBatchItem*   items     = (LdDistOpBatchItem*)   corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchItem));
  memset(items, 0, total * sizeof(LdDistOpBatchItem));
  LdDistOpBatchResult* results   = (LdDistOpBatchResult*) corAlloc(&corRest.kalloc, total * sizeof(LdDistOpBatchResult));
  int*                 itemGroup = (int*)                 corAlloc(&corRest.kalloc, total * sizeof(int));
  LdRegInfo**          itemRiP   = (LdRegInfo**)          corAlloc(&corRest.kalloc, total * sizeof(LdRegInfo*));
  int                  itemCount = 0;
  memset(results, 0, total * sizeof(LdDistOpBatchResult));

  for (int g = 0; g < 4; g++)
  {
    for (int i = 0; i < counts[g]; i++)
    {
      LdRegCacheItem* csr = groups[g][i];
      if (csr->endpoint == NULL) continue;
      if (ldDistOpCsrWouldLoop(csr, ownAlias))
      {
        if (g < 2)                                  // exclusive / redirect: the data is out of reach through a loop (TS 104-176 § 6.3.5)
          corNgsild.loopBlocked508 = true;
        continue;
      }
      if ((skipRegId != NULL) && (csr->regId != NULL) && (strcmp(csr->regId, skipRegId) == 0)) continue;

      // § 10.4.2.4: with an EntityMap in use, "only the retrieved Entity Map" says which registrations match
      const char* linkedMapUrl = NULL;

      if ((rmP != NULL) && (rmP->mapP != NULL))
      {
        if ((rmP->entryP == NULL) || (csr->regId == NULL) || (corStringInArray(csr->regId, rmP->entryP->sourceIdV) == false))
          continue;

        const char* linkedMapId = ldEntityMapLinkedMapLookup(rmP->mapP, csr->regId);

        if (linkedMapId != NULL)
        {
          int   size = strlen(linkedMapId) + 32;
          char* url  = (char*) corAlloc(&corRest.kalloc, size);

          snprintf(url, size, "/ngsi-ld/v1/entityMaps/%s", linkedMapId);
          linkedMapUrl = url;
        }
      }

      bool canRetrieve = ldRegOpSupported(csr, LdOpRetrieveEntity);
      bool canQE       = ldRegOpSupported(csr, LdOpQueryEntities);
      bool canQB       = ldRegOpSupported(csr, LdOpBatchQuery);
      if (!canRetrieve && !canQE && !canQB) continue;

      for (LdRegInfo* riP = csr->infoV; riP != NULL; riP = riP->next)
      {
        if (!infoEntryMatchesEntity(riP, entityId)) continue;

        if (canRetrieve)
        {
          items[itemCount].csr     = csr;
          items[itemCount].url     = buildForwardUrl(csr, riP, entityId, wholeForward);
          items[itemCount].body    = NULL;
          items[itemCount].bodyLen = 0;
        }
        else if (canQE)
        {
          items[itemCount].csr     = csr;
          items[itemCount].url     = buildQueryFormUrl(csr, riP, entityId, wholeForward);
          items[itemCount].body    = NULL;
          items[itemCount].bodyLen = 0;
        }
        else
          buildQueryBatchForm(csr, riP, entityId, &items[itemCount]);

        items[itemCount].entityMap = linkedMapUrl;
        itemGroup[itemCount]     = g;
        itemRiP[itemCount]       = riP;
        itemCount++;
      }
    }
  }

  if (itemCount > 0)
  {
    ldDistOpSendMulti(items, itemCount, CorVerbGet, ownAlias, results);

    // Pass 1 — § 9.3.3 local-strip for excl/redir BEFORE any merge.
    for (int i = 0; i < itemCount; i++)
    {
      if (stripG[itemGroup[i]] && destP != NULL)
        stripInfoAttrsFromLocal(destP, itemRiP[i]);
    }

    // Pass 2 — merge the upstream results.
    for (int i = 0; i < itemCount; i++)
    {
      int g      = itemGroup[i];
      int upCode = results[i].statusCode;

      // § 6.3.5: a single registered source holding ALL of the data — an
      // exclusive registration (always authoritative), or a redirect that is
      // the SOLE matching source with no local data — carries the single-source
      // error contract (508/504/404/502). A redirect among several sources, or
      // any inclusive/auxiliary source, is best-effort and its failures are
      // tolerated (merged as a gap).
      bool singleSource = (g == 0) || ((g == 1) && (itemCount == 1) && (destP == NULL));

      if (upCode == 404 && singleSource) continue;  // 404 = no data → final 404 (not abnormal)

      // The single source found the loop (508): so did this request - the final 404 is a 508, as there (TS 104-176 § 6.3.5)
      if ((upCode == 508) && singleSource)
      {
        corNgsild.loopBlocked508 = true;
        continue;
      }
      if (upCode < 200 || upCode >= 300)
      {
        if (singleSource)
        {
          // Non-404 failure of the single source → abort. A broker-side timeout
          // (fails to respond in time) is 504 Gateway Timeout; any other reason
          // (connection refused, upstream error status, …) is 502 Bad Gateway.
          if (errP != NULL)
          {
            errP->status         = results[i].timedOut ? 504 : 502;
            errP->upstreamDetail = results[i].errorDetail;
            errP->regId          = (items[i].csr != NULL) ? items[i].csr->regId : NULL;
            errP->upstreamCode   = upCode;
          }
          ldRegCacheMatchRelease(exclV,  exclN);
          ldRegCacheMatchRelease(redirV, redirN);
          ldRegCacheMatchRelease(inclV,  inclN);
          ldRegCacheMatchRelease(auxV,   auxN);
          return NULL;
        }
        continue;  // multi-source redir / incl / aux: tolerate failures
      }

      CorNode* upP = results[i].responseTree;
      if (upP == NULL) continue;

      if (upP->type == CorArray)
      {
        upP = upP->value.head;
        if (upP == NULL) continue;
        upP->next = NULL;
      }

      if (upP->type != CorObject)                     // no Entity: the source brought nothing
        continue;

      if (items[i].csr != NULL)
        retrieveMapSource(rmP, items[i].csr->regId, results[i].entityMap);

      CorLdContext* respCtxP = (results[i].responseContextUrl != NULL)
                              ? corLdContextFromUrl(results[i].responseContextUrl, &corRest.kalloc) : NULL;
      if (respCtxP == NULL)
        respCtxP = (results[i].requestContextP != NULL) ? results[i].requestContextP : corLdCoreContext();  // no context of its own: the one it was asked in
      corLdExpandTree(upP, respCtxP, &corRest.kalloc);
      ldStripAtContext(upP);
      apiAttrToStorageWrap(upP, corRest.kallocP);
      ldExpiresAtPropagate(upP, corRest.kallocP);
      ensureEntityId(upP, entityId);

      if (destP == NULL)
        destP = upP;
      else if (g == 3)
        mergeAuxiliaryInto(destP, upP);
      else
        ldDistMergeSourceInto(destP, upP, nowNs, corRest.kallocP, false);
    }

    // § 6.3.5 — a best-effort source (inclusive, auxiliary, or a redirect among
    // several) that behaved abnormally (an HTTP error status, a timeout/no-
    // response, or an invalid payload) is tolerated (its data is simply absent
    // from the assembled entity), but the abnormal behaviour must be signalled
    // with an NGSILD-Warning (299/199/111). Single-source (exclusive, or a lone
    // redirect) errors abort into a 504/502 above and never reach here.
    char* warn = ldDistOpWarnings(items, results, itemCount);
    if (warn != NULL)
      corRestOutHeaderAdd("NGSILD-Warning", warn);
  }

  ldRegCacheMatchRelease(exclV,  exclN);
  ldRegCacheMatchRelease(redirV, redirN);
  ldRegCacheMatchRelease(inclV,  inclN);
  ldRegCacheMatchRelease(auxV,   auxN);

  return destP;
}



// -----------------------------------------------------------------------------
//
// geoJsonGeomProtectSetup - see getEntities.c. For a geo+json response, mark
// the selected geometry GeoProperty (expanded IRI) so the pick/omit/attrs
// projection keeps it (ldToGeoJson needs it for "geometry", § 5.3.3.2);
// geoJsonGeomForced records whether the user's projection would have dropped
// it, so ldToGeoJson prunes it from "properties".
//
static void geoJsonGeomProtectSetup(void)
{
  if (corAcceptParse(corRest.in.accept) != CorMimeGeoJson)
    return;

  CorLdContext* ctxP   = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*  gmName = (corNgsild.geometryProperty != NULL) ? corNgsild.geometryProperty : "location";
  char*        gmIri  = corLdExpand(ctxP, gmName, &corRest.kalloc, NULL, NULL);
  if (gmIri == NULL)
    gmIri = (char*) gmName;

  corNgsild.geometryPropertyExpanded = gmIri;

  bool wanted = true;
  if (corNgsild.pickV != NULL)
  {
    wanted = false;
    for (int i = 0; corNgsild.pickV[i] != NULL; i++)
      if (strcmp(corNgsild.pickV[i], gmIri) == 0) { wanted = true; break; }
  }
  else if (corNgsild.omitV != NULL)
  {
    for (int i = 0; corNgsild.omitV[i] != NULL; i++)
      if (strcmp(corNgsild.omitV[i], gmIri) == 0) { wanted = false; break; }
  }
  else if (corNgsild.attrsV != NULL)
  {
    wanted = false;
    for (int i = 0; corNgsild.attrsV[i] != NULL; i++)
      if (strcmp(corNgsild.attrsV[i], gmIri) == 0) { wanted = true; break; }
  }

  corNgsild.geoJsonGeomForced = !wanted;
}



// -----------------------------------------------------------------------------
//
// entityRetrieve - the entity, local and from the registrations (§ 10.4.2.4) - those the EntityMap in use
// names, when one is (rmP)
//
static bool entityRetrieve(const char* entityId, RetrieveMap* rmP)
{
  // § 7.3.2 / TS 104-176 § 7.3.3.1 — cross-parameter projection validation
  // (pick ∩ omit, pick + attrs, omit + attrs, etc).
  if (ldParamsValidate())
    return true;

  // geo+json: protect the geometry GeoProperty through the member projection.
  geoJsonGeomProtectSetup();

  //
  // TS 104-176 § 6.4.9 / § 7.9.2 — snapshot-aware read. NGSILD-Snapshot header
  // forces local-only reads from the named snapshot's frozen store.
  // Distop dispatch is bypassed entirely.
  //
  {
    bool seen = false;
    LdSnapshotCacheItem* snapItem = ldSnapshotItemFromHeader(&seen);
    if (seen)
    {
      if (snapItem == NULL) return true;            // 404 raised by helper

      if ((rmP->make == true) || (rmP->mapP != NULL))
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "EntityMap with a Snapshot",
                "an EntityMap is not used with NGSILD-Snapshot - a Snapshot is a frozen set of its own");
        return true;
      }

      return snapshotGetEntity(snapItem, entityId);
    }
  }

#if COR_FEATURE_AUTH
  //
  // The stored entity's types - before anything is forwarded (a Snapshot read, above, is decided on the
  // snapshot's entity)
  //
  if (authEntityStoredCheck(entityId) == false)
    return true;
#endif

  //
  // DistOps dispatch (§ 10.4.2.4): always attempt local AND forward to
  // any matching registrations. Processing order per § 9.3.4:
  //   1. Exclusive: strip local registered attrs, forward (single source)
  //   2. Redirect:  strip local registered attrs, forward each, merge
  //                 (multiple redirects may coexist, unlike exclusive)
  //   3. Inclusive:  forward each, merge per § 8.5.3
  //   4. Auxiliary:  forward each, fill gaps only (never overrides)
  // ?local=true (§ 8.6) bypasses the dispatcher entirely.
  //
  if (corNgsild.local == false)
  {
    Tenant*          tP      = (Tenant*) corNgsild.tenantP;
    bool             matched = false;
    DistRetrieveErr  err     = {0};

    // Request-driven retrieve: scope the reg match by the request's type
    // (NULL = no type filter), and let buildInfoPickParam honour the
    // request projection for the forward pick (wholeForward = false).
    CorNode*         destP   = distributedRetrieveOne(entityId, corNgsild.typeV, corNgsild.typeExpr, tP, false, &matched, &err, rmP, NULL);

    if (matched)
    {
      if (err.storeFailed)
      {
        ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving entity '%s'", entityId);
        return true;
      }
      if (err.noEndpoint)
      {
        ldError(502, LD_ERROR_INTERNAL_ERROR, "Registration has no endpoint",
                "exclusive registration '%s' has no endpoint", err.regId);
        return true;
      }
      if (err.status != 0)
      {
        // Single-source forward failed — § 6.3.5: 504 Gateway Timeout when the
        // source failed to respond in time, else 502 Bad Gateway. The
        // registrationId / upstream status ride along as structured
        // ProblemDetails members (RFC 9457 §3.2).
        const char* title = (err.status == 504) ? "Forward timed out" : "Forward failed";
        if (err.upstreamDetail)
          ldError(err.status, LD_ERROR_INTERNAL_ERROR, title, "forwarded request failed: %s", err.upstreamDetail);
        else
          ldError(err.status, LD_ERROR_INTERNAL_ERROR, title, "forwarded request failed (status %d)", err.upstreamCode);
        ldErrorExtraString("registrationId", err.regId);
        if (err.upstreamCode > 0)
          ldErrorExtraInt("statusCode", err.upstreamCode);
        return true;
      }

      // § 10.4.2.4: the assembled entity must carry a requested type - an auxiliary source is matched by id only
      if ((destP == NULL) || ((corNgsild.typeExpr != NULL) && !ldEntityMatchType(corTreeLookup(destP, "type"), corNgsild.typeExpr)))
      {
        ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found",
                "entity '%s' not found", entityId);
        return true;
      }

      if (corNgsild.pickV != NULL || corNgsild.omitV != NULL)
        ldPickOmit(destP, corNgsild.pickV, corNgsild.omitV);
      else if (corNgsild.attrsV != NULL)
        ldAttrsFilter(destP, corNgsild.attrsV);
      corRest.out.responseTree = destP;
      return true;
    }
  }

  CorNode* entityP = NULL;
  int     r       = timepointEntityRetrieve((Tenant*) corNgsild.tenantP, entityId, &entityP);   // the store's - or the history's at timeAt

  // § 5.2.6.4.1: a transient Entity past its expiresAt is invalid — answered as if
  // it were not there, and queued for deletion once the response is out.
  if ((r == DB_OK) && dbExpiredEntityIs((Tenant*) corNgsild.tenantP, entityP, NULL))
    r = DB_NOT_FOUND;

  if (r == DB_NOT_FOUND)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  if (r != DB_OK)
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "database error retrieving entity '%s'", entityId);
    return true;
  }

  // § 10.4.2.4: the entity is found only "where specified type" matches - a ?type that names none of its types
  // is a not-found, like an unknown id
  if ((corNgsild.typeExpr != NULL) && !ldEntityMatchType(corTreeLookup(entityP, "type"), corNgsild.typeExpr))
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", entityId);
    return true;
  }

  retrieveMapSource(rmP, "@none", NULL);

  // Apply pick/omit attribute projection (or the legacy attrs alias).
  // Each path then enforces its own 404-on-empty rule:
  //
  //   pick / omit (§ 10.4.2.4): "If the resulting Entity contains no
  //     members, the operation shall return ResourceNotFound." Members
  //     are id / type / optional scope / expiresAt / user attributes.
  //     @context is a JSON-LD expansion aux (not a member). createdAt /
  //     modifiedAt are SystemAttributes — included only when
  //     ?sysAttrs=true, so without that flag they'd be stripped before
  //     render and don't count. expiresAt is set by the user and always
  //     rendered: it counts.
  //
  //   attrs (TS 104-176 § 7.2.3.1 / § 7.3.3): the deprecated alias is "show only
  //     the listed attributes AND only on entities that have at least
  //     one of them". For single-entity retrieve, none-matching → 404.
  //     Entity members (id / type / scope) are preserved by the filter
  //     but don't count toward the "at least one matching attribute"
  //     test — only user attributes do.
  //
  // ETSI 018_03_02 / 018_19_*.
  if (corNgsild.pickV != NULL || corNgsild.omitV != NULL)
  {
    ldPickOmit(entityP, corNgsild.pickV, corNgsild.omitV);

    bool hasMembers = false;
    for (CorNode* c = entityP->value.head; c != NULL; c = c->next)
    {
      if (c->name == NULL)                          continue;
      if (strcmp(c->name, "@context")        == 0)  continue;
      if (!corNgsild.sysAttrs &&
          (ldTermId(c) == CorTermCreatedAt ||
           ldTermId(c) == CorTermModifiedAt))
        continue;
      hasMembers = true;
      break;
    }
    if (!hasMembers)
    {
      // § 10.4.2 + § 7.3.2: spec text doesn't explicitly say what to
      // return when pick/omit reduce an entity to no members. ETSI's
      // official test 018_19_01/02 (since v1.8.1) expects
      // ResourceNotFound — the test reads "no projectable members"
      // as equivalent to "endpoint doesn't know about this entity
      // (with this projection)". We defer to that interpretation.
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Nothing left to return",
              "entity '%s' has no members after pick/omit projection", entityId);
      return true;
    }
  }
  else if (corNgsild.attrsV != NULL)
  {
    //
    // A projection only: the entity ID selects the entity - an existing entity with none of the attributes is
    // 200, { id, type } (KZ 2026-11-27; ts-104-175!42 7.3.3, 10.4.2; ts-104-176!20 7.3.3.1)
    //
    ldAttrsFilter(entityP, corNgsild.attrsV);
  }

#if COR_FEATURE_SERVICE_EXECUTION
  seEntityServicesAdd(entityP);                       // ?includeServices=true - its services, as ServiceDescription attributes
#endif

  // § 7.7 — linked-entity expansion. join=flat returns an array
  // (primary + targets); join=inline nests targets as `entity` sub-
  // attributes on the originating Relationship. @none and absent
  // leave the response as the single entity.
#if COR_FEATURE_AUTH
  authEntityAttrsFilter(entityP);                     // the attributes no policy allows, left out (the entity itself was asked about at the start)
#endif
  if (corNgsild.join != NULL)
  {
    int level = (corNgsild.joinLevel > 0) ? corNgsild.joinLevel : 1;
    if (strcmp(corNgsild.join, "flat") == 0)
    {
      CorNode* flatP = ldLinkedEntitiesFlat(entityP, level, (Tenant*) corNgsild.tenantP);

#if COR_FEATURE_AUTH
      //
      // The linked entities, each asked about as a query's are (the primary was, at the start)
      //
      if (authEntityArrayFilter(flatP) == false)
        return true;
#endif
      //
      // TS 104 175 § 7.7.3: a flat retrieval "shall always consist of an array of Entities" - also when no
      // linked entity is found and the array holds only the primary
      //
      corRest.out.responseTree = flatP;
      return true;
    }
    if (strcmp(corNgsild.join, "inline") == 0)
    {
#if COR_FEATURE_AUTH
      if (authEntityWanted() == true)                // its nested entities are not asked about one by one
      {
        authEntityDeny("join=inline is not decided entity by entity - use join=flat");
        return true;
      }
#endif
      corRest.out.responseTree = ldLinkedEntitiesInline(entityP, level, (Tenant*) corNgsild.tenantP);
      return true;
    }
  }

  corRest.out.responseTree = entityP;
  return true;
}



// -----------------------------------------------------------------------------
//
// getEntity - GET /entities/{entityId} (TS 104-175 § 10.4.2), with its EntityMap (RetrieveMap)
//
bool getEntity(void)
{
  const char* entityId = corRest.in.wildcard[0];
  RetrieveMap rm;

  retrieveMapOpen(&rm, entityId);
  entityRetrieve(entityId, &rm);

  if (corRest.out.problemType == NULL)
    retrieveMapClose(&rm, entityId);

  return true;
}
