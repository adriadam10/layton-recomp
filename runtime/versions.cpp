// The versions of the game (see versions.h). The table is a file because tools/versions.py reads it too.
#include "versions.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <vector>

#include "loader.h"
#include "update.h"

namespace versions {
const u64 kFirst = 0x0004000000100600;

namespace {
struct Version {
    u64 title = 0;
    std::vector<int> languages;
    u32 start = 0, end = 0, by = 0;
};

const std::vector<Version> &all() {
    static const std::vector<Version> read = [] {
        std::vector<Version> out;
        std::ifstream f(update::source_file("games/versions.txt"));
        for (std::string line; std::getline(f, line);) {
            std::istringstream words(line.substr(0, line.find('#')));
            Version v;
            std::string code, languages;
            if (!(words >> std::hex >> v.title >> code >> languages)) continue;
            std::istringstream numbers(languages);
            for (std::string n; std::getline(numbers, n, ',');) v.languages.push_back(atoi(n.c_str()));
            if (!(words >> v.start >> v.end >> std::dec >> v.by)) v.start = v.end = v.by = 0;
            out.push_back(std::move(v));
        }
        if (out.empty()) LOG("[versions] games/versions.txt cannot be read\n");
        return out;
    }();
    return read;
}

const Version *current() {
    const auto it = std::find_if(all().begin(), all().end(), [](const Version &v) { return v.title == g_game.program_id; });
    return it == all().end() ? nullptr : &*it;
}
}  // namespace

u32 at(u32 address) {
    const Version *v = current();
    return v && address >= v->start && address < v->end ? address + v->by : address;
}

bool speaks(int language) {
    const Version *v = current();
    return !v || std::find(v->languages.begin(), v->languages.end(), language) != v->languages.end();
}
}  // namespace versions
