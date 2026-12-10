#!/usr/bin/env bash
#
# build.sh <coraine-src.tar.xz> <out-dir> - the packages coraine, coraine-cep and coraine-dev, for THIS distribution
# and architecture
#
# Runs as root INSIDE a throw-away container of the target distribution (it installs the build
# dependencies with apt): Ubuntu 26.04, Ubuntu 24.04 or Debian 13, amd64 or arm64.
#
#   docker run --rm -v $PWD:/w -w /w ubuntu:26.04 packaging/deb/build.sh dist/coraine-src.tar.xz dist
#
# The tarball is source.sh's. The broker is built with coraine-build - the command coraine-dev ships -
# from that tarball, so every package build also proves that coraine-build works.
#
# Out: coraine_<version>_<arch>.deb, coraine-dev_<version>_<arch>.deb, coraine-cep_<version>_<arch>.deb,
# coraine-dbg_<version>_<arch>.tar.xz
# (the stripped debug info, usr/lib/debug/.build-id/..: unpacked in / gdb finds it) and
# lintian-<dist>-<arch>.txt. <version> = <upstream>+<dist>: one pool can hold all three distributions.
#
#   BUILD_KIND      pgo (default - what the image ships) | release (no training: quicker)
#   MONGOC_VERSION  the mongo-c driver bundled where the distribution has no v2 (docker/Dockerfile's)
#   MHD_VERSION     the libmicrohttpd bundled on every distribution (docker/Dockerfile's, ci-env.sh's)
#   DEB_MAINTAINER  the Maintainer field
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
set -euo pipefail

SRC=$(realpath "${1:?usage: build.sh <coraine-src.tar.xz> <out-dir>}")
OUT=$(mkdir -p "${2:?usage: build.sh <coraine-src.tar.xz> <out-dir>}" && cd "$2" && pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
BUILD_KIND=${BUILD_KIND:-pgo}
MONGOC_VERSION=${MONGOC_VERSION:-2.5.7}
MHD_VERSION=${MHD_VERSION:-1.0.10}
MAINTAINER=${DEB_MAINTAINER:-Ken Zangelin <ken.zangelin@seamware.com>}

die() { echo "build.sh: $*" >&2; exit 1; }

#
# Which distribution: the version suffix, and whether mongo-c v2 comes from it or is bundled
#
#   Ubuntu 26.04  libmongoc 2.2.2   -> Depends on it
#   Ubuntu 24.04  libmongoc 1.26    -> v2 ($MONGOC_VERSION) built here, bundled in /opt/seamware/lib (the system's 1.x untouched)
#   Debian 13     libmongoc 1.30    -> the same
#
. /etc/os-release
case "$ID$VERSION_ID" in
  ubuntu26.04) DIST=ubuntu26.04; BUNDLE=0 ;;
  ubuntu24.04) DIST=ubuntu24.04; BUNDLE=1 ;;
  debian13)    DIST=debian13;    BUNDLE=1 ;;
  *)           die "not a distribution packaged for: $PRETTY_NAME" ;;
esac
CODENAME=$VERSION_CODENAME
ARCH=$(dpkg --print-architecture)

#
# Build dependencies - the coraine-dev Depends below are the same list. Not libmicrohttpd-dev: the
# distributions' is 1.0.0 (Ubuntu 24.04) or 1.0.1 (Ubuntu 26.04, Debian 13), from before the request-smuggling
# fixes of 1.0.4/1.0.5 - the packages carry their own (below). libgnutls28-dev only builds that one (--https).
# patchelf on every distribution: coraine-build points the broker at the bundled libmicrohttpd with it.
#
export DEBIAN_FRONTEND=noninteractive
DEV_DEPS="build-essential cmake pkgconf python3 curl wrk xz-utils libssl-dev libgeos-dev libmosquitto-dev libpq-dev libzstd-dev libsasl2-dev zlib1g-dev patchelf"
if [ "$BUNDLE" = 0 ]; then DEV_DEPS="$DEV_DEPS libmongoc-dev"; fi
apt-get update
apt-get install -y --no-install-recommends $DEV_DEPS libgnutls28-dev git ca-certificates file dpkg-dev lintian binutils
[ ! -e /usr/include/microhttpd.h ] || die "the distribution's libmicrohttpd-dev is installed - the build would take it, not the bundled one"

