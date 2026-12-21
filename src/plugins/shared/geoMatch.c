//
// FILE            geoMatch.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <math.h>                                        // sin, cos, asin, sqrt, M_PI
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // strtod, malloc, free
#include <string.h>                                      // strcmp, strlen
#include <stdbool.h>                                     // bool

#include <pthread.h>                                     // pthread_mutex_t
#if COR_FEATURE_GEOQ
#include <geos_c.h>                                      // GEOS C API
#endif

#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup

#include "corNgsild/LdGeoRel.h"                           // LdGeoRel, LdGeoRelType
#include "corNgsild/LdVocab.h"                            // LD_VOCAB_*
#include "corNgsild/ldGeopropertyAny.h"                   // ldGeopropertyAny
#include "corNgsild/ldAttrTypeDetect.h"                   // ldAttrTypeDetect
#include "corNgsild/LdAttrType.h"                         // LdAttrGeoProperty
#include "db/DbQueryFilter.h"                            // DbQueryFilter

#include "shared/geoMatch.h"                             // Own interface



#if !COR_FEATURE_GEOQ
// -----------------------------------------------------------------------------
//
// Built without geo-queries (COR_FEATURE_GEOQ=OFF): no GEOS. The broker refuses every request that asks
// for a geo-query (geoNotInThisBuild.h), so nothing here is asked to match; a subscription made with a geoQ
// by a full build, then read by this one, matches nothing. geoEntityValidateAttrs accepts every geometry: the
// check that a degenerate or self-intersecting polygon is refused - as a 2dsphere index refuses it - needs
// GEOS. CMake and corDB's makefile link without libgeos_c.
//
void geoMatchInit(void)  {}
void geoMatchClose(void) {}

bool geoEntityValidateAttrs(CorNode* entityP, const char** nameV, int nameN)                    { (void) entityP; (void) nameV; (void) nameN; return true; }
bool geoMatch(CorNode* entityP, DbQueryFilter* filterP, double* distanceP)                       { (void) entityP; (void) filterP; (void) distanceP; return false; }
bool geoDistanceOrder(CorNode* entityP, DbQueryFilter* filterP, double* distanceP)               { (void) entityP; (void) filterP; *distanceP = -1; return false; }
bool csrGeoMatchOverlap(CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates) { (void) csrGeoP; (void) geoRel; (void) geometry; (void) coordinates; return false; }
bool csrGeoMatchExact(CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates)   { (void) csrGeoP; (void) geoRel; (void) geometry; (void) coordinates; return false; }

#else



// -----------------------------------------------------------------------------
//
// GeosCtx - a pool of GEOS context handles
//
// GEOS is thread-safe PER CONTEXT: its _r functions may run concurrently only on different
// context handles. There was ONE for the whole process, used by every geo query at once (corDB
// queries run under a READ lock, so concurrently) and by every subscription match. So each
// public function below takes a context from this pool for the length of the call and gives it
// back: the pool grows to the most geo operations ever in flight at once, and never shrinks.
// Taking one is a mutex held for a pointer swap - nothing next to what a call does with it.
//
//
// Each context also keeps the last REFERENCE geometry it was asked about - the query's, which
// is the same for every entity (and every registration) a query tests. Parsed once and GEOS-
// prepared, and found again by a strcmp of its coordinates: a query over n entities parsed it
// n times, building a GeoJSON string and a reader for each. The cache is as private to its
// caller as the context it lives in.
//
typedef struct GeosCtx
{
  GEOSContextHandle_t            handle;
  char*                          refGeometry;      // the cached reference: its geometry type ...
  char*                          refCoordinates;   // ... and coordinates, as given
  GEOSGeometry*                  refGeom;          // parsed
  const GEOSPreparedGeometry*    refPrep;          // prepared (NULL if GEOS would not)
  struct GeosCtx*                nextFree;         // free list
  struct GeosCtx*                nextAll;          // every context ever made - for geoMatchClose
} GeosCtx;

static pthread_mutex_t  geosPoolMutex = PTHREAD_MUTEX_INITIALIZER;
static GeosCtx*         geosFree      = NULL;
static GeosCtx*         geosAll       = NULL;



// -----------------------------------------------------------------------------
//
// geosCtxTake - a context no other thread is using; NULL if none can be made
//
static GeosCtx* geosCtxTake(void)
{
  pthread_mutex_lock(&geosPoolMutex);

  GeosCtx* ctxP = geosFree;

  if (ctxP != NULL)
    geosFree = ctxP->nextFree;

  pthread_mutex_unlock(&geosPoolMutex);

  if (ctxP != NULL)
    return ctxP;

  ctxP = (GeosCtx*) calloc(1, sizeof(GeosCtx));
  if (ctxP == NULL)
    return NULL;

  ctxP->handle = GEOS_init_r();
  if (ctxP->handle == NULL)
  {
    free(ctxP);
    return NULL;
  }

  pthread_mutex_lock(&geosPoolMutex);
  ctxP->nextAll = geosAll;
  geosAll       = ctxP;
  pthread_mutex_unlock(&geosPoolMutex);

  return ctxP;
}



