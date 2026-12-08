//
// FILE            getCsourceRegistrations.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /ngsi-ld/v1/csourceRegistrations  (NGSI-LD § 5.10.2 / § 6.8.3.2)
//
// § 5.10.2 Query Context Source Registrations — the Discovery endpoint.
//
// Matching runs against each CSR's pre-parsed `information[]` entries
// (§ 5.12). Supported filters: type, id, idPattern, and the attribute-
// name list via EITHER `pick` (current) OR `attrs` (deprecated per
// § 6.8.3.2 Table 6.8.3.2-1). Supplying both is rejected with 400.
//
// Implemented filters:
//   - type / id / idPattern        : EntityInfo matching (§ 5.12)
//   - pick (or deprecated attrs)   : at least one Property/Relationship in
//                                    RegistrationInfo matches
//   - q                            : matches CSR's own user-Properties
//                                    (organization, tier, etc. — same as csf)
//   - csf                          : alias of q above (§ 5.10.2.4)
//   - scopeQ                       : matches CSR's scope (§ 5.10.2.4)
//   - omit                         : strip listed members from the response
//   - lang                         : language reduction on response
//   - geometryProperty             : passthrough for Accept: geo+json renderer
//   - limit / offset / count       : pagination (§ 5.5.9)
//
// Deferred (501): geoQ quadruple (georel/geometry/coordinates/geoproperty)
//                 and the temporal query (timerel/timeAt/endTimeAt/
//                 timeproperty). geoQ needs GEOS-aware matching against
//                 the CSR's location/observationSpace/operationSpace and
//                 temporal needs observationInterval/managementInterval
//                 matching — both are non-trivial slices.
//
// Response: 200 OK + JSON-LD array of CSourceRegistration (§ 5.10.2.5).
//
#include <stddef.h>                                  // NULL
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // free
#include <string.h>                                  // strcmp

#include <regex.h>                                   // regcomp, regfree

#include "corAlloc/corAlloc.h"                       // corAlloc

#include "corTree/CorNode.h"                         // CorNode
#include "corTree/corTreeBuilder.h"                  // corTreeArray, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeClone.h"                    // corTreeClone
#include "corTree/corTreeLookup.h"                   // corTreeLookup

#include "corRest/CorRestState.h"                      // corRest
#include "corNgsild/corNgsild.h"                       // ldError, LD_ERROR_*, corNgsild, ldContextResolve
#include "corNgsild/ldCheckDateTime.h"                // ldIsoToNanoseconds
#include "corNgsild/LdRegCache.h"                     // LdRegCache, LdRegCacheItem
#include "corNgsild/ldRegCache.h"                     // ldRegCacheMatchForDiscovery
#include "corNgsild/ldEntityMatch.h"                  // ldEntityMatchQ, ldEntityMatchScope
#include "corNgsild/ldPickOmit.h"                     // ldPickOmit
#include "corNgsild/ldLangReduce.h"                   // ldLangReduce
#include "corNgsild/ldStripSysAttrs.h"                // ldStripSysAttrs
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampsToIso
#include "corNgsild/ldPagination.h"                   // ldPaginationLinkHeader
#include "corNgsild/LdNormalizeInput.h"               // ldWrapAsGeoProperty
#include "corNgsild/ldGeopropertyAny.h"                // ldGeopropertyAny
#include "corRest/corRestOutHeader.h"                  // corRestOutHeaderAdd

#include "db/DbDriver.h"                             // db, DB_OK
#include "db/Tenant.h"                               // Tenant

#include "serviceRoutines/getCsourceRegistrations.h" // Own interface



