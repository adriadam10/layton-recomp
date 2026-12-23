// The window the program opens with (recomp-menu's launcher), when a player starts it.
#pragma once
#include <string>

namespace launcher {
// The game is set up by this version of the program: what --prepare writes last says which one did it, and another one's
// code does not fit this program.
bool ready(const std::string &data);
// Until the player plays; quitting ends the program. straight: only what is missing, and then the game.
void run(const std::string &data, bool straight);
}  // namespace launcher
