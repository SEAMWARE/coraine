//
// FILE            timescaleHistoryWrite.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// Direct write paths for the temporal-write endpoints (§ 11.2.2,
// § 11.2.3, § 11.2.4, § 11.2.7). Bypass the current-state DB and
// the event-deferral pipeline — the client is dictating history
// directly, so we INSERT (or DELETE) into the TRoE tables under
// one transaction on a connection from the tenant's pool.
//
// The Create / Add-Attrs paths reuse the row-insert primitives in
// timescaleEvent.c by wrapping each EntityTemporal instance in a
// `{"<datasetId>": <instance>}` envelope and synthesising a TroeEvent.
// Per-instance modifiedAtNs values are offset by 1 ms each so the
// schema's (entity_id, attr_name, dataset_id, modified_at, op) PK
// stays unique even when many instances share an observedAt.
//

#include <stddef.h>                                       // NULL
#include <stdbool.h>                                      // bool
#include <stdint.h>                                       // uint64_t
#include <stdio.h>                                        // snprintf
#include <stdlib.h>                                       // strtoll, atoi
#include <string.h>                                       // strcmp, memset
#include <libpq-fe.h>                                     // PG*

#include "corLog/corLog.h"                                // COR_E, COR_W
#include "corTree/CorNode.h"                              // CorNode
#include "corTree/corTreeLookup.h"                        // corTreeLookup
#include "corTree/corTreeBuilder.h"                       // corTreeObject, corTreeChildAdd
#include "corJson/corJsonRender.h"                        // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                    // corJsonFastRenderSize
#include "corAlloc/corAlloc.h"                            // corAlloc
#include "corAlloc/corAllocStrdup.h"                      // corAllocStrdup

#include "corRest/CorRestState.h"                           // corRest

#include "troe/TroeDriver.h"                              // TroeEvent, TROE_*

#include "temporal/timescale/timescaleGlobals.h"          // timescaleConn
#include "temporal/timescale/timescalePool.h"             // timescaleConnGet, timescaleConnRelease, timescalePoolDrop
#include "temporal/timescale/timescaleEvent.h"            // timescaleExec*Locked
#include "corNgsild/ldTermId.h"                           // ldTermId, CorTerm*
#include "temporal/timescale/timescaleHistoryWrite.h"     // Own interface



// -----------------------------------------------------------------------------
//
// rowCount - how many rows one table holds for an entity. Diagnostics only:
// the caller has already decided, and this says what it decided against.
// -1 when the query itself failed, so "none" and "could not tell" stay apart.
//
static int rowCount(const char* table, const char* entityId)
{
  char sql[128];
  snprintf(sql, sizeof(sql), "SELECT count(*) FROM %s WHERE entity_id = $1", table);

  const char* paramV[1] = { entityId };
  PGresult*   res       = PQexecParams(timescaleConn, sql, 1, NULL, paramV, NULL, NULL, 0);

  if ((PQresultStatus(res) != PGRES_TUPLES_OK) || (PQntuples(res) == 0))
  {
    PQclear(res);
    return -1;
  }

  int n = atoi(PQgetvalue(res, 0, 0));
  PQclear(res);
  return n;
}



// -----------------------------------------------------------------------------
//
// entityHasRows - quick existence check against troe_entities.
// Operates on the thread-local timescaleConn.
//
static bool entityHasRows(const char* entityId)
{
  const char* paramV[1] = { entityId };
  PGresult* res = PQexecParams(timescaleConn,
    "SELECT 1 FROM troe_entities WHERE entity_id = $1 LIMIT 1",
    1, NULL, paramV, NULL, NULL, 0);
  if (PQresultStatus(res) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: troe_entities existence SELECT failed: %s",
          PQerrorMessage(timescaleConn));
    PQclear(res);
    return false;
  }
  bool exists = (PQntuples(res) > 0);
  PQclear(res);
  return exists;
}



