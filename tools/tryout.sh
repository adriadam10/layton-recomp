#!/usr/bin/env bash
# Try a package as a player gets it: set the game up from the copy with nothing of this machine's tools, then play a new
# game, hidden, to the first puzzle. Why: a program that works in the source tree proves nothing about its package.
# Usage: tools/tryout.sh APP DIR [COPY]
# APP: the unpacked package (its AppRun). DIR: where the game's data goes; without COPY, what an earlier try left there.
# Output: DIR/tryout/puzzle.png, compared with scratchpad/ref/puzzle.png (a picture of the game: never in git) if it is there.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
app=$(realpath "$1") data=$(realpath -m "$2") out=$(realpath -m "$2")/tryout
clean=(env -i PATH=/usr/bin:/bin HOME="$out/home" LANG=es_ES.UTF-8 RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA="$data")
if [ -n "${3:-}" ]; then
    copy=$(realpath -e "$3")
    rm -rf "$data"; mkdir -p "$out/home" "$out/bin"
    start=$SECONDS
    # nothing to compile with outside the package: a PATH with only what AppRun uses
    ln -s /usr/bin/readlink /usr/bin/dirname "$out/bin/"
    (cd / && "${clean[@]}" PATH="$out/bin" /bin/sh "$app/AppRun" --prepare --game="$copy" --data "$data") > "$out/prepare.log" 2>&1 \
        || { tail -5 "$out/prepare.log"; exit 1; }
    echo "set up in $((SECONDS - start)) s, $(du -sh "$data" | cut -f1)"
    (cd / && "${clean[@]}" "$app/AppRun" --prepare --data "$data") | grep -q 'Already built' || { echo "a second setup builds again"; exit 1; }
fi
rm -rf "$out/run" "$data/user"; mkdir -p "$out/run" "$out/home"
{ cat "$root/tools/orders/puzzle1.txt"; echo "WAIT 60"; echo WINSHOT; } > "$out/run/orders"
script=1560:START:6,1700:T@160/120:6,1800:T@160/120:6,1900:T@168/112:6,1960:T@168/225:6,2060:T@98/150:6
(cd "$out/run" && exec "${clean[@]}" SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy RECOMP_LIVE="$out/run/orders" \
    RECOMP_SPEED=2000 RECOMP_INPUT=$script "$app/AppRun" --data "$data" > run.log 2>&1) &
game=$!
for ((i = 0; i < 3000; i++)); do
    shot=$(find "$out/run" -name 'window_*.ppm' | head -1)
    [ -z "$shot" ] || break
    kill -0 $game 2> /dev/null || { echo "the game ended"; tail -5 "$out/run/run.log"; exit 1; }
    /usr/bin/sleep 0.1
done
kill $game 2> /dev/null || true
[ -n "$shot" ] || { echo "no picture after 5 min"; tail -5 "$out/run/run.log"; exit 1; }
magick "$shot" "$out/puzzle.png"
# the graphics driver keeps its own cache in HOME, whatever the program
if find "$out/home" -type f -not -path '*/.cache/mesa_shader_cache*' -not -path '*/.cache/radv_builtin_shaders*' | grep .; then
    echo "it wrote outside its data folder"; exit 1
fi
if [ -f "$root/scratchpad/ref/puzzle.png" ]; then
    diff=$(magick compare -metric MAE "$out/puzzle.png" "$root/scratchpad/ref/puzzle.png" null: 2>&1 | sed 's/.*(\(.*\))/\1/' || true)
    awk -v d="$diff" 'BEGIN { print "difference with the reference: " d; exit !(d < 0.02) }' || { echo "not the first puzzle"; exit 1; }
else echo "no reference: look at $out/puzzle.png"; fi
echo ok
