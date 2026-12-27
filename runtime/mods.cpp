// Mods that change the game's files, without touching the player's copy.
//
// A mod is a folder in g_mods_dir with the layout the 3DS's own loaders use (LayeredFS): a romfs folder, at any depth,
// whose files stand for the game's; one under a title id is only for that version of the game. Which are on and which wins
// is the player's (recomp-menu's menu/mods.h, in mods.txt beside the folder). Code (exefs, .ips) is not applied: nothing
// here runs ARM code that was not translated.
#include "mods.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <vector>

#include "loader.h"
#include "rt.h"

namespace fsys = std::filesystem;

namespace mods {
rmenu::ModList &list() {
    static rmenu::ModList mods(g_mods_dir, g_mods_dir + ".txt", true);  // (true: before it had an order, the last name won)
    return mods;
}

std::map<std::string, std::string> replacements() {
    std::map<std::string, std::string> out;
    std::error_code ec;
    std::vector<fsys::path> mods;
    if (!g_mods_dir.empty())
        for (const std::string &path : list().Paths()) mods.push_back(fsys::path((const char8_t *)path.c_str()));
    std::reverse(mods.begin(), mods.end());  // the winning one is the last to say where a file is
    const auto utf8 = [](const fsys::path &p) {
        const auto s = p.generic_u8string();
        return std::string(s.begin(), s.end());
    };
    char title[20];
    snprintf(title, sizeof title, "%016llx", (unsigned long long)g_game.program_id);
    const auto other_version = [&](const fsys::path &mod, const fsys::path &at) {
        for (const auto &part : at.lexically_relative(mod)) {
            std::string s = utf8(part);
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
            if (s.size() == 16 && s.find_first_not_of("0123456789abcdef") == std::string::npos && s != title) return true;
        }
        return false;
    };
    for (const auto &mod : mods) {
        int files = 0;
        bool code = false;
        for (auto it = fsys::recursive_directory_iterator(mod, ec); it != fsys::recursive_directory_iterator(); it.increment(ec)) {
            const fsys::path &p = it->path();
            if (it->is_regular_file(ec)) {
                const std::string name = utf8(p.filename());
                code |= name == "code.ips" || name == "code.bps" || name == "code.bin" || p.extension() == ".cro";
            }
            if (!it->is_directory(ec) || p.filename() != "romfs" || other_version(mod, p)) continue;
            for (auto f = fsys::recursive_directory_iterator(p, ec); f != fsys::recursive_directory_iterator(); f.increment(ec))
                if (f->is_regular_file(ec)) out["/" + utf8(f->path().lexically_relative(p))] = utf8(f->path()), files++;
            it.disable_recursion_pending();
        }
        LOG("[mods] %s: %d files%s\n", utf8(mod.filename()).c_str(), files, code ? "; its code is not applied" : "");
    }
    const char *more = getenv("RECOMP_ROMFS_REPLACE");
    std::istringstream items(more ? more : "");
    for (std::string item; std::getline(items, item, ',');)
        if (const size_t eq = item.find('='); eq != std::string::npos) out[item.substr(0, eq)] = item.substr(eq + 1);
    return out;
}
}  // namespace mods
