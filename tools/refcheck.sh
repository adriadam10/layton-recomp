#!/usr/bin/env bash
# Build, play the known scenes hidden, all at once, and compare their pictures with the reference ones. Why: one command
# says whether a change to the renderer or the runtime alters a picture. Usage: tools/refcheck.sh [logos|name]...
# logos: up to the title, no input; name: the title and the name keyboard. Output: scratchpad/run/SCENE.
# The reference is in scratchpad/ref (pictures of the game: never in git). It was made by the emulated GPU of the base
# before it was removed; yours can be the pictures of a run you have looked at.
# Known: the 3D room of the title (logos from 1350 on, name 1600) differs at edges.
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -gt 0 ] || set -- logos name
cmake -B build . > /dev/null
ninja -C build > scratchpad/build.log 2>&1 || { grep -E 'FAILED|error:' scratchpad/build.log | head -30; exit 1; }
for scene; do
    case $scene in
    logos) frames=1800 step=150 input= ;;
    name)
        frames=4000 step=400
        input=1560:START:6,1700:T@160/120:6,1800:T@160/120:6,1900:T@168/112:6,1960:T@168/225:6
        for ((f = 2040; f < frames; f += 120)); do input+=,$f:A:6,$((f + 40)):T@168/225:6,$((f + 80)):T@90/170:6; done ;;
    *) echo "logos or name" >&2; exit 2 ;;
    esac
    tools/run.sh "$scene" "$frames" "$step" "$input" &
done
wait
for scene; do
    echo "== $scene"
    grep -hE '\[gfx\] (not|image)|not done' "scratchpad/run/$scene/run.log" | sed 's/^ *[0-9]* //' | sort | uniq -c | head -30 || true
    python3 tools/imgdiff.py "scratchpad/ref/$scene" "scratchpad/run/$scene" 1 || true
done
