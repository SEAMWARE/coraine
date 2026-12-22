# SPDX-License-Identifier: Apache-2.0
SET(SOURCES haInit.c haEventApply.c)

IF (COR_FEATURE_HA_PEERS)
  LIST(APPEND SOURCES haPeers.c)
ENDIF()

ADD_LIBRARY(ha STATIC ${SOURCES})
