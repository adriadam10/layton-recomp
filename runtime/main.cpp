// Entry point: loads the game files, boots the HLE kernel and runs the host frontend.
//
//   layton-recomp [--data DIR] [--play]     the launcher, which sets the game up in DIR and plays it (launcher.cpp);
//                                           --play, or under RecompLauncher: straight into the game if it is set up
//   layton-recomp --prepare [ARGS]          build the game from the player's copy (tools/prepare.py, in the package)
//   layton-recomp --compile-shaders DIR     each .vert in DIR to SPIR-V, .spv (tools/shaders.py)
//   layton-recomp GAMEDIR                   development: an extracted game, the layton.so beside the program, ./save
//
// DIR holds everything the game writes: --data, else $RECOMPLAUNCHER_DATA, else platform::app_data_dir().
#include <SDL3/SDL.h>

#include <filesystem>
#include <fstream>
#include <shaderc/shaderc.hpp>

#include "frontend.h"
#include "gfx/draw.h"
#include "kernel.h"
#include "launcher.h"
#include "loader.h"
#include "platform.h"
#include "service.h"
#include "settings.h"
#include "update.h"

namespace fs = std::filesystem;

std::string g_save_base = "save";
std::string g_mods_dir;
char **g_argv;  // for restarting the game from the menu
bool g_player;
static std::string g_log = "log.txt";

template <class T>
static const T *symbol(void *h, const char *name, bool needed = true) {
    const auto p = (const T *)platform::library_symbol(h, name);
    if (!p && needed) FATAL("the game's code has no %s: prepare the game again\n", name);
    return p;
}

// the game's translated code and vertex programs
static void load_code(const std::string &lib) {
    std::string error;
    void *h = platform::load_library(lib, &error);
    if (!h) FATAL("cannot load the game's code: %s\n", error.c_str());
    set_game_code(symbol<GuestEntry>(h, "guest_entries"), *symbol<u32>(h, "guest_entry_count"));
    set_game_shaders(symbol<GuestShader>(h, "guest_shaders"), *symbol<u32>(h, "guest_shader_count"));
    if (const auto n = symbol<u32>(h, "guest_class_count", false))
        set_game_classes(symbol<GuestClass>(h, "guest_classes"), *n);
}

static int compile_shaders(const std::string &dir) {
    shaderc::Compiler compiler;
    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);
    for (const auto &e : fs::directory_iterator(dir)) {
        if (e.path().extension() != ".vert") continue;
        std::ifstream f(e.path());
        const std::string glsl((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const auto spirv = compiler.CompileGlslToSpv(glsl, shaderc_vertex_shader, e.path().string().c_str(), options);
        if (spirv.GetCompilationStatus() != shaderc_compilation_status_success) {
            fprintf(stderr, "%s\n", spirv.GetErrorMessage().c_str());
            return 1;
        }
        std::ofstream out(fs::path(e.path()).replace_extension(".spv"), std::ios::binary);
        out.write((const char *)spirv.cbegin(), (spirv.cend() - spirv.cbegin()) * 4);
        if (!out.flush()) return 1;
    }
    return 0;
}

#ifdef _WIN32
#define CODE_MODULE "layton.dll"
#define PYTHON "python/python.exe"
#else
#define CODE_MODULE "layton.so"
#define PYTHON "python/bin/python3"
#endif

// The package's own Python runs the preparer: setup/python and setup/src/tools/prepare.py, in the package's folder. The
// program is there on Windows, and in its usr/bin on Linux.
static int prepare(const fs::path &exe, char **args) {
    fs::path setup = exe.parent_path() / "setup";
    if (!fs::exists(setup)) setup = exe.parent_path().parent_path().parent_path() / "setup";
    const std::string python = (setup / PYTHON).string(), script = (setup / "src/tools/prepare.py").string();
    std::vector<char *> v{(char *)python.c_str(), (char *)"-Es", (char *)"-Xutf8", (char *)script.c_str()};
    while (*args) v.push_back(*args++);
    v.push_back(nullptr);
    const std::string why = platform::become(python, v.data());
    fprintf(stderr, "%s: %s (in a source tree, run tools/prepare.py itself)\n", python.c_str(), why.c_str());
    return 1;
}

// A player does not see stderr: a fatal error is shown in a dialog that says where the log is.
static void fatal_dialog(const char *msg) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "layton-recomp", (std::string(msg) + "\nLog: " + g_log).c_str(), nullptr);
}

int main(int argc, char **argv) {
    platform::init();
    g_argv = argv;
    const fs::path exe = platform::exe_path();
    std::string dir, data;
    bool straight = getenv("RECOMPLAUNCHER") || getenv("RECOMP_UPDATE");
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--prepare") return prepare(exe, argv + i + 1);
        if (a == "--compile-shaders" && i + 1 < argc) return compile_shaders(argv[i + 1]);
        if (a == "--data" && i + 1 < argc) data = argv[++i];
        else if (a == "--play") straight = true;
        else if (a == "-v") g_verbose = 1;
        else if (a == "-vv") g_verbose = 2;
        else dir = a;
    }
    std::string code = (exe.parent_path() / CODE_MODULE).string();
    if ((g_player = dir.empty())) {
        if (data.empty()) data = platform::app_data_dir();
        dir = data + "/game";
        code = data + "/" CODE_MODULE;
        g_save_base = data + "/user";
        g_mods_dir = data + "/mods";
        fs::create_directories(g_mods_dir);
        g_log = data + "/logs/layton.log";
        g_fatal_hook = fatal_dialog;
        fs::create_directories(data + "/logs");
        rt_log_open(g_log);
    }
    if (const char *v = getenv("RECOMP_VERBOSE")) g_verbose = atoi(v);
    if (const char *v = getenv("RECOMP_MODS")) g_mods_dir = v;
    if (g_player) {
        find_title(dir);
        settings_load();
        update::start();
        if (!straight || !launcher::ready(data)) launcher::run(data, straight);
    }
    load_code(code);
    mem::init();
    load_game(dir);
    fs::create_directories(kernel::save_root());
    fs::create_directories(fs::path(kernel::settings_file()).parent_path());
    if (!g_player) rt_log_open(g_log = kernel::save_root() + "/log.txt");
    settings_load();
    save_auto_backup();
    kernel::init_services();
    frontend_init();
    save_forgive_unsaved();  // (after the backup, with the profile loaded, before the game reads its save)
    gfx::capture_init();
    kernel::BootInfo bi{g_game.text_addr, g_game.stack_size, g_game.priority, g_game.program_id};
    kernel::start(bi);
    frontend_run();
    return 0;
}
