//
// FILE            bridgeSampleIn.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stdlib.h>                                   // malloc, free
#include <string.h>                                   // memset, strlen, strcpy, strcat
#include <pthread.h>                                  // pthread_once, pthread_key_create, pthread_setspecific
#include <time.h>                                     // clock_gettime

#include "corBase/corMemory.h"                        // corMalloc
#include "corAlloc/CorAlloc.h"                        // CorAlloc
#include "corAlloc/corAllocBufferInit.h"              // corAllocBufferInit
#include "corAlloc/corAllocBufferReset.h"             // corAllocBufferReset
#include "corAlloc/corAlloc.h"                        // corAlloc
#include "corAlloc/corAllocStrdup.h"                  // corAllocStrdup
#include "corJson/corJsonCreate.h"                    // corJsonCreate
#include "corJson/corJsonParse.h"                     // corJsonParse
#include "corTree/corTreeBuilder.h"                   // corTreeObject, corTreeString, corTreeInteger, corTreeChildAdd
#include "corTree/corTreeLookup.h"                    // corTreeLookup
#include "corTree/corTreeClone.h"                     // corTreeClone
#include "corLog/corLog.h"                            // COR_T, COR_W

#include "corRest/corRest.h"                          // corRest
#include "corNgsild/ldSysTimestamp.h"                 // ldSysTimestampModify
#include "corNgsild/CorNgsild.h"                      // corNgsild, ldDefaultContext
#include "corJsonld/CorLdContext.h"                  // CorLdContext
#include "corJsonld/corLdExpandTree.h"                 // corLdExpandTree
#include "corJsonld/corLdInit.h"                       // corLdCoreContext
#include "corNgsild/ldApiEntityToDbModel.h"           // ldApiEntityToDbModel
#include "corNgsild/LdNormalizeInput.h"                // ldNormalizeInput
#include "corNgsild/ldCheckEntity.h"                   // ldCheckEntity
#include "corNgsild/LdOp.h"                            // LdOpAppendAttrs
#include "corNgsild/ldEntityMerge.h"                  // LdMergeReport
#include "corNgsild/ldSubscriptionNotify.h"           // LdNotifyEntityUpdate
#include "corNgsild/ldHooks.h"                        // corNgsildFallbackRelease
#include "corNgsild/ldNotifyDefer.h"                  // ldNotifyDefer, ldNotifyDispatchPending
#include "corNgsild/ldCsrSubNotify.h"                 // ldCsrSubDispatchPending
#include "corNgsild/ldCheckSubscription.h"            // ldSubEntityTypeExprsRelease
#include "corNgsild/ldTermId.h"                       // ldTermId, CorTerm*

#include "corBridge/BridgeBroker.h"                   // BRIDGE_OK, BRIDGE_NOT_FOUND, BRIDGE_BAD_INPUT
#include "corBridge/corBridge.h"                      // corBridgeKindName

#include "db/DbDriver.h"                              // db, DB_OK
#include "troe/TroeDriver.h"                          // TroeEvent, TroeOpAttrReplaced, troeDispatchPending
#include "troe/troeDispatch.h"                        // troeDeferAttrEvent
#include "bridge/Channel.h"                           // Channel
#include "bridge/channelCache.h"                      // channelLookup, channelLookupByTarget, channelCreate
#include "bridge/bridgeInstance.h"                    // channelHandOver, bridgeInstanceLookup
#include "bridge/channelPrePopulate.h"                 // channelPrePopulate
#include "bridge/bridgeDefaultEntity.h"               // bridgeDefaultEntityGet, bridgeDefaultEntityCreated
#if COR_FEATURE_DATA_CHANNELS
#include "bridge/DataChannel.h"                       // DataChannel
#include "bridge/dataChannelCache.h"                  // dataChannelLookup
#include "bridge/dataChannelRecordIn.h"               // dataChannelRecordIn
#endif
#if COR_FEATURE_ASSET_CHANNELS
#include "bridge/AssetChannel.h"                      // AssetChannel
#include "bridge/assetChannelCache.h"                 // assetChannelLookup
#include "bridge/assetChannelSampleIn.h"              // assetChannelSampleIn
#endif
#include "bridge/bridgeSampleIn.h"                    // Own interface
#include "coraineTraceLevels.h"                       // CtBridge



// -----------------------------------------------------------------------------
//
// BRIDGE_SAMPLE_BUFFER - the per-thread arena a sample is assembled in
//
// Generous, because a sample carries whatever the publisher put on the wire and
// a point cloud is not a temperature. It is a per-thread cost paid once, not
// per sample - and only by a thread that handles a sample: it is allocated at
// the thread's first, not a __thread array. Every thread's static thread-locals
// are zeroed when the thread starts, so an array here cost every thread of the
// process 256 KiB of RAM, request workers and HTTP threads included.
//
#define BRIDGE_SAMPLE_BUFFER (256 * 1024)



// -----------------------------------------------------------------------------
//
// bridgeThreadArenaFree - a plugin thread's end: the arena's blocks given back
//
// A reset frees what the previous sample grew the arena by, so all that is ever held is the LAST
// sample's - nothing, unless it outgrew BRIDGE_SAMPLE_BUFFER. Then the blocks it took are held until
// the thread ends, and nothing else frees them: 1.8 MB definitely lost after one large sample.
//
// false = teardown, once - the thread is ending.
//
static pthread_key_t   arenaKey;
static pthread_once_t  arenaKeyOnce = PTHREAD_ONCE_INIT;
static __thread char*  sampleBuffer = NULL;           // BRIDGE_SAMPLE_BUFFER bytes, the thread's first sample on

static void bridgeThreadArenaFree(void* kaP)
{
  corAllocBufferReset((CorAlloc*) kaP, false);
  free(sampleBuffer);                                 // the destructor runs on the ending thread: its own
  sampleBuffer = NULL;
}

static void arenaKeyCreate(void)
{
  pthread_key_create(&arenaKey, bridgeThreadArenaFree);
}



// -----------------------------------------------------------------------------
//
// bridgeThreadBind - make this plugin thread able to do broker work
//
// A transport runs threads of its own and hands a sample over on one of them.
// The broker did not create that thread, so its thread-locals - corRest.kalloc,
// corRest.corJsonP, corRest.kallocP, corNgsild - are zeroed until somebody sets
// them up. That is this, once per thread, and then a reset per sample.
//
// ⚠️ true = REUSE, and it is not optional. corAllocBufferReset(kaP, false) is the
// TEARDOWN call: it frees the blocks and leaves allocList pointing at them, so
// reaching it a second time on the same arena walks a dangling list and frees
// the same pointers again.
//
void bridgeThreadBind(Tenant* tenantP)
{
  static __thread bool  inited = false;

  if (inited == false)
  {
    sampleBuffer = corMalloc(BRIDGE_SAMPLE_BUFFER);      // NULL: the arena takes 16 KiB blocks from the start

    corAllocBufferInit(&corRest.kalloc, sampleBuffer, (sampleBuffer != NULL)? BRIDGE_SAMPLE_BUFFER : 0, 16 * 1024, NULL, "bridge");
    corRest.corJsonP = corJsonCreate(&corRest.corJson, &corRest.kalloc);
    corRest.kallocP  = &corRest.kalloc;
    inited = true;

    pthread_once(&arenaKeyOnce, arenaKeyCreate);
    pthread_setspecific(arenaKey, &corRest.kalloc);
  }
  else
    corAllocBufferReset(&corRest.kalloc, true);

  //
  // The write runs AS the target's tenant. Not everything downstream takes a
  // tenant as a parameter, and a thread with no request has none.
  //
  corNgsild.tenantP    = tenantP;
  corNgsild.tenantName = (tenantP != NULL) ? tenantP->name : NULL;

  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  corRest.requestStartTime = (uint64_t) ts.tv_sec * 1000000000ULL + (uint64_t) ts.tv_nsec;
}



