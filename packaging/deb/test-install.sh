#!/usr/bin/env bash
#
# test-install.sh <dir> - install coraine_*.deb from <dir> into THIS (clean) system and run it
#
# As root, in a fresh container of the distribution the package was built for - nothing but the image:
#
#   docker run --rm -v $PWD/dist:/debs ubuntu:24.04 /debs/test-install.sh /debs
#
#   1. apt installs the .deb - every dependency resolves from the distribution
#   2. every ELF file in it resolves every library it needs (ldd), the broker and coraine-import the bundled
#      libmicrohttpd, mongoc.so the bundled driver's
#   3. the systemd unit passes systemd-analyze verify; the user and the state directory exist
#   4. the broker started as the unit starts it (user coraine, /etc/default/coraine) answers
#      GET /version, creates and retrieves an entity; stopped with SIGTERM it exits 0, and started again
#      it still has the entity (corDB on disk, /var/lib/coraine/db)
#   5. every plugin loads: the DB plugins, the temporal ones, the API plugin, the bridges, the transport;
#      the migration readers run (with the packages coraine Recommends)
#   6. remove and purge leave no broker behind (and the data, by design)
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
set -euo pipefail

DIR=$(cd "${1:?usage: test-install.sh <dir-with-debs>}" && pwd)
PORT=1026
fail() { echo "test-install: FAIL - $*" >&2; [ ! -f /tmp/coraine.log ] || { echo "--- broker log:"; tail -50 /tmp/coraine.log; } >&2; exit 1; }
step() { echo; echo "=== $*"; }

export DEBIAN_FRONTEND=noninteractive
. /etc/os-release
echo "test-install: $PRETTY_NAME, $(dpkg --print-architecture)"

step "1. apt install ./coraine_*.deb (and coraine-cep, which it Depends on)"
apt-get update -qq
deb=$(ls "$DIR"/coraine_*.deb)
cep=$(ls "$DIR"/coraine-cep_*.deb)
apt-get install -y --no-install-recommends "$deb" "$cep" curl systemd > /tmp/apt.log || { cat /tmp/apt.log; fail "apt-get install"; }
dpkg -s coraine | sed -n '/^Version/p;/^Depends/p'
dpkg -s coraine | grep -q "^Depends:.*coraine-cep (= $(dpkg -s coraine-cep | sed -n 's/^Version: //p'))" \
  || fail "coraine does not Depend on exactly the coraine-cep installed"

step "2. every library resolves"
for f in /usr/bin/coraine /usr/bin/coraine-import /usr/bin/c3 $(find /opt/seamware -type f -name '*.so*'); do
  if ldd "$f" | grep -q 'not found'; then ldd "$f"; fail "$f: a library is not found"; fi
done
if [ -f /opt/seamware/lib/libmongoc2.so.2 ]; then
  for so in /opt/seamware/plugins/db/currentState/mongoc.so /opt/seamware/plugins/troe/temporal/mongoc.so; do
    [ -f "$so" ] || continue
    ldd "$so" | grep -E 'libmongoc2|libbson2'
    ldd "$so" | grep -q '/opt/seamware/lib/libmongoc2' || fail "$so does not take the bundled libmongoc2"
  done
  ldconfig -p | grep -q libmongoc2 && fail "the bundled libmongoc2 is visible system-wide"
fi
ldd /usr/bin/coraine | grep -E 'microhttpd|ssl'
for f in /usr/bin/coraine /usr/bin/coraine-import; do
  ldd "$f" | grep -q '/opt/seamware/lib/libmicrohttpd.so.12' || fail "$f does not take the bundled libmicrohttpd"
done
ldd /opt/seamware/lib/libmicrohttpd.so.12 | grep -q libgnutls || fail "the bundled libmicrohttpd has no TLS (libgnutls)"
ldconfig -p | grep -q '/opt/seamware/lib/libmicrohttpd' && fail "the bundled libmicrohttpd is visible system-wide"
# in the package, not on disk: Ubuntu's minimal images exclude /usr/share/doc (all but copyright) from dpkg
dpkg-deb -c "$deb" > /tmp/contents.txt
grep -q '/usr/share/doc/coraine/libmicrohttpd/COPYING$' /tmp/contents.txt && grep -q '/usr/share/doc/coraine/libmicrohttpd/libmicrohttpd-.*\.tar\.gz$' /tmp/contents.txt \
  || fail "the package has not the bundled libmicrohttpd's licence and source (/usr/share/doc/coraine/libmicrohttpd)"
grep -q 'LGPL-2.1' /usr/share/doc/coraine/copyright || fail "the copyright file does not cover the bundled libmicrohttpd"
coraine --version
[ -f /usr/share/c3/www/index.html ] || fail "c3's pages are not in /usr/share/c3/www"

step "3. the unit, the user, the state directory"
systemd-analyze verify /usr/lib/systemd/system/coraine.service 2>&1 | grep -v 'Failed to .*\(bus\|D-Bus\)' | tee /tmp/verify.log || true
grep -qi 'error\|invalid\|unknown' /tmp/verify.log && fail "systemd-analyze verify"
getent passwd coraine || fail "no user coraine"
[ "$(stat -c %U /var/lib/coraine)" = coraine ] || fail "/var/lib/coraine is not the user coraine's"
systemctl is-enabled coraine.service 2>/dev/null | grep -q '^enabled' && fail "the service is enabled on install"
cat /etc/default/coraine | grep -v '^#' | grep .

