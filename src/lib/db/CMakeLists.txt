# SPDX-License-Identifier: Apache-2.0
ADD_LIBRARY(db STATIC dbInit.c dbClose.c tenant.c snapshotTenant.c dbExpiredEntities.c contextCache.c dbChanges.c subStatsFlushAll.c dbEntityTypeV.c dbEntitiesRetrieve.c)

IF (COR_FEATURE_ENTITY_CACHE)
  TARGET_SOURCES(db PRIVATE entityCache.c)
ENDIF()
