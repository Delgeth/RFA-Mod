// rfa_loader.dll: injected into the game by RFAModLauncher before any game code runs.
// Loads every DLL in the mods folder (alphabetically) and calls its RFAMod_Init export.
// Also writes a crash report (log lines + logs\crash-*.dmp) if the game crashes, lets files in
// overrides\ replace files inside the game's archives, and gives the game's menu scripts access
// to rfa_mods.ini. Hosts the mods' in-game menus, drawn with Dear ImGui (menus.cpp).
#define RFA_MOD_NAME "loader"
#include "rfa_mod.h"
#include "rfa_game.h"
#include "menus.h"
#include <DbgHelp.h>
#include <algorithm>
#include <cstddef>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <vector>

#pragma comment(linker, "/EXPORT:RFALoader_Init=_RFALoader_Init@4")

namespace {

// Catches crashes in a mod's init so they end up in the log instead of a silent exit.
bool CallModInit(void(__cdecl* init)()) {
    __try {
        init();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------------------------------------
// The log, written off the game's threads
//
// Every mod's lines (rfa_mod.h's rfa::Log hands them to RFALoader_Log) are queued, in order, and a
// thread of the loader's own writes them to logs\rfa_mods.log every 20 ms, so no game thread waits on
// the disk. On a busy hard drive a write held the game's frame for seconds (the user's 18:53 run,
// 2026-11-15). A crash writes what is queued at once, and every line after it goes straight to the
// file (the process may end before the writer runs again). At exit, what is queued is written as the
// game calls ExitProcess (see WriteLogAsGameExits), and what is left at the loader's unloading.
constexpr DWORD kLogWriteEveryMs = 20;
CRITICAL_SECTION g_logQueueLock;  // the queue
CRITICAL_SECTION g_logWriteLock;  // the file: one batch at a time, in order
std::string g_logQueue;
HANDLE g_logFile = INVALID_HANDLE_VALUE;
volatile LONG g_logDirect = 0;   // set by a crash: lines are written at once from then on
volatile LONG g_logExiting = 0;  // set as the game exits: lines are written at once, without the locks
INIT_ONCE g_logOnce = INIT_ONCE_STATIC_INIT;

void WriteLogText(const std::string& text) {
    DWORD written;
    if (g_logFile != INVALID_HANDLE_VALUE && !text.empty())
        WriteFile(g_logFile, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

// Writes what is queued (the write lock keeps a batch still being written ahead of the next).
void FlushLogQueue() {
    EnterCriticalSection(&g_logWriteLock);
    std::string text;
    EnterCriticalSection(&g_logQueueLock);
    text.swap(g_logQueue);
    LeaveCriticalSection(&g_logQueueLock);
    WriteLogText(text);
    LeaveCriticalSection(&g_logWriteLock);
}

DWORD WINAPI LogWriter(void*) {
    for (;;) {
        Sleep(kLogWriteEveryMs);
        FlushLogQueue();
    }
}

BOOL CALLBACK StartLog(PINIT_ONCE, PVOID, PVOID*) {
    InitializeCriticalSection(&g_logQueueLock);
    InitializeCriticalSection(&g_logWriteLock);
    CreateDirectoryW((rfa::RootDir() + L"\\logs").c_str(), nullptr);
    g_logFile = CreateFileW(rfa::LogPath().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (HANDLE thread = CreateThread(nullptr, 0, LogWriter, nullptr, 0, nullptr)) CloseHandle(thread);
    else InterlockedExchange(&g_logDirect, 1);  // no writer: every line written at once, as before
    return TRUE;
}

// A crash: the queue written now, and every line after it straight to the file.
void LogDirectFromNow() {
    InitOnceExecuteOnce(&g_logOnce, StartLog, nullptr, nullptr);
    InterlockedExchange(&g_logDirect, 1);
    if (!g_logExiting) FlushLogQueue();  // once the game exits, the queue is written already and the locks aren't used
}

// The game exits by ExitProcess (its _exit). Windows then ends every other thread and unloads the DLLs, the mods
// before the loader, so a mod that failed as it unloaded ended the game before the loader's DllMain wrote what was
// queued: a fail-fast (0xC0000409) skips the crash report too, and the log lost its last lines (the 2026-11-19 runs
// stopped at the game's scheduler_shutdown, a quarter of a second before its exit). So the queue is written here,
// while the other threads still run, and every line after it straight to the file. Those lines are written without
// the locks: a thread Windows ends next could be holding one (the writer, in the middle of a batch), and waiting for
// a lock whose owner has ended would hang the exit.
decltype(&ExitProcess) o_ExitProcess = ExitProcess;

void WINAPI WriteLogAsGameExits(UINT code) {
    InitOnceExecuteOnce(&g_logOnce, StartLog, nullptr, nullptr);
    InterlockedExchange(&g_logExiting, 1);
    FlushLogQueue();
    rfa::Log("The game exits (code %u)", code);
    o_ExitProcess(code);
}

void InstallLogAtExit() {
    if (!rfa::HookImport(GetModuleHandleW(nullptr), "KERNEL32.dll", "ExitProcess", &WriteLogAsGameExits, &o_ExitProcess))
        rfa::Log("Could not hook the game's ExitProcess: if a mod fails as the game exits, the log may lose its last lines");
}

// The process is ending (DllMain): the other threads are gone, perhaps holding the locks, so what is
// left is written without them.
void WriteLogAtExit() {
    std::string text;
    text.swap(g_logQueue);
    WriteLogText(text);
}

// ---------------------------------------------------------------------------------------------
// Crash reports

using MiniDumpWriteDumpFn = decltype(&MiniDumpWriteDump);
MiniDumpWriteDumpFn g_writeDump;
LPTOP_LEVEL_EXCEPTION_FILTER g_gameFilter;  // the game's own handler, still called after ours
decltype(&SetUnhandledExceptionFilter) o_SetUnhandledExceptionFilter = SetUnhandledExceptionFilter;

struct CrashJob {
    EXCEPTION_POINTERS* exception;
    DWORD threadId;
    const wchar_t* dumpSuffix;  // added to the dump's name: L"" for a crash, L"-first" for a first-chance fault
};

// "module+offset" for an address, e.g. "amdxx32.dll+00DEA307".
void DescribeAddress(DWORD address, char* out, size_t size) {
    HMODULE module = nullptr;
    char path[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(address), &module) &&
        GetModuleFileNameA(module, path, MAX_PATH)) {
        const char* name = strrchr(path, '\\');
        snprintf(out, size, "%s+%08lX", name ? name + 1 : path, address - reinterpret_cast<DWORD>(module));
    } else {
        snprintf(out, size, "%08lX", address);
    }
}

// True if `address` points into the code of a loaded exe or DLL. Such values on the stack are
// mostly return addresses, so they show which functions led to the crash (some may be stale).
bool LooksLikeReturnAddress(DWORD address) {
    MEMORY_BASIC_INFORMATION mbi;
    const DWORD exec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return address >= 0x10000 && VirtualQuery(reinterpret_cast<void*>(address), &mbi, sizeof(mbi)) &&
           mbi.Type == MEM_IMAGE && (mbi.Protect & exec);
}

// True if `size` bytes from `address` can be read (committed, readable, not a guard page).
bool Readable(DWORD address, size_t size) {
    MEMORY_BASIC_INFORMATION mbi;
    const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                           PAGE_EXECUTE_WRITECOPY;
    return address >= 0x10000 && VirtualQuery(reinterpret_cast<void*>(address), &mbi, sizeof(mbi)) &&
           mbi.State == MEM_COMMIT && (mbi.Protect & readable) && !(mbi.Protect & PAGE_GUARD) &&
           address + size <= reinterpret_cast<DWORD>(mbi.BaseAddress) + mbi.RegionSize;
}

// The call chain by the frame pointers, which the game's build keeps: [ebp] is the caller's ebp,
// [ebp + 4] the return address into the caller.
void LogFrames(const CONTEXT* ctx) {
    char where[MAX_PATH + 16];
    DWORD ebp = ctx->Ebp;
    for (int i = 0; i < 24 && Readable(ebp, 8); ++i) {
        const DWORD next = reinterpret_cast<const DWORD*>(ebp)[0], ret = reinterpret_cast<const DWORD*>(ebp)[1];
        if (!LooksLikeReturnAddress(ret)) break;
        DescribeAddress(ret, where, sizeof(where));
        rfa::Log("  frame %d: %s", i, where);
        if (next <= ebp) break;
        ebp = next;
    }
}

void LogCrash(const CrashJob& job) {
    const EXCEPTION_RECORD* rec = job.exception->ExceptionRecord;
    const CONTEXT* ctx = job.exception->ContextRecord;
    char where[MAX_PATH + 16];
    DescribeAddress(reinterpret_cast<DWORD>(rec->ExceptionAddress), where, sizeof(where));
    rfa::Log("CRASH: exception %08lX at %s (thread %lu)", rec->ExceptionCode, where, job.threadId);
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
        ULONG_PTR kind = rec->ExceptionInformation[0];
        rfa::Log("  while %s address %08lX", kind == 8 ? "executing" : kind == 1 ? "writing" : "reading",
                 static_cast<DWORD>(rec->ExceptionInformation[1]));
    }
    rfa::Log("  EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX", ctx->Eax,
             ctx->Ebx, ctx->Ecx, ctx->Edx, ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);
    LogFrames(ctx);

    // Probable callers: values on the stack that look like return addresses.
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(reinterpret_cast<void*>(ctx->Esp), &mbi, sizeof(mbi))) return;
    auto top = reinterpret_cast<const DWORD*>(ctx->Esp);
    auto end = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(mbi.BaseAddress) + mbi.RegionSize);
    int found = 0;
    for (const DWORD* p = top; p < end && p < top + 4096 && found < 30; ++p) {
        if (!LooksLikeReturnAddress(*p)) continue;
        DescribeAddress(*p, where, sizeof(where));
        rfa::Log("  stack+%04X: %s", static_cast<unsigned>((p - top) * 4), where);
        ++found;
    }
}

void WriteDump(const CrashJob& job) {
    if (!g_writeDump) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf_s(name, L"\\logs\\crash-%04d%02d%02d-%02d%02d%02d%s.dmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
               t.wSecond, job.dumpSuffix);
    const std::wstring path = rfa::RootDir() + name;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    MINIDUMP_EXCEPTION_INFORMATION info{job.threadId, job.exception, FALSE};
    auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo |
                                           MiniDumpWithUnloadedModules);
    BOOL ok = g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &info, nullptr, nullptr);
    CloseHandle(file);
    rfa::Log("  crash dump %s: %ls", ok ? "written" : "FAILED", path.c_str());
}

// Runs on a fresh thread: after a stack overflow the crashed thread has almost no stack left.
DWORD WINAPI WriteCrashReport(LPVOID param) {
    const auto& job = *static_cast<CrashJob*>(param);
    LogCrash(job);
    WriteDump(job);
    return 0;
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* exception) {
    static LONG reported = 0;
    LogDirectFromNow();
    if (InterlockedExchange(&reported, 1) == 0) {
        CrashJob job{exception, GetCurrentThreadId(), L""};
        if (HANDLE thread = CreateThread(nullptr, 0, WriteCrashReport, &job, 0, nullptr)) {
            WaitForSingleObject(thread, 30000);
            CloseHandle(thread);
        }
    }
    return g_gameFilter ? g_gameFilter(exception) : EXCEPTION_CONTINUE_SEARCH;
}

// Keeps our filter installed when the game sets its own; the game's still runs after ours.
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI Hk_SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter) {
    LPTOP_LEVEL_EXCEPTION_FILTER previous = g_gameFilter;
    g_gameFilter = filter;
    return previous;
}

