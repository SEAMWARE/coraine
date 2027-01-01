//
// FILE            ngsildServices.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdlib.h>                              // malloc
#include <string.h>                              // memcpy

#include "corBase/corMemory.h"                     // corMalloc
#include "corRest/CorRestService.h"                // CorRestServiceSimplified, CorRestVerb
#include "corRest/CorRestVerb.h"                   // CorVerbGet, CorVerbPost, CorVerbDelete, CorVerbPatch
#include "corNgsild/ldParams.h"                   // LD_PARAMS_GET_ENTITIES, LD_PARAMS_GET_ENTITY, LD_PARAMS_POST_ENTITIES, LD_PARAMS_DELETE_ENTITY, LD_PARAMS_PATCH_ENTITY
#include "bridge/bridgeServiceSync.h"                  // BRIDGE_PARAM_DDS_SYNC
#include "corNgsild/LdOp.h"                       // LdOp*
#include "corNgsild/ldQueryBodyCheck.h"           // ldQueryBodyCheck

#include "serviceRoutines/getEntities.h"         // getEntities
#include "serviceRoutines/getEntity.h"           // getEntity
#include "serviceRoutines/postEntities.h"        // postEntities
#include "serviceRoutines/deleteEntity.h"        // deleteEntity
#include "serviceRoutines/patchEntity.h"         // patchEntity
#include "serviceRoutines/replaceEntity.h"       // replaceEntity
#include "serviceRoutines/postEntityAttrs.h"     // postEntityAttrs
#include "serviceRoutines/patchEntityAttrs.h"    // patchEntityAttrs
#include "serviceRoutines/purgeEntities.h"       // purgeEntities
#include "serviceRoutines/postSnapshot.h"        // postSnapshot
#include "serviceRoutines/getSnapshot.h"         // getSnapshot
#include "serviceRoutines/deleteSnapshot.h"      // deleteSnapshot
#include "serviceRoutines/patchSnapshot.h"       // patchSnapshot
#include "serviceRoutines/cloneSnapshot.h"       // cloneSnapshot
#include "serviceRoutines/purgeSnapshots.h"      // purgeSnapshots
#include "serviceRoutines/getEntityAttr.h"       // getEntityAttr
#include "serviceRoutines/patchEntityAttr.h"     // patchEntityAttr
#include "serviceRoutines/getEntityAttrValue.h"  // getEntityAttrValue
#include "serviceRoutines/putEntityAttrValue.h"  // putEntityAttrValue
#include "serviceRoutines/putEntityAttr.h"       // putEntityAttr
#include "serviceRoutines/deleteEntityAttr.h"    // deleteEntityAttr
#include "serviceRoutines/getBridges.h"          // getBridges
#include "serviceRoutines/getBridge.h"           // getBridge
#include "serviceRoutines/getChannels.h"         // getChannels
#include "serviceRoutines/getChannel.h"          // getChannel
#if COR_FEATURE_DATA_CHANNELS
#include "serviceRoutines/getDataChannels.h"     // getDataChannels
#include "serviceRoutines/getDataChannel.h"      // getDataChannel
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "serviceRoutines/getAssetChannels.h"    // getAssetChannels
#include "serviceRoutines/getAssetChannel.h"     // getAssetChannel
#endif
#include "serviceRoutines/postChannelGoals.h"    // postChannelGoals
#if COR_FEATURE_CHANNEL_CRUD
#include "serviceRoutines/postChannels.h"        // postChannels
#include "serviceRoutines/patchChannel.h"        // patchChannel
#include "serviceRoutines/deleteChannel.h"       // deleteChannel
#if COR_FEATURE_DATA_CHANNELS
#include "serviceRoutines/postDataChannels.h"    // postDataChannels
#include "serviceRoutines/patchDataChannel.h"    // patchDataChannel
#include "serviceRoutines/deleteDataChannel.h"   // deleteDataChannel
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "serviceRoutines/postAssetChannels.h"   // postAssetChannels
#include "serviceRoutines/patchAssetChannel.h"   // patchAssetChannel
#include "serviceRoutines/deleteAssetChannel.h"  // deleteAssetChannel
#endif
#if COR_FEATURE_BRIDGE_CRUD
#include "serviceRoutines/postBridges.h"         // postBridges
#include "serviceRoutines/patchBridge.h"         // patchBridge
#include "serviceRoutines/deleteBridge.h"        // deleteBridge
#endif
#endif
#if COR_FEATURE_HA_PEERS
#include "serviceRoutines/postHaMembers.h"       // postHaMembers
#include "serviceRoutines/postHaChanges.h"       // postHaChanges
#endif
#include "serviceRoutines/getChannelGoals.h"     // getChannelGoals
#include "serviceRoutines/getChannelGoal.h"      // getChannelGoal
#include "serviceRoutines/deleteChannelGoal.h"   // deleteChannelGoal
#include "serviceRoutines/getTypes.h"            // getTypes
#include "serviceRoutines/getType.h"             // getType
#include "serviceRoutines/getAttributes.h"       // getAttributes
#include "serviceRoutines/getAttribute.h"        // getAttribute
#include "serviceRoutines/postSubscriptions.h"   // postSubscriptions
#include "serviceRoutines/getSubscriptions.h"    // getSubscriptions
#include "serviceRoutines/getSubscription.h"     // getSubscription
#include "serviceRoutines/patchSubscription.h"   // patchSubscription
#include "serviceRoutines/deleteSubscription.h"  // deleteSubscription
#include "serviceRoutines/postExNotification.h"  // postExNotification
#include "serviceRoutines/getJsonldContexts.h"   // getJsonldContexts
#include "serviceRoutines/getJsonldContext.h"    // getJsonldContext
#include "serviceRoutines/postJsonldContexts.h"  // postJsonldContexts
#include "serviceRoutines/deleteJsonldContext.h" // deleteJsonldContext
#include "serviceRoutines/postCsourceRegistration.h"   // postCsourceRegistration
#include "serviceRoutines/getCsourceRegistrations.h"   // getCsourceRegistrations
#include "serviceRoutines/getCsourceRegistration.h"    // getCsourceRegistration
#include "serviceRoutines/patchCsourceRegistration.h"  // patchCsourceRegistration
#include "serviceRoutines/deleteCsourceRegistration.h" // deleteCsourceRegistration
#include "serviceRoutines/postCsourceSubscriptions.h"  // postCsourceSubscriptions
#include "serviceRoutines/getCsourceSubscriptions.h"   // getCsourceSubscriptions
#include "serviceRoutines/getCsourceSubscription.h"    // getCsourceSubscription
#include "serviceRoutines/patchCsourceSubscription.h"  // patchCsourceSubscription
#include "serviceRoutines/deleteCsourceSubscription.h" // deleteCsourceSubscription
#include "serviceRoutines/getEntityMap.h"              // getEntityMap
#include "serviceRoutines/deleteEntityMap.h"           // deleteEntityMap
#include "serviceRoutines/patchEntityMap.h"            // patchEntityMap
#include "serviceRoutines/createEntityMap.h"           // createEntityMap
#include "serviceRoutines/postEntityMap.h"             // postEntityMap
#include "serviceRoutines/postEntityBatchCreate.h"     // postEntityBatchCreate
#include "serviceRoutines/postEntityBatchUpdate.h"     // postEntityBatchUpdate
#include "serviceRoutines/postEntityBatchUpsert.h"     // postEntityBatchUpsert
#include "serviceRoutines/postEntityBatchMerge.h"      // postEntityBatchMerge
#include "serviceRoutines/postEntityBatchDelete.h"     // postEntityBatchDelete
#include "serviceRoutines/postEntityBatchQuery.h"      // postEntityBatchQuery
#include "serviceRoutines/getSourceIdentity.h"         // getSourceIdentity
#include "serviceRoutines/getVersion.h"                // getVersion
#include "serviceRoutines/getBuild.h"                  // getBuild
#if COR_FEATURE_AUTH_METADATA
#include "auth/auth.h"                                 // authResourceMetadata
#endif
#include "serviceRoutines/getEntityTemporal.h"         // getEntityTemporal
#if COR_FEATURE_TIMEPOINT
#include "serviceRoutines/timepoint.h"                 // getEntityTimepoint, getEntitiesTimepoint, postEntityBatchQueryTimepoint
#endif
#include "serviceRoutines/getEntitiesTemporal.h"       // getEntitiesTemporal
#include "serviceRoutines/postTemporalEntityBatchQuery.h" // postTemporalEntityBatchQuery
#if COR_FEATURE_TEMPORAL_ENTITY_MAP
#include "serviceRoutines/postTemporalEntityMap.h"  // postTemporalEntityMap
#endif
#include "serviceRoutines/deleteEntityTemporal.h"      // deleteEntityTemporal
#include "serviceRoutines/deleteEntityTemporalAttr.h"  // deleteEntityTemporalAttr
#include "serviceRoutines/postEntitiesTemporal.h"      // postEntitiesTemporal
#include "serviceRoutines/postEntityTemporalAttrs.h"   // postEntityTemporalAttrs
#include "serviceRoutines/patchEntityTemporalInstance.h"  // patchEntityTemporalInstance
#include "serviceRoutines/deleteEntityTemporalInstance.h" // deleteEntityTemporalInstance

