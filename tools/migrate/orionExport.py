#!/usr/bin/env python3
#
# FILE            orionExport.py
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# The READER half of a migration from an Orion (NGSIv2) deployment to coraine (doc/migration.md):
# reads Orion's MongoDB, as Orion's published database model describes it, and writes a coraine
# migration stream - one JSON record per line, expanded NGSI-LD, system timestamps as they were.
# The WRITER half is coraine-import.
#
#   orionExport.py --scan --context ctx.jsonld > scan.json                  # what is there, what lacks a long name
#   orionExport.py --context ctx.jsonld --rename rename.json --relationships refRoom > stream.ndjson
#   coraine-import -db corDB --dbDir /var/lib/coraine --file stream.ndjson
#
# NGSIv2 expands nothing; NGSI-LD names everything by IRI. Every entity type, attribute name and metadata
# name - and every NGSIv2 attribute type that becomes a valueType - is expanded with the user's @context
# (--context), the same @context the broker's NGSIv2 API then expands v2 requests with, so both APIs
# serve ONE dataset. A name the @context does not define is an error, unless --vocab.
#
# NGSI-LD restricts entity type, Property and Relationship names (TS 104 175 5.2.2.3): a letter, then letters,
# digits and '_' (or prefix:name). NGSIv2 allows far more ('temp-in', 'a.b', '1stFloor'): such a name is renamed
# (--rename, the new names picked by the user, the scan lists the names that need it), or its entities are
# not exported.
#
# Needs pymongo.
#
import argparse
import datetime
import json
import os
import re
import sys
import urllib.parse
import urllib.request

from v2Q import QError, qTranslate, geoQ



# -----------------------------------------------------------------------------
#
# warn -
#
def warn(text):
    sys.stderr.write('orionExport: ' + text + '\n')