static bool paramSupported(const char* key)
{
  if (key == NULL)                              return true;
  if (strcmp(key, "limit")            == 0)     return true;
  if (strcmp(key, "offset")           == 0)     return true;
  if (strcmp(key, "count")            == 0)     return true;
  if (strcmp(key, "type")             == 0)     return true;
  if (strcmp(key, "id")               == 0)     return true;
  if (strcmp(key, "idPattern")        == 0)     return true;
  if (strcmp(key, "pick")             == 0)     return true;
  if (strcmp(key, "attrs")            == 0)     return true;
  if (strcmp(key, "omit")             == 0)     return true;
  if (strcmp(key, "q")                == 0)     return true;
  if (strcmp(key, "csf")              == 0)     return true;   // alias of q for CSR discovery
  if (strcmp(key, "scopeQ")           == 0)     return true;
  if (strcmp(key, "lang")             == 0)     return true;
  if (strcmp(key, "geometryProperty") == 0)     return true;   // only meaningful with Accept: geo+json
  if (strcmp(key, "georel")           == 0)     return true;   // geoQ quadruple — § 5.10.2.4
  if (strcmp(key, "geometry")         == 0)     return true;
  if (strcmp(key, "coordinates")      == 0)     return true;
  if (strcmp(key, "geoproperty")      == 0)     return true;
  if (strcmp(key, "timerel")          == 0)     return true;   // temporal query — § 5.10.2.4
  if (strcmp(key, "timeAt")           == 0)     return true;
  if (strcmp(key, "endTimeAt")        == 0)     return true;
  if (strcmp(key, "timeproperty")     == 0)     return true;
  if (strcmp(key, "options")          == 0)     return true;   // § 6.4.5 — options=sysAttrs
  if (strcmp(key, "sysAttrs")         == 0)     return true;   // § 6.4.5 — successor of options=sysAttrs
  return false;
}