// -----------------------------------------------------------------------------
//
// attributeFromSample - the payload, as an NGSI-LD Property
//
// The sample IS the value. What a publisher puts on an endpoint is the
// application's own data and the broker does not interpret it - it is stored
// whole, whether that is a number or a nested object.
//
// publishTime becomes observedAt, which is the term the spec already has for
// "when this was observed". A reply's or goal's sub-attribute ALSO gets
// Orion-LD's publishedAt (whole seconds) - its clients read that, and moving
// from Orion-LD is meant to change nothing for them.
//
// ⭐ WITH A subAttrName IT IS THE OTHER WAY AROUND, and that asymmetry is the
// whole of what a reply is. The attribute's value is what was ASKED - a request
// somebody wrote through the API - and it must survive the answer arriving. So
// the payload goes one level down, into a sub-attribute of the name the plugin
// chose, and the value is carried across unchanged.
//
// Which is also why observedAt then belongs to the SUB-attribute alone: the
// reply was observed now, the request was not, and stamping the outer attribute
// would say the value had just been written when nothing had touched it.
//
// @param existingValueP  the attribute's current value, from the store. CLONED
//                        rather than moved: corTreeChildAdd relinks a node into its
//                        new parent and truncates the list it came from, and
//                        that list is a tree the caller still reads.
// @param meta            the transport's curiosities about the payload (ABI 6),
//                        a JSON object text or NULL - see metaAdd
//
static void metaAdd(CorNode* targetP, const char* meta);



// -----------------------------------------------------------------------------
//
// subAttrFrom - a payload as a sub-attribute: a reply, a goal event, a request (ABI 7)
//
// One builder, so that a reply and the request it answers are shaped alike.
//
static CorNode* subAttrFrom(const char* name, CorNode* payloadP, int64_t publishTime, const char* meta)
{
  CorNode* subP = corTreeObject(corRest.kallocP, name);

  corTreeChildAdd(subP, corTreeString(corRest.kallocP, "type", "Property"));
  ldNodeRename(payloadP, (char*) "value");
  corTreeChildAdd(subP, payloadP);

  if (publishTime > 0)
  {
    corTreeChildAdd(subP, corTreeInteger(corRest.kallocP, "observedAt", (long long) publishTime));

    //
    // publishedAt, as Orion-LD writes it on a reply or goal sub-attribute: a
    // Property holding WHOLE seconds since the epoch - it divides the
    // transport's nanoseconds by 10^9. Its clients read it, and until ARISE ends
    // that contract does not change. observedAt, just above, keeps the precision.
    //
    CorNode* publishedAtP = corTreeObject(corRest.kallocP, "publishedAt");

    corTreeChildAdd(publishedAtP, corTreeString(corRest.kallocP, "type", "Property"));
    corTreeChildAdd(publishedAtP, corTreeInteger(corRest.kallocP, "value", (long long) (publishTime / 1000000000LL)));
    corTreeChildAdd(subP, publishedAtP);
  }

  metaAdd(subP, meta);

  return subP;
}

static CorNode* attributeFromSample(const char* attrName,
                                   const char* json,
                                   int64_t     publishTime,
                                   const char* datasetId,
                                   const char* subAttrName,
                                   CorNode*    existingValueP,
                                   const char* meta,
                                   const BridgeSubAttr* requestP)
{
  //
  // ⚠ The request (ABI 7) is copied BEFORE the payload is parsed. corJsonParse works
  // IN PLACE, and nothing says the two are different texts - a transport whose
  // reply is its request may hand the same buffer twice, and parsing the reply
  // first would leave the request's copy made from a buffer already cut up.
  //
  char* requestJson = ((requestP != NULL) && (requestP->json != NULL)) ? corAllocStrdup(&corRest.kalloc, requestP->json) : NULL;

  CorNode* payloadP = corJsonParse(corRest.corJsonP, (char*) json);

  if (payloadP == NULL)
    return NULL;

  CorNode* attrP = corTreeObject(corRest.kallocP, attrName);

  corTreeChildAdd(attrP, corTreeString(corRest.kallocP, "type", "Property"));

  if (subAttrName == NULL)
  {
    ldNodeRename(payloadP, (char*) "value");
    corTreeChildAdd(attrP, payloadP);

    if (publishTime > 0)
      corTreeChildAdd(attrP, corTreeInteger(corRest.kallocP, "observedAt", (long long) publishTime));

    metaAdd(attrP, meta);
  }
  else
  {
    CorNode* valueP = corTreeClone(corRest.kallocP, existingValueP);

    if (valueP == NULL)
      return NULL;

    ldNodeRename(valueP, (char*) "value");
    corTreeChildAdd(attrP, valueP);

    corTreeChildAdd(attrP, subAttrFrom(subAttrName, payloadP, publishTime, meta));

    //
    // ABI 7: the request this answers, beside it, in the same write
    //
    if ((requestP != NULL) && (requestP->name != NULL) && (requestJson != NULL))
    {
      CorNode* requestPayloadP = corJsonParse(corRest.corJsonP, requestJson);

      if (requestPayloadP != NULL)
        corTreeChildAdd(attrP, subAttrFrom(requestP->name, requestPayloadP, requestP->time, requestP->meta));
      else
        COR_W("bridge: the request beside a '%s' reply is not valid JSON - left out", subAttrName);
    }
  }

  //
  // Last, so that removing it in extractDatasetId leaves the rest in the order
  // it was built in - which is the order a GET returns it in.
  //
  if (datasetId != NULL)
    corTreeChildAdd(attrP, corTreeString(corRest.kallocP, "datasetId", (char*) datasetId));

  return attrP;
}



