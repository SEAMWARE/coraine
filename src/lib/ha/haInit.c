//
// FILE            haInit.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//

#include <stddef.h>                                      // NULL
#include <stdio.h>                                       // snprintf
#include <string.h>                                      // strcmp, strtok
#include <unistd.h>                                      // usleep

#include "corLog/corLog.h"                               // KT_*
#include "corNgsild/CorNgsild.h"                         // ldCsourceAliasBase, ldBrokerHttpEndpoint

#include "db/DbDriver.h"                                 // db
#include "troe/TroeDriver.h"                             // troe
#include "coraineTraceLevels.h"                         // CtHa
#include "ha/haEventApply.h"                             // haEventApply
#include "ha/haPeers.h"                                  // haPeersInit
#include "ha/haInit.h"                                   // Own interface



// -----------------------------------------------------------------------------
//
// haChannel - the --high-availability (-ha) option (see haInit.h)
//
char* haChannel = NULL;



// -----------------------------------------------------------------------------
//
// haApplyEnabled - are the caches loaded?
//
// The channel is started BEFORE the caches are loaded, on purpose (see haInit.h),
// so an event can arrive before there is anything to apply it to. It waits here.
//
// A condition variable would do the same thing with more machinery: this is
// waited on once per broker start, by one thread, for a few milliseconds at
// most. 'volatile' is what makes the poll actually re-read it.
//
static volatile bool haApplyEnabled = false;



// -----------------------------------------------------------------------------
//
// haApplyEnable -
//
void haApplyEnable(void)
{
  haApplyEnabled = true;
}



// -----------------------------------------------------------------------------
//
// haApplyWait -
//
void haApplyWait(void)
{
  while (haApplyEnabled == false)
    usleep(10000);
}



// -----------------------------------------------------------------------------
//
// sharedTroeCheck - the history must be shared too
//
// Every broker records the history of the writes it serves, so with a TRoE store inside the process (corDB, ramDB)
// each instance holds its own share of it, and a temporal query answers with whatever part the instance it reached
// happens to have. Accepted: the stores outside the process - and none.
//
static void sharedTroeCheck(const char* channel)
{
  const char* troeAlias = (troe.alias != NULL)? troe.alias : "none";

  if ((strcmp(troeAlias, "timescale") != 0) && (strcmp(troeAlias, "none") != 0))
    COR_X(1, "-ha %s needs a temporal store shared by every broker instance; '--troe %s' keeps the history inside "
            "each broker, so every instance would hold only the history of the writes it served. Use '--troe timescale'",
          channel, troeAlias);
}



// -----------------------------------------------------------------------------
//
// haInit -
//
bool haInit(unsigned short corPort)
{
  if ((haChannel == NULL) || (haChannel[0] == 0))
  {
    COR_T(CtHa, "HA is off (no -ha)");
    return true;
  }

  //
  // "mongo", "peers", or both, comma-separated, in any order
  //
  bool mongo = false;
  bool peers = false;
  char channels[64];

  snprintf(channels, sizeof(channels), "%s", haChannel);

  for (char* tokenP = strtok(channels, ","); tokenP != NULL; tokenP = strtok(NULL, ","))
  {
    if      (strcmp(tokenP, "mongo") == 0)  mongo = true;
    else if (strcmp(tokenP, "peers") == 0)  peers = true;
    else
      COR_X(1, "-ha %s: '%s' is not an HA channel - 'mongo' (MongoDB change streams, a replica set), 'peers' (the brokers push "
              "their changes to each other, any MongoDB), or both: 'mongo,peers'", haChannel, tokenP);
  }

  sharedTroeCheck(haChannel);

  if (peers == true)
  {
#if COR_FEATURE_HA_PEERS
    if (haPeersInit(ldCsourceAliasBase, (haHost != NULL)? haHost : ldBrokerHttpEndpoint, corPort) == false)
      return false;
    COR_T(CtHa, "HA: the brokers of the group push their changes to each other");
#else
    (void) corPort;
    COR_X(1, "-ha peers: not in this build (COR_FEATURE_HA_PEERS=OFF)");
#endif
  }

  if (mongo == true)
  {
    //
    // The change feed is the database's own, so only the DB plugin can produce
    // it - and only a plugin whose store is shared by the other instances in the
    // first place. An in-memory store is nobody else's: there is no change to
    // learn about, and pretending otherwise would leave the deployment believing
    // its caches are in sync.
    //
    if (db.haWatchStart == NULL)
      COR_X(1, "-ha mongo needs a database plugin that can report what another broker instance wrote; the '%s' plugin cannot. "
              "Point the broker at a shared database",
            (db.alias != NULL)? db.alias : "current");

    COR_T(CtHa, "HA: the database change feed is a channel");
    return (db.haWatchStart(haEventApply) == DB_OK);
  }

  return true;
}