#
# As the unit runs it: the environment file, the user, the working directory (ExecStart)
#
EXEC=$(sed -n 's/^ExecStart=//p' /usr/lib/systemd/system/coraine.service)
start()
{
  ( cd /var/lib/coraine && set -a && . /etc/default/coraine && set +a && exec setpriv --reuid=coraine --regid=coraine --init-groups -- $EXEC ) >> /tmp/coraine.log 2>&1 &
  PID=$!
  for i in $(seq 1 50); do
    curl -sf "localhost:$PORT/version" > /dev/null && return 0
    kill -0 $PID 2>/dev/null || fail "the broker exited at start"
    sleep 0.2
  done
  fail "the broker never answered GET /version"
}
stop()
{
  kill -TERM $PID
  local rc=0
  wait $PID || rc=$?
  [ $rc = 0 ] || fail "the broker exited $rc on SIGTERM"
}

step "4. the broker, as the service runs it"
start
curl -sf "localhost:$PORT/version"; echo
J='Content-Type: application/json'
code=$(curl -s -o /dev/null -w '%{http_code}' -X POST "localhost:$PORT/ngsi-ld/v1/entities" -H "$J" \
       -d '{"id":"urn:ngsi-ld:T:deb1","type":"T","temperature":{"type":"Property","value":21.5}}')
[ "$code" = 201 ] || fail "create answered $code"
curl -sf "localhost:$PORT/ngsi-ld/v1/entities/urn:ngsi-ld:T:deb1" | tee /tmp/e1.json; echo
grep -q '"value":21.5' /tmp/e1.json || fail "retrieve did not give the entity back"
stop
echo "stopped (SIGTERM, exit 0)"
ls -la /var/lib/coraine/db
start
curl -sf "localhost:$PORT/ngsi-ld/v1/entities/urn:ngsi-ld:T:deb1" | grep -q '"value":21.5' || fail "the entity did not survive a restart"
echo "the entity survived the restart"
stop

step "5. every plugin loads"
for db in corDB ramDB mongoc; do
  coraine --database $db -u > /tmp/u.log 2>&1 || { cat /tmp/u.log; fail "--database $db"; }
  echo "--database $db: loads"
done
for t in none timescale ramDB; do
  coraine --database corDB --troe $t -u > /tmp/u.log 2>&1 || { cat /tmp/u.log; fail "--troe $t"; }
  echo "--troe $t: loads"
done
coraine --database corDB --apiPlugins admin -u > /tmp/u.log 2>&1 || { cat /tmp/u.log; fail "--apiPlugins admin"; }
echo "--apiPlugins admin: loads"
for p in bridge/mqtt.so bridge/modbus.so bridge/loopback.so transport/ws.so auth/fdsc.so auth/oidc.so; do
  [ -f "/opt/seamware/plugins/$p" ] || fail "no plugin $p"
done
echo "bridges mqtt, modbus, loopback, the ws transport and the fdsc and oidc auth plugins: present (and resolved, step 2)"
coraine --database corDB --auth fdsc -u > /tmp/u.log 2>&1 || { cat /tmp/u.log; fail "--auth fdsc"; }
grep -q -- "--fdscDiscovery" /tmp/u.log || { cat /tmp/u.log; fail "--auth fdsc: no fdsc options"; }
echo "--auth fdsc: loads"
[ ! -e /opt/seamware/plugins/bridge/dds.so ] || fail "the DDS bridge is in the package"
[ "$(dpkg -S /opt/seamware/plugins/bridge/cep.so | cut -d: -f1)" = coraine-cep ] || fail "cep.so is not coraine-cep's"
coraine --database corDB --bridges cep -U > /tmp/u.log 2>&1 || { cat /tmp/u.log; fail "--bridges cep"; }
grep -q -- "--cep-tenant" /tmp/u.log || { cat /tmp/u.log; fail "--bridges cep: no cep options"; }
echo "--bridges cep: loads (coraine-cep)"

step "5b. the migration readers (Recommends: python3, python3-pymongo, python3-psycopg)"
for f in orionExport.py orionldExport.py v2Q.py ngsi-ld-core-context-v1.9.jsonld; do
  [ -f "/opt/seamware/tools/migrate/$f" ] || fail "no /opt/seamware/tools/migrate/$f"
done
apt-get install -y --no-install-recommends python3 python3-pymongo python3-psycopg > /tmp/apt.log || { cat /tmp/apt.log; fail "apt-get install python3 python3-pymongo python3-psycopg"; }
for t in orionExport.py orionldExport.py; do
  /opt/seamware/tools/migrate/$t --help > /tmp/m.log 2>&1 || { cat /tmp/m.log; fail "$t --help"; }
done
python3 -c 'import pymongo, psycopg' || fail "pymongo or psycopg does not import"
echo "orionExport.py, orionldExport.py and the core context in /opt/seamware/tools/migrate; both run, pymongo and psycopg import"

step "6. remove, purge"
apt-get remove -y coraine > /dev/null
[ ! -e /usr/bin/coraine ] || fail "remove left /usr/bin/coraine"
[ ! -e /opt/seamware/tools/migrate ] || fail "remove left /opt/seamware/tools/migrate"
apt-get purge -y coraine > /dev/null
[ ! -e /etc/default/coraine ] || fail "purge left /etc/default/coraine"
[ -d /var/lib/coraine/db ] || fail "purge took the data (it must not)"
apt-get purge -y coraine-cep > /dev/null
[ ! -e /opt/seamware/plugins/bridge/cep.so ] || fail "purge left cep.so"
echo "removed and purged (coraine-cep too); /var/lib/coraine kept"

echo
echo "test-install: PASS - $(basename "$deb")"
