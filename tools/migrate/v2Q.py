#
# FILE            v2Q.py
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# NGSIv2's Simple Query Language (q, mq) and geo-query (georel, geometry, coords) as NGSI-LD's - the translation
# the NGSIv2 API plugin makes (corNgsiV2: src/v2Q.c, src/v2Geo.c), for the migration of NGSIv2 subscriptions.
# The two must translate alike: test/v2QVectors.json holds the cases, test/v2QTest.py runs them here.
#
# The names: qTranslate takes a function, name(kind, v2Name), that gives the name the NGSI-LD q carries - kind
# 'attribute' or 'metadata'; it returns None for a name it cannot give (QError, naming it). The plugin expands the
# names after the translation, with the request's @context; a migration has no request: the function expands them.
#
import math
import re



class QError(ValueError):
    pass



# -----------------------------------------------------------------------------
#
# nameCharOk - a character an attribute or metadata name may have in the translated q; a byte of a multi-byte
# UTF-8 character (here: any non-ASCII character) is let through
#
def nameCharOk(c):
    return ('a' <= c <= 'z') or ('A' <= c <= 'Z') or ('0' <= c <= '9') or c in '_-' or ord(c) >= 0x80



# -----------------------------------------------------------------------------
#
# memberOut - a member name of the path into the value: any character q would read as syntax, %XX-encoded (UTF-8)
#
def memberOut(s):
    out = []
    for c in s:
        if nameCharOk(c):
            out.append(c)
        else:
            out.extend('%%%02X' % b for b in c.encode('utf-8'))
    return ''.join(out)



# -----------------------------------------------------------------------------
#
# opAt - the NGSIv2 operator at s[i:] and its NGSI-LD spelling: (length, ldOp); (0, None): none
#
def opAt(s, i):
    two = s[i:i + 2]
    if two in ('==', '!=', '>=', '<=', '~='):
        return 2, two
    if s[i] in '><':
        return 1, s[i]
    if s[i] == ':':
        return 1, '=='
    return 0, None



# -----------------------------------------------------------------------------
#
# builtinMember - the NGSI-LD member of an NGSIv2 builtin attribute (q) or builtin metadata (mq); None: none
#
def builtinMember(name, mq):
    if name == 'dateCreated':                    return 'createdAt'
    if name == 'dateModified':                   return 'modifiedAt'
    if name == 'dateExpires' and not mq:         return 'expiresAt'
    return None



# -----------------------------------------------------------------------------
#
# pathTranslate - an NGSIv2 attribute path as NGSI-LD's: (text, time) - time: the path is a time itself (a builtin,
# or observedAt in mq)
#
#   q:  attr.a.b     ->  attr[a.b]
#   mq: attr.md.a.b  ->  attr.md[a.b]
#
def pathTranslate(s, mq, param, name):
    tokens = []
    i, end = 0, len(s)
    while i < end:
        if s[i] == "'":
            j = s.find("'", i + 1)
            if j < 0:
                raise QError("%s: unterminated quote in attribute path, at '%s'" % (param, s[i:]))
            tokens.append(s[i + 1:j])
            i = j + 1
        else:
            j = s.find('.', i)
            j = end if j < 0 else j
            tokens.append(s[i:j])
            i = j
        if tokens[-1] == '':
            raise QError("%s: empty name in attribute path, at '%s'" % (param, s))
        if i < end:
            if s[i] != '.':
                raise QError("%s: a quoted name must be followed by '.' or an operator, at '%s'" % (param, s[i:]))
            i += 1
            if i == end:
                raise QError("%s: attribute path ends in '.', at '%s'" % (param, s))

    names = 2 if mq else 1
    if mq and len(tokens) < 2:
        raise QError("%s: a metadata path is attribute.metadata, at '%s'" % (param, s))

    out  = []
    time = False
    for ix, tok in enumerate(tokens):
        if ix < names and not all(nameCharOk(c) for c in tok):
            raise QError("%s: an attribute or metadata name has a character an NGSI-LD name cannot hold, at '%s'" % (param, tok))
        member = builtinMember(tok, mq) if ix == names - 1 else None
        time   = member is not None or (mq and ix == 1 and tok == 'observedAt')
        if ix == 0:
            out.append(member if member is not None else name('attribute', tok))
        elif ix == 1 and mq:
            out.append('.')
            out.append(member if member is not None else tok if tok == 'observedAt' else name('metadata', tok))
        else:
            out.append('[' if ix == names else '.')
            out.append(memberOut(tok))
    if len(tokens) > names:
        out.append(']')

    return ''.join(out), time and len(tokens) == names



# -----------------------------------------------------------------------------
#
# isNumber, dateStarts - as the plugin tells a number and a date
#
NUMBER = re.compile(r'^[-+0-9.eE]+$')

