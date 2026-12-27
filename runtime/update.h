// The program's own update, for a package played without RecompLauncher (which brings the updates itself): at the start
// it asks GitHub for the latest release, and the launcher and the pause menu offer it. The work is done by the recomp-update
// program of the package (github.com/adriadam10/recomp-update), run by recomp-menu's Updater; nothing else uses the internet.
#pragma once
#include <string>
#include <vector>

#include "menu/update_rows.h"

namespace update {
using Step = rmenu::UpdateState::Step;
void start();     // looks for one in the background, if it is a package and the setting allows it
bool packaged();  // this copy could update itself
rmenu::UpdateState state();
void download();  // in the background
void tick();      // once per host frame (RECOMP_UPDATE=1, a test: takes the offer by itself)
void install();   // puts the new files in place and starts them; it returns only if that failed (state())

// the version in the package, "" outside one, and its recomplauncher.json
std::string version();
std::string manifest_file();
// a file of the sources: the package brings some of them in setup/src
std::string source_file(const std::string &name);
// the command that runs a script of setup/src/tools with the package's Python
std::vector<std::string> script(const std::string &name, const std::vector<std::string> &args);
}  // namespace update
