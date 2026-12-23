#!/usr/bin/env bash
# Try a package as a player gets it: set the game up from the copy with nothing of this machine's tools, then play a new
# game, hidden, to the first puzzle. Why: a program that works in the source tree proves nothing about its package.
# Usage: tools/tryout.sh APP DIR [COPY]
# APP: the unpacked package (its AppRun, or its layton-recomp.exe: that one runs in Wine, with a prefix of its own and a
# hidden gamescope as its screen, and with ZIG, the package's compiler for Linux, in place of its own: tools/winecc.py. By
# default, the one in the Linux package of build-release/dist). DIR: where the game's data goes; without COPY, what an earlier try left there.
# SPEED: percentage of the console's (2000; in Wine 100, since at 2000 the game waits for ever: its waits are too coarse).
# Output: DIR/tryout/puzzle.png, compared with scratchpad/ref/puzzle.png (a picture of the game: never in git) if it is there.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
app=$(realpath "$1") data=$(realpath -m "$2") out=$(realpath -m "$2")/tryout
clean=(env -i PATH=/usr/bin:/bin HOME="$out/home" LANG=es_ES.UTF-8 RECOMPLAUNCHER=1)
if [ -e "$app/layton-recomp.exe" ]; then
    drive=Z: SPEED=${SPEED:-100}  # Wine's name for /
    clean+=(WINEPREFIX="$out/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml,winemenubuilder.exe=")
    setup=(/usr/bin/wine "$app/layton-recomp.exe")
    play=(XDG_RUNTIME_DIR="$XDG_RUNTIME_DIR" gamescope --backend headless -W 854 -H 480 -- "${setup[@]}")
    finish() { kill "${server:-}" 2> /dev/null || true; "${clean[@]}" wineserver -k || true; }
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
    path=/usr/bin:/bin compiler=()
    # nothing to compile with outside the package: a PATH with only what AppRun uses
    if [ -z "$drive" ]; then ln -s /usr/bin/readlink /usr/bin/dirname "$out/bin/"; path=$out/bin
    else
        zig=${ZIG:-$(find "$root"/build-release/dist/*-linux-x86_64/setup/zig/zig | tail -1)}
        mkdir "$out/cc"
        python3 "$root/tools/winecc.py" serve "$out/cc" "$zig" "$app/setup/zig/lib" & server=$!
        compiler=(--cc "$drive$app/setup/python/python.exe $drive$root/tools/winecc.py $drive$out/cc cc -target x86_64-windows-gnu")
        "${clean[@]}" wineboot -i > /dev/null 2>&1
    fi
    start=$SECONDS
    (cd / && "${clean[@]}" PATH="$path" "${setup[@]}" --prepare --game="$drive$copy" --data "$drive$data" "${compiler[@]}") > "$out/prepare.log" 2>&1 \
        || { tail -5 "$out/prepare.log"; exit 1; }
    echo "set up in $((SECONDS - start)) s, $(du -sh --exclude=tryout "$data" | cut -f1)"
    (cd / && "${clean[@]}" "${setup[@]}" --prepare --data "$drive$data") | grep -q 'Already built' || { echo "a second setup builds again"; exit 1; }
fi
finish  # (a Wine started without a screen has no windows)
rm -rf "$out/run" "$data/user"; mkdir -p "$out/run" "$out/home"
{ cat "$root/tools/orders/puzzle1.txt"; echo "WAIT 60"; echo WINSHOT; } > "$out/run/orders"
script='1560:START:6,1700:T@160/120:6,1800:T@160/120:6,1900:TEXT_Zoé 1,1901:KEY_Return,2160:T@98/150:6'
# (Wine keeps SDL_AUDIO_DRIVER to itself: without RECOMP_NOAUDIO the game would be heard)
(cd "$out/run" && exec "${clean[@]}" SDL_AUDIO_DRIVER=dummy RECOMP_NOAUDIO=1 RECOMP_LIVE="$drive$out/run/orders" \
    RECOMP_SPEED="${SPEED:-2000}" RECOMP_INPUT="$script" "${play[@]}" --data "$drive$data" > run.log 2>&1) &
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
# the graphics driver keeps its own cache in HOME, whatever the program, and Wine's sound its cookie
if find "$out/home" -type f -not -path '*/.cache/mesa_shader_cache*' -not -path '*/.cache/radv_builtin_shaders*' \
    -not -path '*/.config/pulse/*' | grep .; then
    echo "it wrote outside its data folder"; exit 1
fi
if [ -f "$root/scratchpad/ref/puzzle.png" ]; then
    diff=$(magick compare -metric MAE "$out/puzzle.png" "$root/scratchpad/ref/puzzle.png" null: 2>&1 | sed 's/.*(\(.*\))/\1/' || true)
    awk -v d="$diff" 'BEGIN { print "difference with the reference: " d; exit !(d < 0.02) }' || { echo "not the first puzzle"; exit 1; }
else echo "no reference: look at $out/puzzle.png"; fi
echo ok
