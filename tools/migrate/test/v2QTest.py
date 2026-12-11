#!/usr/bin/env python3
#
# FILE            v2QTest.py
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# tools/migrate/v2Q.py against v2QVectors.json - the translations corNgsiV2's v2Q.c and v2Geo.c make. Names are
# passed through as they are (the plugin expands them after the translation).
#
# With --c, the same vectors also through corNgsiV2's test/vectors/v2QHarness (its 'make vectors' builds it and
# runs this): the plugin's own code. Both must give what each vector says.
#
# Usage: v2QTest.py [--c <v2QHarness>]    (exit 0: every vector gives what it says)
#
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from v2Q import QError, qTranslate, geoQ   # noqa: E402



def check(label, expected, run):
    try:
        got = run()
    except QError as err:
        if 'error' in expected and expected['error'] in str(err):
            return True
        print('FAIL %s: error "%s" - expected %s' % (label, err, json.dumps(expected.get('ld', expected.get('error')))))
        return False
    if 'ld' in expected and got == expected['ld']:
        return True
    print('FAIL %s: %s - expected %s' % (label, json.dumps(got), json.dumps(expected.get('ld', 'an error: ' + expected.get('error', '')))))
    return False


# Harness - corNgsiV2's v2QHarness, one case per line on its stdin (its header says the format)
class Harness:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding='utf-8')

    def ask(self, *fields):
        self.p.stdin.write('\t'.join(fields) + '\n')
        self.p.stdin.flush()
        out = self.p.stdout.readline().rstrip('\n').split('\t')
        if out[0] != 'ok':
            raise QError(out[1] if len(out) > 1 else 'no answer')
        return out[1:]

    def q(self, q, mq):
        return self.ask('q', q or '', mq or '')[0]

    def geo(self, georel, geometry, coords):
        g, c, r = self.ask('geo', georel, geometry, coords)
        return {'geometry': g, 'coordinates': json.loads(c), 'georel': r, 'geoproperty': '*'}


def run(vectors, label, q, geo):
    ok, n = 0, 0
    for v in vectors['q']:
        n += 1; ok += check(label + ' q=' + v['q'], v, lambda: q(v['q'], None))
    for v in vectors['mq']:
        n += 1; ok += check(label + ' mq=' + v['mq'], v, lambda: q(None, v['mq']))
    for v in vectors['qmq']:
        n += 1; ok += check(label + ' q=%s mq=%s' % (v['q'], v['mq']), v, lambda: q(v['q'], v['mq']))
    for v in vectors['geo']:
        n += 1; ok += check(label + ' georel=%s geometry=%s coords=%s' % (v['georel'], v['geometry'], v['coords']), v,
                            lambda: geo(v['georel'], v['geometry'], v['coords']))
    print('%s: %d/%d vectors' % (label, ok, n))
    return ok == n


def main():
    with open(os.path.join(HERE, 'v2QVectors.json'), encoding='utf-8') as f:
        vectors = json.load(f)

    same = lambda kind, name: name   # noqa: E731
    good = run(vectors, 'v2Q.py', lambda q, mq: qTranslate(q, mq, same), geoQ)

    if len(sys.argv) == 3 and sys.argv[1] == '--c':
        h    = Harness(sys.argv[2])
        good = run(vectors, 'v2Q.c', h.q, h.geo) and good
    elif len(sys.argv) != 1:
        print('usage: v2QTest.py [--c <v2QHarness>]')
        return 2

    return 0 if good else 1


if __name__ == '__main__':
    sys.exit(main())
