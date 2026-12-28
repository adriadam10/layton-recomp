# Changelog

## Unreleased

The game's code is prepared again once, as in every update that changes how it is made.

### Changes

- The game's code is compiled knowing which parts of it run the most: it takes 10 to 15 % less of the processor.
- A page for the mods, to turn each one on or off and to order them.
- On Windows, an update closes the version before when it starts the new one.

## 1.2.0

### Changes

- **The other European release and the American one work too**: `CTR-P-AVSP` (English, French, German and Dutch) and
  `CTR-P-AVSE` (English, French and Spanish), besides `CTR-P-AVSZ`. Each one keeps its own saves (#1).
- **Mods that change the game's files**: put each one in a folder of its own in `mods/`, with its `romfs` inside, as for the
  console's LayeredFS. A mod's code (`code.ips`) is not applied.

## 1.1.0

### Changes

- **A start screen**: Play, the settings, your saves and the game's files. The first set-up is done there, without a
  terminal: choose your copy or drop it on the window.
- **The pause menu (Esc) has the same look**, and works with a controller, the keyboard or the mouse.
- **Your keyboard types on the game's**: write your name as in any other program, with its capitals, accents and signs.
- A window for each screen, the other screen in a corner and the game's speed can now be set before playing, in
  RecompLauncher too.
- The notices over the game are in your language.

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
