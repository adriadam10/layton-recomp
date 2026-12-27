// The update (update.h), and what the package has where.
#include "update.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "host/updater.h"
#include "menu.h"
#include "platform.h"
#include "rt.h"
#include "settings.h"

namespace fs = std::filesystem;

namespace update {
namespace {
#ifdef _WIN32
constexpr const char *kPython = "python/python.exe", *kUpdate = "recomp-update.exe";
#else
constexpr const char *kPython = "python/bin/python3", *kUpdate = "recomp-update";
#endif

fs::path utf8(const std::string &s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const fs::path &p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

// the package's folder: the program's own on Windows, on Linux the one above its usr/bin
const fs::path &root() {
    static const fs::path r = [] {
        const fs::path dir = utf8(platform::exe_path()).parent_path();
        std::error_code ec;
        return fs::exists(dir / "setup", ec) ? dir : dir.parent_path().parent_path();
    }();
    return r;
}

// the running AppImage's file ("" if this is not one; the variables of another AppImage may have been inherited)
const fs::path &appimage() {
    static const fs::path image = [] {
        const char *file = getenv("APPIMAGE"), *dir = getenv("APPDIR");
        std::error_code ec;
        return file && dir && fs::equivalent(dir, root(), ec) ? fs::path(file) : fs::path();
    }();
    return image;
}

const char *package() {
#ifdef _WIN32
    return "-windows-x86_64.zip";
#else
    return appimage().empty() ? "-linux-x86_64.tar.xz" : "-linux-x86_64.AppImage";
#endif
}

rmenu::Updater &updater() {
    // (never destroyed: the program ends without waiting for a download)
    static rmenu::Updater &u = *new rmenu::Updater({.program = utf8(root() / "setup" / kUpdate),
                                                    .repo = "adriadam10/layton-recomp",
                                                    .package = package(),
                                                    .version = version(),
                                                    .at = utf8(appimage().empty() ? root() : appimage()),
                                                    .name = "layton-recomp",
                                                    .keep = "",
                                                    .has = "",
                                                    .log = [](const std::string &line) { LOG("update: %s\n", line.c_str()); }});
    return u;
}
}  // namespace

std::vector<std::string> script(const std::string &name, const std::vector<std::string> &args) {
    std::vector<std::string> words{utf8(root() / "setup" / kPython), "-Es", "-Xutf8", utf8(root() / "setup/src/tools" / name)};
    if (version().empty()) {  // in a source tree: the system's Python and compiler
        words = {"python3", RECOMP_SOURCE_DIR "/tools/" + name};
        if (name == "prepare.py") words.insert(words.end(), {"--program", platform::exe_path(), "--cc", "clang"});
    }
    words.insert(words.end(), args.begin(), args.end());
    return words;
}

std::string source_file(const std::string &name) {
    return version().empty() ? RECOMP_SOURCE_DIR "/" + name : utf8(root() / "setup/src" / name);
}

std::string manifest_file() {
    std::error_code ec;
    const fs::path packaged = root() / "recomplauncher.json";
    return fs::exists(packaged, ec) ? utf8(packaged) : RECOMP_SOURCE_DIR "/packaging/recomplauncher.json";
}

std::string version() {
    static const std::string v = [] {
        std::string s;
        std::ifstream(root() / "setup/VERSION") >> s;
        return s;
    }();
    return v;
}

bool packaged() { return !version().empty() && !getenv("RECOMPLAUNCHER"); }

rmenu::UpdateState state() { return packaged() ? updater().Now() : rmenu::UpdateState{}; }

void start() {
    if (packaged() && g_settings.check_updates) updater().Look();
}

void download() { updater().Download(); }

void install() {
    if (state().step != Step::Ready) return;
    const std::string program = appimage().empty() ? platform::exe_path() : utf8(appimage());  // (before it moves)
    save_backup_now(" before update");
    if (updater().Install()) frontend_restart(program);
}

void tick() {
    static const bool take = getenv("RECOMP_UPDATE") != nullptr;
    if (!take) return;
    const Step step = state().step;
    if (step == Step::Available) download();
    if (step == Step::Ready) install();
}

}  // namespace update
