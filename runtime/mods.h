#pragma once
#include <map>
#include <string>

namespace mods {
// What takes the place of the game's files: path in the RomFS -> host file, from the mods and RECOMP_ROMFS_REPLACE
std::map<std::string, std::string> replacements();
}  // namespace mods
