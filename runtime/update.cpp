// The update (update.h). How the files are swapped, once tools/update.py has ended:
//   AppImage  the new one is renamed over $APPIMAGE: the running one keeps its own file.
//   folder    (.tar.xz, .zip) each top entry of the new package takes the place of the one there, which goes to
//             update/old: Windows lets a running program be renamed, not removed. If one fails, all go back.
// The new program then finds a game built by another version, and builds it again (rebuild) before playing.
#include "update.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#include "menu.h"
#include "platform.h"
#include "rt.h"
#include "settings.h"
#include "text.h"

namespace fs = std::filesystem;

namespace update {
namespace {
#ifdef _WIN32
constexpr const char *kPython = "python/python.exe";
#else
constexpr const char *kPython = "python/bin/python3";
#endif

std::mutex m;
State st;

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

// where the download goes: beside what it replaces, so that a rename is enough
fs::path place() { return appimage().empty() ? root() / "update" : appimage().parent_path() / ".layton-recomp-update"; }

const char *kind() {
#ifdef _WIN32
    return "zip";
#else
    return appimage().empty() ? "tar.xz" : "AppImage";
#endif
}

void fail(const std::string &why) {
    LOG("update: %s\n", why.c_str());
    std::lock_guard lk(m);
    st.step = FAILED, st.error = why;
}

void look() {
    std::error_code ec;
    fs::remove_all(place(), ec);  // what the last update left
    std::string tag;
    run_script("update.py", {"check", version()}, [&](const std::string &line) {
        LOG("update: %s\n", line.c_str());  // (no network is no news for the player: only the log says so)
        if (line.starts_with("update ")) tag = line.substr(7, line.find(' ', 7) - 7);
        return true;
    });
    if (tag.empty()) return;
    fs::create_directories(place(), ec);
    std::ofstream probe(place() / "probe");
    const bool writable = probe.good();
    probe.close();
    fs::remove_all(place(), ec);
    std::lock_guard lk(m);
    st.tag = tag, st.installable = writable, st.step = AVAILABLE;
}

// the new package's entries in the place of the old ones; "" or why not, with everything as it was
std::string swap_folder(const fs::path &from) {
    const fs::path old = place() / "old";
    std::error_code ec;
    fs::create_directories(old, ec);
    std::vector<fs::path> names, out, in;
    for (const auto &e : fs::directory_iterator(from, ec)) names.push_back(e.path().filename());
    if (ec || names.empty()) return "the new package cannot be read";
    for (const auto &name : names) {
        if (fs::exists(fs::symlink_status(root() / name, ec))) {
            fs::rename(root() / name, old / name, ec);
            if (!ec) out.push_back(name);
        } else ec.clear();
        if (!ec) {
            fs::rename(from / name, root() / name, ec);
            if (!ec) in.push_back(name);
        }
        if (!ec) continue;
        const std::string why = utf8(name) + ": " + ec.message();
        for (const auto &n : in) fs::rename(root() / n, from / n, ec);
        for (const auto &n : out) fs::rename(old / n, root() / n, ec);
        return why;
    }
    return "";
}
}  // namespace

std::string setup_folder() { return utf8(root() / "setup"); }

std::string version() {
    static const std::string v = [] {
        std::string s;
        std::ifstream(root() / "setup/VERSION") >> s;
        return s;
    }();
    return v;
}

bool packaged() { return !version().empty() && !getenv("RECOMPLAUNCHER"); }

State state() {
    std::lock_guard lk(m);
    return st;
}

bool run_script(const std::string &script, const std::vector<std::string> &args, const std::function<bool(const std::string &)> &line,
                const std::function<bool()> &idle) {
    std::vector<std::string> words{utf8(root() / "setup" / kPython), "-Es", "-Xutf8", utf8(root() / "setup/src/tools" / script)};
    words.insert(words.end(), args.begin(), args.end());
    std::vector<const char *> argv;
    for (const auto &w : words) argv.push_back(w.c_str());
    argv.push_back(nullptr);
    SDL_Process *p = SDL_CreateProcess(argv.data(), true);
    if (!p) {
        line(std::string("error ") + SDL_GetError());
        return false;
    }
    SDL_IOStream *out = SDL_GetProcessOutput(p);
    std::string pending;
    char buf[1024];
    bool wanted = true;
    while (wanted) {
        const size_t n = SDL_ReadIO(out, buf, sizeof buf);
        pending.append(buf, n);
        for (size_t end; wanted && (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
            std::string l = pending.substr(0, end);
            if (l.ends_with('\r')) l.pop_back();
            wanted = line(l);
        }
        if (!n && SDL_GetIOStatus(out) != SDL_IO_STATUS_NOT_READY) break;
        if (wanted && idle) wanted = idle();
        if (!n) SDL_Delay(16);
    }
    if (!wanted) SDL_KillProcess(p, true);
    int code = -1;
    SDL_WaitProcess(p, true, &code);
    SDL_DestroyProcess(p);
    return wanted && code == 0;
}

void start() {
    if (packaged() && g_settings.check_updates) std::thread(look).detach();
}

void download() {
    std::string tag;
    {
        std::lock_guard lk(m);
        if (st.tag.empty() || !st.installable || st.step == DOWNLOADING) return;
        st.step = DOWNLOADING, st.progress = 0, tag = st.tag;
    }
    std::thread([tag] {
        std::string ready, why = "the download stopped";
        run_script("update.py", {"fetch", tag, kind(), utf8(place() / "new")}, [&](const std::string &line) {
            if (line.starts_with("progress ")) {
                std::lock_guard lk(m);
                st.progress = strtof(line.c_str() + 9, nullptr);
            } else if (line.starts_with("ready ")) ready = line.substr(6);
            else if (line.starts_with("error ")) why = line.substr(6);
            else LOG("update: %s\n", line.c_str());
            return true;
        });
        if (ready.empty()) return fail(why);
        LOG("update: %s is ready in %s\n", tag.c_str(), ready.c_str());
        std::lock_guard lk(m);
        st.step = READY, st.error = ready;  // (its path, until it is installed)
    }).detach();
}

void install() {
    const State s = state();
    if (s.step != READY) return;
    const std::string program = appimage().empty() ? platform::exe_path() : utf8(appimage());  // (before it moves)
    save_backup_now(" before update");
    std::string why;
    if (appimage().empty()) {
        why = swap_folder(utf8(s.error));
    } else {
        std::error_code ec;
        fs::rename(utf8(s.error), appimage(), ec);
        if (ec) why = ec.message();
    }
    if (!why.empty()) return fail(why);
    LOG("update: %s is in place\n", s.tag.c_str());
    frontend_restart(program);
}

void tick() {
    static const bool take = getenv("RECOMP_UPDATE") != nullptr;
    if (!take) return;
    const State s = state();
    if (s.step == AVAILABLE) download();
    if (s.step == READY) install();
}

void rebuild(const std::string &data) {
    if (!SDL_Init(SDL_INIT_VIDEO)) FATAL("SDL_Init: %s\n", SDL_GetError());
    SDL_Window *w = nullptr;
    SDL_Renderer *r = nullptr;
    if (!SDL_CreateWindowAndRenderer("layton-recomp", 640, 200, SDL_WINDOW_HIGH_PIXEL_DENSITY, &w, &r))
        FATAL("SDL_CreateWindowAndRenderer: %s\n", SDL_GetError());
    LOG("update: building the game again for version %s\n", version().c_str());
    float done = 0;
    bool closed = false;
    std::string last;
    const auto write = [&](const std::string &s, float px, float y, bool bold) {
        const text::Texture t = text::render(r, s, px, {235, 236, 240, 255}, bold);
        if (!t.tex) return;
        int ow = 0;
        SDL_GetCurrentRenderOutputSize(r, &ow, nullptr);
        const SDL_FRect at{std::floor((ow - t.w) / 2.0f), y, (float)t.w, (float)t.h};
        SDL_RenderTexture(r, t.tex, nullptr, &at);
        SDL_DestroyTexture(t.tex);
    };
    const bool ok = run_script(
        "prepare.py", {"--data", data},
        [&](const std::string &line) {
            if (line.starts_with("progress ")) done = std::clamp(strtof(line.c_str() + 9, nullptr), 0.0f, 1.0f);
            else if (!line.empty()) last += line + "\n";
            return true;
        },
        [&] {
            for (SDL_Event ev; SDL_PollEvent(&ev);) closed |= ev.type == SDL_EVENT_QUIT;
            const float k = SDL_GetWindowPixelDensity(w);
            SDL_SetRenderDrawColor(r, 20, 22, 30, 255);
            SDL_RenderClear(r);
            write("Getting the game ready for version " + version(), 20 * k, 38 * k, true);
            write("A few minutes, only after an update. Your saves stay as they are.", 14 * k, 74 * k, false);
            const SDL_FRect whole{40 * k, 124 * k, 560 * k, 14 * k}, part{40 * k, 124 * k, 560 * k * done, 14 * k};
            SDL_SetRenderDrawColor(r, 58, 62, 76, 255);
            SDL_RenderFillRect(r, &whole);
            SDL_SetRenderDrawColor(r, 255, 205, 64, 255);
            SDL_RenderFillRect(r, &part);
            write(std::to_string((int)(done * 100)) + "%", 14 * k, 150 * k, false);
            SDL_RenderPresent(r);
            return !closed;
        });
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(w);
    if (closed) rt_exit(0);  // (the next start begins it again)
    if (!ok) FATAL("%s\n", last.empty() ? "The game could not be built." : last.c_str());
}
}  // namespace update
