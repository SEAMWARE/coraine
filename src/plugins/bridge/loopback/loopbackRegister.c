//
// FILE            loopbackRegister.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The loopback bridge - a transport that goes nowhere.
//
// It exists so that the bridge seam can be exercised without a transport
// library attached to it. What it carries out through publish() it hands
// straight back in through sampleIn(), from a thread of its own, which is the
// one property of a real bridge that matters to the broker and the one that
// unit-level testing otherwise cannot reach.
//
// It is also the reference a new bridge is written against: every entry point
// in BridgeDriver.h is implemented here, in about a page, with no dependency
// beyond libc and pthreads.
//

#include <pthread.h>                                  // pthread_create, pthread_join, pthread_mutex_*
#include <stdio.h>                                    // snprintf, fopen, fread
#include <ctype.h>                                    // isspace
#include <stdlib.h>                                   // malloc, free
#include <string.h>                                   // strcmp, strdup, memset, strstr, strchr, strlen
#include <unistd.h>                                   // usleep
#include <stdint.h>                                   // uint64_t, int64_t
#include <time.h>                                     // clock_gettime

#include "corBase/corMemory.h"                           // corMalloc, corCalloc, corStrdup
#include "corBase/corStrAppendf.h"                       // corStrAppendf

#include "corLog/corLog.h"                            // COR_E

#include "corBridge/BridgeDriver.h"                   // BridgeDriver, BridgeRegisterFunc
#include "corBridge/BridgeBroker.h"                   // BridgeBroker, BRIDGE_*



// -----------------------------------------------------------------------------
//
// LOOPBACK_CHANNELS_MAX - the endpoints one loopback bridge will carry
//
#define LOOPBACK_CHANNELS_MAX 64



// -----------------------------------------------------------------------------
//
// LoopbackChannel -
//
typedef struct LoopbackChannel
{
  char*            endpoint;
  BridgeDirection  direction;
  bool             inUse;
} LoopbackChannel;



// -----------------------------------------------------------------------------
//
// Module state
//
static const BridgeBroker*  brokerP = NULL;
static LoopbackChannel      channels[LOOPBACK_CHANNELS_MAX];
static pthread_mutex_t      channelMutex = PTHREAD_MUTEX_INITIALIZER;



// -----------------------------------------------------------------------------
//
// Deferred delivery - what makes this a bridge and not a function call
//
// A real transport hands a sample back on a thread the broker knows nothing
// about, and that is the whole risk the seam exists to contain. Calling
// sampleIn() directly from publish() would deliver on the BROKER's own request
// thread and prove nothing at all - the interesting case is precisely the one
// where the caller is a stranger.
//
typedef struct LoopbackSample
{
  char*       endpoint;
  char*       json;
  const char* subAttrName;                            // NULL for a topic's sample; the reply envelope for a service
  uint64_t    token;                                  // the broker's, for a reply somebody waits for; 0 otherwise
  int64_t     dueMs;                                  // not delivered before this (monotonic ms) - see replyDelayMs
  bool        goal;                                   // an event of a goal: goalEventIn, not sampleIn
  int         goalState;                              // BridgeGoalState, for a goal's event
  bool        goalFinal;                              // the goal's last event
  bool        discover;                               // not a payload: "the transport found this endpoint" (ABI 8)
  int         discoverKind;                           // BridgeChannelKind of what was found
  bool        status;                                 // not a payload: the Channel's status, reported (ABI 12, channelStatusIn); json is the reason
  int         statusValue;                            // BridgeChannelStatus
} LoopbackSample;



// -----------------------------------------------------------------------------
//
// LOOPBACK_REPLY - what the loopback calls the answer it gives
//
// ⭐ THE NAME IS THE PLUGIN'S, and this is the whole point of the seam taking
// one. The broker is told "a sub-attribute of this name"; it does not know the
// word, has no branch on it, and a second bridge is free to use another. Here
// it is 'reply', because a transport that goes nowhere has no convention to
// match and the plainest word is the honest one.
//
#define LOOPBACK_REPLY  "reply"



// -----------------------------------------------------------------------------
//
// Goals - what the loopback does with one, per endpoint
//
// "goalMode": { "<endpoint>": "succeed" | "hold" | "progress" | "reject" | "abort" | "stubborn" | "unreachable" | "silent" | "instant" }
//
//   succeed  accepted, one feedback, succeeded, and the result - the goal
//            echoed, as a service's reply is. The default.
//   hold     accepted, and then nothing until it is cancelled - which is how a
//            test gets a goal in flight to cancel
//   progress held, like hold - after one feedback: a goal in flight that has
//            reported progress, for a test to see it (goalFeedback)
//   reject   refused at once. No result, so that event is the final one.
//   abort    accepted, then aborted, with a result
//   stubborn held, like hold - but a cancel cannot be sent, which is how a
//            test gets a failed cancel
//   unreachable  the goal itself cannot be sent - a server that cannot be
//            reached, and so a request that must not write the attribute
//   instant  over with its first and only event: succeeded, with the result -
//            a goal that was never in progress, whose instance is written and
//            removed at once (the broker's goalEndLater)
//   silent   sent, and never answered - not even accepted. The broker gives up
//            after --ddsSyncTimeout and cancels it, which is how a test sees
//            that a goal nobody answered is not left running
//
// The envelope names are the loopback's own, and plain: a transport that goes
// nowhere has no convention to match.
//
#define LOOPBACK_GOAL_STATUS    "status"
#define LOOPBACK_GOAL_FEEDBACK  "feedback"
#define LOOPBACK_GOAL_RESULT    "result"



// -----------------------------------------------------------------------------
//
// loopbackGoalPart - the BridgeGoalPart a payload in this sub-attribute is
//
static int loopbackGoalPart(const char* subAttrName)
{
  if (subAttrName == NULL)                                    return BridgeGoalPartNone;
  if (strcmp(subAttrName, LOOPBACK_GOAL_STATUS)   == 0)       return BridgeGoalPartStatus;
  if (strcmp(subAttrName, LOOPBACK_GOAL_FEEDBACK) == 0)       return BridgeGoalPartFeedback;
  if (strcmp(subAttrName, LOOPBACK_GOAL_RESULT)   == 0)       return BridgeGoalPartResult;

  return BridgeGoalPartNone;
}

typedef struct LoopbackGoalMode
{
  char*  endpoint;
  char*  mode;
} LoopbackGoalMode;

static LoopbackGoalMode  goalModes[LOOPBACK_CHANNELS_MAX];
static int               goalModeCount = 0;



// -----------------------------------------------------------------------------
//
// Topics - what the loopback does with a sample, per endpoint
//
// "topicMode": { "<endpoint>": "accept" | "silent" | "refuse" | "unannounced" }
//
//   accept       published - and handed back in. The default.
//   silent       published, and NOT handed back in - a source that does not
//                report a write back (an AAS server read on a poll, an OPC UA
//                bridge that drops the echo of its own write)
//   refuse       refused as a value that does not fit the topic's type
//                (BRIDGE_BAD_INPUT) - what the DDS plugin answers when the
//                Enabler cannot serialize a sample for a topic it knows
//   unannounced  refused as a sample that cannot be sent at all (BRIDGE_ERR) -
//                the DDS plugin's answer for a topic nobody has announced
//
// The broker publishes BEFORE it stores (DDS first), so either refusal is a
// write that stores nothing.
//
static LoopbackGoalMode  topicModes[LOOPBACK_CHANNELS_MAX];
static int               topicModeCount = 0;

typedef struct LoopbackHeldGoal
{
  char*     endpoint;
  char*     json;
  uint64_t  token;
} LoopbackHeldGoal;

static LoopbackHeldGoal  heldGoals[LOOPBACK_CHANNELS_MAX];
static int               heldGoalCount = 0;
static pthread_mutex_t   heldGoalMutex = PTHREAD_MUTEX_INITIALIZER;

static pthread_t  deliveryThread;
static bool       deliveryRunning = false;

static LoopbackSample  queue[LOOPBACK_CHANNELS_MAX];
static int             queueCount = 0;
static pthread_mutex_t queueMutex = PTHREAD_MUTEX_INITIALIZER;



// -----------------------------------------------------------------------------
//
// loopbackNowMs - a monotonic clock, in milliseconds
//
static int64_t loopbackNowMs(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}



// -----------------------------------------------------------------------------
//
// Reply delays - "replyDelayMs": { "<endpoint>": <ms> } in the bridge config
//
// How late the loopback answers a service, per endpoint, and -1 for never - and, on an action, how
// late a goal's events after its first (a cancel's, and a succeeding goal's end).
//
// ⭐ A TRANSPORT THAT ALWAYS ANSWERS AT ONCE CANNOT TEST A REQUEST THAT WAITS.
// A request that waits for its reply (ddsSync) has two outcomes a test must be
// able to produce on purpose: no answer at all, which has to end in a timeout
// rather than a hang, and an answer that arrives after the requester gave up,
// which must not be written anywhere. A real server produces both by being
// slow or gone; the loopback has to be told to.
//
typedef struct LoopbackReplyDelay
{
  char*  endpoint;
  int    ms;                                          // -1: never answer
} LoopbackReplyDelay;

static LoopbackReplyDelay  replyDelays[LOOPBACK_CHANNELS_MAX];
static int                 replyDelayCount = 0;



// -----------------------------------------------------------------------------
//
// Meta - "meta": { "<endpoint>": "<json object>" } in the bridge config (ABI 6)
//
// What the loopback says ABOUT every payload on that endpoint - a sample, a
// reply, a goal event - the way a real transport hands over its own curiosities
// beside the data. It exists so the broker's side of the meta object can be
// tested without one.
//
typedef struct LoopbackMeta
{
  char*  endpoint;
  char*  meta;
} LoopbackMeta;

static LoopbackMeta  metas[LOOPBACK_CHANNELS_MAX];
static int           metaCount = 0;