// -----------------------------------------------------------------------------
//
// attrHasRows - quick existence check against troe_attrs for a given attr.
// Operates on the thread-local timescaleConn.
//
static bool attrHasRows(const char* entityId, const char* attrName)
{
  const char* paramV[2] = { entityId, attrName };
  PGresult* res = PQexecParams(timescaleConn,
    "SELECT 1 FROM troe_attrs WHERE entity_id = $1 AND attr_name = $2 LIMIT 1",
    2, NULL, paramV, NULL, NULL, 0);
  if (PQresultStatus(res) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: troe_attrs existence SELECT failed: %s",
          PQerrorMessage(timescaleConn));
    PQclear(res);
    return false;
  }
  bool exists = (PQntuples(res) > 0);
  PQclear(res);
  return exists;
}



// -----------------------------------------------------------------------------
//
// timescaleTenantDrop - drop a tenant's entire temporal database.
//
// Used by the snapshot lifecycle: when a snapshot is deleted or purged,
// the broker calls db.tenantDrop on the snap-tenant; this is the TRoE
// counterpart so the per-snapshot temporal database doesn't leak.
//
// Each tenant owns its own physical database, so the drop is a single
// DROP DATABASE — instant and bloat-free, vs the old DELETE-WHERE-tenant.
// The default tenant is never dropped (timescalePoolDrop guards on the
// empty name).
//
int timescaleTenantDrop(Tenant* tenantP)
{
  return timescalePoolDrop(tenantP);
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalDelete - § 11.2.7 Delete Temporal Evolution.
//
int timescaleEntityTemporalDelete(Tenant* tenantP, const char* entityId)
{
  if (entityId == NULL || entityId[0] == 0)
    return TROE_ERR;

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  if (!entityHasRows(entityId))
  {
    //
    // A 404 here is usually honest - the entity never had a temporal
    // representation - and roughly forty-five of them are normal in a full ETSI
    // run. But ONE of them is not honest, and it is the one behind the nightly's
    // 021_23/021_25 failures: the purge answers "nothing to delete" and the rows
    // are in the store afterwards anyway, so the entity stays in every temporal
    // query for good.
    //
    // The two counts are what tells the honest 404 from the other kind, and they
    // are asked for SEPARATELY on purpose: this check looks at troe_entities,
    // while the temporal-query selector keys its EXISTS off troe_attrs. Rows in
    // one and not the other is a state that cannot be reasoned about from the
    // outside - it has to be measured at the moment the decision is made, which
    // is here.
    //
    COR_W("timescale: temporal delete found nothing for '%s' - troe_entities rows: %d, troe_attrs rows: %d",
          entityId, rowCount("troe_entities", entityId), rowCount("troe_attrs", entityId));

    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }

  const char* paramV[1] = { entityId };

  // Single statement per table — both DELETEs run in autocommit since
  // they're independent and either succeeding leaves the store in a
  // consistent (partial) state. For atomicity we wrap in BEGIN/COMMIT.
  PGresult* r = PQexec(timescaleConn, "BEGIN");
  PQclear(r);

  PGresult* attrsR = PQexecParams(timescaleConn,
    "DELETE FROM troe_attrs WHERE entity_id = $1",
    1, NULL, paramV, NULL, NULL, 0);
  if (PQresultStatus(attrsR) != PGRES_COMMAND_OK)
  {
    COR_E("timescale: troe_attrs DELETE failed: %s", PQerrorMessage(timescaleConn));
    PQclear(attrsR);
    PQclear(PQexec(timescaleConn, "ROLLBACK"));
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_ERR;
  }
  PQclear(attrsR);

  PGresult* entR = PQexecParams(timescaleConn,
    "DELETE FROM troe_entities WHERE entity_id = $1",
    1, NULL, paramV, NULL, NULL, 0);
  if (PQresultStatus(entR) != PGRES_COMMAND_OK)
  {
    COR_E("timescale: troe_entities DELETE failed: %s", PQerrorMessage(timescaleConn));
    PQclear(entR);
    PQclear(PQexec(timescaleConn, "ROLLBACK"));
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_ERR;
  }
  PQclear(entR);

  PQclear(PQexec(timescaleConn, "COMMIT"));
  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalAttrDelete - § 11.2.4 Delete Attribute from Temporal.
//
// deleteAll==true → all instances of the attr regardless of datasetId.
// deleteAll==false + datasetId==NULL → only the default dataset (dataset_id='').
// deleteAll==false + datasetId!=NULL → only that dataset.
//
int timescaleEntityTemporalAttrDelete(Tenant* tenantP, const char* entityId,
                                      const char* attrName,
                                      const char* datasetId, bool deleteAll)
{
  if (entityId == NULL || attrName == NULL)
    return TROE_ERR;

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  if (!entityHasRows(entityId))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }
  if (!attrHasRows(entityId, attrName))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }

  PGresult* res = NULL;
  if (deleteAll)
  {
    const char* paramV[2] = { entityId, attrName };
    res = PQexecParams(timescaleConn,
      "DELETE FROM troe_attrs WHERE entity_id = $1 AND attr_name = $2",
      2, NULL, paramV, NULL, NULL, 0);
  }
  else
  {
    const char* paramV[3] = { entityId, attrName, (datasetId != NULL) ? datasetId : "" };
    res = PQexecParams(timescaleConn,
      "DELETE FROM troe_attrs WHERE entity_id = $1 AND attr_name = $2 AND dataset_id = $3",
      3, NULL, paramV, NULL, NULL, 0);
  }

  if (PQresultStatus(res) != PGRES_COMMAND_OK)
  {
    COR_E("timescale: troe_attrs attr-delete failed: %s", PQerrorMessage(timescaleConn));
    PQclear(res);
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_ERR;
  }
  PQclear(res);

  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// instanceWrap - wrap an EntityTemporal instance into the DB-model snapshot
// shape that timescaleExecAttrInsertLocked / extractCols expects:
//   { "<datasetId-or-@none>": <instance> }
//
// The wrapper is a fresh CorObject; the instance child node is rehomed (its
// `next` pointer is stomped) — caller must not iterate the original parent
// array further after wrapping.
//
static CorNode* instanceWrap(CorNode* instanceP)
{
  CorNode* dsP = corTreeLookup(instanceP, "datasetId");
  const char* dsKey = (dsP != NULL && dsP->type == CorString) ? dsP->value.s : "@none";

  CorNode* wrap = corTreeObject(corRest.kallocP, NULL);
  // Detach the instance from its array parent and rename for the wrapper.
  instanceP->next = NULL;
  ldNodeRename(instanceP, (char*) dsKey);
  corTreeChildAdd(wrap, instanceP);
  return wrap;
}



// -----------------------------------------------------------------------------
//
// insertInstanceRows - walk an EntityTemporal tree and insert one row per
// (attribute, instance) into troe_attrs. Operates on the thread-local
// timescaleConn, within a transaction begun by the caller.
//
// modAtNs0 = base modified-at (request start time). Successive instances
// receive +1 ms offsets so the PK stays unique under shared observedAt.
//
static int insertInstanceRows(Tenant* tenantP, const char* entityId,
                              const char* entityType, CorNode* rootP,
                              uint64_t modAtNs0)
{
  uint64_t nsOffset = 0;

  // IMPORTANT: instanceWrap stomps the wrapped node's ->next, which
  // breaks this iteration if attrP itself is wrapped (single-object
  // attr branch). Capture nextP up-front and we're safe in both branches.
  CorNode* attrP = rootP->value.head;
  while (attrP != NULL)
  {
    CorNode* nextAttrP = attrP->next;

    if (attrP->name == NULL ||
        attrP->name[0] == '@' ||
        ldTermId(attrP) == CorTermId ||
        ldTermId(attrP) == CorTermType ||
        ldTermId(attrP) == CorTermScope ||
        ldTermId(attrP) == CorTermCreatedAt ||
        ldTermId(attrP) == CorTermModifiedAt)
    {
      attrP = nextAttrP;
      continue;
    }

    // EntityTemporal: each attribute is an array of instance objects.
    // Tolerate single-object form (some clients omit the array).
    if (attrP->type == CorArray)
    {
      // instanceWrap stomps each instance's ->next. Capture nextP before wrapping.
      CorNode* instP = attrP->value.head;
      while (instP != NULL)
      {
        CorNode* nextInstP = instP->next;

        TroeEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.op           = TroeOpAttrCreated;
        ev.tenantP      = tenantP;
        ev.entityId     = entityId;
        ev.entityType   = entityType;
        ev.attrName     = attrP->name;
        ev.modifiedAtNs = modAtNs0 + nsOffset;
        ev.attrSnapshot = instanceWrap(instP);

        int r = timescaleExecAttrInsertLocked(&ev);
        if (r != TROE_OK) return r;

        nsOffset += 1000000;  // +1 ms
        instP = nextInstP;
      }
    }
    else if (attrP->type == CorObject)
    {
      TroeEvent ev;
      memset(&ev, 0, sizeof(ev));
      ev.op           = TroeOpAttrCreated;
      ev.tenantP      = tenantP;
      ev.entityId     = entityId;
      ev.entityType   = entityType;
      ev.attrName     = attrP->name;
      ev.modifiedAtNs = modAtNs0 + nsOffset;
      ev.attrSnapshot = instanceWrap(attrP);
      nsOffset += 1000000;

      int r = timescaleExecAttrInsertLocked(&ev);
      if (r != TROE_OK) return r;
    }

    attrP = nextAttrP;
  }
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalCreate - § 11.2.2 / TS 104-176 § 8.2.3.2 — Create or
// Update Temporal Evolution of an Entity.
//
// Spec lets the client send an EntityTemporal Fragment representing the
// initial history. We:
//   1. Insert one troe_entities row (op='created')
//   2. For each attr instance in the body, insert one troe_attrs row.
//
// Caller already validated the body shape and resolved id/type from it.
//
int timescaleEntityTemporalCreate(Tenant* tenantP, CorNode* rootP)
{
  if (rootP == NULL || rootP->type != CorObject)
    return TROE_ERR;

  CorNode* idP  = corTreeLookup(rootP, "id");
  CorNode* typeP = corTreeLookup(rootP, "type");
  if (idP == NULL || idP->type != CorString || idP->value.s[0] == 0)
    return TROE_ERR;
  // § 5.2.6.4.2 - one type name or an array of them.
  if (typeP == NULL)
    return TROE_ERR;
  if ((typeP->type == CorArray) && (typeP->value.head == NULL))
    return TROE_ERR;
  if ((typeP->type != CorArray) && ((typeP->type != CorString) || (typeP->value.s[0] == 0)))
    return TROE_ERR;

  const char* entityId   = idP->value.s;
  const char* entityType = (typeP->type == CorString) ? typeP->value.s : NULL;
  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  // § 11.2.2.4: if the temporal evolution already exists, the operation
  // is an update — instances are appended. Pre-check so the service
  // routine can return 204 (update) vs 201 (create) per TS 104-176 § 8.2.3.2.
  bool existed = false;
  {
    const char* idParam[1] = { entityId };
    PGresult* eRes = PQexecParams(timescaleConn,
      "SELECT 1 FROM troe_entities WHERE entity_id = $1 LIMIT 1",
      1, NULL, idParam, NULL, NULL, 0);
    if (PQresultStatus(eRes) == PGRES_TUPLES_OK && PQntuples(eRes) > 0)
      existed = true;
    PQclear(eRes);
  }

  PGresult* beginR = PQexec(timescaleConn, "BEGIN");
  PQclear(beginR);

  // Entity row — only on first creation. For updates the entity row
  // already exists; we skip the troe_entities insert so we don't pile
  // up redundant 'created' rows on every append.
  if (!existed)
  {
    TroeEvent eEv;
    memset(&eEv, 0, sizeof(eEv));
    eEv.op           = TroeOpEntityCreated;
    eEv.tenantP      = tenantP;
    eEv.entityId     = entityId;
    eEv.entityType   = entityType;
    // The snapshot is what carries a multi-type list: entityType above is only
    // set for the single-name form (see entityTypeArrayLiteral).
    eEv.entitySnapshot = rootP;
    eEv.modifiedAtNs = corRest.requestStartTime;

    int r = timescaleExecEntityInsertLocked(&eEv);
    if (r != TROE_OK)
    {
      PQclear(PQexec(timescaleConn, "ROLLBACK"));
      timescaleConn = NULL;
      timescaleConnRelease(cP);
      return r;
    }
  }

  // Attr rows.
  int r = insertInstanceRows(tenantP, entityId, entityType, rootP, corRest.requestStartTime);
  if (r != TROE_OK)
  {
    PQclear(PQexec(timescaleConn, "ROLLBACK"));
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return r;
  }

  PQclear(PQexec(timescaleConn, "COMMIT"));
  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return existed ? TROE_UPDATED : TROE_OK;
}



// -----------------------------------------------------------------------------
//
// extractInstanceFromBody - find the single instance object in the body of a
// PATCH /attrs/{attr}/{instance} request (§ 11.2.5.3).
//
// Tolerate either:
//   (a) { "speed": [ { "type":"Property","value":42, ... } ] }   — fragment
//   (b) { "type":"Property","value":42, "observedAt":"..." }     — bare instance
//
static CorNode* extractInstanceFromBody(CorNode* bodyP)
{
  if (bodyP == NULL || bodyP->type != CorObject)
    return NULL;

  // Case (b): the body itself is the instance.
  CorNode* tP = corTreeLookup(bodyP, "type");
  if (tP != NULL && tP->type == CorString)
  {
    const char* t = tP->value.s;
    if (strcmp(t, "Property") == 0 || strcmp(t, "Relationship") == 0 ||
        strcmp(t, "GeoProperty") == 0 || strcmp(t, "LanguageProperty") == 0 ||
        strcmp(t, "VocabProperty") == 0 || strcmp(t, "ListProperty") == 0 ||
        strcmp(t, "ListRelationship") == 0 || strcmp(t, "JsonProperty") == 0)
      return bodyP;
  }

  // Case (a): walk children for the first attr-shaped array.
  for (CorNode* fP = bodyP->value.head; fP != NULL; fP = fP->next)
  {
    if (fP->name == NULL)                           continue;
    if (fP->name[0] == '@')                         continue;
    if (ldTermId(fP) == CorTermId)          continue;
    if (ldTermId(fP) == CorTermType)        continue;
    if (ldTermId(fP) == CorTermScope)       continue;
    if (ldTermId(fP) == CorTermCreatedAt)   continue;
    if (ldTermId(fP) == CorTermModifiedAt)  continue;

    if (fP->type == CorArray && fP->value.head != NULL)
      return fP->value.head;
    if (fP->type == CorObject)
      return fP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// instanceExists - does (entity, attr, instance) name a row? Caller holds mutex.
//
static bool instanceExists(const char* entityId,
                           const char* attrName, const char* instanceId)
{
  const char* paramV[3] = { entityId, attrName, instanceId };
  PGresult* res = PQexecParams(timescaleConn,
    "SELECT 1 FROM troe_attrs "
    " WHERE entity_id = $1 AND attr_name = $2 AND instance_id = $3 LIMIT 1",
    3, NULL, paramV, NULL, NULL, 0);
  if (PQresultStatus(res) != PGRES_TUPLES_OK)
  {
    COR_E("timescale: instance lookup failed: %s", PQerrorMessage(timescaleConn));
    PQclear(res);
    return false;
  }
  bool exists = (PQntuples(res) > 0);
  PQclear(res);
  return exists;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalInstanceModify - § 11.2.5 / TS 104-176 § 8.6.3.1.
//
// Replaces the value-bearing columns of the row identified by instanceId
// and bumps modified_at to now() per § 11.2.5.4 ("modifiedAt shall be set
// to the timestamp corresponding to this modification"). The PK is
// instance_id, so modified_at is free to change.
//
int timescaleEntityTemporalInstanceModify(Tenant* tenantP, const char* entityId,
                                          const char* attrName,
                                          const char* instanceId,
                                          CorNode* rootP)
{
  if (entityId == NULL || attrName == NULL ||
      instanceId == NULL || rootP == NULL)
    return TROE_ERR;

  CorNode* instP = extractInstanceFromBody(rootP);
  if (instP == NULL)
    return TROE_ERR;  // Caller maps to 400.

  CorNode* valueP = corTreeLookup(instP, "value");
  CorNode* observP = corTreeLookup(instP, "observedAt");

  // Render typed columns from the instance's value node.
  const char* v_text   = NULL;
  const char* v_number = NULL;
  const char* v_bool   = NULL;
  const char* v_compnd = NULL;

  if (valueP != NULL)
  {
    if (valueP->type == CorString)
      v_text = valueP->value.s;
    else if (valueP->type == CorInt)
    {
      char* buf = (char*) corAlloc(&corRest.kalloc, 32);
      snprintf(buf, 32, "%lld", (long long) valueP->value.i);
      v_number = buf;
    }
    else if (valueP->type == CorFloat)
    {
      char* buf = (char*) corAlloc(&corRest.kalloc, 64);
      snprintf(buf, 64, "%.17g", valueP->value.f);
      v_number = buf;
    }
    else if (valueP->type == CorBoolean)
    {
      v_bool = valueP->value.b ? "t" : "f";
    }
    else if (valueP->type == CorObject || valueP->type == CorArray)
    {
      int   sz  = corJsonFastRenderSize(valueP) + 1;
      char* buf = (char*) corAlloc(&corRest.kalloc, sz);
      corJsonFastRender(valueP, buf);
      v_compnd = buf;
    }
  }

  const char* obsAtIso = (observP != NULL && observP->type == CorString) ? observP->value.s : NULL;

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  if (!entityHasRows(entityId))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }
  if (!instanceExists(entityId, attrName, instanceId))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }

  // $1=entity_id, $2=attr_name, $3=instance_id,
  // $4=v_text, $5=v_number, $6=v_bool, $7=v_compound, $8=observed_at
  const char* paramV[8];
  paramV[0] = entityId;
  paramV[1] = attrName;
  paramV[2] = instanceId;
  paramV[3] = v_text;
  paramV[4] = v_number;
  paramV[5] = v_bool;
  paramV[6] = v_compnd;
  paramV[7] = obsAtIso;

  // Reset all value columns then apply the supplied ones — a Modify that
  // only carries "value" cleanly clears any prior compound/bool of that row.
  // modified_at is bumped to the broker's request-start time per § 11.2.5.4
  // (faster than a postgres-side now() and consistent with the INSERT path).
  char tsExpr[64];
  timescaleNsToSqlTimestamp(corRest.requestStartTime, tsExpr, sizeof(tsExpr));

  char sql[1024];
  snprintf(sql, sizeof(sql),
    "UPDATE troe_attrs "
    "   SET v_text     = $4, "
    "       v_number   = $5::double precision, "
    "       v_bool     = $6::boolean, "
    "       v_compound = $7::jsonb, "
    "       observed_at = COALESCE($8::timestamptz, observed_at), "
    "       modified_at = %s "
    " WHERE entity_id = $1 AND attr_name = $2 AND instance_id = $3",
    tsExpr);

  PGresult* res = PQexecParams(timescaleConn, sql, 8, NULL, paramV, NULL, NULL, 0);

  if (PQresultStatus(res) != PGRES_COMMAND_OK)
  {
    COR_E("timescale: instance UPDATE failed: %s", PQerrorMessage(timescaleConn));
    PQclear(res);
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_ERR;
  }
  PQclear(res);

  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalInstanceDelete - § 11.2.6 / TS 104-176 § 8.6.3.2.
//
int timescaleEntityTemporalInstanceDelete(Tenant* tenantP, const char* entityId,
                                          const char* attrName, const char* instanceId)
{
  if (entityId == NULL || attrName == NULL || instanceId == NULL)
    return TROE_ERR;

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  if (!entityHasRows(entityId))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }
  if (!instanceExists(entityId, attrName, instanceId))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }

  const char* paramV[3] = { entityId, attrName, instanceId };
  PGresult* res = PQexecParams(timescaleConn,
    "DELETE FROM troe_attrs "
    " WHERE entity_id = $1 AND attr_name = $2 AND instance_id = $3",
    3, NULL, paramV, NULL, NULL, 0);

  if (PQresultStatus(res) != PGRES_COMMAND_OK)
  {
    COR_E("timescale: instance DELETE failed: %s", PQerrorMessage(timescaleConn));
    PQclear(res);
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_ERR;
  }
  PQclear(res);

  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return TROE_OK;
}



// -----------------------------------------------------------------------------
//
// timescaleEntityTemporalAttrsAdd - § 11.2.3 / TS 104-176 § 8.4.3.1 — Add Attributes
// to Temporal Evolution of an Entity.
//
// The target entity must already exist in TRoE (otherwise → TROE_NOT_FOUND).
// No new entity-level row is written — only per-attribute instances.
//
int timescaleEntityTemporalAttrsAdd(Tenant* tenantP, const char* entityId, CorNode* rootP)
{
  if (entityId == NULL || rootP == NULL || rootP->type != CorObject)
    return TROE_ERR;

  TimescaleConn* cP = timescaleConnGet(tenantP);
  if (cP == NULL) return TROE_ERR;
  timescaleConn = cP->conn;

  if (!entityHasRows(entityId))
  {
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return TROE_NOT_FOUND;
  }

  //
  // § 11.2.3.4: "If type is included in the EntityTemporal Fragment and it
  // includes Entity Type names that are not yet in the target Temporal Evolution
  // of an Entity, add them to the list of Entity Type names of the target."
  //
  // Merged into the Entity's most recent troe_entities row: that row is what the
  // renderer and the type filter read, and there is no entity-level "updated" op
  // to append instead (created / replaced / deleted are the only ones, and
  // "replaced" would misdescribe an attribute append).
  //
  // The concatenation only appends names not already present, so the existing
  // order is kept and the output stays deterministic. The denormalised copy in
  // troe_attrs.entity_type is deliberately not rewritten - it is not what the
  // type filter reads, and rewriting every attribute row of an Entity to record
  // one new type name is not worth it.
  //
  {
    char        typeLit[1024];
    CorNode*    typeP = corTreeLookup(rootP, "type");
    int         pos   = 0;

    typeLit[pos++] = '{';

    if ((typeP != NULL) && (typeP->type == CorArray))
    {
      bool first = true;
      for (CorNode* tP = typeP->value.head; tP != NULL; tP = tP->next)
      {
        if ((tP->type != CorString) || (tP->value.s == NULL) || (tP->value.s[0] == 0))
          continue;
        if (!first)
          typeLit[pos++] = ',';
        first = false;
        pos = troeTypeNameQuoted(tP->value.s, typeLit, pos, sizeof(typeLit));
      }
    }
    else if ((typeP != NULL) && (typeP->type == CorString) && (typeP->value.s != NULL) && (typeP->value.s[0] != 0))
      pos = troeTypeNameQuoted(typeP->value.s, typeLit, pos, sizeof(typeLit));

    typeLit[pos++] = '}';
    typeLit[pos]   = 0;

    if (pos > 2)   // anything other than "{}"
    {
      const char* tParamV[2] = { entityId, typeLit };
      PGresult*   uRes = PQexecParams(timescaleConn,
        "UPDATE troe_entities SET entity_type = entity_type || "
        "  ARRAY(SELECT t FROM unnest($2::text[]) AS t WHERE NOT (t = ANY(entity_type))) "
        "WHERE entity_id = $1 "
        "  AND modified_at = (SELECT max(modified_at) FROM troe_entities WHERE entity_id = $1)",
        2, NULL, tParamV, NULL, NULL, 0);

      if (PQresultStatus(uRes) != PGRES_COMMAND_OK)
      {
        COR_E("timescale: entity_type merge failed: %s", PQerrorMessage(timescaleConn));
        PQclear(uRes);
        timescaleConn = NULL;
        timescaleConnRelease(cP);
        return TROE_ERR;
      }
      PQclear(uRes);
    }
  }

  // entity_type is left to the INSERT: with the column a TEXT[] the stored list
  // no longer fits TroeEvent's single-name field, and the troe_attrs INSERT
  // already falls back to the type list on this Entity's most recent
  // troe_entities row. entityHasRows above is the existence check the old
  // lookup doubled as.

  PGresult* beginR = PQexec(timescaleConn, "BEGIN");
  PQclear(beginR);

  int r = insertInstanceRows(tenantP, entityId, NULL, rootP, corRest.requestStartTime);
  if (r != TROE_OK)
  {
    PQclear(PQexec(timescaleConn, "ROLLBACK"));
    timescaleConn = NULL;
    timescaleConnRelease(cP);
    return r;
  }

  PQclear(PQexec(timescaleConn, "COMMIT"));
  timescaleConn = NULL;
  timescaleConnRelease(cP);
  return TROE_OK;
}
