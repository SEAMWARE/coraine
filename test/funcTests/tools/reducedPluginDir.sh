#!/bin/bash
#
# FILE            reducedPluginDir.sh
#
# AUTHOR          Ken Zangelin
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# Sourced. reducedPluginDir - the plugin directory of a reduced build: what a broker built with some feature
# switches turned off loads (SEAMWARE_PLUGIN_DIR), its plugins built with the same switches.
#
#   reducedPluginDir <build tree> <plugin dir> <coraine source> "<cmake flags>"
#
# The tree's own plugins, src/plugins/<kind>/<name>/<name>.so, go to <kind>/<name>.so - currentState as
# db/currentState, temporal as troe/temporal, the others (api, auth, bridge, transport) by their own name.
# corDB.so and ramDB.so are the corDB repository's (<coraine source>/../corDB), built here
# with the broker's switches (GEOQ is corDB's COR_WITH_GEOQ, TROE_CORDB its COR_WITH_TROE_CORDB) and this tree's
# shared sources (geoMatch.c, dbPluginAbi.c) - by default corDB compiles ../coraine's, another checkout's. With
# CORDB off it is not built.
#
# Returns 1 when corDB does not build; its output in <plugin dir>.corDB.log.
#
reducedPluginDir()
{
  local tree=$1
  local dir=$2
  local src=$3
  local flags=$4

  mkdir -p "$dir/db/currentState" "$dir/troe/temporal"

  local so
  for so in "$tree"/src/plugins/*/*/*.so; do
    [ -f "$so" ] || continue

    local kind
    kind=$(basename "$(dirname "$(dirname "$so")")")
    case "$kind" in
      currentState) kind=db/currentState ;;
      temporal)     kind=troe/temporal   ;;
    esac

    mkdir -p "$dir/$kind"
    cp -p "$so" "$dir/$kind/"
  done

  [[ " $flags " == *" -DCOR_FEATURE_CORDB=OFF "* ]] && return 0

  local dbFlags
  dbFlags=$(echo "$flags" | tr ' ' '\n' | sed -n 's/^-D\(COR_FEATURE_[A-Z_]*\)=OFF$/\1=0/p' \
              | sed -e 's/^COR_FEATURE_GEOQ=0$/COR_WITH_GEOQ=0/' -e 's/^COR_FEATURE_TROE_CORDB=0$/COR_WITH_TROE_CORDB=0/' | tr '\n' ' ')

  if ! make -C "$src/../corDB" OBJDIR="$dir.corDB" CORAINE="$src" $dbFlags > "$dir.corDB.log" 2>&1; then
    return 1
  fi

  cp -p "$dir.corDB/corDB.so" "$dir/db/currentState/"
  [ -f "$dir.corDB/ramDB.so" ] && cp -p "$dir.corDB/ramDB.so" "$dir/db/currentState/"
  return 0
}
