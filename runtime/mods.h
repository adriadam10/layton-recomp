#pragma once
#include <map>
#include <string>

#include "menu/mods.h"

namespace mods {
rmenu::ModList &list();  // the player's, with which are on and their order (the menu changes it)
// What takes the place of the game's files: path in the RomFS -> host file, from the mods and RECOMP_ROMFS_REPLACE
std::map<std::string, std::string> replacements();
}  // namespace mods
