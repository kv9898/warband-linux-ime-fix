#!/bin/bash
# Steam wrapper script for Warband IME fix.
#
# Steam strips LD_PRELOAD from its runtime environment, so we inject it
# via this wrapper. Place warband_ime_fix.so alongside this script, then
# set Steam launch options to:
#
#   "/path/to/warband_launch.sh" %command%
#
# The script copies the .so to /tmp to avoid space-in-path issues with
# the dynamic linker's LD_PRELOAD parser.

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
FIX_SRC="${SCRIPT_DIR}/warband_ime_fix.so"
FIX_DST="/tmp/warband_ime_fix.so"

if [ -f "$FIX_SRC" ] && [ "$FIX_SRC" -nt "$FIX_DST" ]; then
	cp "$FIX_SRC" "$FIX_DST"
fi

export LD_PRELOAD="${FIX_DST}${LD_PRELOAD:+:${LD_PRELOAD}}"
exec "$@"
