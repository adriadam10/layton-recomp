# Guide for coding agents

Read this before changing layton-recomp with an AI agent.

## What this is

A static recompilation of *Professor Layton vs. Phoenix Wright: Ace Attorney* (3DS, Europe and America) to a native program for Windows and Linux.
What is in each folder: [README.md](README.md#building-from-source). The recompiler and the runtime come from
[nathsou/3dsrecomp](https://github.com/nathsou/3dsrecomp) (EUPL-1.2), without its emulated GPU.

## Hard rules

- **No emulation.** No ARM interpreter or JIT, not even as a fallback, and nothing that emulates the PICA200 (the 3DS's
  graphics chip) below the engine's drawing methods: no command lists, registers or interpreted shaders. If a fix seems to need
  one, it is the wrong fix.
- **Nothing of the game in git.** No code, assets, keys or pictures of the game, nor anything generated from them. `game/`
  is read-only.
- **No internet.** The game connects to nothing outside; at most, the local play the original has. The one exception is the
  program's own update (`runtime/update.cpp`, [recomp-update](https://github.com/adriadam10/recomp-update)): it reads this repository's latest release and nothing else,
  a setting turns it off, and under RecompLauncher it does not run.
- **Licences.** Name the project, its licence and the commit of any code taken from it. It has to be compatible with the EUPL-1.2;
  from projects without a licence, ideas only.

## The three versions of the game

They are the same code, with a few functions moved in the American one ([games/versions.txt](games/versions.txt)). Every address
in this repository is the first version's (`CTR-P-AVSZ`): in the runtime, a function goes through `versions::at()`; data needs
nothing. `tools/regen.sh` builds the first one; for another, `tools/prepare.py --program build/layton-recomp --cc clang
--game=COPY --data DIR` and then `build/layton-recomp --play --data DIR`.

## Testing

- Without the game: `python3 -m unittest discover -s tests`, and the ARM translation against Unicorn with
  `uv run --with unicorn python -m tools.test_cpu 300 1`.
- With it: `tools/refcheck.sh` after touching the renderer or the runtime. It compares known scenes with reference pictures
  that you make from your own copy.
- The program's own update: `tools/update_try.py`, with two packages of different versions.

## Conventions

- Everything in English: code, comments, docs, commits (Conventional Commits) and pull requests.
- Every script starts with what it does, why and how to run it. A new tool gets its row in [tools/README.md](tools/README.md).
