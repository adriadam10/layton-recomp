// The versions of the game (games/versions.txt): what each one has of its own.
#pragma once
#include "rt.h"

namespace versions {
extern const u64 kFirst;       // the one whose addresses this program uses; the settings are in its folder for all
u32 at(u32 address);           // where the version being played has the first one's function at this address
bool speaks(int language);     // the version being played has this language (the console's number)
}  // namespace versions
