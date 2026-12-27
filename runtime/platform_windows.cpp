// runtime/platform.h and runtime/hostfile.h on Windows. Paths are UTF-8 everywhere: the program's manifest
// (packaging/windows.manifest) makes it the process's code page.
#include "platform.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <timeapi.h>
#include <tlhelp32.h>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hostfile.h"
#include "uiview.h"

static std::wstring wide(const std::string &s) {
    std::wstring w((size_t)MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

static std::string narrow(const wchar_t *w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n - 1 : 0), 0);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

static std::string last_error() {
    const DWORD code = GetLastError();
    wchar_t text[512] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, text, 512, nullptr);
    std::string s = narrow(text);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s + " (" + std::to_string(code) + ")";
}

namespace platform {
namespace {
constexpr size_t kGuestSize = (1ull << 32) + 0x10000;
constexpr size_t kGuestUsed = 0x20000000;  // everything the guest maps is below (rt.h, mem::)
constexpr size_t kPiece = 0x10000;
uint8_t *guest;

// The rest of the address space is only reserved, so it does not count against the PC's memory. A stray access there
// (a null pointer plus a large offset) reads zeros on the other systems: its piece is made real, and it goes on.
LONG CALLBACK touch_guest(EXCEPTION_POINTERS *e) {
    const EXCEPTION_RECORD &r = *e->ExceptionRecord;
    if (r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r.NumberParameters < 2 || !guest) return EXCEPTION_CONTINUE_SEARCH;
    const uint8_t *at = (const uint8_t *)r.ExceptionInformation[1];
    if (at < guest || at >= guest + kGuestSize) return EXCEPTION_CONTINUE_SEARCH;
    void *piece = guest + (size_t)(at - guest) / kPiece * kPiece;
    return VirtualAlloc(piece, kPiece, MEM_COMMIT, PAGE_READWRITE) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

bool has_output(DWORD which) {
    const HANDLE h = GetStdHandle(which);
    return h && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
}
}  // namespace

void init() {
    SDL_SetMainReady();
    timeBeginPeriod(1);  // waits of 1 ms, not of 15.6
    // a windowed program has no console: when it was started from one, its messages go there
    if (!has_output(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
    }
}

uint8_t *reserve_guest_memory() {
    guest = (uint8_t *)VirtualAlloc(nullptr, kGuestSize, MEM_RESERVE, PAGE_READWRITE);
    if (!guest || !VirtualAlloc(guest, kGuestUsed, MEM_COMMIT, PAGE_READWRITE)) return nullptr;
    AddVectoredExceptionHandler(1, touch_guest);
    return guest;
}

void *load_library(const std::string &path, std::string *error) {
    const HMODULE h = LoadLibraryExW(wide(path).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) *error = last_error();
    return (void *)h;
}

const void *library_symbol(void *library, const char *name) {
    return (const void *)GetProcAddress((HMODULE)library, name);
}

std::string symbol_at(const void *, const void **) { return ""; }

uint64_t start_thread(void *(*run)(void *), void *arg, size_t stack) {
    struct Start {
        void *(*run)(void *);
        void *arg;
    };
    // (the stack is only reserved: by default Windows would charge all of it to each thread)
    const HANDLE h = CreateThread(
        nullptr, stack,
        [](void *p) -> DWORD {
            const Start s = *(Start *)p;
            delete (Start *)p;
            s.run(s.arg);
            return 0;
        },
        new Start{run, arg}, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h) return 0;
    const uint64_t id = GetThreadId(h);
    CloseHandle(h);
    return id;
}

void end_thread() { ExitThread(0); }

void rest_briefly() { SwitchToThread(); }

// one argument as CommandLineToArgvW and the C runtime read it back
static std::wstring quoted(const std::string &arg) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : wide(arg)) {
        if (c == L'"') out.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        out += c;
    }
    return out.append(slashes, L'\\') + L"\"";
}

// Every thread of this process but the calling one stops for good.
static void stop_other_threads() {
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (all == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 t{};
    t.dwSize = sizeof t;
    for (BOOL more = Thread32First(all, &t); more; more = Thread32Next(all, &t)) {
        if (t.th32OwnerProcessID != GetCurrentProcessId() || t.th32ThreadID == GetCurrentThreadId()) continue;
        if (const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, t.th32ThreadID)) SuspendThread(thread), CloseHandle(thread);
    }
    CloseHandle(all);
}

// Windows cannot replace a process: this one waits, and ends with the other's code. Its threads are stopped: a game's went on
// playing out of sight, with a whole core, for as long as the other one was open.
std::string become(const std::string &program, char *const *argv) {
    std::wstring line;
    for (; *argv; argv++) line += (line.empty() ? L"" : L" ") + quoted(*argv);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    for (const HANDLE h : {si.hStdInput, si.hStdOutput, si.hStdError})
        if (h) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    PROCESS_INFORMATION pi;
    const DWORD window = GetConsoleWindow() ? 0 : CREATE_NO_WINDOW;
    // whoever ends this process ends the other too, and what it started
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    if (!CreateProcessW(wide(program).c_str(), line.data(), nullptr, nullptr, TRUE, window | CREATE_SUSPENDED, nullptr, nullptr,
                        &si, &pi))
        return last_error();
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    stop_other_threads();  // (from here on, nothing that takes a lock: one of them may have it)
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    TerminateProcess(GetCurrentProcess(), code);
    std::abort();
}

std::tm local_time(time_t t) {
    std::tm out{};
    localtime_s(&out, &t);
    return out;
}

int64_t local_seconds(time_t t) {
    std::tm lt = local_time(t);
    return _mkgmtime(&lt);
}

std::string exe_path() {
    wchar_t path[4096];
    const DWORD n = GetModuleFileNameW(nullptr, path, 4096);
    return n && n < 4096 ? narrow(path) : "";
}

std::string app_data_dir() {
    if (const char *d = getenv("RECOMPLAUNCHER_DATA"); d && *d) return d;
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    return (local && *local ? narrow(local) : std::string(".")) + "\\layton-recomp";
}

void open_folder(const std::string &path) {
    ShellExecuteW(nullptr, L"open", wide(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void set_thread_interactive() { SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH); }

void set_thread_name(const char *name) { SetThreadDescription(GetCurrentThread(), wide(name).c_str()); }

std::string thread_cpu_report(double) { return ""; }
bool is_current_thread(uint64_t handle) { return handle == GetCurrentThreadId(); }
int sample_thread_pcs(uint64_t, uint64_t *, int) { return 0; }
uint64_t fault_pc(void *) { return 0; }
bool can_single_step() { return false; }
void set_single_step(void *, bool) {}

}  // namespace platform

namespace hostfile {
int open(const char *path, int flags, int) {
    const bool write = flags & (O_WRONLY | O_RDWR);
    const HANDLE h = CreateFileW(wide(path).c_str(), GENERIC_READ | (write ? GENERIC_WRITE : 0),
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 flags & O_CREAT ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return -1;
    return _open_osfhandle((intptr_t)h, (write ? _O_RDWR : _O_RDONLY) | _O_BINARY);
}

static OVERLAPPED offset(int64_t at) {
    OVERLAPPED o{};
    o.Offset = (DWORD)at;
    o.OffsetHigh = (DWORD)(at >> 32);
    return o;
}

int64_t pread(int fd, void *to, size_t n, int64_t at) {
    OVERLAPPED o = offset(at);
    DWORD done = 0;
    if (ReadFile((HANDLE)_get_osfhandle(fd), to, (DWORD)n, &done, &o)) return done;
    return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
}

int64_t pwrite(int fd, const void *from, size_t n, int64_t at) {
    OVERLAPPED o = offset(at);
    DWORD done = 0;
    return WriteFile((HANDLE)_get_osfhandle(fd), from, (DWORD)n, &done, &o) ? (int64_t)done : -1;
}
}  // namespace hostfile

// RECOMP_WATCH is made of signals (runtime/watch.cpp)
void watch_arm(uint32_t, uint32_t) {}
void watch_init() {}
void watch_poll() {}
void watch_report() {}

// (iOS only)
namespace uiview {
bool keep_filling(SDL_Renderer *) { return false; }
}  // namespace uiview