#if COR_FEATURE_SERVICE_EXECUTION
#include "serviceRoutines/postServiceRegistration.h"   // postServiceRegistration
#include "serviceRoutines/getServiceRegistration.h"    // getServiceRegistration
#include "serviceRoutines/getServiceRegistrations.h"   // getServiceRegistrations
#include "serviceRoutines/patchServiceRegistration.h"  // patchServiceRegistration
#include "serviceRoutines/deleteServiceRegistration.h" // deleteServiceRegistration
#include "serviceRoutines/postEntityService.h"            // postEntityService
#include "serviceRoutines/getEntityServiceExecution.h"    // getEntityServiceExecution
#include "serviceRoutines/deleteEntityServiceExecution.h" // deleteEntityServiceExecution
#include "serviceRoutines/postServiceExecution.h"         // postServiceExecution
#include "serviceRoutines/getServiceExecutions.h"         // getServiceExecutions
#include "serviceRoutines/getServiceExecution.h"          // getServiceExecution
#include "serviceRoutines/patchServiceExecution.h"        // patchServiceExecution
#include "serviceRoutines/serviceExecutor.h"            // postServiceExecutor, deleteServiceExecutor
#include "serviceRoutines/deleteServiceExecution.h"       // deleteServiceExecution
#include "serviceRoutines/postCombinedServiceTemplate.h"   // postCombinedServiceTemplate
#include "serviceRoutines/getCombinedServiceTemplate.h"    // getCombinedServiceTemplate
#include "serviceRoutines/patchCombinedServiceTemplate.h"  // patchCombinedServiceTemplate
#include "serviceRoutines/deleteCombinedServiceTemplate.h" // deleteCombinedServiceTemplate
#endif
#include "serviceExecution/seRequest.h"                 // SE_PARAM_* - the bits exist in every build
#include "serviceRoutines/corNotInThisBuild.h"   // corNotInThisBuild