# -----------------------------------------------------------------------------
#
# Time - Orion keeps creDate/modDate (and a DateTime attribute's value) as epoch seconds, a double with
# a millisecond fraction; expDate as a BSON Date
#
def isoFromEpoch(seconds):
    if seconds is None:
        return None
    ms = int(round(float(seconds) * 1000))
    dt = datetime.datetime.fromtimestamp(ms // 1000, tz=datetime.timezone.utc)
    return dt.strftime('%Y-%m-%dT%H:%M:%S') + '.%03dZ' % (ms % 1000)


def isoFromDate(d):
    if d.tzinfo is not None:
        d = d.astimezone(datetime.timezone.utc).replace(tzinfo=None)
    return d.strftime('%Y-%m-%dT%H:%M:%S') + '.%03dZ' % (d.microsecond // 1000)



# -----------------------------------------------------------------------------
#
# dotted - a key of a Mongo document cannot hold a '.', so Orion writes '=' for each '.' of a name
#
def dotted(eqName):
    return eqName.replace('=', '.')



# -----------------------------------------------------------------------------
#
# isUri - an NGSI-LD id is a URI: a scheme, a colon, something after it
#
URI = re.compile(r'^[A-Za-z][A-Za-z0-9+.-]*:[^\s]+$')

def isUri(s):
    return isinstance(s, str) and URI.match(s) is not None



# -----------------------------------------------------------------------------
#
# validName - an NGSI-LD entity type, Property or Relationship name (TS 104 175 5.2.2.3): a Unicode letter, then
# letters, digits and '_'; or prefix:name, both halves so. A name that is an IRI already is a long name: valid.
#
NAME = re.compile(r'^[^\W\d_]\w*(:[^\W\d_]\w*)?$')

def validName(name):
    return NAME.match(name) is not None or (':' in name and isUri(name) and '//' in name)



# -----------------------------------------------------------------------------
#
# Context - the user's @context (and the NGSI-LD core context), enough of JSON-LD to expand terms
#
# A term the core context defines stays short (the core context cannot be overridden, and the stream
# carries core terms short). A term of the user's context becomes its IRI; a compact IRI 'p:x' whose
# prefix the context defines becomes the prefix's IRI + x; any other 'scheme:...' is an IRI already.
# Nothing else expands - unless 'vocab' is set: then the context's @vocab (else the core context's
# default-context) expands it.
#
HERE         = os.path.dirname(os.path.abspath(__file__))
CORE_FILE    = os.path.join(HERE, 'ngsi-ld-core-context-v1.9.jsonld')
CORE_VOCAB   = 'https://uri.etsi.org/ngsi-ld/default-context/'

class Context:
    def __init__(self, source, vocab):
        with open(CORE_FILE, encoding='utf-8') as f:
            core = json.load(f)['@context']
        self.core   = {k for k, v in core.items() if not k.startswith('@')}
        self.terms  = {}
        self.vocab  = None
        self.useVocab = vocab
        self.loaded = set()
        if source is not None:
            self.load(source)

    def fetch(self, source):
        if re.match(r'^https?://', source):
            req = urllib.request.Request(source, headers={'Accept': 'application/ld+json, application/json'})
            with urllib.request.urlopen(req, timeout=30) as r:
                return json.loads(r.read().decode('utf-8'))
        with open(source, encoding='utf-8') as f:
            return json.load(f)

    def load(self, source):
        if source in self.loaded:
            return
        self.loaded.add(source)
        if 'ngsi-ld-core-context' in source:           # the core context: already in
            return
        doc = self.fetch(source)
        self.add(doc.get('@context') if isinstance(doc, dict) and '@context' in doc else doc)

    def add(self, ctx):
        if ctx is None:
            return
        if isinstance(ctx, str):
            self.load(ctx)
        elif isinstance(ctx, list):
            for c in ctx:
                self.add(c)
        elif isinstance(ctx, dict):
            for k, v in ctx.items():
                if k == '@vocab':
                    self.vocab = v
                elif k.startswith('@'):
                    continue
                elif isinstance(v, str):
                    self.terms[k] = v
                elif isinstance(v, dict) and isinstance(v.get('@id'), str):
                    self.terms[k] = v['@id']

    def iri(self, value, depth=0):
        # a term definition's value: a compact IRI resolves through its prefix
        if depth < 10 and ':' in value and not value.startswith('//'):
            prefix, rest = value.split(':', 1)
            if prefix in self.terms and not rest.startswith('//'):
                return self.iri(self.terms[prefix], depth + 1) + rest
        if depth < 10 and value in self.terms:
            return self.iri(self.terms[value], depth + 1)
        return value

    def expand(self, name):
        # the long name of a short one; None: undefined
        if name in self.core:
            return name
        if name in self.terms:
            return self.iri(self.terms[name])
        if ':' in name:
            prefix, rest = name.split(':', 1)
            if prefix in self.terms and not rest.startswith('//'):
                return self.iri(name)
            if URI.match(name):
                return name
        if self.useVocab:
            return (self.vocab or CORE_VOCAB) + name
        return None



# -----------------------------------------------------------------------------
#
# Geo - an NGSIv2 geo attribute as a GeoJSON geometry (lon,lat, as NGSI-LD and GeoJSON have it)
#
# NGSIv2's geo:point, geo:line, geo:box and geo:polygon write points 'lat, lon'; geo:json is GeoJSON.
#
GEO_TYPES = ('geo:point', 'geo:line', 'geo:box', 'geo:polygon', 'geo:json')

def lonLat(s):
    lat, lon = [float(x) for x in s.split(',')]
    return [lon, lat]


def geometry(v2Type, value):
    if v2Type == 'geo:json':
        return value
    if v2Type == 'geo:point':
        return {'type': 'Point', 'coordinates': lonLat(value)}
    if v2Type == 'geo:line':
        return {'type': 'LineString', 'coordinates': [lonLat(p) for p in value]}
    if v2Type == 'geo:polygon':
        ring = [lonLat(p) for p in value]
        if ring[0] != ring[-1]:
            ring.append(ring[0])
        return {'type': 'Polygon', 'coordinates': [ring]}
    if v2Type == 'geo:box':
        (w, s), (e, n) = lonLat(value[0]), lonLat(value[1])
        return {'type': 'Polygon', 'coordinates': [[[w, s], [e, s], [e, n], [w, n], [w, s]]]}
    raise ValueError('not a geo type: ' + v2Type)



# -----------------------------------------------------------------------------
#
# hasEmptyArray - NGSI-LD takes no empty array as a value (doc/migration.md), but a JsonProperty's json
#
# arrayOfOne - nor keeps an array of one as a Property's value: in JSON-LD it is its element (an NGSI-LD answer gives
# ["a"] as "a"); a JsonProperty's json is kept as it is
#
def arrayOfOne(v):
    return isinstance(v, list) and len(v) == 1


def hasEmptyArray(v):
    if isinstance(v, list):
        return len(v) == 0 or any(hasEmptyArray(x) for x in v)
    if isinstance(v, dict):
        return any(hasEmptyArray(x) for x in v.values())
    return False



# -----------------------------------------------------------------------------
#
# derivedV2Type - the NGSIv2 type the broker's NGSIv2 API gives an attribute that has no valueType
#
# The API types an NGSI-LD attribute by its form: a Property by its JSON value (Number, Text, Boolean,
# StructuredValue, None), a TemporalProperty by its key (DateTime, Date, Time), a GeoProperty geo:json,
# a JsonProperty by its json the same way as a Property's value. An NGSIv2 type that this already gives
# back is not stored; any other becomes the attribute's valueType - so a migrated entity reads back
# through the NGSIv2 API as it was.
#
def jsonKind(v):
    if v is None:                 return 'None'
    if isinstance(v, bool):       return 'Boolean'
    if isinstance(v, (int, float)): return 'Number'
    if isinstance(v, str):        return 'Text'
    return 'StructuredValue'


def derivedV2Type(ld):
    t = ld['type']
    if t == 'Property':          return jsonKind(ld.get('value'))
    if t == 'JsonProperty':      return jsonKind(ld.get('json'))
    if t == 'GeoProperty':       return 'geo:json'
    if t == 'TemporalProperty':  return 'DateTime'
    if t == 'ListRelationship':  return 'Relationship'     # NGSIv2 has one Relationship type, for one entity or several
    return t



# -----------------------------------------------------------------------------
#
# Exporter - one pass over a deployment: scan (count, report) or export (write the stream)
#
class Problems:
    def __init__(self):
        self.undefined = {}      # (what, name) -> count
        self.invalid   = {}      # (what, name) -> count: not an NGSI-LD name, and not renamed

    def undefinedName(self, what, name):
        self.undefined[(what, name)] = self.undefined.get((what, name), 0) + 1

    def invalidName(self, what, name):
        self.invalid[(what, name)] = self.invalid.get((what, name), 0) + 1


# RENAMED - the names --rename renames: the scan's keys, and the kind of name each holds
RENAMED = {'entityTypes': 'entity type', 'attributeNames': 'attribute name', 'metadataNames': 'metadata name'}

class Exporter:
    def __init__(self, ctx, relationships, idRule, idRuleAll, rename=None):
        self.ctx           = ctx
        self.relationships = set(relationships)
        self.idRule        = idRule
        self.idRuleAll     = idRuleAll
        self.rename        = {what: (rename or {}).get(key, {}) for key, what in RENAMED.items()}
        self.problems      = Problems()
        self.contextUrl    = None

    # --- names
    def newName(self, what, v2Name):
        # the name the export writes: the user's rename, else the NGSIv2 name
        return self.rename.get(what, {}).get(v2Name, v2Name)

    def name(self, what, v2Name):
        short = self.newName(what, v2Name)
        if what in RENAMED.values() and not validName(short):
            self.problems.invalidName(what, v2Name)
            return None
        long = self.ctx.expand(short)
        if long is None:
            self.problems.undefinedName(what, short)
        return long

    # --- ids (D6/D7: an NGSI-LD id is a URI; the data owner picks how a v2 id becomes one)
    def newId(self, v2Id, v2Type, servicePath):
        if isUri(v2Id) and not self.idRuleAll:
            return v2Id
        scope = servicePath.strip('/').replace('/', ':')
        out   = self.idRule.replace('{id}', v2Id).replace('{type}', v2Type).replace('{servicePath}', servicePath).replace('{scope}', scope)
        out   = re.sub(':{2,}', ':', out)
        return out

    # --- values
    def timeValue(self, v):
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            return isoFromEpoch(v)
        if isinstance(v, datetime.datetime):
            return isoFromDate(v)
        return v

    def valueOf(self, v2Type, value, geo):
        # an NGSIv2 attribute (or metadata) value as an NGSI-LD attribute without its sub-attributes
        if geo:
            try:
                return {'type': 'GeoProperty', 'value': geometry(v2Type if v2Type in GEO_TYPES else 'geo:point', value)}
            except (ValueError, TypeError, IndexError, AttributeError):
                pass   # not a geometry: kept as the value it is, below
        if v2Type == 'DateTime' and value is not None:
            return {'type': 'TemporalProperty', 'dateTimeValue': self.timeValue(value)}
        if value is None or hasEmptyArray(value) or arrayOfOne(value):
            return {'type': 'JsonProperty', 'json': value}
        return {'type': 'Property', 'value': value}

    def withValueType(self, ld, v2Type, what):
        if v2Type in (None, '') or v2Type == derivedV2Type(ld):
            return ld
        vt = v2Type if v2Type in GEO_TYPES else self.name(what, v2Type)
        if vt is not None:
            ld['valueType'] = vt
        return ld

    def relationship(self, value, servicePath, attrName, refs):
        # a reference attribute's value: the id it names, as the migration renames it
        def one(v2Id):
            if not isinstance(v2Id, str):
                return None
            cands = refs.get(v2Id, [])
            if len(cands) > 1:
                cands = [c for c in cands if c[1] == servicePath] or cands
            if len(cands) > 1 and attrName.startswith('ref'):
                cands = [c for c in cands if c[2] == attrName[3:]] or cands
            if len(cands) == 1:
                return cands[0][0]
            if len(cands) == 0 and isUri(v2Id):
                return v2Id
            return None
        if isinstance(value, list):
            ids = [one(v) for v in value]
            return None if None in ids or len(ids) == 0 else {'type': 'ListRelationship', 'objectList': ids}
        target = one(value)
        return None if target is None else {'type': 'Relationship', 'object': target}

    # NGSIv2's unitCode where NGSI-LD gives the attribute none (only a Property or a ListProperty has the unitCode
    # member, a string): the sub-attribute V2_UNIT_CODE, which the NGSIv2 API plugin shows as the metadata unitCode
    def metadata(self, mdName, md, ldType):
        v2Type = md.get('type')
        value  = md.get('value')
        if mdName == 'unitCode':
            if isinstance(value, str) and ldType in ('Property', 'ListProperty'):
                return ('unitCode', value)
            return (V2_UNIT_CODE, self.withValueType(self.valueOf(v2Type, value, False), v2Type, 'metadata type'))
        long = self.name('metadata name', mdName)
        ld   = self.withValueType(self.valueOf(v2Type, value, v2Type in GEO_TYPES), v2Type, 'metadata type')
        return (long, ld)

    def attribute(self, doc, eqName, a, servicePath, refs, entityRef):
        name   = dotted(eqName)
        v2Type = a.get('type')
        value  = a.get('value')
        mds    = a.get('md') or {}

        # a geo attribute: a geo:* type (unless metadata ignoreType says it is none), or NGSIv1's
        # 'lat, lon' with metadata location WGS84
        legacyGeo = isinstance(mds.get('location'), dict) and str(mds['location'].get('value', '')).upper() in ('WGS84', 'WSG84')
        ignored   = isinstance(mds.get('ignoreType'), dict) and mds['ignoreType'].get('value') is True
        geo       = legacyGeo or (v2Type in GEO_TYPES and not ignored)

        # a Relationship: an attribute --relationships names (it must name entities), or of NGSIv2 type Relationship
        # when its value names entities - else that one is a Property, its valueType Relationship
        ld = None
        if name in self.relationships or v2Type == 'Relationship':
            ld = self.relationship(value, servicePath, name, refs)
            if ld is None and name in self.relationships:
                raise ValueError("%s: attribute '%s': %r names no entity of the migration and is no URI" % (entityRef, name, value))
            if ld is not None and v2Type == 'Text':      # NGSIv2's string: the user made it a Relationship
                v2Type = None
        if ld is None:
            ld = self.valueOf(v2Type, value, geo)
        ld = self.withValueType(ld, v2Type, 'attribute type')

        for eqMd, md in mds.items():
            mdName = dotted(eqMd)
            if legacyGeo and mdName == 'location':
                continue
            if not isinstance(md, dict):
                continue
            k, v = self.metadata(mdName, md, ld.get('type'))
            if k is not None:
                ld[k] = v

        if a.get('creDate') is not None: ld['createdAt']  = isoFromEpoch(a['creDate'])
        if a.get('modDate') is not None: ld['modifiedAt'] = isoFromEpoch(a['modDate'])

        return (self.name('attribute name', name), ld)

    def entity(self, doc, newId, refs):
        _id         = doc['_id']
        servicePath = _id.get('servicePath') or '/'
        entityRef   = '%s (type %s, servicePath %s)' % (_id['id'], _id.get('type'), servicePath)
        out         = {'id': newId, 'type': self.name('entity type', _id.get('type'))}

        if servicePath not in ('/', ''):
            out['scope'] = servicePath

        for eqName, a in (doc.get('attrs') or {}).items():
            if not isinstance(a, dict):
                continue
            if '()' in eqName:
                raise ValueError("%s: attribute '%s' is an NGSIv1 attribute with an id - not migrated" % (entityRef, eqName))
            name, ld = self.attribute(doc, eqName, a, servicePath, refs, entityRef)
            if name is not None:
                if name in out:
                    raise ValueError("%s: two attributes are '%s' after renaming" % (entityRef, name))
                out[name] = ld

        if doc.get('creDate') is not None: out['createdAt']  = isoFromEpoch(doc['creDate'])
        if doc.get('modDate') is not None: out['modifiedAt'] = isoFromEpoch(doc['modDate'])
        if isinstance(doc.get('expDate'), datetime.datetime):
            out['expiresAt'] = isoFromDate(doc['expDate'])

        return out



# -----------------------------------------------------------------------------
#
# tenantsOf - Orion keeps one database per service (tenant): '<prefix>' for the default one and
# '<prefix>-<service>' for each other
#
def tenantsOf(client, prefix):
    tenants = {}
    for name in client.list_database_names():
        if name == prefix:
            tenants[''] = name
        elif name.startswith(prefix + '-'):
            tenants[name[len(prefix) + 1:]] = name
    return tenants



# -----------------------------------------------------------------------------
#
# idMap - every entity of a tenant: its v2 key (id, type, servicePath) -> its NGSI-LD id, the v2 ids
# a reference may name, and the NGSI-LD ids two v2 entities would share (a rule that is not injective)
#
def idMap(db, ex):
    newIds = {}
    refs   = {}
    owners = {}
    for doc in db['entities'].find({}, {'_id': 1}):
        _id = doc['_id']
        key = (_id['id'], _id.get('type', ''), _id.get('servicePath') or '/')
        nid = ex.newId(*key)
        newIds[key] = nid
        refs.setdefault(key[0], []).append((nid, key[2], key[1]))
        owners.setdefault(nid, []).append(key)
    collisions = {nid: keys for nid, keys in owners.items() if len(keys) > 1}
    nonUri     = sorted(nid for nid in owners if not isUri(nid))
    return newIds, refs, collisions, nonUri



# -----------------------------------------------------------------------------
#
# Subscriptions - an NGSIv2 subscription (csubs) as an NGSI-LD Subscription that notifies as NGSIv2 notifies
#
# The NGSI-LD side of each NGSIv2 feature is the broker's (corNgsiV2's README): the formats x-ngsiv2-*, httpCustom
# mqttCustom and kafkaCustom (their templates, JEXL and contextReferences included), typePattern, alterationTypes
# (notificationTrigger + x-ngsiv2-notifyOn), jexlExpression (x-ngsiv2-jexlExpression), onlyChangedAttrs, covered,
# maxFailsLimit, notification.metadata (x-ngsiv2-metadata), MQTT retain (notifierInfo MQTT-Retain).
# q and mq become one NGSI-LD q (v2Q.py, as the NGSIv2 API translates them), the geo-query a geoQ on any GeoProperty,
# the service path a scopeQ - '/' the entities with no Scope (q '!scope'), '/#' all of them - as the NGSIv2 API's
# Fiware-ServicePath. The names are the export's: renamed (--rename), expanded with the @context.
#
# A subscription that cannot notify as it did is not migrated, and each reason is said (stderr, and the scan):
# NGSIv1 notifications, a name with no NGSI-LD name, a q the translation refuses, a JEXL (jexlExpression or a
# template's macro) naming an attribute or a metadata that --rename renames - the expression is not rewritten. An MQTT
# subscription is migrated (mqttEndpoint): it publishes in NGSIv2's format, the body alone, as Orion does.
#
# NGSIv2 registrations are never migrated: their providers speak NGSIv2/v1, NGSI-LD forwarding cannot reach them;
# NGSI-LD registrations replace them.
#
CUSTOM_PARTS = ('headers', 'qs', 'method', 'payload', 'json', 'ngsi')
V2_FORMATS   = ('normalized', 'keyValues', 'values', 'simplifiedNormalized', 'simplifiedKeyValues')
SUB_PREFIX   = 'urn:ngsi-ld:Subscription:'
JEXL_NAME    = re.compile(r'[A-Za-z_$][\w$]*')
JEXL_STRING  = re.compile(r"'(?:[^'\\]|\\.)*'|\"(?:[^\"\\]|\\.)*\"")
ERE_SPECIAL  = set('.[]()*+?{}|^$\\')


def ereEscape(s):
    # a literal in a POSIX extended regular expression (an idPattern)
    return ''.join('\\' + c if c in ERE_SPECIAL else c for c in s)


def jexlNames(expr):
    # the identifiers of a JEXL expression, its string literals left out
    return set(JEXL_NAME.findall(JEXL_STRING.sub(' ', expr)))


def macros(v):
    # the ${...} of a custom template, everywhere in it
    if isinstance(v, str):
        return re.findall(r'\$\{([^}]*)\}', v)
    if isinstance(v, dict):
        return [m for k, x in v.items() for m in macros(k) + macros(x)]
    if isinstance(v, list):
        return [m for x in v for m in macros(x)]
    return []


def flag(doc, key):
    # Orion stores its booleans as booleans, older versions as strings
    return str(doc.get(key, False)).lower() == 'true'


# NGSIv2's metadata unitCode on an attribute NGSI-LD gives no unitCode member (corNgsiV2's v2UnitCodeToLd)
V2_UNIT_CODE = 'https://uri.fiware.org/ns/v2#unitCode'

# the names of an NGSIv2 notification.metadata kept as they are: every metadata, the builtin ones, unitCode (NGSI-LD's)
MD_AS_IS = ('*', 'dateCreated', 'dateModified', 'previousValue', 'actionType', 'unitCode')


class SubExport:
    def __init__(self, ex, refs, contextUrl):
        self.ex         = ex
        self.refs       = refs          # v2 id -> [(NGSI-LD id, servicePath, type)]: the entities of the tenant
        self.contextUrl = contextUrl

    # the long name of an NGSIv2 name; None, and the reason, if it has none
    def name(self, what, v2Name, why):
        short = self.ex.newName(what, v2Name)
        if not validName(short):
            why.append("%s '%s' is no NGSI-LD name and not renamed (--rename)" % (what, v2Name))
            return None
        long = self.ex.ctx.expand(short)
        if long is None:
            why.append("%s '%s': the @context gives it no long name" % (what, short))
        return long

    # a JEXL (jexlExpression, a template's macros) naming an attribute or a metadata --rename renames: its context has
    # the new name, the expression the old one - not rewritten, the subscription not migrated
    def jexlRenamed(self, what, exprs, why):
        renamed = set()
        for kind in ('attribute name', 'metadata name'):
            for old, new in self.ex.rename.get(kind, {}).items():
                if old != new and any((old == e.strip()) or (old in jexlNames(e)) for e in exprs):
                    renamed.add(old)
        if renamed:
            why.append('%s names %s, renamed (--rename) - the JEXL is not rewritten' % (what, ', '.join(sorted(renamed))))

    # a name in q: by IRI, its dots written %2E (in q a dot separates an attribute from its sub-attribute)
    def qName(self, kind, v2Name, why):
        long = self.name('attribute name' if kind == 'attribute' else 'metadata name', v2Name, why)
        return None if long is None else long.replace('.', '%2E')

    # the template parts of an idRule around {id}, for a type and a service path; None: it depends on what is unknown
    def idAround(self, v2Type, servicePath):
        rule = self.ex.idRule
        if ('{type}' in rule and v2Type is None) or (('{servicePath}' in rule or '{scope}' in rule) and servicePath is None):
            return None
        scope = (servicePath or '/').strip('/').replace('/', ':')
        rule  = rule.replace('{type}', v2Type or '').replace('{servicePath}', servicePath or '/').replace('{scope}', scope)
        before, after = rule.split('{id}', 1)
        return before, after

    def selectors(self, doc, why):
        sp    = doc.get('servicePath') or '/#'
        spOne = None if ('#' in sp or ',' in sp) else sp
        out   = []
        for e in doc.get('entities') or []:
            v2Id, v2Type = e.get('id') or '', e.get('type') or ''
            idPattern    = flag(e, 'isPattern')
            typePattern  = flag(e, 'isTypePattern')
            sel = {}

            if typePattern:
                if v2Type in ('', '.*'):
                    sel['type'] = '*'
                else:
                    if self.contextUrl is None:
                        why.append("typePattern '%s': x-ngsiv2-typePattern matches the type as the subscription's "
                                   "jsonldContext names it - --contextUrl gives the @context's URL" % v2Type)
                    sel['x-ngsiv2-typePattern'] = v2Type
            elif v2Type == '':
                sel['type'] = '*'
            else:
                sel['type'] = self.name('entity type', v2Type, why)

            exactType = None if (typePattern or v2Type == '') else v2Type

            if idPattern:
                if v2Id not in ('', '.*'):
                    sel['idPattern'] = self.idPattern(v2Id, exactType, spOne, why)
                out.append(sel)
            elif v2Id != '':
                for nid in self.exactIds(v2Id, exactType, spOne, why):
                    out.append(dict(sel, id=nid))
            else:
                out.append(sel)
        return out

    # an exact NGSIv2 id: the NGSI-LD ids of the entities it names; the id rule's, if none is there yet
    def exactIds(self, v2Id, v2Type, servicePath, why):
        cands = [c for c in self.refs.get(v2Id, []) if (v2Type is None or c[2] == v2Type) and (servicePath is None or c[1] == servicePath)]
        nids  = sorted({c[0] for c in cands})
        if nids:
            return nids
        if isUri(v2Id) and not self.ex.idRuleAll:
            return [v2Id]
        around = self.idAround(v2Type, servicePath)
        if around is None:
            why.append("entity id '%s': no entity has it yet, and the id rule needs the %s" % (v2Id, 'type' if v2Type is None else 'service path'))
            return []
        nid = re.sub(':{2,}', ':', around[0] + v2Id + around[1])
        if not isUri(nid):
            why.append("entity id '%s': the id rule makes '%s' of it, no URI" % (v2Id, nid))
            return []
        return [nid]

    # an NGSIv2 idPattern on the ids the id rule makes: an anchor moves past the rule's text around {id} (optional
    # where the rule leaves URIs as they are); an unanchored pattern finds the NGSIv2 id inside the new one as it is
    def idPattern(self, p, v2Type, servicePath, why):
        if self.ex.idRule == '{id}' or not (p.startswith('^') or (p.endswith('$') and not p.endswith('\\$'))):
            return p
        around = self.idAround(v2Type, servicePath)
        if around is None:
            why.append("idPattern '%s' is anchored and the id rule needs the %s" % (p, 'type' if v2Type is None else 'service path'))
            return p
        before, after = (ereEscape(x) for x in around)
        opt = '' if self.ex.idRuleAll else '?'
        if p.startswith('^') and before != '':
            p = '^(' + before + ')' + opt + p[1:]
        if p.endswith('$') and not p.endswith('\\$') and after != '':
            p = p[:-1] + '(' + after + ')' + opt + '$'
        return p

    #
    # mqttEndpoint - an NGSIv2 MQTT notification (reference mqtt[s]://host:port, topic, qos, user, passwd) as the
    # NGSI-LD MQTT endpoint (TS 104 243): mqtt[s]://[user[:passwd]@]host:port/<topic> - the topic as it is, a leading
    # '/' kept - and notifierInfo MQTT-QoS, MQTT-Version mqtt3.1.1 (the version Orion publishes with). An x-ngsiv2-*
    # format publishes the notification alone, as NGSIv2 does. retain: notifierInfo MQTT-Retain true. mqttCustom: the
    # endpoint's x-ngsiv2-mqttCustom (topic, payload, json, ngsi, contextReferences) - the uri's topic the topic up to
    # its first macro, as the NGSIv2 API writes it. Not migrated: a user or password the URI cannot carry as it is
    # (':', '@', '/').
    #
    def mqttEndpoint(self, doc, ref, why):
        u = urllib.parse.urlsplit(ref)
        if u.scheme not in ('mqtt', 'mqtts') or not u.netloc:
            why.append('MQTT url %s is no mqtt[s]://host[:port]' % ref)
            return None
        topic  = doc['topic']
        custom = None
        if flag(doc, 'custom'):
            custom = self.template(doc, ('payload', 'json', 'ngsi'), why)
            custom['topic'] = topic
            if '${' in topic:
                topic = topic[:topic.index('${')]
            self.jexlRenamed('mqttCustom', macros([custom]), why)
        auth = ''
        user, passwd = doc.get('user'), doc.get('passwd')
        for what, v in (('user', user), ('password', passwd)):
            if v and any(c in v for c in ':@/'):
                why.append("MQTT %s with ':', '@' or '/' - the endpoint URI cannot carry it" % what)
        if user:
            auth = user + ((':' + passwd) if passwd else '') + '@'
        ep = {'uri': '%s://%s%s/%s' % (u.scheme, auth, u.netloc.rsplit('@', 1)[-1], topic),
              'notifierInfo': [{'key': 'MQTT-QoS', 'value': str(int(doc.get('qos') or 0))},
                               {'key': 'MQTT-Version', 'value': 'mqtt3.1.1'}]}
        if flag(doc, 'retain'):
            ep['notifierInfo'].append({'key': 'MQTT-Retain', 'value': 'true'})
        if custom is not None:
            ep['x-ngsiv2-mqttCustom'] = custom
        return ep

    #
    # kafkaEndpoint - an NGSIv2 Kafka notification (reference kafka://host[:port][,...], kafkaTopic, key, user, passwd,
    # saslMechanism, securityProtocol) as coraine's Kafka endpoint, as the NGSIv2 API writes it: kafka://host[:port]/<topic>
    # and the rest in notifierInfo (Kafka-Key, Kafka-User, ...). kafkaCustom: the endpoint's x-ngsiv2-kafkaCustom (topic,
    # key, headers, payload, json, ngsi, contextReferences) - the uri's topic the topic up to its first macro, "_" when it
    # starts with one.
    #
    def kafkaEndpoint(self, doc, ref, why):
        if not ref.startswith('kafka://') or '/' in ref[8:] or len(ref) == 8:
            why.append('Kafka url %s is no kafka://host[:port]' % ref)
            return None
        topic  = doc['kafkaTopic']
        key    = doc.get('key')
        info   = []
        custom = None
        if flag(doc, 'custom'):
            custom = self.template(doc, ('headers', 'payload', 'json', 'ngsi'), why)
            custom['topic'] = topic
            if key is not None:
                custom['key'] = key
            if '${' in topic:
                topic = topic[:topic.index('${')] or '_'
            self.jexlRenamed('kafkaCustom', macros([custom]), why)
        elif key is not None:
            info.append({'key': 'Kafka-Key', 'value': key})
        if doc.get('user') and doc.get('passwd'):
            if not doc.get('saslMechanism'):
                why.append('Kafka user and password without a saslMechanism')
            info += [{'key': 'Kafka-User',              'value': doc['user']},
                     {'key': 'Kafka-Password',          'value': doc['passwd']},
                     {'key': 'Kafka-SASL-Mechanism',    'value': doc.get('saslMechanism') or ''},
                     {'key': 'Kafka-Security-Protocol', 'value': doc.get('securityProtocol') or 'SASL_SSL'}]
        ep = {'uri': '%s/%s' % (ref, topic)}
        if info:
            ep['notifierInfo'] = info
        if custom is not None:
            ep['x-ngsiv2-kafkaCustom'] = custom
        return ep

    # template - a custom notification's template (httpCustom, mqttCustom, kafkaCustom): the parts given of parts, ngsi's attributes
    # with their metadata as 'metadata', contextReferences as it is
    def template(self, doc, parts, why):
        custom = {}
        for k in parts:
            if k in ('payload', 'ngsi'):
                continue
            if doc.get(k) not in (None, {}, ''):
                custom[k] = doc[k]
        if 'payload' in parts:
            if 'payload' in doc and doc['payload'] is None:
                custom['payload'] = None
            elif doc.get('payload'):
                custom['payload'] = doc['payload']
        if 'ngsi' in parts and isinstance(doc.get('ngsi'), dict):
            ngsi = {k: v for k, v in doc['ngsi'].items() if k in ('id', 'type')}
            for eqName, a in (doc['ngsi'].get('attrs') or {}).items():
                a = dict(a) if isinstance(a, dict) else {'value': a}
                if 'md' in a:
                    a['metadata'] = a.pop('md')
                a.pop('mdNames', None)     # the names of md's members, Orion's own bookkeeping
                ngsi[dotted(eqName)] = a
            custom['ngsi'] = ngsi
        if doc.get('contextReferences'):
            custom['contextReferences'] = self.contextReferences(doc, why)
        return custom

    # contextReferences - each one's id and type as the migration writes them: a literal id the NGSI-LD id of the
    # entity it names (exactIds - one), a literal type renamed (--rename); one with macros as it is (evaluated on the
    # migrated entity's values when notified)
    def contextReferences(self, doc, why):
        sp    = doc.get('servicePath') or '/#'
        spOne = None if ('#' in sp or ',' in sp) else sp
        out   = []
        for ref in doc['contextReferences']:
            if not isinstance(ref, dict):
                out.append(ref)
                continue
            ref    = dict(ref)
            v2Type = ref.get('type') if isinstance(ref.get('type'), str) and '${' not in ref['type'] else None
            if v2Type is not None:
                ref['type'] = self.ex.newName('entity type', v2Type)
            if isinstance(ref.get('id'), str) and '${' not in ref['id']:
                nids = self.exactIds(ref['id'], v2Type, spOne, why)
                if len(nids) == 1:
                    ref['id'] = nids[0]
                elif len(nids) > 1:
                    why.append("contextReferences id '%s' names %d entities (%s) - one is needed" % (ref['id'], len(nids), ', '.join(nids)))
            out.append(ref)
        return out

    def endpoint(self, doc, why):
        ref = doc.get('reference') or ''
        if doc.get('kafkaTopic'):
            return self.kafkaEndpoint(doc, ref, why)
        if doc.get('topic'):
            return self.mqttEndpoint(doc, ref, why)

        if not flag(doc, 'custom'):
            ep = {'uri': ref}
            if doc.get('timeout'):
                ep['timeout'] = int(doc['timeout'])
            return ep

        # httpCustom: Orion's reference is the custom url, macros and all
        custom = self.template(doc, ('headers', 'qs', 'method', 'json', 'payload', 'ngsi'), why)
        if doc.get('timeout'):
            custom['timeout'] = int(doc['timeout'])
        self.jexlRenamed('httpCustom', macros([ref, custom]), why)

        if '${' in ref:
            custom['url'] = ref
            u = urllib.parse.urlsplit(ref)
            if '${' in u.netloc or u.scheme not in ('http', 'https'):
                why.append("httpCustom url '%s': the endpoint's uri cannot be told from it" % ref)
                return None
            ref = '%s://%s/' % (u.scheme, u.netloc)
        ep = {'uri': ref}
        if custom:
            ep['x-ngsiv2-httpCustom'] = custom
        return ep

    def subscription(self, doc):
        why = []
        oid = str(doc['_id'])
        out = {'id': SUB_PREFIX + oid, 'type': 'Subscription'}

        fmt = doc.get('format')
        if fmt not in V2_FORMATS:
            why.append('notification format %s - NGSIv1' % (fmt if fmt is not None else 'none (NGSIv1)'))
        if doc.get('jexlExpression'):
            out['x-ngsiv2-jexlExpression'] = doc['jexlExpression']     # notified only if true (corNgsiV2's v2JexlMatch)
            self.jexlRenamed('jexlExpression', [doc['jexlExpression']], why)

        if doc.get('description'):
            out['description'] = doc['description']

        out['entities'] = self.selectors(doc, why)
        if any('x-ngsiv2-typePattern' in s for s in out['entities']) and self.contextUrl is not None:
            out['jsonldContext'] = self.contextUrl

        conds = [self.name('attribute name', dotted(c), why) for c in doc.get('conditions') or [] if isinstance(c, str)]
        if conds:
            out['watchedAttributes'] = conds

        expr = doc.get('expression') or {}
        sp   = doc.get('servicePath') or '/#'
        try:
            q = qTranslate(expr.get('q'), expr.get('mq'), lambda kind, n: self.qName(kind, n, why))
            if sp == '/':
                q = '!scope' if q is None else '(' + q + ');!scope'
            if q is not None:
                out['q'] = q
            g = geoQ(expr.get('georel'), expr.get('geometry'), expr.get('coords'))
            if g is not None:
                out['geoQ'] = g
        except QError as err:
            why.append(str(err))
        if sp not in ('/', '/#'):
            out['scopeQ'] = sp

        # alterationTypes: NGSI-LD's notificationTrigger, an update filtered by x-ngsiv2-notifyOn (corNgsiV2's README)
        alt      = doc.get('altTypes') or []
        level    = 'valueChange' if doc.get('notifyOnMetadataChange') is False else 'change'
        triggers = []
        if not alt or 'entityCreate' in alt:
            triggers.append('entityCreated')
        if not alt or 'entityUpdate' in alt or 'entityChange' in alt:
            triggers.append('entityUpdated')
            if 'entityUpdate' not in alt:
                out['x-ngsiv2-notifyOn'] = level
        if 'entityDelete' in alt:
            triggers.append('entityDeleted')
        out['notificationTrigger'] = triggers

        if doc.get('throttling') and doc['throttling'] > 0:
            out['throttling'] = doc['throttling']
        if doc.get('expiration') and 0 < doc['expiration'] < 1e11:
            out['expiresAt'] = isoFromEpoch(doc['expiration'])
        if doc.get('status') == 'inactive':
            out['isActive'] = False
        elif doc.get('status') == 'oneshot':
            out['oneshot'] = True                          # notifies once, then paused (inactive) - a PATCH of isActive true arms it again
        if doc.get('maxFailsLimit') and doc['maxFailsLimit'] > 0:
            out['x-ngsiv2-maxFailsLimit'] = int(doc['maxFailsLimit'])

        notification = {'format': 'x-ngsiv2-' + (fmt if fmt in V2_FORMATS else 'normalized')}
        attrs = [self.name('attribute name', dotted(a), why) for a in doc.get('attrs') or [] if isinstance(a, str)]
        if attrs and flag(doc, 'blacklist'):
            notification['omit'] = attrs                   # exceptAttrs: every attribute but these
        elif attrs:
            notification['attributes'] = attrs
        if flag(doc, 'onlyChanged'):
            notification['x-ngsiv2-onlyChangedAttrs'] = True
        if flag(doc, 'covered') and 'attributes' in notification:
            if flag(doc, 'onlyChanged'):
                why.append('covered and onlyChangedAttrs together')
            notification['x-ngsiv2-covered'] = True
        # notification.metadata: x-ngsiv2-metadata - '*' and the builtin ones as they are, a user's metadata by its
        # name (--rename): the broker expands it with the default user @context, as the NGSIv2 API does
        mds = []
        for m in doc.get('metadata') or []:
            if not isinstance(m, str):
                continue
            if m in MD_AS_IS:
                mds.append(m)
            elif self.name('metadata name', m, why) is not None:
                mds.append(self.ex.newName('metadata name', m))
        if mds:
            notification['x-ngsiv2-metadata'] = mds
        ep = self.endpoint(doc, why)
        if ep is not None:
            notification['endpoint'] = ep

        if doc.get('count'):
            notification['timesSent'] = int(doc['count'])
        for key in ('lastNotification', 'lastSuccess', 'lastFailure'):
            if doc.get(key):
                notification[key] = isoFromEpoch(doc[key])
        out['notification'] = notification

        return out, why


def subscriptionsReport(db, subs):
    rep = {'count': 0, 'formats': {}, 'protocols': {}, 'custom': 0, 'customParts': {}, 'withExpression': 0, 'withMq': 0,
           'withJexlExpression': 0, 'withAltTypes': 0, 'migrated': 0, 'notMigrated': {}}
    for doc in db['csubs'].find():
        rep['count'] += 1
        f = doc.get('format') or 'legacy'
        rep['formats'][f] = rep['formats'].get(f, 0) + 1
        proto = 'kafka' if doc.get('kafkaTopic') else 'mqtt' if doc.get('topic') else 'http'
        rep['protocols'][proto] = rep['protocols'].get(proto, 0) + 1
        if flag(doc, 'custom'):
            rep['custom'] += 1
            for p in CUSTOM_PARTS:
                if p in doc:
                    rep['customParts'][p] = rep['customParts'].get(p, 0) + 1
        expr = doc.get('expression') or {}
        if any(expr.get(k) for k in ('q', 'georel', 'geometry', 'coords')): rep['withExpression'] += 1
        if expr.get('mq'):              rep['withMq'] += 1
        if doc.get('jexlExpression'):   rep['withJexlExpression'] += 1
        if doc.get('altTypes'):         rep['withAltTypes'] += 1
        _, why = subs.subscription(doc)
        if why:
            rep['notMigrated'][str(doc['_id'])] = why
        else:
            rep['migrated'] += 1
    return rep



# -----------------------------------------------------------------------------
#
# scanTenant - what a tenant holds, and what of it the @context leaves without a long name
#
def bump(d, k, n=1):
    d[k] = d.get(k, 0) + n


def scanTenant(db, ex):
    newIds, refs, collisions, nonUri = idMap(db, ex)

    types, attrs, mds, attrTypes, mdTypes, paths = {}, {}, {}, {}, {}, {}
    refAttrs   = {}
    jsonValues = {'null': 0, 'emptyArray': 0, 'arrayOfOne': 0}
    v2Ids      = 0
    errors     = []
    ex.problems = Problems()
    for doc in db['entities'].find():
        _id = doc['_id']
        key = (_id['id'], _id.get('type', ''), _id.get('servicePath') or '/')
        try:
            ex.entity(doc, newIds[key], refs)     # what the export would do: the names it lacks, the errors
        except ValueError as err:
            errors.append(str(err))
        bump(types, _id.get('type', ''))
        bump(paths, _id.get('servicePath') or '/')
        if not isUri(_id['id']):
            v2Ids += 1
        for eqName, a in (doc.get('attrs') or {}).items():
            if not isinstance(a, dict):
                continue
            name = dotted(eqName)
            bump(attrs, name)
            bump(attrTypes, a.get('type') or '')
            v = a.get('value')
            if v is None:          jsonValues['null'] += 1
            elif hasEmptyArray(v): jsonValues['emptyArray'] += 1
            elif arrayOfOne(v):    jsonValues['arrayOfOne'] += 1
            if name.startswith('ref') or name in ex.relationships or a.get('type') == 'Relationship':
                r = refAttrs.setdefault(name, {'count': 0, 'namesAnEntity': 0, 'uri': 0})
                r['count'] += 1
                vs = v if isinstance(v, list) else [v]
                if vs and all(isinstance(x, str) and x in refs for x in vs): r['namesAnEntity'] += 1
                if vs and all(isUri(x) for x in vs):                         r['uri'] += 1
            for eqMd, md in (a.get('md') or {}).items():
                bump(mds, dotted(eqMd))
                if isinstance(md, dict):
                    bump(mdTypes, md.get('type') or '')

    # needsOne: the export would need a long name for it and the @context has none. An NGSIv2 type
    # needs one only where it becomes a valueType - where the NGSIv2 API would not give it back without
    # A name (entity type, attribute, metadata) also says if it is an NGSI-LD name (validName) and what --rename
    # makes of it (renamedTo); longName and needsOne are for the name the export writes.
    def named(d, what):
        out = {}
        for k, n in sorted(d.items()):
            new  = ex.newName(what, k)
            long = k if k in GEO_TYPES else ex.ctx.expand(new)
            out[k] = {'count': n, 'longName': long, 'needsOne': (what, new) in ex.problems.undefined}
            if what in RENAMED.values():
                out[k]['validName'] = validName(k)
                out[k]['renamedTo'] = new if new != k else None
                if not validName(new):
                    out[k]['longName'] = None
        return out

    return {
        'entities':          sum(types.values()),
        'servicePaths':      paths,
        'entityTypes':       named(types, 'entity type'),
        'attributeNames':    named(attrs, 'attribute name'),
        'metadataNames':     named({k: v for k, v in mds.items() if k != 'unitCode'}, 'metadata name'),
        'attributeTypes':    named(attrTypes, 'attribute type'),
        'metadataTypes':     named(mdTypes, 'metadata type'),
        'referenceAttributes': refAttrs,
        'idsNotUris':        v2Ids,
        'idRule':            {'rule': ex.idRule, 'appliesTo': 'all ids' if ex.idRuleAll else 'ids that are not URIs',
                              'resultsNotUris': nonUri[:20], 'resultsNotUrisCount': len(nonUri),
                              'collisions': [{'id': nid, 'v2Entities': [{'id': k[0], 'type': k[1], 'servicePath': k[2]} for k in keys]}
                                             for nid, keys in sorted(collisions.items())[:20]],
                              'collisionsCount': len(collisions)},
        'jsonPropertyValues': jsonValues,
        'entityErrors':      errors,
        'subscriptions':     subscriptionsReport(db, SubExport(ex, refs, ex.contextUrl)),
        'registrations':     {'count': db['registrations'].estimated_document_count(), 'migrated': False},
    }



# -----------------------------------------------------------------------------
#
# validTenant - a name coraine takes as a tenant's: letters, digits and '_' (lowercased by the broker), at most
# TENANT_MAX characters - 63 - 18 - the length of the target's --dbName: 42 with the default 'cor' and for corDB
# (--tenantMax; doc/installation.md#multi-tenancy). '' is the default tenant.
#
TENANT     = re.compile(r'^[A-Za-z0-9_]+$')
TENANT_MAX = 42

def validTenant(name):
    return name == '' or (len(name) <= TENANT_MAX and TENANT.match(name) is not None)



# -----------------------------------------------------------------------------
#
# Stream - the migration stream (doc/migration.md)
#
class Stream:
    def __init__(self, out, tenants=None):
        self.out     = out
        self.counts  = {}
        self.tenants = tenants or {}       # --rename's "tenants": the source's name -> coraine's
        self.skipped = {}                  # a tenant no coraine tenant name, and not renamed -> records left out

    def write(self, kind, tenant, data):
        tenant = self.tenants.get(tenant, tenant)
        if not validTenant(tenant):
            self.skipped[tenant] = self.skipped.get(tenant, 0) + 1
            return
        self.out.write(json.dumps({'kind': kind, 'tenant': tenant, 'data': data}, separators=(',', ':'), ensure_ascii=False) + '\n')
        self.counts[kind] = self.counts.get(kind, 0) + 1

    def header(self, source):
        self.out.write(json.dumps({'kind': 'header', 'format': 'coraine-migration', 'version': 1, 'source': source,
                                   'exportedAt': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')}) + '\n')



# -----------------------------------------------------------------------------
#
# exportTenant - a tenant's entities, as NGSI-LD; False: something was left out
#
def exportTenant(stream, db, tenant, ex):
    newIds, refs, collisions, nonUri = idMap(db, ex)

    if collisions:
        for nid, keys in sorted(collisions.items()):
            warn("%s: the id rule gives %d entities the id '%s': %s" % (db.name, len(keys), nid, ', '.join('%s/%s%s' % (k[1], k[0], '' if k[2] == '/' else ' in ' + k[2]) for k in keys)))
        warn('%s: the id rule is not injective - nothing of this tenant is exported (pick a rule with {type} and/or {scope})' % db.name)
        return False

    ok = True
    for nid in nonUri:
        warn("%s: entity id '%s' is no URI - not exported (an NGSI-LD id is a URI: --idRule)" % (db.name, nid))
        ok = False

    for doc in db['entities'].find():
        _id = doc['_id']
        key = (_id['id'], _id.get('type', ''), _id.get('servicePath') or '/')
        nid = newIds[key]
        if not isUri(nid):
            continue
        before = sum(ex.problems.undefined.values()) + sum(ex.problems.invalid.values())
        try:
            e = ex.entity(doc, nid, refs)
        except ValueError as err:
            warn('%s: %s - entity not exported' % (db.name, err))
            ok = False
            continue
        if None in e or e.get('type') is None or sum(ex.problems.undefined.values()) + sum(ex.problems.invalid.values()) != before:
            ok = False
            continue
        stream.write('entity', tenant, e)

    # the subscriptions after the entities: nothing of the import notifies
    subs = SubExport(ex, refs, ex.contextUrl)
    for doc in db['csubs'].find():
        sub, why = subs.subscription(doc)
        if why:
            warn('%s: subscription %s not migrated - %s' % (db.name, doc['_id'], '; '.join(why)))
            ok = False
            continue
        stream.write('subscription', tenant, sub)
    n = db['registrations'].estimated_document_count()
    if n > 0:
        warn('%s: %d NGSIv2 registrations - not migrated (NGSI-LD registrations replace them)' % (db.name, n))

    return ok



# -----------------------------------------------------------------------------
#
# main
#
def main():
    ap = argparse.ArgumentParser(description='Read an Orion (NGSIv2) MongoDB and write a coraine migration stream (doc/migration.md) - '
                                             'import it with coraine-import. --scan reports instead of exporting.')
    ap.add_argument('--mongo',         default='mongodb://localhost:27017', help='MongoDB URI (default: %(default)s)')
    ap.add_argument('--db',            default='orion', help='the database name prefix Orion ran with (-db; default: %(default)s)')
    ap.add_argument('--tenants',       default=None, help="comma-separated services to export ('' or 'default' for the default one; default: all)")
    ap.add_argument('--context',       default=None, help='the @context (a file or a URL) that gives every short name its long name')
    ap.add_argument('--vocab',         action='store_true', help="expand a name the @context does not define with its @vocab (else the core context's) - not recommended")
    ap.add_argument('--tenantMax',     type=int, default=42, help="the target's longest tenant name: 63 - 18 - the length of its --dbName "
                                                                     "(default: %(default)s - --dbName 'cor', and corDB)")
    ap.add_argument('--rename',        default=None, help='a JSON file {"entityTypes": {old: new}, "attributeNames": {...}, "metadataNames": {...}, '
                                                            '"tenants": {...}} - the NGSIv2 names to rename (a name that is no NGSI-LD name must be), '
                                                            'and the tenants (a name that is no coraine tenant name must be)')
    ap.add_argument('--contextUrl',    default=None, help="the URL the broker knows the @context by (its --defaultUserContext): a migrated "
                                                            "subscription with a typePattern names it (jsonldContext) - default: --context, "
                                                            "when that is a URL")
    ap.add_argument('--relationships', default='', help='comma-separated attribute names (the NGSIv2 ones) whose values name entities: they become Relationships')
    ap.add_argument('--idRule',        default='{id}', help="how a v2 id becomes an NGSI-LD id (a URI): a template of {id}, {type}, {servicePath}, "
                                                            "{scope} (the service path with ':' for '/'), e.g. 'urn:ngsi-ld:{type}:{id}' (default: %(default)s)")
    ap.add_argument('--idRuleAll',     action='store_true', help='apply --idRule to every id, also the ones that are URIs already')
    ap.add_argument('--scan',          action='store_true', help='write a JSON report of what is there, and of what has no long name, instead of the stream')
    ap.add_argument('--out',           default='-', help='the stream (or report) file (default: stdout)')
    args = ap.parse_args()

    if '{id}' not in args.idRule:
        ap.error('--idRule must hold {id}')
    if args.context is None and not args.vocab and not args.scan:
        ap.error('--context is needed (or --vocab): NGSI-LD names every type and attribute by IRI')

    import pymongo

    try:
        ctx = Context(args.context, args.vocab)
    except (OSError, ValueError) as err:
        warn('the @context %s: %s' % (args.context, err))
        return 2
    global TENANT_MAX
    TENANT_MAX = args.tenantMax
    rename = None
    if args.rename is not None:
        try:
            with open(args.rename, encoding='utf-8') as f:
                rename = json.load(f)
        except (OSError, ValueError) as err:
            warn('--rename %s: %s' % (args.rename, err))
            return 2
        bad = [k for k in rename if k not in RENAMED and k != 'tenants']
        bad += ["%s '%s' -> '%s' (no NGSI-LD name)" % (key, old, new) for key in RENAMED for old, new in (rename.get(key) or {}).items()
                if not isinstance(new, str) or not validName(new)]
        bad += ["tenants '%s' -> '%s' (no coraine tenant name: letters, digits, '_', at most %d)" % (old, new, TENANT_MAX)
                for old, new in (rename.get('tenants') or {}).items() if not isinstance(new, str) or new == '' or not validTenant(new)]
        if bad:
            warn('--rename %s: %s' % (args.rename, '; '.join(bad)))
            return 2
    rels   = [r for r in args.relationships.split(',') if r != '']
    ex     = Exporter(ctx, rels, args.idRule, args.idRuleAll, rename)
    ex.contextUrl = args.contextUrl
    if ex.contextUrl is None and args.context is not None and re.match(r'^https?://', args.context):
        ex.contextUrl = args.context
    wanted = None
    if args.tenants is not None:
        wanted = {('' if t in ('', 'default') else t) for t in args.tenants.split(',')}

    client  = pymongo.MongoClient(args.mongo, tz_aware=True)
    tenants = {t: d for t, d in tenantsOf(client, args.db).items() if wanted is None or t in wanted}
    out     = sys.stdout if args.out == '-' else open(args.out, 'w', encoding='utf-8')

    if args.scan:
        report = {'source': 'orion', 'context': args.context, 'vocab': args.vocab, 'tenants': {}}
        tenantRename = (rename or {}).get('tenants') or {}
        for tenant, dbName in sorted(tenants.items()):
            report['tenants'][tenant] = scanTenant(client[dbName], ex)
            # the tenant's own name: a coraine tenant name (validTenant) or not, and what --rename makes of it
            report['tenants'][tenant]['tenantName'] = {'valid': validTenant(tenant), 'renamedTo': tenantRename.get(tenant)}
        out.write(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
        if out is not sys.stdout:
            out.close()
        return 0

    stream = Stream(out, (rename or {}).get('tenants'))
    stream.header('orion')
    ok = True
    for tenant, dbName in sorted(tenants.items()):
        ok = exportTenant(stream, client[dbName], tenant, ex) and ok

    for (what, name), n in sorted(ex.problems.undefined.items()):
        warn("%s '%s' (%d times): the @context gives it no long name - its entities are not exported" % (what, name, n))
    for (what, name), n in sorted(ex.problems.invalid.items()):
        warn("%s '%s' (%d times): no NGSI-LD name (TS 104 175 5.2.2.3: a letter, then letters, digits, '_') and not renamed (--rename) "
             "- its entities are not exported" % (what, name, n))

    for tenant, n in sorted(stream.skipped.items()):
        warn("tenant '%s' (%d records): no coraine tenant name (letters, digits, '_', at most %d) and not renamed (--rename "
             "\"tenants\") - not exported" % (tenant, n, TENANT_MAX))
        ok = False

    if out is not sys.stdout:
        out.close()

    warn(', '.join('%d %s' % (n, k) for k, n in sorted(stream.counts.items())) or 'nothing exported')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
