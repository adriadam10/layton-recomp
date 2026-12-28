# tools

`DATA` is the extracted game, the folder `extract.py` leaves (`code.bin`, `info.json`, `romfs.bin`).

| File | What it does |
|---|---|
| `extract.py`, `regen.sh`, `recomp/` | From 3dsrecomp: extract the game and translate its code |
| `shaders.py` | Turns the game's 4 shader files (17 programs) into SPIR-V before playing: `python3 tools/shaders.py DATA generated/layton build/layton-recomp` |
| `prepare.py` | What runs on the player's PC: extracts their copy, translates it and compiles `layton.so` (`layton.dll` on Windows), telling RecompLauncher how far it is |
| `pgo.py` | Trains the game's profile by playing to the first puzzle and leaves it in `game.profdata.xz`, which every set-up compiles with: `python3 tools/pgo.py COPY` |
| `package.py` | Puts the package together (the program, Python, zig and the sources `prepare.py` uses) as `.tar.xz` and AppImage, or as a `.zip` for Windows; `packaging/build.sh` calls it |
| `tryout.sh` | Tries a package as a player: sets it up from the copy and plays, hidden, to the first puzzle; the Windows one, in Wine |
| `update_try.py` | Tries the program's own update (`runtime/update.cpp`) from end to end with two packages and a server of its own |
| `winecc.py` | The compiler `tryout.sh` gives a Windows package in Wine, where zig for Windows does not run: the same zig, for Linux |
| `release.sh` | Releases a version: builds the packages, tries them with `tryout.sh`, waits for the CI and pushes the tag that publishes it |
| `versions.py` | The versions of the game (`games/versions.txt`), and the translator's lists of functions for each one |
| `run.sh` | A hidden, deterministic run, with screenshots |
| `play.sh` | A hidden run past the title and the name keyboard, into the story, listing what could not be drawn |
| `live.sh` | A hidden run that stays open and takes orders: `start`, `do` (press and take the picture) and `stop` |
| `orders/` | Orders for `live.sh`: `puzzle1.txt` goes from a new game to the first puzzle |
| `refcheck.sh` | Builds, plays the known scenes at once and compares them with their reference pictures |
| `imgdiff.py` | Compares the screenshots of two runs, with a tolerance |
| `test_cpu.py` | The ARM translation against Unicorn, on random instructions |
| `disasm.py` | Disassembles a number of instructions: `tools/disasm.py DATA ADDRESS [COUNT]` |
| `census/disfn.py` | Disassembles whole functions with their constants resolved: `tools/census/disfn.py ADDRESS...` |
| `census/fnsum.py` | A line per function: size, calls, GPU registers and constants |
| `census/glup.py` | Who calls some functions, level by level, upwards |
| `census/ipc_census.py` | System calls and service commands the game uses, against those the runtime has: `uv run --no-project --with capstone python tools/census/ipc_census.py DATA runtime` |
| `census/l5.py` | Opens `vs1.fa` and its packages: counts formats and shaders, or extracts the ones asked for |
| `census/memchain.py` | Pointer chains from the program's data to an address, the same in several memory snapshots, for a profile's values |
| `census/scripttext.py` | Which of the game's scripts hold a text: `python3 tools/census/scripttext.py DATA PATTERN` |
| `census/versiondiff.py` | How another version's code differs from the first one's: what is moved, by how much, and what is changed |
| `census/picacensus.py` | Functions that build GPU commands |
| `census/renderapi.py` | Methods of the engine's drawing object and the fields they touch |
| `census/state.py` | Which drawing state the engine sets and from where, to see what the renderer does not read: `python3 tools/census/state.py DATA generated/layton/funcs.txt` |