// -----------------------------------------------------------------------------
//
// metaAdd - the transport's curiosities about a payload, as Property sub-attributes (ABI 6)
//
// Each member of meta becomes a Property of that name holding the member's
// value as it is - on the attribute for a sample, on the sub-attribute for a
// reply or a goal event. The names are the plugin's and are not interpreted.
//
// A member never replaces what is already there: "type", "value", observedAt,
// publishedAt the broker wrote - a plugin that happens to use one of those
// names is skipped for it, with a warning, rather than corrupting the attribute.
//
static void metaAdd(CorNode* targetP, const char* meta)
{
  if ((meta == NULL) || (*meta == 0))
    return;

  //
  // ⚠ corJsonParse parses IN PLACE, and meta is the plugin's const text - a copy,
  // in the arena the tree lives in.
  //
  CorNode* metaP = corJsonParse(corRest.corJsonP, corAllocStrdup(&corRest.kalloc, meta));

  if ((metaP == NULL) || (metaP->type != CorObject))
  {
    COR_W("bridge: a payload's meta is not a JSON object - ignored");
    return;
  }

  CorNode* nodeP = metaP->value.head;

  while (nodeP != NULL)
  {
    CorNode* nextP = nodeP->next;
    char*   name  = nodeP->name;

    if (corTreeLookup(targetP, name) != NULL)
      COR_W("bridge: meta member '%s' would replace what is already there - skipped", name);
    else
    {
      CorNode* propP = corTreeObject(corRest.kallocP, name);

      corTreeChildAdd(propP, corTreeString(corRest.kallocP, "type", "Property"));

      corTreeChildRemove(metaP, nodeP);              // unlinked first - corTreeChildAdd truncates the list it came from
      nodeP->next = NULL;
      ldNodeRename(nodeP, (char*) "value");
      corTreeChildAdd(propP, nodeP);

      corTreeChildAdd(targetP, propP);
    }

    nodeP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// attrInstance - what the store currently holds for one instance
//
// The DB model keys an attribute by datasetId - "attr": { "@none": { ... } } -
// so this is two lookups. NULL when the entity, the attribute or that
// particular instance is not there.
//
// The whole instance and not only its value, because everything on it has to
// survive an answer arriving - see instanceCarryOver.
//
static CorNode* attrInstance(Tenant* tenantP, const char* entityId, const char* attrName, const char* datasetId)
{
  CorNode* entityP = NULL;

  if (db.entityRetrieve == NULL)
    return NULL;

  if ((db.entityRetrieve(tenantP, entityId, &entityP) != DB_OK) || (entityP == NULL))
    return NULL;

  CorNode* attrP = corTreeLookup(entityP, attrName);

  if (attrP == NULL)
    return NULL;

  return corTreeLookup(attrP, (datasetId != NULL) ? datasetId : "@none");
}



// -----------------------------------------------------------------------------
//
// instanceCarryOver - keep what the answer did not come to change
//
// ⭐ A REPLY IS AN ADDITION, NOT A REPLACEMENT, and the store's only way to
// write an attribute instance is to replace it. So everything the instance
// already had has to be put back: its unitCode, its observedAt, and any
// sub-attribute somebody wrote alongside the request.
//
// Without this they were all silently dropped the moment an answer arrived -
// the attribute came back holding its value and the reply and nothing else.
//
// ⭐ DONE AFTER THE CONVERSION, WHICH IS WHAT MAKES IT SIMPLE. Both trees are
// then in the DB model, so names are expanded on both sides and comparing them
// works - including for the sub-attribute this arrival is itself writing, whose
// previous value is skipped rather than duplicated. And the members the
// conversion has just written - type, value, createdAt, modifiedAt - are
// skipped for free by the same rule: anything already there stays.
//
static void instanceCarryOver(CorNode* newInstanceP, CorNode* oldInstanceP)
{
  if ((newInstanceP == NULL) || (oldInstanceP == NULL))
    return;

  for (CorNode* childP = oldInstanceP->value.head; childP != NULL; childP = childP->next)
  {
    if (corTreeLookup(newInstanceP, childP->name) != NULL)
      continue;

    CorNode* copyP = corTreeClone(corRest.kallocP, childP);

    if (copyP != NULL)
      corTreeChildAdd(newInstanceP, copyP);
  }
}



// -----------------------------------------------------------------------------
//
// catchAllAttrName - the attribute an unclaimed endpoint names on the catch-all
//
// The endpoint under @vocab, quoted rather than expanded - see sampleIn, where
// the reasons are. The @vocab of whatever context this deployment expands with:
// the default user context when it has one, core otherwise. A user context may
// define its own @vocab, and an endpoint quoted under the wrong one is an
// attribute nobody else names the same way.
//
// In the thread's arena (bridgeThreadBind first). NULL, traced, when there is no @vocab.
//
static char* catchAllAttrName(const char* bridgeName, const char* endpoint)
{
  CorLdContext* coreP = ldDefaultContext(&corRest.kalloc);

  if ((coreP == NULL) || (coreP->vocab == NULL))
  {
    COR_W("bridge '%s': no @vocab to name '%s' under - ignored", bridgeName, endpoint);
    return NULL;
  }

  int   len   = strlen(coreP->vocab) + strlen(endpoint) + 1;
  char* nameP = (char*) corAlloc(&corRest.kalloc, len);

  if (nameP == NULL)
    return NULL;

  strcpy(nameP, coreP->vocab);
  strcat(nameP, endpoint);

  return nameP;
}



// -----------------------------------------------------------------------------
//
// samplesDroppedV - per bridge (the index of bridges[]): samples no Channel claims that would write
// an attribute a Channel already writes. Theirs, not a Channel's - no Channel carried them.
//
static uint64_t samplesDroppedV[BRIDGES_MAX];

static void samplesDroppedCount(const char* bridgeName)
{
  for (int ix = 0; ix < bridgeCount; ix++)
  {
    if ((bridges[ix].alias != NULL) && (strcmp(bridges[ix].alias, bridgeName) == 0))
    {
      __atomic_add_fetch(&samplesDroppedV[ix], 1, __ATOMIC_RELAXED);
      return;
    }
  }

#if COR_FEATURE_BRIDGE_CRUD
  BridgeInstance* biP = bridgeInstanceLookup(bridgeName);

  if (biP != NULL)
    __atomic_add_fetch(&biP->samplesDropped, 1, __ATOMIC_RELAXED);
#endif
}



// -----------------------------------------------------------------------------
//
// bridgeSamplesDropped - for GET /bridges
//
uint64_t bridgeSamplesDropped(const char* bridgeName)
{
  for (int ix = 0; ix < bridgeCount; ix++)
  {
    if ((bridges[ix].alias != NULL) && (strcmp(bridges[ix].alias, bridgeName) == 0))
      return __atomic_load_n(&samplesDroppedV[ix], __ATOMIC_RELAXED);
  }

#if COR_FEATURE_BRIDGE_CRUD
  BridgeInstance* biP = bridgeInstanceLookup(bridgeName);

  if (biP != NULL)
    return __atomic_load_n(&biP->samplesDropped, __ATOMIC_RELAXED);
#endif

  return 0;
}



// -----------------------------------------------------------------------------
//
// sampleIn - the one inbound path, qualified or not
//
// bridgeSampleIn() and bridgeSampleQualifiedIn() are this function with and
// without the two qualifiers. Everything after the attribute has been built is
// identical - the store, the notification, the temporal event, the drain - and
// duplicating it for a reply would have meant two copies of the one piece of
// code in the broker that runs on a thread it did not create.
//
// @param seedJson  a GOAL's request, as text, or NULL. A goal's instance does
//                  not exist until the first event about it arrives - the
//                  broker did not know the goal's alias before that - so this
//                  is the value the instance is created with. Text and not a
//                  tree, because the arena is reset below and it has to be
//                  parsed after that.
// @param goal      the call is about a goal (bridgeGoal.c), which may write an
//                  action Channel's attribute without a sub-attribute: the
//                  null that removes a finished goal's instance.
//
static int sampleIn(const char* bridgeName,
                    const char* endpoint,
                    const char* datasetId,
                    const char* subAttrName,
                    const char* json,
                    int64_t     publishTime,
                    const char* seedJson,
                    bool        goal,
                    const char* meta,
                    const BridgeSubAttr* requestP)
{
  if ((bridgeName == NULL) || (endpoint == NULL) || (json == NULL))
    return BRIDGE_BAD_INPUT;

  Channel*    channelP   = channelLookup(bridgeName, endpoint);
  Tenant*     tenantP    = NULL;
  const char* entityId   = NULL;
  const char* entityType = NULL;
  const char* attrName   = NULL;
  bool        catchAll   = false;

#if COR_FEATURE_DATA_CHANNELS
  //
  // No Channel: perhaps a DataChannel - the sample is then a record, made into entities, and nothing of what
  // follows applies. Looked for only here: an endpoint is a Channel's or a DataChannel's, never both, so a
  // Channel's sample never pays for it
  //
  if (channelP == NULL)
  {
    DataChannel* dcP = dataChannelLookup(bridgeName, endpoint);

    if (dcP != NULL)
    {
      if ((subAttrName != NULL) || (datasetId != NULL) || (goal == true) || (requestP != NULL))
      {
        COR_W("bridge '%s': '%s' is a DataChannel - a reply or a goal event on it is dropped", bridgeName, endpoint);
        return BRIDGE_BAD_INPUT;
      }

      if ((meta != NULL) && (*meta != 0))
        COR_T(CtBridge, "bridge '%s': the meta of a record on DataChannel '%s' is not kept", bridgeName, endpoint);

      return dataChannelRecordIn(dcP, json, publishTime);
    }
  }
#endif

#if COR_FEATURE_ASSET_CHANNELS
  //
  // ... or an AssetChannel - the sample is then a model, or values of it (AssetChannel.h)
  //
  if (channelP == NULL)
  {
    AssetChannel* acP = assetChannelLookup(bridgeName, endpoint);

    if (acP != NULL)
    {
      if ((subAttrName != NULL) || (datasetId != NULL) || (goal == true) || (requestP != NULL))
      {
        COR_W("bridge '%s': '%s' is an AssetChannel - a reply or a goal event on it is dropped", bridgeName, endpoint);
        return BRIDGE_BAD_INPUT;
      }

      return assetChannelSampleIn(acP, json, publishTime);
    }
  }
#endif

  if (channelP != NULL)
  {
    //
    // ⭐ "Outbound only" is a statement about SAMPLES, and a reply is not one.
    //
    // A service Channel is outbound because the broker is the one that asks -
    // that is what being a client means - and the answer coming back is the
    // other half of the very exchange the direction describes. Refusing it here
    // would mean no reply could ever arrive on the only kind of Channel that
    // can produce one.
    //
    // A plain sample on such a Channel is a different matter: nothing on a
    // request/reply endpoint publishes unprompted, so one arriving is a plugin
    // handing over something it has mislabelled, and it is dropped.
    //
    if (channelP->kind == BridgeChannelTopic)
    {
      if (channelP->direction == BridgeDirectionOut)
      {
        COR_T(CtBridge, "sample on '%s' - the channel is outbound only", endpoint);
        return BRIDGE_NOT_FOUND;
      }
    }
    else if ((subAttrName == NULL) && (goal == false))
    {
      COR_T(CtBridge, "unqualified sample on '%s', which is a %s channel - dropped",
            endpoint, corBridgeKindName(channelP->kind));
      return BRIDGE_NOT_FOUND;
    }

    tenantP    = channelP->tenantP;
    entityId   = channelP->entityId;
    entityType = channelP->entityType;
    attrName   = channelP->attrName;
  }
  //
  // Nobody asked for this endpoint. A transport that hands over everything it
  // hears says a great deal the broker was never configured to want, and
  // dropping it is the default - unless this bridge was given a catch-all, in
  // which case the endpoint names its own attribute.
  //
  //
  // ⚠ And a qualified arrival is never a catch-all's. The catch-all shows what
  // a system PUBLISHES; a reply is an answer to something this broker sent, so
  // an unclaimed endpoint delivering one means the Channel that sent the
  // request has gone - not that a new attribute should appear.
  //
  else if ((subAttrName == NULL) && (bridgeDefaultEntityGet(bridgeName, &entityId, &entityType, &tenantP) == true))
    catchAll = true;
  else
  {
    COR_T(CtBridge, "sample on '%s' from bridge '%s' - no channel claims it", endpoint, bridgeName);
    return BRIDGE_NOT_FOUND;
  }

  bridgeThreadBind(tenantP);

  //
  // The endpoint IS the attribute name here, and it is put under @vocab
  // DIRECTLY rather than expanded.
  //
  // ⭐ Expanding it is what the Channel path does, and it is wrong here, twice
  // over. A Channel's attribute is a name a person wrote in a configuration
  // file, meaning it in NGSI-LD; an endpoint is what a foreign system calls
  // one of its own things, and the broker is quoting it, not adopting it.
  //
  //   - Expansion VALIDATES, against the § 5.2.2.3 NGSI-LD Name grammar, and
  //     'rt/chatter' fails it on the slash. Every ROS 2 topic carries one
  //     (ROS prefixes its topics with "rt/"), so the catch-all would refuse
  //     precisely the system it was built to show. The rule is should-level
  //     and is about names the API is asked to accept - this is a name it is
  //     reporting.
  //   - Expansion also LOOKS THE NAME UP, so a topic that happens to be called
  //     'location' would land on the core context's GeoProperty term, with its
  //     value checks, because of what someone else named a topic.
  //
  // ⚠ The consequence, and it is the honest one: such an attribute cannot be
  // addressed through /entities/{id}/attrs/{attr} - a slash is a path
  // separator. It is readable on the entity and it is inbound only anyway, the
  // catch-all being a view of what a system publishes rather than a way to
  // write to it.
  //
  if (catchAll == true)
  {
    char* nameP = catchAllAttrName(bridgeName, endpoint);

    if (nameP == NULL)
      return BRIDGE_BAD_INPUT;

    attrName = nameP;

    //
    // ⚠ And it must not land on an attribute a Channel already writes.
    //
    // The catch-all's entity is its own by default, so this needs a file that
    // pointed defaultEntity at an entity Channels also write, and then an
    // unclaimed endpoint whose name matches one of their attributes. Rare, and
    // silent: the topic's value would overwrite the Channel's, and the
    // attribute's value would depend on which arrived last.
    //
    // That is exactly the collision channelCreate refuses at configuration
    // time ("they would race, and the value would depend on which arrived
    // last"), and the same rule has to hold for a writer the configuration
    // never named. Refused with the same words, in a trace rather than a fatal
    // - this one is a sample arriving, not a broker starting.
    //
    Channel* clashP = channelLookupByTarget(tenantP, entityId, attrName);

    if (clashP != NULL)
    {
      samplesDroppedCount(bridgeName);
      COR_T(CtBridge, "sample on '%s' would write %s/%s, which channel '%s' already writes - dropped",
            endpoint, entityId, attrName, clashP->endpoint);
      return BRIDGE_NOT_FOUND;
    }
  }

  //
  // What the attribute holds right now, which only a qualified arrival needs:
  // a reply is added TO an attribute, not written over it.
  //
  CorNode* existingInstanceP = NULL;
  CorNode* existingValueP    = NULL;

  if (subAttrName != NULL)
  {
    existingInstanceP = attrInstance(tenantP, entityId, attrName, datasetId);
    existingValueP    = (existingInstanceP != NULL) ? corTreeLookup(existingInstanceP, "value") : NULL;

    //
    // A goal's first event: the instance is created here, holding what was
    // asked. It is the one arrival that may make an instance, because the
    // broker sent the goal and knows what it was - the "answer to nothing" below
    // is exactly the case where it does not.
    //
    if ((existingValueP == NULL) && (seedJson != NULL))
    {
      existingValueP    = corJsonParse(corRest.corJsonP, corAllocStrdup(&corRest.kalloc, seedJson));
      existingInstanceP = NULL;

      if (existingValueP == NULL)
        return BRIDGE_BAD_INPUT;
    }

    if (existingValueP == NULL)
    {
      //
      // The instance the answer belongs to is gone - the entity deleted, or the
      // attribute removed, while the exchange was in flight. Saying so is the
      // point: the alternative is an attribute that appears out of nowhere with
      // a reply in it and no record of what was asked.
      //
      COR_W("bridge '%s': '%s' answered on '%s', but %s/%s%s%s no longer holds anything to answer - dropped",
            bridgeName, subAttrName, endpoint, entityId, attrName,
            (datasetId != NULL) ? " dataset " : "", (datasetId != NULL) ? datasetId : "");
      return BRIDGE_NOT_FOUND;
    }
  }

  //
  // ⚠ A COPY, in the arena. corJsonParse parses IN PLACE, and json is the PLUGIN's const text: parsing
  // it there wrote into the plugin's buffer (BridgeBroker.h: the plugin may reuse it the moment the
  // call ends) and crashed on one in read-only memory - a string literal.
  //
  char* jsonCopy = corAllocStrdup(&corRest.kalloc, json);

  if (jsonCopy == NULL)
    return BRIDGE_ERR;

  CorNode* attrP = attributeFromSample(attrName, jsonCopy, publishTime, datasetId, subAttrName, existingValueP, meta, requestP);

  if (attrP == NULL)
  {
    COR_W("bridge '%s': the sample on '%s' is not valid JSON - dropped", bridgeName, endpoint);
    return BRIDGE_BAD_INPUT;
  }

  //
  // A fragment carries its attributes and nothing else. An 'id' in one becomes
  // '_id' in the DB model, and the write then does nothing while answering OK.
  //
  CorNode* fragmentP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(fragmentP, attrP);

  //
  // The catch-all's entity is made here, on the first sample that needs it,
  // because until one arrived there was nothing to say it was needed. A
  // Channel's entity was created at startup from the configuration.
  //
  if ((catchAll == true) && (bridgeDefaultEntityNeedsCreate(bridgeName) == true))
  {
    CorNode* existingP = NULL;

    if ((db.entityRetrieve == NULL) || (db.entityRetrieve(tenantP, entityId, &existingP) != DB_OK) || (existingP == NULL))
    {
      CorNode* entityP = corTreeObject(corRest.kallocP, NULL);

      corTreeChildAdd(entityP, corTreeString(corRest.kallocP, "id", (char*) entityId));
      corTreeChildAdd(entityP, corTreeString(corRest.kallocP, "type", (char*) entityType));

      ldApiEntityToDbModel(entityP, &corRest.kalloc, 0);

      if ((db.entityCreate == NULL) || (db.entityCreate(tenantP, entityId, entityP) != DB_OK))
        COR_W("bridge '%s': could not create the catch-all entity '%s'", bridgeName, entityId);
    }

    //
    // Marked either way. A second attempt would fail for the same reason, and
    // the store below reports it per sample in any case.
    //
    bridgeDefaultEntityCreated(bridgeName);
  }

  //
  // ⚠ EXPAND BEFORE CONVERTING, even though the names are already expanded.
  //
  // Expansion is not only about names: it stamps KJF_* flags onto every node,
  // and ldApiEntityToDbModel reads them to know which member of an attribute is
  // its VALUE. A hand-built tree has flags of zero, so an object-valued
  // Property is mistaken for a set of sub-attributes and gets createdAt and
  // modifiedAt written INSIDE the application's own data - where a GET then
  // returns them as though the publisher had sent them.
  //
  // A scalar value survives that, which is exactly why it has to be said out
  // loud: the bug is invisible until somebody publishes an object.
  //
  corLdExpandTree(fragmentP, corLdCoreContext(), &corRest.kalloc);

  ldApiEntityToDbModel(fragmentP, &corRest.kalloc, 0);

  //
  // And everything the instance already had, which the write below would
  // otherwise replace away. Both trees are in the DB model by now, which is the
  // only point at which their names can be compared.
  //
  if (subAttrName != NULL)
  {
    CorNode* wrapperP = corTreeLookup(fragmentP, attrName);

    if (wrapperP != NULL)
      instanceCarryOver(corTreeLookup(wrapperP, (datasetId != NULL) ? datasetId : "@none"), existingInstanceP);
  }

  //
  // ⭐ Counted BEFORE the write, and taken back if it fails: a reader that sees the value sees it counted.
  // Counted after the dispatches below, a GET /channels could find the attribute written and samplesIn
  // not yet moved (bridge_mqtt, on a CI runner).
  //
  if (channelP != NULL)
    __atomic_add_fetch(&channelP->samplesIn, 1, __ATOMIC_RELAXED);

  //
  // ⚠ The report is NOT optional. The mongoc driver builds its entire $set by
  // walking reportP->changes, so a NULL report writes nothing and returns
  // DB_OK. It is also what subscription matching reads.
  //
  LdMergeReport report = { NULL };
  int           r      = db.entityAttrsSet(tenantP, entityId, fragmentP,
                                           false, corRest.requestStartTime, &report);

  //
  // A Channel made over the API is handed to its bridge BEFORE its entity is pre-populated (a Channel the bridge
  // refuses leaves nothing behind) - and a bridge that samples at once (Modbus polls on the spot) can get here
  // first. Not there yet, then: pre-populated now and written again. A change-only transport would otherwise
  // never send that value again.
  //
  if ((r == DB_NOT_FOUND) && (channelP != NULL) && (__atomic_load_n(&channelP->populated, __ATOMIC_ACQUIRE) == false))
  {
    channelPrePopulate(tenantP);

    report.changes = NULL;
    r = db.entityAttrsSet(tenantP, entityId, fragmentP, false, corRest.requestStartTime, &report);
  }

  if (r != DB_OK)
  {
    //
    // The entity is pre-populated for every Channel (at start, and when a Channel is made), so this is a
    // deployment whose entity was deleted while it was running, not an ordinary first sample.
    //
    COR_W("bridge '%s': could not store the sample from '%s' into %s (%d)",
          bridgeName, endpoint, entityId, r);

    if (channelP != NULL)
      __atomic_sub_fetch(&channelP->samplesIn, 1, __ATOMIC_RELAXED);

    return BRIDGE_ERR;
  }

  //
  // The notification body is the whole entity, not the fragment - a subscriber
  // asked about an entity.
  //
  CorNode* mergedP = NULL;

  if (tenantP->subCacheP != NULL)
  {
    db.entityRetrieve(tenantP, entityId, &mergedP);

    if (mergedP != NULL)
      ldNotifyDefer((LdSubCache*) tenantP->subCacheP, mergedP, LdNotifyEntityUpdate, &report);
  }

  if (troe.attrEvent != NULL || troe.eventList != NULL)
  {
    TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));

    memset(tevP, 0, sizeof(TroeEvent));
    tevP->op             = TroeOpAttrReplaced;
    tevP->tenantP        = tenantP;
    tevP->entityId       = entityId;
    tevP->entityType     = entityType;
    tevP->attrName       = attrName;
    tevP->modifiedAtNs   = corRest.requestStartTime;

    //
    // ⭐ attrSnapshot is what the VALUE is read from, and leaving it NULL is
    // how a sample got a history row saying an attribute was replaced and not
    // saying what with - every v_* column empty in the timescale table.
    //
    // fragmentP is the tree that was just written, dataset-keyed by
    // ldApiEntityToDbModel, which is exactly the shape the plugin walks
    // (extractCols takes the wrapper and reads its first instance). It is in
    // hand already, so this costs nothing: the alternative, a retrieve, is
    // what entitySnapshot below does and it is why that one is conditional.
    //
    tevP->attrSnapshot   = corTreeLookup(fragmentP, attrName);

    //
    // ⚠ And entitySnapshot is NULL when nothing subscribes, because that is
    // the only reason the entity is fetched at all. An attribute event does
    // not need it - the plugin reads attrSnapshot - but it must not be the
    // thing the value depends on, which is what it silently was.
    //
    tevP->entitySnapshot = mergedP;
    troeDeferAttrEvent(tevP);
  }

  //
  // ⭐⭐ AND NOW DRAIN, WHICH NOTHING ELSE WILL.
  //
  // Notification and TRoE are deferred onto queues that brokerPostResponseHook
  // empties once an HTTP response has been sent. A sample has no request behind
  // it and no response ahead of it, so without this the write lands in the
  // store and then nothing notifies and no history is recorded - silently, and
  // looking exactly like a subscription that does not match.
  //
  // Only the queues this write filled. The rest of that hook belongs to a
  // request: metrics count requests, and the expired-entity and registration
  // probes are read-path work.
  //
  ldNotifyDispatchPending();
  ldCsrSubDispatchPending();
  troeDispatchPending();
  ldSubEntityTypeExprsRelease();

  //
  // ⚠ And give back what the queues grew to. This thread has no connection, so
  // its corNgsild is the per-thread fallback, and nothing frees that - a plugin
  // thread that ended took its queues with it, 640 bytes definitely lost in
  // every valgrind run with a bridge.
  //
  corNgsildFallbackRelease();

  if (subAttrName == NULL)
    COR_T(CtBridge, "sample on '%s' -> %s/%s", endpoint, entityId, attrName);
  else
    COR_T(CtBridge, "'%s' on '%s' -> %s/%s.%s", subAttrName, endpoint, entityId, attrName, subAttrName);

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// bridgeReplySubAttr - a reply, as the sub-attribute it is stored as
//
// ⭐ THE ONE WAY A REPLY BECOMES A SUB-ATTRIBUTE, whichever path it takes. An
// asynchronous reply is built, expanded and converted by sampleIn() below; a
// reply a request waited for (ddsSync) is grafted into that request's own
// fragment instead - and the two must be stored identically, or the same answer
// would read differently depending on who asked for it. So this runs the very
// steps sampleIn() runs, on a throwaway attribute, and hands back the part that
// is the reply.
//
// The attribute's value is a placeholder: the caller's fragment has the real
// one, and only the sub-attribute is taken from here.
//
// @return the sub-attribute, in the DB model and unlinked from anything, or
//         NULL when the reply is not valid JSON.
//
CorNode* bridgeReplySubAttr(const char* attrName, const char* subAttrName, const char* json, int64_t publishTime, const char* meta)
{
  //
  // ⚠ corJsonParse parses IN PLACE - every name and string in the tree points into
  // the text it was given. The caller's text is not the request's (a reply that
  // was waited for arrives in a buffer freed as soon as it has been grafted), so
  // the tree gets a copy of its own, in the arena it lives in.
  //
  char*   jsonCopy     = corAllocStrdup(&corRest.kalloc, json);
  CorNode* placeholderP = corTreeString(corRest.kallocP, NULL, "-");
  CorNode* attrP       = attributeFromSample(attrName, jsonCopy, publishTime, NULL, subAttrName, placeholderP, meta, NULL);

  if (attrP == NULL)
    return NULL;

  CorNode* fragmentP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(fragmentP, attrP);

  corLdExpandTree(fragmentP, corLdCoreContext(), &corRest.kalloc);
  ldApiEntityToDbModel(fragmentP, &corRest.kalloc, 0);

  CorNode* wrapperP = corTreeLookup(fragmentP, attrName);
  CorNode* instanceP = (wrapperP != NULL) ? corTreeLookup(wrapperP, "@none") : NULL;

  if (instanceP == NULL)
    return NULL;

  //
  // The reply is the one object in the instance that is not its value - the
  // name it was given has been expanded on the way, so it is found by shape.
  //
  for (CorNode* nodeP = instanceP->value.head; nodeP != NULL; nodeP = nodeP->next)
  {
    if ((nodeP->type == CorObject) && (ldTermId(nodeP) != CorTermValue))
    {
      corTreeChildRemove(instanceP, nodeP);
      nodeP->next = NULL;
      return nodeP;
    }
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// bridgeGoalInstance - a goal's instance, as the request that sent the goal writes it
//
// ⭐ BUILT EXACTLY AS AN EVENT BUILDS IT (sampleIn with a seed): the request as
// the value, parsed from the very text that was sent, and the first event as
// its sub-attribute - through the same expansion and the same conversion. The
// instance a request's write makes and one an event would have made must not
// differ in a single member.
//
CorNode* bridgeGoalInstance(const char* attrName,
                           const char* goalAlias,
                           const char* requestJson,
                           const char* subAttrName,
                           const char* json,
                           int64_t     publishTime,
                           const char* meta)
{
  CorNode* requestP = corJsonParse(corRest.corJsonP, corAllocStrdup(&corRest.kalloc, requestJson));

  if (requestP == NULL)
    return NULL;

  CorNode* attrP;

  if ((subAttrName != NULL) && (json != NULL))
    attrP = attributeFromSample(attrName, corAllocStrdup(&corRest.kalloc, json), publishTime, goalAlias, subAttrName, requestP, meta, NULL);
  else
    attrP = attributeFromSample(attrName, corAllocStrdup(&corRest.kalloc, requestJson), 0, goalAlias, NULL, NULL, NULL, NULL);   // the request as the value, and no more

  if (attrP == NULL)
    return NULL;

  CorNode* fragmentP = corTreeObject(corRest.kallocP, NULL);
  corTreeChildAdd(fragmentP, attrP);

  corLdExpandTree(fragmentP, corLdCoreContext(), &corRest.kalloc);   // ⚠ before the conversion - see sampleIn
  ldApiEntityToDbModel(fragmentP, &corRest.kalloc, 0);

  CorNode* wrapperP = corTreeLookup(fragmentP, attrName);
  CorNode* instanceP = (wrapperP != NULL) ? corTreeLookup(wrapperP, goalAlias) : NULL;

  if (instanceP == NULL)
    return NULL;

  corTreeChildRemove(wrapperP, instanceP);
  instanceP->next = NULL;

  return instanceP;
}



// -----------------------------------------------------------------------------
//
// bridgeSampleIn -
//
int bridgeSampleIn(const char* bridgeName, const char* endpoint, const char* json, int64_t publishTime)
{
  return sampleIn(bridgeName, endpoint, NULL, NULL, json, publishTime, NULL, false, NULL, NULL);
}



// -----------------------------------------------------------------------------
//
// bridgeSampleQualifiedIn -
//
int bridgeSampleQualifiedIn(const char* bridgeName,
                            const char* endpoint,
                            const char* datasetId,
                            const char* subAttrName,
                            const char* json,
                            int64_t     publishTime)
{
  return sampleIn(bridgeName, endpoint, datasetId, subAttrName, json, publishTime, NULL, false, NULL, NULL);
}



// -----------------------------------------------------------------------------
//
// bridgeSampleMetaIn - ABI 6: bridgeSampleIn plus the transport's meta
//
int bridgeSampleMetaIn(const char* bridgeName, const char* endpoint, const char* json, const char* meta, int64_t publishTime)
{
  return sampleIn(bridgeName, endpoint, NULL, NULL, json, publishTime, NULL, false, meta, NULL);
}



// -----------------------------------------------------------------------------
//
// bridgeSampleQualifiedMetaIn - bridgeSampleQualifiedIn plus meta - where a reply nobody waits for lands
//
int bridgeSampleQualifiedMetaIn(const char* bridgeName,
                                const char* endpoint,
                                const char* datasetId,
                                const char* subAttrName,
                                const char* json,
                                const char* meta,
                                int64_t     publishTime,
                                const BridgeSubAttr* requestP)
{
  return sampleIn(bridgeName, endpoint, datasetId, subAttrName, json, publishTime, NULL, false, meta, requestP);
}



// -----------------------------------------------------------------------------
//
// bridgeGoalWrite -
//
int bridgeGoalWrite(const char* bridgeName,
                    const char* endpoint,
                    const char* goalAlias,
                    const char* subAttrName,
                    const char* json,
                    int64_t     publishTime,
                    const char* requestJson,
                    const char* meta)
{
  return sampleIn(bridgeName, endpoint, goalAlias, subAttrName, json, publishTime, requestJson, true, meta, NULL);
}



// -----------------------------------------------------------------------------
//
// bridgeGoalInstanceRemove -
//
// ⭐ EXACTLY WHAT A CLIENT'S  DELETE .../attrs/{attr}?datasetId=<alias>  DOES,
// and not the instance-level null of a PATCH, although that would store the
// same thing. The two differ in what they SAY: a delete is reported as
// attributeDeleted naming the instance, so a watcher's notification carries the
// "urn:ngsi-ld:null" marker for it and the temporal history records a deletion,
// where the null would have been an update that emptied the notification and a
// replace in the history.
//
int bridgeGoalInstanceRemove(const char* bridgeName, const char* endpoint, const char* goalAlias)
{
  Channel* channelP = channelLookup(bridgeName, endpoint);

  if ((channelP == NULL) || (goalAlias == NULL))
    return BRIDGE_NOT_FOUND;

  if ((db.entityRetrieve == NULL) || (db.entityReplace == NULL))
    return BRIDGE_UNSUPPORTED;

  Tenant*     tenantP  = channelP->tenantP;
  const char* entityId = channelP->entityId;
  const char* attrName = channelP->attrName;

  bridgeThreadBind(tenantP);

  CorNode* entityP = NULL;

  if ((db.entityRetrieve(tenantP, entityId, &entityP) != DB_OK) || (entityP == NULL))
    return BRIDGE_NOT_FOUND;

  CorNode* attrP    = corTreeLookup(entityP, attrName);
  CorNode* instanceP = (attrP != NULL) ? corTreeLookup(attrP, goalAlias) : NULL;

  if (instanceP == NULL)
    return BRIDGE_NOT_FOUND;

  CorNode* preSnapshotP = corTreeClone(corRest.kallocP, attrP);

  corTreeChildRemove(attrP, instanceP);

  if (attrP->value.head == NULL)
    corTreeChildRemove(entityP, attrP);

  ldSysTimestampModify(entityP);                     // removing an instance modifies the entity

  CorNode* oldEntityP = NULL;

  if (db.entityReplace(tenantP, entityId, entityP, &oldEntityP) != DB_OK)
  {
    COR_W("bridge '%s': the instance %s of %s/%s could not be removed", bridgeName, goalAlias, entityId, attrName);
    return BRIDGE_ERR;
  }

  if (tenantP->subCacheP != NULL)
  {
    LdMergeReport report;
    CorNode*      entryP  = corTreeObject(corRest.kallocP, NULL);
    CorNode*      dsKeysP = corTreeArray(corRest.kallocP, "datasetIds");

    report.changes = corTreeArray(corRest.kallocP, "changes");

    corTreeChildAdd(dsKeysP, corTreeString(corRest.kallocP, NULL, (char*) goalAlias));
    corTreeChildAdd(entryP, corTreeString(corRest.kallocP, "attr", (char*) attrName));
    corTreeChildAdd(entryP, corTreeString(corRest.kallocP, "reason", "attributeDeleted"));
    corTreeChildAdd(entryP, dsKeysP);

    if (preSnapshotP != NULL)
    {
      CorNode* preValueP = corTreeClone(corRest.kallocP, preSnapshotP);

      ldNodeRename(preValueP, (char*) "preValue");
      corTreeChildAdd(entryP, preValueP);
    }

    corTreeChildAdd(report.changes, entryP);
    ldNotifyDefer((LdSubCache*) tenantP->subCacheP, entityP, LdNotifyEntityUpdate, &report);
  }

  if (troe.attrEvent != NULL || troe.eventList != NULL)
  {
    TroeEvent* tevP = (TroeEvent*) corAlloc(&corRest.kalloc, sizeof(TroeEvent));

    memset(tevP, 0, sizeof(TroeEvent));
    tevP->op             = TroeOpAttrDeleted;
    tevP->tenantP        = tenantP;
    tevP->entityId       = entityId;
    tevP->entityType     = channelP->entityType;
    tevP->attrName       = attrName;
    tevP->datasetId      = goalAlias;                 // the snapshot is the wrapper - it names no instance
    tevP->modifiedAtNs   = corRest.requestStartTime;
    tevP->entitySnapshot = entityP;
    tevP->attrSnapshot   = preSnapshotP;              // the pre-delete wrapper, as a client's delete gives
    troeDeferAttrEvent(tevP);
  }

  //
  // Drained here as sampleIn() drains: there is no request behind this.
  //
  ldNotifyDispatchPending();
  ldCsrSubDispatchPending();
  troeDispatchPending();
  ldSubEntityTypeExprsRelease();
  corNgsildFallbackRelease();                         // this thread's queues - see sampleIn()

  COR_T(CtBridge, "instance %s of %s/%s removed", goalAlias, entityId, attrName);

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// bridgeEndpointDiscoveredIn - BridgeBroker.endpointDiscoveredIn, ABI 8
//
// A service or an action the transport found and no Channel carries gets one,
// on the bridge's catch-all entity, with the endpoint as its attribute - named
// as an unclaimed topic's sample names it. As Orion-LD, whose DDS clients find
// every discovered action on urn:ngsi-ld:dds:default and send it goals there -
// and here a discovered SERVICE is invocable the same way, where Orion-LD only
// lists it. Without a catch-all nothing is made: the configuration then says
// exactly what the broker carries.
//
// ⭐ ITS ATTRIBUTE MUST BE ONE A CLIENT CAN NAME - invoking it IS writing it. A
// namespaced ROS name has a '/', which no NGSI-LD short name can (§ 5.2.2.3,
// refused in the URL, %2F included, and in a body alike). So each '/' becomes
// '_': robot1/navigate is written as robot1_navigate, and the Channel still
// sends to robot1/navigate - the endpoint and the attribute are separate
// fields of it. A catch-all TOPIC keeps its name verbatim: it is only ever
// read (KZ 2026-09-26).
//
// On the plugin's own thread: the Channel is handed back to it (channelAdd)
// before this returns.
//
int bridgeEndpointDiscoveredIn(const char* bridgeName, const char* endpoint, int kind)
{
  if ((bridgeName == NULL) || (endpoint == NULL) || (*endpoint == 0))
    return BRIDGE_BAD_INPUT;

  if ((kind != BridgeChannelService) && (kind != BridgeChannelAction))
    return BRIDGE_BAD_INPUT;

  Channel* carrierP = channelLookup(bridgeName, endpoint);

  if (carrierP != NULL)
  {
    __atomic_store_n(&carrierP->endpointDiscovered, true, __ATOMIC_RELEASE);
    COR_T(CtBridge, "bridge '%s': '%s' discovered - a Channel carries it already", bridgeName, endpoint);
    return BRIDGE_OK;
  }

  const char* entityId   = NULL;
  const char* entityType = NULL;
  Tenant*     tenantP    = NULL;

  if (bridgeDefaultEntityGet(bridgeName, &entityId, &entityType, &tenantP) == false)
  {
    COR_T(CtBridge, "bridge '%s': '%s' discovered - no catch-all to carry it on, left alone", bridgeName, endpoint);
    return BRIDGE_NOT_FOUND;
  }

  bridgeThreadBind(tenantP);

  char* shortName = corAllocStrdup(&corRest.kalloc, endpoint);

  for (char* cP = shortName; *cP != 0; cP++)
  {
    if (*cP == '/')
      *cP = '_';
  }

  char* attrName = catchAllAttrName(bridgeName, shortName);

  if (attrName == NULL)
    return BRIDGE_BAD_INPUT;

  Channel* clashP = NULL;
  int      r      = channelCreate(NULL, bridgeName, endpoint, (BridgeChannelKind) kind, BridgeDirectionOut,
                                  ChannelRetentionMirror, tenantP, entityId, entityType, attrName, &clashP);

  if (r == CHANNEL_DUP_ENDPOINT)            // discovered twice at once - the other made it
    return BRIDGE_OK;

  if (r == CHANNEL_DUP_TARGET)
  {
    COR_W("bridge '%s': '%s' discovered, but '%s' already writes %s/%s - not carried",
          bridgeName, endpoint, (clashP != NULL) ? clashP->endpoint : "?", entityId, attrName);
    return BRIDGE_NOT_FOUND;
  }

  if (r != CHANNEL_OK)
  {
    COR_W("bridge '%s': '%s' discovered, but no Channel could be made for it (%d)", bridgeName, endpoint, r);
    return BRIDGE_ERR;
  }

  //
  // Its attribute, as a configured Channel's at startup: "uninitialized" until
  // used. Only what is missing is added - nothing else on the entity changes.
  //
  channelPrePopulate(tenantP);
  bridgeDefaultEntityCreated(bridgeName);

  //
  // Handed over as any Channel is - channelTypedAdd too, and to a Bridge made over the API (bridge ABI 17)
  //
  r = channelHandOver(bridgeName, endpoint, BridgeChannelTypeChannel, (BridgeChannelKind) kind, BridgeDirectionOut, NULL, "");

  if ((r != BRIDGE_OK) && (r != BRIDGE_UNSUPPORTED))
    COR_W("bridge '%s' would not carry the discovered '%s' (%d)", bridgeName, endpoint, r);

  Channel* newP = channelLookup(bridgeName, endpoint);
  if (newP != NULL)
    __atomic_store_n(&newP->endpointDiscovered, true, __ATOMIC_RELEASE);

  COR_I("bridge '%s': %s '%s' discovered - carried on %s, attribute '%s'",
        bridgeName, (kind == BridgeChannelService) ? "service" : "action", endpoint, entityId, shortName);

  return BRIDGE_OK;
}
