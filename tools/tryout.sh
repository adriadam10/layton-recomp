#!/usr/bin/env bash
# Try a package as a player gets it: set the game up from the copy with nothing of this machine's tools, then play a new
# game, hidden, to the first puzzle. Why: a program that works in the source tree proves nothing about its package.
# Usage: tools/tryout.sh APP DIR [COPY]
# APP: the unpacked package (its AppRun, or its layton-recomp.exe: that one runs in Wine, with a prefix of its own and a
# hidden gamescope as its screen). DIR: where the game's data goes; without COPY, what an earlier try left there.
# Output: DIR/tryout/puzzle.png, compared with scratchpad/ref/puzzle.png (a picture of the game: never in git) if it is there.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
app=$(realpath "$1") data=$(realpath -m "$2") out=$(realpath -m "$2")/tryout
clean=(env -i PATH=/usr/bin:/bin HOME="$out/home" LANG=es_ES.UTF-8 RECOMPLAUNCHER=1)
if [ -e "$app/layton-recomp.exe" ]; then
    drive=Z:  # Wine's name for /
    clean+=(WINEPREFIX="$out/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml,winemenubuilder.exe=")
    setup=(/usr/bin/wine "$app/layton-recomp.exe")
    play=(XDG_RUNTIME_DIR="$XDG_RUNTIME_DIR" gamescope --backend headless -W 854 -H 480 -- "${setup[@]}")
    finish() { "${clean[@]}" wineserver -k || true; }
else
    drive=
    setup=(/bin/sh "$app/AppRun")
    play=(SDL_VIDEO_DRIVER=offscreen "${setup[@]}")
    finish() { :; }
fi
clean+=(RECOMPLAUNCHER_DATA="$drive$data")
trap finish EXIT
if [ -n "${3:-}" ]; then
    copy=$(realpath -e "$3")
    rm -rf "$data"; mkdir -p "$out/home" "$out/bin"
    path=/usr/bin:/bin
    # nothing to compile with outside the package: a PATH with only what AppRun uses
    if [ -z "$drive" ]; then ln -s /usr/bin/readlink /usr/bin/dirname "$out/bin/"; path=$out/bin
    else "${clean[@]}" wineboot -i > /dev/null 2>&1; fi
    start=$SECONDS
    (cd / && "${clean[@]}" PATH="$path" "${setup[@]}" --prepare --game="$drive$copy" --data "$drive$data") > "$out/prepare.log" 2>&1 \
        || { tail -5 "$out/prepare.log"; exit 1; }
    echo "set up in $((SECONDS - start)) s, $(du -sh --exclude=tryout "$data" | cut -f1)"
    (cd / && "${clean[@]}" "${setup[@]}" --prepare --data "$drive$data") | grep -q 'Already built' || { echo "a second setup builds again"; exit 1; }
fi
rm -rf "$out/run" "$data/user"; mkdir -p "$out/run" "$out/home"
{ cat "$root/tools/orders/puzzle1.txt"; echo "WAIT 60"; echo WINSHOT; } > "$out/run/orders"
script=1560:START:6,1700:T@160/120:6,1800:T@160/120:6,1900:T@168/112:6,1960:T@168/225:6,2060:T@98/150:6
(cd "$out/run" && exec "${clean[@]}" SDL_AUDIO_DRIVER=dummy RECOMP_LIVE="$drive$out/run/orders" \
    RECOMP_SPEED=2000 RECOMP_INPUT=$script "${play[@]}" --data "$drive$data" > run.log 2>&1) &
game=$!
for ((i = 0; i < 3000; i++)); do
    shot=$(find "$out/run" -name 'window_*.ppm' | head -1)
    [ -z "$shot" ] || break
    kill -0 $game 2> /dev/null || { echo "the game ended"; tail -5 "$out/run/run.log"; exit 1; }
    /usr/bin/sleep 0.1
done
/usr/bin/sleep 0.5  # (the picture is being written)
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
