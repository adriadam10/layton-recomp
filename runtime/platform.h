// What differs between the host systems, behind one interface: runtime/platform_posix.cpp (Linux and other POSIX systems)
// and runtime/platform_windows.cpp. New system-specific code goes here, not into the portable files. Files opened by
// descriptor: runtime/hostfile.h. Only POSIX has watch.cpp (RECOMP_WATCH, a debugging aid made of signals).
#pragma once
#if defined(__has_include)
#if __has_include(<TargetConditionals.h>)
#include <TargetConditionals.h>
#endif
#endif
#ifndef TARGET_OS_IOS
#define TARGET_OS_IOS 0
#endif
#ifndef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 0
#endif
#ifndef TARGET_OS_OSX
#define TARGET_OS_OSX 0
#endif

#include <cstdint>
#include <ctime>
#include <string>

namespace platform {
// before anything else in main()
void init();
// the guest's 4 GiB address space, zeroed as it is touched, plus a guard so unaligned accesses at its top stay mapped
// (null: there is no room for it)
uint8_t *reserve_guest_memory();
// code loaded at run time: a library (null, and why, if it cannot be loaded) and a symbol of it (null: none)
void *load_library(const std::string &path, std::string *error);
const void *library_symbol(void *library, const char *name);
// the name of the function holding a host address, and where it starts ("" if unknown)
std::string symbol_at(const void *pc, const void **start = nullptr);
// a detached thread with that much stack (0: it could not be made; else its handle, for sampling), and its end from
// however deep, without going back through its callers
uint64_t start_thread(void *(*run)(void *), void *arg, size_t stack);
[[noreturn]] void end_thread();
// gives the core away for some 30 us
void rest_briefly();
// another program in this one's place, with its arguments (argv[0] too): it returns only if that failed, with why
std::string become(const std::string &program, char *const *argv);
// a time as the local clock shows it, and as seconds since 1970 by that clock
std::tm local_time(time_t t);
int64_t local_seconds(time_t t);
// the running executable's path ("" if unknown)
std::string exe_path();
// where everything a player's game writes goes: $RECOMPLAUNCHER_DATA, else $XDG_DATA_HOME/layton-recomp, by default
// ~/.local/share/layton-recomp; on Windows, %LOCALAPPDATA%\layton-recomp (tools/prepare.py has the same rule)
std::string app_data_dir();
// shows a folder in the system's file manager
void open_folder(const std::string &path);
// the calling thread serves the player directly (GPU commands, input, audio): scheduled ahead of others
void set_thread_interactive();
// names the calling thread for debuggers, profilers and top (at most 15 characters are kept)
void set_thread_name(const char *name);
// CPU time each named thread used since the last call, in ms per second of span_s, busiest first ("gx 312,
// guest-00100000 508, ..."; threads sharing a name are added up, idle ones left out; "" where not supported)
std::string thread_cpu_report(double span_s);
// Sampling another thread's stack (thread dumps show the guest functions a thread is in), by start_thread()'s handle:
// whether it is the calling one, and the return addresses on its stack, innermost first (pc first)
bool is_current_thread(uint64_t handle);
int sample_thread_pcs(uint64_t handle, uint64_t *pcs, int max);
// the program counter of a signal's ucontext_t (SIGSEGV handlers)
uint64_t fault_pc(void *ucontext);
// single-stepping the interrupted thread from a signal handler (the trap flag: SIGTRAP after one instruction), where
// the host has it (RECOMP_WATCH's exact write log)
bool can_single_step();
void set_single_step(void *ucontext, bool on);
}  // namespace platform