def isNumber(s):
    if s == '' or len(s) >= 352 or NUMBER.match(s) is None:
        return False
    try:
        return math.isfinite(float(s))
    except ValueError:
        return False


#
# numberAsJson - ".5" is 0.5, "+1.5" is 1.5: NGSI-LD's q has JSON's numbers only
#
JSON_NUMBER = re.compile(r'^-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][-+]?[0-9]+)?$')

def numberAsJson(s):
    if JSON_NUMBER.match(s) is not None:
        return s
    v = float(s)
    for digits in (15, 16, 17):
        text = '%.*g' % (digits, v)
        if float(text) == v:
            break
    return text


DATE = re.compile(r'^[0-9]{4}-[0-9]{2}-[0-9]{2}')

def dateStarts(s):
    return DATE.match(s) is not None



# -----------------------------------------------------------------------------
#
# atomTranslate - one NGSIv2 value as an NGSI-LD one
#
#   'text'         "text"
#   a number       the number, as JSON writes it
#   true, false    the boolean
#   a date         unquoted when compared with a time (a builtin, observedAt), else a string
#   anything else  "anything else"
#
def atomTranslate(s, time, param):
    if s == '':
        raise QError("%s: empty value, at '%s'" % (param, s))
    if s[0] == "'":
        if len(s) < 2 or s[-1] != "'":
            raise QError("%s: unterminated quote in value, at '%s'" % (param, s))
        s = s[1:-1]
    elif isNumber(s):
        return numberAsJson(s)
    elif s in ('true', 'false') or (time and dateStarts(s)):
        return s
    if '"' in s:
        raise QError("%s: a value with a double quote cannot be expressed in NGSI-LD's q, at '%s'" % (param, s))
    return '"' + s + '"'



# -----------------------------------------------------------------------------
#
# valueEnd - where the value element starting at s[i:] ends: the first ',' or '..' outside single quotes, or the end
#
def valueEnd(s, i):
    quoted = False
    while i < len(s):
        if s[i] == "'":
            quoted = not quoted
        elif not quoted and (s[i] == ',' or (s[i] == '.' and i + 1 < len(s) and s[i + 1] == '.')):
            return i
        i += 1
    return len(s)



# -----------------------------------------------------------------------------
#
# valueTranslate - the right-hand side: a value, a comma-separated list (== and != only), or a range a..b
#
def valueTranslate(s, ldOp, time, param):
    if ldOp == '~=':
        return atomTranslate(s, time, param)
    e   = valueEnd(s, 0)
    out = atomTranslate(s[:e], time, param)
    if e == len(s):
        return out
    if ldOp not in ('==', '!='):
        raise QError("%s: only == and != take a list or a range, at '%s'" % (param, s[e:]))
    if s[e] == '.':
        b  = e + 2
        e2 = valueEnd(s, b)
        if e2 != len(s):
            raise QError("%s: a range is min..max, at '%s'" % (param, s[e2:]))
        return out + '..' + atomTranslate(s[b:], time, param)
    while e < len(s):
        b = e + 1
        e = valueEnd(s, b)
        if e < len(s) and s[e] == '.':
            raise QError("%s: a list cannot hold a range, at '%s'" % (param, s[e:]))
        out += ',' + atomTranslate(s[b:e], time, param)
    return out



# -----------------------------------------------------------------------------
#
# statementTranslate - one statement: unary [!]path, or binary path op value
#
def statementTranslate(s, mq, param, name):
    if s == '':
        raise QError("%s: empty statement, at '%s'" % (param, s))
    quoted = False
    for i in range(len(s)):
        if s[i] == "'":
            quoted = not quoted
            continue
        if quoted:
            continue
        n, ldOp = opAt(s, i)
        if n:
            path, time = pathTranslate(s[:i], mq, param, name)
            return path + ldOp + valueTranslate(s[i + n:], ldOp, time, param)
    if s[0] == '!':
        return '!' + pathTranslate(s[1:], mq, param, name)[0]
    return pathTranslate(s, mq, param, name)[0]



# -----------------------------------------------------------------------------
#
# v2QTranslate - an NGSIv2 q (mq) as an NGSI-LD q; the statements AND'ed (';' outside single quotes)
#
def v2QTranslate(v2q, mq, name):
    param  = 'mq' if mq else 'q'
    parts  = []
    quoted = False
    start  = 0
    for i in range(len(v2q) + 1):
        if i < len(v2q) and v2q[i] == "'":
            quoted = not quoted
        elif i == len(v2q) or (not quoted and v2q[i] == ';'):
            parts.append(statementTranslate(v2q[start:i], mq, param, name))
            start = i + 1
    if quoted:
        raise QError("%s: unterminated quote, at '%s'" % (param, v2q))
    return ';'.join(parts)