// -----------------------------------------------------------------------------
//
// geosCtxGive - back to the pool
//
static void geosCtxGive(GeosCtx* ctxP)
{
  pthread_mutex_lock(&geosPoolMutex);
  ctxP->nextFree = geosFree;
  geosFree       = ctxP;
  pthread_mutex_unlock(&geosPoolMutex);
}



// -----------------------------------------------------------------------------
//
// geoMatchInit / geoMatchClose
//
void geoMatchInit(void)
{
  // Nothing to do - contexts are made on first use, by geosCtxTake
}

void geoMatchClose(void)
{
  pthread_mutex_lock(&geosPoolMutex);

  GeosCtx* ctxP = geosAll;

  geosAll  = NULL;
  geosFree = NULL;

  pthread_mutex_unlock(&geosPoolMutex);

  while (ctxP != NULL)
  {
    GeosCtx* nextP = ctxP->nextAll;

    if (ctxP->refPrep != NULL)
      GEOSPreparedGeom_destroy_r(ctxP->handle, ctxP->refPrep);
    if (ctxP->refGeom != NULL)
      GEOSGeom_destroy_r(ctxP->handle, ctxP->refGeom);
    free(ctxP->refGeometry);
    free(ctxP->refCoordinates);
    GEOS_finish_r(ctxP->handle);
    free(ctxP);
    ctxP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// positions2d - drop the third (and any further) number of every position, in place
//
// Longitude and latitude only. An altitude stays in the entity, but GEOS before 3.13 refuses it in
// GeoJSON ("Expected two coordinates found more than two" - Ubuntu 24.04 has 3.12), and nothing done
// with the geometry here (validity, the georel predicates, distance) uses it - as MongoDB's 2dsphere
// index does not. The text only gets shorter, so it is rewritten where it is.
//
// A position is an array holding no array: '[' opens one, a ']' returns to a parent that is not one.
//
static void positions2d(char* s)
{
  char* out    = s;
  bool  leaf   = false;
  int   commas = 0;
  bool  skip   = false;

  for (char* in = s; *in != 0; in++)
  {
    if (*in == '[')
    {
      leaf   = true;
      commas = 0;
    }
    else if (*in == ']')
    {
      leaf = false;
      skip = false;
    }
    else if ((*in == ',') && (leaf == true) && (++commas >= 2))
      skip = true;

    if (skip == false)
      *out++ = *in;
  }

  *out = 0;
}



// -----------------------------------------------------------------------------
//
// geojsonToGeos - build a GEOS geometry from geometry type + coordinates string
//
// geometry:    "Point", "Polygon", "LineString", "MultiPolygon", etc.
// coordinates: JSON array string, e.g. "[-3.703,40.417]" or "[[[...]]]"
//
static GEOSGeometry* geojsonToGeos(GEOSContextHandle_t geosCtx, const char* geometry, const char* coordinates)
{
  //
  // A GeoJSON string:  {"type":"Point","coordinates":[-3.703,40.417]}  - on the stack when it fits,
  // else exactly sized on the heap: a long polygon, cut short, would not parse and match nothing
  //
  char  stackBuf[4096];
  char* json = stackBuf;
  char* heap = NULL;
  int   n    = snprintf(stackBuf, sizeof(stackBuf), "{\"type\":\"%s\",\"coordinates\":%s}", geometry, coordinates);

  if (n < 0)
    return NULL;

  if (n >= (int) sizeof(stackBuf))
  {
    if ((heap = malloc(n + 1)) == NULL)
      return NULL;
    snprintf(heap, n + 1, "{\"type\":\"%s\",\"coordinates\":%s}", geometry, coordinates);
    json = heap;
  }

  positions2d(json);

  GEOSGeometry*      geom   = NULL;
  GEOSGeoJSONReader* reader = GEOSGeoJSONReader_create_r(geosCtx);

  if (reader != NULL)
  {
    geom = GEOSGeoJSONReader_readGeometry_r(geosCtx, reader, json);
    GEOSGeoJSONReader_destroy_r(geosCtx, reader);
  }

  free(heap);
  return geom;
}



// -----------------------------------------------------------------------------
//
// entityGeoPropGet - find the GeoProperty value node in an entity
//
// Entity layout:
//   { "id": "...", "type": "...", "location": { "@none": { "type": "GeoProperty", "value": { ... } } } }
//
// The geoproperty name arrives in the SAME form the attribute is stored under,
// which is what ldExpandParams produced for the query parameter:
//
//   location, observationSpace, operationSpace   short - they are core context
//                                                terms and core terms are NOT
//                                                expanded
//   anything user-defined                        the expanded IRI
//
// This comment used to say "the expanded IRI (e.g.
// https://uri.etsi.org/ngsi-ld/location)", which is wrong for exactly the three
// names that matter here. It cost an afternoon: a deliberate break written
// against it - fall back to corTreeLookup(entityP, "https://uri.etsi.org/ngsi-ld/location")
// - was inert, looked like the test failing to discriminate, and sent the
// investigation at the test instead of at the comment.
//
// Returns the "value" node of the GeoProperty (which is a GeoJSON object).
//
static CorNode* entityGeoPropGet(CorNode* entityP, const char* geoproperty)
{
  CorNode* attrP = corTreeLookup(entityP, geoproperty);
  if (attrP == NULL || attrP->type != CorObject)
    return NULL;

  // First child is the default instance ("@none")
  CorNode* instP = attrP->value.head;
  if (instP == NULL || instP->type != CorObject)
    return NULL;

  // Get "value" from the instance — should be a GeoJSON object
  return corTreeLookup(instP, "value");
}



// -----------------------------------------------------------------------------
//
// coordsRender - render a CorNode coordinate array to JSON text, from buf[pos]
//
// Never writes at or past buf[bufSize]; returns the length the WHOLE text needs, as snprintf does - so a
// caller whose buffer was too small knows how large one to take. (It used to add snprintf's would-be
// length to its position whatever was written, and a polygon past the buffer then wrote past the stack.)
//
static int coordsPut(char* buf, int bufSize, int pos, const char* text, int len)
{
  for (int i = 0; i < len; i++)
  {
    if (pos + i < bufSize)
      buf[pos + i] = text[i];
  }
  return pos + len;
}

static int coordsRender(CorNode* nodeP, char* buf, int bufSize, int pos)
{
  if (nodeP->type == CorArray)
  {
    bool first = true;

    pos = coordsPut(buf, bufSize, pos, "[", 1);
    for (CorNode* childP = nodeP->value.head; childP != NULL; childP = childP->next)
    {
      if (first == false)
        pos = coordsPut(buf, bufSize, pos, ",", 1);
      first = false;
      pos   = coordsRender(childP, buf, bufSize, pos);
    }
    pos = coordsPut(buf, bufSize, pos, "]", 1);
  }
  else if ((nodeP->type == CorFloat) || (nodeP->type == CorInt))
  {
    char num[64];
    int  n = (nodeP->type == CorFloat) ? snprintf(num, sizeof(num), "%.15g", nodeP->value.f) : snprintf(num, sizeof(num), "%lld", (long long) nodeP->value.i);

    pos = coordsPut(buf, bufSize, pos, num, n);
  }

  return pos;
}



// -----------------------------------------------------------------------------
//
// refGet - the reference geometry (geometry + coordinates), parsed and prepared, from the cache
//
// Owned by the context: never destroyed by the caller. NULL if it does not parse (not cached,
// so the caller's own error path runs every time, as it did).
//
static GEOSGeometry* refGet(GeosCtx* ctxP, const char* geometry, const char* coordinates, const GEOSPreparedGeometry** prepPP)
{
  *prepPP = NULL;

  if ((geometry == NULL) || (coordinates == NULL))   // nothing to key on: parsed as it always was, not cached
    return geojsonToGeos(ctxP->handle, geometry, coordinates);

  if ((ctxP->refGeom != NULL) &&
      (strcmp(ctxP->refCoordinates, coordinates) == 0) &&
      (strcmp(ctxP->refGeometry, geometry) == 0))
  {
    *prepPP = ctxP->refPrep;
    return ctxP->refGeom;
  }

  GEOSGeometry* geomP = geojsonToGeos(ctxP->handle, geometry, coordinates);

  *prepPP = NULL;
  if (geomP == NULL)
    return NULL;

  char* geometryCopy    = strdup(geometry);
  char* coordinatesCopy = strdup(coordinates);

  if ((geometryCopy == NULL) || (coordinatesCopy == NULL))
  {
    //
    // Not cached - the caller still gets its geometry, and gives it back via refDone
    //
    free(geometryCopy);
    free(coordinatesCopy);
    return geomP;
  }

  if (ctxP->refPrep != NULL)
    GEOSPreparedGeom_destroy_r(ctxP->handle, ctxP->refPrep);
  if (ctxP->refGeom != NULL)
    GEOSGeom_destroy_r(ctxP->handle, ctxP->refGeom);
  free(ctxP->refGeometry);
  free(ctxP->refCoordinates);

  ctxP->refGeom        = geomP;
  ctxP->refPrep        = GEOSPrepare_r(ctxP->handle, geomP);
  ctxP->refGeometry    = geometryCopy;
  ctxP->refCoordinates = coordinatesCopy;

  *prepPP = ctxP->refPrep;
  return geomP;
}



// -----------------------------------------------------------------------------
//
// refDone - the reference is finished with: destroyed only if refGet could not cache it
//
static void refDone(GeosCtx* ctxP, GEOSGeometry* refGeom)
{
  if ((refGeom != NULL) && (refGeom != ctxP->refGeom))
    GEOSGeom_destroy_r(ctxP->handle, refGeom);
}



// -----------------------------------------------------------------------------
//
// entityGeoToGeos - convert an entity's GeoJSON value node to a GEOS geometry
//
static GEOSGeometry* entityGeoToGeos(GEOSContextHandle_t geosCtx, CorNode* geojsonP)
{
  CorNode* typeP  = corTreeLookup(geojsonP, "type");
  CorNode* coordsP = corTreeLookup(geojsonP, "coordinates");

  if (typeP == NULL || typeP->type != CorString || coordsP == NULL)
    return NULL;

  //
  // On the stack when it fits, else exactly sized on the heap - a polygon has no size limit
  //
  char  stackBuf[4096];
  char* coords = stackBuf;
  char* heap   = NULL;
  int   n      = coordsRender(coordsP, stackBuf, sizeof(stackBuf), 0);

  if (n <= 0)
    return NULL;

  if (n >= (int) sizeof(stackBuf))
  {
    if ((heap = malloc(n + 1)) == NULL)
      return NULL;
    coordsRender(coordsP, heap, n + 1, 0);
    coords = heap;
  }
  coords[n] = 0;

  GEOSGeometry* geom = geojsonToGeos(geosCtx, typeP->value.s, coords);

  free(heap);
  return geom;
}



// -----------------------------------------------------------------------------
//
// geoEntityValidate - true if every GeoProperty value in the entity is a valid
// GEOS geometry.
//
// A degenerate or self-intersecting polygon (zero-area ring of identical points,
// figure-eight, ...) is rejected — mirroring the rejection a mongo 2dsphere
// index gives for free on insert, so the in-memory store does not silently
// accept geometry that cannot be indexed. entityP is in DB-model form
// (attr -> dataset instance -> { type: GeoProperty, value: GeoJSON }).
//
static bool geoEntityValidateWith(GeosCtx* ctxP, CorNode* entityP, const char** nameV, int nameN)
{
  GEOSContextHandle_t geosCtx = ctxP->handle;

  if (entityP == NULL || entityP->type != CorObject)
    return true;

  for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if (attrP->type != CorObject)
      continue;

    if (nameN >= 0)                                    // only the attributes named
    {
      int ix = 0;

      while ((ix < nameN) && ((attrP->name == NULL) || (strcmp(nameV[ix], attrP->name) != 0)))
        ++ix;

      if (ix == nameN)
        continue;
    }

    for (CorNode* instP = attrP->value.head; instP != NULL; instP = instP->next)
    {
      if (instP->type != CorObject)
        continue;

      if (ldAttrTypeDetect(instP) != LdAttrGeoProperty)   // a "type" member, or (corDB) the node's kind
        continue;

      CorNode* geojsonP = corTreeLookup(instP, "value");
      if (geojsonP == NULL || geojsonP->type != CorObject)
        continue;

      GEOSGeometry* geom = entityGeoToGeos(geosCtx, geojsonP);
      if (geom == NULL)
        return false;  // unparseable / unbuildable geometry

      char valid = GEOSisValid_r(geosCtx, geom);
      GEOSGeom_destroy_r(geosCtx, geom);

      if (valid != 1)
        return false;
    }
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// Haversine distance (meters) between two lon/lat points
//
#define EARTH_RADIUS_M  6371000.0
#define DEG_TO_RAD      (M_PI / 180.0)

static double haversineDistance(double lon1, double lat1, double lon2, double lat2)
{
  double dLat = (lat2 - lat1) * DEG_TO_RAD;
  double dLon = (lon2 - lon1) * DEG_TO_RAD;

  double a = sin(dLat / 2) * sin(dLat / 2) +
             cos(lat1 * DEG_TO_RAD) * cos(lat2 * DEG_TO_RAD) *
             sin(dLon / 2) * sin(dLon / 2);

  return EARTH_RADIUS_M * 2.0 * asin(sqrt(a));
}



// -----------------------------------------------------------------------------
//
// geoDistanceMeters - metres between two geometries (the shortest distance between them), or -1
//
// Two Points: haversine. Otherwise the pair of points nearest each other (GEOSNearestPoints, zero apart
// when the geometries meet) and the haversine distance between those two. GEOS finds the pair in the
// lon/lat plane, so for geometries far apart at high latitude it may not be the geodesically nearest
// pair; the distance between the pair it gives is exact.
//
// Used for every distance here: georel=near, a distance order (§ 7.6.2, any reference geometry), and the
// CSR dispatch filter and exact matcher.
//
static double geoDistanceMeters(GEOSContextHandle_t geosCtx, const GEOSGeometry* refGeom, const GEOSGeometry* targetGeom)
{
  double xRef, yRef, xTarget, yTarget;

  if (GEOSGeomTypeId_r(geosCtx, refGeom) == GEOS_POINT &&
      GEOSGeomTypeId_r(geosCtx, targetGeom) == GEOS_POINT &&
      GEOSGeomGetX_r(geosCtx, refGeom, &xRef) == 1 &&
      GEOSGeomGetY_r(geosCtx, refGeom, &yRef) == 1 &&
      GEOSGeomGetX_r(geosCtx, targetGeom, &xTarget) == 1 &&
      GEOSGeomGetY_r(geosCtx, targetGeom, &yTarget) == 1)
    return haversineDistance(xRef, yRef, xTarget, yTarget);

  GEOSCoordSequence* seqP = GEOSNearestPoints_r(geosCtx, refGeom, targetGeom);

  if (seqP == NULL)
    return -1;

  double distance = -1;

  if ((GEOSCoordSeq_getXY_r(geosCtx, seqP, 0, &xRef, &yRef) == 1) && (GEOSCoordSeq_getXY_r(geosCtx, seqP, 1, &xTarget, &yTarget) == 1))
    distance = haversineDistance(xRef, yRef, xTarget, yTarget);

  GEOSCoordSeq_destroy_r(geosCtx, seqP);
  return distance;
}



// -----------------------------------------------------------------------------
//
// geoRelEval - the topological georels of § 7.2.4, evaluated exactly
//
// Factored out of geoMatch because TWO callers need the exact answer on a pair
// of geometries: an Entity's GeoProperty against the query reference, and - for
// CSR DISCOVERY - a registration's own geo field against it. Discovery asks
// about the registration itself, so "disjoint" has to mean disjoint.
//
// Not to be confused with the dispatch filter below, which asks a different
// question and must not use this.
//
static bool geoRelEval(GEOSContextHandle_t geosCtx, LdGeoRelType rel, const GEOSGeometry* refGeom, const GEOSPreparedGeometry* refPrep, const GEOSGeometry* targetGeom)
{
  //
  // The reference prepared: GEOS indexes it once, and each predicate against it is then far
  // cheaper. Same answers - a prepared predicate is exact. The direction is kept: "within"
  // asks whether the REFERENCE contains the target, "contains" whether it lies within it.
  // equals has no prepared form.
  //
  if (refPrep != NULL)
  {
    switch (rel)
    {
    case LdGeoWithin:      return (GEOSPreparedContains_r(geosCtx, refPrep, targetGeom) == 1);
    case LdGeoContains:    return (GEOSPreparedWithin_r(geosCtx, refPrep, targetGeom) == 1);
    case LdGeoIntersects:  return (GEOSPreparedIntersects_r(geosCtx, refPrep, targetGeom) == 1);
    case LdGeoDisjoint:    return (GEOSPreparedDisjoint_r(geosCtx, refPrep, targetGeom) == 1);
    case LdGeoOverlaps:    return (GEOSPreparedOverlaps_r(geosCtx, refPrep, targetGeom) == 1);
    default:               break;
    }
  }

  switch (rel)
  {
  case LdGeoWithin:      return (GEOSContains_r(geosCtx, refGeom, targetGeom) == 1);
  case LdGeoContains:    return (GEOSContains_r(geosCtx, targetGeom, refGeom) == 1);
  case LdGeoIntersects:  return (GEOSIntersects_r(geosCtx, refGeom, targetGeom) == 1);
  case LdGeoDisjoint:    return (GEOSDisjoint_r(geosCtx, refGeom, targetGeom) == 1);
  case LdGeoOverlaps:
    //
    // § 7.2.4: "the target geometry shall overlap, as specified by [n.21]" —
    // OGC 06-103r4 overlap, which GEOSOverlaps implements exactly: the two
    // geometries must share the same dimension, their interiors must meet,
    // and neither may contain the other. So a Point never overlaps a Polygon,
    // and a geometry never overlaps one it is within, contains or equals.
    //
    return (GEOSOverlaps_r(geosCtx, refGeom, targetGeom) == 1);
  case LdGeoEquals:      return (GEOSEquals_r(geosCtx, refGeom, targetGeom) == 1);
  default:               return false;
  }
}



// -----------------------------------------------------------------------------
//
// geoValueMatch - the geo filter on one GeoProperty value (GeoJSON); for near, its distance in *distanceP
//
static bool geoValueMatch(GeosCtx* ctxP, CorNode* geojsonP, DbQueryFilter* filterP, double* distanceP)
{
  GEOSContextHandle_t geosCtx = ctxP->handle;
  LdGeoRelType        rel     = filterP->geoRel->rel;

  //
  // "near" - the distance from the reference geometry to the entity's (geoDistanceMeters): for a georel=near,
  // and for a distance order (§ 7.6.2 - the reference of any geometry, geoDistanceOrder)
  //
  if (rel == LdGeoNear)
  {
    const GEOSPreparedGeometry* refPrep = NULL;
    GEOSGeometry*               refGeom = refGet(ctxP, filterP->geometry, filterP->coordinates, &refPrep);

    if (refGeom == NULL)
      return false;

    GEOSGeometry* entityGeom = entityGeoToGeos(geosCtx, geojsonP);

    if (entityGeom == NULL)
    {
      refDone(ctxP, refGeom);
      return false;
    }

    double distance = geoDistanceMeters(geosCtx, refGeom, entityGeom);

    GEOSGeom_destroy_r(geosCtx, entityGeom);
    refDone(ctxP, refGeom);

    if (distance < 0)
      return false;
    if (filterP->geoRel->maxDistance >= 0 && distance > filterP->geoRel->maxDistance)
      return false;
    if (filterP->geoRel->minDistance >= 0 && distance < filterP->geoRel->minDistance)
      return false;

    if (distanceP != NULL)
      *distanceP = distance;

    return true;
  }

  //
  // Topological predicates — use GEOS
  //
  const GEOSPreparedGeometry* refPrep = NULL;
  GEOSGeometry*               refGeom = refGet(ctxP, filterP->geometry, filterP->coordinates, &refPrep);
  if (refGeom == NULL)
    return false;

  GEOSGeometry* entityGeom = entityGeoToGeos(geosCtx, geojsonP);
  if (entityGeom == NULL)
  {
    refDone(ctxP, refGeom);
    return false;
  }

  bool match = geoRelEval(geosCtx, rel, refGeom, refPrep, entityGeom);

  GEOSGeom_destroy_r(geosCtx, entityGeom);
  refDone(ctxP, refGeom);

  return match;
}



// -----------------------------------------------------------------------------
//
// geoAnyMatch - geoproperty=*: the entity matches when ANY of its GeoProperties (each one's default instance) does;
// for near, the distance is the nearest matching one's
//
// Not under COR_FEATURE_GEOPROPERTY_ANY: corDB.so builds this file with flags of its own. A build without the feature
// refuses "*" where the request comes in (serviceRoutines/geopropertyAnyRefused.h), so it never gets here.
//
static bool geoAnyMatch(GeosCtx* ctxP, CorNode* entityP, DbQueryFilter* filterP, double* distanceP)
{
  bool match = false;

  if ((entityP == NULL) || (entityP->type != CorObject))
    return false;

  for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrP->next)
  {
    CorNode* instP = (attrP->type == CorObject)? attrP->value.head : NULL;   // the first instance is the default one

    if ((instP == NULL) || (instP->type != CorObject))
      continue;

    if (ldAttrTypeDetect(instP) != LdAttrGeoProperty)   // a "type" member, or (corDB) the node's kind
      continue;

    CorNode* geojsonP = corTreeLookup(instP, "value");
    double   distance = -1;

    if ((geojsonP == NULL) || (geoValueMatch(ctxP, geojsonP, filterP, &distance) == false))
      continue;

    if (distanceP == NULL)
      return true;   // no distance wanted: the first match decides

    if ((match == false) || ((distance >= 0) && ((*distanceP < 0) || (distance < *distanceP))))
      *distanceP = distance;

    match = true;
  }

  return match;
}



// -----------------------------------------------------------------------------
//
// geoMatchWith - the geo filter on one entity, the GeoProperty named by filterP->geoproperty (or any, for "*")
//
static bool geoMatchWith(GeosCtx* ctxP, CorNode* entityP, DbQueryFilter* filterP, double* distanceP)
{
  if (distanceP != NULL)
    *distanceP = -1;

  if (filterP == NULL || filterP->geoRel == NULL)
    return true;  // no geo filter

  if (ldGeopropertyAny(filterP->geoproperty) == true)
    return geoAnyMatch(ctxP, entityP, filterP, distanceP);

  // Find the entity's geoproperty
  CorNode* geojsonP = entityGeoPropGet(entityP, filterP->geoproperty);
  if (geojsonP == NULL)
    return false;  // entity has no matching geoproperty

  return geoValueMatch(ctxP, geojsonP, filterP, distanceP);
}



// -----------------------------------------------------------------------------
//
// csrGeoMatchOverlap - see header
//
// Conservative "possibly contains" filter for CSR Discovery and DistOp
// dispatch. Compares the geoQ reference geometry against a CSR's stored
// geo-coverage geometry. If the CSR has no geometry for the queried
// property (csrGeoP NULL), the CSR is unconstrained: the function returns
// true so the dispatcher keeps it as a candidate.
//
static bool csrGeoMatchOverlapWith(GeosCtx* ctxP, CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates)
{
  GEOSContextHandle_t geosCtx = ctxP->handle;

  if (geoRel == NULL || geometry == NULL || coordinates == NULL)
    return true;  // no geo constraint
  //
  // A CSR without the named geo field MATCHES, and that is the semantics rather
  // than a fallback.
  //
  // A registration's location / observationSpace / operationSpace are
  // RESTRICTIONS on what the source covers - § 5.2.6.5.3 defines each as the
  // geographic area that "includes the ... spaces of all entities ... for which
  // the Context Source may be able to provide information". No restriction means
  // no limit: such a registration covers this area, and every other area on
  // earth and beyond.
  //
  // Compare geoMatch() above, where a missing GeoProperty means the opposite and
  // returns false. That is § 7.2.4 - "Entities which do not convey the target
  // GeoProperty of the query shall be considered as non-matching" - and it is a
  // different kind of absence: an Entity's GeoProperty is a FACT about where the
  // Entity is, so not having one cannot match a geometry. A CSR's is a CONSTRAINT
  // on what it serves, so not having one constrains nothing.
  //
  // Same NULL, opposite meaning. Worth stating, because "be permissive" would be
  // the wrong reason to arrive at the right answer, and would not survive the
  // next person tidying it up.
  //
  if (csrGeoP == NULL)
    return true;

  const GEOSPreparedGeometry* refPrep = NULL;
  GEOSGeometry*               refGeom = refGet(ctxP, geometry, coordinates, &refPrep);
  if (refGeom == NULL)
    return true;  // can't parse query geometry — be permissive

  GEOSGeometry* csrGeom = entityGeoToGeos(geosCtx, csrGeoP);
  if (csrGeom == NULL)
  {
    refDone(ctxP, refGeom);
    return true;  // CSR geometry malformed — pass through, downstream filter will catch
  }

  bool match = false;

  if (geoRel->rel == LdGeoNear)
  {
    if (geoRel->maxDistance < 0)
    {
      // No maxDistance bound — every CSR is a candidate.
      match = true;
    }
    else
    {
      double distanceMeters = geoDistanceMeters(geosCtx, refGeom, csrGeom);
      if (distanceMeters >= 0)
        match = (distanceMeters <= geoRel->maxDistance);
    }
  }
  else if (geoRel->rel == LdGeoDisjoint)
  {
    //
    // ⚠️ disjoint CANNOT be pruned, and collapsing it to "intersects" got it
    // exactly backwards.
    //
    // The soundness argument for every other relation runs: the CSR field
    // INCLUDES all its entities' geometries (§ 5.2.6.5.3), so entity ⊆ E, and a
    // query asking for entities that touch R needs E to touch R. No overlap,
    // no possible match, prune.
    //
    // For disjoint the argument inverts. An entity disjoint from R may sit
    // anywhere outside R, so E touching R rules nothing out - and if E does
    // NOT touch R, then every entity behind this CSR is disjoint from R and
    // they ALL match. The old code pruned precisely that case, dropping the
    // sources whose entities were guaranteed answers.
    //
    // The only prunable case would be E entirely inside R, and even that
    // depends on boundary handling for a gain nobody will notice. So: never
    // prune on disjoint.
    //
    match = true;
  }
  else
  {
    //
    // Everything else collapses to "intersects", which is the conservative
    // direction: within / contains / equals / overlaps / intersects all
    // require the entity's geometry to touch R, and the entity is inside E, so
    // E must touch R too. A CSR that passes may still hold nothing - the
    // envelope is a superset, not a union - so a pass here is a candidate to
    // ASK, never an answer.
    //
    match = (refPrep != NULL) ? (GEOSPreparedIntersects_r(geosCtx, refPrep, csrGeom) == 1) : (GEOSIntersects_r(geosCtx, refGeom, csrGeom) == 1);
  }

  GEOSGeom_destroy_r(geosCtx, csrGeom);
  refDone(ctxP, refGeom);

  return match;
}


// -----------------------------------------------------------------------------
//
// csrGeoMatchExact - see header
//
static bool csrGeoMatchExactWith(GeosCtx* ctxP, CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates)
{
  GEOSContextHandle_t geosCtx = ctxP->handle;

  if (geoRel == NULL || geometry == NULL || coordinates == NULL)
    return true;                      // no geo constraint

  //
  // No geometry for the queried property. Same reasoning as the dispatch
  // filter: these fields are restrictions, and an absent one restricts
  // nothing - so the registration is returned.
  //
  // ⚠️ Except for disjoint, where "unrestricted" is what makes it match rather
  // than an exemption from matching: a registration that covers everywhere
  // covers the area outside R as well.
  //
  if (csrGeoP == NULL)
    return true;

  const GEOSPreparedGeometry* refPrep = NULL;
  GEOSGeometry*               refGeom = refGet(ctxP, geometry, coordinates, &refPrep);
  if (refGeom == NULL)
    return true;                      // unparseable query geometry - be permissive

  GEOSGeometry* csrGeom = entityGeoToGeos(geosCtx, csrGeoP);
  if (csrGeom == NULL)
  {
    //
    // A CSR field that is a bare GeoJSON geometry rather than a GeoProperty
    // object lands here, as does a malformed one. entityGeoToGeos expects the
    // GeoProperty's "value" shape; the CSR stores the geometry directly.
    //
    refDone(ctxP, refGeom);
    return true;
  }

  bool match;

  if (geoRel->rel == LdGeoNear)
  {
    if (geoRel->maxDistance < 0)
      match = true;
    else
    {
      double d = geoDistanceMeters(geosCtx, refGeom, csrGeom);
      match = (d >= 0) && (d <= geoRel->maxDistance);
    }
  }
  else
    match = geoRelEval(geosCtx, geoRel->rel, refGeom, refPrep, csrGeom);

  GEOSGeom_destroy_r(geosCtx, csrGeom);
  refDone(ctxP, refGeom);

  return match;
}



// -----------------------------------------------------------------------------
//
// geoEntityValidateAttrs - on a context of its own for the length of the call
//
bool geoEntityValidateAttrs(CorNode* entityP, const char** nameV, int nameN)
{
  GeosCtx* ctxP = geosCtxTake();

  if (ctxP == NULL)
    return true;

  bool r = geoEntityValidateWith(ctxP, entityP, nameV, nameN);

  geosCtxGive(ctxP);
  return r;
}



// -----------------------------------------------------------------------------
//
// geoMatch - on a context of its own for the length of the call
//
bool geoMatch(CorNode* entityP, DbQueryFilter* filterP, double* distanceP)
{
  GeosCtx* ctxP = geosCtxTake();

  if (ctxP == NULL)
    return false;

  bool r = geoMatchWith(ctxP, entityP, filterP, distanceP);

  geosCtxGive(ctxP);
  return r;
}



// -----------------------------------------------------------------------------
//
// geoDistanceOrder - see header
//
bool geoDistanceOrder(CorNode* entityP, DbQueryFilter* filterP, double* distanceP)
{
  *distanceP = -1;

  if ((filterP == NULL) || (filterP->distGeoproperty == NULL))
    return false;

  LdGeoRel      nearRel = { LdGeoNear, -1, -1 };
  DbQueryFilter near;

  memset(&near, 0, sizeof(near));
  near.geoRel      = &nearRel;
  near.geometry    = (filterP->distGeometry != NULL) ? filterP->distGeometry : (char*) "Point";
  near.coordinates = filterP->distFrom;
  near.geoproperty = filterP->distGeoproperty;

  return geoMatch(entityP, &near, distanceP);
}



// -----------------------------------------------------------------------------
//
// csrGeoMatchOverlap - on a context of its own for the length of the call
//
bool csrGeoMatchOverlap(CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates)
{
  GeosCtx* ctxP = geosCtxTake();

  if (ctxP == NULL)
    return false;

  bool r = csrGeoMatchOverlapWith(ctxP, csrGeoP, geoRel, geometry, coordinates);

  geosCtxGive(ctxP);
  return r;
}



// -----------------------------------------------------------------------------
//
// csrGeoMatchExact - on a context of its own for the length of the call
//
bool csrGeoMatchExact(CorNode* csrGeoP, LdGeoRel* geoRel, const char* geometry, const char* coordinates)
{
  GeosCtx* ctxP = geosCtxTake();

  if (ctxP == NULL)
    return false;

  bool r = csrGeoMatchExactWith(ctxP, csrGeoP, geoRel, geometry, coordinates);

  geosCtxGive(ctxP);
  return r;
}

#endif  // COR_FEATURE_GEOQ
