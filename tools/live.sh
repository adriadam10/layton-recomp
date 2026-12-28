#!/usr/bin/env bash
# A hidden game that stays open and takes orders: what tools/play.sh cannot do, look at a scene and decide what to press.
# Usage: tools/live.sh start NAME [SAVE_FROM]   (SAVE_FROM: another run whose save is copied; without it, a new game)
#        tools/live.sh do NAME "ORDER;ORDER..."  then waits until they are done and writes a picture of the window
#        tools/live.sh stop NAME
# Orders, those of RECOMP_LIVE (runtime/services/hid.cpp): "A 6", "T@160/120 6", "WAIT 60", "DRAG 10/10 90/90 30".
# tools/orders/puzzle1.txt, added to scratchpad/run/NAME/orders after start, goes from a new game to the first puzzle.
# Output in scratchpad/run/NAME: run.log, window_FRAME.ppm and last.png. SPEED: percentage of the console's (400).
# INPUT: the presses from the start, instead of those that go past the name keyboard. LANGUAGE: the console's (5, Spanish).
# DATA: a folder made by tools/prepare.py, for another version of the game (its saves are left alone).
# PROFILE: where the counts go, when that game was made to count (tools/pgo.py).
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
[ $# -ge 2 ] || { sed -n '2,12p' "$0"; exit 2; }
dir=$root/scratchpad/run/$2 unit=layton-live-$2
case $1 in
start)
    systemctl --user --quiet is-active "$unit" && { echo "$2 is already open"; exit 1; }
    rm -rf "$dir"; mkdir -p "$dir"; : > "$dir/orders"
    env=(SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy RECOMP_LIVE="$dir/orders" RECOMP_LANGUAGE="${LANGUAGE:-5}" RECOMP_SPEED="${SPEED:-400}")
    if [ -n "${3:-}" ]; then cp -r "$root/scratchpad/run/$3/save" "$dir/"
    else env+=(RECOMP_INPUT="${INPUT:-1560:START:6,1700:T@160/120:6,1800:T@160/120:6,1900:TEXT_Zoé 1,1901:KEY_Return,2160:T@98/150:6}"); fi
    [ -z "${RECOMP_GFXTRACE:-}" ] || env+=(RECOMP_GFXTRACE=1)
    [ -z "${RECOMP_MODS:-}" ] || env+=(RECOMP_MODS="$RECOMP_MODS")
    [ -z "${PROFILE:-}" ] || env+=(LLVM_PROFILE_FILE="$PROFILE")
    game=("$root/data/layton")
    if [ -n "${DATA:-}" ]; then
        from=$(realpath "$DATA"); mkdir "$dir/data"
        ln -s "$from/game" "$from/ready" "$from/layton.so" "$dir/data/"
        [ ! -d "$dir/save" ] || mv "$dir/save" "$dir/data/user"
        game=(--play --data "$dir/data")
    fi
    systemd-run --user --quiet --collect --unit="$unit" -p MemoryMax=3G -p RuntimeMaxSec=3600 --working-directory="$dir" \
        env "${env[@]}" bash -c 'exec "$0" "$@" > run.log 2>&1' "$root/build/layton-recomp" "${game[@]}" ;;
do)
    n=$(find "$dir" -name 'window_*.ppm' | wc -l)
    tr ';' '\n' <<< "${3:-WAIT 1}" | sed 's/^ *//; /^$/d' >> "$dir/orders"
    echo WINSHOT >> "$dir/orders"
    for ((i = 0; i < 1100; i++)); do
        [ "$(find "$dir" -name 'window_*.ppm' | wc -l)" -gt "$n" ] && break
        systemctl --user --quiet is-active "$unit" || { echo "the game is not running"; tail -5 "$dir/run.log"; exit 1; }
        sleep 0.1
    done
    sleep 0.1
    last=$(find "$dir" -name 'window_*.ppm' | sort | tail -1)
    [ -n "$last" ] || { echo "no picture"; exit 1; }
    magick "$last" "$dir/last.png"; basename "$last"
    sed 's/^ *[0-9]* //' "$dir/run.log" | grep -iE 'not drawn|not done|unimpl|fatal|unknown' | sort | uniq -c || true ;;
stop) systemctl --user stop "$unit" ;;
*) sed -n '2,12p' "$0"; exit 2 ;;
esac
