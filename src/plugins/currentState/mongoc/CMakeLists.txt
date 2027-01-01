# SPDX-License-Identifier: Apache-2.0
FIND_PACKAGE(PkgConfig REQUIRED)
PKG_CHECK_MODULES(MONGOC2 REQUIRED mongoc2)

SET(SOURCES
  mongocGlobals.c
  mongocRegister.c
  mongocInit.c
  mongocCoStream.c
  mongocClose.c
  mongocEntityCreate.c
  mongocEntityBulkCreate.c
  mongocEntityBulkUpdate.c
  mongocEntityBulkMerge.c
  mongocEntityBulkDelete.c
  mongocIdTable.c
  mongocEntityRetrieve.c
  mongocEntityTypes.c
  mongocEntityQuery.c
  mongocEntityDelete.c
  mongocEntityMerge.c
  mongocEntityReplace.c
  mongocEntityAttrsSet.c
  mongocTypeList.c
  mongocAttrList.c
  mongocGeoIndex.c
  mongocTenantSetup.c
  mongocStorageFormat.c
  mongocHaWatch.c
  mongocVersion.c
  mongocTreeToBson.c
  mongocBsonToTree.c
  mongocDotEscape.c
  mongocTenantDrop.c
  mongocTenantRelease.c
  mongocInjectType.c
  mongocSnapshotCreate.c
  mongocSnapshotQuery.c
  mongocSnapshotUpdate.c
  mongocSnapshotDelete.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/geoMatch.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/dbPluginAbi.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/mongocLog.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/mongocServerVersion.c
)

IF (COR_FEATURE_CONTEXT_HOSTING)
  LIST(APPEND SOURCES mongocContext.c)
ENDIF()

IF (COR_FEATURE_HA_PEERS)
  LIST(APPEND SOURCES mongocHaMember.c)
ENDIF()

IF (COR_FEATURE_SUBSCRIPTIONS)
  LIST(APPEND SOURCES
    mongocSubscriptionCreate.c
    mongocSubscriptionRetrieve.c
    mongocSubscriptionQuery.c
    mongocSubscriptionUpdate.c
    mongocSubscriptionReplace.c
    mongocSubscriptionDelete.c
    mongocSubscriptionStatsFlush.c
  )
ENDIF()

IF (COR_FEATURE_REGISTRATIONS)
  LIST(APPEND SOURCES
    mongocRegistrationCreate.c
    mongocRegistrationRetrieve.c
    mongocRegistrationQuery.c
    mongocRegistrationUpdate.c
    mongocRegistrationDelete.c
  )
ENDIF()

IF (COR_FEATURE_HEALTH)
  LIST(APPEND SOURCES mongocPing.c)
ENDIF()

#
# The declared indexes (--dbValueIndexes, DbDriver index*) - served through the q pre-filter (mongocEntityQuery.c):
# without it there is nothing for an index to serve
#
IF (COR_FEATURE_DB_INDEXES AND COR_FEATURE_Q_PREFILTER)
  LIST(APPEND SOURCES mongocIndexes.c)
ENDIF()

#
# The document store (DbDriver doc*) - Service Execution's registrations and executions
#
LIST(APPEND SOURCES mongocDoc.c)

ADD_LIBRARY(mongoc SHARED ${SOURCES})
ADD_DEPENDENCIES(mongoc dbAbiStamp)                 # dbAbiStamp.h - dbPluginAbi

TARGET_COMPILE_DEFINITIONS(mongoc PRIVATE MONGOC_PLUGIN_VERSION="0.1.0")
TARGET_INCLUDE_DIRECTORIES(mongoc PRIVATE ${MONGOC2_INCLUDE_DIRS})
# Plugin .so resolves NGSI-LD/k-lib symbols from the (rdynamic) broker at dlopen.
IF (COR_FEATURE_GEOQ)
  TARGET_LINK_LIBRARIES(mongoc ${MONGOC2_LIBRARIES} geos_c m)
ELSE()
  TARGET_LINK_LIBRARIES(mongoc ${MONGOC2_LIBRARIES} m)       # no geo-queries: shared/geoMatch.c without GEOS
ENDIF()

SET_TARGET_PROPERTIES(mongoc PROPERTIES OUTPUT_NAME "mongoc" PREFIX "")
