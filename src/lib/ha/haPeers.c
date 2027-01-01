//
// FILE            haPeers.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// --high-availability peers - see haPeers.h
//
#include <errno.h>                                       // ETIMEDOUT
#include <pthread.h>                                     // pthread_*
#include <stdbool.h>                                     // bool
#include <stdint.h>                                      // uint64_t, int64_t
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // malloc, free, strtoull
#include <string.h>                                      // strcmp, strlen, memcpy
#include <sys/random.h>                                  // getrandom
#include <time.h>                                        // clock_gettime

#include "corBase/corMemory.h"                           // corRealloc, corStrdup
#include "corAlloc/corAllocBufferInit.h"                 // corAllocBufferInit
#include "corAlloc/corAllocBufferReset.h"                // corAllocBufferReset
#include "corLog/corLog.h"                               // COR_I, COR_W, COR_E, COR_X, COR_T
#include "corTree/corTreeBuilder.h"                      // corTreeObject, corTreeArray, corTreeString, corTreeBoolean, corTreeChildAdd
#include "corRest/CorRestVerb.h"                         // CorVerbPost
#include "corRest/corRestCor.h"                          // corRestCorStart, corRestCorWait, corRestCorSend
#include "corRest/CorRestState.h"                        // corRest

#include "db/DbDriver.h"                                 // db, DbHaMember, DbContextRow
#include "db/Tenant.h"                                   // Tenant, tenant0, tenantList
#include "db/contextCache.h"                             // contextCacheItemRefresh
#include "coraineTraceLevels.h"                          // CtHa
#include "ha/haEventApply.h"                             // haStateBind
#include "ha/haInit.h"                                   // haApplyWait
#include "ha/haPeers.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// haAckTimeoutMs - --haAckTimeout
//
int haAckTimeoutMs = 100;



// -----------------------------------------------------------------------------
//
// haHost - --haHost: the host the other brokers of the group reach this one at; NULL: the --httpEndpoint host
//
char* haHost = NULL;



// -----------------------------------------------------------------------------
//
// HaChange - "this item changed", as a push carries it and as a backlog keeps it
//
typedef struct HaChange
{
  HaKind  kind;
  HaOp    op;
  bool    reserved;      // the tenant is a reserved one (tenantReserve)
  char    tenant[64];    // "" for the default tenant (and for an @context)
  char*   id;            // malloc'd
} HaChange;



// -----------------------------------------------------------------------------
//
// HaPeer - another broker of the group
//
// A peer is 'down' from the push that did not reach it until everything it missed has been sent to it again: in
// between, a push to it goes to its backlog instead, after what is there already. A backlog that grows past its
// size is dropped, and the peer told to resynchronise instead (overflow).
//
typedef struct HaPeer
{
  char       alias[136];
  char       url[256];
  uint64_t   bootId;
  bool       down;
  bool       overflow;
  HaChange*  backlogV;          // malloc'd, backlogSize long
  int        backlogN;
  int        backlogSize;
  int64_t    downSinceMs;
  int64_t    nextTryMs;
  int        tries;
} HaPeer;



// -----------------------------------------------------------------------------
//
// The group, as this broker knows it
//
static HaPeer           peerV[64];
static volatile int     peerN = 0;
static pthread_mutex_t  peerMutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t   wakeCond  = PTHREAD_COND_INITIALIZER;
static bool             stopping  = false;
static bool             resyncWanted = false;

//
// The brokers that have left the group (down longer than a lease, no lease left): one of them back is a broker that
// may have died between a write and its push - the same as a known one started again
//
static char             leftV[64][136];
static int              leftN = 0;
static pthread_t        peerThread;
static bool             peerThreadRunning = false;

static char             selfAlias[136];
static char             selfUrl[256];
static uint64_t         selfBootId = 0;



// -----------------------------------------------------------------------------
//
// nowMs - wall clock, in ms (the leases are absolute times another broker reads)
//
static int64_t nowMs(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}



// -----------------------------------------------------------------------------
//
// kindName -
//
static const char* kindName(HaKind kind)
{
  switch (kind)
  {
  case HaSubscription:  return "subscription";
  case HaRegistration:  return "registration";
  case HaContext:       return "context";
  }

  return "?";
}



