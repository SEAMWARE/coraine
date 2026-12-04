# SPDX-License-Identifier: Apache-2.0
FIND_PACKAGE(PkgConfig REQUIRED)
PKG_CHECK_MODULES(MONGOC2 REQUIRED mongoc2)

#
# The current-state plugin's tree <-> BSON conversion, and the geo matcher, compiled in: the two plugins
# are loaded side by side, each with its own copy (dlopen without RTLD_GLOBAL)
#
SET(TROE_MONGOC_SOURCES
  troeMongocGlobals.c
  troeMongocInit.c
  troeMongocDoc.c
  troeMongocWrite.c
  troeMongocWriter.c
  troeMongocRead.c
  troeMongocHistoryWrite.c
  troeMongocRegister.c
  ${CMAKE_SOURCE_DIR}/src/plugins/currentState/mongoc/mongocTreeToBson.c
  ${CMAKE_SOURCE_DIR}/src/plugins/currentState/mongoc/mongocBsonToTree.c
  ${CMAKE_SOURCE_DIR}/src/plugins/currentState/mongoc/mongocDotEscape.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/geoMatch.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/dbPluginAbi.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/mongocLog.c
  ${CMAKE_SOURCE_DIR}/src/plugins/shared/mongocServerVersion.c
)

IF (COR_FEATURE_TIMEPOINT)
  LIST(APPEND TROE_MONGOC_SOURCES troeMongocTimepoint.c)      # the entities at a point in time (/temporal/timepoint/entities)
  LIST(APPEND TROE_MONGOC_SOURCES ${CMAKE_SOURCE_DIR}/src/plugins/shared/dbEntityQuery.c)   # the timepoint query's matching and paging
ENDIF()
IF (COR_FEATURE_DB_INDEXES)
  LIST(APPEND TROE_MONGOC_SOURCES troeMongocValueIndexes.c)    # --troeValueIndexes, /admin/troeIndexes
ENDIF()

ADD_LIBRARY(troeMongoc SHARED ${TROE_MONGOC_SOURCES})
ADD_DEPENDENCIES(troeMongoc dbAbiStamp)             # dbAbiStamp.h - dbPluginAbi
TARGET_INCLUDE_DIRECTORIES(troeMongoc PRIVATE ${MONGOC2_INCLUDE_DIRS})

# The plugin .so resolves the NGSI-LD and lib symbols from the (rdynamic) broker at dlopen
IF (COR_FEATURE_GEOQ)
  TARGET_LINK_LIBRARIES(troeMongoc ${MONGOC2_LIBRARIES} geos_c m)
ELSE()
  TARGET_LINK_LIBRARIES(troeMongoc ${MONGOC2_LIBRARIES} m)  # no geo-queries: shared/geoMatch.c without GEOS
ENDIF()

SET_TARGET_PROPERTIES(troeMongoc PROPERTIES OUTPUT_NAME "mongoc" PREFIX "")
