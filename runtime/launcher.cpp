#include "launcher.h"

#include <SDL3/SDL.h>

#include <filesystem>
#include <fstream>

#include "host/launcher.h"
#include "loader.h"
#include "menu_pages.h"
#include "rt.h"
#include "settings.h"
#include "update.h"

namespace fs = std::filesystem;

namespace launcher {

bool ready(const std::string &data) {
    std::string made_by;
    std::ifstream(data + "/ready") >> made_by;
    return fs::exists(data + "/ready") && made_by == update::version();
}

void run(const std::string &data, bool straight) {
    SDL_SetLogOutputFunction([](void *, int, SDL_LogPriority, const char *text) { LOG("%s\n", text); }, nullptr);
    rmenu::App app;
    app.id = "layton-recomp";
    app.look = pages::look();
    app.icon = rmenu::AppIcon();
    app.manifest = update::manifest_file(), app.settings = pages::settings_file();
    app.game_folder = data + "/game", app.log_folder = data + "/logs";
    app.fullscreen = g_settings.fullscreen;
    app.ready = [data] { return ready(data); };
    app.kept = [data] { return fs::exists(data + "/game/info.json") && fs::exists(data + "/game/romfs.bin"); };
    app.prepare = [data](const std::string &copy, bool again) {
        std::vector<std::string> args{"--data", data};
        if (!copy.empty()) args.push_back("--game=" + copy);
        if (again) args.push_back("--again");
        return update::script("prepare.py", args);
    };
    app.changed = [] { settings_load(); };
    app.language = pages::language;
    app.last_save = [data] {
        find_title(data + "/game");  // (another version may have been set up since)
        return pages::last_save();
    };
    app.news = pages::updates;
    app.more_settings = pages::more_settings;
    app.page = [](const std::string &id, rmenu::Menu &menu) { return pages::page(id, menu, [&menu] { menu.Home(); }); };
    app.tick = [] {
        update::tick();
        return false;
    };
    app.play_when_ready = straight;
    const rmenu::Leave left = rmenu::Launch(app);
    SDL_SetLogOutputFunction(SDL_GetDefaultLogOutputFunction(), nullptr);
    if (left == rmenu::Leave::Failed) FATAL("The window cannot be opened: %s\n", SDL_GetError());
    settings_load();
    if (left == rmenu::Leave::Quit) rt_exit(0);
}

}  // namespace launcher
