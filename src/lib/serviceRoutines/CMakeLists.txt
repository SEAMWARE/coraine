# SPDX-License-Identifier: Apache-2.0
SET(SOURCES
  attrsNotWritten.c
  distWriteFragment.c
  distWriteRespond.c
  attrPathEntityMember.c
  entityTypeSelected.c
  distSubPersist.c
  corNotInThisBuild.c
  subscriptionQExpand.c
  subscriptionPickOmit.c
  endpointCredentialsMask.c
  getBuild.c
  getEntities.c
  entityMapBuild.c
  getEntity.c
  postEntities.c
  deleteEntity.c
  patchEntity.c
  replaceEntity.c
  postEntityAttrs.c
  patchEntityAttrs.c
  purgeEntities.c
  postSnapshot.c
  getSnapshot.c
  deleteSnapshot.c
  ldSnapshotExec.c
  ldSnapshotExecTemporal.c
  ldSnapshotCaptureAsync.c
  ldSnapshotRead.c
  patchSnapshot.c
  cloneSnapshot.c
  purgeSnapshots.c
  getEntityAttr.c
  getEntityAttrValue.c
  patchEntityAttr.c
  putEntityAttr.c
  putEntityAttrValue.c
  deleteEntityAttr.c
  postEntityBatchCreate.c
  postEntityBatchUpdate.c
  postEntityBatchUpsert.c
  postEntityBatchMerge.c
  postEntityBatchDelete.c
  postEntityBatchQuery.c
  getTypes.c
  getType.c
  getAttributes.c
  getAttribute.c
  discoveryIri.c
  getSourceIdentity.c
  getVersion.c
  getEntityTemporal.c
  getEntitiesTemporal.c
  postTemporalEntityBatchQuery.c
  deleteEntityTemporal.c
  deleteEntityTemporalAttr.c
  postEntitiesTemporal.c
  postEntityTemporalAttrs.c
  patchEntityTemporalInstance.c
  deleteEntityTemporalInstance.c
  # ContextBridges and Channels - every build: the routes are registered unconditionally
  getBridges.c
  getBridge.c
  getChannels.c
  getChannel.c
  channelGoalCommon.c
  postChannelGoals.c
  getChannelGoals.c
  getChannelGoal.c
  deleteChannelGoal.c
)

IF (COR_FEATURE_CHANNEL_CRUD)
  LIST(APPEND SOURCES channelCrudCommon.c postChannels.c patchChannel.c deleteChannel.c)
  IF (COR_FEATURE_DATA_CHANNELS)
    LIST(APPEND SOURCES postDataChannels.c patchDataChannel.c deleteDataChannel.c)
  ENDIF()
  IF (COR_FEATURE_ASSET_CHANNELS)
    LIST(APPEND SOURCES postAssetChannels.c patchAssetChannel.c deleteAssetChannel.c)
  ENDIF()
  IF (COR_FEATURE_BRIDGE_CRUD)
    LIST(APPEND SOURCES postBridges.c patchBridge.c deleteBridge.c)
  ENDIF()
ENDIF()

IF (COR_FEATURE_HA_PEERS)
  LIST(APPEND SOURCES postHaMembers.c postHaChanges.c)
ENDIF()

IF (COR_FEATURE_CONTEXT_HOSTING)
  LIST(APPEND SOURCES
    getJsonldContexts.c
    getJsonldContext.c
    postJsonldContexts.c
    deleteJsonldContext.c
  )
ENDIF()

IF (COR_FEATURE_SUBSCRIPTIONS)
  LIST(APPEND SOURCES
    postSubscriptions.c
    getSubscription.c
    getSubscriptions.c
    patchSubscription.c
    deleteSubscription.c
    postExNotification.c
  )
ENDIF()

IF (COR_FEATURE_REGISTRATIONS)
  LIST(APPEND SOURCES
    regConflictCheck.c
    postCsourceRegistration.c
    getCsourceRegistration.c
    getCsourceRegistrations.c
    patchCsourceRegistration.c
    deleteCsourceRegistration.c
    getEntityMap.c
    deleteEntityMap.c
    patchEntityMap.c
    createEntityMap.c
    postEntityMap.c
  )
ENDIF()

IF (COR_FEATURE_SUBSCRIPTIONS AND COR_FEATURE_REGISTRATIONS)
  LIST(APPEND SOURCES
    postCsourceSubscriptions.c
    getCsourceSubscription.c
    getCsourceSubscriptions.c
    patchCsourceSubscription.c
    deleteCsourceSubscription.c
  )
ENDIF()

IF (COR_FEATURE_RESPONSE_BUDGET)
  LIST(APPEND SOURCES
    responseBudget.c
  )
ENDIF()

IF (COR_FEATURE_TEMPORAL_ENTITY_MAP)
  LIST(APPEND SOURCES
    postTemporalEntityMap.c
  )
ENDIF()

IF (COR_FEATURE_TIMEPOINT)
  LIST(APPEND SOURCES
    timepoint.c
  )
ENDIF()

IF (COR_FEATURE_DATA_CHANNELS)
  LIST(APPEND SOURCES
    getDataChannels.c
    getDataChannel.c
  )
ENDIF()

IF (COR_FEATURE_ASSET_CHANNELS)
  LIST(APPEND SOURCES
    getAssetChannels.c
    getAssetChannel.c
  )
ENDIF()

IF (COR_FEATURE_SERVICE_EXECUTION)
  LIST(APPEND SOURCES
    postServiceRegistration.c
    getServiceRegistration.c
    getServiceRegistrations.c
    patchServiceRegistration.c
    deleteServiceRegistration.c
    postEntityService.c
    getEntityServiceExecution.c
    deleteEntityServiceExecution.c
    postServiceExecution.c
    getServiceExecutions.c
    getServiceExecution.c
    patchServiceExecution.c
    serviceExecutor.c
    deleteServiceExecution.c
    postCombinedServiceTemplate.c
    getCombinedServiceTemplate.c
    patchCombinedServiceTemplate.c
    deleteCombinedServiceTemplate.c
  )
ENDIF()

ADD_LIBRARY(serviceRoutines STATIC ${SOURCES})
