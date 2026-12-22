#!/usr/bin/env bash
# Hidden run past the title and the name keyboard, into the story: what the renderer could not draw, listed at the end.
# Why: a scene of the game in one command, to look at its pictures. Usage: tools/play.sh NAME FRAMES STEP FROM KEYS EVERY
# KEYS (START,T@100/144,A...) are pressed in turn from frame 2800 on, one every EVERY frames; START and a touch at 100/144
# skip a video. The prologue starts at about 4000: tools/play.sh ch1 9000 250 2800 START,T@100/144,A,A 40
# Output in scratchpad/run/NAME; T (timeout in seconds) as in tools/run.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -eq 6 ] || { sed -n '2,6p' "$0"; exit 2; }
input=1560:START:6,1700:T@160/120:6,1800:T@160/120:6,1900:T@168/112:6,1960:T@168/225:6,2060:T@98/150:6
IFS=, read -ra keys <<< "$5"
for ((i = 2800, j = 0; i < $2; i += $6, j++)); do input+=,$i:${keys[j % ${#keys[@]}]}:6; done
RECOMP_SHOT_FROM=$4 T=${T:-140} tools/run.sh "$1" "$2" "$3" "$input"
sed 's/^ *[0-9]* //' "scratchpad/run/$1/run.log" | grep -iE 'not drawn|not done|unimpl|fatal|error|missing|unknown' | sort | uniq -c || true
