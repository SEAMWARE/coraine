#!/bin/bash
#
# FILE            notInThisBuild.sh
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# notInThisBuild.sh [<build dir>] - run each test marked SKIP_FEATURE on a broker built without those features.
#
# A test marked "SKIP_FEATURE: X" says what a build with X compiled out does - its routes answer 501 "not in this
# build", /build says so, the rest works. corTest runs it only on such a build, and every functest job runs the
# default build, where every one of these is skipped: nothing ran them. This builds the reduced broker each needs
# and runs it there.
#
# Each test's tree is <build dir>/<switches, '+'-joined> - the layout .github/scripts/every-switch.sh leaves,
# one tree per switch turned from its default: after it, a test of one switch builds nothing. A tree not there is
# built here (release, as every-switch.sh's). Its plugins - corDB.so built with the same switches - in
# <tree>.plugins (reducedPluginDir.sh). The tests run on corDB: none needs a MongoDB.
#
# Run from the coraine checkout's top. CORTEST: the corTest to run (default: corTest on PATH).
# Exit 1 when a build fails, a test fails, or a test does not run on its build (its REQUIRE_FEATURE not met).
#
set -u

TOP=$(cd "$(dirname "$0")/../../.." && pwd)
DIR=$(mkdir -p "${1:-$TOP/BUILD_SWITCHES}" && cd "${1:-$TOP/BUILD_SWITCHES}" && pwd)
CORTEST=${CORTEST:-corTest}
[[ "$CORTEST" == */* ]] && CORTEST=$(realpath "$CORTEST")      # a path, given from the caller's directory: this one moves
JOBS=$(nproc)

source "$TOP/test/funcTests/tools/reducedPluginDir.sh"        # reducedPluginDir

failed=()
ran=0

cd "$TOP/test/funcTests" || exit 1

for t in cases/*.test; do
  skip=$(sed -n 's/^# *SKIP_FEATURE: *//p' "$t" | head -1)
  [ -n "$skip" ] || continue

  name=$(basename "$t" .test)
  label=$(echo $skip | tr ' ' '+')
  tree="$DIR/$label"
  flags="-DCOR_FEATURE_ICU_COLLATION=OFF"
  for s in $skip; do
    flags="$flags -DCOR_FEATURE_$s=OFF"
  done

  if [ ! -x "$tree/src/app/coraine/coraine" ]; then
    if ! { cmake -S "$TOP" -B "$tree" -DCMAKE_BUILD_TYPE=Release $flags && cmake --build "$tree" -j"$JOBS"; } > "$tree.log" 2>&1; then
      echo "  $name: the build ($label off) FAILED - $tree.log"
      failed+=("$name")
      continue
    fi
  fi

  if [ ! -d "$tree.plugins" ] && ! reducedPluginDir "$tree" "$tree.plugins" "$TOP" "$flags"; then
    echo "  $name: corDB ($label off) FAILED - $tree.plugins.corDB.log"
    failed+=("$name")
    continue
  fi

  out=$(SEAMWARE_PLUGIN_DIR="$tree.plugins" COR_BROKER="$tree/src/app/coraine/coraine" \
          "$CORTEST" -db corDB --noColor "$t" 2>&1)
  rc=$?

  if [ $rc -ne 0 ]; then
    echo "  $name ($label off): FAILED"
    if echo "$out" | grep -q "FAIL"; then
      echo "$out" | grep -E "FAIL|tests:" | sed 's/^/      /'
    else
      echo "$out" | tail -15 | sed 's/^/      /'                  # corTest stopped before the test: its own words
    fi
    [ -f "cases/$name.diff" ] && head -30 "cases/$name.diff" | sed 's/^/      /'
    failed+=("$name")
  elif ! echo "$out" | grep -q "1 passed"; then
    echo "  $name ($label off): did NOT run - $(echo "$out" | tail -1)"
    failed+=("$name")
  else
    echo "  $name ($label off): ok"
    ran=$((ran + 1))
  fi
done

if [ ${#failed[@]} -gt 0 ]; then
  echo "notInThisBuild.sh: ${#failed[@]} failed, $ran passed: ${failed[*]}"
  exit 1
fi

echo "notInThisBuild.sh: all $ran passed, each on a build without its features"
