# Changelog

## 1.0.1

### Changes

- **The program tells you when a new version is out and updates itself**: accept it in the menu (Esc), and it keeps your
  saves. It asks GitHub at each start; "Check for updates" turns that off. Installed from RecompLauncher, the launcher
  goes on bringing the updates.
- Lighter shaders: 16% fewer instructions in the ones translated from the game.

## 1.0.0

**The first release.** *Professor Layton vs. Phoenix Wright: Ace Attorney* (European 3DS release) as a native
program for Windows and Linux. The intro, the prologue and the first puzzle have been played and look right; the rest of
the game is still to be played through, so expect problems and please report them.

### Changes

- The game is built on your PC from your own decrypted copy, with nothing to install: from RecompLauncher's Easy Setup,
  or with `--prepare` on its own.
- A Vulkan renderer of its own, no emulated GPU.
- The game's five languages; by default, your system's if it is one of them (`language` in `settings.ini`).
- Everything it writes stays in one folder, and it connects to nothing on the internet.

### Known issues

- Only the European release.