#include "plugin/ApiPlugin.h"                    // ApiPlugin, apiPlugins, apiPluginCount

#include "ngsildServices.h"                      // Own interface


// -----------------------------------------------------------------------------
//
// Feature macros - what a compiled-out route looks like in the table below
//
// A route whose feature is OFF keeps its entry but loses its handler: the macro
// DISCARDS its argument, so the handler symbol is never referenced from here
// and its .c can leave the build (src/lib/serviceRoutines/CMakeLists.txt). That
// is what makes the binary actually shrink - gating only the routing would keep
// every handler linked in.
//
// The entry stays so that the URL still MATCHES, and the answer is 501 rather
// than the 404 an absent route would give. See corNotInThisBuild.h for why.
//
#if COR_FEATURE_REGISTRATIONS
#  define REGS(handler)   handler
#else
#  define REGS(handler)   corNotInThisBuild
#endif



//
// TEMPORAL_MAP_PARAMS - Query Temporal Evolution of Entities with an EntityMap: entityMap (=true: one made, the
// first page served from it; =<id>: a page of it - the NGSILD-EntityMap request header the same), entityMapLifetime
// and splitEntities (TS 104-176 table 8.2.3.1-1). Not in this build: refused as any unknown parameter is
//
#if COR_FEATURE_TEMPORAL_ENTITY_MAP
#  define TEMPORAL_MAP_PARAMS   (LD_PARAM_ENTITY_MAP | LD_PARAM_ENTITY_MAP_LIFETIME | LD_PARAM_SPLIT_ENTITIES)
#else
#  define TEMPORAL_MAP_PARAMS   0
#endif

#if COR_FEATURE_SERVICE_EXECUTION
#  define SVCX(handler)   handler
#else
#  define SVCX(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_SUBSCRIPTIONS
#  define SUBS(handler)   handler
#else
#  define SUBS(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_CONTEXT_HOSTING
#  define CTXH(handler)   handler
#else
#  define CTXH(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_DATA_CHANNELS
#  define DCHN(handler)   handler
#else
#  define DCHN(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_CHANNEL_CRUD
#  define CHCR(handler)   handler
#else
#  define CHCR(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_BRIDGE_CRUD
#  define BRCR(handler)   handler
#else
#  define BRCR(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_CHANNEL_CRUD && COR_FEATURE_DATA_CHANNELS
#  define DCCR(handler)   handler
#else
#  define DCCR(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_CHANNEL_CRUD && COR_FEATURE_ASSET_CHANNELS
#  define ACCR(handler)   handler
#else
#  define ACCR(handler)   corNotInThisBuild
#endif

#if COR_FEATURE_ASSET_CHANNELS
#  define ACHN(handler)   handler
#else
#  define ACHN(handler)   corNotInThisBuild
#endif

//
// Context Source Registration Subscriptions are subscriptions ON registrations,
// so they need both features - as does the CMakeLists that builds them.
//
#if COR_FEATURE_HA_PEERS
#  define HAP(handler)    handler
#else
#  define HAP(handler)    corNotInThisBuild
#endif

#if COR_FEATURE_REGISTRATIONS && COR_FEATURE_SUBSCRIPTIONS
#  define CSUBS(handler)  handler
#else
#  define CSUBS(handler)  corNotInThisBuild
#endif



