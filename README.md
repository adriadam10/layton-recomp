<p align="center"><img src="packaging/icon.svg" width="128" alt="layton-recomp logo"></p>

<h1 align="center">layton-recomp</h1>

<p align="center"><b><i>Professor Layton vs. Phoenix Wright: Ace Attorney</i> (Nintendo 3DS) recompiled to run natively on Windows and Linux.</b></p>

<p align="center">
  <a href="https://recomplauncher.com/game/layton-recomp"><img src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" alt="Get it on RecompLauncher" height="56"></a>
</p>

<p align="center">
  <b><a href="https://github.com/adriadam10/layton-recomp/releases">Releases</a></b> ·
  <a href="CHANGELOG.md">Changelog</a> ·
  <a href="https://github.com/adriadam10/layton-recomp/issues">Issues</a> ·
  <a href="https://github.com/adriadam10/layton-recomp/discussions">Discussions</a>
</p>

You need your own copy of the game, dumped from your own console: nothing of the game is in this repository or its
releases.

**It is a recompilation, not an emulator.** The game's ARM code is translated to C ahead of time and compiled for your
CPU; there is no interpreter or JIT. The GPU is not emulated either: the drawing methods of the game's own engine are
replaced by a Vulkan renderer, and its shaders are translated to SPIR-V before you play. The game connects to nothing on
the internet; the program only asks GitHub whether there is a newer version, and you can turn that off.

## Status

Early (December 2026). The intro, the prologue and the first puzzle play and look right. What comes after has not been
played through yet: expect problems, and [report them](https://github.com/adriadam10/layton-recomp/issues/new?template=bug_report.yml).

- **Windows 10 (version 1903) or 11, or Linux** from 2022 or newer (glibc 2.35), x86-64, with a graphics card that has
  Vulkan 1.3.
- **The European or the American release**, each with its own saves:

  | Copy | Languages |
  |---|---|
  | Europe, `CTR-P-AVSZ` | English, French, German, Italian, Spanish |
  | Europe, `CTR-P-AVSP` | English, French, German, Dutch |
  | America, `CTR-P-AVSE` | English, French, Spanish |

## Playing

Your copy has to be **decrypted**: a `.3ds`, `.cci`, `.cxi` or `.cia`. Setting it up needs about 4 GB of free space and
builds the game on your PC, once per release; you install no compiler or anything else.

**Easy Setup**: install it from [RecompLauncher](https://recomplauncher.com/game/layton-recomp), pick your copy and press
Play. The launcher brings the updates and keeps your saves.

**On its own**: download the file for your system from the
[releases](https://github.com/adriadam10/layton-recomp/releases) and open it: the AppImage on Linux (allow it to run as a
program first), or `layton-recomp.exe` in the unpacked `.zip` on Windows. The first time, choose your copy or drop it on the
window; when the game is ready, press Play. When a new version is out it tells you and updates itself, keeping your saves.

**Version 1.0.1 and older have no start screen**: set the game up once from a terminal, with
`./layton-recomp-*.AppImage --prepare --game=/path/to/your/copy.3ds` or, on Windows,
`start /wait layton-recomp.exe --prepare --game=C:\path\to\your\copy.3ds`, and then open the program. Newer ones can still be set
up that way, and `--play` skips the start screen.

Everything it writes goes to `~/.local/share/layton-recomp`, or `%LOCALAPPDATA%\layton-recomp` on Windows: the game, your
saves (`user/`) and the logs (`logs/`). `--data DIR` moves it all.

**Mods**: a folder for each one in `mods/`, there too, with the layout of the console's LayeredFS: `mods/NAME/romfs/...`, at any
depth, takes the place of the game's files. They are read at each start. In the settings, "Mods" turns each one on or off and puts
them in order: if two change the same file, the one above wins. What a mod changes in the game's code (`code.ips`) is not applied.

| 3DS | Keyboard and mouse | Gamepad |
|---|---|---|
| Stylus | Mouse on the bottom screen | |
| A, B, X, Y | X, Z, S, A | East, south, north, west |
| L, R | Q, W | Shoulders |
| Circle Pad, D-pad | Arrows, I J K L | Left stick, D-pad |
| Start, Select | Return, Backspace | Start, Back |
| Menu: screens, sound, saves | Esc | Start + Back |
| Swap the screens | Tab | Right stick click |
| Full screen | F11 | |

When the game asks for your name, just type it: letters, capitals, accents and signs. Backspace deletes and Return accepts.

## Building from source

It needs clang, CMake, Ninja, Python 3, SDL 3, Vulkan headers, shaderc, FreeType, HarfBuzz and Fontconfig.

```sh
git submodule update --init                               # recomp-menu, the start screen and the pause menu
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
ninja -C build                                            # the program: nothing of the game in it
python3 tools/extract.py game/CTR-P-AVSZ.3ds data/layton
tools/regen.sh                                            # the game's code and shaders, to generated/layton
cmake build && ninja -C build                             # build/layton.so, the game's code
build/layton-recomp data/layton
```

`packaging/build.sh VERSION linux` or `windows` makes the release files, inside an `ubuntu:22.04` container. The Windows
program is built there too, with llvm-mingw.

| Folder | What is in it |
|---|---|
| `runtime/` | What takes the console's place: kernel, services, sound, window. `runtime/gfx/` is the Vulkan renderer |
| [tools/](tools/README.md) | Extract, translate and prepare the game, hidden test runs and censuses of its code |
| `packaging/` | The release files, `recomplauncher.json` and the store listing (`listing.json`) |
| `tests/` | Tests that need no game |
| [docs/](docs/README.md) | How the engine draws, as the renderer reads it |
| `.github/` | CI, release and issue forms |

Never in git: `game/` (your copy), `data/` (extracted), `generated/` (translated), `scratchpad/`.

## Licence and credits

[EUPL-1.2](LICENSE). It is built on [nathsou/3dsrecomp](https://github.com/nathsou/3dsrecomp) (EUPL-1.2, from commit
`1649de2`), whose recompiler and runtime this uses, without its emulated GPU. The meaning of the vertex shader
instructions follows [picanative](https://github.com/zeranemesis/picanative) (MIT). The start screen
and the pause menu are [recomp-menu](https://github.com/adriadam10/recomp-menu) (MIT). `third_party/` has it,
VulkanMemoryAllocator (MIT) and xxHash (BSD-2-Clause). Written with the help of AI tools.

Not affiliated with Nintendo, LEVEL-5 or Capcom. The names belong to their owners.