// First-chance access violations can be handled by the code that caused them, so these are
// only noted (a few at most) in case the crash filter never gets to run. One in the game's own
// code is reported in full (what it touched, the registers, the call chain) and the first such
// gets a dump of its own (logs\crash-*-first.dmp): the game can catch a fault in its code and
// quit, and the crash that may follow while it exits no longer shows where the fault was.
LONG CALLBACK NoteAccessViolation(EXCEPTION_POINTERS* exception) {
    static LONG noted = 0, dumped = 0;
    const EXCEPTION_RECORD* rec = exception->ExceptionRecord;
    // A stack overflow (calls that never stop calling each other) can end the game without the crash
    // filter ever running: report it here, from a fresh thread, as this one has no stack left.
    static LONG overflowed = 0;
    if (rec->ExceptionCode == EXCEPTION_STACK_OVERFLOW && InterlockedExchange(&overflowed, 1) == 0) {
        InterlockedExchange(&g_logDirect, 1);  // the writing is done on the report's fresh thread (no stack here)
        static CrashJob job;
        job = CrashJob{exception, GetCurrentThreadId(), L"-overflow"};
        if (HANDLE thread = CreateThread(nullptr, 0, WriteCrashReport, &job, 0, nullptr)) {
            WaitForSingleObject(thread, 30000);
            CloseHandle(thread);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && InterlockedIncrement(&noted) <= 5) {
        char where[MAX_PATH + 16];
        DescribeAddress(reinterpret_cast<DWORD>(rec->ExceptionAddress), where, sizeof(where));
        rfa::Log("First-chance access violation at %s (may be handled)", where);
        HMODULE module = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCSTR>(rec->ExceptionAddress), &module) &&
            module == GetModuleHandleW(nullptr)) {
            if (rec->NumberParameters >= 2)
                rfa::Log("  while %s address %08lX", rec->ExceptionInformation[0] == 8 ? "executing"
                                                     : rec->ExceptionInformation[0] == 1 ? "writing" : "reading",
                         static_cast<DWORD>(rec->ExceptionInformation[1]));
            const CONTEXT* ctx = exception->ContextRecord;
            rfa::Log("  EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX", ctx->Eax,
                     ctx->Ebx, ctx->Ecx, ctx->Edx, ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);
            LogFrames(ctx);
            if (InterlockedExchange(&dumped, 1) == 0) {
                CrashJob job{exception, GetCurrentThreadId(), L"-first"};
                if (HANDLE thread = CreateThread(nullptr, 0, [](LPVOID param) -> DWORD {
                        WriteDump(*static_cast<CrashJob*>(param));
                        return 0;
                    }, &job, 0, nullptr)) {
                    WaitForSingleObject(thread, 30000);
                    CloseHandle(thread);
                }
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void InstallCrashReporter() {
    if (!rfa::IniInt(L"Loader", L"CrashReports", 1)) return;
    if (HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll"))
        g_writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump"));
    g_gameFilter = SetUnhandledExceptionFilter(CrashFilter);
    bool hooked = rfa::HookImport(GetModuleHandleW(nullptr), "KERNEL32.dll", "SetUnhandledExceptionFilter",
                                  &Hk_SetUnhandledExceptionFilter, &o_SetUnhandledExceptionFilter);
    AddVectoredExceptionHandler(0, NoteAccessViolation);
    rfa::Log("Crash reports on (dumps go to logs\\crash-*.dmp)%s", hooked ? "" : "; could not hook the game's own handler");
}

// ---------------------------------------------------------------------------------------------
// The large-address-aware copy (the launcher's LargeAddressAware=)

// Started from the launcher's copy of its exe, the game still asks where its own exe is: WinMain
// first makes that folder the current one (0xA455B0), the DLC search looks in its build folder
// (0x519B50), and the C runtime keeps it as the program's name. So its imports of
// GetModuleFileNameA/W answer, for the game's own module, with the installed exe in the game folder,
// as when it is started from there. Other modules are answered as Windows answers.
std::wstring g_installedExe;
using GetModuleFileNameWFn = DWORD(WINAPI*)(HMODULE, LPWSTR, DWORD);
using GetModuleFileNameAFn = DWORD(WINAPI*)(HMODULE, LPSTR, DWORD);
GetModuleFileNameWFn o_GetModuleFileNameW;
GetModuleFileNameAFn o_GetModuleFileNameA;

bool IsGameModule(HMODULE module) { return module == nullptr || module == GetModuleHandleW(nullptr); }

// Copies `text` into `out` as GetModuleFileName does: cut short to fit with ERROR_INSUFFICIENT_BUFFER
// and the buffer's size returned, else the length.
template <class Char>
DWORD AnswerPath(const std::basic_string<Char>& text, Char* out, DWORD size) {
    if (size == 0) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    const DWORD length = static_cast<DWORD>(text.size());
    const DWORD copied = length < size ? length : size - 1;
    std::copy(text.begin(), text.begin() + copied, out);
    out[copied] = 0;
    if (length >= size) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return size;
    }
    SetLastError(ERROR_SUCCESS);
    return length;
}

DWORD WINAPI Hk_GetModuleFileNameW(HMODULE module, LPWSTR out, DWORD size) {
    if (!IsGameModule(module)) return o_GetModuleFileNameW(module, out, size);
    return AnswerPath(g_installedExe, out, size);
}

DWORD WINAPI Hk_GetModuleFileNameA(HMODULE module, LPSTR out, DWORD size) {
    if (!IsGameModule(module)) return o_GetModuleFileNameA(module, out, size);
    const int bytes = WideCharToMultiByte(CP_ACP, 0, g_installedExe.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string narrow(bytes > 0 ? bytes - 1 : 0, '\0');
    if (bytes > 1) WideCharToMultiByte(CP_ACP, 0, g_installedExe.c_str(), -1, narrow.data(), bytes, nullptr, nullptr);
    return AnswerPath(narrow, out, size);
}

void InstallInstalledExePath() {
    wchar_t running[MAX_PATH];
    GetModuleFileNameW(nullptr, running, MAX_PATH);
    g_installedExe = rfa::game::InstalledExePath();
    if (_wcsicmp(g_installedExe.c_str(), running) != 0) {
        HMODULE game = GetModuleHandleW(nullptr);
        const bool wide = rfa::HookImport(game, "KERNEL32.dll", "GetModuleFileNameW", &Hk_GetModuleFileNameW, &o_GetModuleFileNameW);
        const bool narrow = rfa::HookImport(game, "KERNEL32.dll", "GetModuleFileNameA", &Hk_GetModuleFileNameA, &o_GetModuleFileNameA);
        rfa::Log("Started from the large-address-aware copy; the game is told its program is %ls%s", g_installedExe.c_str(),
                 wide && narrow ? "" : " (COULD NOT hook its GetModuleFileName: it may look for its files next to the copy)");
    }
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (GlobalMemoryStatusEx(&memory))
        rfa::Log("The game's address space: %llu MB (%s)", memory.ullTotalVirtual >> 20,
                 memory.ullTotalVirtual > (2ull << 30) ? "large address aware" : "the 2 GB of a 32-bit program not marked large address aware");
}

// ---------------------------------------------------------------------------------------------
// Lua: script overrides and settings access for the game's menu scripts

using rfa::game::lua_State;
using LoadBufferFn = int(__cdecl*)(lua_State*, const char*, size_t, const char*);
using RegisterFn = void(__cdecl*)(lua_State*);
LoadBufferFn g_loadBuffer;           // the game's luaL_loadbuffer
RegisterFn g_registerGameFunctions;  // the game's function that registers its C functions with Lua
std::vector<HMODULE> g_mods; // loaded mods, told when a setting changes from the game's menus

// File name a chunk was loaded from, or empty for chunks made from code strings.
std::string ScriptFileName(const char* chunkName) {
    if (!chunkName) return "";
    if (*chunkName == '@' || *chunkName == '=') ++chunkName;
    size_t len = strlen(chunkName);
    if (len == 0 || len > 120 || strpbrk(chunkName, "\r\n ()=")) return "";
    const char* base = (std::max)(strrchr(chunkName, '\\'), strrchr(chunkName, '/'));
    std::string name = base ? base + 1 : chunkName;
    if (name.size() < 4 || _stricmp(name.c_str() + name.size() - 4, ".lua") != 0) name += ".lua";
    return name;
}

bool ReadWholeFile(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    out.resize(GetFileSize(f, nullptr));
    DWORD read = 0;
    bool ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size();
    CloseHandle(f);
    return ok;
}

std::string Narrow(const std::wstring& text) {
    char out[MAX_PATH * 2];
    if (!WideCharToMultiByte(CP_ACP, 0, text.c_str(), -1, out, sizeof(out), nullptr, nullptr)) out[0] = '\0';
    return out;
}

// Like Narrow, but empty if some character has no equivalent in the game's (ANSI) file functions.
std::string NarrowExact(const std::wstring& text) {
    char out[MAX_PATH * 2];
    BOOL lossy = FALSE;
    if (!WideCharToMultiByte(CP_ACP, 0, text.c_str(), -1, out, sizeof(out), nullptr, &lossy) || lossy) return "";
    return out;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    return text;
}

// ---------------------------------------------------------------------------------------------
// Overrides: files in overrides\ that replace files inside the game's archives, which stay untouched.
//
// overrides\ mirrors the game folder. A folder named after an archive holds replacements for files
// inside that archive:
//   overrides\build\pc\cache\interface.vpp_pc\ui_options_gameplay.lua
// replaces ui_options_gameplay.lua from <game>\build\pc\cache\interface.vpp_pc. At startup the
// loader checks that each archive exists and really contains the file, and logs every override it
// will use.
//
// Lua scripts are swapped when the game compiles them (LoadBufferHook). Every other file is swapped
// when the game looks it up by name (FindFileHook): the loader hands back the replacement as a
// loose file on disk, which the game then reads like any other.
//
// The game asks for files by name, and some names are in several archives with different contents
// (a container in each multiplayer map, for example), of which the game uses the one in the archive
// it has loaded. An override only replaces the copy from its own archive: the loader notes the size
// of that copy at startup and swaps a lookup only when the game found a copy of that size. Archives
// with identical copies (every table is in both table.vpp_pc and misc.vpp_pc) share the override.
//
// A file outside any archive's folder that the game folder doesn't have is a new file, such as a
// new map's archive:
//   overrides\build\pc\cache\rfg01.vpp_pc
// When the game looks up a file and finds it nowhere, the loader hands it the new file at that
// path (build\pc\cache\rfg01.vpp_pc), or of that name, as a loose file. The game mounts archives
// this way too: before loading a level it asks whether build\pc\cache\<level>.vpp_pc exists
// (0x6CD1A0, through 0xC92010), then opens it with cf_open (0xC91470 → 0xC914E0), both through
// FindFile; the mount itself (0xCB5280 → 0xCB53C0) reads the archive from the file it was given.

struct NewFile {
    std::wstring path;       // full path of the file, in the overrides folder
    std::string ansiPath;    // the same, for the game's file functions
    std::string relative;    // its path inside overrides\ (and in the game folder), for the log
    LONG used = 0;
};
std::map<std::string, NewFile> g_newFiles;  // lower-case path in the game folder, and file name -> the file

struct Override {
    std::wstring path;       // full path of the replacement
    std::string ansiPath;    // the same path for the game's own file functions, which take ANSI text
    std::string relative;    // path inside overrides\, for the log
    DWORD archiveSize = 0;   // size of the file it replaces, in its archive
    LONG used = 0;           // set the first time the game reads it, so the log says so only once
    std::string level;       // an edit to a level's own archive (edits\build\pc\cache\<level>.vpp_pc\): its level,
                             // lower-case; used only while that level is the one loaded (g_activeLevel)
};
// (A deque: adding to it leaves the replacements already there where they are, so the file hooks can
// keep one they found while more are added: see RFALoader_RescanOverrides.)
std::map<std::string, std::deque<Override>> g_overrides;  // lower-case file name -> replacements
size_t g_overrideCount = 0;

// The game looks files up on several threads, and the editor can ask for overrides\ and edits\ to be
// looked through again while the game runs (RFALoader_RescanOverrides): the hooks hold this shared
// while they search g_overrides and g_newFiles (never while they call the game), a rescan alone
// while it adds to them. Nothing is ever taken out, so what a hook found stays good.
SRWLOCK g_filesLock = SRWLOCK_INIT;
struct SharedFiles {
    SharedFiles() { AcquireSRWLockShared(&g_filesLock); }
    ~SharedFiles() { ReleaseSRWLockShared(&g_filesLock); }
};
std::set<std::wstring> g_seenFiles;  // every file of overrides\ and edits\ looked at, so a rescan only looks at new ones

struct ArchiveFile {
    std::string name;
    DWORD size;
    DWORD compressedSize;
};

// The files inside a .vpp_pc archive (format version 6), with their sizes. Layout: a 2 KB header
// (file count and the size of each block at 0x154), then the directory (24 bytes per file, the
// size at +12) and then the names, each block starting on a 2 KB boundary.
bool ReadArchiveDirectory(const std::wstring& archive, std::vector<ArchiveFile>& files) {
    HANDLE f = CreateFileW(archive.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    struct Header {
        DWORD magic, version;
        BYTE unused[0x154 - 8];
        DWORD fileCount, archiveSize, directorySize, namesSize;
    } header{};
    struct Entry {
        DWORD nameOffset, zero, dataOffset, size, compressedSize, zero2;
    };
    DWORD read = 0;
    bool ok = ReadFile(f, &header, sizeof(header), &read, nullptr) && read == sizeof(header) &&
              header.magic == 0x51890ACE && header.version == 6 && header.namesSize < 64 * 1024 * 1024 &&
              header.fileCount < 1024 * 1024 && header.directorySize >= header.fileCount * sizeof(Entry);
    std::vector<Entry> directory(ok ? header.fileCount : 0);
    std::string names(ok ? header.namesSize : 0, '\0');
    if (ok) {
        const DWORD directoryBytes = header.fileCount * sizeof(Entry);
        const DWORD namesStart = 0x800 + ((header.directorySize + 0x7FF) & ~0x7FFu);
        ok = SetFilePointer(f, 0x800, nullptr, FILE_BEGIN) == 0x800 &&
             ReadFile(f, directory.data(), directoryBytes, &read, nullptr) && read == directoryBytes &&
             SetFilePointer(f, namesStart, nullptr, FILE_BEGIN) == namesStart &&
             ReadFile(f, names.data(), header.namesSize, &read, nullptr) && read == header.namesSize;
    }
    CloseHandle(f);
    if (!ok) return false;
    for (const Entry& entry : directory) {
        if (entry.nameOffset >= names.size()) return false;
        files.push_back({names.c_str() + entry.nameOffset, entry.size, entry.compressedSize});
    }
    return true;
}

// Checks one file in overrides\ and adds it to g_overrides. `relative` is its path inside overrides\.
void AddOverride(const std::wstring& root, const std::wstring& relative) {
    const std::string shown = Narrow(relative);
    const size_t slash = relative.find_last_of(L'\\');
    const std::wstring archive = slash == std::wstring::npos ? L"" : relative.substr(0, slash);
    const std::string name = Narrow(relative.substr(slash + 1));
    std::wstring gameDir = rfa::game::InstalledExePath();
    gameDir.resize(gameDir.find_last_of(L'\\'));
    if (archive.size() < 7 || _wcsicmp(archive.c_str() + archive.size() - 7, L".vpp_pc") != 0) {
        // Not in an archive's folder: a new file, if the game folder hasn't one there.
        if (GetFileAttributesW((gameDir + L"\\" + relative).c_str()) != INVALID_FILE_ATTRIBUTES) {
            rfa::Log("Override %s skipped: the game folder has this file, and whole game files can't be replaced; "
                     "put replacements in the folder of the archive they come from, "
                     "e.g. overrides\\build\\pc\\cache\\interface.vpp_pc\\%s", shown.c_str(), name.c_str());
            return;
        }
        const std::wstring path = root + L"\\" + relative;
        const std::string ansiPath = NarrowExact(path);
        if (ansiPath.empty() || ansiPath.size() >= sizeof(rfa::game::FileFindResult::name)) {
            rfa::Log("New file %s skipped: the game can't open files at this path (it must be shorter than 256 "
                     "characters, without letters outside your Windows language)", shown.c_str());
            return;
        }
        NewFile added{path, ansiPath, shown};
        g_newFiles[Lower(shown)] = added;
        g_newFiles.try_emplace(Lower(name), added);  // also by its name alone, if no other new file has it
        rfa::LogDetail("New file: %s", shown.c_str());
        return;
    }
    std::vector<ArchiveFile> files;
    if (!ReadArchiveDirectory(gameDir + L"\\" + archive, files)) {
        rfa::Log("Override %s skipped: the game has no archive %ls", shown.c_str(), archive.c_str());
        return;
    }
    const std::string key = Lower(name);
    auto original = std::find_if(files.begin(), files.end(), [&](const ArchiveFile& f) { return Lower(f.name) == key; });
    if (original == files.end()) {
        rfa::Log("Override %s skipped: %ls has no file named %s", shown.c_str(), archive.c_str(), name.c_str());
        return;
    }
    if (auto sameName = g_overrides.find(key); sameName != g_overrides.end()) {
        for (const Override& other : sameName->second) {
            if (other.archiveSize == original->size) {
                rfa::Log("Override %s skipped: %s already overrides the same %s", shown.c_str(),
                         other.relative.c_str(), name.c_str());
                return;
            }
        }
    }
    const std::wstring path = root + L"\\" + relative;
    const std::string ansiPath = NarrowExact(path);
    if (ansiPath.empty() || ansiPath.size() >= sizeof(rfa::game::FileFindResult::name)) {
        rfa::Log("Override %s skipped: the game can't open files at this path (it must be shorter than 256 "
                 "characters, without letters outside your Windows language)", shown.c_str());
        return;
    }
    Override& added = g_overrides[key].emplace_back();
    added.path = path;
    added.ansiPath = ansiPath;
    added.relative = shown;
    added.archiveSize = original->size;
    ++g_overrideCount;
    rfa::LogDetail("Override: %s", shown.c_str());
}

bool IsLuaScript(const std::string& name) {
    return name.size() > 4 && _stricmp(name.c_str() + name.size() - 4, ".lua") == 0;
}

// Walks overrides\ (and its subfolders). README files are notes for people, not overrides.
void FindOverrides(const std::wstring& root, const std::wstring& relative) {
    WIN32_FIND_DATAW fd;
    const std::wstring folder = relative.empty() ? root : root + L"\\" + relative;
    HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const std::wstring path = relative.empty() ? name : relative + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) FindOverrides(root, path);
        else if (_wcsnicmp(name.c_str(), L"README", 6) != 0 && g_seenFiles.insert(L"overrides\\" + path).second) AddOverride(root, path);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

// edits\ does for the archives the mod adds (new archives in overrides\, such as the Guerrilla
// world's build\pc\cache\rfg_l1.vpp_pc, which the Guerrilla builder made) what overrides\ does for
// the game's: edits\build\pc\cache\rfg_l1.vpp_pc\1h_c0312.str2_pc replaces that archive's copy of
// 1h_c0312.str2_pc. (overrides\ can't hold them: the archive itself is a file there, with the name the
// folder would have.) The editor writes its changes to those archives here, so the archives
// themselves stay as they were built. Beside each, <file>.rfabase gives the size and compressed size
// the archive's copy had when the change was made: if the archive was built again since and its copy
// is different, the change is skipped (it was made to the old one).
void AddEdit(const std::wstring& root, const std::wstring& relative) {
    const std::string shown = "edits\\" + Narrow(relative);
    const size_t slash = relative.find_last_of(L'\\');
    const std::wstring archive = slash == std::wstring::npos ? L"" : relative.substr(0, slash);
    const std::string name = Narrow(relative.substr(slash + 1));
    if (name.size() > 8 && _stricmp(name.c_str() + name.size() - 8, ".rfabase") == 0) return;  // (read with its file)
    if (archive.size() < 7 || _wcsicmp(archive.c_str() + archive.size() - 7, L".vpp_pc") != 0) {
        rfa::Log("Edit %s skipped: it isn't in an archive's folder", shown.c_str());
        return;
    }
    std::wstring gameDir = rfa::game::InstalledExePath();
    gameDir.resize(gameDir.find_last_of(L'\\'));
    if (GetFileAttributesW((gameDir + L"\\" + archive).c_str()) != INVALID_FILE_ATTRIBUTES) {
        rfa::Log("Edit %s skipped: %ls is the game's archive; its files are overridden in overrides\\", shown.c_str(), archive.c_str());
        return;
    }
    std::vector<ArchiveFile> files;
    if (!ReadArchiveDirectory(rfa::RootDir() + L"\\overrides\\" + archive, files)) {
        rfa::Log("Edit %s skipped: there is no archive overrides\\%ls", shown.c_str(), archive.c_str());
        return;
    }
    const std::string key = Lower(name);
    auto original = std::find_if(files.begin(), files.end(), [&](const ArchiveFile& f) { return Lower(f.name) == key; });
    if (original == files.end()) {
        rfa::Log("Edit %s skipped: overrides\\%ls has no file named %s", shown.c_str(), archive.c_str(), name.c_str());
        return;
    }
    const std::wstring path = root + L"\\" + relative;
    // Made to the archive as it is now? (Its copy's sizes then, in <file>.rfabase.)
    std::string base;
    if (ReadWholeFile(path + L".rfabase", base)) {
        unsigned long size = 0, compressed = 0;
        if (sscanf_s(base.c_str(), "%lu %lu", &size, &compressed) == 2 && (size != original->size || compressed != original->compressedSize)) {
            rfa::Log("Edit %s skipped: the archive was built again since this change was made (its %s is another now); "
                     "make the change again in the editor", shown.c_str(), name.c_str());
            return;
        }
    }
    // A level's own archive (it holds <level>.rfgzone_pc: the editor's new levels) has files of the same names and sizes
    // as other new levels' (ns_base.str2_pc of one made the same way is the same size): its edits are used only while
    // that level is loaded, or another level got this one's container ("Streaming chain read error", the load stuck).
    std::wstring stem = archive.substr(archive.find_last_of(L'\\') == std::wstring::npos ? 0 : archive.find_last_of(L'\\') + 1);
    stem.resize(stem.size() - 7);
    const std::string level = Lower(Narrow(stem));
    const bool levelArchive = std::any_of(files.begin(), files.end(), [&](const ArchiveFile& f) { return Lower(f.name) == level + ".rfgzone_pc"; });
    if (auto sameName = g_overrides.find(key); sameName != g_overrides.end()) {
        for (const Override& other : sameName->second) {
            if (other.archiveSize == original->size && other.level == (levelArchive ? level : std::string())) {
                rfa::Log("Edit %s skipped: %s already replaces the same %s", shown.c_str(), other.relative.c_str(), name.c_str());
                return;
            }
        }
    }
    const std::string ansiPath = NarrowExact(path);
    if (ansiPath.empty() || ansiPath.size() >= sizeof(rfa::game::FileFindResult::name)) {
        rfa::Log("Edit %s skipped: the game can't open files at this path (it must be shorter than 256 "
                 "characters, without letters outside your Windows language)", shown.c_str());
        return;
    }
    Override& added = g_overrides[key].emplace_back();
    added.path = path;
    added.ansiPath = ansiPath;
    added.relative = shown;
    added.archiveSize = original->size;
    if (levelArchive) added.level = level;
    ++g_overrideCount;
    rfa::Log("Edit: %s%s", shown.c_str(), levelArchive ? " (while its level is loaded)" : "");
}

// Walks edits\ (and its subfolders), as FindOverrides does overrides\.
void FindEdits(const std::wstring& root, const std::wstring& relative) {
    WIN32_FIND_DATAW fd;
    const std::wstring folder = relative.empty() ? root : root + L"\\" + relative;
    HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const std::wstring path = relative.empty() ? name : relative + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) FindEdits(root, path);
        else if (_wcsnicmp(name.c_str(), L"README", 6) != 0 && g_seenFiles.insert(L"edits\\" + path).second) AddEdit(root, path);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

// user_maps\ (RFAL v2, docs/rfal-2.md): custom levels, one packfile per level,
// <zone>.vpp_pc, in RFA-Mod's user_maps\ruin\, infestation\, single\ and projects\ (and user_maps\.mount\projects\, the packfiles
// the mount step built from loose-file folders in projects\). Each is a new file the game gets by name, as a new
// archive in overrides\ is: build\pc\cache\<zone>.vpp_pc, or <zone>.vpp_pc alone. They load in that order, each
// folder alphabetically, and a later packfile of the same name wins (also over overrides\). Left
// out: those named in user_maps\off.txt (switched off, by name), those in user_maps\.mount\refused.txt (refused by
// the mount step, RfaLevels.exe mount, by their path in user_maps: their info file asks for what this RFA-Mod hasn't,
// or a file in them is damaged), and those with the name of one of the game's own archives. The loader reads no info
// file itself: a level plays from the packfile alone; the mount step adds its missions to the custom missions pack.
std::wstring LowerW(std::wstring text) {
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

// The lines of a small text file, trimmed and lower-case, without empty ones and # notes.
std::set<std::wstring> ReadLowerLines(const std::wstring& path) {
    std::set<std::wstring> lines;
    std::string bytes;
    if (!ReadWholeFile(path, bytes)) return lines;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF)
        bytes.erase(0, 3);  // (a UTF-8 mark)
    size_t start = 0;
    while (start <= bytes.size()) {
        size_t end = bytes.find('\n', start);
        if (end == std::string::npos) end = bytes.size();
        std::string line = bytes.substr(start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(0, 1);
        if (!line.empty() && line[0] != '#') {
            const int size = MultiByteToWideChar(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), nullptr, 0);
            std::wstring wide(size, L'\0');
            if (size > 0) MultiByteToWideChar(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), wide.data(), size);
            lines.insert(LowerW(wide));
        }
        start = end + 1;
    }
    return lines;
}

// The game's tables, multiplayer strings and ui_images.asm_pc as the mount step merged them with the Ruin and
// Infestation levels in user_maps (their rows in the map lists, names and pictures: RFAL's menu@1), in
// user_maps\.mount\overrides\, laid out as overrides\ is. Each is overrides\'s copy (or the game's) with the levels'
// rows added, so it takes that copy's place: read before overrides\, which then skips the same file. One older than
// overrides\'s copy (the editor changed that since the last mount) is left out until the launcher mounts again.
void FindMountOverrides(const std::wstring& root, const std::wstring& relative) {
    WIN32_FIND_DATAW fd;
    const std::wstring folder = relative.empty() ? root : root + L"\\" + relative;
    HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const std::wstring path = relative.empty() ? name : relative + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            FindMountOverrides(root, path);
            continue;
        }
        if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".new") == 0) continue;  // (one being written)
        WIN32_FILE_ATTRIBUTE_DATA mine{}, theirs{};
        const std::wstring user = rfa::RootDir() + L"\\overrides\\" + path;
        if (GetFileAttributesExW(user.c_str(), GetFileExInfoStandard, &theirs) &&
            GetFileAttributesExW((root + L"\\" + path).c_str(), GetFileExInfoStandard, &mine) &&
            CompareFileTime(&theirs.ftLastWriteTime, &mine.ftLastWriteTime) > 0) {
            rfa::Log("user_maps: the levels' %s is older than overrides\\%s, which is used (start the game from the launcher to merge them again)",
                     Narrow(path).c_str(), Narrow(path).c_str());
            continue;
        }
        if (g_seenFiles.insert(L"overrides\\" + path).second) AddOverride(root, path);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

// Adds the packfiles in user_maps\ to the new files. At the start (before the file hook is on) a user_maps level takes
// the place of a new file of the same name in overrides\; later (a rescan, the hook on) only names not served yet are
// added: a level replaced while the game runs is used from the next start. How many it added.
int FindUserMaps(bool atStart) {
    const std::wstring folder = rfa::RootDir() + L"\\user_maps";
    if (GetFileAttributesW(folder.c_str()) == INVALID_FILE_ATTRIBUTES) return 0;
    const std::set<std::wstring> off = ReadLowerLines(folder + L"\\off.txt");
    const std::set<std::wstring> refused = ReadLowerLines(folder + L"\\.mount\\refused.txt");
    std::wstring gameDir = rfa::game::InstalledExePath();
    gameDir.resize(gameDir.find_last_of(L'\\'));

    struct Found {
        std::wstring path;   // full path
        std::string shown;   // its path in user_maps, for the log
    };
    std::map<std::string, Found> chosen;  // lower-case file name -> the packfile the game gets
    for (const wchar_t* place : {L"ruin", L"infestation", L"single", L"projects", L".mount\\projects"}) {
        std::vector<std::wstring> names;
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW((folder + L"\\" + place + L"\\*.vpp_pc").c_str(), &fd);
        if (find == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
        std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
        for (const std::wstring& name : names) {
            const std::wstring relative = std::wstring(place) + L"\\" + name;
            const std::string shown = "user_maps\\" + Narrow(relative);
            const std::wstring stem = name.size() > 7 ? name.substr(0, name.size() - 7) : name;  // (without .vpp_pc)
            if (off.count(LowerW(stem)) || off.count(LowerW(name))) {
                if (atStart) rfa::LogDetail("%s is switched off (user_maps\\off.txt)", shown.c_str());
                continue;
            }
            if (refused.count(LowerW(relative))) {
                if (atStart) rfa::Log("%s skipped: the mount step refused it (RfaLevels.exe list says why)", shown.c_str());
                continue;
            }
            if (GetFileAttributesW((gameDir + L"\\build\\pc\\cache\\" + name).c_str()) != INVALID_FILE_ATTRIBUTES) {
                if (atStart) rfa::Log("%s skipped: it has the name of one of the game's own archives", shown.c_str());
                continue;
            }
            const std::string key = Lower(Narrow(name));
            if (auto earlier = chosen.find(key); earlier != chosen.end() && atStart)
                rfa::Log("%s replaces %s (the same name; the later one wins)", shown.c_str(), earlier->second.shown.c_str());
            chosen[key] = {folder + L"\\" + relative, shown};
        }
    }

    int added = 0;
    for (const auto& [key, found] : chosen) {
        const std::string ansiPath = NarrowExact(found.path);
        if (ansiPath.empty() || ansiPath.size() >= sizeof(rfa::game::FileFindResult::name)) {
            rfa::Log("%s skipped: the game can't open files at this path (it must be shorter than 256 characters, "
                     "without letters outside your Windows language)", found.shown.c_str());
            continue;
        }
        const std::string gameKey = "build\\pc\\cache\\" + key;
        NewFile file{found.path, ansiPath, found.shown};
        auto there = g_newFiles.find(gameKey);
        if (atStart) {
            if (there != g_newFiles.end() && there->second.path != found.path)
                rfa::Log("%s replaces overrides\\%s (the same name)", found.shown.c_str(), there->second.relative.c_str());
            g_newFiles[gameKey] = file;
            g_newFiles[key] = file;
        } else if (there == g_newFiles.end()) {
            g_newFiles.emplace(gameKey, file);
            g_newFiles.try_emplace(key, file);
        } else {
            if (there->second.path != found.path)
                RFA_LOG_FIRST(20, "%s: another %s is served already; restart the game to use this one", found.shown.c_str(), key.c_str());
            continue;
        }
        ++added;
        rfa::LogDetail("Level: %s", found.shown.c_str());
    }
    if (atStart) rfa::Log("user_maps: %d level packfile(s) served", added);
    return added;
}

// Per-level replacements (RFAL's replacements@1): a level packfile can carry its own copy of one of the game's
// files (a mesh, a texture, a sound, an effect: never a table or a script), used in place of the game's only while
// that level is the one loaded: no other level and nothing
// outside it sees them. The mount step takes them out of the packfiles into
// user_maps\.mount\replacements\<level>\<file>. The level being loaded is the one whose archives were last mounted
// (MountLevelArchivesHook, below), so they stay in use until another level loads.
std::map<std::string, std::map<std::string, Override>> g_levelReplacements;  // lower-case level -> lower-case file -> its copy
std::string g_activeLevel;  // lower-case: the level whose archives were mounted last

// The kinds no level may replace: tables and scripts change the game itself (and are read when it starts).
bool IsReplaceableKind(const std::string& name) {
    for (const char* ext : {".xtbl", ".lua", ".le_strings", ".vint_doc", ".dll", ".exe"})
        if (name.size() > strlen(ext) && _stricmp(name.c_str() + name.size() - strlen(ext), ext) == 0) return false;
    return true;
}

int FindLevelReplacements(bool atStart) {
    const std::wstring folder = rfa::RootDir() + L"\\user_maps\\.mount\\replacements";
    WIN32_FIND_DATAW level;
    HANDLE levels = FindFirstFileW((folder + L"\\*").c_str(), &level);
    if (levels == INVALID_HANDLE_VALUE) return 0;
    int added = 0;
    do {
        if (!(level.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || level.cFileName[0] == L'.') continue;
        const std::string levelKey = Lower(Narrow(level.cFileName));
        WIN32_FIND_DATAW fd;
        HANDLE files = FindFirstFileW((folder + L"\\" + level.cFileName + L"\\*").c_str(), &fd);
        if (files == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::string name = Narrow(fd.cFileName);
            const std::string key = Lower(name);
            const std::string shown = "user_maps\\.mount\\replacements\\" + Narrow(level.cFileName) + "\\" + name;
            if (!IsReplaceableKind(key)) {
                if (atStart) rfa::Log("%s skipped: a level can't replace a table or a script", shown.c_str());
                continue;
            }
            auto& mine = g_levelReplacements[levelKey];
            if (mine.count(key)) continue;
            const std::wstring path = folder + L"\\" + level.cFileName + L"\\" + fd.cFileName;
            const std::string ansiPath = NarrowExact(path);
            if (ansiPath.empty() || ansiPath.size() >= sizeof(rfa::game::FileFindResult::name)) {
                rfa::Log("%s skipped: the game can't open files at this path (it must be shorter than 256 characters, "
                         "without letters outside your Windows language)", shown.c_str());
                continue;
            }
            Override& added1 = mine[key];
            added1.path = path;
            added1.ansiPath = ansiPath;
            added1.relative = shown;
            ++added;
        } while (FindNextFileW(files, &fd));
        FindClose(files);
    } while (FindNextFileW(levels, &level));
    FindClose(levels);
    if (atStart && added) rfa::Log("user_maps: %d per-level replacement(s), used only while their level is loaded", added);
    return added;
}

// The level loaded now's copy of this file, if it carries one.
Override* FindLevelReplacement(const char* name) {
    SharedFiles shared;
    if (g_activeLevel.empty()) return nullptr;
    auto level = g_levelReplacements.find(g_activeLevel);
    if (level == g_levelReplacements.end()) return nullptr;
    auto found = level->second.find(Lower(name));
    return found == level->second.end() ? nullptr : &found->second;
}

// Which file the game gets for a name: a level's replacement, an override, a new file, or the game's own (for rfa_where).
std::string WhereIs(const std::string& name) {
    SharedFiles shared;
    const std::string key = Lower(name);
    std::string said;
    if (auto level = g_levelReplacements.find(g_activeLevel); level != g_levelReplacements.end())
        if (auto r = level->second.find(key); r != level->second.end()) said += "  " + r->second.relative + " (the loaded level's replacement)\n";
    if (auto o = g_overrides.find(key); o != g_overrides.end())
        for (const Override& each : o->second) said += "  " + each.relative + " (an override, for the copy of " + std::to_string(each.archiveSize) + " bytes)\n";
    for (const std::string& k : {key, "build\\pc\\cache\\" + key})
        if (auto n = g_newFiles.find(k); n != g_newFiles.end()) said += "  " + n->second.relative + " (a new file, as " + k + ")\n";
    for (const auto& [level, files] : g_levelReplacements)
        if (level != g_activeLevel && files.count(key)) said += "  user_maps level " + level + " replaces it while that level is loaded\n";
    return said.empty() ? "  the game's own (no override, level or new file has it)\n" : said;
}

// The game's Lua hands each run-time error of a script (the message, with the script and line) to
// one callback: 0xD93590 calls the pointer at 0x34FA99C, which 0xD935D0 sets. The game's own
// (0xB77320, set by its script start-up, 0xB77240) only keeps the last message in a buffer, so a
// menu whose script fails just stays empty. Ours writes each error to the log too, then passes it
// on. It is put in place (again, if the game has set its own since) whenever a script is compiled.
using LuaErrorCallbackFn = void(__cdecl*)(lua_State*, const char*);
auto& g_luaErrorCallback = *reinterpret_cast<LuaErrorCallbackFn*>(0x34FA99C);
auto const SetLuaErrorCallback = reinterpret_cast<void(__cdecl*)(LuaErrorCallbackFn)>(0xD935D0);
LuaErrorCallbackFn g_gameLuaErrorCallback;

// An error raised while the game's callback handles one (a menu script reading a global that isn't
// there, say: the menus' strict globals raise again from inside it) came back here, over and over,
// until the stack ran out and the game ended. An error inside that is now only logged.
thread_local int g_inLuaError = 0;

void __cdecl LogLuaError(lua_State* L, const char* message) {
    RFA_LOG_FIRST(100, "Lua error: %s", message ? message : "(no message)");
    if (g_inLuaError) return;
    ++g_inLuaError;
    if (g_gameLuaErrorCallback) g_gameLuaErrorCallback(L, message);
    --g_inLuaError;
}

void WatchLuaErrors() {
    if (g_luaErrorCallback == &LogLuaError) return;
    g_gameLuaErrorCallback = g_luaErrorCallback;
    SetLuaErrorCallback(&LogLuaError);
}

// Console commands for custom levels (the game's console: RegisterCommand 0xC7BD70 adds one; a handler is called
// with no arguments and reads them itself: while 0x28FF1C0 is set it is being run, and each 0xC7D570(kinds, 0) reads
// the next word into 0x28FF0B8). rfa_levels looks through user_maps again (it loads new
// packfiles without a restart: new levels only, a replaced one is used from the next start) and lists what's
// served; rfa_where <file> says which file the game gets for a name.
using RegisterCommandFn = void*(__fastcall*)(void* command, void* unused, const char* name, const char* description, int type, void (*handler)());
auto const RegisterConsoleCommand = reinterpret_cast<RegisterCommandFn>(0xC7BD70);
auto const ParseCommandArguments = reinterpret_cast<void(__cdecl*)(int kinds, int flags)>(0xC7D570);
auto& g_consoleCommandRunning = *reinterpret_cast<int*>(0x28FF1C0);
auto const g_consoleCommandWord = reinterpret_cast<const char*>(0x28FF0B8);
auto const ConsolePrint = reinterpret_cast<void(__cdecl*)(const char* format, ...)>(0xC7C440);
BYTE g_levelsCommand[32], g_whereCommand[32];
extern "C" __declspec(dllexport) int __cdecl RFALoader_RescanOverrides();  // (below)

void LevelsCommand() {
    if (!g_consoleCommandRunning) return;
    const int added = RFALoader_RescanOverrides();
    ConsolePrint("Looked through overrides\\ and user_maps\\ again: %d new file(s) (a level replaced while the game runs is used from the next start)\n", added);
    SharedFiles shared;
    int served = 0;
    for (const auto& [key, file] : g_newFiles)
        if (key.rfind("build\\pc\\cache\\", 0) == 0 && file.relative.rfind("user_maps\\", 0) == 0) {
            ConsolePrint("  %s\n", file.relative.c_str());
            ++served;
        }
    ConsolePrint("%d level packfile(s) from user_maps; the level loaded now: %s\n", served, g_activeLevel.empty() ? "none" : g_activeLevel.c_str());
}

void WhereCommand() {
    if (!g_consoleCommandRunning) return;
    ParseCommandArguments(2 | 1, 0);  // a word, or none
    const std::string name = g_consoleCommandWord;
    if (name.empty()) {
        ConsolePrint("rfa_where <file name>: which file the game gets for it (an override, a user_maps level's, or the game's own)\n");
        return;
    }
    ConsolePrint("%s:\n%s", name.c_str(), WhereIs(name).c_str());
}

void AddLevelCommands() {
    static bool added = false;
    if (added) return;
    added = true;
    RegisterConsoleCommand(g_levelsCommand, nullptr, "rfa_levels",
                           "Looks through user_maps\\ (and overrides\\) again for new levels and lists the levels served", 3, &LevelsCommand);
    RegisterConsoleCommand(g_whereCommand, nullptr, "rfa_where",
                           "rfa_where <file>: which file the game gets for a name (an override, a user_maps level's replacement or packfile, or its own)", 3, &WhereCommand);
}

// Every Lua chunk the game compiles passes through here; an override with the same file name
// replaces it.
int __cdecl LoadBufferHook(lua_State* L, const char* buffer, size_t size, const char* chunkName) {
    WatchLuaErrors();
    AddLevelCommands();  // (the console is up by the time the menus' scripts load)
    const std::string name = ScriptFileName(chunkName);
    if (!name.empty()) {
        RFA_LOG_DETAIL_FIRST(60, "Lua script loaded: %s", chunkName);
        const Override* replacement = nullptr;
        {
            SharedFiles shared;
            auto found = g_overrides.find(Lower(name));
            if (found != g_overrides.end()) replacement = &found->second.front();
        }
        std::string text;
        if (replacement && ReadWholeFile(replacement->path, text)) {
            rfa::LogDetail("Using override %s", replacement->relative.c_str());
            return g_loadBuffer(L, text.data(), text.size(), chunkName);
        }
    }
    return g_loadBuffer(L, buffer, size, chunkName);
}

using rfa::game::FileFindResult;
using FindFileFn = bool(__cdecl*)(FileFindResult*, const char*, bool);
FindFileFn g_findFile;  // the game's FindFile

// Forward declarations for FindNewFile
extern bool g_logLookups;
bool IsLevelFile(const char* name);

// A file the game found nowhere: a new file in overrides\ at that path (build\pc\cache\rfg01.vpp_pc,
// or .\build\pc\cache\..., with / or \), or of that name (also when the game asks with a full
// path), as a loose file. A request it can't answer whose name holds a new file's own name (rfg01
// in rfg01.rfgzone_pc) is logged, to show what a new map still lacks.
bool FindNewFile(FileFindResult* result, const char* name) {
    std::string key = Lower(name);
    std::replace(key.begin(), key.end(), '/', '\\');
    if (key.rfind(".\\", 0) == 0) key.erase(0, 2);
    NewFile* file = nullptr;
    {
        SharedFiles shared;
        auto found = g_newFiles.find(key);
        if (found == g_newFiles.end()) found = g_newFiles.find(key.substr(key.find_last_of('\\') + 1));
        // The console's "level <zone>" (0x58E9A0) first checks that the level is there, as a world's
        // first layer: build\pc\cache\<zone>_l0.vpp_pc (0x6CD1A0). A level the editor made (New level)
        // is one archive, <zone>.vpp_pc, as the game's Ruin and Infestation maps are (which the check
        // doesn't find either: they are started from their menus, which don't check): it answers for it.
        // The level is then loaded by its zone's name, as from the menus.
static const std::string kLayer0 = "_l0.vpp_pc";
        if (found == g_newFiles.end() && key.size() >= kLayer0.size() &&
            key.compare(key.size() - kLayer0.size(), kLayer0.size(), kLayer0) == 0) {
            std::string level = key.substr(0, key.size() - kLayer0.size()) + ".vpp_pc";
            found = g_newFiles.find(level);
            if (found == g_newFiles.end()) found = g_newFiles.find(level.substr(level.find_last_of('\\') + 1));
            // Also try the filename alone in case the request was a bare filename
            if (found == g_newFiles.end()) {
                std::string levelName = level.substr(level.find_last_of('\\') + 1);
                found = g_newFiles.find(levelName);
            }
            if (found != g_newFiles.end()) {
                rfa::Log("Level load: mapped %s -> %s (single-archive level)", name, found->second.relative.c_str());
            } else {
                rfa::Log("Level load: asked for %s (_l0.vpp_pc) but no single-archive level found for %s", name, level.c_str());
            }
        }
        if (found == g_newFiles.end()) {
            if (g_logLookups && IsLevelFile(name)) {
                rfa::LogDetail("Level load: file not found in new files: %s", name);
            }
            for (const auto& [newKey, newFile] : g_newFiles) {
                const std::string stem = newKey.substr(newKey.find_last_of('\\') + 1, newKey.find_last_of('.') - newKey.find_last_of('\\') - 1);
                if (stem.size() >= 3 && key.find(stem) != std::string::npos) {
                    RFA_LOG_DETAIL_FIRST(100, "The game looked for %s and found it nowhere (no new file is called that)", name);
                    break;
                }
            }
            return false;
        }
        file = &found->second;
    }
    result->source = -1;
    result->pathType = -1;
    result->name[0] = '\0';
    result->size = 0;
    result->archiveEntry = nullptr;
    const bool ok = rfa::game::FindLooseFile(result, file->ansiPath.c_str(), 0);
    if (InterlockedExchange(&file->used, 1) == 0) {
        if (ok) rfa::LogDetail("Using new file %s (the game asked for %s)", file->relative.c_str(), name);
        else rfa::Log("New file %s could not be opened (the game asked for %s)", file->relative.c_str(), name);
    }
    return ok;
}

// Every file the game looks up by name passes through here. The game finds it first; if it found it
// in an archive and an override replaces that archive's copy (same size), the result is changed to
// point at the override instead.
// [Loader] LogLookups=1: every lookup of a level's files (zones, layers, archives, containers,
// asset lists, terrain, stitch lists, navigation, tables, time of day), with what the game found,
// goes to the log. For working out which files a level loads (up to 4,000 lines a run).
bool g_logLookups = false;

bool IsLevelFile(const char* name) {
    static const char* const kinds[] = {".rfgzone_pc", ".layer_pc", ".vpp_pc", ".str2_pc", ".asm_pc", ".cterrain_pc",
                                        ".ctmesh_pc", ".stchlst_pc", ".navdata_pc", ".precache", ".xtbl",
                                        ".gtodx", ".dtodx"};
    const size_t length = strlen(name);
    for (const char* kind : kinds) {
        const size_t size = strlen(kind);
        if (length >= size && _stricmp(name + length - size, kind) == 0) return true;
    }
    return false;
}

// Ruin (the game calls it Wrecking Crew) keeps its maps in a list: a pointer per map, read from
// wrecking_crew_maps.xtbl, one wc_map_list entry per map. The menu shows the list, and a match
// starts the map at the chosen place in it.
struct RuinWeaponList {  // the game's growable array: the weapons a map's par score unlocks, as checksums
    DWORD* items;
    int capacity;
    int count;
};

struct RuinMap {
    const char* fileName;           // +0x00 ruin01: the level's archive is build\pc\cache\ruin01.vpp_pc
    DWORD fileNameChecksum;         // +0x04 of the name, ignoring case
    const char* displayName;        // +0x08 a string id, RUIN_MAP_01
    const char* displayNameUpper;   // +0x0C
    const char* imageName;          // +0x10
    int timeOfDayHour;              // +0x14
    int timeOfDayMinute;            // +0x18
    void* resourceReservation;      // +0x1C
    int roundTimeMs;                // +0x20 total_chaos_round_time_ms
    float timeBonusTarget;          // +0x24 total_chaos_time_bonus_target
    int timeBonusTimeMs;            // +0x28 total_chaos_time_bonus_time_ms
    bool locked;                    // +0x2C is_locked
    bool lockedUntilEarned;         // +0x2D a base-game map, until the map before it unlocks it
    int dlc;                        // +0x30 the DLC the table came from, or -1
    int scoreboardIndex;            // +0x34
    int parScore;                   // +0x38 par_unlocks: the score to beat,
    int maxScoreStat;               // +0x3C
    bool unlocksExo;                // +0x40
    const char* unlocksMap;         // +0x44 the map that opens when it is beaten,
    RuinWeaponList unlocksWeapons;  // +0x48 and the weapons
    BYTE notRead54[0x14];           // +0x54 (the reader leaves these alone)
    int ambientBank;                // +0x68 Audio
    DWORD musicTrigger;             // +0x6C
    float damageToScore;            // +0x70 Damage_To_Score_Multiplier
    int nanoforgeAbility;           // +0x74
};
static_assert(offsetof(RuinMap, lockedUntilEarned) == 0x2D && offsetof(RuinMap, unlocksWeapons) == 0x48 &&
                  offsetof(RuinMap, nanoforgeAbility) == 0x74, "RuinMap must match the game's map record");

inline RuinMap** const g_ruinMaps = rfa::game::At<RuinMap**>(0x12F39E8);  // room for 35
inline int& g_ruinMapCount = *rfa::game::At<int*>(0x12F3A74);
inline const int& g_chosenRuinMap = *rfa::game::At<const int*>(0x10F857C);
inline void* const kRuinMapPool = rfa::game::At<void*>(0x12F3DA8);     // the "WC mempool": room for 32 maps
inline void* const kRuinStringPool = rfa::game::At<void*>(0x12F3C78);  // keeps the maps' names for good
inline const DWORD& kNoChecksum = *rfa::game::At<const DWORD*>(0x290A190);
inline const DWORD& kNoMusicTrigger = *rfa::game::At<const DWORD*>(0x10724B8);

// The game's table helpers, as its reader uses them. An entry is an XML element (its name at +0, its
// text at +0xC). The "required" ones log an error when the field is missing; the others don't.
struct XmlElement {
    const char* name;
    void* notUsed[2];
    const char* text;
};
inline const auto FirstEntry = rfa::game::At<void*(__cdecl*)(void* table, const char* name)>(0xC8F730);
inline const auto NextEntry = rfa::game::At<void*(__cdecl*)(void* table, void* after, const char* name)>(0xC8F780);
inline const auto EntryText = rfa::game::At<const char*(__cdecl*)(void* entry, const char* field)>(0xC8C800);
inline const auto OptionalText = rfa::game::At<const char*(__cdecl*)(void* entry, const char* field)>(0xC8C8E0);
inline const auto RequiredChild = rfa::game::At<void*(__cdecl*)(void* entry, const char* name)>(0xC8C710);
inline const auto FirstChild = rfa::game::At<void*(__cdecl*)(void* entry, const char* name)>(0xC8C7A0);
inline const auto NextChild = rfa::game::At<void*(__cdecl*)(void* entry, void* after, const char* name)>(0xC8C7C0);
inline const auto ReadInt = rfa::game::At<void(__cdecl*)(int& out, void* entry, const char* field)>(0xC8CAC0);
inline const auto ReadFloat = rfa::game::At<void(__cdecl*)(float& out, void* entry, const char* field)>(0xC8CD30);
inline const auto ReadBool = rfa::game::At<void(__cdecl*)(bool& out, void* entry, const char* field)>(0xC8CE00);
inline const auto ReadOptionalBool = rfa::game::At<bool(__cdecl*)(bool& out, void* entry, const char* field)>(0xC8CE60);
// What the reader looks names up with: "hh:mm", a spawn resource reservation, a stat, a sound
// bank (from a field), a Nano Forge ability.
inline const auto ReadTimeOfDay = rfa::game::At<void(__cdecl*)(int* hour, int* minute, const char* text)>(0x9F6970);
inline const auto FindResourceReservation = rfa::game::At<void*(__cdecl*)(const char* name)>(0x75F2F0);
inline const auto FindStat = rfa::game::At<int(__cdecl*)(const char* name)>(0x554860);
inline const auto ReadSoundBank = rfa::game::At<int(__cdecl*)(void* entry, const char* field)>(0x537A90);
inline const auto FindNanoforgeAbility = rfa::game::At<int(__cdecl*)(const char* name)>(0x71A210);
// Methods (the object in ECX), called as __fastcall with EDX unused. KeepString copies a name into
// the string pool (or finds it there, ignoring case); NameChecksum works out a name's checksum into
// `out` and returns `out`; NewRuinMap takes a record from the pool (nullptr when it is full); AddWeapon
// adds to a weapon list, growing it.
inline const auto KeepString =
    rfa::game::At<const char*(__fastcall*)(void* pool, void* unused, const char* text, int, int)>(0xC97DB0);
inline const auto NameChecksum =
    rfa::game::At<DWORD*(__fastcall*)(DWORD* out, void* unused, const char* text, DWORD seed, int maxLength)>(0xC8BEB0);
inline const auto NewRuinMap = rfa::game::At<RuinMap*(__fastcall*)(void* pool, void* unused, int)>(0x512CE0);
inline const auto AddWeapon = rfa::game::At<int(__fastcall*)(RuinWeaponList* list, void* unused, const DWORD& weapon)>(0x49C480);

const char* KeepRuinString(const char* text) { return KeepString(kRuinStringPool, nullptr, text, 0, 0); }
DWORD RuinNameChecksum(const char* text) {
    DWORD checksum;
    return *NameChecksum(&checksum, nullptr, text, 0, -1);
}

// The game's own reader (0x50E690, cdecl: the table, and the DLC it came from or -1) stops at five
// maps, and after reading each it sets these by the map's place in the list, whatever the table
// says: the five maps the game was made for, in their table's order, with that same table's values.
// So a table with a new map would start the wrong level, and no more than five could be listed.
constexpr int kRuinShippedMaps = 5, kRuinMostMaps = 32;  // 32: what the map pool holds
const char* const kShippedRuinMaps[kRuinShippedMaps] = {"ruin01", "ruin08", "ruin06", "ruin07", "ruin03"};
constexpr float kShippedDamageToScore[kRuinShippedMaps] = {0.6f, 0.85f, 3.75f, 0.56f, 0.85f};
constexpr int kShippedRoundTimeMs = 60000, kShippedTimeBonusMs = 15000;

// One wc_map_list entry, read as the game reads it.
void ReadRuinMap(RuinMap* map, void* entry, int dlc) {
    map->dlc = dlc;
    map->lockedUntilEarned = dlc == -1;
    map->fileName = nullptr;
    map->fileNameChecksum = kNoChecksum;
    if (const char* text = EntryText(entry, "file_name")) {
        map->fileName = KeepRuinString(text);
        map->fileNameChecksum = RuinNameChecksum(map->fileName);
    }
    const char* text = EntryText(entry, "display_name");
    map->displayName = text ? KeepRuinString(text) : nullptr;
    text = EntryText(entry, "display_name_uppercase");
    map->displayNameUpper = text ? KeepRuinString(text) : nullptr;
    text = EntryText(entry, "image_name");
    map->imageName = text ? KeepRuinString(text) : nullptr;
    if (const char* time = EntryText(entry, "time_of_day")) ReadTimeOfDay(&map->timeOfDayHour, &map->timeOfDayMinute, time);
    const char* reservation = OptionalText(entry, "resource_reservation");
    map->resourceReservation = reservation ? FindResourceReservation(reservation) : nullptr;
    map->locked = true;
    ReadOptionalBool(map->locked, entry, "is_locked");
    ReadInt(map->roundTimeMs, entry, "total_chaos_round_time_ms");
    ReadFloat(map->timeBonusTarget, entry, "total_chaos_time_bonus_target");
    ReadInt(map->timeBonusTimeMs, entry, "total_chaos_time_bonus_time_ms");
    ReadInt(map->scoreboardIndex, entry, "scoreboard_index");

    void* par = RequiredChild(entry, "par_unlocks");
    ReadInt(map->parScore, par, "par_score");
    map->maxScoreStat = FindStat(EntryText(par, "max_score_stat"));
    ReadBool(map->unlocksExo, par, "unlocks_exo");
    const char* unlocks = OptionalText(par, "unlocks_map");
    map->unlocksMap = unlocks ? KeepRuinString(unlocks) : nullptr;
    map->unlocksWeapons.count = 0;
    void* weapons = RequiredChild(par, "unlocks_weapons");
    for (void* weapon = FirstChild(weapons, "weapon_info"); weapon; weapon = NextChild(weapons, weapon, "weapon_info"))
        AddWeapon(&map->unlocksWeapons, nullptr, RuinNameChecksum(static_cast<XmlElement*>(weapon)->text));

    map->ambientBank = 0;
    map->musicTrigger = kNoMusicTrigger;
    if (void* audio = RequiredChild(entry, "Audio")) {
        map->ambientBank = ReadSoundBank(audio, "Ambient_Bank_Name");
        if (const char* music = OptionalText(audio, "Music_Trigger_Name")) map->musicTrigger = RuinNameChecksum(music);
    }
    ReadFloat(map->damageToScore, entry, "Damage_To_Score_Multiplier");
    const char* ability = OptionalText(entry, "Nanoforge_Ability");
    map->nanoforgeAbility = ability ? FindNanoforgeAbility(ability) : 0;
}

extern "C" __declspec(dllexport) int __cdecl RFALoader_RescanOverrides();  // (below)

// The loader's reader, in the game's reader's place: up to 32 maps, each started by its own
// file_name. For the first five places it keeps what the game sets by place (the round times, the
// scoreboard and the damage-to-score multiplier), so the game's five maps are as they always were.
// A map past the five is as its table gives it, and one from the base table is open from the start:
// the game opens each base-game map from the one before it (its unlocks_map, once that map's par
// score is beaten), which the five shipped maps don't do for a new one.
void __cdecl ReadRuinMaps(void* table, int dlc) {
    if (!table) return;
    // The list is read again each time Ruin's map list opens: a level the editor made since the game started has its
    // archive in overrides\ now, which the file hooks must know of before the game looks for it (else the game says
    // the storage device with its downloadable content was removed).
    static bool readBefore = false;
    if (readBefore) RFALoader_RescanOverrides();
    readBefore = true;
    std::string leftOut;
    for (void* entry = FirstEntry(table, "wc_map_list"); entry; entry = NextEntry(table, entry, "wc_map_list")) {
        const int place = g_ruinMapCount;
        RuinMap* map = place < kRuinMostMaps ? NewRuinMap(kRuinMapPool, nullptr, 0) : nullptr;
        if (!map) {
            const char* fileName = EntryText(entry, "file_name");
            leftOut += (leftOut.empty() ? "" : ", ") + std::string(fileName ? fileName : "(no file_name)");
            continue;
        }
        ReadRuinMap(map, entry, dlc);
        if (place < kRuinShippedMaps) {
            const char* shipped = kShippedRuinMaps[place];
            if (!map->fileName) {
                map->fileName = KeepRuinString(shipped);
                map->fileNameChecksum = RuinNameChecksum(map->fileName);
            } else if (_stricmp(map->fileName, shipped) != 0) {
                rfa::Log("Ruin map %d is %s, as its table says (the game would have started %s)", place, map->fileName, shipped);
            }
            map->roundTimeMs = kShippedRoundTimeMs;
            map->timeBonusTimeMs = kShippedTimeBonusMs;
            map->scoreboardIndex = place;
            map->damageToScore = kShippedDamageToScore[place];
        } else {
            if (dlc == -1) map->lockedUntilEarned = false;
            rfa::Log("Ruin map %d: %s%s", place, map->fileName ? map->fileName : "(no name)", dlc == -1 ? ", unlocked" : "");
        }
        g_ruinMaps[place] = map;
        ++g_ruinMapCount;
    }
    if (!leftOut.empty()) rfa::Log("Ruin has room for %d maps; left out of its list: %s", kRuinMostMaps, leftOut.c_str());
}

constexpr DWORD kReadRuinMaps = 0x50E690;

// Quitting a Ruin match from its pause menu (rf4_pause_menu_quit_game → 0x58D8C0) goes straight to the
// main menu, and Ruin stays set up: its tables, its map list and its spawn resource reservation
// (0x50E1D0 says so). Every other way out of Ruin leaves it first, through Ruin's exit (0x5613C0: Ruin's
// leaving state, then the state it is given): Ruin's own menu (rf4_wrecking_crew_end_wrecking_crew), a
// load that fails, the death menu, the console's wc_shutdown. So a level loaded next without passing
// through Ruin (the console's `level`) loaded with Ruin's set-up still in place, and the player was gone by
// its first frame: the sound listener read his position from nothing (0x541EAE) and the game crashed. The
// loader's copy of the quit (cdecl, no arguments) does what the game's does, but leaves Ruin on the way
// to the main menu, as those others do.
constexpr DWORD kQuitToMainMenu = 0x58D8C0;
inline const auto StopSoundsA = rfa::game::At<void(__cdecl*)(int, int)>(0xB8AB30);
inline const auto StopSoundsB = rfa::game::At<void(__cdecl*)(int, int)>(0xB8ABF0);
inline const auto PauseGame = rfa::game::At<void(__cdecl*)(int, int, int, int)>(0x520280);  // counted pauses
inline const BYTE& g_multiplayer = *rfa::game::At<const BYTE*>(0x2685118);
inline const auto LeaveMultiplayer = rfa::game::At<void(__cdecl*)(int)>(0x9E5F80);
inline const auto OtherModeSetUp = rfa::game::At<bool(__cdecl*)()>(0x518A50);  // [0x12F5D6E]; its own exit is 0x561340
inline const auto MarkOtherModeQuit = rfa::game::At<void(__cdecl*)(bool)>(0x519680);
inline const auto SetGameState = rfa::game::At<void(__cdecl*)(int state, int)>(0x53FCD0);
inline const auto RuinSetUp = rfa::game::At<bool(__cdecl*)()>(0x50E1D0);
inline const auto LeaveRuin = rfa::game::At<void(__cdecl*)(int thenState)>(0x5613C0);
constexpr int kMainMenuState = 0;

void __cdecl QuitToMainMenu() {
    StopSoundsA(1, 1);
    StopSoundsB(1, 1);
    PauseGame(1, 1, 0, 0);
    if (g_multiplayer) LeaveMultiplayer(1);
    if (OtherModeSetUp()) MarkOtherModeQuit(true);
    if (RuinSetUp()) {
        rfa::Log("Quitting to the main menu: leaving Ruin on the way, as its own menu does");
        LeaveRuin(kMainMenuState);
    } else {
        SetGameState(kMainMenuState, 0);
    }
}

void InstallRuinQuit() {
    if (!rfa::ReplaceFunction(kQuitToMainMenu, reinterpret_cast<const void*>(&QuitToMainMenu)))
        rfa::Log("Could not replace the quit to the main menu; quitting a Ruin match leaves Ruin set up");
}

// Custom missions (the main menu's CUSTOM MISSIONS): RFA-Mod's own single-player missions, run as the game runs
// its downloadable mission pack (Path to War, pack 4): game state 8, the pack's tables and mission layers, its
// first level and mission from dlcNN_sp_levels.xtbl, its own new game and saves. Our pack is pack 7: the folder
// build\dlc07\pc\cache\ in the game folder (dlcp07_misc.vpp_pc with the dlc07_ tables, dlcp07_missions.vpp_pc with
// DLC_Layer_Container.asm_pc and the missions' containers, and the other archives the mode mounts).
//   - The game finds packs by their folders (0x519B50: build\dlcNN), but takes one only if Steam says it is
//     installed: for packs 0..6 an app id from 0x10F86F4, for later ones 0, which Steam never has. The check
//     (SteamApps() vtable +0x18, at 0x51A0CE) is answered yes for app id 0 while our folder is there.
//   - The menu starts Path to War by setting its action 7 (0x5919A0); the menu's frame then finds pack 4
//     (0x5910D5: 0x518D60(4)), selects it (0x5910FB: 0x5196D0(4)) and enters state 8 (0x561310). Those two calls
//     take the pack to start from g_menuPack: 4, or ours for the one start rfa_custom_missions_start asks for.
//   - A pack's level loads from the pack's own folder (0x519550 passes the pack to the level loader 0x6C8630).
//     Ours loads as the campaign's do (pack -1: the base folder and overrides\), so its missions can be on the
//     campaign world, the Guerrilla world or levels made with the editor.
constexpr int kRfaPack = 7;
int g_menuPack = 4;  // the pack the main menu's next DLC start selects (Path to War's, but for ours)
bool g_customMissionsReady = false;

inline const auto FindPack = rfa::game::At<int(__cdecl*)(int pack)>(0x518D60);       // its place in the list, or -1
inline const auto PackHasSpLevels = rfa::game::At<bool(__cdecl*)(int place)>(0x518DE0);  // record +2: dlcNN_sp_levels.xtbl
inline const auto SelectPack = rfa::game::At<void(__cdecl*)(int pack)>(0x5196D0);
inline const auto CurrentPack = rfa::game::At<int(__cdecl*)()>(0x5196E0);  // [0x10F86D4]: the pack being played, -1 the campaign
inline const auto MenuStartPack = rfa::game::At<void(__cdecl*)()>(0x5919A0);       // the main menu's action 7
inline const auto MissionPreset = rfa::game::At<void(__cdecl*)(DWORD)>(0x501C00);
inline const auto MissionNameKey = rfa::game::At<DWORD(__cdecl*)(const char*)>(0xC9B2A0);
inline const auto JoinName = rfa::game::At<void(__cdecl*)(char* out, int size, const char* name, const char* add)>(0xC95FC0);
inline const auto LoadLevel =
    rfa::game::At<bool(__fastcall*)(void* loader, void* unused, const char* zone, int, int, int, int pack, int)>(0x6C8630);
inline const auto FindMission = rfa::game::At<void*(__cdecl*)(const char* name)>(0x501B50);
inline const auto StartMission = rfa::game::At<void(__cdecl*)(void* mission, int)>(0x55F600);
inline void* const kLevelLoader = rfa::game::At<void*>(0x1870630);
inline const char* const kZoneExtension = rfa::game::At<const char*>(0xF83B1C);  // ".rfgzone_pc"

std::wstring RfaPackFolder() { return rfa::RootDir() + L"\\build\\dlc07\\pc\\cache"; }

// The pack as the game found it when it started: its archives are mounted then, and the game reads its tables from
// them by the places it noted. Rebuilt while the game runs (the editor's Build pack, or New level's Custom mission),
// they no longer fit: a new mission is "in" the menu but not the game's tables ("ERROR-LEVEL: <level> has an invalid
// mission info hash", and the level never finishes loading). So the pack's start refuses until the game is restarted.
FILETIME g_packWrittenAtStart = {};
FILETIME PackWritten() {
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    FILETIME latest = {};
    for (const wchar_t* file : {L"\\dlcp07_misc.vpp_pc", L"\\dlcp07_missions.vpp_pc"})
        if (GetFileAttributesExW((RfaPackFolder() + file).c_str(), GetFileExInfoStandard, &data) && CompareFileTime(&data.ftLastWriteTime, &latest) > 0)
            latest = data.ftLastWriteTime;
    return latest;
}

// SteamApps()->BIsDlcInstalled(appId), as the pack scan calls it (this in ECX, the app id on the stack).
bool __fastcall PackInstalled(void* steamApps, void*, DWORD appId) {
    if (appId == 0 && GetFileAttributesW((RfaPackFolder() + L"\\dlcp07_misc.vpp_pc").c_str()) != INVALID_FILE_ATTRIBUTES) {
        static bool logged = false;
        if (!logged) rfa::Log("Custom missions: build\\dlc07 taken as pack %d (no Steam app of its own)", kRfaPack);
        logged = true;
        return true;
    }
    if (!steamApps) return false;
    auto check = reinterpret_cast<bool(__fastcall*)(void*, void*, DWORD)>((*reinterpret_cast<void***>(steamApps))[6]);
    return check(steamApps, nullptr, appId);
}

// The pack menu's New Game (0x576DB0) looks up the first mission by a name written into the game:
// "DLC04_Mission_01" (0x576FF2: push that, call 0x501B50, add esp,4), then reads it (+0x2C) without checking. In
// our pack there is no such mission and the game crashed (exe+0x177011). It takes the first mission of the current
// pack's own dlcNN_sp_levels.xtbl instead (Path to War's is that same DLC04_Mission_01).
// The pack New Game is for, as 0x576DB0 itself finds it: the pack being started (0x5196E0), else the current one.
inline const auto PackStarting = rfa::game::At<int(__cdecl*)()>(0x576D20);
inline const auto SpLevelCount = rfa::game::At<int(__cdecl*)()>(0x519360);
struct SpLevel;
inline const auto SpLevelAt = rfa::game::At<SpLevel*(__cdecl*)(int)>(0x519370);
void* __cdecl FirstPackMission();

int __cdecl FindPackForMenu() { return FindPack(g_menuPack); }
bool g_customMenuActive = false;     // our pack is the one the packs' menu (ui_dlc_menu_pc.lua) is showing
int g_chosenCustomLevel = -1;        // the sp_levels row (of all packs') its New Game starts; -1: the pack's first
void __cdecl SelectPackForMenu() {
    g_customMenuActive = g_menuPack == kRfaPack;
    g_chosenCustomLevel = -1;
    if (g_menuPack != 4) rfa::Log("Custom missions: pack %d selected; the game enters its single-player missions", g_menuPack);
    SelectPack(g_menuPack);
    g_menuPack = 4;
}

// A pack's level (0x519550, cdecl): {int pack; char Level_name[64]; char Mission[32]} from dlcNN_sp_levels.xtbl.
struct SpLevel {
    int pack;
    char level[64];
    char mission[32];
};
static_assert(offsetof(SpLevel, mission) == 0x44, "SpLevel must match the game's record");

// The chosen custom mission's sp_levels row, if one was chosen in the menu and it is still ours.
const SpLevel* ChosenCustomLevel() {
    if (g_chosenCustomLevel < 0 || g_chosenCustomLevel >= SpLevelCount()) return nullptr;
    const SpLevel* level = SpLevelAt(g_chosenCustomLevel);
    return level && level->pack == kRfaPack ? level : nullptr;
}

void* __cdecl FirstPackMission() {
    const int pack = PackStarting();
    if (const SpLevel* chosen = pack == kRfaPack ? ChosenCustomLevel() : nullptr)
        if (void* mission = FindMission(chosen->mission)) return mission;
    for (int i = 0, n = SpLevelCount(); i < n; ++i) {
        const SpLevel* level = SpLevelAt(i);
        if (!level || level->pack != pack) continue;
        if (void* mission = FindMission(level->mission)) return mission;
        rfa::Log("Custom missions: pack %d's first mission %s isn't in its missions table", pack, level->mission);
    }
    if (pack != 4) rfa::Log("Custom missions: no first mission found for pack %d (of %d levels); trying Path to War's", pack, SpLevelCount());
    return FindMission("DLC04_Mission_01");
}
// The world's own mission start nodes: p_world_08_03 (always loaded with the campaign world) holds Mission_01A's,
// autostart on, so the campaign's first mission started over ours (its layers world_08_03_128 and world_08_02_128,
// its scripts). A start node's set-up (0x7EF460) looks its mission up (call 0x501B50 at 0x7EF4DF) and the node isn't
// made when there's none. While one of our missions is the level's (the game's preset, [0x12DF308], is its key),
// only its own start nodes find it.
DWORD g_customMissionKey = 0;
int g_endInPlaceStage = 0;   // a mission of ours (not from a hub) complete and ending in place: 1 in the next update
bool g_missionEndedInPlace = false;  // and ended: the level plays on with none (a load of it starts none again)
inline const DWORD* const kMissionPresetKey = rfa::game::At<const DWORD*>(0x12DF308);
// A mission of our pack (a row of its sp_levels): a hub's start nodes name them.
bool IsOurPackMission(const char* name) {
    for (int i = 0, n = SpLevelCount(); i < n; ++i)
        if (const SpLevel* level = SpLevelAt(i); level && level->pack == kRfaPack && _stricmp(level->mission, name) == 0) return true;
    return false;
}
// Our pack's sp_levels row for a mission (its level), or null.
const SpLevel* OurLevelRow(const char* mission) {
    for (int i = 0, n = mission ? SpLevelCount() : 0; i < n; ++i)
        if (const SpLevel* level = SpLevelAt(i); level && level->pack == kRfaPack && _stricmp(level->mission, mission) == 0) return level;
    return nullptr;
}
void* __cdecl FindMissionForStartNode(const char* name) {
    if (g_customMissionKey && *kMissionPresetKey == g_customMissionKey && name && MissionNameKey(name) != g_customMissionKey && !IsOurPackMission(name)) {
        rfa::Log("Custom missions: the world's start node for %s is left out (the level's mission is ours)", name);
        return nullptr;
    }
    return FindMission(name);
}

// A mission starts when it is asked for (0x5047E0: the mission's index, a checkpoint) and the mission system takes it
// up (0x503DE0); StartMission (0x55F600) above only picks the loading screen. The campaign asks from a start node
// with autostart in the world, or, for a saved game, at the end of the level's load (0x6C9110: the saved mission,
// 0x504D70, with its checkpoint). Ours is asked for there: while the level is ours and no saved mission is, its
// mission (index by 0x504930) is the one the load asks for, from its start (checkpoint -1).
char g_customMissionName[32] = {};
inline const auto SavedMission = rfa::game::At<int(__cdecl*)()>(0x504D70);
inline const auto MissionIndex = rfa::game::At<int(__cdecl*)(const char* name)>(0x504930);
bool IsHubName(const char* name);
void ResumeOurSavedMission(int saved);
int __cdecl MissionForLevelLoad() {
    const int saved = SavedMission();
    if (saved != -1 && CurrentPack() == kRfaPack) ResumeOurSavedMission(saved);
    if (saved != -1 || !g_customMissionKey || *kMissionPresetKey != g_customMissionKey || !g_customMissionName[0]) return saved;
    if (g_missionEndedInPlace) {  // complete and played on (MissionEnd.Stay): the level again with none on
        rfa::Log("Custom missions: %s is over; the level loads with no mission", g_customMissionName);
        return -1;
    }
    if (IsHubName(g_customMissionName)) {  // a hub: the level with no mission on (its givers, in the level, start them)
        rfa::Log("Custom missions: %s is a hub: no mission starts with the level", g_customMissionName);
        return -1;
    }
    const int index = MissionIndex(g_customMissionName);
    static int told = -2;
    if (told != index) rfa::Log("Custom missions: the level's load starts mission %s (index %d)", g_customMissionName, index);
    told = index;
    return index;
}

// Diagnostics while one of our missions plays: why the game won't spawn one of its squads ("sf_spawn_squad: unable
// to spawn"). A squad spawn node's spawn (0x800040, thiscall: the node, -1, 0) gives -1; on the way it makes the squad
// (0x5080A0, thiscall: the spawn's description), which is checked by 0x507DC0 (where and which squad) and 0x508700
// (its +0x98: how it is placed and its team). Each failure while ours plays is logged with those answers (the first 12;
// if none is logged, the node's spawn gave up before making it).
// (Only 0x5080A0 is wrapped: guerrilla_people wraps the node's spawn.)
constexpr DWORD kMakeSquad = 0x5080A0;
using MakeSquadFn = void*(__fastcall*)(BYTE* spawn, void*);
MakeSquadFn g_makeSquad;
inline const auto SpawnCheckWhere = rfa::game::At<bool(__fastcall*)(BYTE* spawn, void*)>(0x507DC0);
inline const auto SpawnCheckPlacing = rfa::game::At<bool(__fastcall*)(BYTE* placing, void*)>(0x508700);
int g_squadLogs = 0;
bool OursPlaying() { return g_customMissionKey && *kMissionPresetKey == g_customMissionKey; }
void* __fastcall MakeSquadHook(BYTE* spawn, void* unused) {
    void* squad = g_makeSquad(spawn, unused);
    if (!squad && spawn && OursPlaying() && g_squadLogs < 12) {
        ++g_squadLogs;
        const float* at = reinterpret_cast<const float*>(spawn);
        const DWORD* d = reinterpret_cast<const DWORD*>(spawn);
        rfa::Log("Custom missions: a squad isn't made: at %.1f %.1f %.1f; squad def %08lX (+34), +38 %08lX, +3C %08lX, +40 %08lX, "
                 "+94 %08lX; placing %ld team %ld (+98, +9C), +B4 %08lX; checks: where/which %d, placing %d",
                 at[0], at[1], at[2], d[0x34 / 4], d[0x38 / 4], d[0x3C / 4], d[0x40 / 4], d[0x94 / 4],
                 static_cast<long>(d[0x98 / 4]), static_cast<long>(d[0x9C / 4]), d[0xB4 / 4],
                 SpawnCheckWhere(spawn, nullptr), SpawnCheckPlacing(spawn + 0x98, nullptr));
    }
    return squad;
}

// The mission complete screen. A pack's mission that ends with sf_mf_mission_success / sf_mission_terminate fades out
// and, with no next mission or completion video, stays black. Our missions end instead with
// sf_mf_mission_failure("RFA_MISSION_COMPLETE"): the game's mission-over screen (ui_failure.lua) comes up, and our
// ui_failure.lua shows MISSION COMPLETE and the mission's name there (asking rfa_custom_mission_won()), then goes back
// to the main menu. sf_mf_mission_failure is 0x94ECF0 (cdecl: the script's call, its owner, its arguments; the reason
// is argument 0, read with 0x93ECC0, thiscall on the call: 0, the arguments, the owner).
constexpr DWORD kMissionFailure = 0x94ECF0;
constexpr size_t kMissionFailurePrologue = 6;  // push ebp / mov ebp,esp / sub esp,8
constexpr char kMissionCompleteReason[] = "RFA_MISSION_COMPLETE";
// A mission's choice of how it ends when complete (the editor's MissionEnd; MissionLayer.CompleteReasonFor):
// RFA_MISSION_COMPLETE the screen above; RFA_MISSION_COMPLETE_STAY, as Guerrilla's, the mission ends where the player
// is and the level plays on with none on; RFA_MISSION_COMPLETE><mission>, it ends so and that mission starts (in the
// same level). Its script shows "Mission complete" on the HUD itself first.
constexpr char kMissionCompleteStayReason[] = "RFA_MISSION_COMPLETE_STAY";
constexpr char kMissionCompleteNextPrefix[] = "RFA_MISSION_COMPLETE>";
// What the game's own success does for a mission, done here for ours (they end through sf_mf_mission_failure, so
// 0x503950 never takes its success branch): 0x500FC0 (thiscall on the mission's record) marks it completed (record
// +0xE8 |= 0x1D: bit 0 is what ec_mission_was_completed and the start nodes read) and gives its completion_achievement
// (+0x34, 0x554F30); in the main campaign only, statistics. The game's success also chains Next_Mission through the
// world's start nodes and the level loader, which ours don't have (and which reloaded the level and ran out of pool).
inline const auto MarkMissionCompleted = rfa::game::At<void(__fastcall*)(void* record, void*)>(0x500FC0);
// The editor's missions fail with these (MissionLayer: a time limit run out, the mission's area left too long); the
// screen says MISSION FAILED with the line here. Another reason of ours shows as it is.
struct FailedReason { const char* reason; const char* line; };
constexpr FailedReason kFailedReasons[] = {
    {"RFA_FAILED_TIME", "OUT OF TIME"},
    {"RFA_FAILED_AREA", "YOU LEFT THE MISSION AREA"},
    {"RFA_FAILED_ALLY", "AN ALLY WAS KILLED"},
    {"RFA_FAILED_TARGET", "THE TARGET WAS DESTROYED"},
    {"RFA_FAILED", ""},  // an event's "end the mission: failed" with no line of its own
};
using MissionFailureFn = void(__cdecl*)(void* call, void* owner, void* args);
MissionFailureFn g_missionFailure;
inline const auto ScriptArgument = rfa::game::At<const char*(__fastcall*)(void* call, void*, int index, void* args, void* owner)>(0x93ECC0);
std::string g_customMissionWon;  // the label of the mission of ours just completed (or failed), until the next level loads
bool g_customMissionFailed = false;  // it failed (MISSION FAILED), rather than completed
std::string g_customMissionFailLine;  // why, for the screen's line
bool g_customMissionPlayOn = false;  // complete, and the level plays on (MissionEnd.Stay / Next): the screen's CONTINUE closes it
bool g_customMissionSector = false;  // the screen is SECTOR LIBERATED (a sector of ours), not a mission's
bool g_ourScreenOpen = false;        // a screen we opened is up (ui_failure.lua tells us it closed: rfa_custom_screen_closed)
// The game opens that screen itself only in its campaign state: the mission's end (0x503950) calls 0x578D30 when
// 0x53FE80 (the game state's kind) is 2, and a pack's mode isn't. So it is opened here as 0x578D30 does: the heading
// and the line under it (0x135AE60, 64 bytes; 0x135ADE0, 128; ui_failure.lua's fail_header_responder reads them), then
// the screens 21 and 24 (ui_failure) pushed on the screen stack (0x58C040, thiscall on 0x135CE10: the screen).
inline char* const kFailureHeading = rfa::game::At<char*>(0x135AE60);
inline char* const kFailureLine = rfa::game::At<char*>(0x135ADE0);
inline void* const kScreenStack = rfa::game::At<void*>(0x135CE10);
inline const auto PushScreen = rfa::game::At<void(__fastcall*)(void* stack, void*, int screen)>(0x58C040);
constexpr int kFailureBackdropScreen = 0x15, kFailureScreen = 0x18;
// Any other failure of ours (the editor's time limits and mission areas) opens the same screen with MISSION FAILED, for
// the same reason: a pack's mode opens none, and the mission ends to black.
// Hubs (the editor's MissionHub: a mission named <name>_hub). A hub is played as a mission of its own; its mission
// givers offer their missions, on the same level, through sf_mf_mission_failure("?<mission>") (HubLayer): not a
// failure but an offer. The loader opens the game's popup (rf4_popup_create, as the pause menu asks "quit?") with the
// mission's description and Accept / Cancel; its answer comes back as rfa_custom_missions_accept(true / false).
// Accepted, the hub ends as sf_mission_terminate ends a mission (0x504B70) and, once no mission is on (active and
// requested -1, checked each frame in the mission system's update, 0x503DE0), the mission is asked for (0x5047E0: the
// index, from its start). A mission played from a hub, over (complete or failed: our missions end with
// sf_mf_mission_failure), brings the hub back the same way instead of the mission-over screen. The hub and the
// mission fade in as they start (their scripts' sf_hud_fade_in), as terminate fades out.
std::string g_hubMission;      // the hub this stay in the packs' mode began on, or ""
std::string g_offeredMission;  // the mission the popup is offering
std::string g_offerToShow;     // the offer to open at the next update, or "" (see ShowOffer)
DWORD g_offerShownAt = 0;
int g_pendingMission = -1;     // the mission to start once none is on, or -1
std::string g_pendingName;
rfa::game::lua_State* g_uiLua = nullptr;  // the menus' and HUD's Lua (where RegisterLuaFunctions put ours)
inline const auto TerminateMission = rfa::game::At<void(__cdecl*)()>(0x504B70);
inline const auto MissionSuccess = rfa::game::At<int(__cdecl*)()>(0x504C00);  // sf_mf_mission_success's work
// Ending a mission in place (a hub's: the level goes on with none on). The game itself only ends one at the level's
// shutdown (0x540C20 -> 0x503900: 0x503950 unless [C6], the mission's layers taken away (0x503320), the preset key
// cleared (0x501C10), active / requested / saved -1). 0x503950 is skipped ([C6] set first): it ends the mission as
// succeeded or failed by [C7]; failed is "Mission Failed" (GAME OVER in a pack's mode), and succeeded asks the world
// for the next mission's start (0x6D9FE0 with -1), which loaded the level again and ran out of level pool. So, in the
// mission system's update after the mission's script said it's over: [C6], then 0x503900, then the hub's preset key.
inline const auto MissionCleanup = rfa::game::At<void(__cdecl*)()>(0x503900);
inline const auto MissionPlayerLock = rfa::game::At<bool(__cdecl*)(bool on)>(0x504CC0);
inline BYTE* const kMissionEndFlags = rfa::game::At<BYTE*>(0x12E18C4);  // +0 over, +1 terminate, +2 ended, +3 succeeded
int g_hubEndStage = 0;   // 0 none; 1 to end in the next update (MissionUpdateHook)
inline const auto RequestMission = rfa::game::At<void(__cdecl*)(int index, int checkpoint, bool flag)>(0x5047E0);
inline const int* const kActiveMission = rfa::game::At<const int*>(0x10F80C8);
inline const int* const kRequestedMission = rfa::game::At<const int*>(0x10F80CC);
constexpr DWORD kMissionUpdate = 0x503DE0;
constexpr size_t kMissionUpdatePrologue = 6;  // push ebp / mov ebp,esp / sub esp,18h
using MissionUpdateFn = void(__cdecl*)();
MissionUpdateFn g_missionUpdate;

bool IsHubName(const char* name) {
    const size_t n = name ? strlen(name) : 0;
    return n > 4 && _stricmp(name + n - 4, "_hub") == 0;
}

// Starts a mission once none is on (MissionUpdateHook), ending the one on first if there is one. (A hub is no mission:
// its givers' missions start with none on.)
void SwitchToMission(const std::string& name) {
    const int index = MissionIndex(name.c_str());
    if (index < 0) {
        rfa::Log("Custom missions: mission %s isn't in the missions tables; staying", name.c_str());
        return;
    }
    g_pendingMission = index;
    g_pendingName = name;
    if (*kActiveMission == -1) return;
    rfa::Log("Custom missions: ending %s for %s", g_customMissionName, name.c_str());
    TerminateMission();
}

// ---- Sectors (the editor's MissionSector): parts of a custom level liberated once every one of their missions is
// complete and every one of their targets destroyed. The pack lists them (build\dlc07\pc\cache\dlc07_sectors.txt:
// name, level, missions, target count, tab-separated); each target's watcher in the level reports it destroyed with
// sf_mf_mission_failure("#<sector>:<target>"). What's done is kept in custom_missions_progress.txt in the game folder
// (lines "mission <name>", "target <sector>:<n>", "sector <name>"), so a liberation is kept between sessions. A
// liberated sector shows SECTOR LIBERATED on the same screen as MISSION COMPLETE (ui_failure.lua, in green): after
// the mission's own screen when a mission's end liberates it (the screen asks rfa_custom_sector_next), else opened
// here in the mission system's update once none of ours is up.
struct CustomSector {
    std::string name, level;
    std::vector<std::string> missions;
    int targets = 0;
};
std::vector<CustomSector> g_sectors;
std::set<std::string> g_doneMissions, g_doneTargets, g_liberatedSectors;  // lower case
bool g_progressRead = false;
std::deque<std::string> g_sectorScreens;  // sectors liberated, their screen still to show
DWORD g_sectorQueuedAt = 0;

std::string LowerCase(std::string text) {
    for (char& c : text) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return text;
}
std::string ScreenLabel(std::string text) {
    for (char& c : text) c = c == '_' ? ' ' : static_cast<char>(toupper(static_cast<unsigned char>(c)));
    return text;
}
void ReadSectors() {
    g_sectors.clear();
    std::ifstream file(RfaPackFolder() + L"\\dlc07_sectors.txt");
    for (std::string line; std::getline(file, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        std::vector<std::string> fields;
        for (size_t start = 0;;) {
            const size_t tab = line.find('\t', start);
            fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
            if (tab == std::string::npos) break;
            start = tab + 1;
        }
        if (fields.size() < 4 || fields[0].empty()) continue;
        CustomSector sector;
        sector.name = fields[0];
        sector.level = fields[1];
        for (size_t start = 0; start < fields[2].size();) {
            const size_t comma = fields[2].find(',', start);
            const std::string m = fields[2].substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            if (!m.empty()) sector.missions.push_back(m);
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        sector.targets = atoi(fields[3].c_str());
        g_sectors.push_back(sector);
    }
    if (!g_sectors.empty()) rfa::Log("Custom missions: %zu sector(s) in the pack", g_sectors.size());
}
std::wstring ProgressPath() { return rfa::RootDir() + L"\\custom_missions_progress.txt"; }
void ReadProgress() {
    if (g_progressRead) return;
    g_progressRead = true;
    std::ifstream file(ProgressPath());
    for (std::string line; std::getline(file, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t space = line.find(' ');
        if (space == std::string::npos) continue;
        const std::string kind = line.substr(0, space), what = LowerCase(line.substr(space + 1));
        if (kind == "mission") g_doneMissions.insert(what);
        else if (kind == "target") g_doneTargets.insert(what);
        else if (kind == "sector") g_liberatedSectors.insert(what);
    }
}
void KeepProgress(const std::string& line) {
    std::ofstream file(ProgressPath(), std::ios::app);
    file << line << "\r\n";
}
bool SectorDone(const CustomSector& sector) {
    if (sector.missions.empty() && sector.targets <= 0) return false;
    for (const std::string& m : sector.missions)
        if (!g_doneMissions.count(LowerCase(m))) return false;
    for (int k = 0; k < sector.targets; ++k)
        if (!g_doneTargets.count(LowerCase(sector.name) + ":" + std::to_string(k))) return false;
    return true;
}
std::string SectorLine(const CustomSector& sector) {
    std::string line = ScreenLabel(sector.name);
    std::string tally;
    if (!sector.missions.empty()) tally += std::to_string(sector.missions.size()) + (sector.missions.size() == 1 ? " MISSION" : " MISSIONS");
    if (sector.targets > 0) tally += (tally.empty() ? "" : ", ") + std::to_string(sector.targets) + (sector.targets == 1 ? " TARGET DESTROYED" : " TARGETS DESTROYED");
    return tally.empty() ? line : line + "   " + tally;
}
void CheckSectors() {
    for (const CustomSector& sector : g_sectors) {
        const std::string key = LowerCase(sector.name);
        if (g_liberatedSectors.count(key) || !SectorDone(sector)) continue;
        g_liberatedSectors.insert(key);
        KeepProgress("sector " + sector.name);
        g_sectorScreens.push_back(sector.name);
        g_sectorQueuedAt = GetTickCount();
        rfa::Log("Custom missions: sector %s liberated", sector.name.c_str());
    }
}
void SectorMissionCompleted(const char* mission) {
    if (!mission || !mission[0]) return;
    ReadProgress();
    if (g_sectors.empty()) ReadSectors();
    if (g_doneMissions.insert(LowerCase(mission)).second) KeepProgress(std::string("mission ") + mission);
    CheckSectors();
}
void SectorTargetDestroyed(const char* report) {  // "<sector>:<n>"
    if (!report || !strchr(report, ':')) return;
    ReadProgress();
    if (g_sectors.empty()) ReadSectors();
    if (g_doneTargets.insert(LowerCase(report)).second) {
        KeepProgress(std::string("target ") + report);
        rfa::Log("Custom missions: sector target %s destroyed", report);
    }
    CheckSectors();
}
const CustomSector* SectorNamed(const std::string& name) {
    for (const CustomSector& sector : g_sectors)
        if (_stricmp(sector.name.c_str(), name.c_str()) == 0) return &sector;
    return nullptr;
}
// A liberation no mission's screen will show (a target destroyed in free play, a mission played from a hub): SECTOR
// LIBERATED opened here, a moment after, once none of our screens is up and no mission is ending.
void ShowPendingSector() {
    if (g_sectorScreens.empty() || g_ourScreenOpen || g_endInPlaceStage || g_hubEndStage || GetTickCount() - g_sectorQueuedAt < 1500) return;
    const CustomSector* sector = SectorNamed(g_sectorScreens.front());
    g_sectorScreens.pop_front();
    if (!sector) return;
    g_customMissionWon = ScreenLabel(sector->name);
    g_customMissionFailed = false;
    g_customMissionFailLine = SectorLine(*sector);
    g_customMissionPlayOn = true;
    g_customMissionSector = true;
    g_ourScreenOpen = true;
    strncpy_s(kFailureHeading, 64, "SECTOR LIBERATED", _TRUNCATE);
    strncpy_s(kFailureLine, 128, g_customMissionFailLine.c_str(), _TRUNCATE);
    PushScreen(kScreenStack, nullptr, kFailureBackdropScreen);
    PushScreen(kScreenStack, nullptr, kFailureScreen);
    rfa::Log("Custom missions: SECTOR LIBERATED shows for %s", sector->name.c_str());
}

// A world opened again from a save (LOAD CHECKPOINT, a death's respawn, a save slot) while our pack is played: its
// mission (the save's, 0x504D70) is one of ours, and ours again as LoadSpLevel would make it, so our hooks take it
// for ours (OursPlaying: the game's preset [0x12DF308] its key) and its end, sectors and screens work as they did.
void ResumeOurSavedMission(int saved) {
    for (int i = 0, n = SpLevelCount(); i < n; ++i) {
        const SpLevel* level = SpLevelAt(i);
        if (!level || level->pack != kRfaPack || MissionIndex(level->mission) != saved) continue;
        const DWORD key = MissionNameKey(level->mission);
        const bool already = g_customMissionKey == key && *kMissionPresetKey == key;
        g_customMissionKey = key;
        MissionPreset(key);
        if (_stricmp(g_customMissionName, level->mission) != 0) {
            strncpy_s(g_customMissionName, level->mission, _TRUNCATE);
            g_customMissionWon.clear();
            g_customMissionFailed = false;
            g_customMissionFailLine.clear();
            ReadSectors();
            ReadProgress();
        }
        g_missionEndedInPlace = false;
        g_endInPlaceStage = 0;
        if (!already) rfa::Log("Custom missions: %s goes on from a save or checkpoint (mission index %d)", level->mission, saved);
        return;
    }
}

void ShowOffer();
void __cdecl MissionUpdateHook() {
    if (!g_offerToShow.empty()) ShowOffer();
    if (g_hubEndStage == 1) {
        kMissionEndFlags[2] = 1;  // "ended": 0x503900 leaves out 0x503950
        if (*kActiveMission != -1) MissionCleanup();
        kMissionEndFlags[0] = kMissionEndFlags[1] = kMissionEndFlags[2] = kMissionEndFlags[3] = 0;
        MissionPlayerLock(false);
        g_hubEndStage = 0;
        g_customMissionKey = MissionNameKey(g_hubMission.c_str());  // the hub's again (OursPlaying)
        MissionPreset(g_customMissionKey);
        rfa::Log("Custom missions: %s ended; back in the hub %s (active %d)", g_customMissionName, g_hubMission.c_str(), *kActiveMission);
        strncpy_s(g_customMissionName, g_hubMission.c_str(), _TRUNCATE);
    }
    if (g_endInPlaceStage == 1) {  // as the hub's: the mission's layers go, the level stays; ours is still the level's
        kMissionEndFlags[2] = 1;
        if (*kActiveMission != -1) MissionCleanup();
        kMissionEndFlags[0] = kMissionEndFlags[1] = kMissionEndFlags[2] = kMissionEndFlags[3] = 0;
        MissionPlayerLock(false);
        g_endInPlaceStage = 0;
        g_missionEndedInPlace = true;
        MissionPreset(g_customMissionKey);  // (0x501C10 cleared it: our start nodes and hooks still count the level ours)
        rfa::Log("Custom missions: %s ended in place (active %d)%s", g_customMissionName, *kActiveMission,
                 g_pendingMission >= 0 ? (", next: " + g_pendingName).c_str() : "; the level plays on");
    }
    ShowPendingSector();
    if (g_pendingMission >= 0 && *kActiveMission == -1 && *kRequestedMission == -1) {
        const int index = g_pendingMission;
        g_pendingMission = -1;
        g_customMissionKey = MissionNameKey(g_pendingName.c_str());
        MissionPreset(g_customMissionKey);
        strncpy_s(g_customMissionName, g_pendingName.c_str(), _TRUNCATE);
        g_customMissionWon.clear();
        g_customMissionFailed = false;
        g_customMissionFailLine.clear();
        g_missionEndedInPlace = false;
        rfa::Log("Custom missions: starting %s (index %d)", g_customMissionName, index);
        RequestMission(index, -1, false);
    }
    g_missionUpdate();
}

// A giver's offer: the game's popup, its body the mission's description string. The script function that asks
// (sf_mf_mission_failure, mid-way through the handler's step) only notes it; the popup is opened at the start of the
// next mission-system update (MissionUpdateHook, the main loop's thread), through the game's own vint_lua console
// command (0xC7BDB0), as rfa_qol's live analysis runs Lua. (Calling Lua directly from the hook crashed: the address
// taken for lua_pcall, 0xD90FC0, was never checked and isn't it.)
inline const auto RunConsoleCommand = rfa::game::At<int(__cdecl*)(const char* format, ...)>(0xC7BDB0);

void OfferMission(const char* mission) {
    if (!mission || !mission[0] || MissionIndex(mission) < 0) {
        rfa::Log("Custom missions: a giver offered %s, which isn't in the missions tables", mission ? mission : "?");
        return;
    }
    if (g_offeredMission == mission && GetTickCount() - g_offerShownAt < 3000) return;  // held: one popup
    g_offerToShow = mission;
}

void ShowOffer() {
    const std::string mission = g_offerToShow;
    g_offerToShow.clear();
    g_offeredMission = mission;
    g_offerShownAt = GetTickCount();
    std::string tag = "RFA_";
    for (char c : mission) tag += static_cast<char>(toupper(static_cast<unsigned char>(c)));
    tag += "_DESC";
    // Single quotes only: the console line wraps the code in double quotes.
    const std::string code =
        "function rfa_custom_missions_offer_return(value) "
        "if rfa_custom_missions_accept ~= nil then rfa_custom_missions_accept(value == 1) end end "
        "rf4_popup_create('" + tag + "', 'rfa_custom_missions_offer_return', {'MENU_ACCEPT', 'MENU_CANCEL'}, 2)";
    const std::string line = "vint_lua \"" + code + "\"";
    const int result = RunConsoleCommand("%s", line.c_str());
    rfa::Log("Custom missions: %s offered (vint_lua %d)", mission.c_str(), result);
}

void __cdecl MissionFailureHook(void* call, void* owner, void* args) {
    bool ours = false;
    if (call && OursPlaying()) {
        const char* reason = ScriptArgument(call, nullptr, 0, args, owner);
        if (reason && reason[0] == '!') {  // a giver's mission taken (HubLayer, in the hub level): it starts
            if (*kActiveMission != -1) return;  // (one is on already)
            rfa::Log("Custom missions: %s accepted at %s", reason + 1, g_hubMission.c_str());
            SwitchToMission(reason + 1);
            return;
        }
        if (reason && reason[0] == '?') {  // an offer through the game's popup (not used: "document not found" in play)
            OfferMission(reason + 1);
            return;
        }
        if (reason && reason[0] == '#') {  // a sector's target destroyed (SectorLayer): kept, and maybe its liberation
            SectorTargetDestroyed(reason + 1);
            return;
        }
        const bool complete = reason && (_stricmp(reason, kMissionCompleteReason) == 0 || _stricmp(reason, kMissionCompleteStayReason) == 0
                                         || _strnicmp(reason, kMissionCompleteNextPrefix, sizeof(kMissionCompleteNextPrefix) - 1) == 0);
        if (complete && g_endInPlaceStage == 0 && g_hubEndStage == 0)
            if (void* record = FindMission(g_customMissionName)) {
                MarkMissionCompleted(record, nullptr);
                rfa::Log("Custom missions: %s marked completed (its achievement, if any, given)", g_customMissionName);
            }
        if (complete && g_endInPlaceStage == 0 && g_hubEndStage == 0)
            SectorMissionCompleted(g_customMissionName);  // (a sector it liberates shows after its screen)
        if (!g_hubMission.empty() && _stricmp(g_customMissionName, g_hubMission.c_str()) != 0) {  // played from a hub
            // Ended as the game's own "mission - success" does (0x504C00: [0x12E18C4] and [0x12E18C7] set): the
            // mission system ends it with no GAME OVER and no mission after it, and the hub's level goes on with
            // none on. (Its failure, or terminate 0x504B70, ends with "Mission Failed": GAME OVER in this mode.)
            if (g_hubEndStage != 0) return;  // ending already
            rfa::Log("Custom missions: %s %s; back to the hub %s", g_customMissionName, complete ? "complete" : "failed", g_hubMission.c_str());
            g_hubEndStage = 1;
            return;
        }
        if (complete && _stricmp(reason, kMissionCompleteReason) != 0) {  // ending in place: on in the level, or the next
            if (g_endInPlaceStage != 0) return;  // ending already
            const char* next = _strnicmp(reason, kMissionCompleteNextPrefix, sizeof(kMissionCompleteNextPrefix) - 1) == 0
                                   ? reason + sizeof(kMissionCompleteNextPrefix) - 1 : nullptr;
            bool inPlace = true;
            if (next) {
                const SpLevel* from = OurLevelRow(g_customMissionName);
                const SpLevel* to = OurLevelRow(next);
                const int index = to ? MissionIndex(next) : -1;
                if (!from || !to || index < 0 || _stricmp(from->level, to->level) != 0) {
                    rfa::Log("Custom missions: %s's next mission %s isn't one of ours on its level (%s); the mission-over screen instead",
                             g_customMissionName, next, to ? to->level : "not in the pack");
                    inPlace = false;
                    reason = kMissionCompleteReason;
                } else {
                    g_pendingMission = index;  // started once this one is gone (MissionUpdateHook)
                    g_pendingName = to->mission;
                }
            }
            if (inPlace) {
                // MISSION COMPLETE on the mission-over screen, as the menu's ending has it, but its CONTINUE closes the
                // screen (ui_failure.lua: rf4_pop_ui, as the pause menu's Back) and the level plays on: the mission is
                // ended in place in the next update (MissionUpdateHook).
                auto label = [](const std::string& name) {
                    std::string l = name;
                    for (char& c : l) c = c == '_' ? ' ' : static_cast<char>(toupper(static_cast<unsigned char>(c)));
                    return l;
                };
                g_customMissionWon = label(g_customMissionName);
                g_customMissionFailed = false;
                g_customMissionFailLine = next ? g_customMissionWon + "   NEXT: " + label(g_pendingName) : g_customMissionWon;
                g_customMissionPlayOn = true;
                g_customMissionSector = false;
                g_ourScreenOpen = true;
                strncpy_s(kFailureHeading, 64, "MISSION COMPLETE", _TRUNCATE);
                strncpy_s(kFailureLine, 128, g_customMissionFailLine.c_str(), _TRUNCATE);
                PushScreen(kScreenStack, nullptr, kFailureBackdropScreen);
                PushScreen(kScreenStack, nullptr, kFailureScreen);
                rfa::Log("Custom missions: %s complete; the mission-over screen opens, then it ends in place%s", g_customMissionName,
                         next ? " and its next mission starts" : "");
                g_endInPlaceStage = 1;
                return;
            }
        }
        ours = true;
        g_customMissionWon = g_customMissionName;
        for (char& c : g_customMissionWon) c = c == '_' ? ' ' : static_cast<char>(toupper(static_cast<unsigned char>(c)));
        g_customMissionFailed = !complete;
        g_customMissionFailLine = g_customMissionWon;
        if (g_customMissionFailed) {
            g_customMissionFailLine = reason && reason[0] ? reason : "";
            for (const FailedReason& known : kFailedReasons)
                if (reason && _stricmp(reason, known.reason) == 0) g_customMissionFailLine = known.line;
        }
    }
    g_missionFailure(call, owner, args);
    if (ours) {
        g_customMissionSector = false;
        g_ourScreenOpen = true;
        strncpy_s(kFailureHeading, 64, g_customMissionFailed ? "MISSION FAILED" : "MISSION COMPLETE", _TRUNCATE);
        strncpy_s(kFailureLine, 128, g_customMissionFailLine.c_str(), _TRUNCATE);
        PushScreen(kScreenStack, nullptr, kFailureBackdropScreen);
        PushScreen(kScreenStack, nullptr, kFailureScreen);
        rfa::Log("Custom missions: %s %s; the mission-over screen opens", g_customMissionName,
                 g_customMissionFailed ? ("failed: " + g_customMissionFailLine).c_str() : "complete");
    }
}

// A level of its own archive (build\pc\cache\<level>.vpp_pc: the editor's new levels, in overrides\, and the game's
// Ruin maps) rather than a zone of a streamed world (world_08_03 of the campaign's world_l0 and zonescript_world). The
// level loader (0x6C8630) takes which by its third argument, kept at loader +0x2514 bit 6 ("single"; 0x6C91F0 opens
// the level's own archive then, and skips the world's territory set-up at 0x6C9843): Ruin's match start (0x50F4F5)
// passes 1, a pack's level (0x519550) 0. A custom mission's level is taken as one of its own when such an archive is
// there.
bool IsSingleArchiveLevel(const char* level) {
    if (!level || !level[0] || strchr(level, '\\') || strchr(level, '/')) return false;
    std::wstring name;
    for (const char* c = level; *c; ++c) name += static_cast<wchar_t>(static_cast<unsigned char>(*c));
    for (const wchar_t* folder : {L"\\overrides\\build\\pc\\cache\\", L"\\build\\pc\\cache\\"})
        if (GetFileAttributesW((rfa::RootDir() + folder + name + L".vpp_pc").c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    // A level in user_maps\ (served as build\pc\cache\<level>.vpp_pc).
    SharedFiles shared;
    return g_newFiles.count("build\\pc\\cache\\" + Lower(level) + ".vpp_pc") != 0;
}

// The level's archives are mounted by 0x6B40D0 (cdecl: the level's name, streamed, the DLC pack or -1), called from the
// level's open (0x6C91F0) at 0x6C971C. "Streamed" asks for a world's layers, <level>_l0.vpp_pc and on; without it the
// level's own archive, build\pc\cache\<level>.vpp_pc. The open passes streamed unless a Ruin match is on (0x511930)
// or multiplayer ([0x2685118]), whatever the single flag says, so a custom mission on a level of its own archive asked
// for ruin01_l0.vpp_pc ("Could not find territory ruin01.rfgzone_pc"). While one of ours loads with the single flag
// (loader +0x2514 bit 6, set by LoadSpLevel), its archive is asked for as Ruin's are: not streamed, from no pack.
// A world opened again from a save (LOAD CHECKPOINT; a save slot) doesn't come through LoadSpLevel: the open
// (0x6C91F0) reads the level's name from the save and asks for its archives streamed, with the single flag clear, so
// a custom mission's level of its own archive wasn't found ("asked for build\pc\cache\ruin01_l0.vpp_pc"; the load
// failed, back to the main menu). While our pack is the one being played (0x5196E0, [0x10F86D4]), a level that is
// one archive is mounted as one, and the single flag is set as LoadSpLevel's load sets it: the open then also skips
// the world's territory set-up (0x6C9843), as it does for one loaded from the menu.
inline const auto MountLevelArchives = rfa::game::At<char(__cdecl*)(const char* level, int streamed, int pack)>(0x6B40D0);
char __cdecl MountLevelArchivesHook(const char* level, int streamed, int pack) {
    {
        // The level being loaded, whose replacements (user_maps) the game gets from now on.
        AcquireSRWLockExclusive(&g_filesLock);
        g_activeLevel = level ? Lower(level) : "";
        const bool replaces = g_levelReplacements.count(g_activeLevel) != 0;
        ReleaseSRWLockExclusive(&g_filesLock);
        if (replaces) rfa::Log("user_maps: %s loads with its own replacements", level);
    }
    BYTE& flags = *(static_cast<BYTE*>(kLevelLoader) + 0x2514);
    if (streamed && g_customMissionKey && (flags & 0x40)) {
        rfa::Log("Custom missions: %s mounted as a level of its own archive (not a streamed world)", level ? level : "?");
        streamed = 0;
        pack = -1;
    } else if (streamed && CurrentPack() == kRfaPack && IsSingleArchiveLevel(level)) {
        rfa::Log("Custom missions: %s opened again (a checkpoint or a save): mounted as a level of its own archive", level ? level : "?");
        flags |= 0x40;
        streamed = 0;
        pack = -1;
    }
    return MountLevelArchives(level, streamed, pack);
}

// 0x6C8890: the level loader's mission preset (thiscall: the key; [loader+0x2594]).
inline const auto SetLevelMissionPreset = rfa::game::At<bool(__fastcall*)(void* loader, void* unused, DWORD key)>(0x6C8890);
void __cdecl LoadSpLevel(SpLevel* level) {
    if (!level) return;
    if (level->pack == kRfaPack)  // New Game takes the pack's first row; the menu may have chosen another of ours
        if (const SpLevel* chosen = ChosenCustomLevel()) level = const_cast<SpLevel*>(chosen);
    // The level loader keeps its own preset (loader +0x2594, set by 0x6C8890 as the campaign's New Game does) and
    // hands it to 0x501C00 while the level loads (0x6C8A00), then clears it: 0 there undid ours, so the first mission
    // (Mission_01A) was the one running, with its layers and scripts. Both are set.
    const DWORD key = MissionNameKey(level->mission);
    g_customMissionKey = level->pack == kRfaPack ? key : 0;
    g_customMissionWon.clear();
    g_customMissionFailed = false;
    g_customMissionFailLine.clear();
    strncpy_s(g_customMissionName, level->mission, _TRUNCATE);
    g_hubMission = level->pack == kRfaPack && IsHubName(level->mission) ? level->mission : "";
    g_pendingMission = -1;
    g_offeredMission.clear();
    g_offerToShow.clear();
    g_hubEndStage = 0;
    g_endInPlaceStage = 0;
    g_missionEndedInPlace = false;
    g_ourScreenOpen = false;
    g_sectorScreens.clear();
    if (level->pack == kRfaPack) { ReadSectors(); ReadProgress(); }
    if (!g_hubMission.empty()) rfa::Log("Custom missions: %s is a hub: its givers' missions start from it and come back to it", level->mission);
    MissionPreset(key);
    SetLevelMissionPreset(kLevelLoader, nullptr, key);
    char zone[64];
    JoinName(zone, sizeof(zone), level->level, kZoneExtension);
    const int pack = level->pack == kRfaPack ? -1 : level->pack;
    const bool single = level->pack == kRfaPack && IsSingleArchiveLevel(level->level);
    if (level->pack == kRfaPack)
        rfa::Log("Custom missions: loading %s from the game's own folders%s, then mission %s", zone,
                 single ? " (a level of its own archive, as Ruin loads its maps)" : "", level->mission);
    LoadLevel(kLevelLoader, nullptr, zone, 1, single ? 1 : 0, 0, pack, 0);
    if (void* mission = FindMission(level->mission)) StartMission(mission, -1);
    else if (level->pack == kRfaPack) rfa::Log("Custom missions: mission %s isn't in the missions tables", level->mission);
}

// The precache (the textures and the rest that a world's zones share, in build\pc\cache\<group>_precache.vpp_pc)
// is picked per zone from a table that 0x6B47D0(pack) reads: the game's precache.xtbl, or a pack's
// dlcNN_precache.xtbl. Choosing a pack (0x517A3F) reads the pack's own, and ours has none of the world's groups, so
// every zone took the pack's empty "dlc07" precache: the start zone waited for its textures for ever (the loading
// screen stayed up; "start_zone->state == WZS_LOADED"). Our pack's levels are the game's worlds: it reads the game's.
inline const auto ReadPrecacheTable = rfa::game::At<void(__cdecl*)(int pack)>(0x6B47D0);
void __cdecl PrecacheTableForPack(int pack) {
    if (pack == kRfaPack) rfa::Log("Custom missions: the world's zones take the game's precache (precache.xtbl)");
    ReadPrecacheTable(pack == kRfaPack ? -1 : pack);
}

// The bytes a patch replaces, checked first (this build's code).
bool PatchIfAs(DWORD at, std::initializer_list<BYTE> expected, const BYTE* bytes, size_t size, const char* what) {
    const BYTE* code = reinterpret_cast<const BYTE*>(at);
    size_t i = 0;
    for (BYTE b : expected) {
        if (code[i++] != b) {
            rfa::Log("Custom missions: the game's code for %s (0x%08lX) isn't as expected; custom missions are off", what, at);
            return false;
        }
    }
    return rfa::PatchCode(reinterpret_cast<void*>(at), bytes, size);
}
void MakeCall(BYTE* code, DWORD from, const void* to) {
    code[0] = 0xE8;
    const LONG distance = static_cast<LONG>(reinterpret_cast<DWORD>(to) - (from + 5));
    memcpy(code + 1, &distance, 4);
}

// The level pool ("level", 0x26AF7A8): made once at start-up by 0xA46B06 (mov [ebp-1F4h], 500000h; then +60000h
// when [0x26AEB98]): 5.375 MB. The single-player mission packs' mode puts its pack's tables and missions in it too
// (0x517B72 and the rest of 0x5174xx..0x51A3xx), and with the campaign world (or the Guerrilla world) loaded as a
// pack's level it ran out ("Failed aligned alloc ... in level pool", then a crash). 9 MB (+60000h) gives both room.
constexpr DWORD kLevelPoolSizeAt = 0xA46B0C, kGameLevelPool = 0x500000, kLevelPool = 0x900000;
void InstallLevelPoolSize() {
    if (rfa::CodeValue(kLevelPoolSizeAt) != kGameLevelPool) {
        rfa::Log("Level pool: the game's start-up isn't as expected (0x%08lX); it keeps its own size", rfa::CodeValue(kLevelPoolSizeAt));
        return;
    }
    if (rfa::PatchCode(reinterpret_cast<void*>(kLevelPoolSizeAt), &kLevelPool, sizeof(kLevelPool)))
        rfa::Log("Level pool: %lu KB (the game's %lu KB), for custom missions' and the packs' levels", (kLevelPool + 0x60000) / 1024,
                 (kGameLevelPool + 0x60000) / 1024);
}

// The game holds at most 32 missions (the game's and every pack's), and the game and the other packs take 28.
// - The records: {base, capacity, count} at 0x12DF808, its 32 records (0xEC bytes, made by 0x502210) inline at
//   0x12DF814 (static start-up, 0xF1D220). A row takes the next one (0x502540) through 0xD58370, whose growing
//   (0x7476F0) always fails, so the missions table's reader (0x5008E0) stops at the first that doesn't fit.
// - The names: a hash map of mission name -> index at 0x12E1608, 32 entries of byte indices. Only the reader
//   inserts (0x500A54), the start-up clears (0x501ABB) and MissionIndex (0x504930) finds; nothing else reads it.
// - The strings: the missions' names, descriptions, thumbnails and the rest go in the "Mission Names" string pool
//   (0x12E15A8), 0xC00 bytes from 0x501A40 (0x501A5C allocates it, 0x501A97 gives its size). A string that
//   doesn't fit fails the row.
// Each is made bigger once, as the start-up (0x501A40) begins on the missions: the records are moved to kMissions
// of our own (0x501ADC, which empties them: there's none to move yet), the map is ours, and the pool is
// kMissionNames bytes. Every other user goes through the array's count and get (0x55B3D0, 0x502520), and the
// game's other lists of missions (the background videos' and the outfits' maps, 0x571070 and 0x59FFD0) hold only
// the missions their own tables list, whatever their index.
constexpr DWORD kMissionsArray = 0x12DF808, kMissionsInline = 0x12DF814, kMissionRecord = 0xEC, kGameMissions = 32;
constexpr DWORD kMissions = 256, kMissionNames = 0x10000;
struct MissionsArray { BYTE* base; int capacity; int count; };
inline const auto MakeMissionRecord = rfa::game::At<void*(__fastcall*)(void* record)>(0x502210);
std::map<std::string, int>* g_missionNames;  // lower-case name -> index
bool g_missionsGrown;
std::string LowerName(const char* name) {
    std::string lower(name ? name : "");
    for (char& c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return lower;
}
void __fastcall EmptyMissions(MissionsArray* missions) {  // was 0x500520 on 0x12DF808 (count = 0)
    if (!g_missionsGrown && missions->base == reinterpret_cast<BYTE*>(kMissionsInline) && missions->count == 0) {
        g_missionsGrown = true;
        if (BYTE* records = static_cast<BYTE*>(VirtualAlloc(nullptr, kMissions * kMissionRecord, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) {
            for (DWORD i = 0; i < kMissions; ++i) MakeMissionRecord(records + i * kMissionRecord);
            missions->base = records;
            missions->capacity = static_cast<int>(kMissions);
            rfa::Log("Missions: room for %lu (the game's %lu)", kMissions, kGameMissions);
        } else {
            rfa::Log("Missions: no memory for %lu; the game keeps its %lu", kMissions, kGameMissions);
        }
    }
    missions->count = 0;
}
// The map's calls, thiscalls on 0x12E1608 (ecx), kept as fastcalls (edx unused).
bool __fastcall InsertMissionName(void*, void*, const char* name, const int* index) {  // was 0x502A80
    if (!name || !index) return false;
    if (!g_missionNames) g_missionNames = new std::map<std::string, int>();
    return g_missionNames->emplace(LowerName(name), *index).second;  // a name already in keeps its index, as the game's
}
void __fastcall ClearMissionNames(void*) {  // was 0x502A10
    if (g_missionNames) g_missionNames->clear();
}
bool __fastcall FindMissionName(void*, void*, const char* name, int* index) {  // was 0x972480
    if (!name || !g_missionNames) return false;
    const auto found = g_missionNames->find(LowerName(name));
    if (found == g_missionNames->end()) return false;
    if (index) *index = found->second;
    return true;
}
alignas(16) BYTE g_missionNamesPool[kMissionNames];
void* __fastcall MissionNamesPool(void*, void*, DWORD, DWORD, DWORD, DWORD) {  // was 0xC990E0 (an allocator's, 4 args)
    return g_missionNamesPool;
}
void InstallMoreMissions() {
    struct Call { DWORD at, was; const void* to; const char* what; };
    const Call calls[] = {
        {0x501ADC, 0x500520, reinterpret_cast<const void*>(&EmptyMissions), "the start-up's missions"},
        {0x500A59, 0x502A80, reinterpret_cast<const void*>(&InsertMissionName), "the missions' names (insert)"},
        {0x501AC0, 0x502A10, reinterpret_cast<const void*>(&ClearMissionNames), "the missions' names (clear)"},
        {0x504947, 0x972480, reinterpret_cast<const void*>(&FindMissionName), "the missions' names (find)"},
        {0x501A5C, 0xC990E0, reinterpret_cast<const void*>(&MissionNamesPool), "the missions' strings"},
    };
    BYTE was[5][5], now[5][5];
    for (size_t i = 0; i < 5; ++i) {
        MakeCall(was[i], calls[i].at, reinterpret_cast<const void*>(calls[i].was));
        if (memcmp(reinterpret_cast<const void*>(calls[i].at), was[i], 5) != 0) {
            rfa::Log("Missions: the game's code for %s (0x%08lX) isn't as expected; the game keeps its %lu", calls[i].what, calls[i].at, kGameMissions);
            return;
        }
        MakeCall(now[i], calls[i].at, calls[i].to);
    }
    const BYTE size[5] = {0x68, 0x00, 0x0C, 0x00, 0x00};  // push 0C00h (the pool's size, as it's made)
    if (memcmp(reinterpret_cast<const void*>(0x501A97), size, 5) != 0 || rfa::CodeValue(0x501A53) != 0xC00) {
        rfa::Log("Missions: the game's code for the missions' strings (0x501A97) isn't as expected; the game keeps its %lu", kGameMissions);
        return;
    }
    for (size_t i = 0; i < 5; ++i) rfa::PatchCode(reinterpret_cast<void*>(calls[i].at), now[i], 5);
    rfa::PatchCode(reinterpret_cast<void*>(0x501A53), &kMissionNames, sizeof(kMissionNames));
    rfa::PatchCode(reinterpret_cast<void*>(0x501A98), &kMissionNames, sizeof(kMissionNames));
}

// Infestation's map list (0x9F3F50, as multiplayer starts) takes a row of mp_levels.xtbl only if its Filename is in a
// set of names read from mp_levels.xtbl once, early in the game's start (0x9F3C60, multi_init; the set at 0x26A30E4,
// used by nothing else). Both reads come from the game's table cache, which TableCacheAddHook now fills with the
// table's override; the set's check is skipped all the same, so the list takes whatever rows the table it read has:
// jmp over it (cmp [0x26A30E4],0 / jz ..., the set's lookup and its jz) to the row's use at 0x9F4161.
void InstallInfestationLevels() {
    constexpr DWORD at = 0x9F4142;
    const BYTE expected[] = {0x83, 0x3D, 0xE4, 0x30, 0x6A, 0x02, 0x00, 0x74, 0x46};
    if (memcmp(reinterpret_cast<const void*>(at), expected, sizeof(expected)) != 0) {
        rfa::Log("Infestation: the game's code for its map list (0x%08lX) isn't as expected; custom Infestation levels won't show", at);
        return;
    }
    const BYTE jump[] = {0xEB, 0x1D};  // jmp 0x9F4161
    if (rfa::PatchCode(reinterpret_cast<void*>(at), jump, sizeof(jump)))
        rfa::Log("Infestation: its map list takes every row of mp_levels.xtbl (custom levels included)");
}

// Infestation's waves completed, games played and waves played, for each level. The game keeps them as profile stats
// ("mp - games - waves completed level 01".."16", a bit a wave; "mp - games - total level NN"; "mp - games - total
// waves played NN"), one set per row of mp_stats_level_tracking.xtbl (read into 0x26A31E0, 16 bytes a row: level,
// games played stat, waves stat, total waves stat; count at 0x26A31E4). The stats are a fixed list in the game
// (0x1327EF0, 0x122 of them) and all 16 sets are the stock maps', so a custom level had none. A level the table
// doesn't have now keeps its own, in user_maps\infestation_waves.txt ("<level> <waves mask in hex> <games played>
// <waves played>" a line; a line of only the first two is read as no games), through the game's ways to them:
//   0x9FDCC0 (level) -> mask: the map select's and lobby's waves, the starting wave, the highest contiguous wave;
//   0x9FB720 (level, wave) -> was it done before (the wave's salvage);
//   0x9FB840 (level, wave): a wave passed. The game's own then runs as well: it finds no stat for the level (so no
//      "Wave 10/20/30" achievements for custom levels), sets its highest completed and contiguous waves (the latter
//      through 0x9FDCC0) and saves the profile;
//   0x9FBD90 (): a game of the current level begins (once a match, 0x9FC630): its games played;
//   0x9FB7B0 (): a wave of the current level is over (0xA2B000 case 4): its waves played.
// The current level is [0x26A3094] (0x6A3650 reads it from 0x26A3090). A level is the game's record of its mp_levels
// row (0x9F43C0), its Filename at +0 (0x40 characters). All five are cdecl with a 6-byte prologue
// (push ebp / mov ebp,esp / sub esp,N). rfa_infestation_level_stats(filename) gives the map select (our
// ui_mp_map_select.lua) any level's games and waves played: the stock maps' from their stats (0x554BB0).
// Forward declarations: infestation_extermination is defined after infestation_specials (below), the Lua
// functions before it.
namespace infestation_extermination {
extern std::set<std::string> g_levels;
int HiveTarget();
int DestroyedCount();
bool IsExterminationLevel(DWORD level);
void ResetMatch(const char* why);
void ReadFlags(const std::string* table);
void EnsureRead();
std::string IconOf(const std::string& level);
bool Won();
int WaveCountOf(const std::string& level);
}

namespace infestation_waves {

struct TrackedLevel { DWORD level, gamesStat, wavesStat, totalStat; };
struct LevelStats { DWORD mask = 0, games = 0, waves = 0; };

const TrackedLevel* TrackedRow(DWORD level) {
    const auto* table = *reinterpret_cast<TrackedLevel* const*>(0x26A31E0);
    const int count = *reinterpret_cast<const int*>(0x26A31E4);
    for (int i = 0; table && i < count; ++i)
        if (table[i].level == level) return &table[i];
    return nullptr;
}

bool IsTracked(DWORD level) { return TrackedRow(level) != nullptr; }

DWORD CurrentLevel() { return *reinterpret_cast<const DWORD*>(0x26A3094); }

std::string Lowered(const char* text, size_t most) {
    std::string key(text, strnlen(text, most));
    for (char& c : key) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return key;
}

std::string NameOf(DWORD level) { return Lowered(reinterpret_cast<const char*>(level), 0x40); }

std::map<std::string, LevelStats> g_levels;
bool g_read = false;

std::wstring FileOf() { return rfa::RootDir() + L"\\user_maps\\infestation_waves.txt"; }

void Read() {
    if (g_read) return;
    g_read = true;
    std::ifstream file(FileOf());
    std::string line;
    while (std::getline(file, line)) {
        char name[0x41] = {};
        unsigned long mask = 0, games = 0, waves = 0;
        const int got = sscanf(line.c_str(), "%64s %lx %lu %lu", name, &mask, &games, &waves);
        if (got < 2) continue;
        LevelStats& stats = g_levels[Lowered(name, 0x40)];
        stats.mask = static_cast<DWORD>(mask);
        if (got >= 3) stats.games = static_cast<DWORD>(games);
        if (got >= 4) stats.waves = static_cast<DWORD>(waves);
    }
}

void Write() {
    const std::wstring path = FileOf(), temp = path + L".new";
    {
        std::ofstream file(temp, std::ios::trunc);
        if (!file) { rfa::Log("Infestation: user_maps\\infestation_waves.txt couldn't be written"); return; }
        for (const auto& [name, stats] : g_levels) {
            char line[64];
            snprintf(line, sizeof(line), " %08lX %lu %lu", static_cast<unsigned long>(stats.mask),
                     static_cast<unsigned long>(stats.games), static_cast<unsigned long>(stats.waves));
            file << name << line << '\n';
        }
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        rfa::Log("Infestation: user_maps\\infestation_waves.txt couldn't be replaced (error %lu)", GetLastError());
}

LevelStats StatsOf(const std::string& name) {
    Read();
    const auto found = g_levels.find(name);
    return found == g_levels.end() ? LevelStats{} : found->second;
}

DWORD MaskOf(DWORD level) { return StatsOf(NameOf(level)).mask; }

using MaskFn = DWORD(__cdecl*)(DWORD level);
using WasDoneFn = bool(__cdecl*)(DWORD level, char wave);
using PassedFn = void(__cdecl*)(DWORD level, int wave);
using CountFn = void(__cdecl*)();
using StatFn = int(__cdecl*)(int stat);
const auto StatValue = reinterpret_cast<StatFn>(0x554BB0);
MaskFn g_mask = nullptr;
WasDoneFn g_wasDone = nullptr;
PassedFn g_passed = nullptr;
CountFn g_gameBegun = nullptr;
CountFn g_waveOver = nullptr;

DWORD __cdecl Mask(DWORD level) {
    if (level == 0 || IsTracked(level)) return g_mask(level);
    return MaskOf(level);
}

bool __cdecl WasDone(DWORD level, char wave) {
    if (level == 0 || IsTracked(level)) return g_wasDone(level, wave);
    return wave >= 1 && wave <= 32 && (MaskOf(level) & (1u << (wave - 1))) != 0;
}

void __cdecl Passed(DWORD level, int wave) {
    if (level != 0 && !IsTracked(level) && wave >= 1 && wave <= 32) {
        Read();
        LevelStats& stats = g_levels[NameOf(level)];
        const DWORD before = stats.mask;
        stats.mask |= 1u << (wave - 1);
        if (stats.mask != before) {
            Write();
            rfa::Log("Infestation: %s, wave %d passed (kept in user_maps\\infestation_waves.txt)", NameOf(level).c_str(), wave);
        }
    }
    g_passed(level, wave);
}

// After the game's own count: one more game or wave played for the current level, if it is a custom one.
void CountForCurrent(bool game) {
    const DWORD level = CurrentLevel();
    if (level == 0 || IsTracked(level)) return;
    Read();
    LevelStats& stats = g_levels[NameOf(level)];
    ++(game ? stats.games : stats.waves);
    Write();
}

void __cdecl GameBegun() {
    g_gameBegun();
    CountForCurrent(true);
}

void __cdecl WaveOver() {
    g_waveOver();
    CountForCurrent(false);
}

}  // namespace infestation_waves

// rfa_infestation_level_stats(filename) -> games played, waves played (0, 0 for a level never played or unknown).
int __cdecl LuaInfestationLevelStats(lua_State* L) {
    using namespace infestation_waves;
    double games = 0, waves = 0;
    if (const char* file = rfa::game::lua_tolstring(L, 1, nullptr)) {
        const std::string name = Lowered(file, 0x40);
        const auto* table = *reinterpret_cast<TrackedLevel* const*>(0x26A31E0);
        const int count = *reinterpret_cast<const int*>(0x26A31E4);
        bool stock = false;
        for (int i = 0; table && i < count; ++i)
            if (table[i].level && NameOf(table[i].level) == name) {
                if (table[i].gamesStat != 0xFFFFFFFF) games = StatValue(static_cast<int>(table[i].gamesStat));
                if (table[i].totalStat != 0xFFFFFFFF) waves = StatValue(static_cast<int>(table[i].totalStat));
                stock = true;
                break;
            }
        if (!stock) {
            const LevelStats stats = StatsOf(name);
            games = stats.games;
            waves = stats.waves;
        }
    }
    rfa::game::lua_pushnumber(L, games);
    rfa::game::lua_pushnumber(L, waves);
    return 2;
}

// rfa_is_extermination_level([filename]) -> true if the level's mp_levels row has RFA_Extermination True (no filename:
// the level being played).
int __cdecl LuaIsExterminationLevel(lua_State* L) {
    if (rfa::game::lua_gettop(L) < 1) {
        rfa::game::lua_pushboolean(L, infestation_extermination::IsExterminationLevel(infestation_waves::CurrentLevel()) ? 1 : 0);
        return 1;
    }
    if (const char* file = rfa::game::lua_tolstring(L, 1, nullptr)) {
        const std::string name = infestation_waves::Lowered(file, 0x40);
        infestation_extermination::EnsureRead();
        rfa::game::lua_pushboolean(L, infestation_extermination::g_levels.count(name) > 0 ? 1 : 0);
        return 1;
    }
    rfa::game::lua_pushboolean(L, 0);
    return 1;
}

// rfa_extermination_won() -> true when the level being played is Extermination and every hive is down (the scoreboard
// then offers only the main menu: our ui_mp_postgame.lua).
int __cdecl LuaExterminationWon(lua_State* L) {
    rfa::game::lua_pushboolean(L, infestation_extermination::Won() ? 1 : 0);
    return 1;
}

// rfa_level_icon(filename) -> the level's mode icon for the map list (its row's RFA_Icon, written by the editor), or nil.
int __cdecl LuaLevelIcon(lua_State* L) {
    if (const char* file = rfa::game::lua_tolstring(L, 1, nullptr)) {
        const std::string icon = infestation_extermination::IconOf(infestation_waves::Lowered(file, 0x40));
        if (!icon.empty()) {
            rfa::game::lua_pushstring(L, icon.c_str());
            return 1;
        }
    }
    return 0;
}

// rfa_extermination_hive_target() -> number of hives to destroy on the current Extermination level (0 if not Extermination).
int __cdecl LuaExterminationHiveTarget(lua_State* L) {
    rfa::game::lua_pushnumber(L, static_cast<double>(infestation_extermination::HiveTarget()));
    return 1;
}

// rfa_extermination_hives_destroyed() -> number of hives destroyed so far in the Extermination match.
int __cdecl LuaExterminationHivesDestroyed(lua_State* L) {
    rfa::game::lua_pushnumber(L, static_cast<double>(infestation_extermination::DestroyedCount()));
    return 1;
}

// rfa_extermination_wave_count(filename) -> an Extermination level's waves (those with hives; the map list shows that
// many), or 0 for any other level.
int __cdecl LuaExterminationWaveCount(lua_State* L) {
    const char* file = rfa::game::lua_tolstring(L, 1, nullptr);
    rfa::game::lua_pushnumber(L, file ? infestation_extermination::WaveCountOf(infestation_waves::Lowered(file, 0x40)) : 0);
    return 1;
}

// rfa_extermination_reset() -> nothing: the next wave seen begins a new match (the scoreboard's quit and return to lobby).
int __cdecl LuaExterminationReset(lua_State*) {
    infestation_extermination::ResetMatch("the scoreboard left");
    return 0;
}

// When an Infestation level's special enemies wake. Placed monoliths and tentacles that the round's script has named
// (sf_mp_infestation_add_special_troop: 0xA34310 tentacles, list 0x26A89BC; 0xA343C0 monoliths, list 0x26A89E8; both
// registered as the mode starts, 0xA2A1A0) wake only while the counts at 0x26A84CC (tentacles) and 0x26A84D8
// (monoliths) are above 0 (0xA2EDD0: 0xA2F400, 0xA2F780), and each enemy group of the wave adds to them as it begins
// (0xA2E990: its Tentacles, +0x18, none on a map with IgnoreTentacles, 0xA28BA0; its Monoliths, +0x1C). The game's
// waves (mp_infestation_waves.xtbl, shared by every map) give tentacles from wave 11 and monoliths from wave 21 only, so
// a custom level's special enemies stayed asleep through its first ten waves. A level's mp_levels row can now say
// otherwise (the Infestation builder writes these): RFA_Tentacles_From_Wave / RFA_Tentacles_Per_Group and
// RFA_Monoliths_From_Wave / RFA_Monoliths_Per_Group: each group of a wave from that one adds that many in the game's
// place (a "from" of 0: the game's). The wave is [[0x26A84B4]] (from 1), the level [0x26A3094] by its Filename.
const std::string* MpLevelsTable();  // the mp_levels.xtbl the game read as it started (see TableCacheAddHook)

namespace infestation_specials {

struct Settings { int tentaclesFrom = 0, tentaclesPer = 0, monolithsFrom = 0, monolithsPer = 0; };
std::map<std::string, Settings> g_settings;
bool g_read = false;

std::string TagText(const std::string& row, const char* tag) {
    const std::string open = std::string("<") + tag + ">";
    size_t at = row.find(open);
    if (at == std::string::npos) return {};
    at += open.size();
    size_t end = row.find('<', at);
    std::string text = row.substr(at, end == std::string::npos ? std::string::npos : end - at);
    while (!text.empty() && isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    while (!text.empty() && isspace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
    return text;
}

int TagNumber(const std::string& row, const char* tag) {
    const std::string text = TagText(row, tag);
    return text.empty() ? 0 : atoi(text.c_str());
}

void Read() {
    if (g_read) return;
    const std::string* table = MpLevelsTable();
    if (!table) return;  // (the game's own table: no custom levels in it)
    g_read = true;
    size_t at = 0;
    while ((at = table->find("<mp_level_list>", at)) != std::string::npos) {
        const size_t end = table->find("</mp_level_list>", at);
        if (end == std::string::npos) break;
        const std::string row = table->substr(at, end - at);
        at = end;
        if (row.find("<RFA_") == std::string::npos) continue;
        const std::string name = infestation_waves::Lowered(TagText(row, "Filename").c_str(), 0x40);
        if (name.empty()) continue;
        Settings settings;
        settings.tentaclesFrom = TagNumber(row, "RFA_Tentacles_From_Wave");
        settings.tentaclesPer = TagNumber(row, "RFA_Tentacles_Per_Group");
        settings.monolithsFrom = TagNumber(row, "RFA_Monoliths_From_Wave");
        settings.monolithsPer = TagNumber(row, "RFA_Monoliths_Per_Group");
        g_settings[name] = settings;
    }
    infestation_extermination::ReadFlags(table);
    rfa::Log("Infestation: %u level(s) say when their special enemies wake", static_cast<unsigned>(g_settings.size()));
}

using GroupFn = void(__cdecl*)(DWORD group);
GroupFn g_group = nullptr;

void __cdecl GroupBegun(DWORD group) {
    int& tentacles = *reinterpret_cast<int*>(0x26A84CC);
    int& monoliths = *reinterpret_cast<int*>(0x26A84D8);
    const int tentaclesBefore = tentacles, monolithsBefore = monoliths;
    g_group(group);
    const DWORD level = *reinterpret_cast<const DWORD*>(0x26A3094);
    if (group == 0 || level == 0) return;
    Read();
    const auto found = g_settings.find(infestation_waves::NameOf(level));
    if (found == g_settings.end()) return;
    const int* wave = *reinterpret_cast<int* const*>(0x26A84B4);
    const int number = wave ? *wave : 0;
    const Settings& settings = found->second;
    if (settings.tentaclesFrom > 0) tentacles = tentaclesBefore + (number >= settings.tentaclesFrom ? settings.tentaclesPer : 0);
    if (settings.monolithsFrom > 0) monoliths = monolithsBefore + (number >= settings.monolithsFrom ? settings.monolithsPer : 0);
    // Never more than can wake: the counts are also enemies still to come (0xA28890 adds them to the group's), so one
    // that no named, sleeping monolith or tentacle can use (0x26A84DC, 0x26A84D0) kept the group from ending, and the
    // wave never went on (seen on new_shit: one monolith, a monolith count of 1 left, no more enemies).
    const int tentaclesAsleep = *reinterpret_cast<const int*>(0x26A84D0), monolithsAsleep = *reinterpret_cast<const int*>(0x26A84DC);
    if (settings.tentaclesFrom > 0 && tentacles > tentaclesAsleep) tentacles = std::max(tentaclesAsleep, 0);
    if (settings.monolithsFrom > 0 && monoliths > monolithsAsleep) monoliths = std::max(monolithsAsleep, 0);
}

}  // namespace infestation_specials

// ---- Infestation: the enemy set (the lobby's Enemy Set: aliens or cultists) ------------------------------------------
//
// Infestation's waves are made of troops (mp_infestation_troops.xtbl, read as the mode starts by 0xA29190): each troop a
// record of the pool 0x26A858C (first: 0x6F7490(0), next: 0xA35230(record), both thiscall on the pool), its name at +4
// (0x20 characters), its squads a list at +0x24 (data, capacity, count; squads.xtbl's records, 0x50C350(name)), and
// the waves' groups name their troops by record (0xA29700). Spawning reads the troop's squads, so a troop's squads put
// in place before it spawns are what come. With the cultists chosen, the loader puts a cultist squad in place of each
// troop's own every Infestation frame (the host spawns; the records are made again with the mode, so it is done again
// then), and gives them back with the aliens chosen.
// A level loads only the characters its spawn resource names (spawn_resource.xtbl; mp_levels' resource_reservation,
// mp_infestation_base for the stock maps): the cultists' two (ch_mar_ass_warrior, ch_mar_ass_officer) are added to the
// spawn resource of every Infestation level while the cultists are chosen, and taken out with the aliens (from the
// lobby's Lua, before a level loads; a client must have chosen cultists too to show the host's). A resource is a record (0x75EC70(name)); its characters a list at +4
// (data, capacity, count: 32 in the record itself), added to as 0x75ED30 adds (0x747300, thiscall on the list, once
// each), the characters by name 0x88D170.
// The choice: rfa_infestation_enemy_set([n]) (1 aliens, 2 cultists), kept in rfa_mods.ini [Infestation] EnemySet.
namespace infestation_enemies {

enum { Aliens = 1, Cultists = 2 };
int g_set = Aliens;

struct Swap { const char* troop; const char* squad; };
// Each stock troop's cultist counterpart, by how hard it is; a troop not here (a mod's) gets the rifleman.
const Swap kSwaps[] = {
    {"01_creeper", "Cul_Shotgun"},           // weakest, up close
    {"02_grunt_quill", "Cul_Assault_Rifle"},
    {"03_grunt_ball", "Cul_Off_Nano"},
    {"04_grunt_boom", "Cul_Grenade"},        // (causes destruction)
    {"05_big_creeper", "Cul_AR_Run_Gun"},
    {"07_amb_EPB", "Cul_Imploder"},
    {"09_heavy_bomb", "Cul_Off_RPG"},
    {"10_heavy_gambit", "Cul_Rifle"},
    {"11_tank", "Cul_Off_RPG_Fast"},
};
const char* const kOtherSquad = "Cul_Assault_Rifle";
const char* const kCharacters[] = {"ch_mar_ass_warrior", "ch_mar_ass_officer"};

auto const SquadByName = reinterpret_cast<DWORD(__cdecl*)(const char*)>(0x50C350);
auto const FirstTroop = reinterpret_cast<BYTE*(__thiscall*)(void*, int)>(0x6F7490);
auto const NextTroop = reinterpret_cast<BYTE*(__thiscall*)(void*, BYTE*)>(0xA35230);
auto const ResourceByName = reinterpret_cast<BYTE*(__cdecl*)(const char*)>(0x75EC70);
auto const CharacterByName = reinterpret_cast<DWORD(__cdecl*)(const char*)>(0x88D170);
auto const AddOnce = reinterpret_cast<int(__thiscall*)(void*, DWORD*)>(0x747300);
void* const kTroops = reinterpret_cast<void*>(0x26A858C);

std::map<std::string, std::vector<DWORD>> g_own;  // troop name -> its own squads (as the table gave them)
std::map<std::string, DWORD> g_squads;            // squad name -> record (0 not found)
std::map<std::string, std::vector<DWORD>> g_resourcesDone;  // spawn resources given the cultists' characters: those added
bool g_codeChecked = false, g_codeOk = false;

bool CodeOk() {
    if (!g_codeChecked) {
        g_codeChecked = true;
        const BYTE troops[] = {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x6C, 0x02, 0x00, 0x00};  // 0xA29190, the troops' reading
        const BYTE resource[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x38};                  // 0x75ED30, a resource's reading
        g_codeOk = memcmp(reinterpret_cast<const void*>(0xA29190), troops, sizeof(troops)) == 0 &&
                   memcmp(reinterpret_cast<const void*>(0x75ED30), resource, sizeof(resource)) == 0;
        if (!g_codeOk) rfa::Log("Enemy set: Infestation's troops aren't as expected; the waves stay aliens");
    }
    return g_codeOk;
}

DWORD Squad(const char* name) {
    auto found = g_squads.find(name);
    if (found != g_squads.end()) return found->second;
    const DWORD squad = SquadByName(name);
    if (!squad) rfa::Log("Enemy set: squads.xtbl has no %s", name);
    g_squads[name] = squad;
    return squad;
}

DWORD CultistFor(const std::string& troop) {
    for (const Swap& swap : kSwaps)
        if (_stricmp(swap.troop, troop.c_str()) == 0) return Squad(swap.squad);
    return Squad(kOtherSquad);
}

// The troops' squads as the set chosen says (every Infestation frame, on the host).
void Step() {
    if (g_set != Cultists && g_own.empty()) return;  // (never swapped: nothing to give back)
    if (!CodeOk()) return;
    int guard = 0;
    for (BYTE* troop = FirstTroop(kTroops, 0); troop && guard < 256; troop = NextTroop(kTroops, troop), ++guard) {
        DWORD* squads = *reinterpret_cast<DWORD**>(troop + 0x24);
        const int count = *reinterpret_cast<const int*>(troop + 0x2C);
        if (!squads || count < 1 || count > 64) continue;
        char name[0x21];
        memcpy(name, troop + 4, 0x20);
        name[0x20] = '\0';
        const DWORD cultist = CultistFor(name);
        if (!cultist) continue;
        std::vector<DWORD>& own = g_own[name];
        const bool swapped = std::all_of(squads, squads + count, [&](DWORD s) { return s == cultist; });
        if (!swapped) own.assign(squads, squads + count);  // the troop's own (a new record: the mode started again)
        if (g_set == Cultists) {
            if (!swapped) std::fill(squads, squads + count, cultist);
        } else if (swapped && static_cast<int>(own.size()) == count) {
            std::copy(own.begin(), own.end(), squads);
        }
    }
}

// The spawn resources of the Infestation levels (mp_levels' resource_reservation; the stock maps' mp_infestation_base).
std::set<std::string> InfestationResources() {
    std::set<std::string> names = {"mp_infestation_base"};
    if (const std::string* table = MpLevelsTable()) {
        size_t at = 0;
        while ((at = table->find("<mp_level_list>", at)) != std::string::npos) {
            const size_t end = table->find("</mp_level_list>", at);
            if (end == std::string::npos) break;
            const std::string name = infestation_specials::TagText(table->substr(at, end - at), "resource_reservation");
            if (!name.empty()) names.insert(name);
            at = end;
        }
    }
    return names;
}

// The cultists' characters into those resources with the cultists chosen, and out of them again with the aliens (from
// the lobby, before a level loads): an alien match loads only what the game's own does. (Kept in on every match, they
// came with two failed allocations in the level's memory as new_shit loaded, 4.9 and 3.5 MB, seen 2026-12-22.)
void EnsureResources() {
    if (!CodeOk()) return;
    const bool want = g_set == Cultists;
    for (const std::string& name : InfestationResources()) {
        if (want == (g_resourcesDone.count(name) > 0)) continue;
        BYTE* resource = ResourceByName(name.c_str());
        if (!resource) continue;  // (not read yet, or no such entry)
        DWORD* const data = *reinterpret_cast<DWORD**>(resource + 4);
        int& count = *reinterpret_cast<int*>(resource + 4 + 8);
        std::string changed;
        if (want) {
            std::vector<DWORD> added;
            bool all = true;
            for (const char* character : kCharacters) {
                DWORD found = CharacterByName(character);
                if (!found) { all = false; continue; }
                const int before = count;
                if (AddOnce(resource + 4, &found) < 0) {
                    rfa::Log("Enemy set: spawn resource %s is full; %s not added (cultists may not show on its levels)", name.c_str(), character);
                    continue;
                }
                if (count != before) {  // (one the entry had already stays when the aliens are chosen again)
                    added.push_back(found);
                    changed += std::string(changed.empty() ? "" : ", ") + character;
                }
            }
            if (!all) {  // (the characters aren't read yet: again next time)
                for (DWORD c : added)
                    for (int i = 0; data && i < count; ++i)
                        if (data[i] == c) { for (int j = i; j + 1 < count; ++j) data[j] = data[j + 1]; --count; break; }
                continue;
            }
            g_resourcesDone[name] = added;
        } else {
            for (DWORD c : g_resourcesDone[name])
                for (int i = 0; data && i < count; ++i)
                    if (data[i] == c) {
                        for (int j = i; j + 1 < count; ++j) data[j] = data[j + 1];
                        --count;
                        changed += std::string(changed.empty() ? "" : ", ") + "a cultist character";
                        break;
                    }
            g_resourcesDone.erase(name);
        }
        if (!changed.empty())
            rfa::Log("Enemy set: spawn resource %s %s (%s)", name.c_str(), want ? "can spawn cultists" : "back to the game's own", changed.c_str());
    }
}

void Set(int set) {
    set = set == Cultists ? Cultists : Aliens;
    if (set == g_set) return;
    g_set = set;
    WritePrivateProfileStringW(L"Infestation", L"EnemySet", std::to_wstring(set).c_str(), rfa::IniPath().c_str());
    rfa::Log("Enemy set: %s", set == Cultists ? "cultists" : "aliens");
}

void Install() {
    g_set = rfa::IniInt(L"Infestation", L"EnemySet", Aliens) == Cultists ? Cultists : Aliens;
    if (g_set == Cultists) rfa::Log("Enemy set: cultists (rfa_mods.ini)");
}

}  // namespace infestation_enemies

// rfa_infestation_enemy_set([n]) -> the lobby's enemy set (1 aliens, 2 cultists); with n, sets it (and keeps it). Also
// makes sure the Infestation levels' spawn resources can spawn cultists (the lobby calls it before a level loads).
int __cdecl LuaInfestationEnemySet(lua_State* L) {
    if (rfa::game::lua_gettop(L) >= 1) infestation_enemies::Set(static_cast<int>(rfa::game::lua_tonumber(L, 1)));
    infestation_enemies::EnsureResources();
    rfa::game::lua_pushnumber(L, infestation_enemies::g_set);
    return 1;
}

// ---- Infestation: Extermination ------------------------------------------------------------------------------------
//
// A level whose mp_levels row has RFA_Extermination True plays Extermination: each wave has its own hives (destructible
// buildings, rfg_movers), and a wave ends when all of its hives are down, however many enemies are left; when every
// hive is down the match is won. The game only knows Survive and Defend, so the level is a Survive map (one objective
// area a wave, in order) with endless spawning, and everything of Extermination's own is here, in the loader:
//
//   Why the loader. Infestation rebuilds the level after every wave (state 4 the scoreboard, 5 and 6 the world restored,
//   then state 0, the next wave: 0xA2B000), and its scripts start again with it: a count or a mark kept by the level's
//   script, or a hive left down, doesn't outlast the wave. The loader's state does.
//
//   The frame. Infestation's per-frame step (0xA301C0, the mode's +0x24; cdecl, no arguments; hooked, the original first)
//   runs Extermination's step on an Extermination level, on the host only (multiplayer [0x2685118] and 0x98FBD0, as the
//   game's own checks; a client plays as the host's network says):
//     - The match: the wave is [[0x26A84B4]] (from 1). A new match begins when the level changes, the wave goes back (or
//       stays: a wave tried again), or jumps on by more than one, or Lua says so (rfa_extermination_reset, from the
//       scoreboard's quit and return to lobby). A match begun at wave k counts the hives of the waves before k (of the
//       first round of waves) as down.
//     - Hives down: a hive is down once the world no longer has it, or 90% of it is gone (as the scripts'
//       ec_object_link_percent_destroyed reads it, 0x929E40: 0x424350 the object by handle, thiscall on the world
//       0x1870630; its vfunc +0xB4 the part destroyed). Once down, down for the match.
//     - Rubble again: a hive that is down but stands again (the rebuild) is knocked down: damaged as sf_of_damage_direct
//       damages a mover (0x9435D0: 0x8D4690 the mover, thiscall on the world; its vfunc +0xA4 (amount, 4, its position,
//       the zero vector 0x2907738, 0, -1, 1.0, 0, 0, 0)) each frame until it is down; after 4 seconds of that, taken away
//       (as sf_of_delete_object: 0x6D5450(object, 1), thiscall on the world).
//     - Marks: the current wave's standing hives are marked for destruction as sf_of_highlight_objective marks
//       (0x952A10: 0x914E90("destroy_large") the purpose, 0x914C30(handle, purpose, 0)); a hive's mark comes off when it is
//       down (0x914D20(handle), as sf_of_remove_highlight). Marked again after each rebuild (a new object).
//     - The wave's end: while the wave is on (Infestation state [0x110A7C0] 2) and all of its hives are down, its
//       objective is passed as the game's own Mp_infestation_pass_objective passes it (0xA27BE0: the first active
//       objective record, 0xA33800(marker, 1)); with endless spawning (the script sets it) the game then ends the wave as
//       passed (0xA2EDD0: objectives passed, 0xA2CE80, so 0xA2B000(3)). If the wave is still on 3 seconds later (no
//       objective was active), it is ended as the game ends a passed wave: [0x26A84B0] = [0x26A84B1] = 0, 0xA2B000(3, 0).
//   Lua: rfa_is_extermination_level([file]), rfa_extermination_won(), rfa_extermination_hive_target(),
//   rfa_extermination_hives_destroyed(), rfa_extermination_reset(), rfa_level_icon(file).
// (Before this, 2026-12-21: the level's script counted and marked, and hooks on the scripts' conditions passed waves;
// none of it outlasted the rebuild. Those hooks are gone.)

namespace infestation_extermination {

struct Level {
    std::vector<std::vector<DWORD>> waves;  // each wave's hive buildings' handles (RFA_Extermination_Hive_Handles: ";" between waves)
    std::vector<DWORD> hives;               // every hive once, in the order they first come
    int WaveOf(DWORD hive) const {
        for (size_t w = 0; w < waves.size(); ++w)
            for (DWORD h : waves[w]) if (h == hive) return static_cast<int>(w);
        return -1;
    }
};
std::set<std::string> g_levels;             // level names whose mp_levels row has RFA_Extermination True
std::map<std::string, Level> g_hives;       // those with hives named
std::map<std::string, std::string> g_icons; // level name -> its mode icon in the map list (RFA_Icon)

// The match
std::string g_matchLevel;                   // the level of the match being played ("" none)
int g_lastWave = 0;                         // the last wave seen in it
std::set<DWORD> g_destroyed;                // its hives down
bool g_allDown = false;
int g_passedWave = 0;                       // the wave whose objective was passed (0 none)
DWORD g_passedAt = 0;                       // when (GetTickCount)
struct Standing { void* object = nullptr; DWORD since = 0; };
std::map<DWORD, Standing> g_knocking;       // down hives standing again: since when they are being knocked down
std::map<DWORD, void*> g_marked;            // hives marked, by the object marked
std::map<DWORD, void*> g_takenAway;         // rebuilt hives taken away, by the object

void EnsureRead() { infestation_specials::Read(); }

const Level* LevelOf(const std::string& name) {
    EnsureRead();
    const auto found = g_hives.find(name);
    return found == g_hives.end() ? nullptr : &found->second;
}

const Level* CurrentLevel() { return LevelOf(infestation_waves::NameOf(infestation_waves::CurrentLevel())); }

bool IsExterminationLevel(DWORD level) {
    if (level == 0) return false;
    EnsureRead();
    return g_levels.count(infestation_waves::NameOf(level)) > 0;
}

int HiveTarget() {
    const Level* level = CurrentLevel();
    return level ? static_cast<int>(level->hives.size()) : 0;
}

int DestroyedCount() { return CurrentLevel() ? static_cast<int>(g_destroyed.size()) : 0; }

bool Won() {
    const Level* level = CurrentLevel();
    return level && !level->hives.empty() && g_matchLevel == infestation_waves::NameOf(infestation_waves::CurrentLevel()) && g_allDown;
}

void ResetMatch(const char* why) {
    if (!g_matchLevel.empty() || !g_destroyed.empty()) rfa::Log("Extermination: a new match (%s)", why);
    g_matchLevel.clear();
    g_lastWave = 0;
    g_destroyed.clear();
    g_allDown = false;
    g_passedWave = 0;
    g_knocking.clear();
    g_marked.clear();
    g_takenAway.clear();
}

// ---- The game's functions
using ObjectFn = void*(__thiscall*)(void* world, DWORD handle);
using MoverFn = void*(__thiscall*)(void* world, void* object);
using DeleteFn = void(__thiscall*)(void* world, void* object, int flags);
using PartFn = float(__thiscall*)(void* object);
using DamageFn = void(__thiscall*)(void* mover, float amount, int type, const float* at, const float* direction, int a, int b,
                                   float scale, int c, int d, int e);
using PurposeFn = int(__cdecl*)(const char* purpose);
using MarkFn = void(__cdecl*)(DWORD handle, int purpose, int flags);
using UnmarkFn = void(__cdecl*)(DWORD handle);
using PassFn = void(__cdecl*)();
using StateFn = void(__cdecl*)(int state, char forced);
using BoolFn = bool(__cdecl*)();
const auto ObjectOf = reinterpret_cast<ObjectFn>(0x424350);
const auto MoverOf = reinterpret_cast<MoverFn>(0x8D4690);
const auto DeleteObject = reinterpret_cast<DeleteFn>(0x6D5450);
const auto PurposeOf = reinterpret_cast<PurposeFn>(0x914E90);
const auto Mark = reinterpret_cast<MarkFn>(0x914C30);
const auto Unmark = reinterpret_cast<UnmarkFn>(0x914D20);
const auto PassObjective = reinterpret_cast<PassFn>(0xA27BE0);
const auto SetInfestationState = reinterpret_cast<StateFn>(0xA2B000);
const auto IsHost = reinterpret_cast<BoolFn>(0x98FBD0);
void* const kWorld = reinterpret_cast<void*>(0x1870630);
const float* const kZero = reinterpret_cast<const float*>(0x2907738);

float PartGone(void* object) {
    const auto part = reinterpret_cast<PartFn>((*reinterpret_cast<void***>(object))[0xB4 / 4]);
    return part(object);
}

bool Host() { return *reinterpret_cast<const char*>(0x2685118) == 0 || IsHost(); }

int InfestationState() { return *reinterpret_cast<const int*>(0x110A7C0); }

int WaveNumber() {
    const int* record = *reinterpret_cast<int* const*>(0x26A84B4);
    return record ? *record : 0;
}

// ---- The step

void Unmarked(DWORD hive) {
    const auto marked = g_marked.find(hive);
    if (marked == g_marked.end()) return;
    if (ObjectOf(kWorld, hive) == marked->second) Unmark(hive);
    g_marked.erase(marked);
}

// A down hive standing again (the rebuild): knocked down to rubble, else (after 4 s) taken away.
void KnockDown(DWORD hive, void* object) {
    const DWORD now = GetTickCount();
    Standing& standing = g_knocking[hive];
    if (standing.object != object) {
        standing = {object, now};
        rfa::Log("Extermination: hive %08lX stood again (the level rebuilt after the wave); knocking it down", hive);
    }
    if (now - standing.since > 4000) {
        if (g_takenAway[hive] != object) {
            g_takenAway[hive] = object;
            DeleteObject(kWorld, object, 1);
            rfa::Log("Extermination: hive %08lX wouldn't fall; taken away", hive);
        }
        return;
    }
    if (void* mover = MoverOf(kWorld, object)) {
        const auto damage = reinterpret_cast<DamageFn>((*reinterpret_cast<void***>(mover))[0xA4 / 4]);
        damage(mover, 1.0e6f, 4, reinterpret_cast<const float*>(static_cast<BYTE*>(mover) + 4), kZero, 0, -1, 1.0f, 0, 0, 0);
    }
}

void Step() {
    const DWORD levelRecord = infestation_waves::CurrentLevel();
    const std::string name = levelRecord ? infestation_waves::NameOf(levelRecord) : std::string();
    const Level* level = name.empty() ? nullptr : LevelOf(name);
    if (!level || level->hives.empty()) {
        if (!g_matchLevel.empty() && g_matchLevel != name) ResetMatch("another level");
        return;
    }
    // Never by running out of enemies: endless spawning on ([0x26A84B3], set by the script function at 0x956830 through
    // 0xA33D30 and cleared as the mode starts, 0xA2AE90; read by the wave's start 0xA2C6E0 and its step 0xA2EDD0). Seen
    // off in game 2026-12-22 (read live during wave 4 of new_shit): every wave ended once its enemies were gone, and wave
    // 3, whose hive took longer, ended with it standing. Set in the countdown and the wave.
    if (InfestationState() == 1 || InfestationState() == 2) *reinterpret_cast<BYTE*>(0x26A84B3) = 1;

    const int wave = WaveNumber();
    if (wave < 1) return;  // (between waves, the record is gone)

    // The match
    if (g_matchLevel != name) ResetMatch("the level");
    else if (wave < g_lastWave) ResetMatch("an earlier wave");
    else if (wave > g_lastWave + 1 && g_lastWave > 0) ResetMatch("a later wave");
    if (g_matchLevel.empty()) {
        g_matchLevel = name;
        g_lastWave = wave;
        const int before = std::min<int>(wave - 1, static_cast<int>(level->waves.size()));
        for (int w = 0; w < before; ++w)
            for (DWORD hive : level->waves[w]) g_destroyed.insert(hive);
        rfa::Log("Extermination: %s from wave %d: %u hive(s) in %u wave(s)%s", name.c_str(), wave, static_cast<unsigned>(level->hives.size()),
                 static_cast<unsigned>(level->waves.size()), before > 0 ? ", the waves before it counted as done" : "");
    }
    if (wave != g_lastWave) {
        if (g_passedWave != g_lastWave)
            rfa::Log("Extermination: wave %d ended without its hives all down (the game ended it); its hives stay for the next wave", g_lastWave);
        g_lastWave = wave;
        g_marked.clear();  // (a new wave: the level was made again, its objects new)
    }


    // The wave's hives: the first group (in order) with a hive still standing, so a wave the game ended early doesn't
    // leave its group behind (the next waves had found their groups already down and passed at once). All down: the
    // wave's own by number.
    const size_t waves = level->waves.size();
    size_t group = static_cast<size_t>(wave - 1) % waves;
    for (size_t w = 0; w < waves; ++w)
        if (std::any_of(level->waves[w].begin(), level->waves[w].end(), [](DWORD h) { return g_destroyed.count(h) == 0; })) {
            group = w;
            break;
        }
    const std::vector<DWORD>& current = level->waves[group];
    const std::set<DWORD> currentSet(current.begin(), current.end());

    // Which hives are down; the rest of the current wave's marked; down ones standing again knocked down.
    for (DWORD hive : level->hives) {
        void* object = ObjectOf(kWorld, hive);
        const bool down = !object || PartGone(object) >= 0.9f;
        if (g_destroyed.count(hive)) {
            Unmarked(hive);
            if (!down) KnockDown(hive, object);
            else g_knocking.erase(hive);
            continue;
        }
        if (down) {
            g_destroyed.insert(hive);
            Unmarked(hive);
            rfa::Log("Extermination: hive %08lX down (%u of %u; wave %d)", hive, static_cast<unsigned>(g_destroyed.size()),
                     static_cast<unsigned>(level->hives.size()), wave);
            continue;
        }
        if (currentSet.count(hive) && g_marked[hive] != object) {
            g_marked[hive] = object;
            static int destroyLarge = -1;
            if (destroyLarge == -1) destroyLarge = PurposeOf("destroy_large");
            if (destroyLarge != -1) Mark(hive, destroyLarge, 0);
        }
    }
    if (!g_allDown && g_destroyed.size() >= level->hives.size()) {
        g_allDown = true;
        rfa::Log("Extermination: every hive is down; the match is won");
    }

    // The wave's end: its hives all down.
    bool waveDone = true;
    for (DWORD hive : current) if (!g_destroyed.count(hive)) { waveDone = false; break; }
    if (!waveDone || InfestationState() != 2) return;
    const DWORD now = GetTickCount();
    if (g_passedWave != wave) {
        g_passedWave = wave;
        g_passedAt = now;
        rfa::Log("Extermination: wave %d's hives are all down; its objective passed", wave);
        PassObjective();
    } else if (now - g_passedAt > 3000) {
        g_passedAt = now;
        rfa::Log("Extermination: wave %d still on (no objective active?); ended as passed", wave);
        *reinterpret_cast<BYTE*>(0x26A84B0) = 0;
        *reinterpret_cast<BYTE*>(0x26A84B1) = 0;
        SetInfestationState(3, 0);
    }
}

using FrameFn = void(__cdecl*)();
FrameFn g_frame = nullptr;

void __cdecl FrameHook() {
    g_frame();
    if (!Host()) return;
    infestation_enemies::Step();  // (every Infestation level: the troops as the lobby's enemy set says)
    Step();
}

void ReadFlags(const std::string* table) {
    if (!table) return;
    g_levels.clear();
    g_hives.clear();
    g_icons.clear();
    size_t at = 0;
    while ((at = table->find("<mp_level_list>", at)) != std::string::npos) {
        const size_t end = table->find("</mp_level_list>", at);
        if (end == std::string::npos) break;
        const std::string row = table->substr(at, end - at);
        at = end;
        const std::string name = infestation_waves::Lowered(infestation_specials::TagText(row, "Filename").c_str(), 0x40);
        if (name.empty()) continue;
        const std::string icon = infestation_specials::TagText(row, "RFA_Icon");
        if (!icon.empty() && _stricmp(icon.c_str(), "None") != 0) g_icons[name] = icon;
        // (the editor writes RFA_Extermination False on every level it builds: only True is Extermination)
        if (_stricmp(infestation_specials::TagText(row, "RFA_Extermination").c_str(), "True") != 0) continue;
        g_levels.insert(name);
        Level level;
        const std::string list = infestation_specials::TagText(row, "RFA_Extermination_Hive_Handles");
        level.waves.emplace_back();
        for (size_t i = 0; i < list.size();) {
            if (list[i] == ';') { level.waves.emplace_back(); ++i; continue; }
            if (!isxdigit(static_cast<unsigned char>(list[i]))) { ++i; continue; }
            size_t j = i;
            while (j < list.size() && isxdigit(static_cast<unsigned char>(list[j]))) ++j;
            const DWORD handle = static_cast<DWORD>(strtoul(list.substr(i, j - i).c_str(), nullptr, 16));
            level.waves.back().push_back(handle);
            if (std::find(level.hives.begin(), level.hives.end(), handle) == level.hives.end()) level.hives.push_back(handle);
            i = j;
        }
        // (a wave with no hives would never end: its waves are only those with hives)
        level.waves.erase(std::remove_if(level.waves.begin(), level.waves.end(), [](const std::vector<DWORD>& w) { return w.empty(); }),
                          level.waves.end());
        if (level.hives.empty())
            rfa::Log("Extermination: %s names no hives (build it again in the editor); it plays as Survive", name.c_str());
        else g_hives[name] = level;
    }
    rfa::Log("Extermination: %u level(s), %u with hives", static_cast<unsigned>(g_levels.size()), static_cast<unsigned>(g_hives.size()));
}

int WaveCountOf(const std::string& level) {
    const Level* found = LevelOf(level);
    return found ? static_cast<int>(found->waves.size()) : 0;
}

std::string IconOf(const std::string& level) {
    EnsureRead();
    const auto found = g_icons.find(level);
    return found == g_icons.end() ? std::string() : found->second;
}

void Install() {
    const BYTE frame[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24};  // push ebp / mov ebp,esp / sub esp,24h (then calls: not copied)
    if (memcmp(reinterpret_cast<const void*>(0xA301C0), frame, sizeof(frame)) != 0) {
        rfa::Log("Extermination: Infestation's frame (0x00A301C0) isn't as expected; Extermination levels play as Survive");
        return;
    }
    g_frame = reinterpret_cast<FrameFn>(rfa::HookFunction(0xA301C0, sizeof(frame), reinterpret_cast<const void*>(&FrameHook)));
    rfa::Log(g_frame ? "Extermination: hives end the waves on Extermination levels" : "Extermination: hooking Infestation's frame failed");
}

}  // namespace infestation_extermination


void InstallInfestationSpecials() {
    const BYTE expected[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x8B, 0x45, 0x08, 0xA3, 0xB8, 0x84, 0x6A, 0x02};
    if (memcmp(reinterpret_cast<const void*>(0xA2E990), expected, sizeof(expected)) != 0) {
        rfa::Log("Infestation: the game's code for a wave's enemy groups (0x00A2E990) isn't as expected; special enemies wake as the game's waves say");
        return;
    }
    infestation_specials::g_group = reinterpret_cast<infestation_specials::GroupFn>(
        rfa::HookFunction(0xA2E990, 6, reinterpret_cast<const void*>(&infestation_specials::GroupBegun)));
    if (infestation_specials::g_group) rfa::Log("Infestation: custom levels can say from which wave their special enemies wake");
}

void InstallInfestationWaves() {
    using namespace infestation_waves;
    const struct { DWORD at; BYTE frame; } functions[] = {
        {0x9FDCC0, 0x08}, {0x9FB720, 0x10}, {0x9FB840, 0x2C}, {0x9FBD90, 0x14}, {0x9FB7B0, 0x10}};
    for (const auto& f : functions) {
        const BYTE expected[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, f.frame};
        if (memcmp(reinterpret_cast<const void*>(f.at), expected, sizeof(expected)) != 0) {
            rfa::Log("Infestation: the game's code for its level stats (0x%08lX) isn't as expected; custom levels keep none", f.at);
            return;
        }
    }
    g_mask = reinterpret_cast<MaskFn>(rfa::HookFunction(0x9FDCC0, 6, reinterpret_cast<const void*>(&Mask)));
    g_wasDone = reinterpret_cast<WasDoneFn>(rfa::HookFunction(0x9FB720, 6, reinterpret_cast<const void*>(&WasDone)));
    g_passed = reinterpret_cast<PassedFn>(rfa::HookFunction(0x9FB840, 6, reinterpret_cast<const void*>(&Passed)));
    g_gameBegun = reinterpret_cast<CountFn>(rfa::HookFunction(0x9FBD90, 6, reinterpret_cast<const void*>(&GameBegun)));
    g_waveOver = reinterpret_cast<CountFn>(rfa::HookFunction(0x9FB7B0, 6, reinterpret_cast<const void*>(&WaveOver)));
    if (g_mask && g_wasDone && g_passed && g_gameBegun && g_waveOver)
        rfa::Log("Infestation: custom levels keep their own waves completed, games played and waves played");
    else
        rfa::Log("Infestation: hooking the level stats failed (%d %d %d %d %d)", g_mask != nullptr, g_wasDone != nullptr,
                 g_passed != nullptr, g_gameBegun != nullptr, g_waveOver != nullptr);
}

// RFG's Wrecking Crew modes on Ruin (RFA's Wrecking Crew). Ruin runs a match through states 0..0xC ([0x10F83FC]; the
// frame 0x510B90, the changes 0x50F550) with the chosen mode's entry in a table of two at 0x10F8400 (0x88 bytes each:
// [0x10F8574] 0 Total Chaos, 1 Free Play): +0x18 the round's time in ms (state 6; Total Chaos 0x514420: the map's
// total_chaos_round_time_ms, map record +0x20), +0x3C each frame of states 6..8 (Total Chaos 0x513BE0: the bonus
// multiplier, the bonus time at the map's score target +0x24 adding +0x28 ms through 0x512850, the par +0x38 message).
// The score is 0x512760, the timer the object at 0x12F3B08 (0x512850 adds ms to it), the line the HUD shows the vint
// text at 0x12F5510 (0x122 bytes, written by 0xC4EDC0 as for "bonus time awarded"). The exo spawn nodes' chance is 0 in
// a Ruin match while 0x512820 says the exo is locked (always, but in Free Play with the exo unlocked: 0x802130).
// A variant (rfa_ruin_variant, set by the Wrecking Crew menu) plays on Total Chaos with its own rules:
//   Walker: the map's exos come (its exo spawn nodes at their own chance) and the round is a minute longer.
//   Rampage: ten levels; each has a score to reach (the map's par x level / 8), and reaching it adds 20 s; the round
//            starts at 45 s. As RFG's ("Rampage: Level %d").
// A variant's score doesn't go into the map's Total Chaos high score (the stat set at 0x510029): its best (and
// Rampage's best level) is kept in user_maps\ruin_variants.txt.
namespace ruin_variants {

enum Variant { None = 0, Walker = 1, Rampage = 2 };
int g_variant = None;
constexpr int kRampageLevels = 10, kRampageStartMs = 45000, kRampageLevelMs = 20000, kWalkerExtraMs = 60000;
int g_level = 0;  // the Rampage level being played (1..10; 11 when all are done)

int Mode() { return *reinterpret_cast<const int*>(0x10F8574); }
int State() { return *reinterpret_cast<const int*>(0x10F83FC); }
bool Active(int variant) { return g_variant == variant && Mode() == 0; }

using IntFn = int(__cdecl*)();
using FrameFn = void(__cdecl*)();
using MapFn = BYTE*(__cdecl*)();
using NameFn = const char*(__cdecl*)(int);
using AddTimeFn = void(__cdecl*)(int);
using EncodeFn = void(__cdecl*)(BYTE*, unsigned, const wchar_t*);
using SetStatFn = void(__cdecl*)(DWORD, int);
using ExoLockedFn = char(__cdecl*)();
const auto CurrentScore = reinterpret_cast<IntFn>(0x512760);
const auto CurrentMap = reinterpret_cast<MapFn>(0x511A20);
const auto MapName = reinterpret_cast<NameFn>(0x511B20);
const auto AddTime = reinterpret_cast<AddTimeFn>(0x512850);
const auto EncodeText = reinterpret_cast<EncodeFn>(0xC4EDC0);
const auto SetStat = reinterpret_cast<SetStatFn>(0x554690);
IntFn g_roundTime = nullptr;
FrameFn g_frame = nullptr;
ExoLockedFn g_exoLocked = nullptr;

void Say(const wchar_t* text) { EncodeText(reinterpret_cast<BYTE*>(0x12F5510), 0x122, text); }

int Par() {
    const BYTE* map = CurrentMap();
    const int par = map ? *reinterpret_cast<const int*>(map + 0x38) : 0;
    return par > 0 ? par : 1000000;
}

int Target(int level) {
    const long long target = static_cast<long long>(Par()) * level / 8;
    return target > 0x7FFFFFFF ? 0x7FFFFFFF : static_cast<int>(target);
}

// ---- Bests: "<map> <variant> <score> <level>" a line.
struct Best { int score = 0, level = 0; };
std::map<std::string, Best> g_bests;  // by "<map> <variant>"
bool g_read = false;

std::wstring FileOf() { return rfa::RootDir() + L"\\user_maps\\ruin_variants.txt"; }

void Read() {
    if (g_read) return;
    g_read = true;
    std::ifstream file(FileOf());
    std::string line;
    while (std::getline(file, line)) {
        char name[0x41] = {};
        int variant = 0, score = 0, level = 0;
        if (sscanf(line.c_str(), "%64s %d %d %d", name, &variant, &score, &level) < 3) continue;
        Best& best = g_bests[infestation_waves::Lowered(name, 0x40) + " " + std::to_string(variant)];
        best.score = score;
        best.level = level;
    }
}

void Write() {
    const std::wstring path = FileOf(), temp = path + L".new";
    CreateDirectoryW((rfa::RootDir() + L"\\user_maps").c_str(), nullptr);
    {
        std::ofstream file(temp, std::ios::trunc);
        if (!file) { rfa::Log("Ruin: user_maps\\ruin_variants.txt couldn't be written"); return; }
        for (const auto& [key, best] : g_bests) file << key << ' ' << best.score << ' ' << best.level << '\n';
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        rfa::Log("Ruin: user_maps\\ruin_variants.txt couldn't be replaced (error %lu)", GetLastError());
}

Best BestOf(const std::string& map, int variant) {
    Read();
    const auto found = g_bests.find(infestation_waves::Lowered(map.c_str(), 0x40) + " " + std::to_string(variant));
    return found == g_bests.end() ? Best{} : found->second;
}

std::string CurrentMapName() {
    const char* name = MapName(*reinterpret_cast<const int*>(0x10F857C));
    return name ? infestation_waves::Lowered(name, 0x40) : std::string();
}

// ---- The hooks

int __cdecl RoundTime() {
    const int ms = g_roundTime();
    if (Active(Rampage)) {
        g_level = 1;
        wchar_t text[96];
        swprintf_s(text, L"RAMPAGE LEVEL 1: SCORE %d", Target(1));
        Say(text);
        rfa::Log("Ruin: Rampage on %s (par %d): level 1 of %d, %d s", CurrentMapName().c_str(), Par(), kRampageLevels, kRampageStartMs / 1000);
        return kRampageStartMs;
    }
    g_level = 0;
    if (Active(Walker)) {
        Say(L"WALKER: GET IN AN EXO");
        rfa::Log("Ruin: Walker on %s: its exos come, %d s", CurrentMapName().c_str(), (ms + kWalkerExtraMs) / 1000);
        return ms + kWalkerExtraMs;
    }
    return ms;
}

void __cdecl Frame() {
    g_frame();
    if (!Active(Rampage) || State() != 7 || g_level < 1 || g_level > kRampageLevels) return;
    if (CurrentScore() < Target(g_level)) return;
    wchar_t text[96];
    if (g_level == kRampageLevels) {
        swprintf_s(text, L"RAMPAGE COMPLETE: ALL %d LEVELS", kRampageLevels);
        Say(text);
        g_level = kRampageLevels + 1;
        rfa::Log("Ruin: Rampage complete");
        return;
    }
    ++g_level;
    AddTime(kRampageLevelMs);
    swprintf_s(text, L"RAMPAGE LEVEL %d: SCORE %d  +%d s", g_level, Target(g_level), kRampageLevelMs / 1000);
    Say(text);
    rfa::Log("Ruin: Rampage level %d", g_level);
}

char __cdecl ExoLocked() {
    if (Active(Walker)) return 0;
    return g_exoLocked();
}

// At the match's end (0x510029, in place of the stat set): a variant's score is its own best, not Total Chaos's.
void __cdecl HighScore(DWORD stat, int score) {
    if (g_variant == None || Mode() != 0) {
        SetStat(stat, score);
        return;
    }
    const std::string map = CurrentMapName();
    if (map.empty()) return;
    Read();
    Best& best = g_bests[map + " " + std::to_string(g_variant)];
    const int level = g_variant == Rampage ? std::min(std::max(g_level - 1, 0), kRampageLevels) : 0;  // (levels done)
    const bool better = score > best.score || level > best.level;
    best.score = std::max(best.score, score);
    best.level = std::max(best.level, level);
    if (better) Write();
    rfa::Log("Ruin: %s on %s ended: %d%s%s", g_variant == Walker ? "Walker" : "Rampage", map.c_str(), score,
             g_variant == Rampage ? (", levels done " + std::to_string(level)).c_str() : "", better ? " (a best)" : "");
}

}  // namespace ruin_variants

// rfa_ruin_variant([n]) -> the variant the next Total Chaos match plays (0 none, 1 Walker, 2 Rampage); with n, sets it.
int __cdecl LuaRuinVariant(lua_State* L) {
    using namespace ruin_variants;
    if (rfa::game::lua_gettop(L) >= 1) {
        const int variant = static_cast<int>(rfa::game::lua_tonumber(L, 1));
        const int before = g_variant;
        g_variant = variant == Walker || variant == Rampage ? variant : None;
        if (g_variant != before) rfa::Log("Ruin: next match %s", g_variant == Walker ? "Walker" : g_variant == Rampage ? "Rampage" : "as the game's");
    }
    rfa::game::lua_pushnumber(L, g_variant);
    return 1;
}

// rfa_ruin_variant_best(map file name, variant) -> best score, best Rampage levels done (0, 0 if never played).
int __cdecl LuaRuinVariantBest(lua_State* L) {
    const char* map = rfa::game::lua_tolstring(L, 1, nullptr);
    const int variant = static_cast<int>(rfa::game::lua_tonumber(L, 2));
    const ruin_variants::Best best = map ? ruin_variants::BestOf(map, variant) : ruin_variants::Best{};
    rfa::game::lua_pushnumber(L, best.score);
    rfa::game::lua_pushnumber(L, best.level);
    return 2;
}

void InstallRuinVariants() {
    using namespace ruin_variants;
    auto* chaos = reinterpret_cast<DWORD*>(0x10F8400);  // Total Chaos's entry
    const BYTE exo[] = {0x55, 0x8B, 0xEC, 0x83, 0x3D, 0x74, 0x85, 0x0F, 0x01, 0x01};
    const BYTE stat[] = {0xE8, 0x62, 0x46, 0x04, 0x00};
    if (chaos[0x18 / 4] != 0x514420 || chaos[0x3C / 4] != 0x513BE0 || memcmp(reinterpret_cast<const void*>(0x512820), exo, sizeof(exo)) != 0 ||
        memcmp(reinterpret_cast<const void*>(0x510029), stat, sizeof(stat)) != 0) {
        rfa::Log("Ruin: the game's Total Chaos isn't as expected; no Walker or Rampage");
        return;
    }
    g_exoLocked = reinterpret_cast<ExoLockedFn>(rfa::HookFunction(0x512820, sizeof(exo), reinterpret_cast<const void*>(&ExoLocked)));
    if (!g_exoLocked) { rfa::Log("Ruin: hooking the exo lock failed; no Walker or Rampage"); return; }
    g_roundTime = reinterpret_cast<IntFn>(chaos[0x18 / 4]);
    g_frame = reinterpret_cast<FrameFn>(chaos[0x3C / 4]);
    const DWORD roundTime = reinterpret_cast<DWORD>(&RoundTime), frame = reinterpret_cast<DWORD>(&Frame);
    BYTE call[5];
    MakeCall(call, 0x510029, reinterpret_cast<const void*>(&HighScore));
    if (!rfa::PatchCode(&chaos[0x18 / 4], &roundTime, 4) || !rfa::PatchCode(&chaos[0x3C / 4], &frame, 4) ||
        !rfa::PatchCode(reinterpret_cast<void*>(0x510029), call, sizeof(call))) {
        rfa::Log("Ruin: patching Total Chaos failed; Walker and Rampage may not work");
        return;
    }
    rfa::Log("Ruin: Walker and Rampage can be played (Wrecking Crew's mode list)");
}

// The frame's listener step (0x540F50, at 0x541E37) reads the local player (0x8B92D0) and uses his position without a
// check; in a level where no player was made (a custom Infestation level, 2026-12-17) that is a read of address 4 a
// second after the load, and the game closes. When there is no player it now takes its own other branch (the one for
// [0x11B9AD5], which places the listener from the camera alone), so the level stays up and can be looked at.
// At 0x541E42: movzx ecx,byte [0x11B9AD5] / test ecx,ecx / jz 0x541E99  ->  jmp to the code below, 6 nops.
void InstallNoPlayerGuard() {
    constexpr DWORD at = 0x541E42, withPlayer = 0x541E99, withoutPlayer = 0x541E4D;
    const BYTE expected[] = {0x0F, 0xB6, 0x0D, 0xD5, 0x9A, 0x1B, 0x01, 0x85, 0xC9, 0x74, 0x4C};
    if (memcmp(reinterpret_cast<const void*>(at), expected, sizeof(expected)) != 0) {
        rfa::Log("No-player guard: the game's listener step (0x%08lX) isn't as expected; left as it is", at);
        return;
    }
    auto* code = static_cast<BYTE*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!code) return;
    BYTE stub[] = {
        0x83, 0xBD, 0x18, 0xFC, 0xFF, 0xFF, 0x00,  // cmp dword [ebp-3E8h],0   (the player read just before)
        0x74, 0x0F,                                // je  +15: the branch without the player
        0x0F, 0xB6, 0x0D, 0xD5, 0x9A, 0x1B, 0x01,  // movzx ecx,byte [0x11B9AD5]   (as the game had it)
        0x85, 0xC9,                                // test ecx,ecx
        0x0F, 0x84, 0, 0, 0, 0,                    // jz  0x541E99 (with the player)
        0xE9, 0, 0, 0, 0,                          // jmp 0x541E4D (without)
    };
    const DWORD base = reinterpret_cast<DWORD>(code);
    const DWORD toWith = withPlayer - (base + 24), toWithout = withoutPlayer - (base + 29);
    memcpy(stub + 20, &toWith, 4);
    memcpy(stub + 25, &toWithout, 4);
    memcpy(code, stub, sizeof(stub));
    FlushInstructionCache(GetCurrentProcess(), code, sizeof(stub));
    BYTE patch[11];
    memset(patch, 0x90, sizeof(patch));
    rfa::MakeJump(reinterpret_cast<BYTE(&)[5]>(patch), reinterpret_cast<void*>(at), code);
    if (rfa::PatchCode(reinterpret_cast<void*>(at), patch, sizeof(patch)))
        rfa::Log("No-player guard: on (a level with no player keeps running instead of closing)");
}

// Diagnostics for a level whose player goes missing (2026-12-18: infestation_test made his human during the load, yet
// sat on its pre-game screen with none). They only write to the log, then let the game go on as it would:
//  - the level's player setup (0x8B6FD0, cdecl, no arguments; 1 = done): whether it left a local player at [0x2271490];
//  - the taking away of a player (0x8B4430, fastcall, the human in ecx; it clears [0x2271490] when it's him): who did it,
//    as the game's own return addresses.
using MakePlayerFn = int(__cdecl*)();
using DropPlayerFn = void(__fastcall*)(void* human);
MakePlayerFn g_makePlayer = nullptr;
DropPlayerFn g_dropPlayer = nullptr;
void* const* const kLocalPlayer = reinterpret_cast<void* const*>(0x2271490);
int g_playerNotes = 0;  // (at most 20 lines a game)

std::string GameCallers() {
    void* frames[16];
    const USHORT count = RtlCaptureStackBackTrace(1, 16, frames, nullptr);
    std::string text;
    char part[16];
    for (USHORT i = 0; i < count; i++) {
        const DWORD at = reinterpret_cast<DWORD>(frames[i]);
        if (at < 0x400000 || at >= 0x1400000) continue;  // (the game's own code only)
        sprintf_s(part, " %08lX", at);
        text += part;
    }
    return text.empty() ? " (none of the game's)" : text;
}

int __cdecl MakePlayerHook() {
    const int result = g_makePlayer();
    if (g_playerNotes < 20) {
        ++g_playerNotes;
        rfa::Log("Player: the level's player setup ended (%d) %s; multiplayer %d; called from%s", result,
                 *kLocalPlayer ? "with a player" : "with NO player", g_multiplayer ? 1 : 0, GameCallers().c_str());
    }
    return result;
}

void __fastcall DropPlayerHook(void* human) {
    if (human && human == *kLocalPlayer && g_playerNotes < 20) {
        ++g_playerNotes;
        rfa::Log("Player: the player is taken away; called from%s", GameCallers().c_str());
    }
    g_dropPlayer(human);
}

// Who asks for the player's removal: the world's queue of objects to act on (0x6CB4E0, thiscall on the world: the
// object and the flags, 1 = destroy; ret 8). The queue itself is run later in world::do_frame (0x6C84B0 → 0x6D5430 →
// 0x6CB850 → 0x6D4EA0), which is all the removal's own stack shows.
using QueueObjectFn = void(__thiscall*)(void* world, void* object, DWORD flags);
QueueObjectFn g_queueObject = nullptr;

void __fastcall QueueObjectHook(void* world, void* /*edx*/, void* object, DWORD flags) {
    if (object && object == *kLocalPlayer && (flags & 1) && g_playerNotes < 20) {
        ++g_playerNotes;
        const float* at = reinterpret_cast<const float*>(static_cast<const BYTE*>(object) + 4);
        rfa::Log("Player: the player is put up for removal at (%.1f, %.1f, %.1f); asked from%s", at[0], at[1], at[2],
                 GameCallers().c_str());
    }
    g_queueObject(world, object, flags);
}

void InstallPlayerNotes() {
    const BYTE queue[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10};  // push ebp / mov ebp,esp / sub esp,10h
    if (memcmp(reinterpret_cast<const void*>(0x6CB4E0), queue, sizeof(queue)) == 0)
        g_queueObject = reinterpret_cast<QueueObjectFn>(rfa::HookFunction(0x6CB4E0, sizeof(queue), reinterpret_cast<void*>(&QueueObjectHook)));
    const BYTE make[] = {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x9C, 0x00, 0x00, 0x00};  // push ebp / mov ebp,esp / sub esp,9Ch
    const BYTE drop[] = {0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC};              // push ebp / mov ebp,esp / push ecx / mov [ebp-4],ecx
    if (memcmp(reinterpret_cast<const void*>(0x8B6FD0), make, sizeof(make)) == 0)
        g_makePlayer = reinterpret_cast<MakePlayerFn>(rfa::HookFunction(0x8B6FD0, sizeof(make), reinterpret_cast<void*>(&MakePlayerHook)));
    if (memcmp(reinterpret_cast<const void*>(0x8B4430), drop, sizeof(drop)) == 0)
        g_dropPlayer = reinterpret_cast<DropPlayerFn>(rfa::HookFunction(0x8B4430, sizeof(drop), reinterpret_cast<void*>(&DropPlayerHook)));
    if (!g_makePlayer || !g_dropPlayer || !g_queueObject) rfa::Log("Player notes: the game's player code isn't as expected; no notes");
}

void InstallCustomMissions() {
    InstallLevelPoolSize();
    InstallMoreMissions();
    InstallInfestationLevels();
    InstallInfestationWaves();
    InstallInfestationSpecials();
    infestation_extermination::Install();
    infestation_enemies::Install();
    InstallRuinVariants();
    InstallNoPlayerGuard();
    InstallPlayerNotes();
    BYTE steam[5];  // mov edx,[eax+18h] / call edx  ->  call PackInstalled
    MakeCall(steam, 0x51A0CE, reinterpret_cast<const void*>(&PackInstalled));
    BYTE find[10], select[10];  // push 4 / call 0x518D60 (0x5196D0) / add esp,4  ->  call ours, 5 nops
    memset(find, 0x90, sizeof(find));
    memset(select, 0x90, sizeof(select));
    MakeCall(find, 0x5910D5, reinterpret_cast<const void*>(&FindPackForMenu));
    MakeCall(select, 0x5910FB, reinterpret_cast<const void*>(&SelectPackForMenu));
    if (!PatchIfAs(0x51A0CE, {0x8B, 0x50, 0x18, 0xFF, 0xD2}, steam, sizeof(steam), "the pack scan's Steam check") ||
        !PatchIfAs(0x5910D5, {0x6A, 0x04, 0xE8, 0x84, 0x7C, 0xF8, 0xFF, 0x83, 0xC4, 0x04}, find, sizeof(find), "the menu's pack search") ||
        !PatchIfAs(0x5910FB, {0x6A, 0x04, 0xE8, 0xCE, 0x85, 0xF8, 0xFF, 0x83, 0xC4, 0x04}, select, sizeof(select), "the menu's pack choice"))
        return;
    BYTE first[13];  // push "DLC04_Mission_01" / call 0x501B50 / add esp,4  ->  call FirstPackMission, 8 nops
    memset(first, 0x90, sizeof(first));
    MakeCall(first, 0x576FF2, reinterpret_cast<const void*>(&FirstPackMission));
    if (!PatchIfAs(0x576FF2, {0x68, 0x98, 0x37, 0xF9, 0x00, 0xE8, 0x54, 0xAB, 0xF8, 0xFF, 0x83, 0xC4, 0x04}, first, sizeof(first),
                   "the pack menu's New Game"))
        return;
    BYTE startNode[5], startNodeWas[5];  // call 0x501B50 (a start node's mission)  ->  call FindMissionForStartNode
    MakeCall(startNodeWas, 0x7EF4DF, reinterpret_cast<const void*>(0x501B50));
    MakeCall(startNode, 0x7EF4DF, reinterpret_cast<const void*>(&FindMissionForStartNode));
    if (!PatchIfAs(0x7EF4DF, {startNodeWas[0], startNodeWas[1], startNodeWas[2], startNodeWas[3], startNodeWas[4]}, startNode,
                   sizeof(startNode), "the mission start nodes"))
        return;
    for (DWORD at : {0x6C9163u, 0x6C9175u}) {  // call 0x504D70 (the saved mission)  ->  call MissionForLevelLoad
        BYTE was[5], call[5];
        MakeCall(was, at, reinterpret_cast<const void*>(0x504D70));
        MakeCall(call, at, reinterpret_cast<const void*>(&MissionForLevelLoad));
        if (!PatchIfAs(at, {was[0], was[1], was[2], was[3], was[4]}, call, sizeof(call), "the level load's mission"))
            return;
    }
    g_missionFailure = reinterpret_cast<MissionFailureFn>(rfa::HookFunction(kMissionFailure, kMissionFailurePrologue, reinterpret_cast<const void*>(&MissionFailureHook)));
    g_makeSquad = reinterpret_cast<MakeSquadFn>(rfa::HookFunction(kMakeSquad, 7, reinterpret_cast<const void*>(&MakeSquadHook)));
    g_missionUpdate = reinterpret_cast<MissionUpdateFn>(rfa::HookFunction(kMissionUpdate, kMissionUpdatePrologue, reinterpret_cast<const void*>(&MissionUpdateHook)));
    BYTE mount[5];  // call 0x6B40D0 (the level's archives)  ->  call MountLevelArchivesHook
    MakeCall(mount, 0x6C971C, reinterpret_cast<const void*>(&MountLevelArchivesHook));
    if (!PatchIfAs(0x6C971C, {0xE8, 0xAF, 0xA9, 0xFE, 0xFF}, mount, sizeof(mount), "the level's archives"))
        return;
    BYTE precache[5];  // call 0x6B47D0 (the pack's precache table)  ->  call PrecacheTableForPack
    MakeCall(precache, 0x517A3F, reinterpret_cast<const void*>(&PrecacheTableForPack));
    if (!PatchIfAs(0x517A3F, {0xE8, 0x8C, 0xCD, 0x19, 0x00}, precache, sizeof(precache), "the pack's precache table"))
        return;
    const BYTE* load = reinterpret_cast<const BYTE*>(0x519550);
    if (load[0] != 0x55 || load[1] != 0x8B || load[2] != 0xEC || !rfa::ReplaceFunction(0x519550, reinterpret_cast<const void*>(&LoadSpLevel))) {
        rfa::Log("Custom missions: couldn't take over the packs' level load (0x519550); custom missions are off");
        return;
    }
    g_customMissionsReady = true;
    g_packWrittenAtStart = PackWritten();
    const bool there = GetFileAttributesW(RfaPackFolder().c_str()) != INVALID_FILE_ATTRIBUTES;
    rfa::Log("Custom missions: on (pack %d, build\\dlc07\\pc\\cache%s)", kRfaPack, there ? "" : " isn't there yet: no missions to play");
}

// Lua: rfa_custom_missions_start() -> true (the menu starts our pack as it starts Path to War: its fade, then
// the pack's menu: New Game, Continue), or false and why.
int __cdecl LuaCustomMissionsStart(lua_State* L) {
    const char* why = nullptr;
    if (!g_customMissionsReady) why = "Custom missions are off: logs\\rfa_mods.log says why.";
    const int place = why ? -1 : FindPack(kRfaPack);
    if (!why && place < 0)
        why = "No custom missions are installed: the game found no build\\dlc07\\pc\\cache when it started (restart it after adding one).";
    if (!why && !PackHasSpLevels(place)) why = "The custom missions pack has no dlc07_sp_levels.xtbl (its first level and mission).";
    if (!why) {
        const FILETIME now = PackWritten();
        if (CompareFileTime(&now, &g_packWrittenAtStart) != 0)
            why = "The custom missions were built again since the game started (the editor's Build pack, or a new Custom mission level). "
                  "Restart the game to play them: it reads them only as it starts.";
    }
    if (why) {
        rfa::Log("Custom missions: not started: %s", why);
        rfa::game::lua_pushboolean(L, false);
        rfa::game::lua_pushstring(L, why);
        return 2;
    }
    g_menuPack = kRfaPack;
    MenuStartPack();
    rfa::Log("Custom missions: starting pack %d from the main menu", kRfaPack);
    rfa::game::lua_pushboolean(L, true);
    return 1;
}

// The packs' menu in our mode (ui_dlc_menu_pc.lua): its title, and a row for each of our missions.
// rfa_custom_missions_active() -> true while the menu is our pack's.
int __cdecl LuaCustomMissionsActive(lua_State* L) {
    rfa::game::lua_pushboolean(L, g_customMenuActive);
    return 1;
}
// The missions the pack's hubs offer (build\dlc07\pc\cache\dlc07_hub_missions.txt, one name a line, written by the
// editor's Build pack): played from their hub, so not rows of the menu. Read again each time the menu counts its rows.
std::vector<std::string> g_hubContained;
void ReadHubContained() {
    g_hubContained.clear();
    std::ifstream file(RfaPackFolder() + L"\\dlc07_hub_missions.txt");
    for (std::string line; std::getline(file, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) g_hubContained.push_back(line);
    }
}
bool InAHub(const char* mission) {
    for (const std::string& name : g_hubContained)
        if (mission && _stricmp(name.c_str(), mission) == 0) return true;
    return false;
}
// Our pack's sp_levels rows the menu lists, in the table's order (a hub's missions left out): the n-th's index in
// the game's list (all packs'), or -1.
int CustomLevelIndex(int n) {
    for (int i = 0, count = SpLevelCount(); i < count; ++i) {
        const SpLevel* level = SpLevelAt(i);
        if (level && level->pack == kRfaPack && !InAHub(level->mission) && n-- == 0) return i;
    }
    return -1;
}
// rfa_custom_missions_count() -> how many missions our pack's menu lists.
int __cdecl LuaCustomMissionsCount(lua_State* L) {
    ReadHubContained();
    int n = 0;
    while (CustomLevelIndex(n) >= 0) ++n;
    rfa::game::lua_pushnumber(L, n);
    return 1;
}
// rfa_custom_missions_get(n) (from 1) -> its mission's name and its level's, then their labels for the menu (the
// mission's in capitals with spaces for underscores, "RFA TEST"; the level's without its extension, "world_08_03"),
// or nil. The labels are made here: the game's Lua has no string library.
int __cdecl LuaCustomMissionsGet(lua_State* L) {
    const int index = CustomLevelIndex(static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1);
    const SpLevel* level = index >= 0 ? SpLevelAt(index) : nullptr;
    if (!level) {
        rfa::game::lua_pushnil(L);
        return 1;
    }
    char mission[sizeof(level->mission) + 1] = {}, name[sizeof(level->level) + 1] = {};
    memcpy(mission, level->mission, sizeof(level->mission));
    memcpy(name, level->level, sizeof(level->level));
    rfa::game::lua_pushstring(L, mission);
    rfa::game::lua_pushstring(L, name);
    for (char* c = mission; *c; ++c) *c = *c == '_' ? ' ' : static_cast<char>(toupper(static_cast<unsigned char>(*c)));
    if (char* dot = strrchr(name, '.')) *dot = 0;
    rfa::game::lua_pushstring(L, mission);
    rfa::game::lua_pushstring(L, name);
    return 4;
}
// rfa_custom_missions_choose(n) (from 1) -> true: the menu's New Game (rf4_dlc_menu_new_game) starts that mission.
int __cdecl LuaCustomMissionsChoose(lua_State* L) {
    const int index = CustomLevelIndex(static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1);
    g_chosenCustomLevel = index;
    if (const SpLevel* level = ChosenCustomLevel()) rfa::Log("Custom missions: %s chosen in the menu", level->mission);
    rfa::game::lua_pushboolean(L, index >= 0);
    return 1;
}

// rfa_custom_mission_won() -> the label of the mission of ours just completed ("RFA TEST"), or nil (ui_failure.lua).
// rfa_custom_missions_accept(accepted): the answer to a hub giver's offer (see OfferMission).
int __cdecl LuaCustomMissionsAccept(lua_State* L) {
    const bool accepted = rfa::game::lua_gettop(L) >= 1 && rfa::game::lua_toboolean(L, 1) != 0;
    const std::string mission = g_offeredMission;
    g_offeredMission.clear();
    if (mission.empty()) return 0;
    rfa::Log("Custom missions: %s %s", mission.c_str(), accepted ? "accepted" : "declined");
    if (accepted) SwitchToMission(mission);
    return 0;
}

// rfa_custom_mission_won(): the mission's label once one of ours is over (nil before), whether it failed, and the
// screen's line (the label, or why it failed).
int __cdecl LuaCustomMissionWon(lua_State* L) {
    if (g_customMissionWon.empty()) { rfa::game::lua_pushnil(L); return 1; }
    rfa::game::lua_pushstring(L, g_customMissionWon.c_str());
    rfa::game::lua_pushboolean(L, g_customMissionFailed);
    rfa::game::lua_pushstring(L, g_customMissionFailLine.c_str());
    rfa::game::lua_pushboolean(L, g_customMissionPlayOn);
    rfa::game::lua_pushboolean(L, g_customMissionSector);
    if (g_customMissionPlayOn) {  // asked once, as the screen opens: a later game over is the game's own screen again
        g_customMissionPlayOn = false;
        g_customMissionSector = false;
        g_customMissionWon.clear();
    }
    return 5;
}

// rfa_custom_sector_next() -> a sector liberated whose screen is still to show: its label and its line (ui_failure.lua
// shows it next, as its MISSION COMPLETE closes), or nil.
int __cdecl LuaCustomSectorNext(lua_State* L) {
    while (!g_sectorScreens.empty()) {
        const CustomSector* sector = SectorNamed(g_sectorScreens.front());
        g_sectorScreens.pop_front();
        if (!sector) continue;
        rfa::Log("Custom missions: SECTOR LIBERATED shows for %s after the mission's screen", sector->name.c_str());
        rfa::game::lua_pushstring(L, ScreenLabel(sector->name).c_str());
        rfa::game::lua_pushstring(L, SectorLine(*sector).c_str());
        return 2;
    }
    rfa::game::lua_pushnil(L);
    return 1;
}
// rfa_custom_screen_closed(): our screen (MISSION COMPLETE, MISSION FAILED, SECTOR LIBERATED) is going.
int __cdecl LuaCustomScreenClosed(lua_State* L) {
    (void)L;
    g_ourScreenOpen = false;
    g_sectorQueuedAt = GetTickCount();  // (another liberation waits a moment)
    return 0;
}

// After MISSION COMPLETE the game's way out of a level (rf4_failure_quit_game) lands in the packs' menu, which is ours
// (CUSTOM MISSIONS); the player asked for the main menu, and a second level loaded in the same stay in a pack's mode
// ran out of the level pool ("Failed aligned alloc ... in level pool"). So ui_failure.lua asks for the way out first,
// rfa_custom_missions_leave(true), and our ui_dlc_menu_pc.lua, as it opens, asks rfa_custom_missions_leave() (true
// once) and leaves the packs' mode as its own Back does (rf4_dlc_menu_end): the main menu, with the pack set up afresh
// the next time.
bool g_leaveAfterComplete = false;
int __cdecl LuaCustomMissionsLeave(lua_State* L) {
    if (rfa::game::lua_gettop(L) >= 1) {
        g_leaveAfterComplete = rfa::game::lua_toboolean(L, 1) != 0;
        return 0;
    }
    const bool leave = g_leaveAfterComplete;
    g_leaveAfterComplete = false;
    if (leave) rfa::Log("Custom missions: back to the main menu after MISSION COMPLETE");
    rfa::game::lua_pushboolean(L, leave);
    return 1;
}

// With LogLookups=1, the Ruin map list is logged too when a Ruin match begins
// (rf4_wrecking_crew_begin_match → 0x50F400): the map chosen and every map's file name.
constexpr DWORD kBeginRuinMatch = 0x50F400;
constexpr size_t kBeginRuinMatchPrologue = 9;  // push ebp / mov ebp,esp / sub esp,110h
using BeginRuinMatchFn = void(__cdecl*)();
BeginRuinMatchFn g_beginRuinMatch;

void __cdecl BeginRuinMatchHook() {
    std::string names;
    for (int i = 0; i < g_ruinMapCount && i < 35; ++i) {
        const char* name = g_ruinMaps[i] ? g_ruinMaps[i]->fileName : nullptr;
        names += (i ? ", " : "") + std::to_string(i) + " " + (name ? name : "(none)");
    }
    rfa::Log("Ruin match beginning: map %d of %d; the game's list: %s", g_chosenRuinMap, g_ruinMapCount, names.c_str());
    g_beginRuinMatch();
}

bool __cdecl FindFileHook(FileFindResult* result, const char* name, bool flag) {
    const bool found = g_findFile(result, name, flag);
    if (g_logLookups && name && IsLevelFile(name)) {
        const char* sourceStr = !found                 ? "not found"
                      : result->source == 1 ? "in an archive"
                      : result->source == 2 ? "in a virtual folder"
                      : result->source == 0 ? "loose file"
                                             : "found";
        rfa::LogDetail("Level lookup: %s -> %s (%lu bytes)", name, sourceStr, found ? result->size : 0ul);
    }
    if (!found && name) return FindNewFile(result, name);
    if (!found || result->source != 1 || !name) return found;  // not found, or not inside an archive

    Override* o = FindLevelReplacement(name);  // (the loaded level's own copy, if it carries one: RFAL replacements@1)
    if (!o) {
        SharedFiles shared;
        auto overrides = g_overrides.find(Lower(name));
        if (overrides == g_overrides.end() || IsLuaScript(overrides->first)) return found;
        auto match = std::find_if(overrides->second.begin(), overrides->second.end(), [&](const Override& candidate) {
            return candidate.archiveSize == result->size && (candidate.level.empty() || candidate.level == g_activeLevel);
        });
        if (match == overrides->second.end()) {
            RFA_LOG_DETAIL_FIRST(20, "Override %s not used here: the game loaded another archive's %s (%lu bytes)",
                          overrides->second.front().relative.c_str(), name, result->size);
            return found;
        }
        o = &*match;
    }

    // Start the result again the way the game's FindFile does, then let the game's own loose-file
    // lookup fill it in for the replacement.
    const FileFindResult gameCopy = *result;
    result->source = -1;
    result->pathType = -1;
    result->name[0] = '\0';
    result->size = 0;
    result->archiveEntry = nullptr;
    const bool ok = rfa::game::FindLooseFile(result, o->ansiPath.c_str(), 0);
    if (InterlockedExchange(&o->used, 1) == 0) {
        if (ok) rfa::LogDetail("Using override %s", o->relative.c_str());
        else rfa::Log("Override %s could not be opened; the game's own file is used", o->relative.c_str());
    }
    if (!ok) *result = gameCopy;
    return true;
}

// Tables read while the game starts (0xC8E760) come from a cache of table.vpp_pc held in memory, not through FindFile,
// so overrides of those tables were missed: the Infestation map list was sized and filled from the game's own
// mp_levels.xtbl, its 16 maps (found live 2026-12-17). 0xC8FB00 fills the cache (one call of 0xC8FC90 per file, a
// thiscall on the cache: name, data, size; ret 0Ch) and sets [0x290A570]; 0xC8FCD0 looks a name up. The lookup itself
// is hooked by the guerrilla_world mod (its prologue copied) and its one call by rfa_qol, so the loader leaves it
// alone (a prologue hook there made guerrilla_world's copy jump nowhere: the game quit at start-up) and changes the
// filling instead: the Infestation map list's two tables go into the cache as their overrides, under FindFile's rule
// (an override replaces only the copy of its own size). The cache keeps the pointer, so the bytes stay for good.
using TableCacheAddFn = bool(__thiscall*)(void* cache, const char* name, const void* data, DWORD size);
TableCacheAddFn g_tableCacheAdd = nullptr;
constexpr DWORD kTableCacheAdd = 0xC8FC90;
constexpr size_t kTableCacheAddPrologue = 6;  // push ebp / mov ebp,esp / sub esp,8
const BYTE kTableCacheAddBytes[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x89, 0x4D, 0xF8};  // ... / mov [ebp-8],ecx
std::map<std::string, std::string> g_tableCacheOverrides;  // lower-case name -> the override's bytes, in the cache

const std::string* MpLevelsTable() {
    const auto found = g_tableCacheOverrides.find("mp_levels.xtbl");
    return found == g_tableCacheOverrides.end() ? nullptr : &found->second;
}
const char* const kStartTables[] = {"mp_levels.xtbl", "rf4_mp_pregame.xtbl"};  // the tables given their override here

bool __fastcall TableCacheAddHook(void* cache, void* /*edx*/, const char* name, const void* data, DWORD size) {
    if (name && std::any_of(std::begin(kStartTables), std::end(kStartTables), [&](const char* t) { return _stricmp(t, name) == 0; })) {
        auto overrides = g_overrides.find(Lower(name));
        if (overrides != g_overrides.end()) {
            auto match = std::find_if(overrides->second.begin(), overrides->second.end(), [&](const Override& candidate) {
                return candidate.archiveSize == size && candidate.level.empty();
            });
            std::string bytes;
            if (match == overrides->second.end()) {
                // (not the copy its override replaces)
            } else if (!ReadWholeFile(match->path, bytes) || bytes.empty()) {
                rfa::Log("Override %s could not be read; the game's own table is used", match->relative.c_str());
            } else {
                auto kept = g_tableCacheOverrides.try_emplace(overrides->first, std::move(bytes)).first;  // never replaced
                rfa::Log("Tables: %s read as the game starts, from %s (%u bytes)", name, match->relative.c_str(),
                         static_cast<unsigned>(kept->second.size()));
                return g_tableCacheAdd(cache, name, kept->second.data(), static_cast<DWORD>(kept->second.size()));
            }
        }
    }
    return g_tableCacheAdd(cache, name, data, size);
}

void Widen(const char* text, wchar_t* out, int size) {
    if (!MultiByteToWideChar(CP_ACP, 0, text ? text : "", -1, out, size)) out[0] = L'\0';
}

// ---- The main menu's music (Options > Main Menu > Music: [MainMenu] Music= in rfa_mods.ini) -----------
//
// The main menu plays its music by setting the music mode "Main Menu and Loading" (game_music_modes.xtbl;
// 0x53E2A0, the mode's name, 1, 1 or 0, 0) when it starts (0x590470, the push at 0x59059E) and when it is
// shown again (0x590CB0, the push at 0x590CE5). Both pushes are pointed at the chosen mode's name instead:
// any of the game's 36 modes (each mission's, quest's, Infestation's and Ruin's music, the credits'). The
// loading screens keep the menu's own. The list is in the order Options > Main Menu > Music shows it.
constexpr const char* kMusicModes[] = {
    "Main Menu and Loading",
    "Mission 1", "Mission 2", "Mission 3", "Mission 4", "Mission 5", "Mission 6", "Mission 7", "Mission 8",
    "Mission 9", "Mission 12", "Mission 13", "Mission 14", "Mission 16", "Mission 16b", "Mission 17a",
    "Mission 17b", "Mission 17c",
    "Quest 01", "Quest 02", "Quest 03", "Quest 04", "Quest 06", "Quest 07", "Quest 08", "Quest 10",
    "MP_Alpha", "MP_Bravo", "MP_Charlie", "MP_Delta", "MP_Echo", "MP_Foxtrot", "MP_Golf", "MP_Hotel",
    "Ruin_Mode", "Credits",
};
constexpr int kMusicModeCount = static_cast<int>(sizeof(kMusicModes) / sizeof(kMusicModes[0]));
constexpr DWORD kMenuMusicPushes[] = {0x59059E, 0x590CE5};  // push imm32 ("Main Menu and Loading", 0xF89A24)
constexpr DWORD kMenuMusicName = 0xF89A24;
auto const SetMusicMode = reinterpret_cast<void(__cdecl*)(const char*, bool, bool, int)>(0x53E2A0);
auto const ActivateMusicTrigger = reinterpret_cast<int(__cdecl*)(const char*)>(0x53E7F0);
int g_menuMusic = 0;

// Points the main menu's pushes at the chosen mode's name. False if the code isn't as expected.
bool SetMenuMusic(int index) {
    if (index < 0 || index >= kMusicModeCount) index = 0;
    const DWORD name = index == 0 ? kMenuMusicName : reinterpret_cast<DWORD>(kMusicModes[index]);
    for (DWORD push : kMenuMusicPushes) {
        const BYTE* code = reinterpret_cast<const BYTE*>(push);
        if (code[0] != 0x68) {
            rfa::Log("Main menu music: the code at 0x%08lX isn't the push it should be; the game's own music plays", push);
            return false;
        }
        if (!rfa::PatchCode(reinterpret_cast<void*>(push + 1), &name, sizeof(name))) return false;
    }
    g_menuMusic = index;
    return true;
}

void InstallMenuMusic() {
    const int index = rfa::IniInt(L"MainMenu", L"Music", 0);
    if (index != 0 && SetMenuMusic(index)) rfa::Log("Main menu music: %s's", kMusicModes[g_menuMusic]);
}

// Options > Main Menu changed the music: the menu plays it now (it is open behind the options screen).
void MenuMusicChanged(int index) {
    if (index == g_menuMusic || !SetMenuMusic(index)) return;
    rfa::Log("Main menu music: %s's", kMusicModes[g_menuMusic]);
    SetMusicMode(kMusicModes[g_menuMusic], true, true, 0);
    if (g_menuMusic == 0) ActivateMusicTrigger("Main Menu");  // as the menu starts its own
}

// ---- RFA-Mod's UI pack (the main menu's Modern style's pictures: the editor's RfaFormats UiPack) ------------
//
// A document of pictures only, rfa_ui_modern, in overrides\build\pc\cache, listed in the interface's asset list
// and project overrides. The game reads those lists once, as it starts: a document it doesn't know stops it
// ("no SRID"), so it is loaded only if all of it was there when the game started.
constexpr char kUiPackDocument[] = "rfa_ui_modern";
bool g_uiPackThere = false;

bool FileHolds(const std::wstring& path, const char* text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    std::string bytes(GetFileSize(file, nullptr), '\0');
    DWORD read = 0;
    const bool ok = !bytes.empty() && ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
    CloseHandle(file);
    return ok && bytes.find(text, 0) != std::string::npos;
}

void FindUiPack() {
    const std::wstring cache = rfa::RootDir() + L"\\overrides\\build\\pc\\cache\\";
    g_uiPackThere = GetFileAttributesW((cache + L"rfa_ui_modern.str2_pc").c_str()) != INVALID_FILE_ATTRIBUTES &&
                    GetFileAttributesW((cache + L"rfa_ui_modern2.str2_pc").c_str()) != INVALID_FILE_ATTRIBUTES &&
                    FileHolds(cache + L"interface.vpp_pc\\vint_doc_containers.asm_pc", "rfa_ui_modern2") &&
                    FileHolds(cache + L"misc.vpp_pc\\rfg.vint_proj", "<doc_name>rfa_ui_modern</doc_name>");
    rfa::Log(g_uiPackThere ? "UI pack: rfa_ui_modern is there (the main menu's Modern style uses its pictures)"
                           : "UI pack: not there yet (the editor makes it; the main menu's Modern style does without its pictures)");
}

// Lua: rfa_load_ui_pack() -> true if the UI pack's document is being loaded (it is there), false if not. The menu
// waits for vint_document_find to find it before it shows its pictures.
int __cdecl LuaLoadUiPack(lua_State* L) {
    if (g_uiPackThere) {
        using LoadDocumentFn = unsigned short(__cdecl*)(const char*, int, float, int, int, int, int);
        // As guerrilla_hud loads its documents while playing (the console's vint_doc_load does so too).
        reinterpret_cast<LoadDocumentFn>(0x563990)(kUiPackDocument, 0, 0.0f, 0, 0, 0x80, 0);
    }
    rfa::game::lua_pushboolean(L, g_uiPackThere);
    return 1;
}

// Lua: rfa_processing_popup(on) shows or hides the game's processing screen (ui_popup_halt), as the game does
// while it loads or saves: 0x5A3FF0 (the kind: 4, PLEASE WAIT, its row in the table at 0x10FB838; not on
// black) and 0x5A4060 (true: now, past the kind's least time on screen). The menu puts its own words on it.
// The kind on screen is at 0x10FB830 (-1: none). The game takes the screen down from many places (some two
// dozen callers of 0x5A4060) and a wait asks again each frame, so it is shown again only when it isn't ours.
//
// While a wait is on, the game isn't let take it down: HaltHideHook and HaltShowHook turn away its calls to hide
// the screen or put another kind in its place (the menu's own hide goes past them). The hold lasts as long as
// the wait asks each frame, and lapses two seconds after it stops asking, so a wait that dies can't leave the
// screen up for good.
using HaltShowFn = void(__cdecl*)(int kind, bool onBlack);
using HaltHideFn = void(__cdecl*)(bool now);
constexpr DWORD kHaltShow = 0x5A3FF0;
constexpr size_t kHaltShowPrologue = 6;   // push ebp / mov ebp,esp / sub esp,8
constexpr DWORD kHaltHide = 0x5A4060;
constexpr size_t kHaltHidePrologue = 10;  // push ebp / mov ebp,esp / movzx eax,byte ptr [1363209h]
constexpr int kHaltOurs = 4;              // MENU_PLEASE_WAIT
HaltShowFn g_haltShow = reinterpret_cast<HaltShowFn>(kHaltShow);
HaltHideFn g_haltHide = reinterpret_cast<HaltHideFn>(kHaltHide);
ULONGLONG g_haltHeldUntil = 0;
bool g_haltReleasing = false;

bool HaltHeld() {
    return !g_haltReleasing && GetTickCount64() < g_haltHeldUntil &&
           *reinterpret_cast<volatile int*>(0x10FB830) == kHaltOurs;
}

void __cdecl HaltShowHook(int kind, bool onBlack) {
    if (kind != kHaltOurs && kind != -1 && HaltHeld()) return;  // another kind in its place: not now
    g_haltShow(kind, onBlack);
}

void __cdecl HaltHideHook(bool now) {
    if (HaltHeld()) return;  // the game taking it down: not while the wait is on
    g_haltHide(now);
}

void InstallProcessingHold() {
    auto show = reinterpret_cast<HaltShowFn>(
        rfa::HookFunction(kHaltShow, kHaltShowPrologue, reinterpret_cast<void*>(&HaltShowHook)));
    auto hide = reinterpret_cast<HaltHideFn>(
        rfa::HookFunction(kHaltHide, kHaltHidePrologue, reinterpret_cast<void*>(&HaltHideHook)));
    if (show) g_haltShow = show;
    if (hide) g_haltHide = hide;
    if (!show || !hide)
        rfa::Log("Could not hook the processing screen; the game may take it down while the menu waits (it is put back)");
}

// ---- A level that fails to load: back to the main menu, which says so --------------------------------------------
//
// The world load (0x6C8940, fastcall, ECX = the world; false when its territory, the level's archives, couldn't be
// read: "Could not find territory %s", the name at world +0x2554) is watched. Its caller (gs_load_process 0x55E380)
// then unloads and goes back to the main menu (Ruin: 0x5613C0(0)), but the game has been seen closing instead: it
// leaves through its exit state (0x14, set with 0x53FCD0) when the window's close flag (0x293A88A, read by
// 0xCB1150) is up. While it recovers from a failed load, neither is let through: the exit becomes the main menu and
// the close flag reads as down. The main menu then shows a message (rfa_failed_level) and the recovery ends; it
// also lapses after a minute.
using WorldLoadFn = unsigned(__fastcall*)(void* world);
using SetStateFn = void(__cdecl*)(int state, bool now);
using QuitAskedFn = bool(__cdecl*)();
constexpr DWORD kWorldLoad = 0x6C8940;
constexpr size_t kWorldLoadPrologue = 9;   // push ebp / mov ebp,esp / sub esp,9Ch
constexpr DWORD kSetState = 0x53FCD0;
constexpr size_t kSetStatePrologue = 6;    // push ebp / mov ebp,esp / sub esp,10h
constexpr DWORD kQuitAsked = 0xCB1150;
constexpr size_t kQuitAskedPrologue = 8;   // push ebp / mov ebp,esp / mov al,byte ptr [293A88Ah]
constexpr int kStateExit = 0x14, kStateFrontEnd = 0;
WorldLoadFn g_worldLoad = nullptr;
SetStateFn g_setState = nullptr;
QuitAskedFn g_quitAsked = nullptr;
SRWLOCK g_failedLock = SRWLOCK_INIT;
std::string g_failedLevel;               // for the main menu's message, until it has shown it
volatile ULONGLONG g_failedAt = 0;       // when it failed (0: not recovering)
volatile bool g_failedCloseLogged = false;

// A level's settings (settings@1, docs\rfal-2.md): what it changes while it is loaded. The mount step (RfaLevels.exe) checks a level's <name>_settings.json and writes
// user_maps\.mount\settings\<zone>.txt, a line each; they are applied once the level has loaded (its world loaded,
// then the game's next state, the game itself), on the main thread:
//   time <hour> <minute>        the game clock, as the script action set_time_of_day does (0x520410(h, m, 0), 0x5303C0)
//   clock stopped|running       held there or let run, as pause_time_of_day does (0x520460)
//   command <command> <values>  one of the game's own console commands (0xC7BDB0) that set the lighting, fog, the
//                               clock's speed, destruction or start a music trigger; checked again here (kLevelCommands,
//                               numbers or a name only), so a level can only ever set values.
inline const auto SetGameClock = rfa::game::At<void(__cdecl*)(int hour, int minute, int second)>(0x520410);
inline const auto UpdateTimeOfDay = rfa::game::At<void(__cdecl*)()>(0x5303C0);
inline const auto PauseGameClock = rfa::game::At<void(__cdecl*)(int paused)>(0x520460);
constexpr const char* kLevelCommands[] = {
    "tod_enabled", "tod_light_color", "tod_ambient", "tod_back_ambient", "tod_light_angles",
    "tod_fog_color", "tod_fog_ground", "tod_fog_atmosphere_scale", "tod_fog_density", "tod_fog_density_offset",
    "tod_cloud_horizon_strenghts", "tod_cloud_overhead_strenghts", "TOD_intensity_scale",
    "R_fog_density_scale", "r_fog_atmosphere_scale", "game_clock_scale_factor",
    "rfg_object_energy_scale", "rfg_vehicle_energy_scale", "rfg_walker_energy_scale", "rfg_walker_attack_energy_scale",
    "salvage_explosion_impulse_multiplier", "gamemusic_activate_trigger",
};
std::string g_levelSettingsPending;  // the level whose settings wait for the game's next state

bool LevelCommandAllowed(const std::string& command) {
    for (char c : command)
        if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '.' && c != '-' && c != ' ') return false;
    const std::string name = command.substr(0, command.find(' '));
    for (const char* allowed : kLevelCommands)
        if (_stricmp(name.c_str(), allowed) == 0) return true;
    return false;
}

void ApplyLevelSettings(const std::string& level) {
    std::wstring file = rfa::RootDir() + L"\\user_maps\\.mount\\settings\\";
    for (char c : level) file += static_cast<wchar_t>(static_cast<unsigned char>(c));
    file += L".txt";
    std::ifstream in(file);
    if (!in) return;
    // Infestation (the game's multiplayer, [0x2685118] set) runs its rounds itself, the clock included, so its levels
    // keep the game's own clock and settings. (2026-12-17: infestation_test, whose settings were only the export's
    // defaults "time 12 0" and "clock running", stayed on its pre-game screen with no player; setting the clock after
    // the load is the suspect, not yet proven.)
    if (g_multiplayer) {
        rfa::Log("Level %s: its settings are left out in Infestation (the game's own clock runs its rounds)", level.c_str());
        return;
    }
    int applied = 0;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        int hour = 0, minute = 0;
        if (sscanf_s(line.c_str(), "time %d %d", &hour, &minute) == 2 && hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59) {
            SetGameClock(hour, minute, 0);
            UpdateTimeOfDay();
            ++applied;
        } else if (line == "clock stopped" || line == "clock running") {
            PauseGameClock(line == "clock stopped" ? 1 : 0);
            ++applied;
        } else if (line.rfind("command ", 0) == 0 && LevelCommandAllowed(line.substr(8))) {
            const int result = RunConsoleCommand("%s", line.substr(8).c_str());
            if (result == 0) rfa::Log("Level %s: its setting \"%s\" wasn't taken by the console", level.c_str(), line.substr(8).c_str());
            ++applied;
        } else if (!line.empty()) {
            rfa::Log("Level %s: its setting \"%s\" isn't one a level may use; left out", level.c_str(), line.c_str());
        }
    }
    if (applied) rfa::Log("Level %s: %d setting(s) applied (user_maps\\.mount\\settings\\%s.txt)", level.c_str(), applied, level.c_str());
}

bool RecoveringFromFailedLoad() {
    const ULONGLONG at = g_failedAt;
    return at != 0 && GetTickCount64() - at < 60000;
}

unsigned __fastcall WorldLoadHook(void* world) {
    auto bytes = static_cast<const char*>(world);
    // (Not a load put off or called off: those return false too, with these set.)
    const bool real = *reinterpret_cast<const int*>(bytes + 0x23F4) == 0 && !(static_cast<BYTE>(bytes[0x2514]) & 0x24);
    RFALoader_RescanOverrides();  // (a level made or saved since the game started is known before its archives are looked for)
    const unsigned loaded = g_worldLoad(world);
    if (real && !(loaded & 0xFF)) {
        char name[128];
        strncpy_s(name, bytes + 0x2554, _TRUNCATE);
        AcquireSRWLockExclusive(&g_failedLock);
        g_failedLevel = name;
        ReleaseSRWLockExclusive(&g_failedLock);
        g_failedCloseLogged = false;
        g_failedAt = GetTickCount64();
        rfa::Log("Level %s failed to load (its archive wasn't found, or its files couldn't be read): back to the main menu", name);
    } else if (real) {
        char name[128];
        strncpy_s(name, bytes + 0x2554, _TRUNCATE);
        g_levelSettingsPending = Lower(name);
    }
    return loaded;
}

void __cdecl SetStateHook(int state, bool now) {
    if (state == kStateExit && RecoveringFromFailedLoad()) {
        rfa::Log("The game was about to close after the failed load: it goes to the main menu instead");
        state = kStateFrontEnd;
    }
    g_setState(state, now);
    if (!g_levelSettingsPending.empty() && state != kStateExit && state != kStateFrontEnd) {
        const std::string level = g_levelSettingsPending;
        g_levelSettingsPending.clear();
        ApplyLevelSettings(level);
    }
}

bool __cdecl QuitAskedHook() {
    const bool asked = g_quitAsked();
    if (!asked || !RecoveringFromFailedLoad()) return asked;
    *reinterpret_cast<volatile BYTE*>(0x293A88A) = 0;
    if (!g_failedCloseLogged) {
        g_failedCloseLogged = true;
        rfa::Log("The game's window was told to close while it went back from the failed load: it stays open");
    }
    return false;
}

void InstallLoadFailure() {
    g_worldLoad = reinterpret_cast<WorldLoadFn>(rfa::HookFunction(kWorldLoad, kWorldLoadPrologue, reinterpret_cast<void*>(&WorldLoadHook)));
    if (!g_worldLoad) {
        rfa::Log("Could not hook the world load; a level that fails to load may close the game");
        return;
    }
    g_setState = reinterpret_cast<SetStateFn>(rfa::HookFunction(kSetState, kSetStatePrologue, reinterpret_cast<void*>(&SetStateHook)));
    g_quitAsked = reinterpret_cast<QuitAskedFn>(rfa::HookFunction(kQuitAsked, kQuitAskedPrologue, reinterpret_cast<void*>(&QuitAskedHook)));
    if (!g_setState || !g_quitAsked) rfa::Log("Could not hook the game's exit; a level that fails to load may still close the game");
}

// Lua: rfa_failed_level() -> the level that failed to load since the main menu last asked, and whether it is a custom
// one (no archive of the game's), or nil. Asking ends the recovery (see above).
int __cdecl LuaFailedLevel(lua_State* L) {
    AcquireSRWLockExclusive(&g_failedLock);
    const std::string name = g_failedLevel;
    g_failedLevel.clear();
    ReleaseSRWLockExclusive(&g_failedLock);
    g_failedAt = 0;
    if (name.empty()) {
        rfa::game::lua_pushnil(L);
        return 1;
    }
    std::wstring gameDir = rfa::game::InstalledExePath();
    gameDir.resize(gameDir.find_last_of(L'\\'));
    const std::wstring archive = gameDir + L"\\build\\pc\\cache\\" + std::wstring(name.begin(), name.end()) + L".vpp_pc";
    rfa::game::lua_pushstring(L, name.c_str());
    rfa::game::lua_pushboolean(L, GetFileAttributesW(archive.c_str()) == INVALID_FILE_ATTRIBUTES);
    return 2;
}

int __cdecl LuaProcessingPopup(lua_State* L) {
    const bool on = rfa::game::lua_toboolean(L, 1) != 0;
    if (on) {
        g_haltHeldUntil = GetTickCount64() + 2000;
        if (*reinterpret_cast<volatile int*>(0x10FB830) != kHaltOurs) g_haltShow(kHaltOurs, false);
    } else {
        g_haltHeldUntil = 0;
        g_haltReleasing = true;
        g_haltHide(true);
        g_haltReleasing = false;
    }
    return 0;
}

// Lua: rfa_get_setting(section, key, default) -> number from rfa_mods.ini
int __cdecl LuaGetSetting(lua_State* L) {
    using namespace rfa::game;
    const double fallback = lua_gettop(L) >= 3 ? lua_tonumber(L, 3) : 0.0;
    wchar_t section[64], key[64];
    Widen(lua_tolstring(L, 1, nullptr), section, 64);
    Widen(lua_tolstring(L, 2, nullptr), key, 64);
    lua_pushnumber(L, rfa::IniInt(section, key, static_cast<int>(fallback)));
    return 1;
}

// Lua: rfa_set_setting(section, key, value) saves to rfa_mods.ini and tells every mod about it.
int __cdecl LuaSetSetting(lua_State* L) {
    using namespace rfa::game;
    const char* section = lua_tolstring(L, 1, nullptr);
    const char* key = lua_tolstring(L, 2, nullptr);
    if (!section || !key) return 0;
    const double number = lua_tonumber(L, 3);
    const int value = static_cast<int>(number + (number < 0 ? -0.5 : 0.5));
    wchar_t sectionW[64], keyW[64];
    Widen(section, sectionW, 64);
    Widen(key, keyW, 64);
    if (rfa::IniInt(sectionW, keyW, value + 1) == value) return 0;  // unchanged
    WritePrivateProfileStringW(sectionW, keyW, std::to_wstring(value).c_str(), rfa::IniPath().c_str());
    rfa::Log("Menu changed [%s] %s=%d", section, key, value);
    if (_stricmp(section, "MainMenu") == 0 && _stricmp(key, "Music") == 0) MenuMusicChanged(value);
    using SettingChangedFn = void(__cdecl*)(const char*, const char*);
    for (HMODULE mod : g_mods)
        if (auto changed = reinterpret_cast<SettingChangedFn>(GetProcAddress(mod, "RFAMod_SettingChanged")))
            changed(section, key);
    return 0;
}

// Lua: rfa_log(text) writes to logs\rfa_mods.log, handy when editing override scripts.
int __cdecl LuaLog(lua_State* L) {
    const char* text = rfa::game::lua_tolstring(L, 1, nullptr);
    rfa::Log("lua: %s", text ? text : "(nil)");
    return 0;
}

// ---- The level editor, from the game's main menu (ui_main_menu_pc.lua's Level editor) ----------------
//
// rfa_open_level_editor([mode]) starts editor\RfaEditor.exe (with a mode, on New level for it); rfa_custom_levels() returns the names of the Ruin
// levels made with the editor's New level (the rows of our wrecking_crew_maps.xtbl whose archive the game
// folder hasn't); rfa_delete_custom_level(name) starts the editor with no window to delete one, all of it,
// as its Delete level does, and rfa_delete_custom_level_done() says when that has finished: nil while it
// runs, then the editor's exit code (0 deleted, 1 not a level of ours, 2 no game folder, 3 couldn't).

// One of the mod's tools in editor\ (RfaEditor.exe, GuerrillaBuilder.exe), started with its folder as its own.
bool StartTool(const wchar_t* name, const std::wstring& arguments, bool window, HANDLE* process) {
    const std::wstring exe = rfa::RootDir() + L"\\editor\\" + name;
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        rfa::Log("Main menu: %ls isn't there (build the editor, or copy bin\\editor\\ next to the loader)", exe.c_str());
        return false;
    }
    std::wstring command = L"\"" + exe + L"\"" + (arguments.empty() ? L"" : L" " + arguments);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = window ? SW_SHOWNORMAL : SW_HIDE;
    PROCESS_INFORMATION info{};
    const std::wstring folder = rfa::RootDir() + L"\\editor";
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, window ? 0 : CREATE_NO_WINDOW, nullptr,
                        folder.c_str(), &startup, &info)) {
        rfa::Log("Main menu: %ls couldn't be started (error %lu)", exe.c_str(), GetLastError());
        return false;
    }
    CloseHandle(info.hThread);
    if (process) *process = info.hProcess;
    else CloseHandle(info.hProcess);
    return true;
}

bool StartEditor(const std::wstring& arguments, bool window, HANDLE* process) {
    return StartTool(L"RfaEditor.exe", arguments, window, process);
}

// Lua: rfa_guerrilla_world_built() -> whether editor\GuerrillaBuilder.exe has made the Guerrilla world
// (its archives, overrides\build\pc\cache\rfg_l0.vpp_pc and rfg_l1.vpp_pc)
int __cdecl LuaGuerrillaWorldBuilt(lua_State* L) {
    const std::wstring cache = rfa::RootDir() + L"\\overrides\\build\\pc\\cache\\";
    const bool built = GetFileAttributesW((cache + L"rfg_l0.vpp_pc").c_str()) != INVALID_FILE_ATTRIBUTES ||
                       GetFileAttributesW((cache + L"rfg_l1.vpp_pc").c_str()) != INVALID_FILE_ATTRIBUTES;
    rfa::game::lua_pushboolean(L, built);
    return 1;
}

// Lua: rfa_console_command(line) -> true if rfa_qol's console will run it (as typed) at the start of the next
// frame: not from inside the menu's script, which a level load would take away under it.
int __cdecl LuaConsoleCommand(lua_State* L) {
    const char* line = rfa::game::lua_tolstring(L, 1, nullptr);
    using QueueFn = int(__cdecl*)(const char*);
    bool queued = false;
    for (HMODULE mod : g_mods)
        if (auto queue = reinterpret_cast<QueueFn>(GetProcAddress(mod, "RFAQol_QueueConsoleCommand")))
            if (!queued) queued = queue(line) != 0;
    if (!queued) rfa::Log("Main menu: \"%s\" couldn't be run: it needs rfa_qol's console (console=1 under [Mods])", line ? line : "");
    rfa::game::lua_pushboolean(L, queued);
    return 1;
}

// Lua: rfa_open_guerrilla_builder() -> true if editor\GuerrillaBuilder.exe was started
int __cdecl LuaOpenGuerrillaBuilder(lua_State* L) {
    const bool started = StartTool(L"GuerrillaBuilder.exe", L"", true, nullptr);
    if (started) rfa::Log("Guerrilla builder started from the main menu");
    rfa::game::lua_pushboolean(L, started);
    return 1;
}

// The editor started from the menu, and the event it sets once it has read (indexed) the game's files
// (Local\RFAModEditorReady: RfaEditor's MainWindow sets it after "Ready: ... files can be searched").
HANDLE g_editorStarted = nullptr;
HANDLE g_editorReady = nullptr;

// Lua: rfa_level_editor_ready() -> nil while the editor started from the menu is reading the game's files,
// true once it has, false if it closed first (or wasn't started).
int __cdecl LuaLevelEditorReady(lua_State* L) {
    if (g_editorReady && WaitForSingleObject(g_editorReady, 0) == WAIT_OBJECT_0) {
        RFALoader_RescanOverrides();  // the level it made is new in overrides\: known before the game looks for it
        rfa::game::lua_pushboolean(L, 1);
        return 1;
    }
    if (g_editorStarted && WaitForSingleObject(g_editorStarted, 0) == WAIT_TIMEOUT) {
        rfa::game::lua_pushnil(L);
        return 1;
    }
    rfa::game::lua_pushboolean(L, 0);
    return 1;
}

// An editor that is open already is asked over its pipe (\\.\pipe\RFAModEditor, the editor's GameMenuPipe) instead of
// starting another: one line, the arguments; it answers with its process id, which is watched as a started one is.
bool SendToOpenEditor(const std::wstring& arguments, HANDLE* process) {
    const wchar_t* name = L"\\\\.\\pipe\\RFAModEditor";
    HANDLE pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY && WaitNamedPipeW(name, 2000))
        pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return false;  // no editor open
    std::string line;
    for (wchar_t c : arguments) line.push_back(static_cast<char>(c));  // (ASCII: the menu keeps to it)
    line.push_back('\n');
    DWORD written = 0, read = 0;
    char answer[32] = {};
    const bool sent = WriteFile(pipe, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) && written == line.size() &&
                      ReadFile(pipe, answer, sizeof(answer) - 1, &read, nullptr) && read > 0;
    const DWORD error = sent ? 0 : GetLastError();
    CloseHandle(pipe);
    if (!sent) {
        rfa::Log("Main menu: the open level editor didn't answer (error %lu); starting another", error);
        return false;
    }
    const DWORD pid = strtoul(answer, nullptr, 10);
    if (process) {
        *process = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
        if (!*process) *process = GetCurrentProcess();  // (can't watch it: taken as open, which it is)
    }
    rfa::Log("Main menu: the level editor was open already (pid %lu): it was asked instead of starting another", pid);
    return true;
}

// Lua: rfa_open_level_editor([mode]) -> true if the editor was started (or the open one asked). With "ruin", "infestation" or
// "mission" (a custom mission's level: in no map list, a starter mission made for it and the CUSTOM MISSIONS pack built) it
// opens New level for that mode, as a base, once it has read the game's files.
// rfa_open_level_editor(mode, name, display, ground, size, textures, sky, replace): the Create level page chose it all
// (ground "new" or "none", size in metres, textures a level of the game's or "" for the first, replace: make the
// editor's level of that name again); the editor makes the level with no dialog once it has read the files, and opens it.
int __cdecl LuaOpenLevelEditor(lua_State* L) {
    using namespace rfa::game;
    const int given = lua_gettop(L);
    auto Text = [&](int at) -> std::string {
        const char* text = given >= at ? lua_tolstring(L, at, nullptr) : nullptr;
        return text ? text : "";
    };
    auto Wide = [](const std::string& text) { return std::wstring(text.begin(), text.end()); };  // (ASCII: the menu keeps to it)
    auto Quoted = [&](const std::string& text) { return L"\"" + Wide(text) + L"\""; };
    const std::string mode = Text(1), name = Text(2);
    const bool known = _stricmp(mode.c_str(), "ruin") == 0 || _stricmp(mode.c_str(), "infestation") == 0 ||
                       _stricmp(mode.c_str(), "mission") == 0;  // (mission: a custom mission's level, with a starter mission)
    // --dock: the editor docks this game in its Game panel.
    std::wstring arguments = L"--dock";
    if (known) arguments += L" --new-level " + Wide(mode);
    // The Create level page chose everything: the editor makes the level with no dialog (see its App.xaml.cs).
    const bool chosen = known && !name.empty();
    if (chosen) {
        const int size = given >= 5 ? static_cast<int>(lua_tonumber(L, 5)) : 255;
        arguments += L" --name " + Quoted(name) + L" --display " + Quoted(Text(3)) +
                     L" --ground " + (Text(4) == "none" ? L"none" : L"new") + L" --size " + std::to_wstring(size) +
                     L" --textures " + Quoted(Text(6)) + L" --sky " + Quoted(Text(7));
        if (given >= 8 && lua_toboolean(L, 8)) arguments += L" --replace";
    }
    if (!g_editorReady) g_editorReady = CreateEventW(nullptr, TRUE, FALSE, L"Local\\RFAModEditorReady");
    if (g_editorReady) ResetEvent(g_editorReady);
    if (g_editorStarted) CloseHandle(g_editorStarted);
    g_editorStarted = nullptr;
    const bool started = SendToOpenEditor(arguments, &g_editorStarted) || StartEditor(arguments, true, &g_editorStarted);
    if (started && chosen) rfa::Log("Level editor started from the main menu to make %s, a new %s level", name.c_str(), mode.c_str());
    else if (started) rfa::Log(known ? "Level editor started from the main menu, for a new %s level" : "Level editor started from the main menu%s",
                               known ? mode.c_str() : "");
    lua_pushboolean(L, started);
    return 1;
}

// ---- Level editor > Create level, the menu's own page ------------------------------------------------------------

// A file name New level takes: lower case letters, digits and _, 2 to 31, a letter first (as the editor checks).
bool GoodLevelName(const std::string& name) {
    if (name.size() < 2 || name.size() > 31 || name[0] < 'a' || name[0] > 'z') return false;
    for (char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

// "ok", "bad" (not a file name New level takes), "game" (one of the game's own levels) or "taken" (a level the editor
// made already: it can be made again, new).
const char* LevelNameCheck(const std::string& name) {
    if (!GoodLevelName(name)) return "bad";
    std::wstring gameDir = rfa::game::InstalledExePath();
    gameDir.resize(gameDir.find_last_of(L'\\'));
    const std::wstring archive = L"\\build\\pc\\cache\\" + std::wstring(name.begin(), name.end()) + L".vpp_pc";
    if (GetFileAttributesW((rfa::RootDir() + L"\\overrides" + archive).c_str()) != INVALID_FILE_ATTRIBUTES) return "taken";
    {
        SharedFiles shared;  // (a level in user_maps\ has it)
        if (g_newFiles.count("build\\pc\\cache\\" + Lower(name) + ".vpp_pc")) return "taken";
    }
    if (GetFileAttributesW((gameDir + archive).c_str()) != INVALID_FILE_ATTRIBUTES) return "game";
    return "ok";
}

// Lua: rfa_new_level_check(name) -> "ok", "bad", "game" or "taken" (see LevelNameCheck)
int __cdecl LuaNewLevelCheck(lua_State* L) {
    const char* name = rfa::game::lua_tolstring(L, 1, nullptr);
    rfa::game::lua_pushstring(L, LevelNameCheck(name ? name : ""));
    return 1;
}

// Lua: rfa_new_level_suggest(mode) -> a free file name for a new level of the mode: custom_ruin_01, custom_ruin_02...
int __cdecl LuaNewLevelSuggest(lua_State* L) {
    const char* mode = rfa::game::lua_tolstring(L, 1, nullptr);
    const std::string stem = (mode && _stricmp(mode, "infestation") == 0) ? "custom_infestation_"
                           : (mode && _stricmp(mode, "mission") == 0) ? "custom_mission_" : "custom_ruin_";
    std::string name = stem + "01";
    for (int n = 1; n < 100; ++n) {
        char number[4];
        sprintf_s(number, "%02d", n);
        if (strcmp(LevelNameCheck(stem + number), "ok") == 0) {
            name = stem + number;
            break;
        }
    }
    rfa::game::lua_pushstring(L, name.c_str());
    return 1;
}

// What the page offers for ground textures and sky: editor\new_level_choices.txt, which the editor writes each time it
// has read the game's files (texture=<level> and sky=<sky> lines). Read again each time the page asks how many.
std::vector<std::string> g_choiceTextures, g_choiceSkies;

void ReadNewLevelChoices() {
    g_choiceTextures.clear();
    g_choiceSkies.clear();
    const std::wstring path = rfa::RootDir() + L"\\editor\\new_level_choices.txt";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    std::string text(GetFileSize(file, nullptr), '\0');
    DWORD read = 0;
    const bool ok = !text.empty() && ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok) return;
    text.resize(read);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.rfind("texture=", 0) == 0 && line.size() > 8) g_choiceTextures.push_back(line.substr(8));
        else if (line.rfind("sky=", 0) == 0 && line.size() > 4) g_choiceSkies.push_back(line.substr(4));
    }
}

// Lua: rfa_new_level_choices(kind) -> how many there are of "texture" or "sky" (0: the editor hasn't listed them yet)
int __cdecl LuaNewLevelChoices(lua_State* L) {
    const char* kind = rfa::game::lua_tolstring(L, 1, nullptr);
    ReadNewLevelChoices();
    const auto& list = (kind && strcmp(kind, "sky") == 0) ? g_choiceSkies : g_choiceTextures;
    rfa::game::lua_pushnumber(L, static_cast<double>(list.size()));
    return 1;
}

// Lua: rfa_new_level_choice(kind, n) -> the n'th (from 1) of rfa_new_level_choices' list, or nil
int __cdecl LuaNewLevelChoice(lua_State* L) {
    const char* kind = rfa::game::lua_tolstring(L, 1, nullptr);
    const int n = static_cast<int>(rfa::game::lua_tonumber(L, 2));
    const auto& list = (kind && strcmp(kind, "sky") == 0) ? g_choiceSkies : g_choiceTextures;
    if (n >= 1 && n <= static_cast<int>(list.size())) rfa::game::lua_pushstring(L, list[n - 1].c_str());
    else rfa::game::lua_pushnil(L);
    return 1;
}

// Lua: rfa_text_begin(text, kind) -> true if typing has begun: the keyboard types into `text` ("file": a file name,
// lower case letters, digits and _, up to 31; anything else: a name, up to 40) until Enter or Esc (see menus.cpp).
int __cdecl LuaTextBegin(lua_State* L) {
    const char* text = rfa::game::lua_tolstring(L, 1, nullptr);
    const char* kind = rfa::game::lua_tolstring(L, 2, nullptr);
    const bool file = kind && strcmp(kind, "file") == 0;
    rfa::game::lua_pushboolean(L, BeginTyping(text ? text : "", file, file ? 31 : 40));
    return 1;
}

// Lua: rfa_text_state() -> what is typed, and -1 (not typing), 0 (typing), 1 (Enter: kept) or 2 (Esc: put back)
int __cdecl LuaTextState(lua_State* L) {
    std::string text;
    const int state = TypingState(&text);
    rfa::game::lua_pushstring(L, text.c_str());
    rfa::game::lua_pushnumber(L, state);
    return 2;
}

// Lua: rfa_text_end() -> the keyboard is the game's again
int __cdecl LuaTextEnd(lua_State*) {
    EndTyping();
    return 0;
}

// The Ruin levels made with New level: rows of our wrecking_crew_maps.xtbl (the editor writes it to
// table.vpp_pc's folder in overrides\, or misc.vpp_pc's: every table is in both) with no game archive.
std::vector<std::string> CustomRuinLevels() {
    std::vector<std::string> levels;
    std::wstring gameDir = rfa::game::InstalledExePath();
    gameDir.resize(gameDir.find_last_of(L'\\'));
    for (const wchar_t* archive : {L"table.vpp_pc", L"misc.vpp_pc"}) {
        const std::wstring path = rfa::RootDir() + L"\\overrides\\build\\pc\\cache\\" + archive + L"\\wrecking_crew_maps.xtbl";
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) continue;
        std::string text(GetFileSize(file, nullptr), '\0');
        DWORD read = 0;
        const bool ok = !text.empty() && ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
        CloseHandle(file);
        if (!ok) continue;
        text.resize(read);
        for (size_t row = text.find("<wc_map_list>"); row != std::string::npos; row = text.find("<wc_map_list>", row + 1)) {
            const size_t end = text.find("</wc_map_list>", row);
            const size_t open = text.find("<file_name>", row);
            if (end == std::string::npos || open == std::string::npos || open > end) continue;
            const size_t start = open + 11, close = text.find("</file_name>", start);
            if (close == std::string::npos || close > end) continue;
            std::string name = text.substr(start, close - start);
            name.erase(0, name.find_first_not_of(" \t\r\n"));
            name.erase(name.find_last_not_of(" \t\r\n") + 1);
            if (name.empty() || name.find_first_of("\\/:*?\"<>| ") != std::string::npos) continue;
            const std::wstring wide(name.begin(), name.end());
            if (GetFileAttributesW((gameDir + L"\\build\\pc\\cache\\" + wide + L".vpp_pc").c_str()) != INVALID_FILE_ATTRIBUTES) continue;
            if (std::find(levels.begin(), levels.end(), name) == levels.end()) levels.push_back(name);
        }
        break;  // the first copy found is the one the game reads
    }
    return levels;
}

// Lua: rfa_custom_levels() -> the names, as separate values ({rfa_custom_levels()} makes a list)
int __cdecl LuaCustomLevels(lua_State* L) {
    const std::vector<std::string> levels = CustomRuinLevels();
    for (const std::string& level : levels) rfa::game::lua_pushstring(L, level.c_str());
    return static_cast<int>(levels.size());
}

HANDLE g_deleting = nullptr;  // the editor deleting a level, while it runs
std::string g_deletingName;

// Lua: rfa_delete_custom_level(name) -> true if the editor was started to delete it
int __cdecl LuaDeleteCustomLevel(lua_State* L) {
    const char* name = rfa::game::lua_tolstring(L, 1, nullptr);
    bool started = false;
    if (g_deleting) rfa::Log("Delete custom level: already deleting %s", g_deletingName.c_str());
    else if (name) {
        const std::vector<std::string> levels = CustomRuinLevels();
        if (std::find(levels.begin(), levels.end(), std::string(name)) == levels.end())
            rfa::Log("Delete custom level: %s isn't a level made with the editor", name);
        else if ((started = StartEditor(L"--delete-level " + std::wstring(name, name + strlen(name)), false, &g_deleting))) {
            g_deletingName = name;
            rfa::Log("Delete custom level: the editor is deleting %s (what it does goes to logs\\editor.log)", name);
        }
    }
    rfa::game::lua_pushboolean(L, started);
    return 1;
}

// Lua: rfa_delete_custom_level_done() -> nil while the editor is deleting, else its exit code (0: deleted)
int __cdecl LuaDeleteCustomLevelDone(lua_State* L) {
    if (g_deleting && WaitForSingleObject(g_deleting, 0) == WAIT_TIMEOUT) {
        rfa::game::lua_pushnil(L);
        return 1;
    }
    DWORD code = 0;
    if (g_deleting) {
        GetExitCodeProcess(g_deleting, &code);
        CloseHandle(g_deleting);
        g_deleting = nullptr;
        rfa::Log(code == 0 ? "Delete custom level: %s deleted; the game reads its map list at start-up, so restart it"
                           : "Delete custom level: %s wasn't deleted (editor exit code %lu)", g_deletingName.c_str(), code);
    }
    rfa::game::lua_pushnumber(L, static_cast<double>(code));
    return 1;
}

// Runs instead of the game's function that registers its C functions with the menu Lua state:
// lets it do that, then adds ours, then each mod's: a mod that exports
//     extern "C" __declspec(dllexport) void __cdecl RFAMod_RegisterLua(rfa::game::lua_State* L);
// adds its own functions there (rfa::game::lua_register), for its interface scripts to call.
void __cdecl RegisterLuaFunctions(lua_State* L) {
    using namespace rfa::game;
    g_registerGameFunctions(L);
    lua_register(L, "rfa_get_setting", LuaGetSetting);
    lua_register(L, "rfa_set_setting", LuaSetSetting);
    lua_register(L, "rfa_log", LuaLog);
    lua_register(L, "rfa_open_level_editor", LuaOpenLevelEditor);
    lua_register(L, "rfa_custom_levels", LuaCustomLevels);
    lua_register(L, "rfa_delete_custom_level", LuaDeleteCustomLevel);
    lua_register(L, "rfa_delete_custom_level_done", LuaDeleteCustomLevelDone);
    lua_register(L, "rfa_guerrilla_world_built", LuaGuerrillaWorldBuilt);
    lua_register(L, "rfa_open_guerrilla_builder", LuaOpenGuerrillaBuilder);
    lua_register(L, "rfa_console_command", LuaConsoleCommand);
    lua_register(L, "rfa_custom_missions_start", LuaCustomMissionsStart);
    lua_register(L, "rfa_custom_missions_active", LuaCustomMissionsActive);
    lua_register(L, "rfa_custom_missions_count", LuaCustomMissionsCount);
    lua_register(L, "rfa_custom_missions_get", LuaCustomMissionsGet);
    lua_register(L, "rfa_custom_missions_choose", LuaCustomMissionsChoose);
    lua_register(L, "rfa_custom_mission_won", LuaCustomMissionWon);
    lua_register(L, "rfa_custom_sector_next", LuaCustomSectorNext);
    lua_register(L, "rfa_custom_screen_closed", LuaCustomScreenClosed);
    lua_register(L, "rfa_custom_missions_leave", LuaCustomMissionsLeave);
    lua_register(L, "rfa_custom_missions_accept", LuaCustomMissionsAccept);
    g_uiLua = L;
    lua_register(L, "rfa_level_editor_ready", LuaLevelEditorReady);
    lua_register(L, "rfa_load_ui_pack", LuaLoadUiPack);
    lua_register(L, "rfa_processing_popup", LuaProcessingPopup);
    lua_register(L, "rfa_failed_level", LuaFailedLevel);
    lua_register(L, "rfa_new_level_check", LuaNewLevelCheck);
    lua_register(L, "rfa_new_level_suggest", LuaNewLevelSuggest);
    lua_register(L, "rfa_new_level_choices", LuaNewLevelChoices);
    lua_register(L, "rfa_new_level_choice", LuaNewLevelChoice);
    lua_register(L, "rfa_text_begin", LuaTextBegin);
    lua_register(L, "rfa_text_state", LuaTextState);
    lua_register(L, "rfa_text_end", LuaTextEnd);
    lua_register(L, "rfa_infestation_level_stats", LuaInfestationLevelStats);
    lua_register(L, "rfa_is_extermination_level", LuaIsExterminationLevel);
    lua_register(L, "rfa_level_icon", LuaLevelIcon);
    lua_register(L, "rfa_extermination_won", LuaExterminationWon);
    lua_register(L, "rfa_extermination_hive_target", LuaExterminationHiveTarget);
    lua_register(L, "rfa_extermination_hives_destroyed", LuaExterminationHivesDestroyed);
    lua_register(L, "rfa_extermination_reset", LuaExterminationReset);
    lua_register(L, "rfa_extermination_wave_count", LuaExterminationWaveCount);
    lua_register(L, "rfa_infestation_enemy_set", LuaInfestationEnemySet);
    lua_register(L, "rfa_ruin_variant", LuaRuinVariant);
    lua_register(L, "rfa_ruin_variant_best", LuaRuinVariantBest);
    rfa::Log("Added rfa_get_setting, rfa_set_setting, rfa_log and the level editor's functions to the game's menu Lua");
    WatchLuaErrors();
    rfa::Log("Lua script errors go to this log (\"Lua error: ...\")");
    using RegisterLuaFn = void(__cdecl*)(lua_State*);
    for (HMODULE mod : g_mods)
        if (auto registerLua = reinterpret_cast<RegisterLuaFn>(GetProcAddress(mod, "RFAMod_RegisterLua"))) {
            registerLua(L);
            wchar_t file[MAX_PATH];
            GetModuleFileNameW(mod, file, MAX_PATH);
            rfa::Log("%ls added its functions to the game's menu Lua", wcsrchr(file, L'\\') ? wcsrchr(file, L'\\') + 1 : file);
        }
}

// Looks through overrides\ and edits\ again for files added since the game started (the editor asks
// for this before it has the game load a level again or reload a table, so a zone or table saved
// for the first time while the game runs is used at once). How many new files it saw. A file
// already known is read from the disk each time the game opens it, so a changed one needs no rescan.
bool g_overridesOn = false;
extern "C" __declspec(dllexport) int __cdecl RFALoader_RescanOverrides() {
    if (!g_overridesOn) return 0;
    AcquireSRWLockExclusive(&g_filesLock);
    const size_t before = g_seenFiles.size();
    FindMountOverrides(rfa::RootDir() + L"\\user_maps\\.mount\\overrides", L"");  // (the levels' menus: before overrides\, which they include)
    FindOverrides(rfa::RootDir() + L"\\overrides", L"");
    FindEdits(rfa::RootDir() + L"\\edits", L"");
    const int levels = FindUserMaps(false) + FindLevelReplacements(false);
    const int added = static_cast<int>(g_seenFiles.size() - before) + levels;
    ReleaseSRWLockExclusive(&g_filesLock);
    if (added) rfa::Log("Overrides looked through again: %d new file(s)", added);
    return added;
}

void InstallOverrides() {
    using namespace rfa::game;
    // "ScriptOverrides" is the setting's old name, from when only Lua scripts could be overridden.
    if (!rfa::IniInt(L"Loader", L"Overrides", rfa::IniInt(L"Loader", L"ScriptOverrides", 1))) {
        rfa::Log("Overrides: off ([Loader] Overrides=0)");
        return;
    }
    g_overridesOn = true;
    FindMountOverrides(rfa::RootDir() + L"\\user_maps\\.mount\\overrides", L"");  // (the levels' menus: before overrides\, which they include)
    FindOverrides(rfa::RootDir() + L"\\overrides", L"");
    FindEdits(rfa::RootDir() + L"\\edits", L"");  // changes to the archives the mod adds (the Guerrilla world's)
    FindUserMaps(true);  // custom levels in user_maps\ (after overrides\: a level there wins over a new file of its name)
    FindLevelReplacements(true);  // and their own copies of game files, used while each is loaded
    g_logLookups = rfa::ReadLogSwitch(L"Loader", L"LogLookups");
    if (g_logLookups) {
        rfa::Log("Logging lookups of level files ([Loader] LogLookups=1)");
        g_beginRuinMatch = reinterpret_cast<BeginRuinMatchFn>(
            rfa::HookFunction(kBeginRuinMatch, kBeginRuinMatchPrologue, reinterpret_cast<void*>(&BeginRuinMatchHook)));
        if (!g_beginRuinMatch) rfa::Log("Could not hook the Ruin match start; its map list won't be logged");
    }
    g_loadBuffer = reinterpret_cast<LoadBufferFn>(
        rfa::HookFunction(kLuaLoadBuffer, kLuaLoadBufferPrologue, reinterpret_cast<void*>(&LoadBufferHook)));
    g_findFile = reinterpret_cast<FindFileFn>(
        rfa::HookFunction(kFindFile, kFindFilePrologue, reinterpret_cast<void*>(&FindFileHook)));
    if (!rfa::IniInt(L"Loader", L"StartTables", 1)) {
        rfa::Log("Tables read as the game starts keep the game's copies ([Loader] StartTables=0): custom Infestation levels won't show");
    } else if (memcmp(reinterpret_cast<const void*>(kTableCacheAdd), kTableCacheAddBytes, sizeof(kTableCacheAddBytes)) != 0) {
        rfa::Log("The game's table cache isn't as expected; custom Infestation levels won't show");
    } else {
        g_tableCacheAdd = reinterpret_cast<TableCacheAddFn>(
            rfa::HookFunction(kTableCacheAdd, kTableCacheAddPrologue, reinterpret_cast<void*>(&TableCacheAddHook)));
        if (!g_tableCacheAdd) rfa::Log("Could not hook the game's table cache; custom Infestation levels won't show");
    }
    if (rfa::ReplaceFunction(kReadRuinMaps, reinterpret_cast<const void*>(&ReadRuinMaps)))
        rfa::Log("Ruin takes up to %d maps from wrecking_crew_maps.xtbl, each started by its file_name", kRuinMostMaps);
    else
        rfa::Log("Could not replace the Ruin map reader; Ruin keeps its five maps, started by their place in its table");
    const auto newFiles = std::count_if(g_newFiles.begin(), g_newFiles.end(),
                                        [](const auto& file) { return file.first.find('\\') != std::string::npos; });
    rfa::Log("Overrides: %u in overrides\\, and %u new files; Lua scripts %s, other files %s",
             static_cast<unsigned>(g_overrideCount), static_cast<unsigned>(newFiles),
             g_loadBuffer ? "on" : "FAILED", g_findFile ? "on" : "FAILED");
}

void InstallLuaFunctions() {
    using namespace rfa::game;
    g_registerGameFunctions = reinterpret_cast<RegisterFn>(rfa::HookFunction(
        kRegisterGameLuaFunctions, kRegisterGameLuaFunctionsPrologue, reinterpret_cast<void*>(&RegisterLuaFunctions)));
    if (!g_registerGameFunctions) rfa::Log("Could not hook the game's Lua registration; rfa_* functions are off");
}

// Mods that were DLLs of their own and are now parts of another. An update copied over an older
// install leaves their old DLLs in mods\; while the DLL that holds them now is there too, the old
// ones are skipped, so their hooks don't go in twice.
struct MergedMod {
    const wchar_t* oldDll;
    const wchar_t* nowIn;
};
constexpr MergedMod kMergedMods[] = {
    {L"borderless.dll", L"rfa_qol.dll"},
    {L"console.dll", L"rfa_qol.dll"},
    {L"fov.dll", L"rfa_qol.dll"},
    {L"video_settings.dll", L"rfa_qol.dll"},
};

// The DLL among `files` that now holds the mod `file` was, or nullptr.
const wchar_t* MergedInto(const std::wstring& file, const std::vector<std::wstring>& files) {
    for (const auto& merged : kMergedMods) {
        if (_wcsicmp(file.c_str(), merged.oldDll) != 0) continue;
        for (const auto& other : files)
            if (_wcsicmp(other.c_str(), merged.nowIn) == 0) return merged.nowIn;
    }
    return nullptr;
}

}  // namespace

// Called by the launcher on a remote thread while the game's main thread is parked.
// Returns the number of mods loaded.
extern "C" DWORD WINAPI RFALoader_Init(LPVOID) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    rfa::Log("Loader running in %ls (pid %lu)", exe, GetCurrentProcessId());
    rfa::Log("Game build: %s", rfa::game::BuildDescription());
    if (rfa::ReadLogSwitch(L"Loader"))
        rfa::Log("[Loader] Log=1: the loader also logs each file it adds, replaces or is asked for (\"[loader:log]\" lines)");
    InstallInstalledExePath();
    InstallCrashReporter();
    InstallLogAtExit();
    if (rfa::game::IsSupportedBuild()) {
        InstallOverrides();
        InstallRuinQuit();
        InstallCustomMissions();
        InstallLuaFunctions();
        InstallProcessingHold();
        InstallLoadFailure();
        InstallMenus(&g_mods);
        InstallMenuMusic();
        FindUiPack();
    }

    const std::wstring dir = rfa::RootDir() + L"\\mods\\";
    std::vector<std::wstring> files;
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW((dir + L"*.dll").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.push_back(fd.cFileName);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    std::sort(files.begin(), files.end());

    DWORD loaded = 0;
    for (const auto& file : files) {
        const std::wstring name = file.substr(0, file.size() - 4);
        if (const wchar_t* nowIn = MergedInto(file, files)) {
            rfa::Log("Skipping %ls: an old copy of a mod that is now part of %ls (you can delete it)",
                     file.c_str(), nowIn);
            continue;
        }
        if (!rfa::IniInt(L"Mods", name.c_str(), 1)) {
            rfa::Log("Skipping %ls (disabled in [Mods])", file.c_str());
            continue;
        }
        HMODULE mod = LoadLibraryW((dir + file).c_str());
        if (!mod) {
            rfa::Log("FAILED to load %ls (error %lu)", file.c_str(), GetLastError());
            continue;
        }
        auto init = reinterpret_cast<void(__cdecl*)()>(GetProcAddress(mod, "RFAMod_Init"));
        if (init && !CallModInit(init)) {
            rfa::Log("%ls crashed in RFAMod_Init", file.c_str());
            continue;
        }
        rfa::Log("Loaded %ls", file.c_str());
        g_mods.push_back(mod);
        ++loaded;
    }
    return loaded;
}

// A line for logs\rfa_mods.log from any module (rfa_mod.h's rfa::Log): queued for the log's writer, or
// written at once after a crash (see "The log, written off the game's threads").
extern "C" __declspec(dllexport) void __cdecl RFALoader_Log(const char* line, unsigned length) {
    InitOnceExecuteOnce(&g_logOnce, StartLog, nullptr, nullptr);
    if (g_logExiting) {  // the game is exiting: at once, without the locks (see WriteLogAsGameExits)
        WriteLogText(std::string(line, length));
        return;
    }
    if (g_logDirect) {
        EnterCriticalSection(&g_logWriteLock);
        FlushLogQueue();
        WriteLogText(std::string(line, length));
        LeaveCriticalSection(&g_logWriteLock);
        return;
    }
    EnterCriticalSection(&g_logQueueLock);
    g_logQueue.append(line, length);
    LeaveCriticalSection(&g_logQueueLock);
}

// Exported so menus.cpp can draw the Extermination HUD counter.
extern "C" __declspec(dllexport) int __cdecl RFALoader_ExterminationHiveTarget() {
    return infestation_extermination::HiveTarget();
}

extern "C" __declspec(dllexport) int __cdecl RFALoader_ExterminationHivesDestroyed() {
    return infestation_extermination::DestroyedCount();
}

extern "C" __declspec(dllexport) int __cdecl RFALoader_IsExterminationLevel() {
    return infestation_extermination::IsExterminationLevel(infestation_waves::CurrentLevel()) ? 1 : 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(instance);
    if (reason == DLL_PROCESS_DETACH && reserved) WriteLogAtExit();  // the process is ending
    return TRUE;
}
