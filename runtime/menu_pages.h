// What the launcher (launcher.cpp) and the pause menu (menu.cpp) share: how they look, the game's words in its languages, and
// the pages that are this program's own (saves, clock, updates). The screens themselves are recomp-menu's.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "menu/ini.h"
#include "menu/manifest.h"
#include "menu/menu.h"
#include "menu/words.h"

namespace pages {
void words();  // the game's words for rmenu::T(), in its language (look() does it too)
rmenu::Look look();
rmenu::Lang language();            // the game's: a setting, else the system's
const rmenu::Manifest &manifest();  // recomplauncher.json, in the package or the source tree
std::string settings_file();
std::string last_save();  // "today, 18:42", or "" before the first
std::vector<rmenu::Row> updates(rmenu::Menu &menu);
std::vector<rmenu::Row> more_settings(rmenu::Menu &menu);
// "saves", "backup:<name>" and "clock"; replaced: the save on disk is another one now (a game that is running starts again)
rmenu::Page page(const std::string &id, rmenu::Menu &menu, const std::function<void()> &replaced);
}  // namespace pages
