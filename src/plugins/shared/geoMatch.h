#ifndef SHARED_GEOMATCH_H_
#define SHARED_GEOMATCH_H_

//
// FILE            geoMatch.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Shared GEOS-based geo matching for entity queries and subscription notifications.
// Compiled into both corDB and mongoc plugins.
//
#include <stdbool.h>

#include "corTree/CorNode.h"
#include "db/DbQueryFilter.h"

#include "corNgsild/LdGeoRel.h"                            // LdGeoRel

extern void geoMatchInit(void);
extern void geoMatchClose(void);
extern bool geoMatch(CorNode* entityP, DbQueryFilter* filterP, double* distanceP);

// -----------------------------------------------------------------------------
//
// geoDistanceOrder - an entity's distance for a distance order (§ 7.6.2, DbQueryFilter.distGeoproperty)
//
// *distanceP: metres from the reference geometry (distGeometry - Point when NULL - and distFrom) to the
// entity's distGeoproperty - its default instance, where geoMatch takes any; "*": the nearest GeoProperty's -, the
// shortest distance between the two; -1, and false returned, when the entity has no such GeoProperty. Filters nothing: the georel of filterP, if any, is not looked at.
//
extern bool geoDistanceOrder(CorNode* entityP, DbQueryFilter* filterP, double* distanceP);

// -----------------------------------------------------------------------------
//
// geoGrown - a reference geometry with at least <meters> added all around it (negative: taken off), for a store that
// calculates on the globe and is to preselect what geoMatch, in the plane (OGC 06-103r4), then decides
//
// Returns the coordinates (JSON, the caller frees it) and in *typeP Polygon or MultiPolygon. Its long sides have points on
// the straight lon/lat line, so that great circles between them follow it. NULL when there is no such geometry - nothing
// left of it, a pole or the antimeridian in it, over 90 degrees wide, GEOS before 3.11: the caller preselects without it.
//
extern char* geoGrown(const char* geometry, const char* coordinates, double meters, const char** typeP);

// -----------------------------------------------------------------------------
//
// geoEntityValidateAttrs - true if every GeoProperty value of the attributes named in nameV (nameN of them;
// nameN -1: every attribute) of the (DB-model) entity is a valid GEOS geometry; false for a degenerate /
// self-intersecting polygon. Lets an in-memory store reject geometry a 2dsphere index would refuse. A write
// validates the attributes it changed: the others are as valid as they were when they were written.
//
extern bool geoEntityValidateAttrs(CorNode* entityP, const char** nameV, int nameN);

// geoEntityValidate - every GeoProperty of the entity (a new entity)
#define geoEntityValidate(entityP) geoEntityValidateAttrs(entityP, NULL, -1)

// -----------------------------------------------------------------------------
//
// csrGeoMatchOverlap - geoQ ↔ CSR geo-coverage overlap (§ 12.3.3.4)
//
// `csrGeoP` is the CSR's stored GeoJSON geometry — `location`,
// `observationSpace`, or `operationSpace`. NULL = CSR has no constraint
// for the targeted property; the helper returns true (do not filter out).
//
// Uses the conservative "possibly contains" semantic: a CSR is a candidate
// when its geometry overlaps the geoQ's reference geometry. For "near"
// with maxDistance, the CSR matches when GEOSDistance ≤ maxDistance.
//
extern bool csrGeoMatchOverlap(CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates);



// -----------------------------------------------------------------------------
//
// csrGeoMatchExact - geoQ ↔ a CSR's OWN geometry, evaluated exactly
//
// For CSR DISCOVERY (GET /csourceRegistrations), where the geo-query is a
// question about the registrations themselves rather than about what lies
// behind them. So the georel means what it says - including `disjoint`.
//
// ⚠️ Not interchangeable with csrGeoMatchOverlap above. That one is the dispatch
// filter and answers "could anything behind this CSR match?", which collapses
// the topological relations to overlap on purpose. Using it for discovery
// returned CSRs that INTERSECT the reference for a `disjoint` query - the exact
// opposite set.
//
// NULL csrGeoP means the registration declares no restriction on the queried
// property, so it is returned: it covers this area like any other.
//
extern bool csrGeoMatchExact(CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates);

#endif  // SHARED_GEOMATCH_H_
