#!/bin/sh
# Translate the extracted game, data/layton, to generated/layton: its code to C and its shaders to SPIR-V. It needs
# build/layton-recomp, which compiles the shaders. Usage: tools/regen.sh
set -e
D=data/layton; G=generated/layton; L=games/0004000000100600
# fold in code that a run found missing
for M in save/0004000000100600/missing_functions.txt "${XDG_DATA_HOME:-$HOME/.local/share}/layton-recomp/user/0004000000100600/missing_functions.txt"; do
  [ -f "$M" ] && sort -u "$M" >> $L/functions.txt && rm "$M"
done
sort -u -o $L/functions.txt $L/functions.txt
# (dispatched.txt: functions the runtime hooks, whose direct calls go through the dispatcher)
python3 -m tools.recomp.gen $D $G --extra $L/functions.txt --dispatched $L/dispatched.txt
python3 tools/shaders.py $D $G build/layton-recomp
