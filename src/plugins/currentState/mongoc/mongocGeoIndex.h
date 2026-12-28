#ifndef MONGOC_MONGOCGEOINDEX_H_
#define MONGOC_MONGOCGEOINDEX_H_

//
// FILE            mongocGeoIndex.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <mongoc/mongoc.h>                           // mongoc_collection_t

#include "corTree/CorNode.h"                         // CorNode
#include "db/Tenant.h"                               // Tenant



// -----------------------------------------------------------------------------
//
// mongocGeoIndexInit - scan existing entities for GeoProperty attributes and create 2dsphere indexes
//
extern void mongocGeoIndexInit(Tenant* tenantP, mongoc_collection_t* collP);



// -----------------------------------------------------------------------------
//
// mongocGeoIndexCacheRelease - the tenant's geo index cache (Tenant.pluginData) freed - its tenant is
// about to be, and nothing reaches it any more (DbDriver.h, tenantRelease)
//
extern void mongocGeoIndexCacheRelease(Tenant* tenantP);



// -----------------------------------------------------------------------------
//
// mongocGeoIndexPaths - the field path ("<attr>.<datasetId, or @none>.value") of every instance of the GeoProperty this
// database has had - of every GeoProperty when geoproperty is NULL (geoproperty=*)
//
// None means that no Entity in this database has that GeoProperty, so no Entity can match a geoquery on it - the answer is
// an empty array, not an error. At most pathMax in pathV; the number given. The strings live as long as the tenant.
//
extern int mongocGeoIndexPaths(Tenant* tenantP, const char* geoproperty, const char** pathV, int pathMax);



// -----------------------------------------------------------------------------
//
// mongocGeoIndexEnsure - create the 2dsphere indexes this entity's GeoProperties need
//
// Call BEFORE the write. Returns NULL when every index is in place, or the (long)
// name of the Attribute whose index could not be built — which happens only when
// an existing Entity already holds a non-geo value under that name. Refuse the
// write with DB_GEO_TYPE_CONFLICT; nothing has been stored yet.
//
// Already-indexed attributes cost one cache lookup, so the ordinary write is
// unaffected: only the first appearance of a name as a GeoProperty in a tenant
// creates an index at all.
//
extern const char* mongocGeoIndexEnsure(Tenant* tenantP, CorNode* entityP, mongoc_collection_t* collP);



// -----------------------------------------------------------------------------
//
// mongocGeoIndexMixedName - after a "Can't extract geo keys" rejection, name the
//                           Attribute that is geo-indexed but written as another type
//
// Returns NULL when the rejection was really about a bad geometry rather than a
// clash of Attribute kinds.
//
extern const char* mongocGeoIndexMixedName(Tenant* tenantP, CorNode* entityP);

#endif  // MONGOC_MONGOCGEOINDEX_H_
