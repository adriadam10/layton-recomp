#!/usr/bin/env bash
# Hidden deterministic run (SDL's offscreen driver, no window), with a shot every STEP frames: the same input gives the
# same pictures but for some noise in 3D scenes: tools/imgdiff.py compares two runs. Usage: tools/run.sh NAME FRAMES STEP [RECOMP_INPUT]
# Output in scratchpad/run/NAME (run.log, shot_*.ppm); BIN and T (timeout in seconds) override the defaults.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
dir=$root/scratchpad/run/$1; rm -rf "$dir"; mkdir -p "$dir"; cd "$dir"
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy RECOMP_DETERMINISTIC=1 RECOMP_FRAMES=$2 RECOMP_SHOT=$3
export RECOMP_STATS=1 RECOMP_LANGUAGE=${RECOMP_LANGUAGE:-5}
if [ -n "${4:-}" ]; then export RECOMP_INPUT=$4; fi
rc=0; timeout -s KILL "${T:-90}" "${BIN:-$root/build/layton-recomp}" "$root/data/layton" > run.log 2>&1 || rc=$?
echo "exit=$rc shots=$(find . -name 'shot_top_0*' | wc -l)"; grep -iE 'fatal|unimplemented|no recompiled' run.log | sort | uniq -c | head || true
