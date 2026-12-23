// The program's own update, for a package played without RecompLauncher (which brings the updates itself): at the start
// it asks GitHub for the latest release, and the in-game menu offers it. The network side is tools/update.py, in the
// package's Python; nothing else in the program uses the internet.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace update {
enum Step { NONE, AVAILABLE, DOWNLOADING, READY, FAILED };
struct State {
    Step step = NONE;
    std::string tag;     // the newer release, "v1.0.1"
    float progress = 0;  // of the download, 0-1
    std::string error;
    bool installable = false;  // its place can be written to
};
void start();     // looks for one in the background, if it is a package and the setting allows it
bool packaged();  // this copy could update itself
State state();
void download();  // in the background
void tick();      // once per host frame (RECOMP_UPDATE=1, a test: takes the offer by itself)
void install();   // puts the new files in place and starts them; it returns only if that failed (state())

// the version in the package, "" outside one, and its setup folder
std::string version();
std::string setup_folder();
// The package's Python with a script of setup/src/tools: each line it prints goes to line(), which stops it by
// returning false; idle() likewise, some 60 times a second. True if it ended well.
bool run_script(const std::string &script, const std::vector<std::string> &args, const std::function<bool(const std::string &)> &line,
                const std::function<bool()> &idle = {});
// Builds the game again from the files kept in the data folder, with a window that shows how far it is: after an update
// the code made by the old version is of no use. Before anything of the game is loaded.
void rebuild(const std::string &data);
}  // namespace update