// -----------------------------------------------------------------------------
//
// intervalNs - extract startAtNs / endAtNs from a CSR's TimeInterval object.
// Returns true if startAt is present (valid interval).
//
// CSRs store the interval as { startAt: <DateTime>, endAt: <DateTime>? }
// where endAt is optional ("interval still open"). Accept both CorString
// (raw ISO) and CorInt (epoch-ns) shapes.
//
static bool intervalNs(CorNode* intervalP, uint64_t* startNsP, uint64_t* endNsP)
{
  *startNsP = 0;
  *endNsP   = 0;

  if (intervalP == NULL || intervalP->type != CorObject)
    return false;

  CorNode* startP = corTreeLookup(intervalP, "startAt");
  if (startP == NULL)
    return false;

  if      (startP->type == CorString) *startNsP = ldIsoToNanoseconds(startP->value.s);
  else if (startP->type == CorInt)   *startNsP = (uint64_t) startP->value.i;
  else                               return false;

  CorNode* endP = corTreeLookup(intervalP, "endAt");
  if (endP != NULL)
  {
    if      (endP->type == CorString) *endNsP = ldIsoToNanoseconds(endP->value.s);
    else if (endP->type == CorInt)   *endNsP = (uint64_t) endP->value.i;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// csrTemporalMatch - match the request's temporal query against a CSR
// per § 5.10.2.4.
//
// timeproperty selects the relevant interval:
//   observedAt (or default) → observationInterval
//   createdAt/modifiedAt/deletedAt → managementInterval
//
// If the relevant interval is not present, no match.
//
// Match semantics (§ 5.10.2.4):
//   - "before" / "after": timeAt is contained in or is an endpoint of the interval
//   - "between": [timeAt, endTimeAt] overlaps with [startAt, endAt]
//
// `endNs == 0` means the interval is still open (no endAt). Treated as
// "now or later" for overlap math: timeAt point matches if startNs ≤ timeAt;
// "between" overlaps as long as endTimeAt ≥ startNs.
//
static bool csrTemporalMatch(CorNode* regTree)
{
  const char* tp = corNgsild.timeproperty;
  bool isManagement = (tp != NULL && (strcmp(tp, "createdAt")  == 0 ||
                                       strcmp(tp, "modifiedAt") == 0 ||
                                       strcmp(tp, "deletedAt")  == 0));

  // The cache holds the @context-expanded tree. Look up both the short
  // name and the v1.9 expanded IRI for robustness.
  const char* shortName    = isManagement ? "managementInterval" : "observationInterval";
  const char* expandedName = isManagement ? "https://uri.etsi.org/ngsi-ld/managementInterval"
                                          : "https://uri.etsi.org/ngsi-ld/observationInterval";
  CorNode* intervalP = corTreeLookup(regTree, shortName);
  if (intervalP == NULL)
    intervalP = corTreeLookup(regTree, expandedName);

  uint64_t startNs = 0, endNs = 0;
  if (!intervalNs(intervalP, &startNs, &endNs))
    return false;  // CSR has no relevant interval — no match per spec

  // § 5.10.2.4: match the CSR's interval against the query's time range. The natural reading (and what ETSI 037_09_01..04
  // fixtures assert) is interval-overlap, not "timeAt contained in interval":
  //   before timeAt        → CSR has data observed before timeAt → interval.start ≤ timeAt
  //   after  timeAt        → CSR has data observed after  timeAt → interval.end   ≥ timeAt (or open-ended)
  //   between qStart qEnd  → CSR's interval overlaps with [qStart, qEnd]
  //
  if (strcmp(corNgsild.timerel, "between") == 0)
  {
    uint64_t qStart = corNgsild.timeAtNs;
    uint64_t qEnd   = corNgsild.endTimeAtNs;
    // Overlap: interval [startNs, endNs|∞] intersects [qStart, qEnd].
    if (endNs == 0)
      return startNs <= qEnd;
    return (startNs <= qEnd) && (endNs >= qStart);
  }

  uint64_t qAt = corNgsild.timeAtNs;
  if (strcmp(corNgsild.timerel, "before") == 0)
    return startNs <= qAt;
  // after
  if (endNs == 0) return true;       // open-ended interval extends to +∞
  return endNs >= qAt;
}



bool getCsourceRegistrations(void)
{
  bool hasAttrs = (corNgsild.attrsV != NULL && corNgsild.attrsV[0] != NULL);
  bool hasPick  = (corNgsild.pickV  != NULL && corNgsild.pickV[0]  != NULL);
  bool hasQ     = (corNgsild.q      != NULL && corNgsild.q[0]      != 0);
  bool hasCsf   = (corNgsild.csf    != NULL && corNgsild.csf[0]    != 0);

  // § 6.8.3.2 Table 6.8.3.2-1: `attrs` is a deprecated synonym for
  // `pick + q`. Accept either, but never both at once.
  if (hasAttrs && hasPick)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Conflicting Query",
            "'attrs' and 'pick' are mutually exclusive ('attrs' is deprecated; use 'pick')");
    return true;
  }

  // Filter whitelist. 501 anything we haven't implemented.
  for (int i = 0; i < corRest.in.uriParamCount; i++)
  {
    const char* key = corRest.in.uriParamV[i].key;
    if (paramSupported(key) == false)
    {
      ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Filter not supported",
              "Context Source Registration discovery filter '%s' is not implemented; supported: type, id, idPattern, pick, omit, attrs (deprecated), q, csf, scopeQ, lang, geometryProperty, limit, offset, count",
              key);
      return true;
    }
  }

  // § 5.10.2.4: at least one of type / attrs / pick / q / geoQ. id and
  // idPattern are also accepted — they bound the candidate set at least
  // as tightly as type (id is an explicit URI list, idPattern is a regex
  // applied to EntityInfo.id) and ETSI 037_10_01 exercises ?id=A,B alone.
  bool hasType = (corNgsild.typeV != NULL && corNgsild.typeV[0] != NULL);
  bool hasId   = (corNgsild.idV != NULL && corNgsild.idV[0] != NULL);
  bool hasIdPattern = (corNgsild.idPattern != NULL && corNgsild.idPattern[0] != 0);
  bool hasGeo       = (corNgsild.georel != NULL && corNgsild.georel[0] != 0);
  if (!hasType && !hasAttrs && !hasPick && !hasQ && !hasCsf && !hasId && !hasIdPattern && !hasGeo)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Too Wide Query",
            "at least one of 'type', 'attrs', 'pick', 'q', 'csf', 'id', 'idPattern' or the geo-query quadruple is required");
    return true;
  }

  // Note: § 5.10.2 filters on the CSR's own user-Properties (organization,
  // tier, etc.), not on target entities. ldEntityMatchQ walks the NGSI-LD
  // Property shape { "type": "Property", "value": X } regardless of the
  // host object, so CSRs with user-Properties work out of the box.
  // corNgsild.qExpr is already parsed (with attrs expanded via the request
  // @context) by ldUrlParams at pre-service time — just reuse it.
  //
  // On THIS route q and csf address the same thing (the registrations), so
  // both are honoured, conjunctively. Everywhere else csf selects the CSRs
  // to consult while q filters the Entities they return.
  LdQNode* regFilterV[2] = { hasQ   ? corNgsild.qExpr   : NULL,
                             hasCsf ? corNgsild.csfExpr : NULL };

  Tenant*     tenantP = (Tenant*) corNgsild.tenantP;
  LdRegCache* cacheP  = (LdRegCache*) tenantP->regCacheP;

  CorNode* arrayP = corTreeArray(corRest.kallocP, NULL);

  if (cacheP != NULL)
  {
    char** entityIdFilter = (corNgsild.idV != NULL && corNgsild.idV[0] != NULL)
                            ? corNgsild.idV : NULL;

    // attrs wins when supplied (deprecated but honoured); otherwise pick.
    char** attrsFilter = hasAttrs ? corNgsild.attrsV : (hasPick ? corNgsild.pickV : NULL);

    LdRegCacheItem** matchV = NULL;
    int matchN = ldRegCacheMatchForDiscovery(cacheP, corNgsild.typeV,
                                              entityIdFilter, corNgsild.idPattern,
                                              attrsFilter, &matchV);

    // Post-filters compact matchV in-place. Order: q (CSR user-Properties)
    // then scopeQ (CSR's scope field). § 5.10.2.4 lists them as separate
    // conjunctive conditions on the regs.
    //
    // Every match comes PINNED (ldRegCacheMatchForDiscovery): a registration a filter drops is
    // unpinned on the spot, and the release at the end takes the passN that are left - so each
    // pin is taken back exactly once.
    int passN = matchN;

    for (int f = 0; f < 2; f++)
    {
      if (regFilterV[f] == NULL) continue;

      int n = 0;
      for (int i = 0; i < passN; i++)
      {
        if (matchV[i]->regTree != NULL && ldEntityMatchQ(matchV[i]->regTree, regFilterV[f]))
          matchV[n++] = matchV[i];
        else
          ldRegCacheItemUnpin(matchV[i]);
      }
      passN = n;
    }

    if (corNgsild.scopeExpr != NULL)
    {
      int n = 0;
      for (int i = 0; i < passN; i++)
      {
        CorNode* scopeP = (matchV[i]->regTree != NULL) ? corTreeLookup(matchV[i]->regTree, "scope") : NULL;
        if (ldEntityMatchScope(scopeP, corNgsild.scopeExpr))
          matchV[n++] = matchV[i];
        else
          ldRegCacheItemUnpin(matchV[i]);
      }
      passN = n;
    }

    // § 5.10.2.4 temporal query:
    //   - When timerel is absent: only CSRs WITHOUT intervals (latest-info
    //     sources) are kept.
    //   - When timerel is present: only CSRs WITH the relevant interval
    //     (per timeproperty) AND that satisfy the temporal predicate.
    {
      int n = 0;
      for (int i = 0; i < passN; i++)
      {
        CorNode* tree = matchV[i]->regTree;
        if (tree == NULL)
        {
          ldRegCacheItemUnpin(matchV[i]);
          continue;
        }

        bool hasObs  = (corTreeLookup(tree, "observationInterval") != NULL ||
                        corTreeLookup(tree, "https://uri.etsi.org/ngsi-ld/observationInterval") != NULL);
        bool hasMgmt = (corTreeLookup(tree, "managementInterval") != NULL ||
                        corTreeLookup(tree, "https://uri.etsi.org/ngsi-ld/managementInterval") != NULL);

        if (corNgsild.timerel == NULL)
        {
          // No temporal query → keep only "latest-info" CSRs (no intervals).
          if (!hasObs && !hasMgmt)
            matchV[n++] = matchV[i];
          else
            ldRegCacheItemUnpin(matchV[i]);
        }
        else
        {
          // Temporal query present → keep only CSRs with the relevant
          // interval AND that match the predicate.
          if (csrTemporalMatch(tree))
            matchV[n++] = matchV[i];
          else
            ldRegCacheItemUnpin(matchV[i]);
        }
      }
      passN = n;
    }

    //
    // § 5.10.2.4 geoQ: filter on the CSR's geo-coverage field
    // (location / observationSpace / operationSpace) selected by the request's
    // geoproperty (default: location).
    //
    // EXACT, not the dispatch filter. This request asks about the registrations
    // themselves, so the georel means what it says. The dispatch filter answers
    // a different question - "could anything behind this CSR match?" - by
    // collapsing the topological relations to overlap, and using it here made
    // `georel=disjoint` return the registrations that INTERSECT the reference:
    // the exact opposite set. Two CSRs, Madrid and Sydney, reference polygon
    // over Iberia, and disjoint answered Madrid.
    //
    if (corNgsild.geoRel != NULL && db.csrGeoMatchExactFunc != NULL)
    {
      const char* prop = corNgsild.geoproperty;
      bool isObs = (prop != NULL) && (strcmp(prop, "observationSpace") == 0 ||
                                      strcmp(prop, "https://uri.etsi.org/ngsi-ld/observationSpace") == 0);
      bool isOp  = (prop != NULL) && (strcmp(prop, "operationSpace") == 0 ||
                                      strcmp(prop, "https://uri.etsi.org/ngsi-ld/operationSpace") == 0);

      bool any = ldGeopropertyAny(prop);   // geoproperty=*: location, observationSpace or operationSpace

      int n = 0;
      for (int i = 0; i < passN; i++)
      {
        CorNode* csrGeoP = isObs ? matchV[i]->observationSpaceP
                          : isOp ? matchV[i]->operationSpaceP
                          : matchV[i]->locationP;
        bool     match   = db.csrGeoMatchExactFunc(csrGeoP, corNgsild.geoRel, corNgsild.geometry, corNgsild.coordinates);

        if ((any == true) && (match == false))
          match = ((matchV[i]->observationSpaceP != NULL) && db.csrGeoMatchExactFunc(matchV[i]->observationSpaceP, corNgsild.geoRel, corNgsild.geometry, corNgsild.coordinates)) ||
                  ((matchV[i]->operationSpaceP   != NULL) && db.csrGeoMatchExactFunc(matchV[i]->operationSpaceP,   corNgsild.geoRel, corNgsild.geometry, corNgsild.coordinates));

        if (match)
          matchV[n++] = matchV[i];
        else
          ldRegCacheItemUnpin(matchV[i]);
      }
      passN = n;
    }

    int skip  = (corNgsild.offset > 0) ? corNgsild.offset : 0;
    int limit = (corNgsild.limit  > 0) ? corNgsild.limit  : passN;

    // § 5.10.2.5 — return filtered RegistrationInfo. Compile the request
    // idPattern once for reuse across all matching items.
    regex_t  idRegex;
    bool     haveIdRegex = false;
    if (corNgsild.idPattern != NULL && corNgsild.idPattern[0] != 0)
    {
      if (regcomp(&idRegex, corNgsild.idPattern, REG_EXTENDED | REG_NOSUB) == 0)
        haveIdRegex = true;
    }

    char** attrsFilterRsp = hasAttrs ? corNgsild.attrsV : (hasPick ? corNgsild.pickV : NULL);
    char** idFilterV      = (corNgsild.idV != NULL && corNgsild.idV[0] != NULL)
                            ? corNgsild.idV : NULL;

    for (int i = skip; i < passN && (i - skip) < limit; i++)
    {
      if (matchV[i]->regTree != NULL)
      {
        CorNode* clone = corTreeClone(corRest.kallocP, matchV[i]->regTree);

        // § 5.10.2.5 — strip every information[] entry that doesn't match the request's discovery filter. The pre-parsed
        // infoV linked list is in lockstep with the regTree's "information" array, so we iterate both in parallel and unlink
        // the non-matching JSON nodes. (ETSI forge issue #118: some fixtures assert the full, unfiltered information[];
        // the broker follows the spec "should" and narrows it.)
        {
          CorNode* infoP = corTreeLookup(clone, "information");
          if (infoP != NULL && infoP->type == CorArray)
          {
            CorNode*   childP = infoP->value.head;
            LdRegInfo* riP    = matchV[i]->infoV;
            while (childP != NULL && riP != NULL)
            {
              CorNode*   nextChild = childP->next;
              LdRegInfo* nextRi    = riP->next;
              if (!ldRegInfoDiscoveryMatches(riP, idFilterV, corNgsild.typeV,
                                              haveIdRegex ? &idRegex : NULL,
                                              attrsFilterRsp))
                corTreeChildRemove(infoP, childP);
              childP = nextChild;
              riP    = nextRi;
            }
          }
        }

        // omit strips listed members from the response (mirror of pick,
        // applied on the OUTPUT side only — pick narrows reg matching;
        // omit just trims the response).
        if (corNgsild.omitV != NULL && corNgsild.omitV[0] != NULL)
          ldPickOmit(clone, NULL, corNgsild.omitV);

        // lang reduces LanguageProperty attrs on user-Properties.
        if (corNgsild.lang != NULL)
          ldLangReduce(clone, corNgsild.lang, &corRest.kalloc);

        // § 5.2.9 — the CSR geo-coverage fields (location/observationSpace/operationSpace) are bare GeoJSON on the
        // wire, on both the discovery list and the single-CSR retrieve endpoints. (ETSI forge issue #119: fixtures
        // 037_05/07/08 assert the GeoProperty wrapper on the list endpoint, inconsistent with 033_01_03.)

        // § 6.4.5 — createdAt/modifiedAt (nanosecond integers) → ISO 8601 under sysAttrs; stripped otherwise.
        if (corNgsild.sysAttrs == false)
          ldStripSysAttrs(clone);
        else
          ldSysTimestampsToIso(clone, &corRest.kalloc);

        corTreeChildAdd(arrayP, clone);
      }
    }

    if (haveIdRegex) regfree(&idRegex);
    ldRegCacheMatchRelease(matchV, passN);

    // § 6.3.10 Link header for pagination — rel=next when more rows
    // remain past skip+limit, rel=prev/first when offset > 0.
    // § 7.4.2.2: no pointers for a page that is empty AND has nothing more
    // pending; keep next when more pages remain (hasMore).
    bool hasMore = (skip + limit < passN);
    if ((arrayP->value.head != NULL || hasMore) && (hasMore || skip > 0))
      ldPaginationLinkHeader(hasMore);

    // § 6.3.5 NGSILD-Results-Count header when ?count=true.
    if (corNgsild.count)
    {
      char* countStr = (char*) corAlloc(&corRest.kalloc, 32);
      snprintf(countStr, 32, "%d", passN);
      corRestOutHeaderAdd("NGSILD-Results-Count", countStr);
    }
  }

  ldContextResolve();

  corNgsild.rawResponse    = true;
  corRest.out.responseTree = arrayP;
  return true;
}