// -----------------------------------------------------------------------------
//
// loopbackMeta - the meta configured for this endpoint, or NULL
//
static const char* loopbackMeta(const char* endpoint)
{
  for (int ix = 0; ix < metaCount; ix++)
  {
    if (strcmp(metas[ix].endpoint, endpoint) == 0)
      return metas[ix].meta;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// Request echoes - "echoRequest": { "<endpoint>": "<sub-attribute name>" } (ABI 7)
//
// A reply on that endpoint goes back WITH the request it answers, under that
// sub-attribute, through replyExchangeIn - what a transport that knows its
// requests does (DDS: "request" beside "reply"). The loopback's reply is its
// request, so what was asked is simply the payload again.
//
static LoopbackMeta  statusIns[LOOPBACK_CHANNELS_MAX];   // endpoint -> "statusIn" (loopbackStatusInPair)
static int           statusInCount = 0;
static LoopbackMeta  payloadChecks[LOOPBACK_CHANNELS_MAX];   // endpoint -> "payloadCheck" (loopbackPayloadCheckPair)
static int           payloadCheckCount = 0;
static LoopbackMeta  refuseTypes[3];                     // channel type -> why it is refused ("refuseTypes", ABI 15)
static int           refuseTypeCount = 0;

static LoopbackMeta  echoes[LOOPBACK_CHANNELS_MAX];   // endpoint -> the request's sub-attribute name
static int           echoCount = 0;

static const char* loopbackEchoName(const char* endpoint)
{
  for (int ix = 0; ix < echoCount; ix++)
  {
    if (strcmp(echoes[ix].endpoint, endpoint) == 0)
      return echoes[ix].meta;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// Sample text - "sampleFrom": { "<endpoint>": "literal" | "checkedBuffer" }
//
// Where the text of a sample on that endpoint lives when sampleIn() is handed it. BridgeBroker.h
// says the text is the PLUGIN's and constant: the broker reads it, keeps nothing that points into
// it, and the plugin may reuse it the moment the call returns. These two make that testable:
//
//   literal        the payload is LOOPBACK_LITERAL_SAMPLE, a string literal - read-only memory -
//                  whatever was emitted. A broker that writes into the text dies here.
//   checkedBuffer  the payload is the loopback's own heap buffer, and after the call the loopback
//                  reports what that buffer then holds, as a JSON string, in the sub-attribute
//                  LOOPBACK_BUFFER_AFTER - the text it sent, when nothing wrote into it.
//
// Unsaid, the sample goes in as every other one does.
//
#define LOOPBACK_LITERAL_SAMPLE  "{\"a\": \"hello\", \"b\": [1, 2]}"
#define LOOPBACK_BUFFER_AFTER    "bufferAfter"

static LoopbackMeta  sampleFroms[LOOPBACK_CHANNELS_MAX];   // endpoint -> "literal" | "checkedBuffer"
static int           sampleFromCount = 0;

static const char* loopbackSampleFrom(const char* endpoint)
{
  for (int ix = 0; ix < sampleFromCount; ix++)
  {
    if (strcmp(sampleFroms[ix].endpoint, endpoint) == 0)
      return sampleFroms[ix].meta;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// loopbackReplyDelay - how late to answer on this endpoint (0: at once, -1: never)
//
static int loopbackReplyDelay(const char* endpoint)
{
  for (int ix = 0; ix < replyDelayCount; ix++)
  {
    if (strcmp(replyDelays[ix].endpoint, endpoint) == 0)
      return replyDelays[ix].ms;
  }

  return 0;
}



// -----------------------------------------------------------------------------
//
// loopbackSampleIn - hand a sample in, from where "sampleFrom" says (see sampleFroms)
//
static void loopbackSampleIn(const char* endpoint, char* json)
{
  const char* from = loopbackSampleFrom(endpoint);

  if ((from != NULL) && (strcmp(from, "literal") == 0))
  {
    brokerP->sampleIn("loopback", endpoint, LOOPBACK_LITERAL_SAMPLE, 0);
    return;
  }

  brokerP->sampleIn("loopback", endpoint, json, 0);

  if ((from == NULL) || (strcmp(from, "checkedBuffer") != 0))
    return;

  if ((brokerP->abiVersion < 2) || (brokerP->sampleQualifiedIn == NULL))
  {
    COR_E("loopback: '%s' is checkedBuffer, but the host predates sampleQualifiedIn - not reported", endpoint);
    return;
  }

  //
  // The buffer as it is NOW, as a JSON string: '"' and '\\' escaped, a control character dropped.
  //
  char  after[1024];
  int   ox = 0;

  after[ox++] = '"';
  for (const char* p = json; (*p != 0) && (ox < (int) sizeof(after) - 3); ++p)
  {
    if ((*p == '"') || (*p == '\\'))
      after[ox++] = '\\';
    if ((unsigned char) *p >= 0x20)
      after[ox++] = *p;
  }
  after[ox++] = '"';
  after[ox]   = 0;

  brokerP->sampleQualifiedIn("loopback", endpoint, NULL, LOOPBACK_BUFFER_AFTER, after, 0);
}



// -----------------------------------------------------------------------------
//
// loopbackDelivery - the "network" thread
//
static void* loopbackDelivery(void* vP)
{
  (void) vP;

  while (deliveryRunning == true)
  {
    LoopbackSample sample = { NULL, NULL, NULL, 0, 0, false, 0, false };
    int64_t        now    = loopbackNowMs();

    //
    // The first sample that is DUE, not simply the first one - a reply held
    // back by replyDelayMs must not hold back everything queued behind it.
    //
    pthread_mutex_lock(&queueMutex);
    for (int ix = 0; ix < queueCount; ix++)
    {
      if (queue[ix].dueMs > now)
        continue;

      sample = queue[ix];
      for (int i = ix + 1; i < queueCount; i++)
        queue[i - 1] = queue[i];
      queueCount--;
      break;
    }
    pthread_mutex_unlock(&queueMutex);

    if ((sample.endpoint != NULL) && (sample.status == true))
    {
      if ((brokerP->abiVersion >= 12) && (brokerP->channelStatusIn != NULL))
        brokerP->channelStatusIn("loopback", sample.endpoint, sample.statusValue, (sample.json[0] != 0) ? sample.json : NULL);
      else
        COR_W("loopback: a status for '%s', but the host predates ABI 12 - not reported", sample.endpoint);

      free(sample.endpoint);
      free(sample.json);
    }
    else if ((sample.endpoint != NULL) && (sample.discover == true))
    {
      if ((brokerP->abiVersion >= 8) && (brokerP->endpointDiscoveredIn != NULL))
        brokerP->endpointDiscoveredIn("loopback", sample.endpoint, sample.discoverKind);
      else
        COR_W("loopback: '%s' discovered, but the host predates ABI 8 - not reported", sample.endpoint);

      free(sample.endpoint);
      free(sample.json);
    }
    else if (sample.endpoint != NULL)
    {
      //
      // A reply goes back QUALIFIED - it belongs to the attribute that was
      // written, but it is not that attribute's value. Guarded on the broker's
      // ABI because a host built before services existed has no such entry
      // point, and reading the member to test it would be reading past the end
      // of the struct it allocated.
      //
      //
      // A reply somebody waits for goes back through replyIn(), carrying the
      // broker's token, so that it reaches its own request and no other. ABI 3
      // AND a non-NULL slot, because a host that is not the broker fills in
      // only what it needs.
      //
      //
      // A goal's event carries the token, the goal's names, where it stands and
      // whether it is the last one - ABI 4 and a non-NULL slot, as for replyIn().
      //
      //
      // ABI 6: with a meta configured for the endpoint, and a host that takes
      // it, every payload goes with it
      //
      const char* meta    = loopbackMeta(sample.endpoint);
      bool        useMeta = (meta != NULL) && (brokerP->abiVersion >= 6);

      if (sample.goal == true)
      {
        if ((brokerP->abiVersion >= 4) && (brokerP->goalEventIn != NULL))
        {
          char goalId[32];
          char goalAlias[64];

          snprintf(goalId,    sizeof(goalId),    "%llu", (unsigned long long) sample.token);
          // urn:goal:<id> - the form the DDS plugin gives a goal, so ?goal=<id> finds it here too
          snprintf(goalAlias, sizeof(goalAlias), "urn:goal:%llu", (unsigned long long) sample.token);

          //
          // ABI 5: say which part of the goal the payload is - the loopback's own
          // names say it, and only the plugin can know them
          //
          if ((useMeta == true) && (brokerP->goalEventMetaIn != NULL))
            brokerP->goalEventMetaIn("loopback", sample.endpoint, sample.token, goalId, goalAlias,
                                     sample.goalState, sample.goalFinal, loopbackGoalPart(sample.subAttrName),
                                     sample.subAttrName, sample.json, meta, 0);
          else if ((brokerP->abiVersion >= 5) && (brokerP->goalEventPartIn != NULL))
            brokerP->goalEventPartIn("loopback", sample.endpoint, sample.token, goalId, goalAlias,
                                     sample.goalState, sample.goalFinal, loopbackGoalPart(sample.subAttrName),
                                     sample.subAttrName, sample.json, 0);
          else
            brokerP->goalEventIn("loopback", sample.endpoint, sample.token, goalId, goalAlias,
                                 sample.goalState, sample.goalFinal, sample.subAttrName, sample.json, 0);
        }
        else
          COR_E("loopback: a goal event on '%s' has nowhere to go - the host predates the action contract", sample.endpoint);
      }
      else if ((sample.subAttrName == NULL) && (useMeta == true) && (brokerP->sampleMetaIn != NULL))
        brokerP->sampleMetaIn("loopback", sample.endpoint, sample.json, meta, 0);
      else if (sample.subAttrName == NULL)
        loopbackSampleIn(sample.endpoint, sample.json);
      else if ((loopbackEchoName(sample.endpoint) != NULL) && (brokerP->abiVersion >= 7) && (brokerP->replyExchangeIn != NULL))
        brokerP->replyExchangeIn("loopback", sample.endpoint, sample.token, NULL,
                                 loopbackEchoName(sample.endpoint), sample.json, NULL, 0,
                                 sample.subAttrName, sample.json, meta, 0);
      else if ((useMeta == true) && (brokerP->replyMetaIn != NULL))
        brokerP->replyMetaIn("loopback", sample.endpoint, sample.token, NULL, sample.subAttrName, sample.json, meta, 0);
      else if ((sample.token != 0) && (brokerP->abiVersion >= 3) && (brokerP->replyIn != NULL))
        brokerP->replyIn("loopback", sample.endpoint, sample.token, NULL, sample.subAttrName, sample.json, 0);
      else if ((brokerP->abiVersion >= 2) && (brokerP->sampleQualifiedIn != NULL))
        brokerP->sampleQualifiedIn("loopback", sample.endpoint, NULL, sample.subAttrName, sample.json, 0);
      else
        COR_E("loopback: a reply on '%s' has nowhere to go - the host predates the service contract", sample.endpoint);

      free(sample.endpoint);
      free(sample.json);
    }
    else
      usleep(1000);
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// loopbackChannelLookup - caller holds channelMutex
//
static LoopbackChannel* loopbackChannelLookup(const char* endpoint)
{
  for (int i = 0; i < LOOPBACK_CHANNELS_MAX; i++)
  {
    if ((channels[i].inUse == true) && (strcmp(channels[i].endpoint, endpoint) == 0))
      return &channels[i];
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// loopbackInit -
//
//
// loopbackEmitFile - the file the bridge was given, kept for emitAtStart
//
static char loopbackConfigPath[512];



// -----------------------------------------------------------------------------
//
// loopbackEmitAtStart - queue the samples named in the configuration
//
// The configuration may carry, beside the entity mapping the broker reads,
//
//   "loopback": { "emitAtStart": { "P1": "42", "P2": "{\"x\":1}" } }
//
// and each entry is delivered as though it had arrived on that endpoint - on
// the delivery thread, like any other sample.
//
// This exists because loopback is an instrument, not a transport. Nothing
// publishes on it unless something asks, and testing what the broker does with
// an arriving value should not have to wait for a robot. The parsing is
// deliberately crude - a flat object of string values, found by scanning - so
// that a test bridge does not acquire a JSON dependency of its own.
//
static void loopbackEmitAtStart(void);
static void loopbackEmitLater(void);
static void loopbackDiscoverAtStart(void);
static void loopbackReplyDelaysLoad(void);
static void loopbackMetasLoad(void);
static void loopbackEchoesLoad(void);
static void loopbackSampleFromsLoad(void);
static void loopbackGoalModesLoad(void);
static void loopbackTopicModesLoad(void);
static void loopbackAssetNodesLoad(void);
static void loopbackStatusInsLoad(void);
static void loopbackPayloadChecksLoad(void);
static void loopbackRefuseTypesLoad(void);
static void loopbackHttpListensLoad(void);


static int loopbackInit(const char* configFile, const BridgeBroker* _brokerP)
{
  if (configFile != NULL)
  {
    strncpy(loopbackConfigPath, configFile, sizeof(loopbackConfigPath) - 1);
    loopbackConfigPath[sizeof(loopbackConfigPath) - 1] = 0;
  }
  else
    loopbackConfigPath[0] = 0;

  if (_brokerP == NULL)
    return BRIDGE_ERR;

  brokerP = _brokerP;

  memset(channels, 0, sizeof(channels));

  deliveryRunning = true;
  if (pthread_create(&deliveryThread, NULL, loopbackDelivery, NULL) != 0)
  {
    deliveryRunning = false;
    //
    // COR_E directly, not brokerP->logFunction. A plugin resolves the broker's
    // symbols at dlopen, which is how mongoc and corDB log, and logFunction is
    // for forwarding a TRANSPORT LIBRARY's own log sink - a callback handed
    // file, line, function and severity that has to go somewhere.
    //
    COR_E("unable to start the loopback delivery thread");
    return BRIDGE_ERR;
  }

  loopbackReplyDelaysLoad();
  loopbackMetasLoad();
  loopbackEchoesLoad();
  loopbackSampleFromsLoad();
  loopbackGoalModesLoad();
  loopbackTopicModesLoad();
  loopbackAssetNodesLoad();
  loopbackStatusInsLoad();
  loopbackPayloadChecksLoad();
  loopbackRefuseTypesLoad();
  loopbackHttpListensLoad();
  loopbackEmitAtStart();
  loopbackEmitLater();
  loopbackDiscoverAtStart();

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// loopbackQueue - put a sample on the delivery thread's queue
//
static bool loopbackQueue(const char* endpoint, const char* json, const char* subAttrName, uint64_t token, int delayMs)
{
  bool queued = false;

  pthread_mutex_lock(&queueMutex);
  if (queueCount < LOOPBACK_CHANNELS_MAX)
  {
    queue[queueCount].endpoint    = corStrdup(endpoint);
    queue[queueCount].json        = corStrdup(json);
    queue[queueCount].subAttrName = subAttrName;      // a literal, or NULL - never freed
    queue[queueCount].token       = token;
    queue[queueCount].dueMs       = loopbackNowMs() + delayMs;
    queue[queueCount].goal        = false;              // slots are reused - a goal's event may have been here
    queue[queueCount].goalState   = 0;
    queue[queueCount].goalFinal   = false;
    queue[queueCount].discover    = false;
    queue[queueCount].status      = false;
    queueCount++;
    queued = true;
  }
  pthread_mutex_unlock(&queueMutex);

  return queued;
}



// -----------------------------------------------------------------------------
//
// loopbackDiscoverQueue - queue "this endpoint was found on the bus" (ABI 8)
//
// Through the delivery thread, as a real transport must: the broker calls back
// into the plugin (channelAdd) before endpointDiscoveredIn returns.
//
static bool loopbackDiscoverQueue(const char* endpoint, int kind)
{
  bool queued = false;

  pthread_mutex_lock(&queueMutex);
  if (queueCount < LOOPBACK_CHANNELS_MAX)
  {
    queue[queueCount].endpoint     = corStrdup(endpoint);
    queue[queueCount].json         = corStrdup("");
    queue[queueCount].subAttrName  = NULL;
    queue[queueCount].token        = 0;
    queue[queueCount].dueMs        = loopbackNowMs();
    queue[queueCount].goal         = false;
    queue[queueCount].goalState    = 0;
    queue[queueCount].goalFinal    = false;
    queue[queueCount].discover     = true;
    queue[queueCount].status       = false;
    queue[queueCount].discoverKind = kind;
    queueCount++;
    queued = true;
  }
  pthread_mutex_unlock(&queueMutex);

  return queued;
}



// -----------------------------------------------------------------------------
//
// loopbackStatusQueue - queue a Channel status report (channelStatusIn), due delayMs from now
//
static bool loopbackStatusQueue(const char* endpoint, int status, const char* reason, int delayMs)
{
  bool queued = false;

  pthread_mutex_lock(&queueMutex);
  if (queueCount < LOOPBACK_CHANNELS_MAX)
  {
    queue[queueCount].endpoint     = corStrdup(endpoint);
    queue[queueCount].json         = corStrdup((reason != NULL) ? reason : "");
    queue[queueCount].subAttrName  = NULL;
    queue[queueCount].token        = 0;
    queue[queueCount].dueMs        = loopbackNowMs() + delayMs;
    queue[queueCount].goal         = false;
    queue[queueCount].goalState    = 0;
    queue[queueCount].goalFinal    = false;
    queue[queueCount].discover     = false;
    queue[queueCount].discoverKind = 0;
    queue[queueCount].status       = true;
    queue[queueCount].statusValue  = status;
    queueCount++;
    queued = true;
  }
  pthread_mutex_unlock(&queueMutex);

  return queued;
}



// -----------------------------------------------------------------------------
//
// loopbackGoalEvent - queue one event of a goal
//
static bool loopbackGoalEvent(const char* endpoint, uint64_t token, int state, bool final, const char* subAttrName, const char* json, int delayMs)
{
  bool queued = false;

  pthread_mutex_lock(&queueMutex);
  if (queueCount < LOOPBACK_CHANNELS_MAX)
  {
    queue[queueCount].endpoint    = corStrdup(endpoint);
    queue[queueCount].json        = corStrdup(json);
    queue[queueCount].subAttrName = subAttrName;      // a literal - never freed
    queue[queueCount].token       = token;
    queue[queueCount].dueMs       = loopbackNowMs() + delayMs;
    queue[queueCount].goal        = true;
    queue[queueCount].goalState   = state;
    queue[queueCount].goalFinal   = final;
    queue[queueCount].discover    = false;
    queue[queueCount].status      = false;
    queueCount++;
    queued = true;
  }
  pthread_mutex_unlock(&queueMutex);

  return queued;
}



// -----------------------------------------------------------------------------
//
// loopbackEmitAtStart -
//
static void loopbackConfigPairs(const char* member, void (*pairFunc)(const char* key, const char* value))
{
  if (loopbackConfigPath[0] == 0)
    return;

  FILE* fP = fopen(loopbackConfigPath, "r");
  if (fP == NULL)
    return;

  static char buf[65536];
  size_t      len = fread(buf, 1, sizeof(buf) - 1, fP);
  fclose(fP);
  buf[len] = 0;


  char* emitP = strstr(buf, member);
  if (emitP == NULL)
  {
    return;
  }

  char* p = strchr(emitP, '{');
  if (p == NULL)
    return;
  ++p;

  //
  // "endpoint": <value> pairs until the closing brace. The value is taken
  // verbatim, so a JSON object works as well as a number - it is handed to the
  // broker as the sample's payload and parsed there.
  //
  while (*p != 0 && *p != '}')
  {
    while ((*p != 0) && (*p != '"') && (*p != '}'))
      ++p;
    if (*p != '"')
      break;

    char* keyP = ++p;
    while ((*p != 0) && (*p != '"'))
      ++p;
    if (*p == 0)
      break;
    *p++ = 0;

    while ((*p != 0) && (*p != ':'))
      ++p;
    if (*p == 0)
      break;
    ++p;
    while (isspace((unsigned char) *p))
      ++p;

    char* valP = p;
    int   depth = 0;

    if (*p == '"')
    {
      valP = ++p;
      while ((*p != 0) && (*p != '"'))
        ++p;
    }
    else
    {
      while (*p != 0)
      {
        if ((*p == '{') || (*p == '['))
          ++depth;
        else if ((*p == '}') || (*p == ']'))
        {
          if (depth == 0)
            break;
          --depth;
        }
        else if ((*p == ',') && (depth == 0))
          break;
        ++p;
      }
    }

    //
    // An unquoted value ends where the text does - not at the newline and indentation before the
    // closing brace, which would otherwise travel with it as part of the sample
    //
    char* endP = p;

    if (*p != '"')
    {
      while ((endP > valP) && isspace((unsigned char) endP[-1]))
        --endP;
    }

    char saved = *endP;
    *endP = 0;
    pairFunc(keyP, valP);
    *endP = saved;

    if (*p == '"')
      ++p;
  }
}



// -----------------------------------------------------------------------------
//
// loopbackEmitPair / loopbackEmitAtStart - "emitAtStart": a sample per endpoint
//
static void loopbackEmitPair(const char* endpoint, const char* value)
{
  loopbackQueue(endpoint, value, NULL, 0, 0);
}

static void loopbackEmitAtStart(void)
{
  loopbackConfigPairs("\"emitAtStart\"", loopbackEmitPair);
}



// -----------------------------------------------------------------------------
//
// loopbackEmitLaterPair / loopbackEmitLater - "emitLater": a sample per endpoint, 1.5 s after the start
//
// For what a transport sends after its first word on an endpoint - an AssetChannel's values, after its
// model (emitAtStart)
//
static void loopbackEmitLaterPair(const char* endpoint, const char* value)
{
  loopbackQueue(endpoint, value, NULL, 0, 1500);
}

static void loopbackEmitLater(void)
{
  loopbackConfigPairs("\"emitLater\"", loopbackEmitLaterPair);
}



// -----------------------------------------------------------------------------
//
// loopbackDiscoverPair / loopbackDiscoverAtStart - "discover": { "<endpoint>": "service" | "action" }
//
// What a transport that discovers its bus would report: these endpoints are
// out there (ABI 8, endpointDiscoveredIn). The loopback serves them like any
// other once the broker hands them back (channelAdd).
//
static void loopbackDiscoverPair(const char* endpoint, const char* value)
{
  if (strcmp(value, "service") == 0)
    loopbackDiscoverQueue(endpoint, BridgeChannelService);
  else if (strcmp(value, "action") == 0)
    loopbackDiscoverQueue(endpoint, BridgeChannelAction);
  else
    COR_W("loopback: discover '%s': '%s' is neither 'service' nor 'action' - ignored", endpoint, value);
}

static void loopbackDiscoverAtStart(void)
{
  loopbackConfigPairs("\"discover\"", loopbackDiscoverPair);
}



// -----------------------------------------------------------------------------
//
// loopbackDelayPair / loopbackReplyDelaysLoad - "replyDelayMs", see replyDelays
//
static void loopbackDelayPair(const char* endpoint, const char* value)
{
  if (replyDelayCount >= LOOPBACK_CHANNELS_MAX)
    return;

  replyDelays[replyDelayCount].endpoint = corStrdup(endpoint);
  replyDelays[replyDelayCount].ms       = atoi(value);
  ++replyDelayCount;
}

static void loopbackReplyDelaysLoad(void)
{
  loopbackConfigPairs("\"replyDelayMs\"", loopbackDelayPair);
}



// -----------------------------------------------------------------------------
//
// loopbackMetaPair / loopbackMetasLoad - "meta", see metas
//
static void loopbackMetaPair(const char* endpoint, const char* value)
{
  if (metaCount >= LOOPBACK_CHANNELS_MAX)
    return;

  metas[metaCount].endpoint = corStrdup(endpoint);
  metas[metaCount].meta     = corStrdup(value);
  ++metaCount;
}

static void loopbackMetasLoad(void)
{
  loopbackConfigPairs("\"meta\"", loopbackMetaPair);
}



// -----------------------------------------------------------------------------
//
// loopbackEchoPair / loopbackEchoesLoad - "echoRequest", see echoes
//
static void loopbackEchoPair(const char* endpoint, const char* value)
{
  if (echoCount >= LOOPBACK_CHANNELS_MAX)
    return;

  echoes[echoCount].endpoint = corStrdup(endpoint);
  echoes[echoCount].meta     = corStrdup(value);
  ++echoCount;
}

static void loopbackEchoesLoad(void)
{
  loopbackConfigPairs("\"echoRequest\"", loopbackEchoPair);
}



// -----------------------------------------------------------------------------
//
// loopbackSampleFromPair / loopbackSampleFromsLoad - "sampleFrom", see sampleFroms
//
static void loopbackSampleFromPair(const char* endpoint, const char* value)
{
  if ((strcmp(value, "literal") != 0) && (strcmp(value, "checkedBuffer") != 0))
  {
    COR_W("loopback: sampleFrom '%s': '%s' is neither 'literal' nor 'checkedBuffer' - ignored", endpoint, value);
    return;
  }

  if (sampleFromCount >= LOOPBACK_CHANNELS_MAX)
    return;

  sampleFroms[sampleFromCount].endpoint = corStrdup(endpoint);
  sampleFroms[sampleFromCount].meta     = corStrdup(value);
  ++sampleFromCount;
}

static void loopbackSampleFromsLoad(void)
{
  loopbackConfigPairs("\"sampleFrom\"", loopbackSampleFromPair);
}



// -----------------------------------------------------------------------------
//
// loopbackGoalModePair / loopbackGoalModesLoad - "goalMode", see goalModes
//
static void loopbackGoalModePair(const char* endpoint, const char* value)
{
  if (goalModeCount >= LOOPBACK_CHANNELS_MAX)
    return;

  goalModes[goalModeCount].endpoint = corStrdup(endpoint);
  goalModes[goalModeCount].mode     = corStrdup(value);
  ++goalModeCount;
}

static void loopbackGoalModesLoad(void)
{
  loopbackConfigPairs("\"goalMode\"", loopbackGoalModePair);
}

static const char* loopbackGoalMode(const char* endpoint)
{
  for (int ix = 0; ix < goalModeCount; ix++)
  {
    if (strcmp(goalModes[ix].endpoint, endpoint) == 0)
      return goalModes[ix].mode;
  }

  return "succeed";
}



// -----------------------------------------------------------------------------
//
// loopbackTopicModePair / loopbackTopicModesLoad / loopbackTopicMode - "topicMode", see topicModes
//
static void loopbackTopicModePair(const char* endpoint, const char* value)
{
  if (topicModeCount >= LOOPBACK_CHANNELS_MAX)
    return;

  topicModes[topicModeCount].endpoint = corStrdup(endpoint);
  topicModes[topicModeCount].mode     = corStrdup(value);
  ++topicModeCount;
}

static void loopbackTopicModesLoad(void)
{
  loopbackConfigPairs("\"topicMode\"", loopbackTopicModePair);
}

static const char* loopbackTopicMode(const char* endpoint)
{
  for (int ix = 0; ix < topicModeCount; ix++)
  {
    if (strcmp(topicModes[ix].endpoint, endpoint) == 0)
      return topicModes[ix].mode;
  }

  return "accept";
}



// -----------------------------------------------------------------------------
//
// "assetNodes": { "<node id>": "<model root>" } - the nodes of a model, as a model bridge knows them: a value
// published on one (an AssetChannel's write-back) is handed back in on the model's root, as the node's new
// value - { "values": [ { "id": "<node id>", "value": <json> } ] } - what a server reports once written.
// "topicMode" applies to the node id.
//
static LoopbackGoalMode  assetNodes[LOOPBACK_CHANNELS_MAX];
static int               assetNodeCount = 0;

static void loopbackAssetNodePair(const char* nodeId, const char* root)
{
  if (assetNodeCount >= LOOPBACK_CHANNELS_MAX)
    return;

  assetNodes[assetNodeCount].endpoint = corStrdup(nodeId);
  assetNodes[assetNodeCount].mode     = corStrdup(root);
  ++assetNodeCount;
}

static void loopbackAssetNodesLoad(void)
{
  loopbackConfigPairs("\"assetNodes\"", loopbackAssetNodePair);
}

static const char* loopbackAssetRoot(const char* nodeId)
{
  for (int ix = 0; ix < assetNodeCount; ix++)
  {
    if (strcmp(assetNodes[ix].endpoint, nodeId) == 0)
      return assetNodes[ix].mode;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// loopbackStatusInPair / loopbackStatusInsLoad - "statusIn": what the transport says about a Channel (ABI 12)
//
//   "statusIn": { "P1": "dormant:the peer has no P1;available",
//                 "P2": "refuse:P2 is not on this bus" }
//
// refuse:<reason>   channelAdd reports the Channel dormant with the reason, in the call, and refuses it
// otherwise         a list, ';' between the reports: <available|dormant>[:<reason>]; once the Channel is
//                   added, the first is reported after 2 s, each further one 2 s after the one before
//
static void loopbackStatusInPair(const char* endpoint, const char* value)
{
  if (statusInCount >= LOOPBACK_CHANNELS_MAX)
    return;

  statusIns[statusInCount].endpoint = corStrdup(endpoint);
  statusIns[statusInCount].meta     = corStrdup(value);
  ++statusInCount;
}

static void loopbackStatusInsLoad(void)
{
  loopbackConfigPairs("\"statusIn\"", loopbackStatusInPair);
}

static const char* loopbackStatusIn(const char* endpoint)
{
  for (int ix = 0; ix < statusInCount; ix++)
  {
    if (strcmp(statusIns[ix].endpoint, endpoint) == 0)
      return statusIns[ix].meta;
  }

  return NULL;
}


#if BRIDGE_ABI_VERSION >= 14
// -----------------------------------------------------------------------------
//
// loopbackInventory - what GET /admin/bridges/loopback/inventory answers (ABI 14): the request echoed -
// { "bridge": "loopback", "from": <from|null>, "depth": <n> } - for the tests of the broker's side.
// from "nope": not found; from "down": the transport cannot answer; from "nested": a node as a bridge
// describes one - objects in objects, a modifiedAt - for the answer to be the bridge's JSON as it is
//
static int loopbackInventory(const char* from, int depth, int timeoutMs, char** jsonP, char* errBuf, int errBufLen)
{
  (void) timeoutMs;

  *jsonP = NULL;

  if ((from != NULL) && (strcmp(from, "nope") == 0))
  {
    snprintf(errBuf, errBufLen, "the loopback has no 'nope'");
    return BRIDGE_NOT_FOUND;
  }

  if ((from != NULL) && (strcmp(from, "down") == 0))
  {
    snprintf(errBuf, errBufLen, "the loopback's transport is down");
    return BRIDGE_ERR;
  }

  if ((from != NULL) && (strcmp(from, "nested") == 0))
  {
    *jsonP = corStrdup("{\"bridge\":\"loopback\",\"from\":\"nested\","
                    "\"node\":{\"id\":\"ns=2;s=Press17\",\"browseName\":\"Press17\",\"modifiedAt\":\"2026-10-21T08:00:00.000Z\"},"
                    "\"children\":{\"Temperature\":{\"id\":\"ns=2;s=Press17.Temperature\"}}}");
    return (*jsonP != NULL) ? BRIDGE_OK : BRIDGE_ERR;
  }

  if ((from != NULL) && ((strchr(from, '"') != NULL) || (strchr(from, '\\') != NULL)))
  {
    snprintf(errBuf, errBufLen, "the loopback takes no quote or backslash in 'from'");
    return BRIDGE_NOT_FOUND;
  }

  int   len  = 64 + ((from != NULL) ? strlen(from) : 0);
  char* json = (char*) corMalloc(len);

  if (json == NULL)
    return BRIDGE_ERR;

  if (from != NULL)
    snprintf(json, len, "{\"bridge\":\"loopback\",\"from\":\"%s\",\"depth\":%d}", from, depth);
  else
    snprintf(json, len, "{\"bridge\":\"loopback\",\"from\":null,\"depth\":%d}", depth);

  *jsonP = json;
  return BRIDGE_OK;
}
#endif



// -----------------------------------------------------------------------------
//
// loopbackPayloadCheck - "payloadCheck": what the loopback answers a client's write (ABI 13)
//
//   "payloadCheck": { "P1": "number", "P2": "refuse:P2 takes no writes", "P3": "error" }
//
//   number            a value that is not a JSON number is refused: "'<json>' is not a number (<attribute>)"
//   refuse:<reason>   every value is refused, with the reason
//   error             the check fails (BRIDGE_ERR) - a refusal too: the broker answers 503
//   unnamed endpoint  every value is accepted
//
static void loopbackPayloadCheckPair(const char* endpoint, const char* value)
{
  if (payloadCheckCount >= LOOPBACK_CHANNELS_MAX)
    return;

  payloadChecks[payloadCheckCount].endpoint = corStrdup(endpoint);
  payloadChecks[payloadCheckCount].meta     = corStrdup(value);
  ++payloadCheckCount;
}

static void loopbackPayloadChecksLoad(void)
{
  loopbackConfigPairs("\"payloadCheck\"", loopbackPayloadCheckPair);
}

static int loopbackPayloadCheck(const char* endpoint, const char* attribute, const char* json, char* reasonBuf, int reasonBufLen)
{
  const char* rule = NULL;

  for (int ix = 0; ix < payloadCheckCount; ix++)
  {
    if (strcmp(payloadChecks[ix].endpoint, endpoint) == 0)
      rule = payloadChecks[ix].meta;
  }

  if (rule == NULL)
    return BRIDGE_OK;

  if (strcmp(rule, "error") == 0)
    return BRIDGE_ERR;

  if (strncmp(rule, "refuse:", 7) == 0)
  {
    snprintf(reasonBuf, reasonBufLen, "%s", &rule[7]);
    return BRIDGE_BAD_INPUT;
  }

  if (strcmp(rule, "number") == 0)
  {
    char* endP = NULL;

    strtod(json, &endP);

    if ((endP != json) && (*endP == 0) && (json[0] != '"'))
      return BRIDGE_OK;

    snprintf(reasonBuf, reasonBufLen, "'%s' is not a number (%s)", json, attribute);
    return BRIDGE_BAD_INPUT;
  }

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// loopbackStatusReports - the reports of a "statusIn" list, queued (see loopbackStatusInPair)
//
static void loopbackStatusReports(const char* endpoint, const char* list)
{
  char  buf[1024];
  int   delayMs = 2000;

  snprintf(buf, sizeof(buf), "%s", list);

  char* saveP = NULL;

  for (char* itemP = strtok_r(buf, ";", &saveP); itemP != NULL; itemP = strtok_r(NULL, ";", &saveP))
  {
    char* reason = strchr(itemP, ':');
    if (reason != NULL)
      *reason++ = 0;

    int status;
    if      (strcmp(itemP, "available") == 0) status = BridgeChannelAvailable;
    else if (strcmp(itemP, "dormant")   == 0) status = BridgeChannelDormant;
    else
    {
      COR_W("loopback: statusIn '%s': '%s' is neither 'available' nor 'dormant' - ignored", endpoint, itemP);
      continue;
    }

    loopbackStatusQueue(endpoint, status, reason, delayMs);
    delayMs += 2000;
  }
}



// -----------------------------------------------------------------------------
//
// loopbackClose -
//
// Joins the delivery thread before returning. The broker tears down what
// sampleIn() reaches immediately afterwards, so "stopped" has to mean stopped,
// not asked to stop.
//
static void loopbackClose(void)
{
  if (deliveryRunning == true)
  {
    deliveryRunning = false;
    pthread_join(deliveryThread, NULL);
  }

  pthread_mutex_lock(&queueMutex);
  for (int i = 0; i < queueCount; i++)
  {
    free(queue[i].endpoint);
    free(queue[i].json);
  }
  queueCount = 0;
  pthread_mutex_unlock(&queueMutex);

  pthread_mutex_lock(&channelMutex);
  for (int i = 0; i < LOOPBACK_CHANNELS_MAX; i++)
  {
    if (channels[i].inUse == true)
    {
      free(channels[i].endpoint);
      channels[i].inUse = false;
    }
  }
  pthread_mutex_unlock(&channelMutex);

  for (int i = 0; i < replyDelayCount; i++)
    free(replyDelays[i].endpoint);
  replyDelayCount = 0;

  for (int i = 0; i < metaCount; i++)
  {
    free(metas[i].endpoint);
    free(metas[i].meta);
  }
  metaCount = 0;

  for (int i = 0; i < echoCount; i++)
  {
    free(echoes[i].endpoint);
    free(echoes[i].meta);
  }
  echoCount = 0;

  for (int i = 0; i < sampleFromCount; i++)
  {
    free(sampleFroms[i].endpoint);
    free(sampleFroms[i].meta);
  }
  sampleFromCount = 0;

  for (int i = 0; i < goalModeCount; i++)
  {
    free(goalModes[i].endpoint);
    free(goalModes[i].mode);
  }
  goalModeCount = 0;

  for (int i = 0; i < topicModeCount; i++)
  {
    free(topicModes[i].endpoint);
    free(topicModes[i].mode);
  }
  topicModeCount = 0;

  for (int i = 0; i < assetNodeCount; i++)
  {
    free(assetNodes[i].endpoint);
    free(assetNodes[i].mode);
  }
  assetNodeCount = 0;

  for (int i = 0; i < statusInCount; i++)
  {
    free(statusIns[i].endpoint);
    free(statusIns[i].meta);
  }
  statusInCount = 0;

  for (int i = 0; i < payloadCheckCount; i++)
  {
    free(payloadChecks[i].endpoint);
    free(payloadChecks[i].meta);
  }
  payloadCheckCount = 0;

  for (int i = 0; i < refuseTypeCount; i++)
  {
    free(refuseTypes[i].endpoint);
    free(refuseTypes[i].meta);
  }
  refuseTypeCount = 0;

  pthread_mutex_lock(&heldGoalMutex);
  for (int i = 0; i < heldGoalCount; i++)
  {
    free(heldGoals[i].endpoint);
    free(heldGoals[i].json);
  }
  heldGoalCount = 0;
  pthread_mutex_unlock(&heldGoalMutex);
}



// -----------------------------------------------------------------------------
//
// loopbackChannelAdd -
//
static int loopbackChannelAdd(const char* endpoint, BridgeChannelKind kind, BridgeDirection direction);



#if BRIDGE_ABI_VERSION >= 15
// -----------------------------------------------------------------------------
//
// loopbackRefuseTypePair / loopbackRefuseTypesLoad - "refuseTypes": the channel types the loopback does not
// carry, and why (ABI 15, channelTypedAdd) - as an IoT Agent bridge carries DataChannels only:
//
//   "refuseTypes": { "Channel": "this bridge carries DataChannels only" }
//
static void loopbackRefuseTypePair(const char* type, const char* reason)
{
  if (refuseTypeCount >= (int) (sizeof(refuseTypes) / sizeof(refuseTypes[0])))
    return;

  refuseTypes[refuseTypeCount].endpoint = corStrdup(type);   // the type's name, in the endpoint slot
  refuseTypes[refuseTypeCount].meta     = corStrdup(reason);
  ++refuseTypeCount;
}

static void loopbackRefuseTypesLoad(void)
{
  loopbackConfigPairs("\"refuseTypes\"", loopbackRefuseTypePair);
}


#if BRIDGE_ABI_VERSION >= 17
// -----------------------------------------------------------------------------
//
// LoopbackInstance - a Bridge made over the API (bridgeAdd, ABI 17): for the broker's tests, no transport of its
// own - its options kept, its channels a list of endpoints; a sample for it comes in on the file Bridge's port
// (POST /sample?bridge=<alias>&endpoint=<e>) and goes to the broker under the instance's alias
//
//   bridgeOptions { "refuse": "<why>" }   bridgeAdd / bridgeUpdate refuse, with <why>
//
#define LOOPBACK_INSTANCE_CHANNELS  32

typedef struct LoopbackInstance
{
  char*                     alias;
  char*                     options;
  char*                     endpointV[LOOPBACK_INSTANCE_CHANNELS];
  struct LoopbackInstance*  next;
} LoopbackInstance;

static LoopbackInstance*  instances     = NULL;
static pthread_mutex_t    instanceMutex = PTHREAD_MUTEX_INITIALIZER;



// -----------------------------------------------------------------------------
//
// loopbackRefusal - the "refuse" of a bridgeOptions text, into errBuf; false: none
//
static bool loopbackRefusal(const char* configJson, char* errBuf, int errBufLen)
{
  const char* refuseP = strstr(configJson, "\"refuse\"");

  if (refuseP == NULL)
    return false;

  const char* startP = strchr(refuseP + 8, '"');
  const char* endP   = (startP != NULL) ? strchr(startP + 1, '"') : NULL;

  if (endP == NULL)
    snprintf(errBuf, errBufLen, "loopback: told to refuse");
  else
    snprintf(errBuf, errBufLen, "loopback: %.*s", (int) (endP - startP - 1), startP + 1);

  return true;
}



// -----------------------------------------------------------------------------
//
// loopbackEndpointsFree - an instance carries none
//
static void loopbackEndpointsFree(LoopbackInstance* liP)
{
  for (int ix = 0; ix < LOOPBACK_INSTANCE_CHANNELS; ix++)
  {
    if (liP->endpointV[ix] != NULL) free(liP->endpointV[ix]);
    liP->endpointV[ix] = NULL;
  }
}



static int loopbackBridgeAdd(const char* alias, const char* configJson, void** instancePP, char* errBuf, int errBufLen)
{
  if (loopbackRefusal(configJson, errBuf, errBufLen) == true)
    return BRIDGE_BAD_INPUT;

  LoopbackInstance* liP = (LoopbackInstance*) corCalloc(1, sizeof(LoopbackInstance));

  if (liP == NULL)
    return BRIDGE_ERR;

  liP->alias   = corStrdup(alias);
  liP->options = corStrdup(configJson);

  pthread_mutex_lock(&instanceMutex);
  liP->next = instances;
  instances = liP;
  pthread_mutex_unlock(&instanceMutex);

  *instancePP = liP;
  return BRIDGE_OK;
}



static int loopbackBridgeUpdate(void* instanceP, const char* configJson, char* errBuf, int errBufLen)
{
  LoopbackInstance* liP = (LoopbackInstance*) instanceP;

  if (loopbackRefusal(configJson, errBuf, errBufLen) == true)
    return BRIDGE_BAD_INPUT;                          // as it was, its channels too

  char* options = corStrdup(configJson);

  if (options == NULL)
    return BRIDGE_ERR;

  pthread_mutex_lock(&instanceMutex);
  free(liP->options);
  liP->options = options;
  loopbackEndpointsFree(liP);                         // rebuilt: it carries none
  pthread_mutex_unlock(&instanceMutex);

  return BRIDGE_OK;
}



static void loopbackBridgeDel(void* instanceP)
{
  LoopbackInstance* liP = (LoopbackInstance*) instanceP;

  pthread_mutex_lock(&instanceMutex);
  for (LoopbackInstance** prevPP = &instances; *prevPP != NULL; prevPP = &(*prevPP)->next)
  {
    if (*prevPP == liP)
    {
      *prevPP = liP->next;
      break;
    }
  }
  pthread_mutex_unlock(&instanceMutex);

  loopbackEndpointsFree(liP);
  free(liP->alias);
  free(liP->options);
  free(liP);
}



static int loopbackInstChannelAdd(void* instanceP, const char* endpoint, BridgeChannelType type, BridgeChannelKind kind, BridgeDirection direction, const char* info)
{
  LoopbackInstance* liP = (LoopbackInstance*) instanceP;
  int               rc  = BRIDGE_ERR;

  (void) type; (void) kind; (void) direction; (void) info;

  if ((endpoint == NULL) || (*endpoint == 0))
    return BRIDGE_BAD_INPUT;

  pthread_mutex_lock(&instanceMutex);
  for (int ix = 0; ix < LOOPBACK_INSTANCE_CHANNELS; ix++)
  {
    if ((liP->endpointV[ix] != NULL) && (strcmp(liP->endpointV[ix], endpoint) == 0))
      rc = BRIDGE_OK;                                 // already carried - adding twice is not an error
  }

  for (int ix = 0; (ix < LOOPBACK_INSTANCE_CHANNELS) && (rc != BRIDGE_OK); ix++)
  {
    if (liP->endpointV[ix] == NULL)
    {
      liP->endpointV[ix] = corStrdup(endpoint);
      rc = BRIDGE_OK;
    }
  }
  pthread_mutex_unlock(&instanceMutex);

  return rc;
}



static int loopbackInstChannelDel(void* instanceP, const char* endpoint)
{
  LoopbackInstance* liP = (LoopbackInstance*) instanceP;
  int               rc  = BRIDGE_NOT_FOUND;

  pthread_mutex_lock(&instanceMutex);
  for (int ix = 0; ix < LOOPBACK_INSTANCE_CHANNELS; ix++)
  {
    if ((liP->endpointV[ix] != NULL) && (strcmp(liP->endpointV[ix], endpoint) == 0))
    {
      free(liP->endpointV[ix]);
      liP->endpointV[ix] = NULL;
      rc = BRIDGE_OK;
      break;
    }
  }
  pthread_mutex_unlock(&instanceMutex);

  return rc;
}



// -----------------------------------------------------------------------------
//
// loopbackInstanceCarries - the instance of this alias carries the endpoint
//
static bool loopbackInstanceCarries(const char* alias, const char* endpoint)
{
  bool carries = false;

  pthread_mutex_lock(&instanceMutex);
  for (LoopbackInstance* liP = instances; (liP != NULL) && (carries == false); liP = liP->next)
  {
    if (strcmp(liP->alias, alias) != 0)
      continue;

    for (int ix = 0; ix < LOOPBACK_INSTANCE_CHANNELS; ix++)
    {
      if ((liP->endpointV[ix] != NULL) && (strcmp(liP->endpointV[ix], endpoint) == 0))
        carries = true;
    }
  }
  pthread_mutex_unlock(&instanceMutex);

  return carries;
}



// -----------------------------------------------------------------------------
//
// loopbackInstanceShow - GET /instance?alias=<a>: { "options": <its bridgeOptions>, "endpoints": [ ... ] } (malloc)
//
static char* loopbackInstanceShow(const char* alias)
{
  char* out = NULL;

  pthread_mutex_lock(&instanceMutex);
  for (LoopbackInstance* liP = instances; liP != NULL; liP = liP->next)
  {
    if (strcmp(liP->alias, alias) != 0)
      continue;

    int size = strlen(liP->options) + 64;

    for (int ix = 0; ix < LOOPBACK_INSTANCE_CHANNELS; ix++)
      size += (liP->endpointV[ix] != NULL) ? strlen(liP->endpointV[ix]) + 4 : 0;

    if ((out = (char*) corMalloc(size)) == NULL)
      break;

    int len = snprintf(out, size, "{\"options\":%s,\"endpoints\":[", liP->options);
    bool first = true;

    for (int ix = 0; ix < LOOPBACK_INSTANCE_CHANNELS; ix++)
    {
      if (liP->endpointV[ix] == NULL)
        continue;

      corStrAppendf(out, size, &len, "%s\"%s\"", (first == true) ? "" : ",", liP->endpointV[ix]);
      first = false;
    }

    snprintf(&out[len], size - len, "]}");
    break;
  }
  pthread_mutex_unlock(&instanceMutex);

  return out;
}
#endif



#if BRIDGE_ABI_VERSION >= 16
// -----------------------------------------------------------------------------
//
// loopbackHttpText - a request's text as JSON string content; "" for none
//
static int loopbackHttpText(char* out, int size, const char* in)
{
  int at = 0;

  for (; (in != NULL) && (*in != 0) && (at < size - 3); in++)
  {
    if ((*in == '"') || (*in == '\\'))
      out[at++] = '\\';
    out[at++] = ((unsigned char) *in < 0x20) ? ' ' : *in;
  }

  out[at] = 0;
  return at;
}



// -----------------------------------------------------------------------------
//
// loopbackHttpHandle - the handler of a port the broker serves for the loopback (httpListen, ABI 16):
//
//   POST /sample?endpoint=<e>   the body is a sample on <e> (sampleIn) - 204, 404 when no channel has it;
//                               &bridge=<alias>: of the Bridge made over the API of that alias (ABI 17)
//   GET /instance?alias=<a>     such a Bridge: its bridgeOptions and the endpoints it carries (ABI 17)
//   /bad                        a status no HTTP knows (42): the broker answers 500
//   anything else               200, the request echoed: method, path, the parameter q, the header
//                               X-Loopback, the body's length, whether it was too big; whose port it is
//                               (bridge, port - ABI 17)
//
static int loopbackHttpHandle(const BridgeHttpRequest* reqP, char** bodyP, const char** contentTypeP)
{
  if ((strcmp(reqP->method, "POST") == 0) && (strcmp(reqP->path, "/sample") == 0))
  {
    const char* endpoint = reqP->param(reqP, "endpoint");

    if (endpoint == NULL)
      return 400;

#if BRIDGE_ABI_VERSION >= 17
    const char* bridge = reqP->param(reqP, "bridge");  // a Bridge made over the API (bridgeAdd): its sample, by its alias

    if (bridge != NULL)
    {
      if (loopbackInstanceCarries(bridge, endpoint) == false)
        return 404;

      return (brokerP->sampleIn(bridge, endpoint, reqP->body, 0) == BRIDGE_OK) ? 204 : 404;
    }
#endif

    return (brokerP->sampleIn("loopback", endpoint, reqP->body, 0) == BRIDGE_OK) ? 204 : 404;
  }

#if BRIDGE_ABI_VERSION >= 17
  if ((strcmp(reqP->method, "GET") == 0) && (strcmp(reqP->path, "/instance") == 0))
  {
    const char* alias = reqP->param(reqP, "alias");

    if ((alias == NULL) || ((*bodyP = loopbackInstanceShow(alias)) == NULL))
      return 404;

    *contentTypeP = "application/json";
    return 200;
  }
#endif

  if (strcmp(reqP->path, "/bad") == 0)
    return 42;

  char method[64], path[256], q[256], header[256];

  loopbackHttpText(method, sizeof(method), reqP->method);
  loopbackHttpText(path,   sizeof(path),   reqP->path);
  loopbackHttpText(q,      sizeof(q),      reqP->param(reqP, "q"));
  loopbackHttpText(header, sizeof(header), reqP->header(reqP, "X-Loopback"));

  if ((*bodyP = corMalloc(1024)) == NULL)
    return 500;

  int len = snprintf(*bodyP, 1024, "{\"method\":\"%s\",\"path\":\"%s\",\"q\":\"%s\",\"x-loopback\":\"%s\",\"bodyLen\":%d,\"bodyTooBig\":%s",
                     method, path, q, header, reqP->bodyLen, (reqP->bodyTooBig != 0) ? "true" : "false");

  if (len > 1000)                                     // truncated: room for the end at least
    len = 1000;

#if BRIDGE_ABI_VERSION >= 17
  if (brokerP->abiVersion >= 17)                      // whose port (ABI 17)
  {
    corStrAppendf(*bodyP, 1024, &len, ",\"bridge\":\"%s\",\"port\":%u", (reqP->bridgeName != NULL) ? reqP->bridgeName : "", reqP->port);
    if (len > 1020)
      len = 1020;
  }
#endif

  snprintf(&(*bodyP)[len], 1024 - len, "}");
  *contentTypeP = "application/json";
  return 200;
}
#endif



// -----------------------------------------------------------------------------
//
// loopbackHttpListenPair / loopbackHttpListensLoad - "httpListen": the ports the broker serves for the
// loopback (ABI 16), each with loopbackHttpHandle:
//
//   "httpListen": { "18997": true }
//
static void loopbackHttpListenPair(const char* port, const char* value)
{
  (void) value;

#if BRIDGE_ABI_VERSION >= 16
  if ((brokerP->abiVersion < 16) || (brokerP->httpListen == NULL))
  {
    COR_W("loopback: port %s not served - the broker has no httpListen", port);
    return;
  }

  if (brokerP->httpListen("loopback", (unsigned short) atoi(port), loopbackHttpHandle) != BRIDGE_OK)
    COR_W("loopback: port %s not served", port);
#else
  COR_W("loopback: port %s not served - built before bridge ABI 16", port);
#endif
}

static void loopbackHttpListensLoad(void)
{
  loopbackConfigPairs("\"httpListen\"", loopbackHttpListenPair);
}




// -----------------------------------------------------------------------------
//
// loopbackChannelTypedAdd - channelAdd, unless "refuseTypes" names the type: then the channel is reported
// dormant with the reason, and refused
//
static int loopbackChannelTypedAdd(const char* endpoint, BridgeChannelType type, BridgeChannelKind kind, BridgeDirection direction, const char* info)
{
  (void) info;

  const char* name = (type == BridgeChannelTypeDataChannel)  ? "DataChannel"  :
                     (type == BridgeChannelTypeAssetChannel) ? "AssetChannel" : "Channel";

  for (int ix = 0; ix < refuseTypeCount; ix++)
  {
    if (strcmp(refuseTypes[ix].endpoint, name) != 0)
      continue;

    if ((brokerP->abiVersion >= 12) && (brokerP->channelStatusIn != NULL))
      brokerP->channelStatusIn("loopback", endpoint, BridgeChannelDormant, refuseTypes[ix].meta);

    return BRIDGE_UNSUPPORTED;
  }

  return loopbackChannelAdd(endpoint, kind, direction);
}
#else
static void loopbackRefuseTypesLoad(void) {}
#endif



static int loopbackChannelAdd(const char* endpoint, BridgeChannelKind kind, BridgeDirection direction)
{
  if ((endpoint == NULL) || (*endpoint == 0))
    return BRIDGE_BAD_INPUT;

  const char* statusIn = loopbackStatusIn(endpoint);

  if ((statusIn != NULL) && (strncmp(statusIn, "refuse:", 7) == 0))
  {
    if ((brokerP->abiVersion >= 12) && (brokerP->channelStatusIn != NULL))
      brokerP->channelStatusIn("loopback", endpoint, BridgeChannelDormant, &statusIn[7]);
    return BRIDGE_BAD_INPUT;
  }

  int rc = BRIDGE_ERR;

  pthread_mutex_lock(&channelMutex);
  if (loopbackChannelLookup(endpoint) != NULL)
    rc = BRIDGE_OK;                                   // already carried - adding twice is not an error
  else
  {
    for (int i = 0; i < LOOPBACK_CHANNELS_MAX; i++)
    {
      if (channels[i].inUse == false)
      {
        channels[i].endpoint  = corStrdup(endpoint);
        channels[i].direction = direction;
        channels[i].inUse     = true;
        rc = BRIDGE_OK;
        break;
      }
    }
  }
  pthread_mutex_unlock(&channelMutex);

  if ((rc == BRIDGE_OK) && (statusIn != NULL))
    loopbackStatusReports(endpoint, statusIn);

  return rc;
}



// -----------------------------------------------------------------------------
//
// loopbackChannelDel -
//
static int loopbackChannelDel(const char* endpoint)
{
  if (endpoint == NULL)
    return BRIDGE_BAD_INPUT;

  int rc = BRIDGE_NOT_FOUND;

  pthread_mutex_lock(&channelMutex);
  LoopbackChannel* channelP = loopbackChannelLookup(endpoint);
  if (channelP != NULL)
  {
    free(channelP->endpoint);
    channelP->endpoint = NULL;
    channelP->inUse    = false;
    rc = BRIDGE_OK;
  }
  pthread_mutex_unlock(&channelMutex);

  return rc;
}



// -----------------------------------------------------------------------------
//
// loopbackPublish - send a value out, and so receive it again
//
// Called on a BROKER thread, so it queues and returns rather than delivering
// here. See the note on the delivery thread above.
//
static int loopbackPublish(const char* endpoint, const char* json)
{
  if ((endpoint == NULL) || (json == NULL))
    return BRIDGE_BAD_INPUT;

  const char* root = loopbackAssetRoot(endpoint);    // a node of a model (assetNodes): back in on the root

  pthread_mutex_lock(&channelMutex);
  bool known = (loopbackChannelLookup((root != NULL) ? root : endpoint) != NULL);
  pthread_mutex_unlock(&channelMutex);

  if (known == false)
    return BRIDGE_NOT_FOUND;

  const char* mode = loopbackTopicMode(endpoint);

  if (strcmp(mode, "refuse") == 0)
    return BRIDGE_BAD_INPUT;

  if (strcmp(mode, "unannounced") == 0)
    return BRIDGE_ERR;

  if (strcmp(mode, "silent") == 0)
    return BRIDGE_OK;

  if (root != NULL)
  {
    size_t size   = strlen(endpoint) + strlen(json) + 64;
    char*  values = (char*) corMalloc(size);

    if (values == NULL)
      return BRIDGE_ERR;

    snprintf(values, size, "{\"values\":[{\"id\":\"%s\",\"value\":%s}]}", endpoint, json);   // a node id has no '"' in a test

    bool queued = loopbackQueue(root, values, NULL, 0, 0);

    free(values);
    return (queued == true) ? BRIDGE_OK : BRIDGE_ERR;
  }

  return (loopbackQueue(endpoint, json, NULL, 0, 0) == true) ? BRIDGE_OK : BRIDGE_ERR;
}



// -----------------------------------------------------------------------------
//
// loopbackServiceInvoke - ask, and be answered by the only peer there is
//
// ⭐ THE ECHO IS THE POINT, not a shortcut. A transport that goes nowhere has
// no application behind it to compute an answer, so it answers with what it was
// asked - exactly as publish() hands back the value it was given. What that
// makes testable is everything on the BROKER's side of an invocation: that
// writing a bound attribute invokes instead of publishing, that the answer
// comes back on a thread the broker did not create, and that it lands in a
// sub-attribute without disturbing the value that asked for it.
//
// Called on a BROKER thread, so it queues and returns - as publish().
//
static int loopbackInvoke(const char* endpoint, const char* json, uint64_t token)
{
  if ((endpoint == NULL) || (json == NULL))
    return BRIDGE_BAD_INPUT;

  pthread_mutex_lock(&channelMutex);
  bool known = (loopbackChannelLookup(endpoint) != NULL);
  pthread_mutex_unlock(&channelMutex);

  if (known == false)
    return BRIDGE_NOT_FOUND;

  //
  // A service configured never to answer still ACCEPTS the request - which is
  // what a real server that has hung does. Refusing it would be a different
  // failure, the one BRIDGE_NOT_FOUND already is.
  //
  int delayMs = loopbackReplyDelay(endpoint);

  if (delayMs < 0)
    return BRIDGE_OK;

  return (loopbackQueue(endpoint, json, LOOPBACK_REPLY, token, delayMs) == true) ? BRIDGE_OK : BRIDGE_ERR;
}



static int loopbackServiceInvoke(const char* endpoint, const char* json)
{
  return loopbackInvoke(endpoint, json, 0);
}



// -----------------------------------------------------------------------------
//
// loopbackServiceInvokeTracked - the same echo, for a request somebody waits for
//
// The token goes back with the reply, through replyIn(). See BridgeDriver.h.
//
static int loopbackServiceInvokeTracked(const char* endpoint, const char* json, uint64_t token)
{
  return loopbackInvoke(endpoint, json, token);
}



// -----------------------------------------------------------------------------
//
// loopbackGoalHold - a goal in flight until cancelled
//
// Kept here, because the cancel is by token and this is where the token meets
// what was asked.
//
static int loopbackGoalHold(const char* endpoint, const char* json, uint64_t token)
{
  int rc = BRIDGE_ERR;

  pthread_mutex_lock(&heldGoalMutex);
  if (heldGoalCount < LOOPBACK_CHANNELS_MAX)
  {
    heldGoals[heldGoalCount].endpoint = corStrdup(endpoint);
    heldGoals[heldGoalCount].json     = corStrdup(json);
    heldGoals[heldGoalCount].token    = token;
    ++heldGoalCount;
    rc = BRIDGE_OK;
  }
  pthread_mutex_unlock(&heldGoalMutex);

  return rc;
}



// -----------------------------------------------------------------------------
//
// loopbackActionGoalSend - run a goal, as the endpoint's goalMode says
//
// Called on a BROKER thread, so every event is queued, never delivered here -
// and they are queued in the order a real server would produce them, the
// final one last, which is the plugin's side of the contract.
//
static int loopbackActionGoalSend(const char* endpoint, const char* json, uint64_t token)
{
  if ((endpoint == NULL) || (json == NULL) || (token == 0))
    return BRIDGE_BAD_INPUT;

  pthread_mutex_lock(&channelMutex);
  bool known = (loopbackChannelLookup(endpoint) != NULL);
  pthread_mutex_unlock(&channelMutex);

  if (known == false)
    return BRIDGE_NOT_FOUND;

  const char* mode = loopbackGoalMode(endpoint);

  if (strcmp(mode, "unreachable") == 0)
    return BRIDGE_ERR;

  if (strcmp(mode, "reject") == 0)
  {
    loopbackGoalEvent(endpoint, token, BridgeGoalRejected, true, LOOPBACK_GOAL_STATUS, "{\"code\":\"REJECTED\"}", 0);
    return BRIDGE_OK;
  }

  if (strcmp(mode, "silent") == 0)
    return loopbackGoalHold(endpoint, json, token);

  if (strcmp(mode, "instant") == 0)
  {
    loopbackGoalEvent(endpoint, token, BridgeGoalSucceeded, true, LOOPBACK_GOAL_RESULT, json, 0);
    return BRIDGE_OK;
  }

  loopbackGoalEvent(endpoint, token, BridgeGoalAccepted, false, LOOPBACK_GOAL_STATUS, "{\"code\":\"ACCEPTED\"}", 0);

  if (strcmp(mode, "progress") == 0)
    loopbackGoalEvent(endpoint, token, BridgeGoalExecuting, false, LOOPBACK_GOAL_FEEDBACK, "{\"progress\":50}", 0);

  if ((strcmp(mode, "hold") == 0) || (strcmp(mode, "stubborn") == 0) || (strcmp(mode, "progress") == 0))
    return loopbackGoalHold(endpoint, json, token);

  if (strcmp(mode, "abort") == 0)
  {
    loopbackGoalEvent(endpoint, token, BridgeGoalAborted, false, LOOPBACK_GOAL_STATUS, "{\"code\":\"ABORTED\"}", 0);
    loopbackGoalEvent(endpoint, token, BridgeGoalAborted, true,  LOOPBACK_GOAL_RESULT, json, 0);
    return BRIDGE_OK;
  }

  //
  // After it was accepted, as late as the endpoint's replyDelayMs says - as a cancel is. A goal that
  // ends while the test goes on is what a real server does, and the only way a test can show what
  // it relies on having ENDED first (bridge_dds_first_all_routes: the entity deleted under it).
  //
  int delayMs = loopbackReplyDelay(endpoint);

  if (delayMs < 0)
    delayMs = 0;

  loopbackGoalEvent(endpoint, token, BridgeGoalExecuting, false, LOOPBACK_GOAL_FEEDBACK, "{\"progress\":50}", delayMs);
  loopbackGoalEvent(endpoint, token, BridgeGoalSucceeded, false, LOOPBACK_GOAL_STATUS,   "{\"code\":\"SUCCEEDED\"}", delayMs);
  loopbackGoalEvent(endpoint, token, BridgeGoalSucceeded, true,  LOOPBACK_GOAL_RESULT,   json, delayMs);

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// loopbackActionGoalCancel - cancel a held goal
//
// Only a held goal is still running here; any other has finished, or was never
// sent, and there is nothing to cancel.
//
static int loopbackActionGoalCancel(const char* endpoint, uint64_t token)
{
  if (strcmp(loopbackGoalMode(endpoint), "stubborn") == 0)
    return BRIDGE_ERR;

  LoopbackHeldGoal held = { NULL, NULL, 0 };

  pthread_mutex_lock(&heldGoalMutex);
  for (int ix = 0; ix < heldGoalCount; ix++)
  {
    if ((heldGoals[ix].token == token) && (strcmp(heldGoals[ix].endpoint, endpoint) == 0))
    {
      held = heldGoals[ix];
      for (int i = ix + 1; i < heldGoalCount; i++)
        heldGoals[i - 1] = heldGoals[i];
      --heldGoalCount;
      break;
    }
  }
  pthread_mutex_unlock(&heldGoalMutex);

  if (held.endpoint == NULL)
    return BRIDGE_NOT_FOUND;

  //
  // As late as the endpoint's replyDelayMs says - a real server takes its time
  // to stop, and a test of what the broker does in the meantime needs it to.
  //
  int delayMs = loopbackReplyDelay(endpoint);

  if (delayMs < 0)
    delayMs = 0;

  loopbackGoalEvent(endpoint, token, BridgeGoalCanceled, false, LOOPBACK_GOAL_STATUS, "{\"code\":\"CANCELED\"}", delayMs);
  loopbackGoalEvent(endpoint, token, BridgeGoalCanceled, true,  LOOPBACK_GOAL_RESULT, held.json, delayMs);

  free(held.endpoint);
  free(held.json);

  return BRIDGE_OK;
}



// -----------------------------------------------------------------------------
//
// loopbackVersionInfo -
//
static const char* loopbackVersionInfo(void)
{
  return "loopback 0.1.0 (no transport)";
}



// -----------------------------------------------------------------------------
//
// Service Execution, ABI 11 - the broker as a service's executor, with no transport at all
//
// loopback://<behaviour>, each a scripted executor, reporting from a thread of its own as a real
// bridge does (BridgeBroker.serviceUpdateIn):
//
//   echo      completed, the output = the input
//   progress  executing + progress {"percent": 50}, then completed {"done": true}
//   fail      failed, a ProblemDetails
//   hold      executing - until cancelled (serviceCancel: BRIDGE_OK)
//   stuck     executing - and cannot be pre-empted (serviceCancel: BRIDGE_UNSUPPORTED)
//   inline    progress {"percent": 50}, then completed {"inline": true} - both reported from INSIDE
//             serviceExecute, on the broker's thread, before it returns
//   prompt    completed {"prompt": true} - from a thread of its own, but before serviceExecute returns
//   late      executing - and completed {"late": true} once its cancel is asked for (serviceCancel: BRIDGE_UNSUPPORTED)
//
typedef struct LoopbackRun
{
  char* behaviour;
  char* executionId;
  char* input;
} LoopbackRun;

static const char* loopbackBehaviours[] = { "echo", "progress", "fail", "hold", "stuck", "inline", "prompt", "late", NULL };

static bool loopbackLateCancel = false;               // "late": its cancel has been asked for



static const char* loopbackBehaviour(const char* url)
{
  if (strncmp(url, "loopback://", 11) != 0)
    return NULL;

  for (int ix = 0; loopbackBehaviours[ix] != NULL; ix++)
  {
    if (strcmp(&url[11], loopbackBehaviours[ix]) == 0)
      return loopbackBehaviours[ix];
  }

  return NULL;
}



static void loopbackServiceUpdate(const char* id, const char* status, const char* progress, const char* output, const char* error)
{
  if ((brokerP != NULL) && (brokerP->abiVersion >= 11) && (brokerP->serviceUpdateIn != NULL))
    brokerP->serviceUpdateIn("loopback", id, status, progress, output, error);
}



static void* loopbackServiceRun(void* arg)
{
  LoopbackRun* runP = (LoopbackRun*) arg;
  const char*  b    = runP->behaviour;

  if (strcmp(b, "prompt") != 0)
    usleep(20000);

  if (strcmp(b, "prompt") == 0)
    loopbackServiceUpdate(runP->executionId, "completed", NULL, "{\"prompt\":true}", NULL);
  else if (strcmp(b, "late") == 0)
  {
    loopbackServiceUpdate(runP->executionId, "executing", NULL, NULL, NULL);
    for (int ix = 0; (ix < 2000) && (__atomic_load_n(&loopbackLateCancel, __ATOMIC_SEQ_CST) == false); ix++)
      usleep(10000);
    loopbackServiceUpdate(runP->executionId, "completed", NULL, "{\"late\":true}", NULL);
  }
  else if (strcmp(b, "echo") == 0)
    loopbackServiceUpdate(runP->executionId, "completed", NULL, runP->input, NULL);
  else if (strcmp(b, "progress") == 0)
  {
    loopbackServiceUpdate(runP->executionId, "executing", "{\"percent\":50}", NULL, NULL);
    usleep(100000);
    loopbackServiceUpdate(runP->executionId, "completed", NULL, "{\"done\":true}", NULL);
  }
  else if (strcmp(b, "fail") == 0)
    loopbackServiceUpdate(runP->executionId, "failed", NULL, NULL,
                          "{\"type\":\"https://example.org/errors/Loopback\",\"title\":\"Loopback Failure\",\"status\":500,\"detail\":\"asked to fail\"}");
  else
    loopbackServiceUpdate(runP->executionId, "executing", NULL, NULL, NULL);   // hold, stuck: running

  free(runP->executionId);
  free(runP->input);
  free(runP);
  return NULL;
}



static int loopbackServiceExecute(const char* url, const char* executionId, const char* inputJson)
{
  const char* behaviour = loopbackBehaviour(url);

  if (behaviour == NULL)
    return BRIDGE_NOT_FOUND;

  if (strcmp(behaviour, "inline") == 0)
  {
    loopbackServiceUpdate(executionId, "executing", "{\"percent\":50}", NULL, NULL);
    loopbackServiceUpdate(executionId, "completed", NULL, "{\"inline\":true}", NULL);
    return BRIDGE_OK;
  }

  LoopbackRun* runP = (LoopbackRun*) corCalloc(1, sizeof(LoopbackRun));
  pthread_t    tid;

  if (runP == NULL)
    return BRIDGE_ERR;

  runP->behaviour   = (char*) behaviour;
  runP->executionId = corStrdup(executionId);
  runP->input       = corStrdup((inputJson != NULL) ? inputJson : "{}");

  if (pthread_create(&tid, NULL, loopbackServiceRun, runP) != 0)
  {
    free(runP->executionId);
    free(runP->input);
    free(runP);
    return BRIDGE_ERR;
  }

  if (strcmp(behaviour, "prompt") == 0)
    pthread_join(tid, NULL);
  else
    pthread_detach(tid);

  return BRIDGE_OK;
}



static int loopbackServiceCancel(const char* url, const char* executionId)
{
  const char* behaviour = loopbackBehaviour(url);

  (void) executionId;

  if (behaviour == NULL)
    return BRIDGE_NOT_FOUND;

  if (strcmp(behaviour, "hold") == 0)
    return BRIDGE_OK;

  if (strcmp(behaviour, "stuck") == 0)
    return BRIDGE_UNSUPPORTED;

  if (strcmp(behaviour, "late") == 0)
  {
    __atomic_store_n(&loopbackLateCancel, true, __ATOMIC_SEQ_CST);
    return BRIDGE_UNSUPPORTED;
  }

  return BRIDGE_NOT_FOUND;                            // echo, progress, fail: over already
}



// -----------------------------------------------------------------------------
//
// bridgeRegister - the one symbol this .so exports
//
void bridgeRegister(BridgeDriver* driverP)
{
  //
  // What the HOST speaks, read before anything is written - the host owns this
  // struct and allocated it at its own size. Zero means a host from before the
  // handshake, and the safe reading of that is 1. See BridgeDriver.h.
  //
  const int hostAbi = (driverP->abiVersion > 0) ? driverP->abiVersion : 1;

  driverP->alias       = "loopback";
  driverP->version     = "0.1.0";
  driverP->args        = NULL;
  driverP->init        = loopbackInit;
  driverP->close       = loopbackClose;
  driverP->channelAdd  = loopbackChannelAdd;
  driverP->channelDel  = loopbackChannelDel;
  driverP->publish     = loopbackPublish;
  driverP->versionInfo = loopbackVersionInfo;

  //
  // ABI 2, and only where the host has the slot. serverIface stays NULL either
  // way: there is nothing for the loopback to serve TO - it is already both
  // ends of its own wire.
  //
  if (hostAbi >= 2)
    driverP->serviceInvoke = loopbackServiceInvoke;

  if (hostAbi >= 3)
    driverP->serviceInvokeTracked = loopbackServiceInvokeTracked;

  if (hostAbi >= 4)
  {
    driverP->actionGoalSend   = loopbackActionGoalSend;
    driverP->actionGoalCancel = loopbackActionGoalCancel;
  }

  if (hostAbi >= 11)
  {
    driverP->serviceSchemes = "loopback";
    driverP->serviceExecute = loopbackServiceExecute;
    driverP->serviceCancel  = loopbackServiceCancel;
  }

  if (hostAbi >= 13)
    driverP->payloadCheck = loopbackPayloadCheck;

#if BRIDGE_ABI_VERSION >= 14
  if (hostAbi >= 14)
    driverP->inventory = loopbackInventory;
#endif

#if BRIDGE_ABI_VERSION >= 15
  if (hostAbi >= 15)
    driverP->channelTypedAdd = loopbackChannelTypedAdd;
#endif

#if BRIDGE_ABI_VERSION >= 17
  if (hostAbi >= 17)
  {
    driverP->bridgeAdd      = loopbackBridgeAdd;
    driverP->bridgeUpdate   = loopbackBridgeUpdate;
    driverP->bridgeDel      = loopbackBridgeDel;
    driverP->instChannelAdd = loopbackInstChannelAdd;
    driverP->instChannelDel = loopbackInstChannelDel;
  }
#endif

  //
  // And now the field is the PLUGIN's, which is what the host reads back.
  //
  driverP->abiVersion = BRIDGE_ABI_VERSION;
}