// -----------------------------------------------------------------------------
//
// ngsildCoreServices - flat array of core NGSI-LD services
//
CorRestServiceSimplified ngsildCoreServices[] =
{
  // Service Execution - the entity's services, before every /entities/* route
  { CorVerbPost,   "/ngsi-ld/v1/entities/*/services/*",   SVCX(postEntityService),            0,                                    LdOpInvokeService },
  { CorVerbGet,    "/ngsi-ld/v1/entities/*/services/*/*", SVCX(getEntityServiceExecution),    LD_PARAM_OPTIONS | LD_PARAM_SYSATTRS, LdOpNone          },
  { CorVerbDelete, "/ngsi-ld/v1/entities/*/services/*/*", SVCX(deleteEntityServiceExecution), 0,                                    LdOpNone          },

  //
  // An entity's attributes before the entity: the routes are tried in this order, and an entity id that is a URL
  // (https://acme.example/ids/sm/press-17) is one wildcard, '/'s and all - /entities/* would take
  // /entities/https://acme.example/x/attrs/pressure as the entity 'https://acme.example/x/attrs/pressure'.
  // The value-only sub-resource (TS 104-176 § 7.6) precedes /attrs/* so the trailing-literal route wins over
  // the single-attribute route.
  //
  { CorVerbPost,   "/ngsi-ld/v1/entities/*/attrs", postEntityAttrs,  LD_PARAMS_POST_ENTITY_ATTRS,  LdOpAppendAttrs },
  { CorVerbPatch,  "/ngsi-ld/v1/entities/*/attrs", patchEntityAttrs, LD_PARAMS_PATCH_ENTITY_ATTRS, LdOpUpdateAttrs, .supportedExtParams = BRIDGE_PARAM_DDS_SYNC },
  { CorVerbGet,    "/ngsi-ld/v1/entities/*/attrs/*/value", getEntityAttrValue, LD_PARAMS_GET_ENTITY_ATTR,    LdOpRetrieveEntity },
  { CorVerbPut,    "/ngsi-ld/v1/entities/*/attrs/*/value", putEntityAttrValue, LD_PARAMS_PATCH_ENTITY_ATTR | LD_PARAM_DATASETID,  LdOpUpdateAttrs    },
  { CorVerbGet,    "/ngsi-ld/v1/entities/*/attrs/*", getEntityAttr,    LD_PARAMS_GET_ENTITY_ATTR | LD_PARAM_JOIN | LD_PARAM_JOIN_LEVEL,    LdOpRetrieveEntity },
  { CorVerbPatch,  "/ngsi-ld/v1/entities/*/attrs/*", patchEntityAttr,  LD_PARAMS_PATCH_ENTITY_ATTR,  LdOpUpdateAttrs, .supportedExtParams = BRIDGE_PARAM_DDS_SYNC },
  { CorVerbPut,    "/ngsi-ld/v1/entities/*/attrs/*", putEntityAttr,    LD_PARAMS_PUT_ENTITY_ATTR,    LdOpReplaceAttr    },
  { CorVerbDelete, "/ngsi-ld/v1/entities/*/attrs/*", deleteEntityAttr, LD_PARAMS_DELETE_ENTITY_ATTR, LdOpDeleteAttr     },

  { CorVerbGet,    "/ngsi-ld/v1/entities",   getEntities,  LD_PARAMS_GET_ENTITIES, LdOpQueryEntities,  .supportedExtParams = SE_PARAM_INCLUDE_SERVICES | SE_PARAM_SERVICE_DETAILS | GET_ENTITIES_PARAM_PAGE },
  { CorVerbGet,    "/ngsi-ld/v1/entities/*", getEntity,    LD_PARAMS_GET_ENTITY,   LdOpRetrieveEntity, .supportedExtParams = SE_PARAM_INCLUDE_SERVICES | SE_PARAM_SERVICE_DETAILS },
  { CorVerbPost,   "/ngsi-ld/v1/entities",   postEntities, LD_PARAMS_POST_ENTITIES,  LdOpCreateEntity   },
  { CorVerbDelete, "/ngsi-ld/v1/entities/*", deleteEntity, LD_PARAMS_DELETE_ENTITY,  LdOpDeleteEntity   },
  { CorVerbPatch,  "/ngsi-ld/v1/entities/*", patchEntity,  LD_PARAMS_PATCH_ENTITY,   LdOpMergeEntity, .supportedExtParams = BRIDGE_PARAM_DDS_SYNC },
  { CorVerbPut,    "/ngsi-ld/v1/entities/*", replaceEntity, LD_PARAMS_REPLACE_ENTITY, LdOpReplaceEntity },
  { CorVerbDelete, "/ngsi-ld/v1/entities",         purgeEntities,    LD_PARAMS_PURGE_ENTITIES,     LdOpPurgeEntity    },

  // Discovery (§ 10.6.3 – § 10.6.8)
  { CorVerbGet,    "/ngsi-ld/v1/types",            getTypes,         LD_PARAMS_GET_TYPES,          LdOpRetrieveEntityTypes       },
  { CorVerbGet,    "/ngsi-ld/v1/types/*",          getType,          LD_PARAMS_GET_TYPE,           LdOpRetrieveEntityTypeInfo    },
  { CorVerbGet,    "/ngsi-ld/v1/attributes",       getAttributes,    LD_PARAMS_GET_ATTRIBUTES,     LdOpRetrieveAttrTypes         },
  { CorVerbGet,    "/ngsi-ld/v1/attributes/*",     getAttribute,     LD_PARAMS_GET_ATTRIBUTE,      LdOpRetrieveAttrTypeInfo      },

  { CorVerbPost,   "/ngsi-ld/v1/subscriptions",   SUBS(postSubscriptions),   LD_PARAMS_POST_SUBSCRIPTIONS,   LdOpCreateSubscription   },
  { CorVerbGet,    "/ngsi-ld/v1/subscriptions",   SUBS(getSubscriptions),    LD_PARAMS_GET_SUBSCRIPTIONS,    LdOpQuerySubscription    },
  { CorVerbGet,    "/ngsi-ld/v1/subscriptions/*", SUBS(getSubscription),     LD_PARAMS_GET_SUBSCRIPTION,     LdOpRetrieveSubscription },
  { CorVerbPatch,  "/ngsi-ld/v1/subscriptions/*", SUBS(patchSubscription),   LD_PARAMS_PATCH_SUBSCRIPTION,   LdOpUpdateSubscription   },
  { CorVerbDelete, "/ngsi-ld/v1/subscriptions/*", SUBS(deleteSubscription),  LD_PARAMS_DELETE_SUBSCRIPTION,  LdOpDeleteSubscription   },

  // Distributed-subscription notification receiver (§ 10.5.2.4) — invoked
  // by remote Context Sources when a derived sub fires; the body is
  // re-dispatched to the original local sub's notification endpoint.
  { CorVerbPost,   "/ngsi-ld/ex/v1/notifications/*", SUBS(postExNotification), 0, LdOpNone },

  //
  // --high-availability peers - the brokers of an HA group: a broker saying it exists, and the changes another one
  // pushes (doc/high-availability.md). Not for clients - only what the shared database lists as a member is let in,
  // and a change names an item to re-read from that database, nothing more.
  // Their bodies are the brokers' own JSON, not JSON-LD: not expanded (plainJsonBody).
  //
  { CorVerbPost,   "/ngsi-ld/ex/v1/ha/members",       HAP(postHaMembers),     0, LdOpNone, NULL, { .features = { .plainJsonBody = 1 } } },
  { CorVerbPost,   "/ngsi-ld/ex/v1/ha/changes",       HAP(postHaChanges),     0, LdOpNone, NULL, { .features = { .plainJsonBody = 1 } } },

  //
  // ContextBridges and Channels - not in the NGSI-LD API (proposed to ETSI): under /ngsi-ld/ex/v1, as everything
  // not in it. Read-only while every Channel comes from the configuration file.
  //
  { CorVerbGet,    "/ngsi-ld/ex/v1/bridges",          getBridges,  0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/bridges/*",        getBridge,   0, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/ex/v1/bridges",          BRCR(postBridges),  0, LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/ex/v1/bridges/*",        BRCR(patchBridge),  0, LdOpNone },
  { CorVerbDelete, "/ngsi-ld/ex/v1/bridges/*",        BRCR(deleteBridge), 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/channels",         getChannels, 0, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/ex/v1/channels/*/goals",   postChannelGoals,  0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/channels/*/goals",   getChannelGoals,   0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/channels/*/goals/*", getChannelGoal,    0, LdOpNone },
  { CorVerbDelete, "/ngsi-ld/ex/v1/channels/*/goals/*", deleteChannelGoal, 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/channels/*",       getChannel,  0, LdOpNone },     // after its goals: a channel id may be a URL
  { CorVerbPost,   "/ngsi-ld/ex/v1/channels",         CHCR(postChannels),  0, LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/ex/v1/channels/*",       CHCR(patchChannel),  0, LdOpNone },     // after its goals, as GET
  { CorVerbDelete, "/ngsi-ld/ex/v1/channels/*",       CHCR(deleteChannel), 0, LdOpNone },     // after its goals, as GET
  { CorVerbGet,    "/ngsi-ld/ex/v1/dataChannels",     DCHN(getDataChannels), 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/dataChannels/*",   DCHN(getDataChannel),  0, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/ex/v1/dataChannels",     DCCR(postDataChannels),  0, LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/ex/v1/dataChannels/*",   DCCR(patchDataChannel),  0, LdOpNone },
  { CorVerbDelete, "/ngsi-ld/ex/v1/dataChannels/*",   DCCR(deleteDataChannel), 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/assetChannels",    ACHN(getAssetChannels), 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/ex/v1/assetChannels/*",  ACHN(getAssetChannel),  0, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/ex/v1/assetChannels",    ACCR(postAssetChannels),  0, LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/ex/v1/assetChannels/*",  ACCR(patchAssetChannel),  0, LdOpNone },
  { CorVerbDelete, "/ngsi-ld/ex/v1/assetChannels/*",  ACCR(deleteAssetChannel), 0, LdOpNone },

  // The same under /ngsi-ld/v1 - DEPRECATED in 0.11.0 (the paths before ex/): answered as before for this release
  //
  { CorVerbGet,    "/ngsi-ld/v1/bridges",          getBridges,  0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/bridges/*",        getBridge,   0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/channels",         getChannels, 0, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/v1/channels/*/goals",   postChannelGoals,  0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/channels/*/goals",   getChannelGoals,   0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/channels/*/goals/*", getChannelGoal,    0, LdOpNone },
  { CorVerbDelete, "/ngsi-ld/v1/channels/*/goals/*", deleteChannelGoal, 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/channels/*",       getChannel,  0, LdOpNone },     // after its goals: a channel id may be a URL
  { CorVerbGet,    "/ngsi-ld/v1/dataChannels",     DCHN(getDataChannels), 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/dataChannels/*",   DCHN(getDataChannel),  0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/assetChannels",    ACHN(getAssetChannels), 0, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/assetChannels/*",  ACHN(getAssetChannel),  0, LdOpNone },

  { CorVerbGet,    "/ngsi-ld/v1/jsonldContexts",   CTXH(getJsonldContexts), LD_PARAMS_GET_JSONLD_CONTEXTS, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/jsonldContexts/**", CTXH(getJsonldContext), LD_PARAMS_GET_JSONLD_CONTEXT,  LdOpNone },
  { CorVerbPost,   "/ngsi-ld/v1/jsonldContexts",   CTXH(postJsonldContexts),  LD_PARAMS_POST_JSONLD_CONTEXTS,  LdOpNone },
  { CorVerbDelete, "/ngsi-ld/v1/jsonldContexts/**", CTXH(deleteJsonldContext), LD_PARAMS_DELETE_JSONLD_CONTEXT, LdOpNone },

  { CorVerbPost,   "/ngsi-ld/v1/csourceRegistrations",   REGS(postCsourceRegistration),   LD_PARAMS_POST_CSOURCE_REGISTRATIONS, LdOpCreateRegistration   },
  { CorVerbGet,    "/ngsi-ld/v1/csourceRegistrations",   REGS(getCsourceRegistrations),   LD_PARAMS_GET_CSOURCE_REGISTRATIONS,  LdOpQueryRegistration    },
  { CorVerbGet,    "/ngsi-ld/v1/csourceRegistrations/*", REGS(getCsourceRegistration),    LD_PARAMS_GET_CSOURCE_REGISTRATION,   LdOpRetrieveRegistration },
  { CorVerbPatch,  "/ngsi-ld/v1/csourceRegistrations/*", REGS(patchCsourceRegistration),  LD_PARAMS_PATCH_CSOURCE_REGISTRATION, LdOpUpdateRegistration   },
  { CorVerbDelete, "/ngsi-ld/v1/csourceRegistrations/*", REGS(deleteCsourceRegistration), LD_PARAMS_DELETE_CSOURCE_REGISTRATION, LdOpDeleteRegistration  },

  // Context Source Registration Subscriptions (§ 12.4)
  { CorVerbPost,   "/ngsi-ld/v1/csourceSubscriptions",   CSUBS(postCsourceSubscriptions),   LD_PARAMS_POST_CSOURCE_SUBSCRIPTIONS,   LdOpCreateCsourceSubscription   },
  { CorVerbGet,    "/ngsi-ld/v1/csourceSubscriptions",   CSUBS(getCsourceSubscriptions),    LD_PARAMS_GET_CSOURCE_SUBSCRIPTIONS,    LdOpQueryCsourceSubscription    },
  { CorVerbGet,    "/ngsi-ld/v1/csourceSubscriptions/*", CSUBS(getCsourceSubscription),     LD_PARAMS_GET_CSOURCE_SUBSCRIPTION,     LdOpRetrieveCsourceSubscription },
  { CorVerbPatch,  "/ngsi-ld/v1/csourceSubscriptions/*", CSUBS(patchCsourceSubscription),   LD_PARAMS_PATCH_CSOURCE_SUBSCRIPTION,   LdOpUpdateCsourceSubscription   },
  { CorVerbDelete, "/ngsi-ld/v1/csourceSubscriptions/*", CSUBS(deleteCsourceSubscription),  LD_PARAMS_DELETE_CSOURCE_SUBSCRIPTION,  LdOpDeleteCsourceSubscription   },

  // Service Execution (doc/service-execution.md) - Service Registrations
  { CorVerbPost,   "/ngsi-ld/v1/serviceRegistrations",   SVCX(postServiceRegistration),   0,                                                            LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/serviceRegistrations",   SVCX(getServiceRegistrations),   LD_PARAM_TYPE | LD_PARAM_ID | LD_PARAM_OPTIONS | LD_PARAM_SYSATTRS, LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/serviceRegistrations/*", SVCX(getServiceRegistration),    LD_PARAM_OPTIONS | LD_PARAM_SYSATTRS,                          LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/v1/serviceRegistrations/*", SVCX(patchServiceRegistration),  0,                                                            LdOpNone },
  { CorVerbDelete, "/ngsi-ld/v1/serviceRegistrations/*", SVCX(deleteServiceRegistration), 0,                                                            LdOpNone },

  // Service Execution - Combined Service Templates (the report's path, singular)
  { CorVerbPost,   "/ngsi-ld/v1/combinedServiceTemplate",   SVCX(postCombinedServiceTemplate),   0,                                    LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/combinedServiceTemplate/*", SVCX(getCombinedServiceTemplate),    LD_PARAM_OPTIONS | LD_PARAM_SYSATTRS, LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/v1/combinedServiceTemplate/*", SVCX(patchCombinedServiceTemplate),  0,                                    LdOpNone },
  { CorVerbDelete, "/ngsi-ld/v1/combinedServiceTemplate/*", SVCX(deleteCombinedServiceTemplate), 0,                                    LdOpNone },

  // Service Execution - Service Executions
  { CorVerbPost,   "/ngsi-ld/v1/services",   SVCX(postServiceExecution),   0,                                                                                        LdOpNone },
  { CorVerbGet,    "/ngsi-ld/v1/services",   SVCX(getServiceExecutions),   LD_PARAM_OPTIONS | LD_PARAM_SYSATTRS,                                                     LdOpNone, .supportedExtParams = SE_PARAM_SERVICES_QUERY },
  { CorVerbGet,    "/ngsi-ld/v1/services/*", SVCX(getServiceExecution),    LD_PARAM_OPTIONS | LD_PARAM_SYSATTRS,                                                     LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/v1/services/*", SVCX(patchServiceExecution),  0,                                                                                        LdOpNone },
  { CorVerbDelete, "/ngsi-ld/v1/services/*", SVCX(deleteServiceExecution), 0,                                                                                        LdOpNone },
  { CorVerbPost,   "/ngsi-ld/ex/v1/executor/*",   SVCX(postServiceExecutor),   0,                                                                                    LdOpNone, .supportedExtParams = SE_PARAM_REPORT_TO },   // another broker's executor
  { CorVerbDelete, "/ngsi-ld/ex/v1/executor/*/*", SVCX(deleteServiceExecutor), 0,                                                                                    LdOpNone, .supportedExtParams = SE_PARAM_REPORT_TO },

  // EntityMap CRUD (§ 14)
  { CorVerbGet,    "/ngsi-ld/v1/entityMaps",    REGS(createEntityMap), LD_PARAMS_GET_ENTITIES, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/v1/entityMaps",    REGS(postEntityMap),   0,                      LdOpNone, ldQueryBodyCheck },
  { CorVerbGet,    "/ngsi-ld/v1/entityMaps/*",  REGS(getEntityMap),    0,                      LdOpNone },
  { CorVerbDelete, "/ngsi-ld/v1/entityMaps/*",  REGS(deleteEntityMap), 0,                      LdOpNone },
  { CorVerbPatch,  "/ngsi-ld/v1/entityMaps/*",  REGS(patchEntityMap),  0,                      LdOpNone },

  // Batch Operations (§ 10.3.2 – § 10.3.6, § 10.3.5, TS 104-176 § 7.7 – TS 104-176 § 7.11, TS 104-176 § 7.10)
  { CorVerbPost,   "/ngsi-ld/v1/entityOperations/create", postEntityBatchCreate, LD_PARAM_LOCAL,         LdOpBatchCreate, NULL, { .features.entityArrayBody = 1 } },
  { CorVerbPost,   "/ngsi-ld/v1/entityOperations/update", postEntityBatchUpdate, LD_PARAM_OPTIONS | LD_PARAM_LOCAL, LdOpBatchUpdate, NULL, { .features.entityArrayBody = 1 } },
  { CorVerbPost,   "/ngsi-ld/v1/entityOperations/upsert", postEntityBatchUpsert, LD_PARAM_OPTIONS | LD_PARAM_LOCAL, LdOpBatchUpsert, NULL, { .features.entityArrayBody = 1 } },
  { CorVerbPost,   "/ngsi-ld/v1/entityOperations/merge",  postEntityBatchMerge,  LD_PARAM_LOCAL,         LdOpBatchMerge, NULL, { .features.entityArrayBody = 1 } },
  { CorVerbPost,   "/ngsi-ld/v1/entityOperations/delete", postEntityBatchDelete, LD_PARAM_LOCAL,         LdOpBatchDelete },
  { CorVerbPost,   "/ngsi-ld/v1/entityOperations/query",  postEntityBatchQuery,  LD_PARAMS_GET_ENTITIES, LdOpBatchQuery, ldQueryBodyCheck },

  // Context Source Identity (§ 15 / TS 104-176 § 12.2)
  { CorVerbGet,    "/ngsi-ld/v1/info/sourceIdentity", getSourceIdentity, 0, LdOpNone },

  // Broker product / version handshake (non-NGSI-LD).
  { CorVerbGet,    "/version",                  getVersion,        0, LdOpNone },

  // What this deployment IS - features compiled in, plugins built and loaded,
  // and the run-time settings that change what a client gets. Non-NGSI-LD, and
  // outside /admin on purpose: the admin API is itself a compile-time feature,
  // and the endpoint that reports what a build contains must not be one of the
  // things a build can leave out.
  { CorVerbGet,    "/build",                    getBuild,          0, LdOpNone },

#if COR_FEATURE_AUTH_METADATA
  // How a client gets a token the auth plugin takes (RFC 9728) - served without one
  { CorVerbGet,    "/.well-known/oauth-protected-resource", authResourceMetadata, 0, LdOpNone },
#endif

#if COR_FEATURE_TIMEPOINT
  // The entity as it was at a point in time (NGSI-LD v2.1 - timeAt mandatory): the Core API's retrieve and
  // query on the history. Its parameters but the ones whose answer would be today's: entityMap (its pages
  // read the store), join (the linked entities would be today's).
  { CorVerbGet,    "/ngsi-ld/ex/v1/temporal/timepoint/entities/*",               getEntityTimepoint,             TIMEPOINT_PARAMS_GET_ENTITY,   LdOpRetrieveEntityTimepoint },
  { CorVerbGet,    "/ngsi-ld/ex/v1/temporal/timepoint/entities",                 getEntitiesTimepoint,           TIMEPOINT_PARAMS_GET_ENTITIES, LdOpQueryEntityTimepoint },
  { CorVerbPost,   "/ngsi-ld/ex/v1/temporal/timepoint/entityOperations/query",   postEntityBatchQueryTimepoint,  TIMEPOINT_PARAMS_GET_ENTITIES, LdOpQueryEntityTimepoint, ldQueryBodyCheck },
  // DEPRECATED in 0.11.0 - the paths before ex/, answered as before for this release
  { CorVerbGet,    "/ngsi-ld/v1/temporal/timepoint/entities/*",                  getEntityTimepoint,             TIMEPOINT_PARAMS_GET_ENTITY,   LdOpRetrieveEntityTimepoint },
  { CorVerbGet,    "/ngsi-ld/v1/temporal/timepoint/entities",                    getEntitiesTimepoint,           TIMEPOINT_PARAMS_GET_ENTITIES, LdOpQueryEntityTimepoint },
  { CorVerbPost,   "/ngsi-ld/v1/temporal/timepoint/entityOperations/query",      postEntityBatchQueryTimepoint,  TIMEPOINT_PARAMS_GET_ENTITIES, LdOpQueryEntityTimepoint, ldQueryBodyCheck },
#endif

  // Temporal Operations (§ 11.2.2-§ 11.2.7, § 11.3.2, § 11.3.3).
  // More-specific routes first — the router matches in registration order.
  { CorVerbPatch,  "/ngsi-ld/v1/temporal/entities/*/attrs/*/*",      patchEntityTemporalInstance,   0,                                 LdOpUpdateAttrInstanceTemporal },
  { CorVerbDelete, "/ngsi-ld/v1/temporal/entities/*/attrs/*/*",      deleteEntityTemporalInstance,  0,                                 LdOpDeleteAttrInstanceTemporal },
  { CorVerbDelete, "/ngsi-ld/v1/temporal/entities/*/attrs/*",        deleteEntityTemporalAttr,      LD_PARAMS_DELETE_TEMPORAL_ATTR,    LdOpDeleteAttrsTemporal },
  { CorVerbPost,   "/ngsi-ld/v1/temporal/entities/*/attrs",          postEntityTemporalAttrs,       0,                                 LdOpAppendAttrsTemporal },
  { CorVerbGet,    "/ngsi-ld/v1/temporal/entities/*",                getEntityTemporal,             LD_PARAMS_GET_TEMPORAL_ENTITY,     LdOpRetrieveTemporal },
  { CorVerbDelete, "/ngsi-ld/v1/temporal/entities/*",                deleteEntityTemporal,          0,                                 LdOpDeleteTemporal },
  { CorVerbGet,    "/ngsi-ld/v1/temporal/entities",                  getEntitiesTemporal,           LD_PARAMS_QUERY_TEMPORAL_ENTITIES | TEMPORAL_MAP_PARAMS, LdOpQueryTemporal },
  { CorVerbPost,   "/ngsi-ld/v1/temporal/entities",                  postEntitiesTemporal,          0,                                 LdOpUpsertTemporal },
  { CorVerbPost,   "/ngsi-ld/v1/temporal/entityOperations/query",    postTemporalEntityBatchQuery,  LD_PARAMS_QUERY_TEMPORAL_ENTITIES | TEMPORAL_MAP_PARAMS, LdOpQueryTemporal, ldQueryBodyCheck },

#if COR_FEATURE_TEMPORAL_ENTITY_MAP
  // Create EntityMap for Query Temporal Evolution of Entities (TS 104-176 § 11.3, TS 104-175 § 14.6) - a HEAD as the GET
  { CorVerbGet,    "/ngsi-ld/v1/temporal/entityMaps",                REGS(createTemporalEntityMap), LD_PARAMS_QUERY_TEMPORAL_ENTITIES | LD_PARAM_SPLIT_ENTITIES, LdOpNone },
  { CorVerbPost,   "/ngsi-ld/v1/temporal/entityMaps",                REGS(postTemporalEntityMap),   LD_PARAMS_QUERY_TEMPORAL_ENTITIES | LD_PARAM_SPLIT_ENTITIES, LdOpNone, ldQueryBodyCheck },
#endif

  // Snapshots — § 16
  { CorVerbPost,   "/ngsi-ld/v1/snapshots",                          postSnapshot,                  LD_PARAMS_POST_SNAPSHOT,           LdOpCreateSnapshot   },
  { CorVerbGet,    "/ngsi-ld/v1/snapshots/*",                        getSnapshot,                   0,                                 LdOpRetrieveSnapshot },
  { CorVerbDelete, "/ngsi-ld/v1/snapshots/*",                        deleteSnapshot,                0,                                 LdOpDeleteSnapshot   },
  { CorVerbPatch,  "/ngsi-ld/v1/snapshots/*",                        patchSnapshot,                 0,                                 LdOpUpdateSnapshot   },
  { CorVerbPost,   "/ngsi-ld/v1/snapshots/*/clone",                  cloneSnapshot,                 0,                                 LdOpCloneSnapshot    },
  { CorVerbDelete, "/ngsi-ld/v1/snapshots",                          purgeSnapshots,                LD_PARAMS_PURGE_SNAPSHOTS,         LdOpPurgeSnapshots   }
};

int ngsildCoreServiceCount = sizeof(ngsildCoreServices) / sizeof(ngsildCoreServices[0]);



// -----------------------------------------------------------------------------
//
// serviceBuild - build combined flat service array from core + all API plugins
//
// Returns a malloc'd array.  *totalCountP is set to the total number of entries.
//
CorRestServiceSimplified* serviceBuild(int* totalCountP)
{
  //
  // Count total services: core + all API plugins
  //
  int total = ngsildCoreServiceCount;

  for (int i = 0; i < apiPluginCount; i++)
    total += apiPlugins[i].serviceCount;

  //
  // Allocate the combined array
  //
  CorRestServiceSimplified* allServices = (CorRestServiceSimplified*) corMalloc(total * sizeof(CorRestServiceSimplified));
  if (allServices == NULL)
    return NULL;

  //
  // Copy core services
  //
  int offset = 0;
  memcpy(&allServices[offset], ngsildCoreServices, ngsildCoreServiceCount * sizeof(CorRestServiceSimplified));
  offset += ngsildCoreServiceCount;

  //
  // Copy plugin services
  //
  for (int i = 0; i < apiPluginCount; i++)
  {
    ApiPlugin* p = &apiPlugins[i];
    if (p->serviceCount > 0 && p->services != NULL)
    {
      memcpy(&allServices[offset], p->services, p->serviceCount * sizeof(CorRestServiceSimplified));
      offset += p->serviceCount;
    }
  }

  *totalCountP = total;
  return allServices;
}