# -----------------------------------------------------------------------------
#
# qTranslate - NGSIv2's q and mq as one NGSI-LD q: "(q);(mq)" with both, else the one; None: neither
#
def qTranslate(q, mq, name):
    def checked(kind, v2Name):
        out = name(kind, v2Name)
        if out is None:
            raise QError("%s '%s' has no NGSI-LD name" % (kind, v2Name))
        return out

    q  = q  or None
    mq = mq or None
    if q is None and mq is None:
        return None
    if q is not None and mq is not None:
        return '(' + v2QTranslate(q, False, checked) + ');(' + v2QTranslate(mq, True, checked) + ')'
    return v2QTranslate(q, False, checked) if q is not None else v2QTranslate(mq, True, checked)



# -----------------------------------------------------------------------------
#
# Geo - NGSIv2's geometry + coords as NGSI-LD's geometry + coordinates (GeoJSON, lon before lat), and its georel
#
#   point     one pair                     Point        [lon,lat]
#   line      two pairs or more            LineString   [[lon,lat],...]
#   polygon   four pairs or more           Polygon      [[[lon,lat],...]]
#   box       two pairs: opposite corners  Polygon      the box's four corners, closed
#
#   near;maxDistance:N;minDistance:M   near;maxDistance==N;minDistance==M
#   coveredBy                          within
#   intersects, equals, disjoint       the same
#
def num(s):
    v = float(s)
    return int(v) if v.is_integer() and re.match(r'^-?[0-9]+$', s.strip()) else v


def coordsParse(coords):
    pairs = []
    for p in coords.split(';'):
        xy = p.split(',')
        if len(xy) != 2:
            raise QError("coords must be lat,lon pairs separated by ';', at '%s'" % coords)
        try:
            lat, lon = num(xy[0].strip()), num(xy[1].strip())
        except ValueError:
            raise QError("coords must be lat,lon pairs separated by ';', at '%s'" % coords)
        if not (-90 <= lat <= 90 and -180 <= lon <= 180):
            raise QError("coords: latitude -90..90, longitude -180..180, at '%s'" % coords)
        pairs.append((lat, lon))
    return pairs


def geometryTranslate(geometry, coords):
    pairs = coordsParse(coords)
    if geometry == 'point':
        if len(pairs) != 1:
            raise QError("geometry point takes one coordinate pair, at '%s'" % coords)
        return 'Point', [pairs[0][1], pairs[0][0]]
    if geometry == 'line':
        if len(pairs) < 2:
            raise QError("geometry line takes two coordinate pairs or more, at '%s'" % coords)
        return 'LineString', [[lon, lat] for lat, lon in pairs]
    if geometry == 'polygon':
        if len(pairs) < 4:
            raise QError("geometry polygon takes four coordinate pairs or more, the last one the first one, at '%s'" % coords)
        return 'Polygon', [[[lon, lat] for lat, lon in pairs]]
    if geometry == 'box':
        if len(pairs) != 2:
            raise QError("geometry box takes two coordinate pairs, opposite corners, at '%s'" % coords)
        s = 0 if pairs[0][0] <= pairs[1][0] else 1
        w = 0 if pairs[0][1] <= pairs[1][1] else 1
        n, e = 1 - s, 1 - w
        S, N, W, E = pairs[s][0], pairs[n][0], pairs[w][1], pairs[e][1]
        return 'Polygon', [[[W, S], [E, S], [E, N], [W, N], [W, S]]]
    raise QError("geometry must be point, line, polygon or box, at '%s'" % geometry)


GEOREL = {'near': 'near', 'coveredBy': 'within', 'intersects': 'intersects', 'equals': 'equals', 'disjoint': 'disjoint'}

def georelTranslate(georel):
    parts = georel.split(';')
    if parts[0] not in GEOREL:
        raise QError("georel must be near, coveredBy, intersects, equals or disjoint, at '%s'" % georel)
    out = [GEOREL[parts[0]]]
    for mod in parts[1:]:
        if ':' not in mod:
            raise QError("a georel modifier is name:value, at '%s'" % georel)
        k, v = mod.split(':', 1)
        out.append(k + '==' + v)
    return ';'.join(out)


# geoQ - NGSIv2's geo-query as an NGSI-LD geoQ, on any GeoProperty (geoproperty "*": NGSIv2's entity has one
# location, whatever its attribute's name); None: none
def geoQ(georel, geometry, coords):
    if not georel and not geometry and not coords:
        return None
    if not (georel and geometry and coords):
        raise QError('a geo-query needs georel, geometry and coords')
    g, c = geometryTranslate(geometry, coords)
    return {'geometry': g, 'coordinates': c, 'georel': georelTranslate(georel), 'geoproperty': '*'}