// -----------------------------------------------------------------------------
//
// peerLookup - by alias; peerMutex held
//
static HaPeer* peerLookup(const char* alias)
{
  for (int ix = 0; ix < peerN; ix++)
  {
    if (strcmp(peerV[ix].alias, alias) == 0)
      return &peerV[ix];
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// backlogFree - peerMutex held
//
static void backlogFree(HaPeer* peerP)
{
  for (int ix = 0; ix < peerP->backlogN; ix++)
  {
    if (peerP->backlogV[ix].id != NULL)
      free(peerP->backlogV[ix].id);
  }

  peerP->backlogN = 0;
}



// -----------------------------------------------------------------------------
//
// backlogAdd - a change the peer did not get; peerMutex held
//
// The same item twice is kept once: what the peer does with it is re-read it, so one re-read is enough. Past 1024
// different items the backlog is dropped, and the peer resynchronises its caches instead.
//
static void backlogAdd(HaPeer* peerP, const HaChange* changeP)
{
  if (peerP->overflow == true)
    return;

  for (int ix = 0; ix < peerP->backlogN; ix++)
  {
    HaChange* cP = &peerP->backlogV[ix];

    if ((cP->kind == changeP->kind) && (strcmp(cP->tenant, changeP->tenant) == 0) && (strcmp(cP->id, changeP->id) == 0))
    {
      cP->op = changeP->op;
      return;
    }
  }

  if (peerP->backlogN == 1024)
  {
    COR_W("HA peers: more than 1024 changes for '%s' while it is down - it resynchronises its caches when it answers", peerP->alias);
    backlogFree(peerP);
    peerP->overflow = true;
    return;
  }

  if (peerP->backlogN == peerP->backlogSize)
  {
    int       newSize = (peerP->backlogSize == 0)? 16 : peerP->backlogSize * 2;
    HaChange* newV    = (HaChange*) corRealloc(peerP->backlogV, newSize * sizeof(HaChange));

    if (newV == NULL)
    {
      backlogFree(peerP);
      peerP->overflow = true;
      return;
    }

    peerP->backlogV    = newV;
    peerP->backlogSize = newSize;
  }

  HaChange* cP = &peerP->backlogV[peerP->backlogN++];

  *cP    = *changeP;
  cP->id = corStrdup(changeP->id);
}



// -----------------------------------------------------------------------------
//
// peerDown - a push or a retry did not reach the peer; peerMutex held
//
static void peerDown(HaPeer* peerP, const HaChange* changeP, const char* why)
{
  if (peerP->down == false)
  {
    COR_W("HA peers: '%s' (%s) did not acknowledge (%s) - what it misses is sent again when it answers", peerP->alias, peerP->url, why);
    peerP->down        = true;
    peerP->downSinceMs = nowMs();
    peerP->tries       = 0;
    peerP->nextTryMs   = peerP->downSinceMs + 1000;
  }

  if (changeP != NULL)
    backlogAdd(peerP, changeP);

  pthread_cond_signal(&wakeCond);
}



// -----------------------------------------------------------------------------
//
// changesBody - {"changes": [{"kind", "op", "tenant", "reserved", "id"}, ...], "resync": true|false}
//
static CorNode* changesBody(CorAlloc* kaP, const HaChange* changeV, int changes, bool resync)
{
  CorNode* bodyP   = corTreeObject(kaP, NULL);
  CorNode* changesP = corTreeArray(kaP, "changes");

  for (int ix = 0; ix < changes; ix++)
  {
    CorNode* cP = corTreeObject(kaP, NULL);

    corTreeChildAdd(cP, corTreeString(kaP, "kind",   kindName(changeV[ix].kind)));
    corTreeChildAdd(cP, corTreeString(kaP, "op",     (changeV[ix].op == HaOpDelete)? "delete" : "upsert"));
    corTreeChildAdd(cP, corTreeString(kaP, "tenant", changeV[ix].tenant));
    corTreeChildAdd(cP, corTreeString(kaP, "id",     changeV[ix].id));

    if (changeV[ix].reserved == true)
      corTreeChildAdd(cP, corTreeBoolean(kaP, "reserved", true));

    corTreeChildAdd(changesP, cP);
  }

  corTreeChildAdd(bodyP, changesP);

  if (resync == true)
    corTreeChildAdd(bodyP, corTreeBoolean(kaP, "resync", true));

  return bodyP;
}



// -----------------------------------------------------------------------------
//
// peerSend - one request to a peer, blocking; true if it answered 2xx
//
static bool peerSend(const char* url, const char* path, CorNode* (*bodyF)(CorAlloc*, void*), void* bodyArg, int timeoutMs)
{
  char                kaBuffer[8 * 1024];
  CorAlloc            kalloc;
  CorRestCorResponse  resp;
  const char*         error = NULL;

  corAllocBufferInit(&kalloc, kaBuffer, sizeof(kaBuffer), 16 * 1024, NULL, "ha-peers");

  CorNode* bodyP = bodyF(&kalloc, bodyArg);
  bool     ok    = corRestCorSend(url, CorVerbPost, path, NULL, 0, bodyP, NULL, timeoutMs, &kalloc, &resp, &error);

  if ((ok == true) && ((resp.status < 200) || (resp.status > 299)))
  {
    COR_W("HA peers: %s%s answered %d", url, path, resp.status);
    ok = false;
  }
  else if (ok == false)
    COR_T(CtHa, "HA peers: %s%s: %s", url, path, (error != NULL)? error : "no answer");

  corAllocBufferReset(&kalloc, false);

  return ok;
}



// -----------------------------------------------------------------------------
//
// helloBody - {"alias", "url", "bootId"}: this broker, to a peer
//
static CorNode* helloBody(CorAlloc* kaP, void* unused)
{
  char     bootIdHex[24];
  CorNode* bodyP = corTreeObject(kaP, NULL);

  (void) unused;
  snprintf(bootIdHex, sizeof(bootIdHex), "%016llx", (unsigned long long) selfBootId);

  corTreeChildAdd(bodyP, corTreeString(kaP, "alias",  selfAlias));
  corTreeChildAdd(bodyP, corTreeString(kaP, "url",    selfUrl));
  corTreeChildAdd(bodyP, corTreeString(kaP, "bootId", bootIdHex));

  return bodyP;
}



// -----------------------------------------------------------------------------
//
// BacklogArg / backlogBody - the changes a retry sends
//
typedef struct BacklogArg
{
  HaChange* changeV;
  int       changes;
  bool      resync;
} BacklogArg;

static CorNode* backlogBody(CorAlloc* kaP, void* arg)
{
  BacklogArg* bP = (BacklogArg*) arg;
  return changesBody(kaP, bP->changeV, bP->changes, bP->resync);
}



// -----------------------------------------------------------------------------
//
// haPeersPush -
//
void haPeersPush(HaKind kind, HaOp op, Tenant* tenantP, const char* id)
{
  if ((__atomic_load_n(&peerN, __ATOMIC_ACQUIRE) == 0) || (id == NULL))
    return;

  //
  // A Snapshot's own tenant is this broker's: another one has no such snapshot to put the item in
  //
  if ((tenantP != NULL) && (tenantP->snapshotId != NULL))
    return;

  HaChange change = { .kind = kind, .op = op, .reserved = false, .tenant = "", .id = (char*) id };

  if ((tenantP != NULL) && (kind != HaContext))
  {
    snprintf(change.tenant, sizeof(change.tenant), "%s", tenantP->name);
    change.reserved = tenantP->reserved;
  }

  //
  // Who gets it now: every peer that is up. A peer that is down gets it in its backlog, after what is there
  //
  char aliasV[64][136];
  char urlV[64][256];
  int  ups = 0;

  pthread_mutex_lock(&peerMutex);
  for (int ix = 0; ix < peerN; ix++)
  {
    if (peerV[ix].down == true)
      backlogAdd(&peerV[ix], &change);
    else
    {
      memcpy(aliasV[ups], peerV[ix].alias, sizeof(aliasV[0]));
      memcpy(urlV[ups],   peerV[ix].url,   sizeof(urlV[0]));
      ++ups;
    }
  }
  pthread_mutex_unlock(&peerMutex);

  if (ups == 0)
    return;

  //
  // To all of them at once, then each answer awaited - the slowest within --haAckTimeout
  //
  char             kaBuffer[16 * 1024];
  CorAlloc         kalloc;
  CorRestCorCall*  callV[64];
  const char*      whyV[64];

  corAllocBufferInit(&kalloc, kaBuffer, sizeof(kaBuffer), 16 * 1024, NULL, "ha-push");

  CorNode* bodyP = changesBody(&kalloc, &change, 1, false);

  for (int ix = 0; ix < ups; ix++)
  {
    whyV[ix]  = NULL;
    callV[ix] = corRestCorStart(urlV[ix], CorVerbPost, "/ngsi-ld/ex/v1/ha/changes", NULL, 0, bodyP, NULL, haAckTimeoutMs, &kalloc, &whyV[ix]);
  }

  for (int ix = 0; ix < ups; ix++)
  {
    bool ok = false;

    if (callV[ix] != NULL)
    {
      CorRestCorResponse resp;

      if (corRestCorWait(callV[ix], &resp, &whyV[ix]) == true)
      {
        ok = ((resp.status >= 200) && (resp.status <= 299));
        if (ok == false)
          whyV[ix] = "an error status";
      }
    }

    if (ok == false)
    {
      pthread_mutex_lock(&peerMutex);
      HaPeer* peerP = peerLookup(aliasV[ix]);
      if (peerP != NULL)
        peerDown(peerP, &change, (whyV[ix] != NULL)? whyV[ix] : "no answer");
      pthread_mutex_unlock(&peerMutex);
    }
  }

  COR_T(CtHa, "HA peers: %s '%s' (tenant '%s') pushed to %d peer(s)", kindName(kind), id, change.tenant, ups);

  corAllocBufferReset(&kalloc, false);
}



// -----------------------------------------------------------------------------
//
// peerAdd - peerMutex held; NULL when the group is full
//
static HaPeer* peerAdd(const char* alias, const char* url, uint64_t bootId)
{
  if (peerN == (int) (sizeof(peerV) / sizeof(peerV[0])))
  {
    COR_E("HA peers: more than %d brokers in the group - '%s' is left out", peerN, alias);
    return NULL;
  }

  HaPeer* peerP = &peerV[peerN];

  memset(peerP, 0, sizeof(HaPeer));
  snprintf(peerP->alias, sizeof(peerP->alias), "%s", alias);
  snprintf(peerP->url,   sizeof(peerP->url),   "%s", url);
  peerP->bootId = bootId;

  __atomic_store_n(&peerN, peerN + 1, __ATOMIC_RELEASE);

  COR_I("HA peers: '%s' (%s) is in the group", alias, url);

  return peerP;
}



// -----------------------------------------------------------------------------
//
// peerRemove - a peer gone from the group (no lease in the shared database); peerMutex held
//
static void peerRemove(HaPeer* peerP)
{
  COR_I("HA peers: '%s' (%s) has left the group", peerP->alias, peerP->url);

  if (leftN < 64)
    memcpy(leftV[leftN++], peerP->alias, sizeof(leftV[0]));
  else
    resyncWanted = true;  // no room to remember it: whoever comes back, the caches cannot tell - resync now

  backlogFree(peerP);
  if (peerP->backlogV != NULL)
    free(peerP->backlogV);

  int ix = peerP - peerV;

  if (ix < peerN - 1)
    peerV[ix] = peerV[peerN - 1];

  __atomic_store_n(&peerN, peerN - 1, __ATOMIC_RELEASE);
}



// -----------------------------------------------------------------------------
//
// memberFind - the member of that alias in the shared database, while its lease holds; false if there is none
//
static bool memberFind(const char* alias, DbHaMember* memberP, CorAlloc* kaP)
{
  DbHaMember* memberV = NULL;
  int         members = 0;

  if (db.haMemberList(kaP, &memberV, &members) != DB_OK)
    return false;

  for (int ix = 0; ix < members; ix++)
  {
    if (strcmp(memberV[ix].alias, alias) == 0)
    {
      *memberP = memberV[ix];
      return true;
    }
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// haPeersHello -
//
bool haPeersHello(const char* alias, const char* url, const char* bootIdHex, char* why, int whySize)
{
  if ((alias == NULL) || (url == NULL) || (bootIdHex == NULL))
  {
    snprintf(why, whySize, "alias, url and bootId are all needed");
    return false;
  }

  if (strcmp(alias, selfAlias) == 0)
  {
    snprintf(why, whySize, "'%s' is this broker's own alias - two brokers of the group have the same --csourceAlias", alias);
    COR_E("HA peers: a broker at %s says it is '%s' - this broker's own --csourceAlias: each broker of the group needs its own", url, alias);
    return false;
  }

  uint64_t bootId = strtoull(bootIdHex, NULL, 16);

  //
  // Only a member the shared database lists - under that very url and boot number - is let in: a hello is not
  // something anyone can send to get pushes
  //
  char        kaBuffer[4 * 1024];
  CorAlloc    kalloc;
  DbHaMember  member;
  bool        listed;

  corAllocBufferInit(&kalloc, kaBuffer, sizeof(kaBuffer), 8 * 1024, NULL, "ha-hello");
  listed = memberFind(alias, &member, &kalloc) && (strcmp(member.url, url) == 0) && (member.bootId == bootId);
  corAllocBufferReset(&kalloc, false);

  if (listed == false)
  {
    snprintf(why, whySize, "'%s' at %s is not a member of the group (no lease in the database under that url and bootId)", alias, url);
    return false;
  }

  pthread_mutex_lock(&peerMutex);

  HaPeer* peerP = peerLookup(alias);

  if (peerP == NULL)
  {
    peerAdd(alias, url, bootId);

    for (int ix = 0; ix < leftN; ix++)
    {
      if (strcmp(leftV[ix], alias) == 0)
      {
        COR_I("HA peers: '%s' is back in the group - resynchronising the caches with the database", alias);
        memcpy(leftV[ix], leftV[--leftN], sizeof(leftV[0]));
        resyncWanted = true;
        break;
      }
    }
  }
  else
  {
    if (peerP->bootId != bootId)
    {
      //
      // Started again: it may have died between a write and its push - what it wrote then, we never heard of
      //
      COR_I("HA peers: '%s' has started again - resynchronising the caches with the database", alias);
      peerP->bootId = bootId;
      resyncWanted  = true;
    }

    snprintf(peerP->url, sizeof(peerP->url), "%s", url);

    //
    // It answers: whatever it missed goes to it now, not at the next try
    //
    if (peerP->down == true)
      peerP->nextTryMs = 0;
  }

  pthread_cond_signal(&wakeCond);
  pthread_mutex_unlock(&peerMutex);

  return true;
}



// -----------------------------------------------------------------------------
//
// haPeersResyncRequest -
//
void haPeersResyncRequest(void)
{
  pthread_mutex_lock(&peerMutex);
  resyncWanted = true;
  pthread_cond_signal(&wakeCond);
  pthread_mutex_unlock(&peerMutex);
}



// -----------------------------------------------------------------------------
//
// resyncAll - every tenant's caches, and the @contexts, made to match the database
//
// The @contexts: every row of the database refreshed into the cache. A hosted @context deleted while the delete's
// push was lost stays in the cache - the cache holds downloaded @contexts too, which the database does not have, so
// an @context the database lacks is not one to drop.
//
static void resyncAll(void)
{
  haStateBind(&tenant0);
  tenantCacheResync(&tenant0);

  for (Tenant* tP = __atomic_load_n(&tenantList, __ATOMIC_ACQUIRE); tP != NULL; tP = tP->next)
  {
    if (tP->snapshotId != NULL)
      continue;

    haStateBind(tP);
    tenantCacheResync(tP);
  }

  if (db.contextList != NULL)
  {
    DbContextRow* rowV = NULL;
    int           rows = 0;

    haStateBind(NULL);

    if (db.contextList(&corRest.kalloc, &rowV, &rows) == DB_OK)
    {
      for (int ix = 0; ix < rows; ix++)
      {
        if (rowV[ix].id != NULL)
          contextCacheItemRefresh(rowV[ix].id);
      }
    }
  }
}



// -----------------------------------------------------------------------------
//
// peerRetry - a down peer: hello, then what it missed; true if it took both
//
// The backlog is taken out while it is sent - a push meanwhile starts a new one, sent at the next round - and put
// back if the peer did not take it.
//
static void peerRetry(const char* alias, const char* url)
{
  BacklogArg arg = { NULL, 0, false };

  pthread_mutex_lock(&peerMutex);
  HaPeer* peerP = peerLookup(alias);
  if (peerP != NULL)
  {
    arg.changeV       = peerP->backlogV;
    arg.changes       = peerP->backlogN;
    arg.resync        = peerP->overflow;
    peerP->backlogV    = NULL;
    peerP->backlogN    = 0;
    peerP->backlogSize = 0;
    peerP->overflow    = false;
  }
  pthread_mutex_unlock(&peerMutex);

  if (peerP == NULL)
    return;

  bool ok = peerSend(url, "/ngsi-ld/ex/v1/ha/members", helloBody, NULL, 1000);

  if ((ok == true) && ((arg.changes > 0) || (arg.resync == true)))
    ok = peerSend(url, "/ngsi-ld/ex/v1/ha/changes", backlogBody, &arg, 1000);

  pthread_mutex_lock(&peerMutex);
  peerP = peerLookup(alias);

  if (ok == true)
  {
    for (int ix = 0; ix < arg.changes; ix++)
      free(arg.changeV[ix].id);

    if ((peerP != NULL) && (peerP->backlogN == 0) && (peerP->overflow == false))
    {
      COR_I("HA peers: '%s' (%s) answers again - %d missed change(s)%s sent", alias, url, arg.changes, (arg.resync == true)? " and a resync" : "");
      peerP->down = false;
    }
  }
  else if (peerP != NULL)
  {
    //
    // Put back, before what came in meanwhile (the order does not matter - each is a re-read - but it reads better)
    //
    for (int ix = 0; ix < arg.changes; ix++)
    {
      if (peerP->overflow == false)
        backlogAdd(peerP, &arg.changeV[ix]);
      free(arg.changeV[ix].id);
    }

    if (arg.resync == true)
    {
      backlogFree(peerP);
      peerP->overflow = true;
    }

    peerP->tries     += 1;
    peerP->nextTryMs  = nowMs() + ((peerP->tries < 4)? (1000 << peerP->tries) : 8000);
  }
  else
  {
    for (int ix = 0; ix < arg.changes; ix++)
      free(arg.changeV[ix].id);
  }

  pthread_mutex_unlock(&peerMutex);

  if (arg.changeV != NULL)
    free(arg.changeV);
}



// -----------------------------------------------------------------------------
//
// peerThreadMain - the lease renewed, the down peers retried, a resync run when asked; nothing else
//
static void* peerThreadMain(void* unused)
{
  int64_t nextLeaseMs = nowMs() + 10000;

  (void) unused;

  pthread_mutex_lock(&peerMutex);

  while (stopping == false)
  {
    struct timespec until;

    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 1;
    pthread_cond_timedwait(&wakeCond, &peerMutex, &until);

    if (stopping == true)
      break;

    bool resync  = resyncWanted;
    resyncWanted = false;

    //
    // The down peers whose time has come
    //
    char    aliasV[64][136];
    char    urlV[64][256];
    int64_t downSinceV[64];
    int     retries = 0;
    int64_t now     = nowMs();

    for (int ix = 0; ix < peerN; ix++)
    {
      if ((peerV[ix].down == true) && (peerV[ix].nextTryMs <= now))
      {
        memcpy(aliasV[retries], peerV[ix].alias, sizeof(aliasV[0]));
        memcpy(urlV[retries],   peerV[ix].url,   sizeof(urlV[0]));
        downSinceV[retries] = peerV[ix].downSinceMs;
        ++retries;
      }
    }

    pthread_mutex_unlock(&peerMutex);

    if (now >= nextLeaseMs)
    {
      if (db.haMemberPut(selfAlias, selfUrl, selfBootId, now + 30000) != DB_OK)
        COR_E("HA peers: the lease of '%s' could not be renewed - the others drop this broker from the group in 30 s", selfAlias);
      nextLeaseMs = now + 10000;
    }

    if (resync == true)
    {
      haApplyWait();  // never before this broker's own caches are loaded
      resyncAll();
    }

    for (int ix = 0; ix < retries; ix++)
    {
      peerRetry(aliasV[ix], urlV[ix]);

      //
      // Down for longer than a lease, and no lease in the database: it has left the group
      //
      if (now - downSinceV[ix] > 30000)
      {
        char        kaBuffer[4 * 1024];
        CorAlloc    kalloc;
        DbHaMember  member;
        bool        listed;

        corAllocBufferInit(&kalloc, kaBuffer, sizeof(kaBuffer), 8 * 1024, NULL, "ha-member");
        listed = memberFind(aliasV[ix], &member, &kalloc);
        corAllocBufferReset(&kalloc, false);

        if (listed == false)
        {
          pthread_mutex_lock(&peerMutex);
          HaPeer* peerP = peerLookup(aliasV[ix]);
          if ((peerP != NULL) && (peerP->down == true))
            peerRemove(peerP);
          pthread_mutex_unlock(&peerMutex);
        }
      }
    }

    pthread_mutex_lock(&peerMutex);
  }

  pthread_mutex_unlock(&peerMutex);

  return NULL;
}



// -----------------------------------------------------------------------------
//
// The database's own write functions, and the ones put in their place
//
// Every write of a subscription, a registration or an @context goes through the driver - a request's, the notifier's
// (a subscription stopped after too many failed notifications), a migration's - so it is there, and only there, that a
// change is pushed: after the database took it, so that a peer re-reading it finds it. The counters' flushes are not
// wrapped: a broker's counters are its own.
//
static DbSubscriptionCreateFunc   subCreate0;
static DbSubscriptionUpdateFunc   subUpdate0;
static DbSubscriptionReplaceFunc  subReplace0;
static DbSubscriptionDeleteFunc   subDelete0;
static DbRegistrationCreateFunc   regCreate0;
static DbRegistrationUpdateFunc   regUpdate0;
static DbRegistrationDeleteFunc   regDelete0;
static DbContextSaveFunc          ctxSave0;
static DbContextDeleteFunc        ctxDelete0;

static int subCreate(Tenant* tP, const char* id, CorNode* subP)
{
  int r = subCreate0(tP, id, subP);
  if (r == DB_OK) haPeersPush(HaSubscription, HaOpUpsert, tP, id);
  return r;
}

static int subUpdate(Tenant* tP, const char* id, CorNode* fragmentP)
{
  int r = subUpdate0(tP, id, fragmentP);
  if (r == DB_OK) haPeersPush(HaSubscription, HaOpUpsert, tP, id);
  return r;
}

static int subReplace(Tenant* tP, const char* id, CorNode* subP)
{
  int r = subReplace0(tP, id, subP);
  if (r == DB_OK) haPeersPush(HaSubscription, HaOpUpsert, tP, id);
  return r;
}

static int subDelete(Tenant* tP, const char* id)
{
  int r = subDelete0(tP, id);
  if (r == DB_OK) haPeersPush(HaSubscription, HaOpDelete, tP, id);
  return r;
}

static int regCreate(Tenant* tP, const char* id, CorNode* regP)
{
  int r = regCreate0(tP, id, regP);
  if (r == DB_OK) haPeersPush(HaRegistration, HaOpUpsert, tP, id);
  return r;
}

static int regUpdate(Tenant* tP, const char* id, CorNode* fragmentP)
{
  int r = regUpdate0(tP, id, fragmentP);
  if (r == DB_OK) haPeersPush(HaRegistration, HaOpUpsert, tP, id);
  return r;
}

static int regDelete(Tenant* tP, const char* id)
{
  int r = regDelete0(tP, id);
  if (r == DB_OK) haPeersPush(HaRegistration, HaOpDelete, tP, id);
  return r;
}

static int ctxSave(const char* id, const char* url, int kind, const char* body)
{
  int r = ctxSave0(id, url, kind, body);
  if (r == DB_OK) haPeersPush(HaContext, HaOpUpsert, NULL, id);
  return r;
}

static int ctxDelete(const char* id)
{
  int r = ctxDelete0(id);
  if (r == DB_OK) haPeersPush(HaContext, HaOpDelete, NULL, id);
  return r;
}



// -----------------------------------------------------------------------------
//
// dbWrap - the wrappers put in the driver, for each write function it has
//
static void dbWrap(void)
{
  if (db.subscriptionCreate  != NULL) { subCreate0  = db.subscriptionCreate;  db.subscriptionCreate  = subCreate;  }
  if (db.subscriptionUpdate  != NULL) { subUpdate0  = db.subscriptionUpdate;  db.subscriptionUpdate  = subUpdate;  }
  if (db.subscriptionReplace != NULL) { subReplace0 = db.subscriptionReplace; db.subscriptionReplace = subReplace; }
  if (db.subscriptionDelete  != NULL) { subDelete0  = db.subscriptionDelete;  db.subscriptionDelete  = subDelete;  }
  if (db.registrationCreate  != NULL) { regCreate0  = db.registrationCreate;  db.registrationCreate  = regCreate;  }
  if (db.registrationUpdate  != NULL) { regUpdate0  = db.registrationUpdate;  db.registrationUpdate  = regUpdate;  }
  if (db.registrationDelete  != NULL) { regDelete0  = db.registrationDelete;  db.registrationDelete  = regDelete;  }
  if (db.contextSave         != NULL) { ctxSave0    = db.contextSave;         db.contextSave         = ctxSave;    }
  if (db.contextDelete       != NULL) { ctxDelete0  = db.contextDelete;       db.contextDelete       = ctxDelete;  }
}



// -----------------------------------------------------------------------------
//
// selfUrlBuild - cor://<the advertised endpoint's host>:<corPort>
//
static bool selfUrlBuild(const char* endpoint, unsigned short corPort)
{
  //
  // A bare IPv6 address (--haHost from a Kubernetes downward API: status.podIP) - two colons or more, no scheme, no
  // brackets - is the host as a whole
  //
  const char* firstColon = strchr(endpoint, ':');

  if ((endpoint[0] != '[') && (strstr(endpoint, "://") == NULL) && (firstColon != NULL) && (strchr(firstColon + 1, ':') != NULL))
  {
    snprintf(selfUrl, sizeof(selfUrl), "cor://[%s]:%u", endpoint, corPort);
    return true;
  }

  const char* hostP = strstr(endpoint, "://");
  hostP = (hostP != NULL)? hostP + 3 : endpoint;

  const char* endP;

  if (hostP[0] == '[')                             // [IPv6]
  {
    endP = strchr(hostP, ']');
    if (endP == NULL)
      return false;
    ++endP;
  }
  else
  {
    endP = hostP;
    while ((*endP != 0) && (*endP != ':') && (*endP != '/'))
      ++endP;
  }

  if (endP == hostP)
    return false;

  snprintf(selfUrl, sizeof(selfUrl), "cor://%.*s:%u", (int) (endP - hostP), hostP, corPort);
  return true;
}



// -----------------------------------------------------------------------------
//
// haPeersInit -
//
bool haPeersInit(const char* alias, const char* endpoint, unsigned short corPort)
{
  if ((db.haMemberPut == NULL) || (db.haMemberList == NULL))
    COR_X(1, "-ha peers keeps the group's members in the database the brokers share, and the '%s' plugin keeps none - use '--database mongoc'",
          (db.alias != NULL)? db.alias : "current");

  if (corPort == 0)
    COR_X(1, "-ha peers: the brokers of the group reach each other over cor:// - give this one a --corPort");

  if ((alias == NULL) || (alias[0] == 0) || (endpoint == NULL) || (selfUrlBuild(endpoint, corPort) == false))
    COR_X(1, "-ha peers: no name (--csourceAlias) or no address (--haHost, --httpEndpoint) for this broker in the group");

  snprintf(selfAlias, sizeof(selfAlias), "%s", alias);

  while (selfBootId == 0)
  {
    if (getrandom(&selfBootId, sizeof(selfBootId), 0) != (ssize_t) sizeof(selfBootId))
      COR_X(1, "-ha peers: no random number for the boot id (%s)", strerror(errno));
  }

  //
  // In first, then the others read: of two brokers starting at once, each finds the other, or the later one finds
  // the earlier - and its hello tells the earlier one
  //
  if (db.haMemberPut(selfAlias, selfUrl, selfBootId, nowMs() + 30000) != DB_OK)
    COR_X(1, "-ha peers: this broker could not be put in the group's members (see the error above)");

  char         kaBuffer[8 * 1024];
  CorAlloc     kalloc;
  DbHaMember*  memberV = NULL;
  int          members = 0;

  corAllocBufferInit(&kalloc, kaBuffer, sizeof(kaBuffer), 16 * 1024, NULL, "ha-init");

  if (db.haMemberList(&kalloc, &memberV, &members) != DB_OK)
    COR_X(1, "-ha peers: the group's members could not be read (see the error above)");

  for (int ix = 0; ix < members; ix++)
  {
    if (strcmp(memberV[ix].alias, selfAlias) == 0)
      continue;

    if (strcmp(memberV[ix].url, selfUrl) == 0)
      COR_X(1, "-ha peers: '%s' and this broker ('%s') have the same address, %s - each broker of the group needs its own (--haHost)",
            memberV[ix].alias, selfAlias, selfUrl);

    pthread_mutex_lock(&peerMutex);
    HaPeer* peerP = peerAdd(memberV[ix].alias, memberV[ix].url, memberV[ix].bootId);
    pthread_mutex_unlock(&peerMutex);

    if ((peerP != NULL) && (peerSend(memberV[ix].url, "/ngsi-ld/ex/v1/ha/members", helloBody, NULL, 1000) == false))
    {
      pthread_mutex_lock(&peerMutex);
      peerDown(peerP, NULL, "no answer to the hello");
      pthread_mutex_unlock(&peerMutex);
    }
  }

  corAllocBufferReset(&kalloc, false);

  dbWrap();

  COR_I("HA peers: '%s' (%s) joined a group of %d broker(s)", selfAlias, selfUrl, peerN + 1);

  if (pthread_create(&peerThread, NULL, peerThreadMain, NULL) != 0)
    COR_X(1, "-ha peers: the peers' thread could not be started");

  peerThreadRunning = true;

  return true;
}



// -----------------------------------------------------------------------------
//
// haPeersStop -
//
void haPeersStop(void)
{
  if (peerThreadRunning == false)
    return;

  pthread_mutex_lock(&peerMutex);
  stopping = true;
  pthread_cond_signal(&wakeCond);
  pthread_mutex_unlock(&peerMutex);

  pthread_join(peerThread, NULL);
  peerThreadRunning = false;

  if (db.haMemberDelete != NULL)
    db.haMemberDelete(selfAlias);
}