WORK=/tmp/coraine-deb
rm -rf "$WORK"
mkdir -p "$WORK"
tar -xJf "$SRC" -C "$WORK" --wildcards coraine-*/SOURCE coraine-*/MANIFEST.txt
. "$WORK"/coraine-*/SOURCE          # version, gitSha, commitDate
UPSTREAM=$version
#
# The Debian version: the distribution right after <X>, then what tells two builds of one <X> apart -
#   a release                 <X>+<dist>                       0.6.1+ubuntu24.04
#   a package revision        <X>+<dist>.<N>                   0.6.1+ubuntu24.04.1     (packages.yml: the same release, c³ later)
#   a build of a commit       <X>+<dist>.<YYYYMMDD>.git<sha8>  0.6.1+ubuntu24.04.20261028.gitd1264910
# A commit's build sorts after the release and its revisions (a date is a larger number than a revision),
# before <X+1>, by date - on every distribution. With the distribution last (<X>+git...+<dist>), Ubuntu's
# sorted before the release: "git" < "ubuntu".
#
case "$UPSTREAM" in
  *+git*)
    [ -z "${DEB_REVISION:-}" ] || die "a package revision is a release's - $UPSTREAM is a build of a commit"
    snap=${UPSTREAM#*+git}                               # <YYYYMMDD>.<sha8>
    DEBVER=${UPSTREAM%%+git*}+$DIST.${snap%%.*}.git${snap#*.} ;;
  *)
    DEBVER=$UPSTREAM+$DIST${DEB_REVISION:+.$DEB_REVISION} ;;
esac
echo "build.sh: coraine $DEBVER ($ARCH, $BUILD_KIND) from ${gitSha:0:8}"

#
# mongo-c driver v2, where the distribution has only v1: into /opt/seamware (lib, include), every library
# with RUNPATH $ORIGIN - libmongoc2 finds libbson2 beside it, never a system one. Built by corLibs'
# tools/mongoc/mongocBuild.sh, from the source tarball, as the image and the CI build it - its licence and the
# patches applied to it into $WORK/mongo-c-doc, which the package ships
#
if [ "$BUNDLE" = 1 ]; then
  tar -xJf "$SRC" -C "$WORK" --wildcards 'coraine-*/corLibs/tools/mongoc'
  MONGOC_VERSION="$MONGOC_VERSION" bash "$WORK"/coraine-*/corLibs/tools/mongoc/mongocBuild.sh \
        --prefix /opt/seamware --docdir "$WORK/mongo-c-doc" -- \
        -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_RPATH='$ORIGIN' -DENABLE_STATIC=OFF \
        -DENABLE_SSL=OPENSSL -DENABLE_SASL=CYRUS -DENABLE_ZSTD=ON -DENABLE_ZLIB=SYSTEM -DENABLE_SNAPPY=OFF \
        -DENABLE_CLIENT_SIDE_ENCRYPTION=OFF -DENABLE_SRV=ON -DENABLE_MAN_PAGES=OFF -DENABLE_HTML_DOCS=OFF \
        -DENABLE_UNINSTALL=OFF > "$WORK/mongo-c.log" 2>&1
  pkg-config --exists mongoc2 && die "a system mongoc2 as well as the bundled one - which would the build take?"
  PKG_CONFIG_PATH=/opt/seamware/lib/pkgconfig pkg-config --modversion mongoc2
fi

#
# libmicrohttpd $MHD_VERSION, on every distribution: into /opt/seamware (lib, include), with TLS (GnuTLS, for
# --https). Built by corLibs' tools/mhd/mhdBuild.sh, as the image and the CI build it (the tarball checked
# against its pinned SHA-256, the stack's patches applied). It is LGPL-2.1+ and patched: its licence, the
# release tarball and the patches into $WORK/mhd-doc, which the package ships. coraine-build finds it there
# and gives the broker and coraine-import RUNPATH /opt/seamware/lib.
#
tar -xJf "$SRC" -C "$WORK" --wildcards 'coraine-*/corLibs/tools/mhd'
MHD_TOOL=$(echo "$WORK"/coraine-*/corLibs/tools/mhd)
mkdir -p "$WORK/mhd-tmp" "$WORK/mhd-doc/patches"
TMPDIR="$WORK/mhd-tmp" MHD_VERSION="$MHD_VERSION" bash "$MHD_TOOL/mhdBuild.sh" --prefix /opt/seamware --keep -- \
      --disable-static --enable-https > "$WORK/mhd.log" 2>&1 || { tail -40 "$WORK/mhd.log"; die "libmicrohttpd $MHD_VERSION did not build"; }
MHD_SRC=$(echo "$WORK"/mhd-tmp/mhdBuild.*/libmicrohttpd-"$MHD_VERSION")
[ -d "$MHD_SRC" ] || die "no libmicrohttpd source tree left by mhdBuild.sh --keep"
cp "$MHD_SRC/COPYING" "$WORK/mhd-doc/COPYING"
cp "$MHD_SRC/../libmicrohttpd-$MHD_VERSION.tar.gz" "$WORK/mhd-doc/"
for p in "$MHD_TOOL/patches/$MHD_VERSION"/*.patch; do [ ! -e "$p" ] || cp "$p" "$WORK/mhd-doc/patches/"; done
PKG_CONFIG_PATH=/opt/seamware/lib/pkgconfig pkg-config --modversion libmicrohttpd
d=$(readelf -d /opt/seamware/lib/libmicrohttpd.so.12)
grep -q 'NEEDED.*libgnutls' <<< "$d" || die "the bundled libmicrohttpd has no TLS (libgnutls)"

#
# The broker, its plugins, coraine-import - with coraine-build, from the tarball
#
"$HERE/coraine-build" --source "$SRC" --"$BUILD_KIND" "$WORK/tree"
INST=$WORK/tree/install

#
# c³, the control center - on the libraries coraine-build left built in the tree
#
[ -f "$WORK/tree/c3/makefile" ] || die "no c3 in $SRC (source.sh puts it there)"
make -C "$WORK/tree/c3" COR_LIBS=.. BUILD=release C3_CLONES=      # no clones on the machine it is installed on

# ------------------------------------------------------------------------------------------------- #
# coraine
# ------------------------------------------------------------------------------------------------- #
S=$WORK/stage/coraine
install -d "$S/DEBIAN" "$S/usr/bin" "$S/opt/seamware/etc" "$S/usr/lib/systemd/system" "$S/etc/default" \
           "$S/usr/share/doc/coraine" "$S/usr/share/lintian/overrides"
install -m 0755 "$INST/bin/coraine" "$INST/bin/coraine-import" "$S/usr/bin/"
cp -r "$INST/plugins" "$S/opt/seamware/plugins"
install -m 0644 "$INST/etc/contextSourceExtras.json" "$S/opt/seamware/etc/"
# the migration readers (doc/migration.md) - the Python 3 half of a migration, coraine-import its writer
install -d "$S/opt/seamware/tools/migrate"
install -m 0755 "$WORK/tree/coraine/tools/migrate/orionExport.py" "$WORK/tree/coraine/tools/migrate/orionldExport.py" \
        "$S/opt/seamware/tools/migrate/"
install -m 0644 "$WORK/tree/coraine/tools/migrate/ngsi-ld-core-context-v1.9.jsonld" "$WORK/tree/coraine/tools/migrate/v2Q.py" "$S/opt/seamware/tools/migrate/"
install -m 0644 "$HERE/coraine/coraine.service" "$S/usr/lib/systemd/system/coraine.service"
install -m 0644 "$HERE/coraine/default"         "$S/etc/default/coraine"
install -m 0755 "$HERE/coraine/postinst" "$HERE/coraine/prerm" "$HERE/coraine/postrm" "$S/DEBIAN/"
echo /etc/default/coraine > "$S/DEBIAN/conffiles"
install -m 0644 "$WORK"/coraine-*/MANIFEST.txt "$S/usr/share/doc/coraine/MANIFEST.txt"
make -C "$WORK/tree/c3" install DESTDIR="$S" PREFIX=/usr        # /usr/bin/c3, /usr/share/c3/www

#
# The bundled libmicrohttpd: the broker and coraine-import link it, and coraine-build gave each RUNPATH
# /opt/seamware/lib - checked here, not at the first start on somebody's machine
#
install -d "$S/opt/seamware/lib"
cp -P /opt/seamware/lib/libmicrohttpd.so.* "$S/opt/seamware/lib/"
cp -r "$WORK/mhd-doc" "$S/usr/share/doc/coraine/libmicrohttpd"           # COPYING, the release tarball, patches/
n=0
for f in "$S/usr/bin/coraine" "$S/usr/bin/coraine-import" $(find "$S/opt/seamware/plugins" -name '*.so'); do
  [ -f "$f" ] || continue
  d=$(readelf -d "$f")
  grep -q 'NEEDED.*\[libmicrohttpd' <<< "$d" || continue
  n=$((n + 1))
  grep -q 'RUNPATH.*\[/opt/seamware/lib\]' <<< "$d" || die "${f#$S} links libmicrohttpd and has no RUNPATH /opt/seamware/lib"
done
[ "$n" -ge 1 ] || die "nothing links libmicrohttpd - the bundled one would ship for nothing"

if [ "$BUNDLE" = 1 ]; then
  cp -P /opt/seamware/lib/libmongoc2.so.* /opt/seamware/lib/libbson2.so.* "$S/opt/seamware/lib/"
  cp -r "$WORK/mongo-c-doc" "$S/usr/share/doc/coraine/mongo-c-driver"     # COPYING, THIRD_PARTY_NOTICES, patches/
  #
  # The plugins that link libmongoc2 - the current-state store and the MongoDB history: coraine-build gave
  # each RUNPATH /opt/seamware/lib. Check every one, here rather than at the first `--database mongoc` or
  # `--troe mongoc` on somebody's machine.
  #
  n=0
  for so in $(find "$S/opt/seamware/plugins" -name '*.so'); do
    d=$(readelf -d "$so")                            # captured: grep -q quitting early would SIGPIPE readelf under pipefail
    grep -q 'NEEDED.*\[libmongoc2' <<< "$d" || continue
    n=$((n + 1))
    grep -q 'RUNPATH.*\[/opt/seamware/lib\]' <<< "$d" || die "${so#$S} links libmongoc2 and has no RUNPATH /opt/seamware/lib"
  done
  [ "$n" -ge 1 ] || die "no plugin links libmongoc2 - the bundled driver would ship for nothing"
fi

cat > "$S/usr/share/lintian/overrides/coraine" <<EOF
# /opt/seamware is the broker's compiled-in layout (plugins, etc; SEAMWARE_PLUGIN_DIR) - the same as the
# image and a source install; the bundled libmicrohttpd (and mongo-c v2) live beside it, apart from the system's
coraine: dir-or-file-in-opt
# the broker and coraine-import (and the mongoc plugins, where mongo-c v2 is bundled) find the bundled
# libraries in /opt/seamware/lib through their RUNPATH
coraine: custom-library-search-path
# a daemon; coraine -U and doc/installation.md are its manual
coraine: no-manual-page
# a plugin that calls only into the broker (which dlopens it; its symbols come from the broker's
# -rdynamic) links nothing, not even libc
coraine: shared-library-lacks-prerequisites
EOF
# ------------------------------------------------------------------------------------------------- #
# coraine-cep - corCep's rules engine as the bridge plugin cep.so (coraine --bridges cep), out of the
# coraine package into its own. Built in this tree, against this broker: one version, and coraine
# Depends on exactly it - a cep.so of another build never meets this broker.
# ------------------------------------------------------------------------------------------------- #
CP=$WORK/stage/coraine-cep
[ -f "$S/opt/seamware/plugins/bridge/cep.so" ] || die "no cep.so - coraine-build without the cep bridge?"
install -d "$CP/DEBIAN" "$CP/opt/seamware/plugins/bridge" "$CP/usr/share/doc/coraine-cep" "$CP/usr/share/lintian/overrides"
mv "$S/opt/seamware/plugins/bridge/cep.so" "$CP/opt/seamware/plugins/bridge/cep.so"
install -m 0644 "$WORK"/coraine-*/MANIFEST.txt "$CP/usr/share/doc/coraine-cep/MANIFEST.txt"
cat > "$CP/usr/share/lintian/overrides/coraine-cep" <<EOF
# beside the broker's other plugins, in its compiled-in layout (SEAMWARE_PLUGIN_DIR)
coraine-cep: dir-or-file-in-opt
EOF

# ------------------------------------------------------------------------------------------------- #
# coraine-dev
# ------------------------------------------------------------------------------------------------- #
D=$WORK/stage/coraine-dev
install -d "$D/DEBIAN" "$D/usr/bin" "$D/usr/share/coraine/src" "$D/usr/share/doc/coraine-dev" "$D/usr/share/lintian/overrides"
install -m 0755 "$HERE/coraine-build" "$D/usr/bin/coraine-build"
install -m 0644 "$SRC" "$D/usr/share/coraine/src/coraine-src.tar.xz"
install -m 0644 "$WORK"/coraine-*/MANIFEST.txt "$D/usr/share/doc/coraine-dev/MANIFEST.txt"
# the bundled libraries' development half: headers, the .so links, pkg-config (and mongo-c's CMake) files
install -d "$D/opt/seamware/lib"
cp -r /opt/seamware/include "$D/opt/seamware/include"
cp -P /opt/seamware/lib/libmicrohttpd.so "$D/opt/seamware/lib/"
cp -r /opt/seamware/lib/pkgconfig "$D/opt/seamware/lib/"
if [ "$BUNDLE" = 1 ]; then
  cp -P /opt/seamware/lib/libmongoc2.so /opt/seamware/lib/libbson2.so "$D/opt/seamware/lib/"
  [ ! -d /opt/seamware/lib/cmake ] || cp -r /opt/seamware/lib/cmake "$D/opt/seamware/lib/"
fi
cat > "$D/usr/share/lintian/overrides/coraine-dev" <<EOF
# a shell script; coraine-build --help is its manual
coraine-dev: no-manual-page
# the bundled libraries' headers and links, beside the libraries in coraine
coraine-dev: dir-or-file-in-opt
EOF
if [ "$BUNDLE" = 0 ]; then
  cat >> "$D/usr/share/lintian/overrides/coraine-dev" <<EOF
# the source tarball, a script, headers and a link; not Architecture: all, because on Ubuntu 24.04 and
# Debian 13 it holds the bundled driver - one package shape for every distribution
coraine-dev: package-contains-no-arch-dependent-files
EOF
fi

# ------------------------------------------------------------------------------------------------- #
# all three: copyright, changelog, permissions
# ------------------------------------------------------------------------------------------------- #
LICENSE_TEXT=" On Debian systems, the full text of the Apache License, Version 2.0 can be found
 in /usr/share/common-licenses/Apache-2.0."
COMMIT_DATE_R=$(date -R -d "$commitDate")

for p in coraine coraine-dev coraine-cep; do
  P=$WORK/stage/$p
  {
    echo "Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/"
    echo "Upstream-Name: coraine"
    echo "Upstream-Contact: https://github.com/SEAMWARE/coraine/issues"
    echo "Source: https://github.com/SEAMWARE/coraine"
    echo "Comment: coraine and the Cor-Libs (github.com/SEAMWARE) at the commits in MANIFEST.txt"
    echo
    echo "Files: *"
    echo "Copyright: 2026 Seamware"
    echo "License: Apache-2.0"
    echo
    echo "Files: opt/seamware/lib/libmicrohttpd* opt/seamware/include/microhttpd.h opt/seamware/lib/pkgconfig/libmicrohttpd.pc"
    echo "Copyright: 2006-2021 Christian Grothoff and other contributing authors"
    echo " 2014-2023 Evgeny Grin (Karlson2k)"
    echo "License: LGPL-2.1+"
    echo "Comment: GNU libmicrohttpd $MHD_VERSION (https://www.gnu.org/software/libmicrohttpd/), built from source,"
    echo " MODIFIED by Seamware. The release tarball and the patches applied: /usr/share/doc/coraine/libmicrohttpd."
    if [ "$BUNDLE" = 1 ]; then
      echo
      echo "Files: opt/seamware/lib/*mongoc2* opt/seamware/lib/*bson2* opt/seamware/include/* opt/seamware/lib/pkgconfig/* opt/seamware/lib/cmake/*"
      echo "Copyright: MongoDB, Inc."
      echo "License: Apache-2.0"
      echo "Comment: the MongoDB C driver $MONGOC_VERSION (https://github.com/mongodb/mongo-c-driver), built from"
      echo " source, MODIFIED by Seamware: the patches applied are in /usr/share/doc/coraine/mongo-c-driver/patches."
      echo " Its third-party notices: /usr/share/doc/coraine/mongo-c-driver/THIRD_PARTY_NOTICES"
    fi
    echo
    echo "License: Apache-2.0"
    echo "$LICENSE_TEXT"
    echo
    echo "License: LGPL-2.1+"
    echo " On Debian systems, the full text of the GNU Lesser General Public License version 2.1"
    echo " can be found in /usr/share/common-licenses/LGPL-2.1."
  } > "$P/usr/share/doc/$p/copyright"

  {
    echo "$p ($DEBVER) $CODENAME; urgency=medium"
    echo
    echo "  * coraine $UPSTREAM, built from commit ${gitSha:0:12}."
    [ -z "${DEB_REVISION:-}" ] || echo "    Package revision $DEB_REVISION: the same release, c³ at a later commit (MANIFEST.txt)."
    echo "    Every Cor-Lib's commit: /usr/share/doc/$p/MANIFEST.txt."
    echo "    The changes: CHANGELOG.md in the source."
    echo
    echo " -- $MAINTAINER  $COMMIT_DATE_R"
  } | gzip -9n > "$P/usr/share/doc/$p/changelog.gz"
done

#
# Strip, keeping the debug info apart (usr/lib/debug/.build-id/xx/yyyy.debug, where gdb looks): a crash
# report names a build id, and the debug tarball of the same build turns its addresses into lines.
#
DBG=$WORK/stage/dbg
for f in $(find "$S" "$D" "$CP" -type f); do
  file -b "$f" | grep -q '^ELF' || continue
  id=$(readelf -n "$f" | sed -n 's/.*Build ID: \([0-9a-f]*\).*/\1/p' | head -1)
  if [ -n "$id" ]; then
    install -d "$DBG/usr/lib/debug/.build-id/${id:0:2}"
    objcopy --only-keep-debug --compress-debug-sections "$f" "$DBG/usr/lib/debug/.build-id/${id:0:2}/${id:2}.debug"
  fi
  strip --strip-unneeded --remove-section=.comment --remove-section=.note "$f"
done
tar --sort=name --owner=0 --group=0 --numeric-owner -C "$DBG" -cJf "$OUT/coraine-dbg_${DEBVER}_${ARCH}.tar.xz" .

find "$S" "$D" "$CP" -type d -exec chmod 0755 {} +
find "$S/opt" "$CP/opt" -type f -exec chmod 0644 {} +
chmod 0755 "$S/opt/seamware/tools/migrate/orionExport.py" "$S/opt/seamware/tools/migrate/orionldExport.py"   # programs, run by path
find "$S/usr/share/c3" -type f -exec chmod 0644 {} +
[ ! -d "$D/opt" ] || find "$D/opt" -type f -exec chmod 0644 {} +

#
# coraine's Depends: what its ELF files link, from dpkg-shlibdeps (the bundled libmicrohttpd, libmongoc2/libbson2 are
# the package's own and have no shlibs entry - --ignore-missing-info). Plus, by hand: adduser (postinst)
# and libzstd1, which corDB loads with dlopen for --dbCompress.
#
mkdir -p "$WORK/shl/debian"
printf 'Source: coraine\n\nPackage: coraine\nArchitecture: any\n' > "$WORK/shl/debian/control"
ELFS=$(for f in $(find "$S" -type f); do if file -b "$f" | grep -q '^ELF'; then echo "-e$f"; fi; done)
SHLIBS=$(cd "$WORK/shl" && dpkg-shlibdeps -O --warnings=0 --ignore-missing-info -l"$S/opt/seamware/lib" $ELFS \
         | sed -n 's/^shlibs:Depends=//p')
[ -n "$SHLIBS" ] || die "dpkg-shlibdeps found no dependencies"

cat > "$S/DEBIAN/control" <<EOF
Package: coraine
Version: $DEBVER
Architecture: $ARCH
Maintainer: $MAINTAINER
Installed-Size: $(du -sk --exclude=DEBIAN "$S" | cut -f1)
Depends: $SHLIBS, adduser$(echo "$SHLIBS" | grep -q 'libzstd1' || printf ', libzstd1'), coraine-cep (= $DEBVER)
Recommends: ca-certificates, python3, python3-pymongo, python3-psycopg
Section: net
Priority: optional
Homepage: https://github.com/SEAMWARE/coraine
Description: NGSI-LD context broker (ETSI GS CIM 009)
 coraine is an NGSI-LD context broker: one binary and the plugins it loads at
 startup. With its own store, corDB (in memory, and on disk with --dbDir), it
 needs no external service; MongoDB and TimescaleDB are options.
 .
 This package holds the broker, coraine-import and the migration readers in
 /opt/seamware/tools/migrate (move an Orion or Orion-LD database into
 coraine's stores; the readers need python3, python3-pymongo and, for
 Orion-LD history, python3-psycopg), the plugins - corDB, ramDB, mongoc,
 timescale, the admin API, the auth plugins (fdsc, oidc), the WebSocket
 transport, the MQTT and Modbus bridges (the CEP bridge: coraine-cep) - the
 systemd unit coraine.service,
 installed but not enabled (see /etc/default/coraine), and c3, the control
 center: explore, operate and configure brokers in a browser; with
 coraine-dev also build them.
 .
 GNU libmicrohttpd $MHD_VERSION is bundled, privately, in /opt/seamware/lib$( [ "$BUNDLE" = 0 ] && printf '.' || printf ',\n with the MongoDB C driver v2.' )
EOF

cat > "$D/DEBIAN/control" <<EOF
Package: coraine-dev
Version: $DEBVER
Architecture: $ARCH
Maintainer: $MAINTAINER
Installed-Size: $(du -sk --exclude=DEBIAN "$D" | cut -f1)
Depends: coraine (= $DEBVER), $(echo $DEV_DEPS | sed 's/ /, /g')
Section: devel
Priority: optional
Homepage: https://github.com/SEAMWARE/coraine
Description: NGSI-LD context broker (ETSI GS CIM 009) - build your own
 The exact source of the coraine package of the same version - coraine and
 every Cor-Lib at the commits it was built from - in
 /usr/share/coraine/src, the toolchain and libraries to build it, and
 coraine-build: unpacks that source into a directory and builds a broker
 there, with a choice of features, profile-guided or tuned to a workload,
 release or debug.
EOF

#
# coraine-cep's Depends: what cep.so links (the C library - the cor-libs are the broker's, exported)
#
CEP_SHLIBS=$(cd "$WORK/shl" && dpkg-shlibdeps -O --warnings=0 -e"$CP/opt/seamware/plugins/bridge/cep.so" | sed -n 's/^shlibs:Depends=//p')
[ -n "$CEP_SHLIBS" ] || die "dpkg-shlibdeps found no dependencies for cep.so"

cat > "$CP/DEBIAN/control" <<EOF
Package: coraine-cep
Version: $DEBVER
Architecture: $ARCH
Maintainer: $MAINTAINER
Installed-Size: $(du -sk --exclude=DEBIAN "$CP" | cut -f1)
Depends: $CEP_SHLIBS
Enhances: coraine
Section: net
Priority: optional
Homepage: https://github.com/SEAMWARE/corCep
Description: NGSI-LD context broker (ETSI GS CIM 009) - complex event processing
 corCep's rules engine inside coraine, as the bridge plugin cep.so
 (coraine --bridges cep): rules kept as NGSI-LD entities, patterns over the
 notified changes (sequences, absences, windows, schedules) and actions back
 on the broker (set, toggle, step, create, delete). Built with the coraine
 package of the same version, and only for it.
EOF

#
# Build, check
#
DEBS=
for p in coraine coraine-dev coraine-cep; do
  deb=$OUT/${p}_${DEBVER}_${ARCH}.deb
  (cd "$WORK/stage/$p" && find . -type f ! -path './DEBIAN/*' -printf '%P\0' | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
  dpkg-deb --root-owner-group -Zxz --build "$WORK/stage/$p" "$deb" > /dev/null
  DEBS="$DEBS $deb"
  echo "build.sh: $(basename "$deb") ($(du -h "$deb" | cut -f1))"
done

dpkg-deb --info "$OUT/coraine_${DEBVER}_${ARCH}.deb" | sed -n '/Depends/p'
LINTIAN_OUT=$OUT/lintian-$DIST-$ARCH.txt
set +e
lintian --allow-root --tag-display-limit 0 --display-info --fail-on error $DEBS > "$LINTIAN_OUT" 2>&1
rc=$?
set -e
echo "build.sh: lintian ($(lintian --version)) - exit $rc:"
cat "$LINTIAN_OUT"
[ $rc = 0 ] || die "lintian reports errors - see above"
