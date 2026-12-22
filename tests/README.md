# tests

Tests that need no game: `python3 -m unittest discover -s tests`. The CI runs them, with `tools/test_cpu.py`, which
checks the ARM translation against Unicorn (`uv run --with unicorn python -m tools.test_cpu 300 1`).

What needs the game: `tools/refcheck.sh` compares known scenes with their reference pictures, and
`tools/release.sh VERSION` plays the release package from the player's setup to the first puzzle before tagging it.
