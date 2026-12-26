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
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <cwctype>
#include <vector>
#include <array>
#include <cmath>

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
        const bool inModule = GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                                 static_cast<LPCSTR>(rec->ExceptionAddress), &module) != FALSE;
        // (a fault outside every module, a jump into data or the stack, is reported in full too, with the return
        // addresses on the stack: its call chain can't be walked from where it is)
        if (!inModule || module == GetModuleHandleW(nullptr)) {
            if (rec->NumberParameters >= 2)
                rfa::Log("  while %s address %08lX", rec->ExceptionInformation[0] == 8 ? "executing"
                                                     : rec->ExceptionInformation[0] == 1 ? "writing" : "reading",
                         static_cast<DWORD>(rec->ExceptionInformation[1]));
            const CONTEXT* ctx = exception->ContextRecord;
            rfa::Log("  EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX", ctx->Eax,
                     ctx->Ebx, ctx->Ecx, ctx->Edx, ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);
            LogFrames(ctx);
            if (!inModule) {
                MEMORY_BASIC_INFORMATION mbi;
                if (VirtualQuery(reinterpret_cast<void*>(ctx->Esp), &mbi, sizeof(mbi))) {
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
            }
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

namespace anarchy { void FlagItemsGone(); }  // (below: Capture the Flag's banners)

void __cdecl QuitToMainMenu() {
    // (Capture the Flag's banners and their containers let go before the level goes: quitting a match from its pause
    // menu passed by the match's end, where they were let go, and the next load stopped on rfg_memmgr's
    // "enable_tiny_space when there is already memory allocated", 2026-12-24)
    anarchy::FlagItemsGone();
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
namespace anarchy { namespace camos { void Step(); } }
void __cdecl MissionUpdateHook() {
    anarchy::camos::Step();  // (camos game wide: each gun the player holds his camo, in every mode; Anarchy's own frame too)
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

// The "dynamic mission mempool" (0x26B05F4): made once at start-up, 71 MB from the heap (0xA47729 pushes the size
// for its memory, _aligned_malloc through 0xA44A40; 0xA4777B pushes the same size for the pool). A level's people,
// vehicles and the rest stream into it; Infestation with the cultists chosen (their characters added to the level's
// spawn resources) ran out on mp_inf04 ("Failed aligned alloc of 4932528 bytes in dynamic mission mempool cpu pool",
// 2026-12-22 and 2026-12-24). 96 MB gives both sets room; the heap has it (the process is large-address-aware).
constexpr DWORD kMissionPoolSizeAt[] = {0xA4772A, 0xA4777C};
constexpr DWORD kGameMissionPool = 0x4700000, kMissionPool = 0x6000000;
void InstallMissionPoolSize() {
    for (DWORD at : kMissionPoolSizeAt) {
        if (rfa::CodeValue(at) != kGameMissionPool) {
            rfa::Log("Mission pool: the game's start-up isn't as expected (0x%08lX at 0x%08lX); it keeps its own size",
                     rfa::CodeValue(at), at);
            return;
        }
    }
    bool done = true;
    for (DWORD at : kMissionPoolSizeAt)
        done = rfa::PatchCode(reinterpret_cast<void*>(at), &kMissionPool, sizeof(kMissionPool)) && done;
    if (done)
        rfa::Log("Mission pool: %lu MB (the game's %lu MB), for the levels' people, vehicles and Infestation's enemy sets",
                 kMissionPool >> 20, kGameMissionPool >> 20);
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

namespace anarchy {
void Step();  // (defined after infestation_extermination)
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

enum { Aliens = 1, Cultists = 2, Mixed = 3 };  // (Mixed: each troop's squads half aliens, half cultists, in turn)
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

// The cultists' AI properties in Infestation: the squads' own (squads.xtbl's ai_prop_override, at +8; Default's when
// none) left them reloading again and again in the waves (2026-12-24; Anarchy's bots had the same, dep137: Guerrilla's
// gear mod changes the clips, and an NPC whose clip never fills keeps reloading). While cultists are chosen, each
// cultist squad the waves use takes "Grunt" (ai_properties.xtbl, found by name as squads.xtbl's reading finds it,
// 0x427B30): Unlimited Clip Size, React on First LOS, Go To Disturbance, as the bots have. Given back with aliens.
auto const AiPropertyByName = reinterpret_cast<const void*(__cdecl*)(const char* name)>(0x427B30);
std::map<DWORD, const void*> g_ownAi;  // cultist squad record -> its own AI properties
void CultistAi(bool cultists) {
    if (cultists) {
        static const void* grunt = nullptr;
        if (!grunt) grunt = AiPropertyByName("Grunt");
        if (!grunt) return;
        std::set<DWORD> squads = {Squad(kOtherSquad)};
        for (const Swap& swap : kSwaps) squads.insert(Squad(swap.squad));
        for (DWORD squad : squads) {
            if (!squad) continue;
            const void*& ai = *reinterpret_cast<const void**>(squad + 8);
            if (ai == grunt) continue;
            if (!g_ownAi.count(squad)) g_ownAi[squad] = ai;
            ai = grunt;
            rfa::Log("Enemy set: the cultists' squad at %08lX never reloads (Unlimited Clip Size)", squad);
        }
    } else if (!g_ownAi.empty()) {
        for (const auto& own : g_ownAi) *reinterpret_cast<const void**>(own.first + 8) = own.second;
        g_ownAi.clear();
        rfa::Log("Enemy set: the cultists' squads have their own AI properties again");
    }
}

// The troops' squads as the set chosen says (every Infestation frame, on the host): the troop's own (aliens), all its
// cultist counterpart, or (mixed) every other squad its counterpart (a troop of one squad: every other troop cultist).
// What was last written is kept: squads that differ from it are a new record (the mode started again), its own.
std::map<std::string, std::vector<DWORD>> g_written;  // troop name -> its squads as last written
void Step() {
    if (g_set == Aliens && g_own.empty()) return;  // (never swapped: nothing to give back)
    if (!CodeOk()) return;
    CultistAi(g_set != Aliens);
    int guard = 0, index = 0;
    for (BYTE* troop = FirstTroop(kTroops, 0); troop && guard < 256; troop = NextTroop(kTroops, troop), ++guard, ++index) {
        DWORD* squads = *reinterpret_cast<DWORD**>(troop + 0x24);
        const int count = *reinterpret_cast<const int*>(troop + 0x2C);
        if (!squads || count < 1 || count > 64) continue;
        char name[0x21];
        memcpy(name, troop + 4, 0x20);
        name[0x20] = '\0';
        const DWORD cultist = CultistFor(name);
        if (!cultist) continue;
        std::vector<DWORD>& own = g_own[name];
        std::vector<DWORD>& written = g_written[name];
        const std::vector<DWORD> now(squads, squads + count);
        if (now != written || static_cast<int>(own.size()) != count) own = now;  // (the troop's own: a new record)
        std::vector<DWORD> want = own;
        for (int i = 0; i < count; ++i) {
            if (g_set == Cultists) want[i] = cultist;
            else if (g_set == Mixed && (count > 1 ? (i % 2 == 1) : (index % 2 == 1))) want[i] = cultist;
        }
        if (want != now) std::copy(want.begin(), want.end(), squads);
        written = want;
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
    const bool want = g_set != Aliens;  // (cultists or mixed)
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

const char* SetName(int set) { return set == Cultists ? "cultists" : set == Mixed ? "mixed" : "aliens"; }
void Set(int set, bool keep = true) {
    set = set == Cultists || set == Mixed ? set : Aliens;
    if (set == g_set) return;
    g_set = set;
    if (keep) WritePrivateProfileStringW(L"Infestation", L"EnemySet", std::to_wstring(set).c_str(), rfa::IniPath().c_str());
    rfa::Log("Enemy set: %s%s", SetName(set), keep ? "" : " (the host's)");
}

void Install() {
    const int set = rfa::IniInt(L"Infestation", L"EnemySet", Aliens);
    g_set = set == Cultists || set == Mixed ? set : Aliens;
    if (g_set != Aliens) rfa::Log("Enemy set: %s (rfa_mods.ini)", SetName(g_set));
}

}  // namespace infestation_enemies

// rfa_infestation_enemy_set([n]) -> the lobby's enemy set (1 aliens, 2 cultists, 3 mixed); with n, sets it (and keeps
// it). Also makes sure the Infestation levels' spawn resources can spawn cultists (the lobby calls it before a level
// loads). Online (a Steam lobby) the host's choice reaches the others: the host puts it in the lobby's data
// ("rfa_enemies"), a joiner takes it from there each time (not kept as his own), so his game loads the cultists' too.
namespace anarchy { bool SteamLobby(); bool Host(); void PutLobbyData(const char* key, const std::string& value); bool LobbyData(const char* key, std::string& value); }
int __cdecl LuaInfestationEnemySet(lua_State* L) {
    if (anarchy::SteamLobby() && !anarchy::Host()) {
        std::string value;
        if (anarchy::LobbyData("rfa_enemies", value)) infestation_enemies::Set(atoi(value.c_str()), false);
    } else if (rfa::game::lua_gettop(L) >= 1) {
        infestation_enemies::Set(static_cast<int>(rfa::game::lua_tonumber(L, 1)));
    }
    if (anarchy::SteamLobby() && anarchy::Host()) {
        static std::string put;
        static DWORD putAt = 0;
        const std::string value = std::to_string(infestation_enemies::g_set);
        if (value != put || GetTickCount() - putAt > 3000) put = value, putAt = GetTickCount(), anarchy::PutLobbyData("rfa_enemies", value);
    }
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
    anarchy::Step();  // (Anarchy: no waves, bots, kills and limits; on every machine: a client's reads the host's)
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

// ---- Anarchy (free-for-all against bots; offline first) ----------------------------------------------------------
//
// RFA has one multiplayer mode, Infestation; Anarchy is played inside it. The main menu's Multiplayer > Anarchy turns it
// on (rfa_anarchy(1); Infestation's own entries turn it off) and opens the offline lobby, whose host list then shows
// Anarchy's settings (time and kill limits, rfa_anarchy_settings). In the match (host only, every Infestation frame):
//   - No waves: endless spawning [0x26A84B3] and paused spawning [0x26A84BC] on through the ready, countdown and wave
//     states (0-2), so the wave starts with no wave and no group ([0x26A84B4]/[0x26A84B8] 0): no enemies, no objective,
//     and the wave (state 2) lasts; a dead player respawns (seen live 2026-12-22, mp_inf08).
//   - Bots: squads of the multiplayer characters (mp_infestation_base has all four) made as the console's
//     drop_hostile_squad makes them (0x507740): a spawn record (0x507950 starts it; +0 position, +0x10 orientation,
//     +0x34 squad, +0x98 order 4 hunting +0xAC (a handle) at +0xA0, +0x9C the team: the squad's +0xC), made by 0x5080A0. The
//     squads are the loader's own records, copies of Grunt_Quill's (0x50 bytes: +4 value, +0xC team (human_team_names' order: 1 the Legion), +0x10 member list
//     {data, capacity, count} pointing at +0x1C, ten member pointers there; a member {character, squad_loadout index,
//     variant}). Seen live: Grunt_Quill made of ch_mar_ass_specops_mp with the Marauder Shotgun came hostile, hunted and
//     died. They come at the level's multiplayer respawn points (world type list 8), away from the player.
//   - Deaths: the mode's object-died slot (Infestation's table 0x26A83B8 +0x3C = [0x26A83F4], 0xA30CA0; called by
//     0xA02AC0 after the game's own scoring 0xA244A0) is ours while Anarchy plays: event[0] the killed object, event[1]
//     the killer; 0x476ED0 / 0x476F20 (stdcall: ret 4) give an object back if it is an NPC / a player. A bot's death counts for its killer
//     and brings it back after a while; a player's goes on to Infestation's own.
//   - Self-inflicted deaths take a kill away (RFG's MENU_ANARCHY_INFO_2).
//   - The end: the kill or time limit ends the match as a failed wave ends it ([0x26A84B0] 1, state 3), and the game goes
//     on to its scoreboard and results.
// Bots are all one side (the Legion's team, hostile to the players) for now: you against them.
namespace anarchy {

bool g_on = false;           // chosen in the menu (this run of the game)
int g_minutes = 10;          // time limit (0: none, MATCH TIMER off; on, 10 minutes, by default, 2026-12-24)
int g_killLimit = 15;        // kill limit (anyone's kills: the player's or a bot's)
const int kMaxBots = 24;
int g_botCount = 0;          // the lobby's BOTS (none unless chosen)
int g_weapon = 0;            // the lobby's WEAPON (kWeapons; 0 the level's own)
int g_pickupAmount = 2;  // (the lobby's WEAPON PICKUPS: 0 off, 1 few, 2 normal, 3 many, 4 lots; PlacePickups)
int g_botAi = 0;  // (the lobby's BOT AI: 0 the characters' own, 1 soldier, 2 tactical, 3 cultist, 4 mixed; BotAi)
int g_difficulty = 1;        // the lobby's BOT DIFFICULTY (the game's: 0 casual, 1 normal, 2 hard, 3 insane)
// The respawn time (MATCH OPTIONS, 1 to 15 s): the players' (Mp_respawn_delay_time_ms, [0x26A7E68], read by the death
// handling 0xA244A0; the game's own kept and put back) and the bots'.
int g_respawnSeconds = 5;
bool g_compass = true;  // (MATCH OPTIONS' COMPASS: the HUD's strip at the top; vdo_magoo hides it when off)
int g_mode = 0;         // (the lobby's GAME MODE: 0 Anarchy, every player for himself; 1 Team Anarchy, Red Faction against
                        // the Cultists; 2 Damage Control, the same teams holding control points)
bool Teams() { return g_mode >= 1 && g_mode <= 3; }  // (the modes with teams)
bool PointsMode() { return g_mode == 2 || g_mode == 3; }  // (the modes with points on the level: Damage Control's, Capture the Flag's bases)
int ScoreLimit() { return g_mode == 2 ? g_killLimit * 10 : g_killLimit; }  // (Damage Control: points, the KILL LIMIT x10; Capture the Flag: captures, the slider's own)
bool g_regen = true;    // (MATCH OPTIONS' HEALTH REGEN: health comes back over time, as elsewhere; off, only with a respawn)
bool g_mapVote = false;  // (MATCH OPTIONS' MAP VOTING: the lobby votes on three maps and counts down to the match)
int g_savedRespawnMs = -1;
#define kRespawnMs (static_cast<DWORD>(g_respawnSeconds) * 1000)
void RespawnTime(bool anarchy) {
    int* const delay = reinterpret_cast<int*>(0x26A7E68);
    if (anarchy) {
        if (g_savedRespawnMs < 0) g_savedRespawnMs = *delay;
        *delay = g_respawnSeconds * 1000;
    } else if (g_savedRespawnMs >= 0) {
        *delay = g_savedRespawnMs;
        g_savedRespawnMs = -1;
    }
}

bool g_active = false;       // a match is on
bool g_ended = false;
DWORD g_startTick = 0;
int g_kills = 0, g_deaths = 0, g_botKills = 0, g_suicides = 0;  // the player's (g_kills less the suicides)
int g_nextBot = 0;
const char* g_endReason = "";

// Each bot a slot (a player slot in the lobby and on the scoreboard): its object's handle (+0x68) once known, when it's
// due back, and its score.
struct Bot { DWORD handle; DWORD due; bool alive; int kills, deaths, suicides; float at[3]; void* object; };
Bot g_bots[kMaxBots] = {};
DWORD g_playerDiedAt = 0;  // when the player last died (the respawn wait, RespawnSecondsLeft)

// The lobby's WEAPON: given (give_player_item, the game's console) as the match starts and after each of the player's
// deaths. The first ten as they were (the lobby keeps the index); then the rest of the player's weapons (the camos'
// list, render_views.py's items) and the packs' (dlc02_weapon_unlocks: nano_grenade, chain_lightning_gun; dlc03's:
// plasma_thrower, laser_pistol).
// (Not here: charge_cannon, phased_plasma_machine_pistol (the SMG) and mar_shotgun are weapons.xtbl's "Entries:Cut",
// which the game never loads (seen 2026-12-24: "Unknown item type"); the Charge Cannon is phased_plasma_cannon.)
const char* const kWeapons[] = {"", "magnet_gun", "rail_driver", "nano_rifle", "plasma_thrower", "rpg_launcher", "shotgun",
                                "sledgehammer", "phased_plasma_cannon", "gravitic_imploder",
                                "phased_plasma_rifle", "standard_bullet_pistol", "enforcer", "phased_plasma_beam", "charge_placer",
                                "grenade_launcher", "unicorn_gun", "chain_lightning_gun", "nano_grenade", "laser_pistol"};
const int kWeaponCount = sizeof(kWeapons) / sizeof(kWeapons[0]);
// The weapon the player's given (kWeapons; 0 none): WEAPON's.
int GivenWeapon() { return g_weapon > 0 && g_weapon < kWeaponCount ? g_weapon : 0; }
// The lobby's WEAPON 2, 3 and 4 (kWeapons; 0 the level's own); WEAPON (1) is g_weapon. Slot s (0-3): up, right, down,
// left on the weapon wheel, as the game's weapon assign screen (ui_weapon_assign.lua) has them.
int g_slotWeapons[3] = {0, 0, 0};
int SlotWeapon(int slot) {
    const int w = slot == 0 ? g_weapon : (slot >= 1 && slot <= 3 ? g_slotWeapons[slot - 1] : 0);
    return w > 0 && w < kWeaponCount ? w : 0;
}
bool AnySlotWeapon() {
    for (int s = 0; s < 4; ++s)
        if (SlotWeapon(s)) return true;
    return false;
}

// Each slot's weapon put on the player's wheel the way the game's weapon assign screen does
// (rf4_weapon_assign_move_weapon_to_inventory_do, 0x5AA490, cdecl (player, char ids[4], from network)): an
// id is the weapon's inventory record's byte +8 (the records at [0x18F8048], [0x18F804C] of them, 0xE0 each, the
// weapon's info at +0x18; 0x734CB0 finds one by id), -1 keeps the slot. It gives each weapon into its slot (its ammo
// filled), takes out what was there, and in multiplayer keeps the slots (0xA28D30) and, on a client, asks the host (its
// message 0x71), as the screen does. A weapon with no record is given the console's way (give_player_item).
auto const AssignWheel = reinterpret_cast<void(__cdecl*)(void* player, const char* ids, int network)>(0x5AA490);
auto const WeaponInfoByName = reinterpret_cast<DWORD(__cdecl*)(const char* name)>(0x7A7DA0);
int WeaponId(const char* name) {
    const DWORD info = WeaponInfoByName(name);
    if (!info) return -1;
    const BYTE* records = *reinterpret_cast<BYTE* const*>(0x18F8048);
    const int count = *reinterpret_cast<const int*>(0x18F804C);
    if (!records || count <= 0 || count > 1024) return -1;
    for (int i = 0; i < count; ++i)
        if (*reinterpret_cast<const DWORD*>(records + i * 0xE0 + 0x18) == info) return *reinterpret_cast<const char*>(records + i * 0xE0 + 8);
    return -1;
}
void GiveLoadout();  // (below, after Player and RunCommand)
DWORD g_giveAt[2] = {};
auto const RunCommand = reinterpret_cast<int(__cdecl*)(const char* format, ...)>(0xC7BDB0);

const char* const kCharacters[] = {"ch_mar_ass_specops_mp", "ch_red_ass_winters_mp", "ch_civ_ass_snake_mp", "ch_red_ass_assault_mp"};
// squad_loadout.xtbl: Marauder Shotgun, Grenade Launcher, Marauder Shotgun, Cultist Rifle (an assault rifle, m16). Snipes
// had the Sledge Hammer (0x03) and never attacked (seen 2026-12-23).
const int kLoadouts[] = {0x10, 0x12, 0x10, 0x1B};
const char* const kSquadNames[] = {"RFA_Anarchy_Bot_1", "RFA_Anarchy_Bot_2", "RFA_Anarchy_Bot_3", "RFA_Anarchy_Bot_4"};

struct Member { DWORD character; int loadout; int variant; };
BYTE* g_squads[4] = {};
Member g_members[4];

// squad_loadout.xtbl's rows, by id (for the log)
const char* const kLoadoutNames[] = {"Phased Plasma Beam", "Phased Plasma Cannon", "Phased Plasma Rifle", "Sledge Hammer",
    "Ball Lightning Gun", "Creeper Claw", "Alien Shotgun", "Grunt Quill", "Boom Cannon", "Acid Thrower",
    "Electrical Pulse Blast", "Acid Puke", "Gambit Gun", "Bomb Lobber", "Acid Glob", "Nano Rifle", "Shotgun",
    "Gravitic Imploder", "Grenade Launcher", "RPG", "Rail Driver", "Rifle and RPG", "Exo Rapid", "Rifle",
    "Big Creeper Claw", "Plasma Rifle", "Grunt Quill", "Rifle", "Civilian Melee", "Ball Lightning", "Fast RPG"};
const int kLoadoutCount = sizeof(kLoadoutNames) / sizeof(kLoadoutNames[0]);
bool g_squadsMade = false;

// Squad definitions come from the game's own pool (squads.xtbl's, 0x50 bytes each): a squad made from one keeps it by
// index (0x50C330: (definition - the pool's array) / 0x50) and finds it again by index as its members are made
// (0x80E7E0), so a definition outside the pool comes back as an empty one (crashed 2026-12-22, dep128: a null member
// list). So ours are taken from the pool as squads.xtbl's reading takes them (0x50C4B0, thiscall on 0x12F038C) and
// started as it starts them (0x50BFA0), then filled: +0 name, +4 value, +8 AI override, +0xC team, +0x10 the member
// list {data, capacity, count}, +0x44 exo, +0x48 vehicle.
using PoolTakeFn = BYTE*(__thiscall*)(void* pool, int unused);
using DefinitionStartFn = void(__thiscall*)(BYTE* definition);
auto const PoolTake = reinterpret_cast<PoolTakeFn>(0x50C4B0);
auto const DefinitionStart = reinterpret_cast<DefinitionStartFn>(0x50BFA0);
using AiPropertyFn = const void*(__cdecl*)(const char* name);
auto const AiProperty = reinterpret_cast<AiPropertyFn>(0x427B30);
void* const kSquadPool = reinterpret_cast<void*>(0x12F038C);

using InitFn = void*(__thiscall*)(void* spawn);
using CreateFn = void*(__thiscall*)(void* spawn);
using CastFn = void*(__stdcall*)(void* object);  // (0x476ED0/0x476F20 end with ret 4: called as cdecl they left the
                                                 // stack 4 bytes off, and a bot's death crashed, dep130-dep133)
using DiedFn = void(__cdecl*)(DWORD* event);
auto const SpawnInit = reinterpret_cast<InitFn>(0x507950);
auto const SpawnCreate = reinterpret_cast<CreateFn>(0x5080A0);
auto const NpcOf = reinterpret_cast<CastFn>(0x476ED0);
auto const PlayerOf = reinterpret_cast<CastFn>(0x476F20);
DiedFn const InfestationDied = reinterpret_cast<DiedFn>(0xA30CA0);
DWORD* const kDiedSlot = reinterpret_cast<DWORD*>(0x26A83F4);

BYTE* Player() { return *reinterpret_cast<BYTE**>(0x2271490); }

bool CodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE create[] = {0x55, 0x8B, 0xEC};
        // (0x5080A0 may start with a jump: the loader's own squad diagnostics wrap it, MakeSquadHook)
        const BYTE first = *reinterpret_cast<const BYTE*>(0x5080A0);
        ok = (memcmp(reinterpret_cast<const void*>(0x5080A0), create, sizeof(create)) == 0 || first == 0xE9) &&
             memcmp(reinterpret_cast<const void*>(0x507950), create, sizeof(create)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0xA30CA0), create, sizeof(create)) == 0 ? 1 : 0;
        if (!ok) rfa::Log("Anarchy: the game's squad code isn't as expected; no bots");
    }
    return ok == 1;
}

const int kBotTeamSides[2] = {1, 3};  // (Team Anarchy's sides, as kTeamSides below)
int BotTeam(int slot);
int SideOf(int slot) {  // (the side a bot's squad is on: MakeSquads' kTeams by slot % 4)
    static const int kSides[4] = {1, 3, 4, 1};
    return kSides[((slot % 4) + 4) % 4];
}

bool MakeSquads() {
    if (g_squadsMade) return true;
    const BYTE* const base = reinterpret_cast<const BYTE*>(infestation_enemies::SquadByName("Grunt_Quill"));
    if (!base) { rfa::Log("Anarchy: squads.xtbl has no Grunt_Quill; no bots"); return false; }
    // Each bot its own side (human_team_names' 1, 3 and 4: not the players' 0, nor 2, the neutral one), all set
    // hostile to each other below (Dispositions), so the bots fight each other as well as the players.
    const int kTeams[] = {1, 3, 4, 1};
    for (int i = 0; i < 4; ++i) {
        const DWORD character = infestation_enemies::CharacterByName(kCharacters[i]);
        if (!character) { rfa::Log("Anarchy: character.xtbl has no %s; no bots", kCharacters[i]); return false; }
        g_members[i] = {character, kLoadouts[i], -1};
        BYTE* squad = PoolTake(kSquadPool, 0);
        if (!squad) { rfa::Log("Anarchy: the squad pool is full; no bots"); return false; }
        DefinitionStart(squad);
        *reinterpret_cast<const char**>(squad + 0) = kSquadNames[i];
        *reinterpret_cast<int*>(squad + 4) = 1;
        // ai_prop_override "Grunt" (ai_properties.xtbl, found by name as squads.xtbl's reading finds it, 0x427B30:
        // the entry, or Default's): Unlimited Clip Size (with none, some bots kept reloading, dep137: Guerrilla's gear
        // mod changes clips), React on First LOS and Go To Disturbance (they go for the fighting they hear)
        *reinterpret_cast<const void**>(squad + 8) = AiProperty("Grunt");
        const int team = kTeams[i];
        *reinterpret_cast<int*>(squad + 0xC) = team;
        BYTE** data = reinterpret_cast<BYTE**>(squad + 0x10);
        *data = squad + 0x1C;  // (the list's own storage, as squads.xtbl's have it: ten member pointers at +0x1C)
        *reinterpret_cast<int*>(squad + 0x14) = 10;
        reinterpret_cast<Member**>(*data)[0] = &g_members[i];
        *reinterpret_cast<int*>(squad + 0x18) = 1;
        *reinterpret_cast<DWORD*>(squad + 0x44) = 0;
        *reinterpret_cast<DWORD*>(squad + 0x48) = 0;
        g_squads[i] = squad;
        rfa::Log("Anarchy: squad %s made in the pool at %p (team %d)", kSquadNames[i], squad, team);
    }
    g_squadsMade = true;
    return true;
}

float Distance2(const float* a, const float* b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

// Where the player has been (every 1.5 s, each place 8 m from the others, at most 256): in bounds and on ground the
// navigation reaches, so bots can come there on a map whose respawn points are few or poor (Anarchy's Ruin maps: one
// start; spread starts put bots in walls, dep146).
std::vector<std::array<float, 3>> g_trail;
DWORD g_trailAt = 0;

void Trail() {
    const DWORD now = GetTickCount();
    if (static_cast<int>(now - g_trailAt) < 0) return;
    g_trailAt = now + 1500;
    BYTE* const player = Player();
    if (!player || g_playerDiedAt) return;
    const float* p = reinterpret_cast<const float*>(player + 4);
    for (const auto& t : g_trail)
        if (Distance2(t.data(), p) < 8.0f * 8.0f) return;
    if (g_trail.size() >= 256) g_trail.erase(g_trail.begin());
    g_trail.push_back({p[0], p[1], p[2]});
}

bool RuinLevel() {
    return infestation_waves::NameOf(infestation_waves::CurrentLevel()).rfind("anarchy_", 0) == 0;
}

// A respawn point away from the player (more than 25 m when there is one), at random; on Anarchy's Ruin maps, a place
// on the player's trail instead (the respawn points while it's empty).
bool SpawnPoint(float* at) {
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    const short* indices = *reinterpret_cast<short* const*>(world + 0xC8);
    const int count = *reinterpret_cast<const int*>(world + 0xC8 + 8);
    void* const* objects = *reinterpret_cast<void* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    if (!indices || !objects || count < 1 || count > 4096) return false;
    BYTE* const player = Player();
    std::vector<const float*> distant, every;  // (not far/near: windows.h macros)
    if (RuinLevel() && !g_trail.empty()) {
        for (const auto& t : g_trail) {
            every.push_back(t.data());
            if (!player || Distance2(t.data(), reinterpret_cast<const float*>(player + 4)) > 25.0f * 25.0f) distant.push_back(t.data());
        }
        const std::vector<const float*>& from = distant.empty() ? every : distant;
        const float* chosen = from[static_cast<size_t>(GetTickCount() / 7 + g_nextBot * 31) % from.size()];
        memcpy(at, chosen, 3 * sizeof(float));
        at[1] += 0.3f;
        return true;
    }
    for (int i = 0; i < count; ++i) {
        const int index = indices[i];
        if (index < 0 || index >= objectCount || !objects[index]) continue;
        const float* position = reinterpret_cast<const float*>(static_cast<const BYTE*>(objects[index]) + 4);
        every.push_back(position);
        if (!player || Distance2(position, reinterpret_cast<const float*>(player + 4)) > 25.0f * 25.0f) distant.push_back(position);
    }
    const std::vector<const float*>& from = distant.empty() ? every : distant;
    if (from.empty()) return false;
    const float* chosen = from[static_cast<size_t>(GetTickCount() / 7 + g_nextBot * 31) % from.size()];
    memcpy(at, chosen, 3 * sizeof(float));
    at[1] += 0.5f;
    return true;
}

// The game's NPCs (all_objects, world +0x5C, those 0x476ED0 takes), to find the one a squad just made.
void Npcs(std::vector<void*>& out) {
    out.clear();
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    void* const* objects = *reinterpret_cast<void* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    if (!objects || objectCount < 0 || objectCount > 65536) return;
    for (int i = 0; i < objectCount; ++i)
        if (objects[i] && NpcOf(objects[i])) out.push_back(objects[i]);
    std::sort(out.begin(), out.end());
}

bool BotGoal(int team, const float* from, float* out);  // (below: Damage Control)
bool TeamSpawnPoint(int team, float* at);  // (below: the point modes' sides)
void SetBotSquad(int slot, void* squad);  // (below)
bool SpawnBot(int slot) {
    if (!CodeOk() || !MakeSquads()) return false;
    BYTE* const player = Player();
    float at[3];
    if (!player || (!TeamSpawnPoint(BotTeam(slot), at) && !SpawnPoint(at))) return false;
    ++g_nextBot;
    const int which = slot % 4;
    std::vector<void*> before, after;
    Npcs(before);
    // The spawn record outlives the call: a bot's death went through a pointer the squad keeps into it (a record on
    // the stack here: the game jumped into the stack when the first bot died, dep132). So each is kept, never freed
    // (0x200 bytes a bot's life).
    BYTE* const spawn = static_cast<BYTE*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 0x200));
    if (!spawn) return false;
    SpawnInit(spawn);
    memcpy(spawn + 0, at, sizeof(at));
    float* const orientation = reinterpret_cast<float*>(spawn + 0x10);
    for (int i = 0; i < 9; ++i) orientation[i] = (i % 4 == 0) ? 1.0f : 0.0f;
    // (its side: Team Anarchy's team's, else its own, by slot; the squad record is shared by every fourth slot)
    const int side = BotTeam(slot) == 0 || BotTeam(slot) == 1 ? kBotTeamSides[BotTeam(slot)] : SideOf(slot);
    *reinterpret_cast<int*>(g_squads[which] + 0xC) = side;
    *reinterpret_cast<BYTE**>(spawn + 0x34) = g_squads[which];
    *reinterpret_cast<int*>(spawn + 0x98) = 4;
    *reinterpret_cast<int*>(spawn + 0x9C) = side;
    std::vector<void*> targets = before;  // (whom it may hunt; before stays as it is, to find the new member after)
    if (side == kBotTeamSides[0] || side == kBotTeamSides[1]) {  // (Team Anarchy: it hunts the other team)
        targets.clear();
        for (void* npc : before)
            if (*reinterpret_cast<const int*>(static_cast<const BYTE*>(npc) + 0x13B4) != side) targets.push_back(npc);
    }
    // Whom it hunts: the player or one of the other bots, at random (the squad's order 4 goes for its target, and
    // every side is hostile to every other, so it fights whoever it meets on the way)
    static DWORD seed = GetTickCount();
    seed = seed * 1103515245u + 12345u;
    const size_t pick = static_cast<size_t>((seed >> 16) % (targets.size() + 1));
    const BYTE* target = pick == 0 ? player : static_cast<const BYTE*>(targets[pick - 1]);
    if (target == player && *reinterpret_cast<const int*>(player + 0x13B4) == side && !targets.empty()) target = static_cast<const BYTE*>(targets[0]);
    memcpy(spawn + 0xA0, target + 4, 3 * sizeof(float));
    BotGoal(BotTeam(slot), at, reinterpret_cast<float*>(spawn + 0xA0));  // (Damage Control: it heads for a point its team doesn't hold)
    *reinterpret_cast<DWORD*>(spawn + 0xAC) = *reinterpret_cast<const DWORD*>(target + 0x68);
    memcpy(g_bots[slot].at, at, sizeof(at));
    void* const squad = SpawnCreate(spawn);
    SetBotSquad(slot, squad);  // (the point modes give it orders later)
    g_bots[slot].handle = 0;
    g_bots[slot].object = nullptr;
    if (squad) {
        // Its member, if the squad made it now: an NPC that wasn't there before (else it's matched by its character
        // when it first dies or kills, SlotOf).
        Npcs(after);
        for (void* object : after)
            if (!std::binary_search(before.begin(), before.end(), object)) {
                g_bots[slot].handle = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(object) + 0x68);
                break;
            }
    }
    rfa::Log("Anarchy: bot %d %s (%s, %s) %s at %.1f %.1f %.1f (handle %08X)", slot + 1, kSquadNames[which], kCharacters[which],
             kLoadoutNames[g_members[which].loadout], squad ? "spawned" : "failed to spawn", at[0], at[1], at[2], g_bots[slot].handle);
    return squad != nullptr;
}

void GiveVoice(int slot, void* human);  // (below: bot chatter)
void NameTag(int slot, void* human);  // (below: the names over the bots)

// Which bot an NPC is: by its handle, else the first living bot of its character not yet matched (then any living one
// of its character); -1 if none.
int SlotOf(const void* object) {
    if (!object) return -1;
    const DWORD handle = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(object) + 0x68);
    for (int i = 0; i < g_botCount; ++i)
        if (g_bots[i].handle && g_bots[i].handle == handle) return i;
    const DWORD character = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(object) + 0x4FC);
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < g_botCount; ++i)
            if (g_bots[i].alive && (pass == 1 || !g_bots[i].handle) && g_members[i % 4].character == character) {
                if (g_bots[i].handle != handle) {
                    g_bots[i].handle = handle;
                    g_bots[i].object = const_cast<void*>(object);
                    GiveVoice(i, g_bots[i].object);
                    NameTag(i, g_bots[i].object);
                }
                return i;
            }
    return -1;
}

// Bot chatter, with Armageddon's own voices (nothing of another mod's). Of the game's voice banks only the Cultists'
// (cult01 to cult09) hold human combat lines (audio_line_tags.xtbl's hum_com_*; the soldiers' and Marauders' banks
// have only pain and death sounds, and the multiplayer characters' persona rfh has only those and the mp_ callouts),
// so each bot gets a Cultist's persona once it's matched to its NPC (0x862BD0, thiscall (human, persona), which also
// loads the persona's bank) and speaks those lines (0x85FD60, thiscall (human, line, 0, 0, 0, 0), as 0x4919E0 does):
// a battle cry when it kills someone (hum_com_attack_player, 13 takes a voice), and now and then, from a bot near the
// player, a spotting call, a battle cry or a call to allies. A line is only played once its bank is in (the bank
// manager 0x1303F48, 0xB8F3C0 thiscall (manager, bank): 0x66 in, 0x64 not; 0x5396D0 cdecl (bank) loads it).
using PersonaFn = void(__thiscall*)(void* human, DWORD persona);
using VoiceLineFn = int(__thiscall*)(void* human, DWORD line, int a, int b, int c, int d);
using LoadBankFn = void(__cdecl*)(DWORD bank);
using BankStateFn = int(__fastcall*)(void* manager, void* unused, DWORD bank);
auto const SetPersona = reinterpret_cast<PersonaFn>(0x862BD0);
auto const PlayVoiceLine = reinterpret_cast<VoiceLineFn>(0x85FD60);
auto const LoadBank = reinterpret_cast<LoadBankFn>(0x5396D0);
auto const BankState = reinterpret_cast<BankStateFn>(0xB8F3C0);
void* const kBankManager = reinterpret_cast<void*>(0x1303F48);
const DWORD kPersonas[] = {3940740736, 3940740739, 3940740738, 3940740741, 3940740740, 3940740743, 3940740742, 3940740745, 3940740744};  // cult01 .. cult09
const int kPersonaCount = sizeof(kPersonas) / sizeof(kPersonas[0]);
const DWORD kLineAttack = 1482189498, kLineSpot = 1790807622, kLineAllies = 4229695887;  // hum_com_attack_player, _spot_player, _call_to_allies
DWORD g_chatterAt = 0;
int g_saidLogged = 0;

bool VoiceCodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE start[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x89, 0x4D};
        ok = memcmp(reinterpret_cast<const void*>(0x862BD0), start, sizeof(start)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0x85FD60), start, sizeof(start)) == 0 ? 1 : 0;
        if (!ok) rfa::Log("Anarchy: the game's voice code isn't as expected; the bots stay quiet");
    }
    return ok == 1;
}

DWORD PersonaOf(int slot) { return kPersonas[slot % kPersonaCount]; }

bool BankIn(DWORD bank) { return BankState(kBankManager, nullptr, bank) == 0x66; }

// The bot's NPC, if it's still the one (alive, its handle the same), else null.
void* BotObject(int slot) {
    if (slot < 0 || slot >= g_botCount) return nullptr;
    const Bot& bot = g_bots[slot];
    if (!bot.alive || !bot.object || !bot.handle) return nullptr;
    if (*reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(bot.object) + 0x68) != bot.handle || !NpcOf(bot.object)) return nullptr;
    return bot.object;
}

// (the bots speak as the game has them: kBotVoices off, as asked 2026-12-22, keeps the code for later)
const bool kBotVoices = false;

void Say(int slot, DWORD line) {
    if (!kBotVoices || !VoiceCodeOk()) return;
    void* const human = BotObject(slot);
    if (!human) return;
    if (!BankIn(PersonaOf(slot))) {
        if (BankState(kBankManager, nullptr, PersonaOf(slot)) == 0x64) LoadBank(PersonaOf(slot));
        return;
    }
    const int said = PlayVoiceLine(human, line, 0, 0, 0, 0);
    if (g_saidLogged < 6) {
        ++g_saidLogged;
        rfa::Log("Anarchy: bot %d's line %u: %s (%d)", slot + 1, line, said == 0 ? "played" : "not played", said);
    }
}

void GiveVoice(int slot, void* human) {
    if (!kBotVoices || !VoiceCodeOk() || !human) return;
    SetPersona(human, PersonaOf(slot));
}

// Now and then (12 to 20 s), a bot within 60 m of the player calls out.
void Chatter() {
    if (!kBotVoices) return;
    const DWORD now = GetTickCount();
    if (static_cast<int>(now - g_chatterAt) < 0) return;
    static DWORD seed = now;
    seed = seed * 1103515245u + 12345u;
    g_chatterAt = now + 12000 + (seed >> 16) % 8000;
    BYTE* const player = Player();
    if (!player) return;
    std::vector<int> nearby;  // (not near: a windows.h macro)
    for (int i = 0; i < g_botCount; ++i)
        if (void* human = BotObject(i))
            if (Distance2(static_cast<const float*>(static_cast<void*>(static_cast<BYTE*>(human) + 4)), reinterpret_cast<const float*>(player + 4)) < 60.0f * 60.0f)
                nearby.push_back(i);
    if (nearby.empty()) return;
    const DWORD lines[] = {kLineSpot, kLineAttack, kLineAllies};
    Say(nearby[(seed >> 8) % nearby.size()], lines[(seed >> 4) % 3]);
}

// A squad makes its member a little after it's made (0x5080A0 gave none back at once, dep136: every handle 0), so a
// bot not yet matched to its NPC is matched here: the nearest NPC of its character, within 20 m of where it came, that
// no bot has.
DWORD g_matchAt = 0;
void MatchBots() {
    const DWORD now = GetTickCount();
    if (static_cast<int>(now - g_matchAt) < 0) return;
    g_matchAt = now + 250;
    bool need = false;
    for (int i = 0; i < g_botCount; ++i) need = need || (g_bots[i].alive && !g_bots[i].handle);
    if (!need) return;
    std::vector<void*> npcs;
    Npcs(npcs);
    for (int i = 0; i < g_botCount; ++i) {
        Bot& bot = g_bots[i];
        if (!bot.alive || bot.handle) continue;
        const void* best = nullptr;
        float bestDistance = 20.0f * 20.0f;
        for (void* object : npcs) {
            const BYTE* const o = static_cast<const BYTE*>(object);
            const DWORD handle = *reinterpret_cast<const DWORD*>(o + 0x68);
            if (*reinterpret_cast<const DWORD*>(o + 0x4FC) != g_members[i % 4].character) continue;
            bool taken = false;
            for (int j = 0; j < g_botCount && !taken; ++j) taken = g_bots[j].handle == handle;
            if (taken) continue;
            const float distance = Distance2(reinterpret_cast<const float*>(o + 4), bot.at);
            if (distance < bestDistance) bestDistance = distance, best = object;
        }
        if (best) {
            bot.handle = *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(best) + 0x68);
            bot.object = const_cast<void*>(best);
            GiveVoice(i, bot.object);
            NameTag(i, bot.object);
            rfa::Log("Anarchy: bot %d is NPC %p (handle %08X)", i + 1, best, bot.handle);
        }
    }
}

void CloseScoreboard();  // (below)

// The player's Anarchy career: his kills of players and bots (less suicides, as the scoreboard counts them) and his
// deaths, over every match finished, in rfa_mods.ini [Anarchy] Kills / Deaths. The stats card shows them in Anarchy
// (rfa_anarchy_player_kills) instead of the game's own stats, which are Infestation's (alien kills).
bool g_careerSaved = false;
void TakeLastMatch();
int CareerValue(const wchar_t* key) {
    return static_cast<int>(GetPrivateProfileIntW(L"Anarchy", key, 0, rfa::IniPath().c_str()));
}
// The weapon again once the player's back (the respawn time, then a second time a few seconds on, as the game's own
// inventory may come in after it).
void GiveLoadout() {
    void* const player = Player();
    if (!player) return;
    const BYTE expected[] = {0x55, 0x8B, 0xEC};
    const bool assignOk = memcmp(reinterpret_cast<const void*>(0x5AA490), expected, sizeof(expected)) == 0;
    char ids[4] = {-1, -1, -1, -1};
    std::string what;
    for (int s = 0; s < 4; ++s) {
        const int w = SlotWeapon(s);
        if (!w) continue;
        const int id = assignOk ? WeaponId(kWeapons[w]) : -1;
        if (id >= 0) {
            ids[s] = static_cast<char>(id);
            what += std::string(what.empty() ? "" : ", ") + std::to_string(s + 1) + " " + kWeapons[w];
        } else {
            RunCommand("give_player_item %s", kWeapons[w]);
            what += std::string(what.empty() ? "" : ", ") + std::to_string(s + 1) + " " + kWeapons[w] + " (given)";
        }
    }
    if (ids[0] != -1 || ids[1] != -1 || ids[2] != -1 || ids[3] != -1) AssignWheel(player, ids, 0);
    // (what the player holds after: the inventory's items, a ring from +0x109c: next +0, weapon info +8, slot +0x10)
    std::string held;
    const DWORD head = *reinterpret_cast<const DWORD*>(static_cast<BYTE*>(player) + 0x109C);
    DWORD item = head;
    for (int n = 0; item && n < 16; ++n) {
        const DWORD info = *reinterpret_cast<const DWORD*>(item + 8);
        const int slot = *reinterpret_cast<const int*>(item + 0x10);
        std::string name = "?";
        for (int w = 1; w < kWeaponCount; ++w)
            if (WeaponInfoByName(kWeapons[w]) == info) { name = kWeapons[w]; break; }
        char text[96];
        snprintf(text, sizeof(text), "%s%s (slot %d)", held.empty() ? "" : ", ", name.c_str(), slot + 1);
        held += text;
        item = *reinterpret_cast<const DWORD*>(item);
        if (item == head) break;
    }
    static int logged = 0;
    if (logged++ < 30)
        rfa::Log("Anarchy: the wheel: asked %s (ids %d %d %d %d); the player holds %s", what.empty() ? "nothing" : what.c_str(), ids[0],
                 ids[1], ids[2], ids[3], held.empty() ? "nothing" : held.c_str());
}

void GiveAfterRespawn() {
    const DWORD back = GetTickCount() + static_cast<DWORD>(g_respawnSeconds) * 1000;
    g_giveAt[0] = back + 1500;
    g_giveAt[1] = back + 6000;
}
// Anarchy's progression (the mod's own: Armageddon kept none of its predecessor's XP) in rfa_mods.ini [Anarchy]:
// Salvage (Anarchy's own balance, not Infestation's: the ARMORY's) and XP, the level coming from the XP (each level
// 500 more than the last, from 1000; 100 at most). Kills pay as they're counted (Progress, each frame: g_kills over what's
// been paid, so a client's from the host's board as well), the match as it ends (TakeLastMatch: finished, and won when
// no one has more kills). A level gained shows on the HUD (rfa_anarchy_progress's last two) and pays its reward in
// salvage (LevelReward: 250 x the level), on the XP screen after the match (rfa_anarchy_match_xp).
const int kSalvagePerKill = 100, kXpPerKill = 100, kXpPerMatch = 500, kXpPerWin = 1000, kMaxLevel = 100;
int g_paidKills = 0;
int g_matchXp = 0;  // (this match's: the results show it going onto the bar)
int g_matchKillXp = 0, g_matchEndXp = 0;  // (of it: the kills', and finishing's with winning's)
bool g_matchWon = false;
int g_matchReward = 0;  // (the salvage the levels gained this match paid)
bool g_xpScreenShown = false;  // (the XP screen after this match has been opened: rfa_anarchy_xp_screen)
int g_levelUpTo = 0;
DWORD g_levelUpAt = 0;
int g_killXp = 0;      // the XP the latest kill(s) gave, shown under the crosshairs (rfa_anarchy_kill_xp)
DWORD g_killXpAt = 0;
int XpForLevel(int level) { return 1000 + 500 * (level - 1); }  // (from that level to the next)
int LevelReward(int level) { return level < 2 ? 0 : 250 * level; }  // (salvage, as the level is reached)
int LevelOf(int xp, int* into = nullptr, int* need = nullptr) {
    int level = 1;
    if (xp < 0) xp = 0;
    while (level < kMaxLevel && xp >= XpForLevel(level)) xp -= XpForLevel(level), ++level;
    if (into) *into = xp;
    if (need) *need = XpForLevel(level);
    return level;
}
void OwnedCamosChanged();  // (below: the camos read again)
namespace camos { void QueueUnlocks(int was, int now, bool popups); void ClearMatchUnlocks(); }  // (below: the unlock popups for the levels reached)
void Award(int xp, int salvage, const char* why) {
    const int before = CareerValue(L"XP");
    const int after = before + xp;
    const int was = LevelOf(before), now = LevelOf(after);
    int reward = 0;
    for (int level = was + 1; level <= now; ++level) reward += LevelReward(level);
    g_matchReward += reward;
    const int balance = CareerValue(L"Salvage") + salvage + reward;
    WritePrivateProfileStringW(L"Anarchy", L"XP", std::to_wstring(after).c_str(), rfa::IniPath().c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Salvage", std::to_wstring(balance).c_str(), rfa::IniPath().c_str());
    g_matchXp += xp;
    rfa::Log("Anarchy: %s: %d XP (now %d, level %d), %d salvage (now %d)", why, xp, after, now, salvage, balance);
    if (now > was) {
        g_levelUpTo = now;
        g_levelUpAt = GetTickCount();
        OwnedCamosChanged();  // (a level camo may be the player's now)
        // (what it unlocked kept for the results' card; mid-match also the HUD's popups. A level reached by the win's
        // bonus, as the match ends, has no HUD left to show it: the results' card says it, 2026-12-24)
        camos::QueueUnlocks(was, now, g_active && !g_ended);
        rfa::Log("Anarchy: level %d (the reward: %d salvage)", now, reward);
    }
}
void Progress() {
    if (!g_active || g_kills <= g_paidKills) return;
    const int kills = g_kills - g_paidKills;  // (a suicide takes one off g_kills: the next kill isn't paid again)
    g_paidKills = g_kills;
    const DWORD now = GetTickCount();
    g_killXp = (g_killXpAt && now - g_killXpAt < 1500 ? g_killXp : 0) + kills * kXpPerKill;  // (kills close together add up)
    g_killXpAt = now;
    g_matchKillXp += kills * kXpPerKill;
    Award(kills * kXpPerKill, kills * kSalvagePerKill, kills == 1 ? "a kill" : "kills");
}

void SaveCareer() {
    if (g_careerSaved) return;
    g_careerSaved = true;
    TakeLastMatch();
    const int kills = CareerValue(L"Kills") + (g_kills > 0 ? g_kills : 0);
    const int deaths = CareerValue(L"Deaths") + g_deaths;
    WritePrivateProfileStringW(L"Anarchy", L"Kills", std::to_wstring(kills).c_str(), rfa::IniPath().c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Deaths", std::to_wstring(deaths).c_str(), rfa::IniPath().c_str());
    rfa::Log("Anarchy: career now %d kill(s), %d death(s)", kills, deaths);
}

void FlagItemsGone();  // (below: Capture the Flag's banners)
void End(const char* reason) {
    if (g_ended) return;
    g_ended = true;
    SaveCareer();
    g_endReason = reason;
    rfa::Log("Anarchy: the match is over (%s): %d kill(s), %d death(s), the bots %d kill(s)", reason, g_kills, g_deaths, g_botKills);
    // (Capture the Flag's banners and their containers let go as it ends: the last capture made the flag's banner
    // again at home, after the match had ended, and it was still loaded as the next level loaded: rfg_memmgr's
    // "enable_tiny_space when there is already memory allocated", 2026-12-24)
    FlagItemsGone();
    CloseScoreboard();  // (the game opens the same screen as the results)
    *reinterpret_cast<BYTE*>(0x26A84B0) = 1;
    *reinterpret_cast<BYTE*>(0x26A84B1) = 0;
    infestation_extermination::SetInfestationState(3, 0);
}

// The kill feed. The game's (0x581EB0, cdecl (event, downed, revived), from the generic death handling 0xA244A0) posts a
// line only when a player dies, and names every killer that isn't a player "(Unknown)" (MP_KILL_UNKOWN_PAREN). So in
// Anarchy: a bot's death gets its own line here, built from the game's phrases (MP_KILL_PHRASE_YOU_THEM /
// MP_KILL_PHRASE_STANDARD) and posted as the game posts its own (0x581820, cdecl, the text); and while the game builds
// the line for a player a bot killed, "(Unknown)" is that bot's name. A human's character record is at +0x4FC (the
// kill feed's own read, seen live 2026-12-22: the player's); the names are mp_character.xtbl's (MP_MARAUDER Corvallis,
// MP_WINTERS Sgt. Winters, MP_SNAKE Snake, MP_SNIPES Snipes).
struct BotNameTag { DWORD hash; const wchar_t* fallback; };
const BotNameTag kBotNames[] = {
    {0xF1CB6CAC, L"Corvallis"},     // ch_mar_ass_specops_mp: MP_MARAUDER
    {0x06CED196, L"Sgt. Winters"},  // ch_red_ass_winters_mp: MP_WINTERS
    {0xCD1143E0, L"Snake"},         // ch_civ_ass_snake_mp:   MP_SNAKE
    {0xBC0CB7C3, L"Snipes"},        // ch_red_ass_assault_mp: MP_SNIPES
};
const DWORD kUnknownParen = 0x2569FF8D, kPhraseYouThem = 0xFC75F191, kPhraseStandard = 0x2FFDA4F4;
const wchar_t* g_feedName = nullptr;  // "(Unknown)" while the game builds a line for a bot's kill

const wchar_t* GameString(DWORD hash, const wchar_t* fallback);  // (below: the hooked lookup's own)

// A bot's name: its character's, with a number after the first four (Snake, Snake 2, ...).
std::wstring g_slotName[kMaxBots];
const wchar_t* SlotName(int slot) {
    if (slot < 0 || slot >= kMaxBots) return nullptr;
    std::wstring name = GameString(kBotNames[slot % 4].hash, kBotNames[slot % 4].fallback);
    if (slot >= 4) name += L" " + std::to_wstring(slot / 4 + 1);
    g_slotName[slot] = name;
    return g_slotName[slot].c_str();
}

const wchar_t* BotName(const void* object) {
    return SlotName(SlotOf(object));
}

// The names over the bots: the game's overhead names (drawn each frame by 0x8EED00 over the object of each entry,
// the multiplayer players' among them, 0x9EF4B0) take an entry for any object handle (0x8F1930, cdecl (handle):
// the entry, made with its defaults, or null when full; dropped by the game when the object is gone). An entry:
// +0 handle, +4 the name (32 wide characters), +0xC4 scale, +0xCC font, +0xD4 alpha, +0xDC fade-in ms,
// +0xE4 flags (bit 2 shown), +0xE8 a placing call (cdecl (position, entry) -> shown: the object's position comes in,
// raised here to the head as the players' is (0x868A00, cdecl (human, out position), then + [0x246751C])).
// The players' values: scale [0x26A08C4], alpha [0x26A08C8], font [0x110AB00].
using TagEntryFn = BYTE*(__cdecl*)(DWORD handle);
using HeadFn = void(__cdecl*)(const void* human, float* position);
auto const TagEntry = reinterpret_cast<TagEntryFn>(0x8F1930);
auto const HeadOf = reinterpret_cast<HeadFn>(0x868A00);

// A bot's name shows only while it's in the player's crosshairs: the player's +0x1778, the handle of what the
// crosshairs' ray hits first (0x8C3810, the game's aiming step; the ray stops at the first chunk, wall or object, so
// nothing behind one counts; +0x1780 is only what kind of target that is, 2 an enemy). Held kAimHoldMs against a
// frame's flicker; in red, as the kill feed's (bytes red, green, blue, alpha).
const DWORD kAimHoldMs = 150;
DWORD g_aimedAt[kMaxBots] = {};

std::wstring PlayerName(const void* human);  // (below)
int TeamOfPlayer(const std::wstring& name);
int PlacePoint(float* position, BYTE* entry);  // (below: Damage Control's points; -1 not a point's)
// Names that would be drawn over each other (two bots side by side, one behind the other: the text was a jumble,
// 2026-12-24): of the names whose places on the screen overlap, only the nearest one's shown. Each shown name's
// screen place and distance are kept as it's placed (0xD10730: world -> screen, as the names' drawing does; the
// screen's width 0xD04B10), and a name is held back while a nearer one, placed in the last 200 ms, overlaps it
// (across a twelfth of the screen's width, up and down a thirtieth of it).
struct TagSeen { float x, y, distance; DWORD at; };
TagSeen g_tagSeen[kMaxBots] = {};
bool TagClear(int slot, const float* position) {
    using ProjectFn = char(__cdecl*)(const float* world, float* x, float* y, float* depth, int behindOnly);
    using WidthFn = int(__cdecl*)();
    float x = 0.0f, y = 0.0f, depth = 0.0f;
    if (reinterpret_cast<ProjectFn>(0xD10730)(position, &x, &y, &depth, 1) == 0) { g_tagSeen[slot].at = 0; return true; }
    const float* const camera = reinterpret_cast<const float*>(0x11B9C6C);
    const float dx = position[0] - camera[0], dy = position[1] - camera[1], dz = position[2] - camera[2];
    const float distance = dx * dx + dy * dy + dz * dz;
    const DWORD now = GetTickCount();
    g_tagSeen[slot] = TagSeen{x, y, distance, now};
    float width = static_cast<float>(reinterpret_cast<WidthFn>(0xD04B10)());
    if (width < 320.0f) width = 1280.0f;
    for (int j = 0; j < g_botCount && j < kMaxBots; ++j) {
        if (j == slot || !g_tagSeen[j].at || now - g_tagSeen[j].at > 200) continue;
        const TagSeen& other = g_tagSeen[j];
        if (fabsf(other.x - x) < width / 12.0f && fabsf(other.y - y) < width / 30.0f &&
            (other.distance < distance || (other.distance == distance && j < slot)))
            return false;
    }
    return true;
}
BYTE __cdecl PlaceTag(float* position, BYTE* entry) {
    if (!g_on || !position || !entry) return 0;
    const DWORD handle = *reinterpret_cast<const DWORD*>(entry);
    const int point = PlacePoint(position, entry);
    if (point >= 0) return static_cast<BYTE>(point);
    for (int i = 0; i < g_botCount; ++i)
        if (g_bots[i].handle == handle) {
            const void* human = BotObject(i);
            if (!human) return 0;
            HeadOf(human, position);
            const DWORD now = GetTickCount();
            const BYTE* const player = Player();
            if (player && *reinterpret_cast<const DWORD*>(player + 0x1778) == handle) g_aimedAt[i] = now;
            position[1] += *reinterpret_cast<const float*>(0x246751C);
            // (Team Anarchy: a bot on the player's team in white, shown all the time, as teammates are; else red,
            // shown only while aimed at)
            const int mine = TeamOfPlayer(PlayerName(Player()));
            const bool friendly = mine >= 0 && BotTeam(i) == mine;
            const DWORD colour = friendly ? 0xFFFFFFFF : 0xFF323CE0;
            *reinterpret_cast<DWORD*>(entry + 0xD8) = colour;
            *reinterpret_cast<DWORD*>(entry + 0xC8) = colour;
            const bool shown = friendly || (g_aimedAt[i] && now - g_aimedAt[i] < kAimHoldMs);
            if (!shown) { g_tagSeen[i].at = 0; return 0; }
            return TagClear(i, position) ? 1 : 0;
        }
    return 0;
}

void NameTag(int slot, void* human) {
    static int ok = -1;
    if (ok == -1) {
        const BYTE start[] = {0x55, 0x8B, 0xEC, 0x51, 0x8B, 0x45, 0x08, 0x50, 0xE8};  // push ebp / mov ebp,esp / push ecx / mov eax,[ebp+8] / push eax / call
        ok = memcmp(reinterpret_cast<const void*>(0x8F1930), start, sizeof(start)) == 0 ? 1 : 0;
        if (!ok) rfa::Log("Anarchy: the overhead names (0x008F1930) aren't as expected; the bots' names aren't shown over them");
    }
    if (ok != 1 || !human || slot < 0 || slot >= g_botCount) return;
    BYTE* const entry = TagEntry(g_bots[slot].handle);
    if (!entry) { rfa::Log("Anarchy: no overhead name for bot %d (the list is full)", slot + 1); return; }
    // "(BOT) " and the name (the overhead text is drawn as it is, no colour markup: one colour, the entry's)
    const std::wstring name = std::wstring(L"(BOT) ") + (SlotName(slot) ? SlotName(slot) : L"");
    wchar_t* const text = reinterpret_cast<wchar_t*>(entry + 4);
    int n = 0;
    for (; n < static_cast<int>(name.size()) && n < 31; ++n) text[n] = name[n];
    text[n] = 0;
    const float scale = *reinterpret_cast<const float*>(0x26A08C4), alpha = *reinterpret_cast<const float*>(0x26A08C8);
    *reinterpret_cast<float*>(entry + 0xC4) = scale > 0.0f ? scale : 1.0f;
    *reinterpret_cast<DWORD*>(entry + 0xCC) = *reinterpret_cast<const DWORD*>(0x110AB00);
    *reinterpret_cast<float*>(entry + 0xD4) = alpha > 0.0f ? alpha : 1.0f;
    *reinterpret_cast<DWORD*>(entry + 0xDC) = 150;
    *reinterpret_cast<void**>(entry + 0xE8) = reinterpret_cast<void*>(&PlaceTag);
    entry[0xE4] |= 2;
    static int logged = 0;
    if (logged < 4) ++logged, rfa::Log("Anarchy: bot %d's name over its head (entry %p)", slot + 1, static_cast<void*>(entry));
}

using FeedPostFn = void(__cdecl*)(const wchar_t* text);
auto const FeedPost = reinterpret_cast<FeedPostFn>(0x581820);

// A bot's name as the kill feed shows it: red, as an enemy's (the feed's own markup, as MP_KILL_PHRASE_YOU_THEM colours
// "You"), then back to white.
std::wstring Enemy(const wchar_t* name) {
    return std::wstring(L"[color:#E03C32]") + (name ? name : L"") + L"[color:#FFFFFF]";
}

// Anarchy's kill feed shows kills only: every HUD message goes through 0x581820 (cdecl, the text; the game's kill
// lines from 0x581EB0, and ammo, pickups, "AMMO FULL", new targets...). While Anarchy is on, a message posted while
// no kill line is being posted (g_postingKill: around 0x581EB0 and the loader's own kill lines) isn't put in the feed
// but kept as the pickup line's (vdo_magoo shows it just under the crosshairs: rfa_anarchy_pickup).
using MessageFn = void(__cdecl*)(const wchar_t* text);
MessageFn g_message = nullptr;
int g_postingKill = 0;
int g_feedRelaying = 0;  // (a kill line the loader relays itself, as names: FeedKill)
std::wstring g_pickup;
DWORD g_pickupAt = 0;

int g_swallowKill = 0;  // (the game's own kill line is being built: dropped, the loader posts its own, KillText)
// The feed for the joiners too (2026-12-25: a client's feed stayed empty: the bots are the host's, and so is the
// scoring): the host puts its last kFeedKept lines in the lobby's data "rfa_feed" ("number|kind|a|b|c" lines: kind K a
// kill, a the killer, b the weapon, c the killed, names plain, so each machine shows its own player as "You"; kind T
// a line as it is); a joiner shows each new one (ReadFeed), and none of its own machine's.
bool Online();
bool Client();
void PutLobbyData(const char* key, const std::string& value);
bool LobbyData(const char* key, std::string& value);
std::string Narrow(const std::wstring& text);
std::wstring Wide(const std::string& text);
std::vector<std::string> Split(const std::string& text, char by);
const size_t kFeedKept = 6;
std::deque<std::string> g_feedLines;
int g_feedSeq = 0, g_feedSeen = -1, g_relayShowing = 0;
std::string g_feedText;
DWORD g_feedReadAt = 0;
void RelayFeed(const char* kind, const std::wstring& a, const std::wstring& b, const std::wstring& c) {
    if (!g_active || !Online() || Client()) return;
    g_feedLines.push_back(std::to_string(++g_feedSeq) + "|" + kind + "|" + Narrow(a) + "|" + Narrow(b) + "|" + Narrow(c));
    while (g_feedLines.size() > kFeedKept) g_feedLines.pop_front();
    std::string all;
    for (const std::string& line : g_feedLines) all += line + "\n";
    PutLobbyData("rfa_feed", all);
}
void __cdecl MessageHook(const wchar_t* text) {
    if (g_on && g_swallowKill > 0 && text && *text) return;
    // (a joiner's own kill lines: not shown, the host's come instead, ReadFeed)
    if (g_on && g_active && g_postingKill > 0 && g_relayShowing == 0 && Client() && text && *text) return;
    // (the host's: every line that isn't the loader's own kill line goes to the joiners as it is)
    if (g_on && g_postingKill > 0 && g_relayShowing == 0 && g_feedRelaying == 0 && text && *text) RelayFeed("T", text, L"", L"");
    if (g_on && g_postingKill == 0 && text && *text) {
        g_pickup = text;
        g_pickupAt = GetTickCount();
        return;
    }
    g_message(text);
}

void KillLine(const wchar_t* text) {
    ++g_postingKill;
    FeedPost(text);
    --g_postingKill;
}

// The kill feed's lines (2026-12-25): KILLER - [WEAPON] - KILLED, the weapon the killer held as the kill came (the
// human's equipped inventory item, +0x1388, its info +8: the weapon record that has it, +0x18, by name), in gold;
// "You" in blue, the others in red, as before.
const wchar_t* const kYou = L"[color:#78AABE]You[color:#FFFFFF]";
struct WeaponTitle { const char* name; const wchar_t* title; };
const WeaponTitle kWeaponTitles[] = {
    {"rail_driver", L"RAIL DRIVER"}, {"rpg_launcher", L"RPG"}, {"rpg_launcher_npc", L"RPG"}, {"rpg_launcher_npc_fast", L"RPG"},
    {"nano_rifle", L"NANO RIFLE"}, {"shotgun", L"SHOTGUN"}, {"grenade_launcher", L"GRENADE LAUNCHER"},
    {"gravitic_imploder", L"GRAVITIC IMPLODER"}, {"plasma_thrower", L"PLASMA THROWER"}, {"magnet_gun", L"MAGNET GUN"},
    {"phased_plasma_rifle", L"PLASMA RIFLE"}, {"phased_plasma_cannon", L"PLASMA CANNON"}, {"phased_plasma_beam", L"PLASMA BEAM"},
    {"sledgehammer", L"SLEDGEHAMMER"}, {"standard_bullet_pistol", L"PISTOL"}, {"enforcer", L"ENFORCER"},
    {"charge_placer", L"REMOTE CHARGES"}, {"unicorn_gun", L"SINGULARITY CANNON"}, {"chain_lightning_gun", L"ARC WELDER"},
    {"nano_grenade", L"NANO GRENADE"}, {"laser_pistol", L"LASER PISTOL"}, {"m16", L"ASSAULT RIFLE"},
    {"mar_exo_rapid", L"EXO GUN"},
};
std::wstring WeaponOfHuman(const void* human) {
    if (!human) return std::wstring();
    const BYTE* const item = *reinterpret_cast<BYTE* const*>(static_cast<const BYTE*>(human) + 0x1388);
    if (!item) return std::wstring();
    const DWORD info = *reinterpret_cast<const DWORD*>(item + 8);
    const BYTE* const records = *reinterpret_cast<BYTE* const*>(0x18F8048);
    const int count = *reinterpret_cast<const int*>(0x18F804C);
    if (!info || !records || count <= 0 || count > 1024) return std::wstring();
    for (int i = 0; i < count; ++i) {
        if (*reinterpret_cast<const DWORD*>(records + i * 0xE0 + 0x18) != info) continue;
        const char* name = *reinterpret_cast<const char* const*>(records + i * 0xE0);
        if (!name || !*name) return std::wstring();
        // (its icon, as the HUD shows it: the first firing mode's Icon_Name, +8 (weapons_table_parser.cpp, 0x74D7C0);
        // "#" and the bitmap's name, for KillText)
        const BYTE* const slots = *reinterpret_cast<BYTE* const*>(records + i * 0xE0 + 0x98);
        if (slots && *reinterpret_cast<const int*>(records + i * 0xE0 + 0x9C) > 0 && *reinterpret_cast<const int*>(slots + 4) > 0) {
            const BYTE* const mode = *reinterpret_cast<BYTE* const*>(slots);
            const char* icon = mode ? *reinterpret_cast<const char* const*>(mode + 8) : nullptr;
            if (icon && strncmp(icon, "ui_", 3) == 0 && strlen(icon) < 64) {
                std::wstring out = L"#";
                for (const char* c = icon; *c; ++c) out += static_cast<wchar_t>(*c);
                return out;
            }
        }
        for (const WeaponTitle& t : kWeaponTitles)
            if (_stricmp(t.name, name) == 0) return t.title;
        std::wstring title;  // (any other: its name, in capitals, spaced)
        for (const char* c = name; *c && title.size() < 32; ++c) title += *c == '_' ? L' ' : static_cast<wchar_t>(toupper(static_cast<unsigned char>(*c)));
        return title;
    }
    return std::wstring();
}
// "<killer> - WEAPON - <killed>" (the names already coloured, the weapon in gold); with no weapon known,
// "<killer> - <killed>". (No square brackets around the weapon: the feed's markup takes "[...]" for a tag of its own,
// and the line came out broken, 2026-12-25.)
// The weapon "#<bitmap>" is its icon (the feed's [image] markup, as the salvage counter draws its nano icon, scaled
// to the line, 2026-12-26: as Guerrilla's feed).
const float kFeedIconScale = 0.45f;
std::wstring KillText(const std::wstring& killer, const std::wstring& weapon, const std::wstring& killed) {
    if (weapon.empty()) return killer + L" - " + killed;
    if (weapon[0] == L'#') {
        wchar_t scale[16];
        swprintf(scale, 16, L"%.2f", kFeedIconScale);
        return killer + L"  [format][scale:" + scale + L"][image:" + weapon.substr(1) + L"][/format]  " + killed;
    }
    return killer + L" - [color:#FFD040]" + weapon + L"[color:#FFFFFF] - " + killed;
}
std::wstring PlayerName(const void* human);
// A name as this machine's feed shows it: its own player's "You", in blue; anyone else's in red.
std::wstring FeedName(const std::wstring& name) {
    const std::wstring mine = PlayerName(Player());
    return !mine.empty() && name == mine ? std::wstring(kYou) : Enemy(name.c_str());
}
// A kill in the feed, and to the joiners (names plain: each shows its own player as "You").
void FeedKill(const std::wstring& killer, const std::wstring& weapon, const std::wstring& killed) {
    ++g_feedRelaying;
    KillLine(KillText(FeedName(killer), weapon, FeedName(killed)).c_str());
    --g_feedRelaying;
    RelayFeed("K", killer, weapon, killed);
}
void ReadFeed() {  // (a joiner's, every 200 ms while a match plays)
    const DWORD now = GetTickCount();
    if (g_feedReadAt && now - g_feedReadAt < 200) return;
    g_feedReadAt = now;
    std::string all;
    if (!LobbyData("rfa_feed", all) || all == g_feedText) return;
    g_feedText = all;
    const bool first = g_feedSeen < 0;
    int newest = g_feedSeen;
    for (const std::string& line : Split(all, '\n')) {
        const std::vector<std::string> f = Split(line, '|');
        if (f.size() < 5) continue;
        const int seq = atoi(f[0].c_str());
        if (seq <= g_feedSeen) continue;
        newest = std::max(newest, seq);
        if (first) continue;  // (the match's first look: the lines before it aren't shown)
        ++g_relayShowing;
        if (f[1] == "K") KillLine(KillText(FeedName(Wide(f[2])), Wide(f[3]), FeedName(Wide(f[4]))).c_str());
        else KillLine(Wide(f[2]).c_str());
        --g_relayShowing;
    }
    g_feedSeen = first ? std::max(0, newest) : newest;
}

// (the names, not the objects: a dead bot's slot is let go in Died, after which its object no longer names it, and
// the line went missing, dep137)
void PostBotDeath(const wchar_t* victim, const wchar_t* attacker, bool byPlayer, const std::wstring& weapon) {
    if (!victim) return;
    if (!byPlayer && !attacker) return;
    FeedKill(byPlayer ? PlayerName(Player()) : std::wstring(attacker), weapon, victim);
}

using FeedFn = void(__cdecl*)(DWORD* event, char downed, char revived);
FeedFn g_feed = nullptr;

// The player's death at a bot's hands: the game's line named no one (dep143, 2026-12-22), so in Anarchy the line is
// ours, "<bot> killed You" (MP_KILL_PHRASE_THEM_YOU), with the rest of what the game does for it: the death sound
// ([0x1303518] through 0xB82F00, cdecl (event, 0, 0, 0)) and the death screen's message (0x593B60, cdecl (text)).
using SoundFn = void(__cdecl*)(int event, int a, int b, int c);
using DeathMessageFn = void(__cdecl*)(const wchar_t* text);
auto const PlaySoundEvent = reinterpret_cast<SoundFn>(0xB82F00);
auto const DeathMessage = reinterpret_cast<DeathMessageFn>(0x593B60);
const DWORD kPhraseThemYou = 0xF9B4A217;
std::wstring g_lastKiller;  // who killed the player last (the death screen's line)

void __cdecl FeedHook(DWORD* event, char downed, char revived) {
    void* const killed = event ? reinterpret_cast<void*>(event[0]) : nullptr;
    void* const killer = event ? reinterpret_cast<void*>(event[1]) : nullptr;
    if (g_on && killed && !revived && PlayerOf(killed)) g_lastKiller.clear();
    if (g_on && g_active && killed && killer && killer != killed && !downed && !revived && PlayerOf(killed) &&
        NpcOf(killer)) {
        if (const wchar_t* name = BotName(killer)) {
            if (killed == Player()) g_lastKiller = name;
            const std::wstring weapon = WeaponOfHuman(killer);
            if (killed == Player()) {
                PlaySoundEvent(*reinterpret_cast<const int*>(0x1303518), 0, 0, 0);
                DeathMessage((L"KILLED BY " + g_lastKiller).c_str());
            }
            if (!Client()) FeedKill(name, weapon, PlayerName(killed));
            return;
        }
    }
    static std::wstring red;
    if (g_on && killer && NpcOf(killer))
        if (const wchar_t* name = BotName(killer)) red = Enemy(name), g_feedName = red.c_str();
    // (a player killed by another player: the game's line dropped, and ours posted, KILLER - [WEAPON] - KILLED)
    const bool ours = g_on && g_active && killed && killer && killer != killed && !downed && !revived && PlayerOf(killed) && PlayerOf(killer);
    const std::wstring weapon = ours ? WeaponOfHuman(killer) : std::wstring();
    if (ours) ++g_swallowKill;
    ++g_postingKill;  // (the game's own kill line: into the feed)
    g_feed(event, downed, revived);
    --g_postingKill;
    if (ours) {
        --g_swallowKill;
        if (!Client()) FeedKill(PlayerName(killer), weapon, PlayerName(killed));
    }
    g_feedName = nullptr;
}

// The respawn wait: the player's respawn timer (player +0x26D4, the game time [0x1121300] it runs out at, wrapping at
// 1,800,000,000 ms; set to Mp_respawn_delay_time_ms by the death handling 0xA244A0). Seconds left, or -1.
// (read from the timer itself, not from the loader's own note of the death, which comes once the death camera is
// over: so the countdown is there through the death camera too)
int RespawnSecondsLeft() {
    BYTE* const player = Player();
    if (!player) return -1;
    int left = *reinterpret_cast<const int*>(player + 0x26D4) - *reinterpret_cast<const int*>(0x1121300);
    if (left < -900000000) left += 1800000000;
    if (left > 900000000) left -= 1800000000;
    if (left <= 0 || left > 60000) { g_playerDiedAt = 0; return -1; }
    return (left + 999) / 1000;
}

// ---- Online Anarchy: the host keeps everyone's score and puts it in the Steam lobby's data (the owner's lobby data
// reaches every member); clients read it back and keep nothing of their own (their bots, countdown and limits are the
// host's). Online is a Steam lobby known (none offline); the host is [0x2685128] (0x98FBD0). A player's name is his
// network record's (0x9DCC40, cdecl (player +0x18A8, 0, 0); +0x40, 32 wide characters), as the names over players are.
//   rfa_cfg   "minutes,kills,bots,weapon,difficulty,respawn seconds,compass" (the host's, as the match is launched)
//   rfa_board "match|active|ended|seconds left|minutes|kill limit" then a line a player or bot:
//             "name\tscore\tkills\tdeaths\talive\tbot" (UTF-8)
bool Online();
extern bool g_lan;             // (LAN Anarchy: below, by the lobbies)
void LanPump(bool host);
bool LobbyData(const char* key, std::string& value);
void PutLobbyData(const char* key, const std::string& value);
bool Host() { return *reinterpret_cast<const char*>(0x2685118) == 0 || *reinterpret_cast<const BYTE*>(0x2685128) != 0; }  // (offline too)
bool Client() { return Online() && !Host(); }

using NetPlayerFn = BYTE*(__cdecl*)(DWORD handle, char a, char b);
auto const NetPlayer = reinterpret_cast<NetPlayerFn>(0x9DCC40);
std::wstring PlayerName(const void* human) {
    if (!human) return std::wstring();
    const BYTE* const info = NetPlayer(*reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(human) + 0x18A8), 0, 0);
    if (!info) return std::wstring();
    wchar_t name[33] = {};
    memcpy(name, info + 0x40, 32 * sizeof(wchar_t));
    return name;
}

struct Score { int kills = 0, deaths = 0, suicides = 0; DWORD diedAt = 0; };
std::map<std::wstring, Score> g_remote;  // the host's: the other players', by name
struct Row { std::wstring name; int score = 0, kills = 0, deaths = 0; bool alive = true, bot = false, me = false; int team = -1; };
std::vector<Row> g_rows;                 // a client's: everyone's, from the host
std::string g_boardSeen, g_boardPut, g_cfgSeen;
DWORD g_boardRead = 0, g_boardPutAt = 0;
int g_hostSecondsLeft = -1;
DWORD g_hostSecondsAt = 0;

std::wstring Wide(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (size <= 1) return std::wstring();
    std::wstring out(static_cast<size_t>(size - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &out[0], size);
    return out;
}
std::string Narrow(const std::wstring& text) {
    if (text.empty()) return std::string();
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return std::string();
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, &out[0], size, nullptr, nullptr);
    for (char& c : out) if (c == '\t' || c == '\n' || c == '|') c = ' ';
    return out;
}

std::vector<std::string> Split(const std::string& text, char by) {
    std::vector<std::string> parts(1);
    for (char c : text) {
        if (c == by) parts.emplace_back();
        else parts.back() += c;
    }
    return parts;
}

const wchar_t* SlotName(int slot);
int SecondsLeft();
// Team Anarchy's teams (below, with the sides): a player's by name, a bot's by slot (-1: none, or not Team Anarchy).
int TeamOfPlayer(const std::wstring& name);
int BotTeam(int slot);
int TeamScore(int team);
void StartTeams();

// The host: everyone's score into the lobby (when it changes, or every 5 s for the time left).
void PutBoard() {
    if (!Online() || !Host()) return;
    const DWORD now = GetTickCount();
    std::string text = std::to_string(g_startTick) + "|" + (g_active ? "1" : "0") + "|" + (g_ended ? "1" : "0") + "|" +
                       std::to_string(SecondsLeft()) + "|" + std::to_string(g_minutes) + "|" + std::to_string(g_killLimit) + "\n";
    std::string rows;
    const BYTE* const me = Player();
    rows += Narrow(PlayerName(me)) + "\t" + std::to_string(g_kills) + "\t" + std::to_string(g_kills + g_suicides) + "\t" +
            std::to_string(g_deaths) + "\t" + (g_playerDiedAt ? "0" : "1") + "\t0\t" + std::to_string(TeamOfPlayer(PlayerName(me))) + "\n";
    for (const auto& remote : g_remote) {
        const Score& score = remote.second;
        const bool alive = !score.diedAt || now - score.diedAt > 6000;
        rows += Narrow(remote.first) + "\t" + std::to_string(score.kills - score.suicides) + "\t" + std::to_string(score.kills) +
                "\t" + std::to_string(score.deaths) + "\t" + (alive ? "1" : "0") + "\t0\t" + std::to_string(TeamOfPlayer(remote.first)) + "\n";
    }
    for (int i = 0; i < g_botCount; ++i)
        rows += Narrow(SlotName(i)) + "\t" + std::to_string(g_bots[i].kills) + "\t" + std::to_string(g_bots[i].kills + g_bots[i].suicides) +
                "\t" + std::to_string(g_bots[i].deaths) + "\t" + (g_bots[i].alive ? "1" : "0") + "\t1\t" + std::to_string(BotTeam(i)) + "\n";
    // (the time left alone changes every second: that's sent every 5 s, the rest as it changes)
    const std::string key = std::string(g_active ? "1" : "0") + (g_ended ? "1" : "0") + rows;
    if (key == g_boardPut && now - g_boardPutAt < 5000) return;
    g_boardPut = key;
    g_boardPutAt = now;
    PutLobbyData("rfa_board", text + rows);
}

// ---- The bots on a joiner's screen (2026-12-24): their names over their heads, their camos ----
// A joiner's game has the host's bots as the host's game sends them, but not which bot each is (the slots, their names,
// their camos are the host's loader's). So the host puts where each living bot is in the lobby's data, every 250 ms
// as they move: "rfa_bots" = "slot,x,z;slot,x,z;..." (the object's position, +4), and a joiner matches each slot to
// the nearest of its own NPCs of that slot's character (human +0x4FC, the record character.xtbl's name gives) within
// kBotMatchMetres, keeping it while it stays near. Then the bot is a slot on the joiner's machine too: its name over its
// head (NameTag, in its crosshairs) and its camo (camos::CamoOf: BotCamo by slot).
const float kBotMatchMetres = 6.0f;
std::string g_botsPut;
DWORD g_botsPutAt = 0, g_botsReadAt = 0;
void PutBots() {
    if (!Online() || !Host()) return;
    const DWORD now = GetTickCount();
    if (g_botsPutAt && now - g_botsPutAt < 250) return;
    std::string text;
    for (int i = 0; i < g_botCount; ++i) {
        const void* const bot = BotObject(i);
        if (!bot) continue;
        const float* const at = reinterpret_cast<const float*>(static_cast<const BYTE*>(bot) + 4);
        char one[64];
        snprintf(one, sizeof(one), "%d,%.1f,%.1f;", i, at[0], at[2]);
        text += one;
    }
    if (text == g_botsPut && now - g_botsPutAt < 3000) return;
    g_botsPut = text, g_botsPutAt = now;
    PutLobbyData("rfa_bots", text);
}
void ReadBots() {
    const DWORD now = GetTickCount();
    if (g_botsReadAt && now - g_botsReadAt < 200) return;
    g_botsReadAt = now;
    std::string text;
    if (!LobbyData("rfa_bots", text)) return;
    static DWORD characters[4] = {};
    for (int c = 0; c < 4; ++c)
        if (!characters[c]) characters[c] = infestation_enemies::CharacterByName(kCharacters[c]);
    // the joiner's NPCs (the world's objects that are NPCs), with their characters and where they are
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    BYTE* const* objects = *reinterpret_cast<BYTE* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    if (!objects || objectCount <= 0 || objectCount > 65536) return;
    std::vector<BYTE*> npcs;
    for (int i = 0; i < objectCount; ++i)
        if (objects[i] && NpcOf(objects[i])) npcs.push_back(objects[i]);
    std::set<BYTE*> taken;
    bool seen[kMaxBots] = {};
    for (const std::string& item : Split(text, ';')) {
        const std::vector<std::string> v = Split(item, ',');
        if (v.size() < 3) continue;
        const int slot = atoi(v[0].c_str());
        if (slot < 0 || slot >= g_botCount || slot >= kMaxBots) continue;
        const float x = static_cast<float>(atof(v[1].c_str())), z = static_cast<float>(atof(v[2].c_str()));
        Bot& bot = g_bots[slot];
        BYTE* best = nullptr;
        float bestDistance = kBotMatchMetres * kBotMatchMetres;
        for (BYTE* npc : npcs) {
            if (taken.count(npc) || *reinterpret_cast<const DWORD*>(npc + 0x4FC) != characters[slot % 4]) continue;
            const float* const at = reinterpret_cast<const float*>(npc + 4);
            float d = (at[0] - x) * (at[0] - x) + (at[2] - z) * (at[2] - z);
            if (npc == bot.object) d *= 0.25f;  // (the one it had stays it, unless another is much nearer)
            if (d < bestDistance) bestDistance = d, best = npc;
        }
        if (!best) continue;
        taken.insert(best);
        seen[slot] = true;
        const DWORD handle = *reinterpret_cast<const DWORD*>(best + 0x68);
        bot.alive = true;
        if (bot.handle != handle || bot.object != best) {
            bot.handle = handle;
            bot.object = best;
            NameTag(slot, best);
        }
    }
    for (int i = 0; i < g_botCount && i < kMaxBots; ++i)
        if (!seen[i]) g_bots[i].alive = false;  // (dead, or not near enough to tell: no name, no camo, until it's found again)
}

// A client: the host's settings (all of them, every time: a client's own lobby choices never stand), from the lobby;
// in the lobby too (rfa_anarchy_sync) as well as in the match.
void ReadCfg() {
    std::string cfg;
    if (!LobbyData("rfa_cfg", cfg)) return;
    const std::vector<std::string> v = Split(cfg, ',');
    if (v.size() < 5) return;
    g_minutes = std::max(0, std::min(60, atoi(v[0].c_str())));
    g_killLimit = std::max(0, std::min(100, atoi(v[1].c_str())));
    g_botCount = std::max(0, std::min(kMaxBots, atoi(v[2].c_str())));
    g_weapon = atoi(v[3].c_str());
    if (g_weapon < 0 || g_weapon >= kWeaponCount) g_weapon = 0;
    g_difficulty = std::max(0, std::min(3, atoi(v[4].c_str())));
    if (v.size() >= 6) g_respawnSeconds = std::max(1, std::min(15, atoi(v[5].c_str())));
    if (v.size() >= 7) g_compass = v[6] != "0";
    g_mapVote = v.size() >= 8 && v[7] == "1";
    g_regen = v.size() < 9 || v[8] != "0";
    for (int i = 0; i < 3; ++i) {
        g_slotWeapons[i] = v.size() > static_cast<size_t>(9 + i) ? atoi(v[9 + i].c_str()) : 0;
        if (g_slotWeapons[i] < 0 || g_slotWeapons[i] >= kWeaponCount) g_slotWeapons[i] = 0;
    }
    g_mode = v.size() > 12 ? std::max(0, std::min(3, atoi(v[12].c_str()))) : 0;
    g_botAi = v.size() > 13 ? std::max(0, std::min(4, atoi(v[13].c_str()))) : 0;
    g_pickupAmount = v.size() > 14 ? std::max(0, std::min(4, atoi(v[14].c_str()))) : 2;
    if (cfg != g_cfgSeen) {
        g_cfgSeen = cfg;
        rfa::Log("Anarchy online: the host's settings: %s", cfg.c_str());
    }
}

// The host's settings as rfa_cfg has them, and putting them there: whenever they change, and again every 3 s (so a
// player who joins late, or a LAN message that went missing, still gets them).
std::string SettingsText() {
    return std::to_string(g_minutes) + "," + std::to_string(g_killLimit) + "," + std::to_string(g_botCount) + "," +
           std::to_string(g_weapon) + "," + std::to_string(g_difficulty) + "," + std::to_string(g_respawnSeconds) + "," +
           (g_compass ? "1" : "0") + "," + (g_mapVote ? "1" : "0") + "," + (g_regen ? "1" : "0") + "," +
           std::to_string(g_slotWeapons[0]) + "," + std::to_string(g_slotWeapons[1]) + "," + std::to_string(g_slotWeapons[2]) + "," +
           std::to_string(g_mode) + "," + std::to_string(g_botAi) + "," + std::to_string(g_pickupAmount);
}
std::string g_settingsPut;
DWORD g_settingsPutAt = 0;
void PublishSettings() {
    if (!Online() || !Host()) return;
    const std::string text = SettingsText();
    if (text == g_settingsPut && GetTickCount() - g_settingsPutAt < 3000) return;
    g_settingsPut = text;
    g_settingsPutAt = GetTickCount();
    PutLobbyData("rfa_cfg", text);
}

// A client: the host's settings and everyone's score, from the lobby (twice a second).
void ReadBoard() {
    const DWORD now = GetTickCount();
    if (now - g_boardRead < 500) return;
    g_boardRead = now;
    ReadCfg();
    std::string board;
    if (!LobbyData("rfa_board", board) || board == g_boardSeen) return;
    g_boardSeen = board;
    const std::vector<std::string> lines = Split(board, '\n');
    const std::vector<std::string> head = Split(lines[0], '|');
    if (head.size() < 6) return;
    g_ended = head[2] == "1";
    g_hostSecondsLeft = atoi(head[3].c_str());
    g_hostSecondsAt = now;
    g_minutes = atoi(head[4].c_str()), g_killLimit = atoi(head[5].c_str());
    const std::wstring myName = PlayerName(Player());
    g_rows.clear();
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::vector<std::string> f = Split(lines[i], '\t');
        if (f.size() < 6) continue;
        Row row;
        row.name = Wide(f[0]);
        row.score = atoi(f[1].c_str()), row.kills = atoi(f[2].c_str()), row.deaths = atoi(f[3].c_str());
        row.alive = f[4] == "1", row.bot = f[5] == "1";
        row.team = f.size() > 6 ? atoi(f[6].c_str()) : -1;
        row.me = !row.bot && !myName.empty() && row.name == myName;
        if (row.me && head[1] == "1") g_kills = row.score, g_suicides = row.kills - row.score, g_deaths = row.deaths;
        g_rows.push_back(row);
    }
    if (g_ended && g_active) SaveCareer();  // (a client's: the host ended it)
}

// Everyone else in the match (the scoreboard's rows besides the player's own): online, the other players and the
// bots; offline, the bots.
std::vector<Row> OtherRows() {
    std::vector<Row> rows;
    if (Client()) {
        for (const Row& row : g_rows) if (!row.me) rows.push_back(row);
        return rows;
    }
    if (Online()) {
        const DWORD now = GetTickCount();
        for (const auto& remote : g_remote) {
            Row row;
            row.name = remote.first;
            row.kills = remote.second.kills, row.deaths = remote.second.deaths, row.score = remote.second.kills - remote.second.suicides;
            row.alive = !remote.second.diedAt || now - remote.second.diedAt > 6000;
            row.team = TeamOfPlayer(remote.first);
            rows.push_back(row);
        }
    }
    for (int i = 0; i < g_botCount; ++i) {
        Row row;
        row.name = SlotName(i) ? SlotName(i) : L"";
        row.score = g_bots[i].kills, row.kills = g_bots[i].kills + g_bots[i].suicides, row.deaths = g_bots[i].deaths;
        row.alive = g_bots[i].alive, row.bot = true;
        row.team = BotTeam(i);
        rows.push_back(row);
    }
    return rows;
}

// Weapon camos (cosmetic, bought with Anarchy's salvage), each bought and equipped per weapon:
//  [Anarchy] Camos   those bought, comma-separated: "<weapon>:<camo>" for one weapon (a camo's key alone, as before
//                    camos were per weapon, is every weapon's);
//  [Anarchy] Camo_<weapon>  the camo that weapon shows ("none" none; missing: [Anarchy] Camo, the one camo of before).
// Each camo is shown on the guns in a match (camos::Step, below the Steam lobby code), from a texture pack of its own in
// camos\ beside rfa_mods.ini (tools\camos\make_camos.py makes them, by the same keys); a gun's weapon is told by its
// textures' names (kCamoWeapons' families).
// An animated camo (frames > 0) has that many painted frames in its pack ("rfac_<key>_<frame, two digits>_" + the game's
// name), shown in turn, frameMs each, the same on every gun.
// A level camo (level > 0, LEVEL UNLOCKS) isn't sold: it's every weapon's once the player's Anarchy level reaches it
// (the XP screen after the match shows it as the level's unlock).
struct Camo { const char* key; const char* label; const char* section; int price; int frames; int frameMs; int level; };
const Camo kCamos[] = {
    {"woodland", "WOODLAND", "CLASSIC", 1500}, {"desert", "DESERT", "CLASSIC", 1500}, {"urban", "URBAN", "CLASSIC", 2000},
    {"arctic", "ARCTIC", "CLASSIC", 2000}, {"digital", "DIGITAL", "CLASSIC", 3000}, {"red_tiger", "RED TIGER", "CLASSIC", 4000},
    {"gold", "GOLD", "CLASSIC", 5000},
    {"tiger_stripe", "TIGER STRIPE", "PATTERNS", 2500}, {"hex", "HEX", "PATTERNS", 3000}, {"splinter", "SPLINTER", "PATTERNS", 2500},
    {"carbon_fiber", "CARBON FIBER", "PATTERNS", 4000}, {"blood_red", "BLOOD RED", "PATTERNS", 4000}, {"ocean", "OCEAN", "PATTERNS", 3000},
    {"glacier", "GLACIER", "MATERIALS", 3500}, {"bedrock", "BEDROCK", "MATERIALS", 3000}, {"brushed_steel", "BRUSHED STEEL", "MATERIALS", 4000},
    {"rusted_plate", "RUSTED PLATE", "MATERIALS", 3000},
    {"neon", "NEON PULSE", "ANIMATED", 6000, 12, 90}, {"glitch", "DIGITAL GLITCH", "ANIMATED", 7000, 12, 80},
    {"lava", "FLOWING LAVA", "ANIMATED", 8000, 12, 120},
    {"caution", "CAUTION", "LEVEL UNLOCKS", 0, 0, 0, 5}, {"mars_dust", "MARS DUST", "LEVEL UNLOCKS", 0, 0, 0, 10},
    {"circuit", "CIRCUIT", "LEVEL UNLOCKS", 0, 0, 0, 15}, {"dragon_scale", "DRAGON SCALE", "LEVEL UNLOCKS", 0, 0, 0, 20},
    {"chrome", "CHROME", "LEVEL UNLOCKS", 0, 0, 0, 30}, {"aurora", "AURORA", "LEVEL UNLOCKS", 0, 12, 100, 50}};
const int kCamoCount = sizeof(kCamos) / sizeof(kCamos[0]);
// The weapons a camo is bought for: the key in rfa_mods.ini, the name shown, and the start of its colour maps' names (the
// held view's and the third-person view's).
struct CamoWeapon { const char* key; const char* label; const char* family; const char* family2; };
const CamoWeapon kCamoWeapons[] = {
    {"magnet_gun", "MAGNET GUN", "player_magnet_gun", nullptr}, {"assault_rifle", "ASSAULT RIFLE", "ppr_", nullptr},
    {"shotgun", "SHOTGUN", "rf_shotgun", nullptr}, {"pistol", "PISTOL", "bullet_pistol", nullptr},
    {"enforcer", "ENFORCER", "rf_enforcer", nullptr}, {"smg", "SMG", "pp_smg", nullptr},
    {"nano_rifle", "NANO RIFLE", "nano_rifle", nullptr}, {"rail_driver", "RAIL DRIVER", "rail_driver", nullptr},
    {"plasma_beam", "PLASMA BEAM", "plasma_beam", nullptr}, {"plasma_thrower", "PLASMA THROWER", "plasma_thrower", nullptr},
    {"charge_cannon", "CHARGE CANNON", "ppcr", nullptr}, {"rocket_launcher", "ROCKET LAUNCHER", "rocket_launcher", nullptr},
    {"remote_charges", "REMOTE CHARGES", "rc_launcher", "remote_charge"}, {"arc_welder", "ARC WELDER", "chain_lighting_gun", nullptr},
    {"gravitic_imploder", "GRAVITIC IMPLODER", "grav_implod", nullptr}, {"marauder_shotgun", "MARAUDER SHOTGUN", "mar_shotgun", nullptr},
    {"grenade_launcher", "GRENADE LAUNCHER", "marl_gl", nullptr}, {"nano_launcher", "NANO LAUNCHER", "mar_nano_gl", nullptr},
    {"sledgehammer", "SLEDGEHAMMER", "pwmaul", nullptr}, {"mr_toots", "MR. TOOTS", "ch_unicorn", nullptr}};
const int kCamoWeaponCount = sizeof(kCamoWeapons) / sizeof(kCamoWeapons[0]);
int g_camoEquipped[kCamoWeaponCount];  // each weapon's camo (-1 none), as rfa_mods.ini has it
bool g_camoEquippedRead = false;
SRWLOCK g_camoLock = SRWLOCK_INIT;

std::string IniString(const wchar_t* key) {
    wchar_t text[2048] = {};
    GetPrivateProfileStringW(L"Anarchy", key, L"", text, 2048, rfa::IniPath().c_str());
    return Narrow(text);
}
int CamoIndex(const std::string& key) {
    for (int i = 0; i < kCamoCount; ++i)
        if (key == kCamos[i].key) return i;
    return -1;
}
int CamoWeaponIndex(const std::string& key) {
    for (int i = 0; i < kCamoWeaponCount; ++i)
        if (key == kCamoWeapons[i].key) return i;
    return -1;
}
// [Anarchy] Camos, read again at most every half second (it's asked for every gun, every moment, in a match).
// (g_ownedAt 0: read it again now, as after a purchase)
std::vector<std::string> g_owned;
int g_ownedLevel = 1;  // (the player's Anarchy level, read with them: the level camos)
DWORD g_ownedAt = 0;
SRWLOCK g_ownedLock = SRWLOCK_INIT;
std::vector<std::string> OwnedCamos(int* level = nullptr) {
    AcquireSRWLockExclusive(&g_ownedLock);
    if (!g_ownedAt || GetTickCount() - g_ownedAt > 500) {
        g_owned = Split(IniString(L"Camos"), ','), g_ownedAt = GetTickCount() | 1;
        g_ownedLevel = LevelOf(CareerValue(L"XP"));
    }
    std::vector<std::string> copy = g_owned;
    if (level) *level = g_ownedLevel;
    ReleaseSRWLockExclusive(&g_ownedLock);
    return copy;
}
void OwnedCamosChanged() {
    AcquireSRWLockExclusive(&g_ownedLock);
    g_ownedAt = 0;
    ReleaseSRWLockExclusive(&g_ownedLock);
}
// Whether the camo's bought for the weapon (weapon -1: for every weapon, as camos were bought before).
bool CamoOwned(int weapon, int camo) {
    if (camo < 0 || camo >= kCamoCount) return false;
    if (kCamos[camo].level > 0) {  // (a level camo: every weapon's from that level; or given early, by the test unlock)
        int level = 1;
        const std::vector<std::string> owned = OwnedCamos(&level);
        if (level >= kCamos[camo].level) return true;
        for (const std::string& key : owned)
            if (key == kCamos[camo].key) return true;
        return false;
    }
    const std::string mine = weapon >= 0 && weapon < kCamoWeaponCount ? std::string(kCamoWeapons[weapon].key) + ":" + kCamos[camo].key : "";
    for (const std::string& key : OwnedCamos())
        if (key == kCamos[camo].key || (!mine.empty() && key == mine)) return true;
    return false;
}
void ReadEquipped() {  // (g_camoLock held)
    if (g_camoEquippedRead) return;
    g_camoEquippedRead = true;
    const std::string old = IniString(L"Camo");  // (the one camo of before: every weapon's not set otherwise)
    for (int w = 0; w < kCamoWeaponCount; ++w) {
        const std::string key = IniString((L"Camo_" + Wide(kCamoWeapons[w].key)).c_str());
        g_camoEquipped[w] = CamoIndex(key.empty() ? old : key);
    }
}
int CamoEquipped(int weapon) {
    if (weapon < 0 || weapon >= kCamoWeaponCount) return -1;
    AcquireSRWLockExclusive(&g_camoLock);
    ReadEquipped();
    const int camo = g_camoEquipped[weapon];
    ReleaseSRWLockExclusive(&g_camoLock);
    return camo >= 0 && CamoOwned(weapon, camo) ? camo : -1;
}
void EquipCamo(int weapon, int camo) {
    if (weapon < 0 || weapon >= kCamoWeaponCount) return;
    if (camo < 0 || camo >= kCamoCount) camo = -1;
    const std::string key = camo >= 0 ? kCamos[camo].key : "none";
    WritePrivateProfileStringW(L"Anarchy", (L"Camo_" + Wide(kCamoWeapons[weapon].key)).c_str(), Wide(key).c_str(), rfa::IniPath().c_str());
    AcquireSRWLockExclusive(&g_camoLock);
    ReadEquipped();
    g_camoEquipped[weapon] = camo;
    ReleaseSRWLockExclusive(&g_camoLock);
    rfa::Log("Anarchy: camo %s equipped on the %s", key.c_str(), kCamoWeapons[weapon].key);
}
// What's equipped, for the other players: "<weapon>=<camo>,..." (the weapons with one).
std::string EquippedText() {
    std::string text;
    for (int w = 0; w < kCamoWeaponCount; ++w) {
        const int camo = CamoEquipped(w);
        if (camo >= 0) text += std::string(text.empty() ? "" : ",") + kCamoWeapons[w].key + "=" + kCamos[camo].key;
    }
    return text.empty() ? "none" : text;
}
// A name by its letters and digits alone, lower case: the lobby's carry bytes of the game's own in them (seen
// 2026-12-23: "\x80\xaaNot \xaaPark\ner" for "Not Parker"; a byte that isn't UTF-8 comes through Wide as 0xFFFD).
std::wstring NameKey(const std::wstring& name) {
    std::wstring key;
    for (wchar_t c : name) {
        if (c < 128 ? !iswalnum(c) : (c == 0xFFFD || iswspace(c))) continue;
        key += static_cast<wchar_t>(towlower(c));
    }
    return key;
}

// The last match's scores, everyone's (the player's own first), kept as it ends (SaveCareer: the host's or offline End,
// a client's when the host's board says it ended): the lobby shows them beside each player and bot afterwards
// (rfa_anarchy_last_match).
std::vector<Row> g_lastMatch;
void TakeLastMatch() {
    std::vector<Row> rows;
    Row me;
    me.name = PlayerName(Player());
    me.score = g_kills, me.kills = g_kills + g_suicides, me.deaths = g_deaths, me.me = true;
    me.team = TeamOfPlayer(me.name);
    if (!me.name.empty()) rows.push_back(me);
    for (const Row& row : OtherRows()) rows.push_back(row);
    g_lastMatch = rows;
    if (!me.name.empty()) {
        bool won = true;
        for (const Row& row : rows)
            if (!row.me && row.score > me.score) won = false;
        if (Teams()) {  // (the team modes: the team's score against the other's)
            const int mine = TeamOfPlayer(me.name);
            won = (mine == 0 || mine == 1) && TeamScore(mine) > TeamScore(1 - mine);
        }
        g_matchEndXp = kXpPerMatch + (won ? kXpPerWin : 0);
        g_matchWon = won;
        Award(g_matchEndXp, 0, won ? "won the match" : "finished the match");
        WritePrivateProfileStringW(L"Anarchy", L"Name", me.name.c_str(), rfa::IniPath().c_str());  // (rfa_anarchy_is_me)
    }
    rfa::Log("Anarchy: the match's scores kept for the lobby (%u row(s); the player's as \"%s\")", static_cast<unsigned>(rows.size()),
             Narrow(me.name).c_str());
}

// Who last hurt each player, and when (players only, by another player): a death that names no killer (a bleed-out, a
// fall, an explosion that lost track) within kLastHitMs of it is that player's kill. Hits go to the human damage
// 0x85E0C0 (cdecl, the damage record: +0 the one hurt, +4 who hurt him; it answers the damage done, on the FPU); its
// start is guerrilla_vehicles' to hook, so it's the calls that are taken here: a shot's or a blow's (0x87BF50's, at
// 0x87BFC7) and a thrown object's (0x872B90's, at 0x873173), each still going to 0x85E0C0 (and whatever hooks it).
struct LastHit { void* by = nullptr; DWORD at = 0; };
std::map<void*, LastHit> g_lastHit;
const DWORD kLastHitMs = 10000;
using DamageFn = float(__cdecl*)(DWORD* record);
DamageFn const g_damage = reinterpret_cast<DamageFn>(0x85E0C0);
std::wstring WeaponOfHuman(const void* human);  // (above: the kill feed's)
extern bool g_rfgOn;
float __cdecl DamageHook(DWORD* record) {
    if (g_on && record && record[0] && record[1] && record[0] != record[1] &&
        PlayerOf(reinterpret_cast<void*>(record[0])) && PlayerOf(reinterpret_cast<void*>(record[1])))
        g_lastHit[reinterpret_cast<void*>(record[0])] = {reinterpret_cast<void*>(record[1]), GetTickCount()};
    const float done = g_damage(record);
    // (the damage the player's hits really do, while Guerrilla's is on: the first 40, to check the time to kill)
    // (and any hit of 150 or more, whoever's: what kills in one or two)
    static int told = 0, toldBig = 0;
    if (g_on && g_rfgOn && record && record[1] && record[0] != record[1]) {
        void* const by = reinterpret_cast<void*>(record[1]);
        const bool mine = by == Player();
        if ((mine && told < 40) || (done >= 150.0f && toldBig < 60)) {
            ++(mine && told < 40 ? told : toldBig);
            rfa::Log("Weapon damage: %s %ls hit %s for %.1f", mine ? "the player's" : (NpcOf(by) ? "a bot's" : "a player's"),
                     WeaponOfHuman(by).c_str(), reinterpret_cast<void*>(record[0]) == Player() ? "the player" :
                     (NpcOf(reinterpret_cast<void*>(record[0])) ? "a bot" : "a player"), done);
        }
    }
    return done;
}

void __cdecl Died(DWORD* event) {
    if (g_on && g_active && event && !event[1] && event[0]) {
        const auto hit = g_lastHit.find(reinterpret_cast<void*>(event[0]));
        if (hit != g_lastHit.end() && GetTickCount() - hit->second.at < kLastHitMs) {
            event[1] = reinterpret_cast<DWORD>(hit->second.by);  // (the kill is his)
            rfa::Log("Anarchy: a death with no killer goes to the player who last hurt him");
        }
    }
    if (event && event[0]) g_lastHit.erase(reinterpret_cast<void*>(event[0]));
    if (g_on && g_active && event && Client()) {
        // (a client keeps no score: the host's comes in the lobby's data; only the respawn wait is its own)
        void* const killed = reinterpret_cast<void*>(event[0]);
        if (killed && killed == Player()) {
            g_playerDiedAt = GetTickCount();
            if (AnySlotWeapon()) GiveAfterRespawn();  // (a client's weapon is his own to give)
        }
    } else if (g_on && g_active && event) {
        void* const killed = reinterpret_cast<void*>(event[0]);
        void* const killer = reinterpret_cast<void*>(event[1]);
        const bool killerIsPlayer = killer && PlayerOf(killer) && killer == Player();
        const bool killerIsRemote = killer && killer != killed && PlayerOf(killer) && killer != Player();
        const int killerSlot = (killer && killer != killed && NpcOf(killer)) ? SlotOf(killer) : -1;
        if (killed && NpcOf(killed)) {
            const int slot = SlotOf(killed);
            const std::wstring remoteKiller = killerIsRemote ? PlayerName(killer) : std::wstring();
            PostBotDeath(SlotName(slot), killerSlot >= 0 && killerSlot != slot ? SlotName(killerSlot) : (killerIsRemote ? remoteKiller.c_str() : nullptr),
                         killerIsPlayer, killer && killer != killed ? WeaponOfHuman(killer) : std::wstring());
            if (slot >= 0) {
                Bot& bot = g_bots[slot];
                bot.alive = false;
                bot.handle = 0;
                bot.object = nullptr;
                if (!g_ended) {
                    ++bot.deaths;
                    if (!killer || killer == killed) ++bot.suicides, --bot.kills;
                    bot.due = GetTickCount() + kRespawnMs;
                }
            }
            if (!g_ended) {
                if (killerIsPlayer) ++g_kills;
                if (killerIsRemote) ++g_remote[PlayerName(killer)].kills;
                if (killerSlot >= 0) ++g_bots[killerSlot].kills;
            }
            if (killerSlot >= 0) Say(killerSlot, kLineAttack);  // (a taunt)
            if (killerSlot >= 0)  // (which bot, and whether they share a side: bots past the third do, hostile all the same)
                rfa::Log("Anarchy: bot %d died (bot %d%s)", slot + 1, killerSlot + 1,
                         slot >= 0 && SideOf(slot) == SideOf(killerSlot) ? ", its own side" : "");
            else
                rfa::Log("Anarchy: bot %d died (%s)", slot + 1, killerIsPlayer ? "the player" : killerIsRemote ? "another player" : "no one");
            // (on to Infestation's own too, as for an NPC the console made: it only notes it isn't one of its troops)
        }
        if (killed && PlayerOf(killed) && killed == Player()) {
            g_playerDiedAt = GetTickCount();
            rfa::Log("Anarchy: the player died (%s); respawn in %d s (timer %d, game time %d)",
                     !killer ? "no killer" : killer == killed ? "himself" : killerIsRemote ? "killed by another player" : killerSlot >= 0 ? "killed by a bot"
                     : "killed by something else", RespawnSecondsLeft(),
                     *reinterpret_cast<const int*>(static_cast<const BYTE*>(killed) + 0x26D4), *reinterpret_cast<const int*>(0x1121300));
        } else if (killed && PlayerOf(killed) && !Online()) {
            rfa::Log("Anarchy: a player died who isn't [0x2271490] (%p, the player %p)", killed, static_cast<void*>(Player()));
        } else if (killed && PlayerOf(killed) && !g_ended) {
            // Online: another player died (killed by the host, another player, a bot, or himself)
            Score& score = g_remote[PlayerName(killed)];
            ++score.deaths;
            score.diedAt = GetTickCount();
            if (!killer || killer == killed) ++score.suicides;
            if (killerSlot >= 0) ++g_botKills, ++g_bots[killerSlot].kills, Say(killerSlot, kLineAttack);
            if (killerIsPlayer) ++g_kills;
            if (killerIsRemote) ++g_remote[PlayerName(killer)].kills;
            rfa::Log("Anarchy online: a player died (%s)", !killer ? "no killer: a fall, a bleed-out" : killer == killed ? "himself"
                     : killerIsPlayer ? "killed by the host" : killerIsRemote ? "killed by another player" : killerSlot >= 0 ? "killed by a bot"
                     : "killed by something else");
        }
        if (killed && PlayerOf(killed) && killed == Player() && !g_ended) {
            ++g_deaths;
            if (killerSlot >= 0) ++g_botKills, ++g_bots[killerSlot].kills, Say(killerSlot, kLineAttack);
            // RFG's rule (MENU_ANARCHY_INFO_2): self-inflicted deaths subtract from your score
            if (killerIsRemote) ++g_remote[PlayerName(killer)].kills;
            if (!killer || killer == killed) {
                --g_kills;
                ++g_suicides;
                rfa::Log("Anarchy: the player killed himself (%d kill(s))", g_kills);
            }
            if (AnySlotWeapon()) GiveAfterRespawn();
        }
        if (!g_ended && g_killLimit > 0 && g_mode == 1) {  // (Team Anarchy: a team's score)
            if (TeamScore(0) >= g_killLimit) End("Red reached the kill limit");
            else if (TeamScore(1) >= g_killLimit) End("Blue reached the kill limit");
        }
        if (!g_ended && g_killLimit > 0 && g_mode == 0) {
            if (g_kills >= g_killLimit) End("the kill limit");
            for (const auto& remote : g_remote)
                if (!g_ended && remote.second.kills - remote.second.suicides >= g_killLimit) End("another player reached the kill limit");
            for (int i = 0; i < g_botCount && !g_ended; ++i)
                if (g_bots[i].kills >= g_killLimit) End("a bot reached the kill limit");
        }
    }
    InfestationDied(event);
}

// Team dispositions: a 5x5 matrix of ints (0 hostile .. 4 allied) at 0x21DC8D0, set through 0x8A03A0 (cdecl: team 1,
// team 2, disposition, both ways), as the console's set_team_dispositions sets it. In Anarchy every side is hostile to
// every other; the game's own are kept and put back when Anarchy is turned off.
using DispositionFn = void(__cdecl*)(int team1, int team2, int disposition, char both);
auto const SetDisposition = reinterpret_cast<DispositionFn>(0x8A03A0);
int* const kDispositions = reinterpret_cast<int*>(0x21DC8D0);
int g_savedDispositions[25];
bool g_dispositionsSaved = false;

using SideChangedFn = void(__cdecl*)(int side);
auto const SideChanged = reinterpret_cast<SideChangedFn>(0x433CC0);
void SidesHostileToThemselves() {
    for (int a = 0; a < 5; ++a)
        if (a != 2 && kDispositions[a * 5 + a] != 0) {
            kDispositions[a * 5 + a] = 0;
            SideChanged(a);
        }
}

void Dispositions(bool anarchy) {
    const BYTE start[] = {0x55, 0x8B, 0xEC, 0x83, 0x7D, 0x08, 0xFF};
    if (memcmp(reinterpret_cast<const void*>(0x8A03A0), start, sizeof(start)) != 0) return;
    if (anarchy) {
        if (!g_dispositionsSaved) {
            memcpy(g_savedDispositions, kDispositions, sizeof(g_savedDispositions));
            g_dispositionsSaved = true;
        }
        for (int a = 0; a < 5; ++a)
            for (int b = a + 1; b < 5; ++b)
                if (a != 2 && b != 2) SetDisposition(a, b, 0, 1);  // (2, the neutral side, is left as it is)
        // A side with itself too (the players are all one side; with more than three bots, bots share a side). The game's
        // setter won't (0x8A03A0 refuses a side with itself), so the players stayed allies: multiplayer's damage gives
        // none between allies (0x85E0C0, through 0x46FE80), friendly fire or not (dep173). Written straight into the
        // matrix, then each side's members told as the setter tells them (0x433CC0, cdecl, the side).
        SidesHostileToThemselves();
    } else if (g_dispositionsSaved) {
        for (int a = 0; a < 5; ++a)
            for (int b = a; b < 5; ++b)
                SetDisposition(a, b, g_savedDispositions[a * 5 + b], 0), SetDisposition(b, a, g_savedDispositions[b * 5 + a], 0);
        for (int a = 0; a < 5; ++a)
            if (kDispositions[a * 5 + a] != g_savedDispositions[a * 5 + a]) {
                kDispositions[a * 5 + a] = g_savedDispositions[a * 5 + a];
                SideChanged(a);
            }
        g_dispositionsSaved = false;
    }
}

// The scoreboard: while Tab (or a gamepad's Back) is held in the match, the results screen (ui_mp_postgame, the
// interface manager's screen 0x20; pushed 0x58C040 / popped 0x58C100 / up 0x58C5A0, each thiscall on 0x135CE10 with
// the screen) is up as a scoreboard (rfa_anarchy_scoreboard tells its script so: no buttons, every player and bot).
using ScreenFn = void(__thiscall*)(void* manager, int screen);
using ScreenUpFn = bool(__thiscall*)(void* manager, int screen);
auto const ScreenPush = reinterpret_cast<ScreenFn>(0x58C040);
auto const ScreenPop = reinterpret_cast<ScreenFn>(0x58C100);
auto const ScreenUp = reinterpret_cast<ScreenUpFn>(0x58C5A0);
void* const kInterface = reinterpret_cast<void*>(0x135CE10);
const int kResultsScreen = 0x20;
bool g_board = false;
int g_boardScroll = 0;  // the scoreboard's first row shown (up / down while it's held)

struct PadState { DWORD packet; WORD buttons; BYTE leftTrigger, rightTrigger; SHORT lx, ly, rx, ry; };
using PadFn = DWORD(WINAPI*)(DWORD user, PadState* state);

PadFn ThePad() {
    static PadFn pad = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        for (const char* name : {"xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll"})
            if (HMODULE module = GetModuleHandleA(name))
                if ((pad = reinterpret_cast<PadFn>(GetProcAddress(module, "XInputGetState"))) != nullptr) break;
    }
    return pad;
}

WORD PadButtons() {
    WORD buttons = 0;
    if (PadFn pad = ThePad())
        for (DWORD user = 0; user < 4; ++user) {
            PadState state = {};
            if (pad(user, &state) == 0) buttons |= state.buttons;
        }
    return buttons;
}

bool GameFocused() {
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

bool ScoreboardHeld() {
    if (!GameFocused()) return false;
    return (GetAsyncKeyState(VK_TAB) & 0x8000) || (PadButtons() & 0x0020);  // (XINPUT_GAMEPAD_BACK)
}

// Up / down (arrow keys, W / S, the D-pad) scroll the held scoreboard a row at a time, repeating while held.
void ScrollScoreboard() {
    static int held = 0;
    static DWORD next = 0;
    const WORD buttons = PadButtons();
    const bool up = (GetAsyncKeyState(VK_UP) & 0x8000) || (GetAsyncKeyState('W') & 0x8000) || (buttons & 0x0001);
    const bool down = (GetAsyncKeyState(VK_DOWN) & 0x8000) || (GetAsyncKeyState('S') & 0x8000) || (buttons & 0x0002);
    const int direction = up == down ? 0 : (up ? -1 : 1);
    const DWORD now = GetTickCount();
    if (direction == 0) { held = 0; return; }
    if (direction == held && static_cast<int>(now - next) < 0) return;
    next = now + (direction == held ? 120 : 350);
    held = direction;
    const int most = std::max(0, g_botCount + 1 - 8);  // (eight rows shown: RFA_BOARD_ROWS)
    g_boardScroll = std::max(0, std::min(most, g_boardScroll + direction));
}

// The death screen (ui_mp_death_spectate, the interface manager's screen 0x24): Infestation shows none when the player
// dies and comes back (dep148: the respawn countdown never showed), so in Anarchy it's up through the respawn wait, with
// its countdown (the wave start timer's) counting it down, and taken away once the player is back.
const int kDeathScreen = 0x24;
bool g_deathScreen = false;

// While the death camera runs the interface manager holds pushed screens back (0x58A890: they wait while it's
// between screens), so the death screen comes only as the camera ends; and the HUD hides all but its subtitle line
// (ui_hud's hud_hide: everything but "subtitles"). So until the death screen is up the countdown is the subtitle:
// its text at 0x135F880 (wide, 0x300 at most), shown while [0x135F874] (and the Subtitles option [0x135FE80]) are on;
// [0x135F878] a time (ms) the game's subtitle step (0x5A0DD0) turns into its timer; [0x135FE84] its colour, [0x135F870]
// a radio portrait (none). (Drawing text straight on the screen from here crashed the game, dep158.)
wchar_t* const kSubtitle = reinterpret_cast<wchar_t*>(0x135F880);
BYTE* const kSubtitleOn = reinterpret_cast<BYTE*>(0x135F874);
BYTE* const kSubtitlesOption = reinterpret_cast<BYTE*>(0x135FE80);
int g_savedSubtitlesOption = -1;
bool g_subtitleOurs = false;

void RespawnSubtitle(int seconds) {
    if (seconds > 0) {
        if (g_savedSubtitlesOption < 0) g_savedSubtitlesOption = *kSubtitlesOption;
        *kSubtitlesOption = 1;
        swprintf(kSubtitle, 64, L"RESPAWN IN %d", seconds);
        *reinterpret_cast<int*>(0x135F878) = 1200;   // (kept going: set again each frame)
        *reinterpret_cast<DWORD*>(0x135FE84) = 0;
        *reinterpret_cast<DWORD*>(0x135F870) = 0;
        *kSubtitleOn = 1;
        if (!g_subtitleOurs) rfa::Log("Anarchy: the respawn countdown on the subtitle line");
        g_subtitleOurs = true;
    } else if (g_subtitleOurs) {
        g_subtitleOurs = false;
        kSubtitle[0] = 0;
        *kSubtitleOn = 0;
        *reinterpret_cast<int*>(0x135F878) = 0;
        if (g_savedSubtitlesOption >= 0) *kSubtitlesOption = static_cast<BYTE>(g_savedSubtitlesOption);
        g_savedSubtitlesOption = -1;
    }
}

int g_shownSeconds = 0;

DWORD g_deathScreenLate = 0;  // (until when a death screen that comes late, after the respawn, is taken away)
void DeathScreen(int state) {
    const int left = RespawnSecondsLeft();
    const bool waiting = state == 2 && g_active && !g_ended && !g_board && left > 0;
    if (waiting) {
        // (the subtitle line only: the death screen itself came only after the death camera, so it showed for a moment
        // after the respawn, dep162)
        if (!g_deathScreen) rfa::Log("Anarchy: respawn countdown (%d s)", left);
        g_deathScreen = true;
        RespawnSubtitle(left);
        g_shownSeconds = left;  // (silent: the countdown's blips were taken out, dep181)
    } else if (g_deathScreen) {
        g_shownSeconds = 0;
        RespawnSubtitle(0);
        g_deathScreen = false;
        g_deathScreenLate = GetTickCount() + 4000;
        if (ScreenUp(kInterface, kDeathScreen)) ScreenPop(kInterface, kDeathScreen);
    } else if (g_deathScreenLate && static_cast<int>(GetTickCount() - g_deathScreenLate) < 0) {
        if (ScreenUp(kInterface, kDeathScreen)) {
            ScreenPop(kInterface, kDeathScreen);
            g_deathScreenLate = 0;
        }
    } else {
        g_deathScreenLate = 0;
    }
}

void CloseScoreboard() {
    if (!g_board) return;
    g_board = false;
    if (ScreenUp(kInterface, kResultsScreen)) ScreenPop(kInterface, kResultsScreen);
}

void Scoreboard(int state) {
    const bool held = state == 2 && g_active && !g_ended && ScoreboardHeld();
    if (held && g_board) ScrollScoreboard();
    static bool wasHeld = false;
    static DWORD pushedAt = 0;
    static int told = 0;
    if (held != wasHeld && told < 40) {  // (dep289: the scoreboard didn't come up; what happens, said)
        ++told;
        rfa::Log("Scoreboard: %s (shown %d, the results screen up %d)", held ? "held" : "let go", g_board ? 1 : 0,
                 ScreenUp(kInterface, kResultsScreen) ? 1 : 0);
    }
    wasHeld = held;
    if (g_board && pushedAt && GetTickCount() - pushedAt > 700) {
        if (told < 40) ++told, rfa::Log("Scoreboard: 0.7 s after it was asked for, the results screen is %s", ScreenUp(kInterface, kResultsScreen) ? "up" : "NOT up");
        pushedAt = 0;
    }
    if (held && !g_board && !ScreenUp(kInterface, kResultsScreen)) {
        g_board = true;
        g_boardScroll = 0;
        ScreenPush(kInterface, kResultsScreen);
        pushedAt = GetTickCount();
    } else if (!held) {
        CloseScoreboard();
    }
}

// The bots' aim scales with BOT DIFFICULTY: a character's aim error (character.xtbl's AimErrorPct / 100, a float at
// the character record's +0x78, read by 0x886840; 1.0 for the multiplayer characters, the worst) set for the match on
// the four bot characters' records, and put back when Anarchy is turned off.
float g_savedAim[4] = {};
bool g_aimSaved = false;

void BotAim(bool anarchy) {
    static const float kAim[] = {0.85f, 0.45f, 0.22f, 0.08f};  // casual, normal, hard, insane (dep287: sharper)
    for (int i = 0; i < 4; ++i) {
        BYTE* const character = reinterpret_cast<BYTE*>(g_members[i].character);
        if (!character) continue;
        float* const aim = reinterpret_cast<float*>(character + 0x78);
        if (anarchy) {
            if (!g_aimSaved) g_savedAim[i] = *aim;
            *aim = kAim[std::max(0, std::min(3, g_difficulty))];
        } else if (g_aimSaved) {
            *aim = g_savedAim[i];
        }
    }
    if (anarchy && g_members[0].character) g_aimSaved = true;
    if (!anarchy) g_aimSaved = false;
}

// BOT AI: how the bots fight, one of ai_properties.xtbl's profiles (the character record's +0x24C, its AI profile, set
// by the character table's reading 0x886840 from the profile by name, 0x426320: cdecl (name) -> the profile, 0 none)
// put on the four bot characters' records for the match, and put back with BotAim's: 0 the characters' own; 1 SOLDIER
// "Grunt" (runs and guns, never reloads, leaps at you, taunts, reacts on first sight); 2 TACTICAL "Officer" (moves to
// better cover in a fight, dodges when hurt, fires while advancing); 3 CULTIST "Cultist" (as the campaign's cultists:
// repositions, dodges, chases while shooting from 15-25 m); 4 MIXED (each character its own of the three).
void* g_savedAi[4] = {};
bool g_aiSaved = false;
using AiProfileFn = void*(__cdecl*)(const char* name);
void BotAi(bool anarchy) {
    static int ok = -1;
    if (ok == -1) {
        const BYTE start[] = {0x55, 0x8B, 0xEC, 0x51, 0x8B, 0x45, 0x08, 0x50, 0xE8};
        ok = memcmp(reinterpret_cast<const void*>(0x427B30), start, sizeof(start)) == 0 ? 1 : 0;
        if (!ok) rfa::Log("Anarchy: the AI profiles' code (0x00427B30) isn't as expected; BOT AI does nothing");
    }
    if (ok != 1) return;
    static const char* const kProfiles[3] = {"Grunt", "Officer", "Cultist"};
    const AiProfileFn find = reinterpret_cast<AiProfileFn>(0x426320);
    for (int i = 0; i < 4; ++i) {
        BYTE* const character = reinterpret_cast<BYTE*>(g_members[i].character);
        if (!character) continue;
        void** const profile = reinterpret_cast<void**>(character + 0x24C);
        if (anarchy) {
            if (!g_aiSaved) g_savedAi[i] = *profile;
            *profile = g_savedAi[i];
            const int pick = g_botAi == 4 ? i % 3 : g_botAi - 1;
            if (pick >= 0 && pick < 3) {
                if (void* wanted = find(kProfiles[pick])) *profile = wanted;
                else rfa::Log("Anarchy: BOT AI: ai_properties.xtbl has no \"%s\"", kProfiles[pick]);
            }
        } else if (g_aiSaved) {
            *profile = g_savedAi[i];
        }
    }
    if (anarchy && g_members[0].character) {
        if (!g_aiSaved) rfa::Log("Anarchy: BOT AI %d (the characters' own profiles %p %p %p %p)", g_botAi, g_savedAi[0], g_savedAi[1], g_savedAi[2], g_savedAi[3]);
        g_aiSaved = true;
    }
    if (!anarchy) g_aiSaved = false;
}

void BallotUsed();  // (below: the lobby's map vote is over once a match starts)
void ResetHits();  // (below: a joiner's hits on players, RelayHits)
void RelayHits();
void InstallHitSlot();
bool g_botJoined[kMaxBots] = {};  // (the match's "<bot> connected" lines posted: each bot's first spawn)
void DcStart();  // (below: Damage Control)
void RfgDamage(bool on);  // (below: Guerrilla's multiplayer damage)
void StartMatch() {
    BallotUsed();
    ResetHits();
    for (bool& joined : g_botJoined) joined = false;
    g_active = true;
    g_ended = false;
    g_endReason = "";
    RfgDamage(true);  // (Guerrilla's multiplayer damage while it plays; FlagItemsGone puts Armageddon's back)
    g_feedSeen = -1, g_feedText.clear(), g_feedLines.clear();  // (the kill feed's relay: this match's lines)
    g_startTick = GetTickCount();
    g_careerSaved = false;
    g_kills = g_deaths = g_botKills = g_suicides = 0;
    g_paidKills = 0;
    g_matchXp = 0;
    g_matchKillXp = g_matchEndXp = g_matchReward = 0;
    camos::ClearMatchUnlocks();
    g_matchWon = false;
    g_xpScreenShown = false;
    g_remote.clear();
    g_boardPut.clear();
    g_trail.clear();
    g_playerDiedAt = 0;
    for (int i = 0; i < kMaxBots; ++i) g_bots[i] = {0, g_startTick + 2000 + 700 * static_cast<DWORD>(i), false, 0, 0, 0, {0, 0, 0}, nullptr};
    g_chatterAt = g_startTick + 15000;
    g_saidLogged = 0;
    g_giveAt[0] = AnySlotWeapon() ? g_startTick + 1500 : 0;
    g_giveAt[1] = AnySlotWeapon() ? g_startTick + 6000 : 0;
    if (CodeOk()) Dispositions(true);
    StartTeams();
    DcStart();  // (Damage Control: its points)
    RespawnTime(true);
    if (CodeOk() && !Client() && MakeSquads()) BotAim(true), BotAi(true);  // (the characters' records: MakeSquads finds them; a client's bots are the host's)
    rfa::Log("Anarchy: the match starts (%d min, %d kills, %d bots, weapon %s)", g_minutes, g_killLimit, g_botCount,
             GivenWeapon() > 0 ? kWeapons[GivenWeapon()] : "the level's");
}

int SecondsLeft() {
    if (Client()) {
        if (!g_active || g_hostSecondsLeft < 0) return -1;
        return std::max(0, g_hostSecondsLeft - static_cast<int>((GetTickCount() - g_hostSecondsAt) / 1000));
    }
    if (!g_active || g_minutes <= 0) return -1;
    const int gone = static_cast<int>((GetTickCount() - g_startTick) / 1000);
    return std::max(0, g_minutes * 60 - gone);
}

// The wave state's start (0xA2B000, state 2) reads the current wave's record ([0x26A84B4] +8) for the level's pod
// objects (type 10) without checking it, and with paused spawning there is no wave: a level with such objects crashed
// as the countdown ended (new_shit, 2026-12-22, dep131). So through the countdown (state 1) the current wave is a
// stand-in record of zeros (wave 1), and it is taken away again once the wave state is on; the group ([0x26A84B8])
// stays null, so the wave step (0xA2EDD0) never spawns. The record is as big as a real one and all zeros past its
// number: the game reads far into it. A joiner's level script staging its first objective counts the wave's enemies
// (0xA2ACF0's log line, through 0xA28890: on a client it walks the list at the record's +0x238); with a 128-byte
// stand-in that list was the loader's other data, and the joiner crashed as the countdown ended (2026-12-24: a read of
// 0x726632EA at 0x4ABF1A, then a crash on the way out). +0x238's list now has no data (0xA34BA0 then gives none).
int g_standInWave[1024] = {1};
int** const kCurrentWave = reinterpret_cast<int**>(0x26A84B4);

// Infestation opens the weapon inventory (screen 0x11, over 0x15, the backdrop the pause menu 0x17 also sits on) as a
// match gets ready (0xA2B000); Anarchy has no inventory, so it's closed again.
void CloseInventory() {
    const int kInventory = 0x11, kBackdrop = 0x15, kPause = 0x17;
    if (!ScreenUp(kInterface, kInventory)) return;
    ScreenPop(kInterface, kInventory);
    if (ScreenUp(kInterface, kBackdrop) && !ScreenUp(kInterface, kPause)) ScreenPop(kInterface, kBackdrop);
    rfa::Log("Anarchy: the weapon inventory closed (Anarchy has none)");
}

// A quick start: Infestation's ready state (0, under the pregame screen 0x1F) lasts until the level's script turns
// its first objective on, after its announcer's lines, and the countdown (state 1) runs on the wave timer
// ([0x26A88D4], a game time [0x1121300], wrapping at 1.8e9) that state 0 set (15 s, or 300 s with one player:
// [0x110A7C8], [0x110A7CC]). In Anarchy the pregame screen stays up for kPregameMs, then the countdown starts with
// kCountdownMs on it (the game's own "MP_ROUND_START" shows from 5 s on).
const DWORD kPregameMs = 500;  // (the pregame screen itself is the game's: kPregameScreenMs, below)
// (no countdown on screen any more, as asked 2026-12-24: a quarter of a second, just enough for the countdown state to
// run its step before the match; the wave timer and "MP_ROUND_START" don't come up)
const int kCountdownMs = 250;
DWORD g_readySince = 0;

void QuickStart(int state) {
    if (state == 1) {  // (the countdown, started by the game itself: the level's script can turn its objective on before
                       // the ready state has lasted kPregameMs, 2026-12-24's match had the game's ~5 s; cut to kCountdownMs)
        g_readySince = 0;
        const int now = *reinterpret_cast<const int*>(0x1121300);
        int& due = *reinterpret_cast<int*>(0x26A88D4);
        int left = due - now;
        if (left < -900000000) left += 1800000000;  // (the game time wraps at 1.8e9)
        if (left > kCountdownMs + 100 && left < 600000) {
            int cut = now + kCountdownMs;
            if (cut > 1800000000) cut -= 1800000000;
            due = cut;
            rfa::Log("Anarchy: the game's countdown (%d ms left) cut to %d ms", left, kCountdownMs);
        }
        return;
    }
    if (state != 0) { g_readySince = 0; return; }
    const DWORD now = GetTickCount();
    if (!g_readySince) { g_readySince = now; return; }
    if (now - g_readySince < kPregameMs) return;
    g_readySince = 0;
    if (!*kCurrentWave) *kCurrentWave = g_standInWave;
    infestation_extermination::SetInfestationState(1, 0);
    int due = *reinterpret_cast<const int*>(0x1121300) + kCountdownMs;
    if (due > 1800000000) due -= 1800000000;
    *reinterpret_cast<int*>(0x26A88D4) = due;
    rfa::Log("Anarchy: the countdown started (%d ms)", kCountdownMs);
}

// Players hurting each other: multiplayer's damage (0x85E0C0) gives none between two players of one team unless the
// match's friendly fire is on ([0x26A30AC], the multiplayer options' friendly_fire at 0x26A30A8 + 4, which the match's
// own options (0x9F4C60) set; Infestation's are off). All of Anarchy's players are one team, so the other player
// couldn't be killed (dep168, LAN). In Anarchy it's kept on, every frame (the host's decides; set on every machine),
// and put back as it was when Anarchy is turned off.
BYTE* const kFriendlyFire = reinterpret_cast<BYTE*>(0x26A30AC);
int g_savedFriendlyFire = -1;
void FriendlyFire(bool anarchy) {
    if (anarchy) {
        if (g_savedFriendlyFire < 0) g_savedFriendlyFire = *kFriendlyFire;
        const BYTE want = Teams() ? 0 : 1;  // (Team Anarchy: off, teammates can't hurt each other)
        if (*kFriendlyFire != want) {
            *kFriendlyFire = want;
            rfa::Log(want ? "Anarchy: friendly fire on (players can hurt each other)" : "Team Anarchy: friendly fire off (teammates can't hurt each other)");
        }
    } else if (g_savedFriendlyFire >= 0) {
        *kFriendlyFire = static_cast<BYTE>(g_savedFriendlyFire);
        g_savedFriendlyFire = -1;
    }
}

// No Hero System in Anarchy: offline, a player low on health gets a spell of invulnerability (0x8C0D50, while
// Hero_system_enabled [0x1102DC6]; multiplayer has none). Kept off while Anarchy is on, put back after.
BYTE* const kHeroSystem = reinterpret_cast<BYTE*>(0x1102DC6);
int g_savedHeroSystem = -1;
void HeroSystem(bool anarchy) {
    if (anarchy) {
        if (g_savedHeroSystem < 0) g_savedHeroSystem = *kHeroSystem;
        if (*kHeroSystem != 0) {
            *kHeroSystem = 0;
            rfa::Log("Anarchy: the Hero System is off");
        }
    } else if (g_savedHeroSystem >= 0) {
        *kHeroSystem = static_cast<BYTE>(g_savedHeroSystem);
        g_savedHeroSystem = -1;
    }
}

// Other players on the compass as enemies, as the bots are: the compass shows a human (0x8F6E20) only while
// 0x84DC20 lets it, and in multiplayer a player hostile to you only while [0x246A738] is on (0x8BF270; the console's
// toggle, 0x8F5540; off). With Anarchy's players hostile to each other they didn't show; kept on in Anarchy.
BYTE* const kCompassEnemyPlayers = reinterpret_cast<BYTE*>(0x246A738);
int g_savedCompassEnemyPlayers = -1;
void CompassEnemyPlayers(bool anarchy) {
    if (anarchy) {
        if (g_savedCompassEnemyPlayers < 0) g_savedCompassEnemyPlayers = *kCompassEnemyPlayers;
        if (*kCompassEnemyPlayers != 1) {
            *kCompassEnemyPlayers = 1;
            rfa::Log("Anarchy: other players show on the compass");
        }
    } else if (g_savedCompassEnemyPlayers >= 0) {
        *kCompassEnemyPlayers = static_cast<BYTE>(g_savedCompassEnemyPlayers);
        g_savedCompassEnemyPlayers = -1;
    }
}

// The sledgehammer's pull: a melee move's data for an anim set (melee.xtbl's MoveDataList, 0x8C bytes, read by 0x876BB0)
// has the flags "no orient correction" (+0x88 bit 0x80) and "no mid attack adjust" (+0x89 bit 1); without them the
// attacker turns and slides onto the target as the swing lands, which yanked a player onto an enemy with the
// sledgehammer. In Anarchy the player's (vs_player.xtbl) sledgehammer swings get both, put back when it's off. A move:
// 0x8809D0 (cdecl, its name) its index, 0x87A4F0 (cdecl, the index) its record; its data for an anim set: 0x8812E0
// (thiscall on the record +4, the anim set's name, out), as 0x880A60 looks it up.
auto const MeleeMoveIndex = reinterpret_cast<int(__cdecl*)(const char* name)>(0x8809D0);
auto const MeleeMoveRecord = reinterpret_cast<BYTE*(__cdecl*)(int index)>(0x87A4F0);
auto const MeleeMoveData = reinterpret_cast<bool(__fastcall*)(BYTE* moves, void* edx, const char* animSet, BYTE** out)>(0x8812E0);
struct SledgeFlags { BYTE* data; BYTE b88, b89; };
std::vector<SledgeFlags> g_sledgeSaved;
bool g_sledgeTried = false;
void SledgeMagnet(bool anarchy) {
    if (anarchy) {
        if (g_sledgeTried) return;
        g_sledgeTried = true;
        const BYTE expected[] = {0x55, 0x8B, 0xEC};
        if (memcmp(reinterpret_cast<const void*>(0x8812E0), expected, 3) != 0 || memcmp(reinterpret_cast<const void*>(0x8809D0), expected, 3) != 0) {
            rfa::Log("Anarchy: the melee code isn't as expected; the sledgehammer keeps its pull");
            return;
        }
        for (const char* move : {"sledgehammer_melee_vert", "sledgehammer_melee_side"}) {
            const int index = MeleeMoveIndex(move);
            BYTE* const record = index >= 0 ? MeleeMoveRecord(index) : nullptr;
            BYTE* data = nullptr;
            for (const char* set : {"vs_player.xtbl", "vs_player"})
                if (record && !data) MeleeMoveData(record + 4, nullptr, set, &data);
            if (!data) { rfa::Log("Anarchy: %s has no data for the player's anim set; it keeps its pull", move); continue; }
            g_sledgeSaved.push_back({data, data[0x88], data[0x89]});
            data[0x88] |= 0x80;
            data[0x89] |= 0x01;
        }
        if (!g_sledgeSaved.empty()) rfa::Log("Anarchy: the sledgehammer's swings no longer pull the player onto a target (%zu)", g_sledgeSaved.size());
    } else if (g_sledgeTried) {
        for (const SledgeFlags& f : g_sledgeSaved) f.data[0x88] = f.b88, f.data[0x89] = f.b89;
        g_sledgeSaved.clear();
        g_sledgeTried = false;
    }
}

// Hold to repair, as in the campaign: the player's step (0x4DBBD0) puts the repair ability (repair_ability_weapon,
// slot 5) in his hands while its key is held, if 0x4E20F0 lets it, and that says no in multiplayer ([0x2685118]); its
// only call (0x4DC8A9) asks RepairAllowed instead, which in Anarchy gives the campaign's answer (Repair_weapon_enabled,
// [0x10F7925]) and elsewhere the game's.
using RepairAllowedFn = bool(__cdecl*)();
const DWORD kRepairAllowedCall = 0x4DC8A9, kRepairAllowed = 0x4E20F0;
bool __cdecl RepairAllowed() {
    if (g_on && g_active) return *reinterpret_cast<const BYTE*>(0x10F7925) != 0;
    return reinterpret_cast<RepairAllowedFn>(kRepairAllowed)();
}
void InstallRepair() {
    static bool done = false;
    if (done) return;
    done = true;
    const BYTE* code = reinterpret_cast<const BYTE*>(kRepairAllowedCall);
    const LONG rel = *reinterpret_cast<const LONG*>(code + 1);
    if (code[0] != 0xE8 || kRepairAllowedCall + 5 + rel != kRepairAllowed) {
        rfa::Log("Anarchy: the repair key's code isn't as expected; no repairing in Anarchy");
        return;
    }
    BYTE call[5] = {0xE8};
    const LONG to = static_cast<LONG>(reinterpret_cast<DWORD>(&RepairAllowed) - (kRepairAllowedCall + 5));
    memcpy(call + 1, &to, 4);
    if (rfa::PatchCode(reinterpret_cast<void*>(kRepairAllowedCall), call, 5)) rfa::Log("Anarchy: hold the repair key to repair, as in the campaign");
}

// Healing in Anarchy: a human's health comes back over time through 0x857E10 (cdecl, the human; from its step,
// 0x857430). With MATCH OPTIONS' HEALTH REGEN off (g_regen; on by default), it does nothing while Anarchy is on:
// health comes back only with a respawn.
using HealFn = void(__cdecl*)(void* human);
HealFn g_heal = nullptr;
void __cdecl HealHook(void* human) {
    if (g_on && !g_regen) return;
    g_heal(human);
}

// No downing in Anarchy: a player whose health would fall below his character's Bleed_Out_Threshhold (its record's
// +0x234, a share of his health) is left there, bleeding out, for a teammate to revive (0x85E0C0: the host's at
// 0x85F1F9, a client's at 0x85EE0B, each first asking whether the threshold is above 0). In Anarchy the threshold is
// read as 0 there (fld [reg+0x234] -> fldz), so the damage goes through and he dies; put back when Anarchy's off.
const DWORD kBleedChecks[2] = {0x85F1F9, 0x85EE0B};
const BYTE kBleedReads[2][6] = {{0xD9, 0x81, 0x34, 0x02, 0x00, 0x00}, {0xD9, 0x82, 0x34, 0x02, 0x00, 0x00}};
bool g_noDowning = false;
void NoDowning(bool anarchy) {
    if (anarchy == g_noDowning) return;
    const BYTE zero[6] = {0xD9, 0xEE, 0x90, 0x90, 0x90, 0x90};  // fldz; nop x4
    for (int i = 0; i < 2; ++i) {
        const BYTE* const now = reinterpret_cast<const BYTE*>(kBleedChecks[i]);
        const BYTE* const from = anarchy ? kBleedReads[i] : zero;
        if (memcmp(now, from, 6) != 0) {
            rfa::Log("Anarchy: the bleed-out check at %08lX isn't as expected; players can still be downed", kBleedChecks[i]);
            continue;
        }
        rfa::PatchCode(reinterpret_cast<void*>(kBleedChecks[i]), anarchy ? zero : kBleedReads[i], 6);
    }
    g_noDowning = anarchy;
    if (anarchy) rfa::Log("Anarchy: no downing (players die outright)");
}

// Respawning online: the host asks the mode whether a dead player may come back (0xA02C30, through the mode's +0x48;
// Infestation's 0xA31600, cdecl: the player, whether his respawn time is up, and a byte it sets when its answer
// stands). Infestation's answers no once his lives are spent ([player+0x2700]) or lives are off, so in a LAN or online
// match a dead player spectated for ever, and with every player dead nobody came back (dep175; offline it isn't asked).
// In Anarchy: back as soon as his respawn time is up, every time.
using CanRespawnFn = char(__cdecl*)(void* player, char timeUp, BYTE* stands);
CanRespawnFn g_canRespawn = nullptr;
char __cdecl CanRespawnHook(void* player, char timeUp, BYTE* stands) {
    if (g_on) {
        if (stands) *stands = 1;
        return timeUp ? 1 : 0;
    }
    return g_canRespawn(player, timeUp, stands);
}

// Players' sides, for why one can't hurt another (2026-12-24: online, a joiner couldn't kill the host): the world's
// players (its type list 0: world 0x1870630 +0x68 {indices (shorts), capacity, count} into its objects at +0x5C), each
// with its side (human +0x13B4, as 0x862B60 reads it; the damage 0x85E0C0 asks 0x8A04D0: the sides' disposition, 3 or
// more allied, and two players both of side 1 never hurt each other) and whether it's this machine's player, logged
// whenever they change, with the side-to-side dispositions between the sides in use.
std::string g_sidesLogged;
DWORD g_sidesAt = 0;
void LogPlayerSides() {
    const DWORD now = GetTickCount();
    if (g_sidesAt && now - g_sidesAt < 2000) return;
    g_sidesAt = now;
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    BYTE* const* objects = *reinterpret_cast<BYTE* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    const short* const indices = *reinterpret_cast<const short* const*>(world + 0x68);
    const int count = *reinterpret_cast<const int*>(world + 0x68 + 8);
    if (!objects || !indices || objectCount <= 0 || objectCount > 65536 || count < 0 || count > 64) return;
    std::string text;
    std::set<int> sides;
    for (int i = 0; i < count; ++i) {
        const int index = indices[i];
        if (index < 0 || index >= objectCount || !objects[index] || IsBadReadPtr(objects[index] + 0x13B4, 4)) continue;
        BYTE* const human = objects[index];
        const int side = *reinterpret_cast<const int*>(human + 0x13B4);
        sides.insert(side);
        char one[96];
        snprintf(one, sizeof(one), "%s%p side %d%s", text.empty() ? "" : ", ", human, side, human == Player() ? " (this machine's)" : "");
        text += one;
    }
    if (text == g_sidesLogged) return;
    g_sidesLogged = text;
    std::string between;
    for (int a : sides)
        for (int b : sides)
            if (a >= 0 && a < 5 && b >= 0 && b < 5) {
                char one[48];
                snprintf(one, sizeof(one), " %d-%d:%d", a, b, kDispositions[a * 5 + b]);
                between += one;
            }
    rfa::Log("Anarchy: the players' sides (%s): %s; dispositions (0 hostile .. 4 allied):%s; friendly fire %d", Host() ? "host" : "joiner",
             text.c_str(), between.c_str(), *kFriendlyFire);
}

int g_myPick = -1;                          // Team Anarchy's lobby (below, after the lobby's messages): the player's pick
std::map<std::wstring, int> g_lobbyTeams;   // NameKey -> team, the host's decision
std::vector<int> g_lobbyBotTeams;
int LobbyTeamOf(const std::wstring& name);

// ---- Team Anarchy (MATCH OPTIONS' MODE, g_mode 1): RFG's Team Anarchy, Red against Blue ----
// Teams: the host's decides. The host's player is Red; each other player, as he's first seen, joins the team with
// fewer (Red on a tie); the bots, as the match starts, each join the team with fewer then. The host puts them in the
// board's rows (a seventh column), so every machine has them. Each team is a side of its own (Red 1, Blue 3; a
// human's side at +0x13B4, as 0x862B60 reads it), allied with itself and hostile to the other (the dispositions,
// TeamDispositions), every player's side kept to his team's on every machine (ApplySides), and friendly fire off
// (FriendlyFire): the damage (0x85E0C0) gives none between allies, so teammates can't hurt each other. A bot spawns
// on its team's side (its squad's team, SpawnBot) and hunts the other team. The score: the team's kills (each
// member's, self-inflicted deaths taken off), the kill limit a team's; the higher team wins.
const int kTeamSides[2] = {1, 3};
std::map<std::wstring, int> g_teamOf;  // players: name -> team (the host's own; a client's from the board)
std::vector<std::wstring> g_lobbyOrder;  // the lobby's players, in its order (rfa_anarchy_lobby_order): Red, Blue, Red...
int g_botTeams[kMaxBots] = {};
bool TeamMode() { return g_on && Teams(); }
int TeamOfPlayer(const std::wstring& name) {
    if (!Teams() || name.empty()) return -1;
    const auto found = g_teamOf.find(name);
    return found == g_teamOf.end() ? -1 : found->second;
}
int BotTeam(int slot) { return Teams() && slot >= 0 && slot < kMaxBots ? g_botTeams[slot] : -1; }

// The players in the world (the type list 0 of humans: players and NPCs; PlayerOf the players).
void WorldPlayers(std::vector<BYTE*>& out) {
    out.clear();
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    BYTE* const* objects = *reinterpret_cast<BYTE* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    const short* const indices = *reinterpret_cast<const short* const*>(world + 0x68);
    const int count = *reinterpret_cast<const int*>(world + 0x68 + 8);
    if (!objects || !indices || objectCount <= 0 || objectCount > 65536 || count < 0 || count > 64) return;
    for (int i = 0; i < count; ++i) {
        const int index = indices[i];
        if (index < 0 || index >= objectCount || !objects[index] || IsBadReadPtr(objects[index] + 0x13B4, 4)) continue;
        if (PlayerOf(objects[index])) out.push_back(objects[index]);
    }
}
int TeamSize(int team) {
    int n = 0;
    for (const auto& player : g_teamOf) n += player.second == team;
    for (int i = 0; i < g_botCount && i < kMaxBots; ++i) n += g_botTeams[i] == team;
    return n;
}
// The host: a team for every player there is (the host's own Red; others the team with fewer as they're first seen).
void AssignTeams() {
    if (!TeamMode() || Client()) return;
    std::vector<BYTE*> players;
    WorldPlayers(players);
    const std::wstring mine = PlayerName(Player());
    if (!mine.empty() && !g_teamOf.count(mine)) g_teamOf[mine] = 0;
    for (BYTE* human : players) {
        const std::wstring name = PlayerName(human);
        if (name.empty() || g_teamOf.count(name)) continue;
        const int team = TeamSize(1) < TeamSize(0) ? 1 : (TeamSize(0) < TeamSize(1) ? 0 : 1);
        g_teamOf[name] = team;
        rfa::Log("Team Anarchy: %s joins %s", Narrow(name).c_str(), team == 0 ? "Red" : "Blue");
    }
}
// As a match starts (the host): the players there now, then the bots, each to the team with fewer.
void StartTeams() {
    g_teamOf.clear();
    for (int& team : g_botTeams) team = -1;
    if (!Teams() || Client()) return;
    // (the teams the lobby showed: its players in its order, Red, Blue, Red...; anyone else as he's seen; then the
    // bots, each to the team with fewer, Red on a tie: the lobby's cards were coloured by the same rule)
    // (names matched as NameKey reads them: the lobby's list may show a name a little differently)
    std::vector<BYTE*> players;
    WorldPlayers(players);
    std::vector<std::wstring> names = {PlayerName(Player())};
    for (BYTE* human : players) names.push_back(PlayerName(human));
    for (const std::wstring& name : names) {
        if (name.empty() || g_teamOf.count(name)) continue;
        const int team = LobbyTeamOf(name);  // (the lobby's teams: each player's pick, or as the host balanced them)
        if (team == 0 || team == 1) g_teamOf[name] = team;
    }
    AssignTeams();
    for (int i = 0; i < g_botCount && i < kMaxBots; ++i)
        g_botTeams[i] = static_cast<size_t>(i) < g_lobbyBotTeams.size() ? g_lobbyBotTeams[static_cast<size_t>(i)] : (TeamSize(1) < TeamSize(0) ? 1 : 0);
    rfa::Log("Team Anarchy: Red %d, Blue %d (players and bots)", TeamSize(0), TeamSize(1));
}
// A client: the teams from the host's board.
void TeamsFromRows() {
    if (!Teams()) return;
    int bot = 0;
    for (const Row& row : g_rows) {
        if (row.bot) {
            if (bot < kMaxBots) g_botTeams[bot] = row.team;
            ++bot;
        } else if (!row.name.empty() && (row.team == 0 || row.team == 1)) {
            g_teamOf[row.name] = row.team;
        }
    }
}
// Every machine: each player's side his team's.
void ApplySides() {
    if (!TeamMode()) return;
    std::vector<BYTE*> players;
    WorldPlayers(players);
    for (BYTE* human : players) {
        const int team = TeamOfPlayer(PlayerName(human));
        if (team != 0 && team != 1) continue;
        int& side = *reinterpret_cast<int*>(human + 0x13B4);
        if (side != kTeamSides[team]) {
            const int was = side;
            side = kTeamSides[team];
            SideChanged(was);
            SideChanged(side);
        }
    }
}
// Red and Blue each allied with itself, hostile to the other and to every other side.
void TeamDispositions() {
    for (int a = 0; a < 5; ++a)
        for (int b = 0; b < 5; ++b) {
            if (a == 2 || b == 2) continue;  // (2, the neutral side, as it is)
            const bool ally = a == b && (a == kTeamSides[0] || a == kTeamSides[1]);
            int& d = kDispositions[a * 5 + b];
            if (d != (ally ? 4 : 0)) {
                d = ally ? 4 : 0;
                SideChanged(a);
            }
        }
}
// A team's score: its members' (the player's own, the other players', the bots').
extern int g_dcScore[2];
int TeamScore(int team) {
    if (PointsMode()) return team == 0 || team == 1 ? g_dcScore[team] : 0;  // (Damage Control's points; Capture the Flag's captures)
    if (g_mode != 1) return 0;
    int score = 0;
    if (TeamOfPlayer(PlayerName(Player())) == team) score += g_kills;
    for (const Row& row : OtherRows())
        if (row.team == team) score += row.score;
    return score;
}

// ---- The point modes' messages: the HUD's objective banner, with a sound ----
// Each message of Damage Control and Capture the Flag (a point taken or lost; a flag taken, dropped, returned,
// captured, gone home) shows on the HUD's objective banner (0x5ADA40, cdecl (text, 0): the one Infestation's "PREPARE
// FOR WAVE" uses; 32 characters at most, so the name is cut to fit), in capitals, with a sound played as Lua's
// play_ui_sound plays one (its id by name 0xB8AAE0, cdecl; played 0xB82F00, cdecl (id, 0, 0, 0): 0 if played): a
// capture RUIN_UI_ROUND_CLEAR_SCREEN (else INT_UPGRADE_PURCHASED), the rest INT_OBJECTIVE_HEADER. The host's go to the
// joiners in the lobby's data "rfa_banner" (its last four, "number|kind|text" lines); a joiner shows each new one.
auto const HudBanner = reinterpret_cast<void(__cdecl*)(const wchar_t* text, char flag)>(0x5ADA40);
auto const SoundIdNamed = reinterpret_cast<int(__cdecl*)(const char* name)>(0xB8AAE0);
std::deque<std::string> g_banners;
int g_bannerSeq = 0, g_bannerSeen = -1;
DWORD g_bannerReadAt = 0;
std::string g_bannerText;
bool BannerCodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE banner[] = {0x55, 0x8B, 0xEC, 0x83, 0x7D, 0x08, 0x00};
        const BYTE sound[] = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x50};
        ok = memcmp(reinterpret_cast<const void*>(0x5ADA40), banner, sizeof(banner)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0xB8AAE0), sound, sizeof(sound)) == 0;
        if (!ok) rfa::Log("Point modes: the HUD banner / sound code isn't as expected; the messages go to the kill feed");
    }
    return ok == 1;
}
auto const SoundEventPlay = reinterpret_cast<int(__cdecl*)(int event, int a, int b, int c)>(0xB82F00);
bool PlayNamedSound(const char* name) {
    const int id = SoundIdNamed(name);
    return SoundEventPlay(id, 0, 0, 0) == 0;
}
void ShowBanner(const std::wstring& text, int kind) {
    if (!BannerCodeOk()) { KillLine(text.c_str()); return; }
    std::wstring shown = text;
    for (wchar_t& c : shown) c = static_cast<wchar_t>(towupper(c));
    if (shown.size() > 31) shown.resize(31);
    HudBanner(shown.c_str(), 0);
    if (kind == 1) {
        if (!PlayNamedSound("RUIN_UI_ROUND_CLEAR_SCREEN")) PlayNamedSound("INT_UPGRADE_PURCHASED");
    } else {
        PlayNamedSound("INT_OBJECTIVE_HEADER");
    }
}
// A message of a name and the rest ("<name> took the red flag"), the name cut so it all fits the banner.
std::wstring Fit(const std::wstring& name, const std::wstring& rest) {
    const size_t room = rest.size() + 1 < 31 ? 31 - rest.size() - 1 : 0;
    return (name.size() > room ? name.substr(0, room) : name) + L" " + rest;
}
// kind: 0 a message, 1 a capture (its own sound).
void ModeMessage(const std::wstring& text, int kind) {
    ShowBanner(text, kind);
    rfa::Log("Point modes: %ls", text.c_str());
    if (Client() || !Online()) return;
    g_banners.push_back(std::to_string(++g_bannerSeq) + "|" + std::to_string(kind) + "|" + Narrow(text));
    while (g_banners.size() > 4) g_banners.pop_front();
    std::string all;
    for (const std::string& line : g_banners) all += line + "\n";
    PutLobbyData("rfa_banner", all);
}
void ReadBanners() {  // (a joiner's, every 200 ms in a point mode)
    const DWORD now = GetTickCount();
    if (g_bannerReadAt && now - g_bannerReadAt < 200) return;
    g_bannerReadAt = now;
    std::string all;
    if (!LobbyData("rfa_banner", all) || all == g_bannerText) return;
    g_bannerText = all;
    int newest = g_bannerSeen;
    std::string text;
    int kind = 0;
    for (const std::string& line : Split(all, '\n')) {
        const std::vector<std::string> f = Split(line, '|');
        if (f.size() < 3) continue;
        const int seq = atoi(f[0].c_str());
        if (seq > newest) newest = seq, kind = atoi(f[1].c_str()), text = line.substr(f[0].size() + f[1].size() + 2);
    }
    if (g_bannerSeen < 0) { g_bannerSeen = newest < 0 ? 0 : newest; return; }  // (the match's first look: the ones before it aren't shown)
    if (newest > g_bannerSeen && !text.empty()) ShowBanner(Wide(text), kind);
    g_bannerSeen = newest;
}

// ---- Damage Control (GAME MODE 2): RFG's king of the hill, the Team Anarchy teams holding control points ----
// The points: up to three of the level's multiplayer respawn points (world type list 8, as SpawnPoint reads them), the
// two farthest apart and the one nearest halfway between them (dropped when it's within 15 m of either). The host
// counts who stands in each (within kPointRadius across, kPointHeight up or down; the living players by their team,
// the living bots by theirs) every 100 ms: one team alone there moves the point's progress its way (-100 Red Faction's
// to +100 the Cultists'; 8 a second, 4 more for each more teammate, at most 20), both teams there hold it as it is.
// At -100 or +100 the point is that team's; an owned point taken back towards the middle is no one's once past 0.
// Every 2 s each owned point gives its team a point; the first team to the score limit (the lobby's KILL LIMIT x10)
// wins, else the higher score when the time runs out. The host puts the state in the lobby's data, "rfa_dc"
// ("red,blue|owner,progress,x,y,z|..."), every 250 ms as it changes; a joiner takes its points from it. Each point
// shows over the level as a name over its respawn point's object (the overhead names, as the bots': PlaceTag), "A",
// "B", "C", in its owner's colour. A bot spawning heads for a point its team doesn't hold.
const float kPointRadius = 8.0f, kPointHeight = 5.0f;
struct ControlPoint { float at[3]; float progress; int owner; DWORD handle; int inside[2]; };
std::vector<ControlPoint> g_points;
int g_dcScore[2] = {0, 0};
DWORD g_dcTickAt = 0, g_dcScoreAt = 0, g_dcPutAt = 0, g_dcReadAt = 0;
std::string g_dcPut, g_dcSeen;
DWORD g_pointsLevel = 0;
bool g_pointTags[3] = {};

// The level's respawn points: (position, handle) each.
void RespawnObjects(std::vector<std::pair<const float*, DWORD>>& out) {
    out.clear();
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    const short* indices = *reinterpret_cast<short* const*>(world + 0xC8);
    const int count = *reinterpret_cast<const int*>(world + 0xC8 + 8);
    void* const* objects = *reinterpret_cast<void* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    if (!indices || !objects || count < 1 || count > 4096 || objectCount <= 0 || objectCount > 65536) return;
    for (int i = 0; i < count; ++i) {
        const int index = indices[i];
        if (index < 0 || index >= objectCount || !objects[index]) continue;
        const BYTE* const object = static_cast<const BYTE*>(objects[index]);
        out.push_back({reinterpret_cast<const float*>(object + 4), *reinterpret_cast<const DWORD*>(object + 0x68)});
    }
}
// The point modes' sides: each team comes back on its own side of the map (2026-12-24: in Capture the Flag the
// player and bots came at any respawn point, an enemy's base among them, and took its flag as they came). A team's
// side: the respawn points nearer its base (Red Faction's the first point, the Cultists' the last: Capture the Flag's
// bases, Damage Control's A and C) than the other's; one of them, at random. Bots through SpawnBot; players through
// the game's choice of a respawn point, multi_game_respawn_get_best_spawn_point (0x9EFCB0: cdecl (human, first) -> the
// respawn point's place in the respawn list), its two callers' calls (0x9CA59E, 0x9CB23B) to TeamRespawn: the game's choice, unless the
// human's on a team and it's on the other's side.
const float* TeamBase(int team) {
    if ((team != 0 && team != 1) || g_points.size() < 2) return nullptr;
    return g_points[team == 0 ? 0 : g_points.size() - 1].at;
}
bool OnTeamSide(int team, const float* at) {
    const float* const mine = TeamBase(team);
    const float* const theirs = TeamBase(1 - team);
    return mine && theirs && Distance2(at, mine) < Distance2(at, theirs);
}
// The respawn point at a place in the level's respawn list (the world's type list 8, world+0xC8 -> world+0x5C's
// objects), as the game names a respawn point to put a player at: its place in that list, not its handle (0x505320,
// thiscall (world, place) -> the object; 2026-12-24 a handle given there crashed it). Null if there's none.
const float* RespawnAtPlace(int place) {
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    const short* indices = *reinterpret_cast<short* const*>(world + 0xC8);
    const int count = *reinterpret_cast<const int*>(world + 0xC8 + 8);
    void* const* objects = *reinterpret_cast<void* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    if (!indices || !objects || place < 0 || place >= count || count > 4096 || objectCount <= 0 || objectCount > 65536) return nullptr;
    const int index = indices[place];
    if (index < 0 || index >= objectCount || !objects[index]) return nullptr;
    return reinterpret_cast<const float*>(static_cast<const BYTE*>(objects[index]) + 4);
}
// A respawn point on a team's side, at random: its place in the respawn list (-1 none), and where it is.
int TeamRespawnPlace(int team, float* at) {
    if (!PointsMode() || !TeamBase(team)) return -1;
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    const int count = *reinterpret_cast<const int*>(world + 0xC8 + 8);
    std::vector<int> side;
    for (int place = 0; place < count && place < 4096; ++place)
        if (const float* where = RespawnAtPlace(place)) if (OnTeamSide(team, where)) side.push_back(place);
    if (side.empty()) return -1;
    static DWORD turn = 0;
    const int chosen = side[static_cast<size_t>(GetTickCount() / 7 + (turn++) * 31) % side.size()];
    if (at) memcpy(at, RespawnAtPlace(chosen), 3 * sizeof(float));
    return chosen;
}
bool TeamSpawnPoint(int team, float* at) {
    if (TeamRespawnPlace(team, at) < 0) return false;
    at[1] += 0.5f;
    return true;
}
using BestSpawnFn = DWORD(__cdecl*)(void* human, int first);
const DWORD kBestSpawn = 0x9EFCB0, kBestSpawnCalls[2] = {0x9CA59E, 0x9CB23B};
DWORD __cdecl TeamRespawn(void* human, int first) {
    // (the game's choice, and ours: a place in the respawn list, see RespawnAtPlace)
    const DWORD chosen = reinterpret_cast<BestSpawnFn>(kBestSpawn)(human, first);
    if (!g_on || !PointsMode() || !human) return chosen;
    const int team = TeamOfPlayer(PlayerName(human));
    if (team != 0 && team != 1) return chosen;
    const float* const where = RespawnAtPlace(static_cast<int>(chosen));
    if (where && OnTeamSide(team, where)) return chosen;
    const int mine = TeamRespawnPlace(team, nullptr);
    static int told = 0;
    if (mine >= 0 && told < 10) ++told, rfa::Log("Point modes: %ls comes back on his team's side (respawn point %d, not %d)", PlayerName(human).c_str(), mine, static_cast<int>(chosen));
    return mine >= 0 ? static_cast<DWORD>(mine) : chosen;
}
void InstallTeamRespawn() {
    static bool done = false;
    if (done) return;
    done = true;
    for (DWORD call : kBestSpawnCalls) {
        const BYTE* code = reinterpret_cast<const BYTE*>(call);
        const LONG rel = *reinterpret_cast<const LONG*>(code + 1);
        if (code[0] != 0xE8 || call + 5 + rel != kBestSpawn) {
            rfa::Log("Point modes: a respawn choice's call (%08X) isn't as expected; players come back anywhere there", call);
            continue;
        }
        BYTE patch[5] = {0xE8};
        const LONG to = static_cast<LONG>(reinterpret_cast<DWORD>(&TeamRespawn) - (call + 5));
        memcpy(patch + 1, &to, 4);
        rfa::PatchCode(reinterpret_cast<void*>(call), patch, 5);
    }
}
// The respawn point object nearest a place (its handle; 0 if none within 3 m).
DWORD RespawnHandleAt(const float* at) {
    std::vector<std::pair<const float*, DWORD>> spawns;
    RespawnObjects(spawns);
    DWORD best = 0;
    float bestD = 3.0f * 3.0f;
    for (const auto& s : spawns) {
        const float d = Distance2(s.first, at);
        if (d < bestD) bestD = d, best = s.second;
    }
    return best;
}
void PickPoints() {
    g_points.clear();
    for (bool& t : g_pointTags) t = false;
    std::vector<std::pair<const float*, DWORD>> spawns;
    RespawnObjects(spawns);
    if (spawns.empty()) { rfa::Log("Damage Control: the level has no respawn points; no control points"); return; }
    auto add = [&](size_t i) {
        ControlPoint p = {};
        memcpy(p.at, spawns[i].first, sizeof(p.at));
        p.owner = -1;
        p.handle = spawns[i].second;
        g_points.push_back(p);
    };
    if (spawns.size() == 1) { add(0); }
    else {
        size_t a = 0, c = 1;
        float most = -1.0f;
        for (size_t i = 0; i < spawns.size(); ++i)
            for (size_t j = i + 1; j < spawns.size(); ++j) {
                const float d = Distance2(spawns[i].first, spawns[j].first);
                if (d > most) most = d, a = i, c = j;
            }
        const float mid[3] = {(spawns[a].first[0] + spawns[c].first[0]) / 2, (spawns[a].first[1] + spawns[c].first[1]) / 2,
                              (spawns[a].first[2] + spawns[c].first[2]) / 2};
        size_t b = a;
        float nearest = 1e30f;
        for (size_t i = 0; i < spawns.size(); ++i) {
            if (i == a || i == c) continue;
            const float d = Distance2(spawns[i].first, mid);
            if (d < nearest) nearest = d, b = i;
        }
        add(a);
        if (b != a && Distance2(spawns[b].first, spawns[a].first) > 15.0f * 15.0f && Distance2(spawns[b].first, spawns[c].first) > 15.0f * 15.0f) add(b);
        add(c);
    }
    for (size_t i = 0; i < g_points.size(); ++i)
        rfa::Log("Damage Control: point %c at %.1f %.1f %.1f (respawn point %08X)", static_cast<char>('A' + i), g_points[i].at[0],
                 g_points[i].at[1], g_points[i].at[2], g_points[i].handle);
}
bool InPoint(const ControlPoint& p, const float* at) {
    const float x = at[0] - p.at[0], z = at[2] - p.at[2], y = at[1] - p.at[1];
    return x * x + z * z <= kPointRadius * kPointRadius && y <= kPointHeight && y >= -kPointHeight;
}
int PointOfPlayer() {  // (the point the player stands in: 1-based, 0 none)
    const BYTE* const me = Player();
    if (!me || g_playerDiedAt) return 0;
    for (size_t i = 0; i < g_points.size(); ++i)
        if (InPoint(g_points[i], reinterpret_cast<const float*>(me + 4))) return static_cast<int>(i) + 1;
    return 0;
}
void PointTags();
void CtfStart();  // (below: Capture the Flag)
void DcPutPoints();
bool g_placedOnSide = false;  // (PlaceOnSide's)
void DcStart() {
    g_bannerSeen = -1, g_bannerText.clear();  // (a joiner: the messages from now on)
    g_placedOnSide = false;
    g_dcScore[0] = g_dcScore[1] = 0;
    g_dcTickAt = g_dcScoreAt = g_dcPutAt = 0;
    g_dcPut.clear(), g_dcSeen.clear();
    g_points.clear();
    for (bool& t : g_pointTags) t = false;
    if (PointsMode() && !Client()) PickPoints();
    if (g_mode == 3) CtfStart();
}
const wchar_t* TeamTitle(int team) { return team == 0 ? L"Red Faction" : L"The Cultists"; }
void DcHost() {
    const DWORD now = GetTickCount();
    if (g_dcTickAt && now - g_dcTickAt < 100) return;
    const float seconds = g_dcTickAt ? std::min(0.5f, (now - g_dcTickAt) / 1000.0f) : 0.1f;
    g_dcTickAt = now;
    // who's where: the living players (by team) and bots (by team)
    std::vector<std::pair<const float*, int>> people;
    BYTE* const me = Player();
    if (me && !g_playerDiedAt) people.push_back({reinterpret_cast<const float*>(me + 4), TeamOfPlayer(PlayerName(me))});
    std::vector<BYTE*> players;
    WorldPlayers(players);
    for (BYTE* human : players) {
        if (human == me) continue;
        const std::wstring name = PlayerName(human);
        const auto remote = g_remote.find(name);
        if (remote != g_remote.end() && remote->second.diedAt && now - remote->second.diedAt < 6000) continue;
        people.push_back({reinterpret_cast<const float*>(human + 4), TeamOfPlayer(name)});
    }
    for (int i = 0; i < g_botCount && i < kMaxBots; ++i) {
        if (!g_bots[i].alive) continue;
        const void* const bot = BotObject(i);
        if (bot) people.push_back({reinterpret_cast<const float*>(static_cast<const BYTE*>(bot) + 4), BotTeam(i)});
    }
    for (size_t k = 0; k < g_points.size(); ++k) {
        ControlPoint& p = g_points[k];
        p.inside[0] = p.inside[1] = 0;
        for (const auto& one : people)
            if ((one.second == 0 || one.second == 1) && InPoint(p, one.first)) ++p.inside[one.second];
        if ((p.inside[0] > 0) == (p.inside[1] > 0)) continue;  // (no one, or contested)
        const int team = p.inside[0] > 0 ? 0 : 1;
        const float rate = std::min(20.0f, 8.0f + 4.0f * (p.inside[team] - 1));
        const int was = p.owner;
        p.progress += (team == 0 ? -rate : rate) * seconds;
        p.progress = std::max(-100.0f, std::min(100.0f, p.progress));
        if (p.progress <= -100.0f) p.owner = 0;
        else if (p.progress >= 100.0f) p.owner = 1;
        else if ((p.owner == 0 && p.progress >= 0.0f) || (p.owner == 1 && p.progress <= 0.0f)) p.owner = -1;
        if (p.owner != was) {
            wchar_t line[96];
            if (p.owner >= 0) swprintf(line, 96, L"%ls took point %lc", p.owner == 0 ? L"Red Faction" : L"Cultists", static_cast<wchar_t>(L'A' + k));
            else swprintf(line, 96, L"%ls lost point %lc", was == 0 ? L"Red Faction" : L"Cultists", static_cast<wchar_t>(L'A' + k));
            ModeMessage(line, p.owner >= 0 ? 1 : 0);
        }
    }
    if (!g_dcScoreAt) g_dcScoreAt = now;
    while (now - g_dcScoreAt >= 2000) {
        g_dcScoreAt += 2000;
        for (const ControlPoint& p : g_points)
            if (p.owner == 0 || p.owner == 1) ++g_dcScore[p.owner];
    }
    if (!g_ended && g_killLimit > 0) {
        if (g_dcScore[0] >= ScoreLimit()) End("Red Faction reached the score limit");
        else if (g_dcScore[1] >= ScoreLimit()) End("the Cultists reached the score limit");
    }
    DcPutPoints();
}
void DcPutPoints() {
    const DWORD now = GetTickCount();
    if (Online() && (now - g_dcPutAt >= 250)) {
        std::string text = std::to_string(g_dcScore[0]) + "," + std::to_string(g_dcScore[1]);
        for (const ControlPoint& p : g_points) {
            char one[96];
            snprintf(one, sizeof(one), "|%d,%d,%.1f,%.1f,%.1f", p.owner, static_cast<int>(p.progress), p.at[0], p.at[1], p.at[2]);
            text += one;
        }
        if (text != g_dcPut || now - g_dcPutAt > 3000) {
            g_dcPut = text, g_dcPutAt = now;
            PutLobbyData("rfa_dc", text);
        }
    }
}
void DcClient() {
    const DWORD now = GetTickCount();
    if (g_dcReadAt && now - g_dcReadAt < 200) return;
    g_dcReadAt = now;
    std::string text;
    if (!LobbyData("rfa_dc", text) || text == g_dcSeen) return;
    g_dcSeen = text;
    const std::vector<std::string> parts = Split(text, '|');
    if (parts.empty()) return;
    const std::vector<std::string> scores = Split(parts[0], ',');
    if (scores.size() >= 2) g_dcScore[0] = atoi(scores[0].c_str()), g_dcScore[1] = atoi(scores[1].c_str());
    const size_t count = std::min<size_t>(3, parts.size() - 1);
    if (g_points.size() != count) {
        g_points.assign(count, ControlPoint{});
        for (bool& t : g_pointTags) t = false;
    }
    for (size_t k = 0; k < count; ++k) {
        const std::vector<std::string> f = Split(parts[k + 1], ',');
        if (f.size() < 5) continue;
        ControlPoint& p = g_points[k];
        p.owner = atoi(f[0].c_str());
        p.progress = static_cast<float>(atof(f[1].c_str()));
        const float at[3] = {static_cast<float>(atof(f[2].c_str())), static_cast<float>(atof(f[3].c_str())), static_cast<float>(atof(f[4].c_str()))};
        if (!p.handle || Distance2(at, p.at) > 1.0f) {
            memcpy(p.at, at, sizeof(at));
            p.handle = RespawnHandleAt(at);
            g_pointTags[k] = false;
        }
    }
}
// ---- Capture the Flag (GAME MODE 3): RFG's, the Team Anarchy teams ----
// The bases: Damage Control's two outer points (the level's two respawn points farthest apart), Red Faction's the
// first, the Cultists' the other, each ringed in its team's colour (kBaseRadius). Each team's flag sits at its base.
// The host, every 100 ms: a living enemy within kFlagReach of a flag (at its base or dropped) takes it; a teammate
// touching his team's dropped flag sends it home; a dropped flag goes home by itself after kFlagReturnMs. A carrier
// who dies (or leaves) drops it where he was. A carrier inside his own base, with his own flag at home, captures:
// his team scores, the flag goes home. The first team to the CAPTURE LIMIT (the lobby's limit slider, 1 to 10) wins,
// else the most captures when the time runs out. Each flag shows as a name over the level ("RED FLAG" / "CULTIST
// FLAG", the base's overhead name, placed where the flag is: over its base, over its carrier, or where it fell, with
// the seconds left before it goes home). The host puts the flags in the lobby's data, "rfa_ctf" ("state,x,y,z,secs,
// holder|..." each team's; state 0 home, 1 carried, 2 dropped), every 250 ms as they change; the bases go as Damage
// Control's points do ("rfa_dc"). A bot spawning heads for the other team's flag (its own base if it's carrying).
const float kBaseRadius = 5.0f, kFlagReach = 2.0f;
const DWORD kFlagReturnMs = 30000;
struct Flag { int state; float at[3]; std::wstring holder; int holderBot; DWORD droppedAt; };
Flag g_flags[2] = {};
DWORD g_ctfTickAt = 0, g_ctfPutAt = 0, g_ctfReadAt = 0;
std::string g_ctfPut, g_ctfSeen;
const wchar_t* FlagTitle(int team) { return team == 0 ? L"the Red Faction flag" : L"the Cultist flag"; }
const wchar_t* FlagShort(int team) { return team == 0 ? L"red flag" : L"blue flag"; }  // (the banner's 32 characters)
struct Person { const float* at; int team; int bot; std::wstring name; };
void People(std::vector<Person>& out) {
    out.clear();
    const DWORD now = GetTickCount();
    BYTE* const me = Player();
    if (me && !g_playerDiedAt) {
        const std::wstring name = PlayerName(me);
        out.push_back({reinterpret_cast<const float*>(me + 4), TeamOfPlayer(name), -1, name});
    }
    std::vector<BYTE*> players;
    WorldPlayers(players);
    for (BYTE* human : players) {
        if (human == me) continue;
        const std::wstring name = PlayerName(human);
        const auto remote = g_remote.find(name);
        if (remote != g_remote.end() && remote->second.diedAt && now - remote->second.diedAt < 6000) continue;
        out.push_back({reinterpret_cast<const float*>(human + 4), TeamOfPlayer(name), -1, name});
    }
    for (int i = 0; i < g_botCount && i < kMaxBots; ++i) {
        if (!g_bots[i].alive) continue;
        const void* const bot = BotObject(i);
        if (bot) out.push_back({reinterpret_cast<const float*>(static_cast<const BYTE*>(bot) + 4), BotTeam(i), i, SlotName(i) ? SlotName(i) : L""});
    }
}
bool Near(const float* a, const float* b, float across, float up) {
    const float x = a[0] - b[0], z = a[2] - b[2], y = a[1] - b[1];
    return x * x + z * z <= across * across && y <= up && y >= -up;
}
void FlagHome(int team) {
    Flag& f = g_flags[team];
    f.state = 0, f.holder.clear(), f.holderBot = -1, f.droppedAt = 0;
    if (static_cast<size_t>(team) < g_points.size()) memcpy(f.at, g_points[team == 0 ? 0 : g_points.size() - 1].at, sizeof(f.at));
}
void FlagItemsGone();
DWORD g_ctfStartedAt = 0;
void CtfStart() {
    g_ctfStartedAt = GetTickCount();
    FlagItemsGone();  // (a match before's)
    g_ctfTickAt = g_ctfPutAt = g_ctfReadAt = 0;
    g_ctfPut.clear(), g_ctfSeen.clear();
    if (g_points.size() > 2) g_points.erase(g_points.begin() + 1, g_points.end() - 1);  // (the two outer points)
    for (size_t k = 0; k < g_points.size(); ++k) {
        g_points[k].owner = static_cast<int>(k);
        g_points[k].progress = k == 0 ? -100.0f : 100.0f;
    }
    for (int t = 0; t < 2; ++t) FlagHome(t);
    if (g_points.size() < 2) rfa::Log("Capture the Flag: the level hasn't two respawn points; no bases");
}
extern DWORD g_ctfStartedAt;
void CtfHost() {
    if (g_points.size() < 2) return;
    const DWORD now = GetTickCount();
    if (g_ctfTickAt && now - g_ctfTickAt < 100) return;
    g_ctfTickAt = now;
    std::vector<Person> people;
    People(people);
    for (int t = 0; t < 2; ++t) {
        Flag& f = g_flags[t];
        const ControlPoint& home = g_points[t == 0 ? 0 : g_points.size() - 1];
        if (f.state == 1) {
            const Person* holder = nullptr;
            for (const Person& one : people)
                if (f.holderBot >= 0 ? one.bot == f.holderBot : (one.bot < 0 && one.name == f.holder)) holder = &one;
            if (!holder) {  // (dead or gone: it falls where he was)
                f.state = 2, f.droppedAt = now;
                ModeMessage(Fit(f.holder, std::wstring(L"dropped the ") + FlagShort(t)), 0);
                f.holder.clear(), f.holderBot = -1;
                continue;
            }
            memcpy(f.at, holder->at, sizeof(f.at));
            const int theirs = 1 - t;
            const ControlPoint& base = g_points[theirs == 0 ? 0 : g_points.size() - 1];
            if (holder->team == theirs && g_flags[theirs].state == 0 && Near(f.at, base.at, kBaseRadius, kPointHeight)) {
                ++g_dcScore[theirs];
                ModeMessage(Fit(f.holder, std::wstring(L"captured the ") + FlagShort(t)), 1);
                rfa::Log("Capture the Flag: %d to %d", g_dcScore[0], g_dcScore[1]);
                FlagHome(t);
            }
            continue;
        }
        if (f.state == 2 && now - f.droppedAt >= kFlagReturnMs) {
            FlagHome(t);
            ModeMessage(std::wstring(L"The ") + FlagShort(t) + L" went home", 0);
            continue;
        }
        if (f.state == 0) memcpy(f.at, home.at, sizeof(f.at));
        if (g_ctfStartedAt && now - g_ctfStartedAt < 5000) continue;  // (the start: everyone put on his side first)
        for (const Person& one : people) {
            if ((one.team != 0 && one.team != 1) || !Near(one.at, f.at, kFlagReach, 2.5f)) continue;
            if (one.team != t) {
                f.state = 1, f.holder = one.name, f.holderBot = one.bot, f.droppedAt = 0;
                ModeMessage(Fit(one.name, std::wstring(L"took the ") + FlagShort(t)), 0);
            } else if (f.state == 2) {
                FlagHome(t);
                ModeMessage(Fit(one.name, std::wstring(L"returned the ") + FlagShort(t)), 0);
            } else {
                continue;
            }
            break;
        }
    }
    if (!g_ended && g_killLimit > 0) {
        if (g_dcScore[0] >= ScoreLimit()) End("Red Faction reached the capture limit");
        else if (g_dcScore[1] >= ScoreLimit()) End("the Cultists reached the capture limit");
    }
    if (Online() && now - g_ctfPutAt >= 250) {
        std::string text;
        for (int t = 0; t < 2; ++t) {
            const Flag& f = g_flags[t];
            const int secs = f.state == 2 ? static_cast<int>((kFlagReturnMs - std::min(kFlagReturnMs, now - f.droppedAt) + 999) / 1000) : 0;
            char one[96];
            snprintf(one, sizeof(one), "%s%d,%.1f,%.1f,%.1f,%d,", t ? "|" : "", f.state, f.at[0], f.at[1], f.at[2], secs);
            text += one + Narrow(f.holder);
        }
        if (text != g_ctfPut || now - g_ctfPutAt > 3000) {
            g_ctfPut = text, g_ctfPutAt = now;
            PutLobbyData("rfa_ctf", text);
        }
    }
}
int g_flagSecs[2] = {0, 0};  // (a joiner's: the host's seconds before a dropped flag goes home)
void CtfClient() {
    const DWORD now = GetTickCount();
    if (g_ctfReadAt && now - g_ctfReadAt < 150) return;
    g_ctfReadAt = now;
    std::string text;
    if (!LobbyData("rfa_ctf", text) || text == g_ctfSeen) return;
    g_ctfSeen = text;
    const std::vector<std::string> parts = Split(text, '|');
    for (size_t t = 0; t < 2 && t < parts.size(); ++t) {
        const std::vector<std::string> f = Split(parts[t], ',');
        if (f.size() < 5) continue;
        Flag& flag = g_flags[t];
        flag.state = atoi(f[0].c_str());
        flag.at[0] = static_cast<float>(atof(f[1].c_str()));
        flag.at[1] = static_cast<float>(atof(f[2].c_str()));
        flag.at[2] = static_cast<float>(atof(f[3].c_str()));
        g_flagSecs[t] = atoi(f[4].c_str());
        flag.holder = f.size() > 5 ? Wide(f[5]) : std::wstring();
        flag.holderBot = -1;
    }
}
// Where a flag shows: over its carrier (a joiner's own view of a carrying player, where it can find him), else where
// it is.
void FlagPosition(int team, float* out) {
    const Flag& f = g_flags[team];
    memcpy(out, f.at, 3 * sizeof(float));
    if (f.state != 1) return;
    if (f.holderBot >= 0) {
        if (const void* bot = BotObject(f.holderBot)) memcpy(out, static_cast<const BYTE*>(bot) + 4, 3 * sizeof(float));
        return;
    }
    BYTE* const me = Player();
    if (me && PlayerName(me) == f.holder) { memcpy(out, me + 4, 3 * sizeof(float)); return; }
    std::vector<BYTE*> players;
    WorldPlayers(players);
    for (BYTE* human : players)
        if (PlayerName(human) == f.holder) { memcpy(out, human + 4, 3 * sizeof(float)); return; }
}
bool CarryingFlag(int team) {  // (the player carries that team's flag)
    const BYTE* const me = Player();
    return me && g_flags[team].state == 1 && g_flags[team].holderBot < 0 && g_flags[team].holder == PlayerName(me);
}

// The flags themselves: a banner on the level for each (items_3d's s_sur_cult_banner for the Cultists, a shanty banner
// for Red Faction; the first of each list the table has), made on every machine as a local prop (no physics) where
// the flag is: standing at its base or where it fell, or on its carrier's back, moved each frame. Made as the game
// makes a character's prop (guerrilla_people's PropPutOn: items_3d by name 0x7CF440, props 0x7CCF00, made 0x611000,
// the props let go 0x694580), once the item's own container (+0x18) is in (asked for with 0x908F10, 3 from 0x909210
// once loaded); moved with its function +0x28 (position, orientation, 1); taken away (0x6D5450) as the match ends.
const char* const kFlagItems[2][4] = {{"str_shanty_banner_a", "str_shanty_banner_b", "Signal_beacon", nullptr},
                                      {"s_sur_cult_banner", "str_shanty_banner_b", "Signal_beacon", nullptr}};
auto const FlagItemInfo = reinterpret_cast<BYTE*(__cdecl*)(const char* name)>(0x7CF440);
auto const FlagInitFlags = reinterpret_cast<void(__fastcall*)(DWORD* flags)>(0x465320);
auto const FlagInitWord = reinterpret_cast<void(__fastcall*)(DWORD* word)>(0x9195A0);
using FlagPropsFn = void(__fastcall*)(BYTE* props, void* edx, BYTE* item, const float* position, const float* orientation, DWORD* flags,
                                      DWORD* word, DWORD collide, float unknown, int none);
auto const FlagMakeProps = reinterpret_cast<FlagPropsFn>(0x7CCF00);
auto const FlagCreate = reinterpret_cast<BYTE*(__fastcall*)(void* world, void* edx, BYTE* props, DWORD owner)>(0x611000);
auto const FlagFreeProps = reinterpret_cast<void(__fastcall*)(BYTE* props)>(0x694580);
auto const FlagObjectAt = reinterpret_cast<BYTE*(__fastcall*)(void* world, void* edx, DWORD handle)>(0x6CB9E0);
auto const FlagDestroy = reinterpret_cast<void(__fastcall*)(void* world, void* edx, BYTE* object, bool now)>(0x6D5450);
auto const FlagContainerLoad = reinterpret_cast<bool(__cdecl*)(void* container)>(0x908F10);
auto const FlagContainerState = reinterpret_cast<int(__cdecl*)(void* container)>(0x909210);
// The containers asked for are let go again as the match ends (0x909100, cdecl: the streaming system's release, its
// count down and, at none, queued to unload): kept, they stayed loaded into the next level's loading, which stopped
// on "rfg_memmgr::enable_tiny_space when there is already memory allocated" (the user's 12:00 run).
auto const FlagContainerRelease = reinterpret_cast<void(__cdecl*)(void* container)>(0x909100);
void* g_flagContainer[2] = {nullptr, nullptr};
using FlagPlaceFn = void(__fastcall*)(BYTE* object, void* edx, const float* position, const float* orientation, int now);
DWORD g_flagItem[2] = {0xFFFFFFFF, 0xFFFFFFFF};
DWORD g_flagWornBy[2] = {0xFFFFFFFF, 0xFFFFFFFF};  // (the carrier a banner is made for; none: it stands)
bool g_flagHung[2] = {false, false};  // (hung on him; else moved after him each frame)
BYTE* g_flagInfo[2] = {nullptr, nullptr};
bool g_flagAsked[2] = {false, false}, g_flagToldMissing[2] = {false, false};
float g_flagPlaced[2][3] = {};
bool FlagItemCodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE create[] = {0x55, 0x8B, 0xEC};
        ok = memcmp(reinterpret_cast<const void*>(0x611000), create, 3) == 0 && memcmp(reinterpret_cast<const void*>(0x7CCF00), create, 3) == 0 &&
             memcmp(reinterpret_cast<const void*>(0x7CF440), create, 3) == 0 && memcmp(reinterpret_cast<const void*>(0x908F10), create, 3) == 0 &&
             memcmp(reinterpret_cast<const void*>(0x909210), create, 3) == 0;
        if (!ok) rfa::Log("Capture the Flag: the item making code isn't as expected; the flags show as names only");
    }
    return ok == 1;
}
BYTE* FlagObject(int team) {
    return g_flagItem[team] == 0xFFFFFFFF ? nullptr : FlagObjectAt(reinterpret_cast<void*>(0x1870630), nullptr, g_flagItem[team]);
}
// A banner done with: destroyed. (dep294-297 first cleared its +0x55 bit 5, and set its owner to none: either way
// the game went down at once, with no report, as a flag was taken. Plain destroying is as it was when taking flags
// worked; a dead carrier's banner is left to his body instead: FlagItems.)
void FlagGone(BYTE* object) {
    if (!object) return;
    FlagDestroy(reinterpret_cast<void*>(0x1870630), nullptr, object, true);
}
// Whether the carrier a banner hangs on (its handle) is dead or gone: not among the living people (People: each
// human's place, its +4).
bool CarrierDead(DWORD handle) {
    if (handle == 0xFFFFFFFF) return false;
    BYTE* const human = reinterpret_cast<BYTE*(__thiscall*)(void*, DWORD)>(0x6CB9E0)(reinterpret_cast<void*>(0x1870630), handle);
    if (!human) return true;
    std::vector<Person> people;
    People(people);
    for (const Person& one : people)
        if (one.at == reinterpret_cast<const float*>(human + 4)) return false;
    return true;
}
void PickupsGone();  // (below: the weapon pickups, gone with the banners)
void RfgDamage(bool on);  // (Guerrilla's damage, put back with them)
void FlagItemsGone() {
    PickupsGone();
    RfgDamage(false);
    for (int t = 0; t < 2; ++t) {
        if (BYTE* object = FlagObject(t)) FlagGone(object);
        g_flagItem[t] = 0xFFFFFFFF;
        g_flagAsked[t] = false;
        g_flagWornBy[t] = 0xFFFFFFFF;
        if (g_flagContainer[t]) {
            const BYTE start[] = {0x55, 0x8B, 0xEC};
            if (memcmp(reinterpret_cast<const void*>(0x909100), start, 3) == 0) FlagContainerRelease(g_flagContainer[t]);
            g_flagContainer[t] = nullptr;
            rfa::Log("Capture the Flag: team %d's banner let go", t);
        }
    }
}
// Where a flag's banner goes, and how it's turned: on its carrier's back (his turn), else standing where the flag is.
void FlagPlace(int team, float* at, float* turn) {
    static const float kUpright[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memcpy(turn, kUpright, sizeof(kUpright));
    FlagPosition(team, at);
    const Flag& f = g_flags[team];
    if (f.state != 1) return;
    const BYTE* carrier = nullptr;
    if (f.holderBot >= 0) carrier = static_cast<const BYTE*>(BotObject(f.holderBot));
    else {
        BYTE* const me = Player();
        if (me && PlayerName(me) == f.holder) carrier = me;
        std::vector<BYTE*> players;
        if (!carrier) WorldPlayers(players);
        for (BYTE* human : players)
            if (PlayerName(human) == f.holder) carrier = human;
    }
    if (!carrier) return;
    const float* const orient = reinterpret_cast<const float*>(carrier + 0x10);  // (right, up, forward)
    memcpy(turn, orient, 9 * sizeof(float));
    at[0] -= orient[6] * 0.35f, at[1] += 0.9f, at[2] -= orient[8] * 0.35f;
}
// The carrier of a flag, if this machine has him.
BYTE* FlagCarrierHuman(int team) {
    const Flag& f = g_flags[team];
    if (f.state != 1) return nullptr;
    if (f.holderBot >= 0) return static_cast<BYTE*>(BotObject(f.holderBot));
    BYTE* const me = Player();
    if (me && PlayerName(me) == f.holder) return me;
    std::vector<BYTE*> players;
    WorldPlayers(players);
    for (BYTE* human : players)
        if (PlayerName(human) == f.holder) return human;
    return nullptr;
}
// A carried flag's banner is worn as a pack is (guerrilla_gear's backpacks: made as a character's prop, flags | 0x400,
// owned by him, attached with 0x7B01D0 on his skeleton's spine2 bone: its tag of that name 0xD8A140, else the bone
// 0xD8A120, on <character entry +0x58>.rig_pc 0x973430), so it rides on his back; dropped or home, it's made standing.
auto const FlagAttach = reinterpret_cast<bool(__fastcall*)(BYTE* human, void* edx, BYTE* object, int point, int objectPoint, bool a, bool b)>(0x7B01D0);
auto const FlagSkeletonNamed = reinterpret_cast<BYTE*(__cdecl*)(const char* name)>(0x973430);
auto const FlagSkeletonTag = reinterpret_cast<int(__cdecl*)(BYTE* skeleton, const char* name)>(0xD8A140);
auto const FlagSkeletonBone = reinterpret_cast<int(__cdecl*)(BYTE* skeleton, const char* name)>(0xD8A120);
int FlagBackPoint(BYTE* human) {
    const BYTE* entry = *reinterpret_cast<BYTE* const*>(human + 0x4FC);
    const char* rig = entry ? *reinterpret_cast<const char* const*>(entry + 0x58) : nullptr;
    if (!rig || !*rig) return -1;
    std::string file = rig;
    const size_t dot = file.find_last_of('.');
    if (dot != std::string::npos) file.resize(dot);
    file += ".rig_pc";
    BYTE* const skeleton = FlagSkeletonNamed(file.c_str());
    if (!skeleton) return -1;
    for (const char* name : {"spine2", "Spine2", "spine1", "spine"}) {
        int point = FlagSkeletonTag(skeleton, name);
        if (point < 0) point = FlagSkeletonBone(skeleton, name);
        if (point >= 0) return point;
    }
    return -1;
}
// ---- Guerrilla's multiplayer damage (2026-12-25): in an Anarchy match the weapons hit as Red Faction: Guerrilla's
// multiplayer has them (its weapons.xtbl's "MP Overrides" entries; the explosions its rockets and charges make, its
// explosions.xtbl), set over the weapons' and explosions' records in memory as the match starts and put back as it
// ends (the campaign and Infestation keep their own). Guerrilla's multiplayer characters had 300 hit points, Anarchy's
// 1000 (character.xtbl, ch_*_mp), so every number is scaled by 1000 / 300: a weapon takes as many hits to kill as it
// did in Guerrilla. Damage to players and to NPCs (the bots) alike. [Anarchy] RfgDamage=0 leaves Armageddon's.
//
// The records (weapons_table_parser.cpp, 0x74B9D0 / 0x74D7C0): the weapon infos at [0x18F8048] ([0x18F804C] of them,
// 0xE0 each: name +0, firing mode slots +0x98 (each { modes, count }), slot count +0x9C); a firing mode 0x2C8 bytes,
// floats: Headshot_Multiplier +0x1B8, Damage_Scaling_Min { Threshold +0x23C, NPC +0x240, Player +0x244 },
// Damage_Scaling_Max { Threshold +0x254, NPC +0x258, Player +0x25C }. Explosions (0x6EAE30, cdecl (name): the table
// at 0x1888D88, 0x144 each, [0x1893498] of them, name +0): KnockdownRadius +0x34 (float), human_damage_min +0x40,
// Human_Damage_Max +0x44 (ints), as mp_explosion_overrides.xtbl's own setting reads them (0x9E9230).
struct RfgWeaponDamage {
    const char* weapon;    // (Armageddon's)
    float expect;          // (Armageddon's own Damage_Scaling_Max Player_Damage: the record's checked against it)
    float farThreshold, farDamage, nearThreshold, nearDamage, headshot;  // (Guerrilla's: far = Damage_Scaling_Max, near = _Min; no bare far / near: windows.h's macros)
    float pellets;         // (Guerrilla's shots per round / Armageddon's: a shotgun's whole blast kept)
    int refireMs, npcRefireMs;  // (Guerrilla's Default_Refire_Delay / NPC_Refire_Delay: its time to kill; 0 Armageddon's)
};
const RfgWeaponDamage kRfgWeapons[] = {
    // Armageddon      own    far thr  far   near thr near  headshot pellets      (Guerrilla's)
    // (the rail driver's headshot at 1.3, not Guerrilla's 3.0: 220 x 3 killed in one hit, 2026-12-26; 286 doesn't)
    {"rail_driver",            300, 200, 220, 0,   220, 1.3f,  1,            1050, 700},  // rail_driver
    {"shotgun",                15,  50,  15,  0,   95,  1.4f,  1,            750,  900},  // shotgun (Guerrilla's 7 pellets: kRfgHandling)
    // (the assault rifle at 1.5 times Guerrilla's damage: twice was too strong, 2026-12-26)
    {"m16",                    35,  80,  48,  30,  66,  3.0f,  1,            100,  0},    // m16 (assault rifle) x1.5
    {"enforcer",               20,  80,  24,  15,  33,  2.5f,  1,            167,  0},    // enforcer
    {"standard_bullet_pistol", 60,  120, 52,  30,  68,  3.0f,  1,            140,  250},  // edf_pistol
    {"nano_rifle",             200, 100, 180, 100, 180, 1.0f,  1,            350,  0},    // nano_rifle
    {"chain_lightning_gun",    150, 10,  33,  10,  33,  1.0f,  1,            100,  0},    // arc_welder
    // (fire rate only: their damage is their explosions', kRfgExplosions)
    {"rpg_launcher",           -1,  0,   0,   0,   0,   0,     1,            1050, 0},    // rpg_launcher
    {"charge_placer",          -1,  0,   0,   0,   0,   0,     1,            2000, 0},    // charge_placer
};
// How each one handles, as Guerrilla's multiplayer has it (the same "MP Overrides" entries; -1: Armageddon's left).
// Spreads in degrees (the record keeps radians: x 0.0174533, as the parser's Spread_* do): Spread_Max +0x1C4 / _Min
// +0x1C8, fine aim +0x1CC / +0x1D0, NPCs' +0x1D4 / +0x1D8; Range_Max / Range_Red (m); Magazine_Size (a short at +0x13E) and the shots each round fires (a byte at +0x13C,
// Shots_Per_Round); Recoil_Kick (Armageddon's Camera_Recoil_Kick +0x2B8: the same scale, both 0.9 on the rifle);
// To_Spread_Max / To_Spread_Min (Armageddon's Spread_Shots_To_Max +0x20C, an int, and Spread_Cooldown_Time_ms +0x208,
// kept as 1 / seconds); Ragdoll_Force_Shoot (Ragdoll_Force +0x17C); Autoaim_override / NPC_Autoaim (+0x210 / +0x214);
// and on the weapon itself Zoom_Magnification (+0x4C, kept as 1 / zoom) and Player_Move_Speed (+0x50).
// The shotgun's pellets: Guerrilla's spread its 7 by a 6 degree cone (Fire_Cone_Angle) with 0.2-0.4 of spread;
// Armageddon has no such cone, so its spread is that cone's half.
struct RfgHandling {
    const char* weapon;
    float spreadMin, spreadMax, fineMin, fineMax, npcMin, npcMax, rangeMax, rangeRed;
    int magazine, pellets;
    float recoil;
    int shotsToMax, coolMs;
    float ragdoll, autoaim, npcAutoaim, zoom, moveSpeed;
};
const RfgHandling kRfgHandling[] = {
    //  weapon                  spread       fine aim     NPC's        range       mag pel  recoil toMax cool  ragdoll autoaim npcAA zoom   move
    {"rail_driver",            0.3f, 1.3f,  0.0f, 0.6f,  0.35f, 2.1f, 80, 80,    4, -1,  0.0f,  2, 1900,  2.0f,  -1,     -1,   2.5f,  -1},
    {"shotgun",                3.0f, 3.2f,  3.0f, 3.2f,  0.25f, 4.0f, 24, 15,    8,  7,  1.0f,  2, 1200,  3.0f,  0.0f,   -1,   1.45f, -1},
    {"m16",                    1.0f, 2.5f,  0.67f, 1.2f, 1.2f, 3.6f,  35, 50,   40, -1,  0.9f,  5, 800,   2.2f,  -1,     -1,   1.65f, -1},
    {"enforcer",               1.0f, 2.5f,  0.5f, 1.0f,  0.75f, 1.5f, 45, 60,   32, -1,  0.5f,  3, 800,   1.8f,  1.05f,  2.5f, 1.65f, -1},
    {"standard_bullet_pistol", 0.25f, 1.3f, 0.12f, 0.7f, 0.3f, 1.0f,  65, 65,   16, -1,  1.0f,  3, 1050,  2.5f,  -1,     -1,   1.65f, 1.01f},
    {"nano_rifle",             0.45f, 1.45f, 0.2f, 0.8f, -1, -1,      120, 120,  5, -1,  0.2f, -1, -1,    -1,    -1,     -1,   -1,    -1},
    {"chain_lightning_gun",    -1, -1,      -1, -1,      -1, -1,      10, 10,   50, -1, -1,    -1, -1,    -1,    -1,     -1,   1.45f, 0.98f},
    {"rpg_launcher",           -1, -1,      -1, -1,      -1, -1,      200, 200,  2, -1, -1,    -1, -1,    -1,    -1,     -1,   -1,    -1},
    {"charge_placer",          -1, -1,      -1, -1,      -1, -1,      -1, -1,    1, -1, -1,    -1, -1,    -1,    -1,     -1,   -1,    -1},
};
// The values in use: the tables above, then the tweak file's (RfgLoadTweaks, as each match starts).
std::vector<RfgHandling> g_rfgHandling;
const float kDegrees = 0.0174532925f;
void RfgSetFloat(BYTE* at, float value);
void RfgSet(void* at, DWORD value);
void RfgHandle(const char* weapon, BYTE* info, BYTE* mode) {
    for (const RfgHandling& h : g_rfgHandling) {
        if (_stricmp(h.weapon, weapon) != 0) continue;
        auto angle = [&](int offset, float degrees) { if (degrees >= 0.0f) RfgSetFloat(mode + offset, degrees * kDegrees); };
        angle(0x1C4, h.spreadMax), angle(0x1C8, h.spreadMin), angle(0x1CC, h.fineMax), angle(0x1D0, h.fineMin);
        angle(0x1D4, h.npcMax), angle(0x1D8, h.npcMin);
        if (h.rangeMax >= 0.0f) RfgSetFloat(mode + 0x21C, h.rangeMax);
        if (h.rangeRed >= 0.0f) RfgSetFloat(mode + 0x220, h.rangeRed);
        if (h.magazine > 0 || h.pellets > 0) {  // (one word: the shots per round byte at +0x13C, the magazine's short at +0x13E)
            DWORD word = *reinterpret_cast<const DWORD*>(mode + 0x13C);
            if (h.pellets > 0) word = (word & 0xFFFFFF00u) | static_cast<BYTE>(h.pellets);
            if (h.magazine > 0) word = (word & 0x0000FFFFu) | (static_cast<DWORD>(static_cast<WORD>(h.magazine)) << 16);
            RfgSet(mode + 0x13C, word);
        }
        if (h.recoil >= 0.0f) RfgSetFloat(mode + 0x2B8, h.recoil);
        if (h.shotsToMax >= 0) RfgSet(mode + 0x20C, static_cast<DWORD>(h.shotsToMax));
        if (h.coolMs > 0) RfgSetFloat(mode + 0x208, 1.0f / (h.coolMs * 0.001f));
        if (h.ragdoll >= 0.0f) RfgSetFloat(mode + 0x17C, h.ragdoll);
        if (h.autoaim >= 0.0f) RfgSetFloat(mode + 0x210, h.autoaim);
        if (h.npcAutoaim >= 0.0f) RfgSetFloat(mode + 0x214, h.npcAutoaim);
        if (info && h.zoom > 0.0f) RfgSetFloat(info + 0x4C, 1.0f / h.zoom);
        if (info && h.moveSpeed > 0.0f) RfgSetFloat(info + 0x50, h.moveSpeed);
        return;
    }
}
struct RfgExplosionDamage { const char* name; int expectMax; float knockdown; int humanMax, humanMin; };
const RfgExplosionDamage kRfgExplosions[] = {
    {"rocket", 550, 6.5f, 1700, 280},        // the RPG's (Armageddon's projectile rpg, Guerrilla's rpg_launcher)
    {"remote_charge", 450, 5.5f, 1250, 250}, // the remote charges'
};
// (1: Guerrilla's own numbers, the players and bots given Guerrilla's 300 hit points, RfgHealth, 2026-12-26; it was
// 1000 / 300 while they kept Armageddon's 1000)
const float kRfgHealthScale = 1.0f;
const int kRfgHitPoints = 300;  // (Guerrilla's multiplayer characters', character.xtbl MP_*)

// ---- The weapons' tweak file (2026-12-26): multiplayer_weapons.ini, beside rfa_mods.ini (the game folder), every
// number above in one place, read as each multiplayer match starts (an edit counts from the next match: no build). Written with the
// built-in values when it isn't there. A section a weapon (Armageddon's name), [rocket] / [remote_charge] the
// explosions, [general] health and movement; -1 (or a key left out) keeps Armageddon's own for that value.
std::vector<RfgWeaponDamage> g_rfgWeapons;
std::vector<RfgExplosionDamage> g_rfgExplosions;
int g_rfgPlayerHp = kRfgHitPoints, g_rfgBotHp = kRfgHitPoints;
float g_rfgStrafe = 1.0f;
bool g_rfgEnabled = true;
std::wstring RfgTweakPath() {
    const std::wstring ini = rfa::IniPath();
    const size_t slash = ini.find_last_of(L"\\/");
    return (slash == std::wstring::npos ? std::wstring() : ini.substr(0, slash + 1)) + L"multiplayer_weapons.ini";
}
const char* const kRfgTitles[][2] = {
    {"rail_driver", "Rail driver"}, {"shotgun", "Shotgun"}, {"m16", "Assault rifle"}, {"enforcer", "Enforcer"},
    {"standard_bullet_pistol", "Pistol"}, {"nano_rifle", "Nano rifle"}, {"chain_lightning_gun", "Chain lightning gun (arc welder)"},
    {"rpg_launcher", "RPG (its damage: [rocket])"}, {"charge_placer", "Remote charges (their damage: [remote_charge])"},
};
const char* RfgTitle(const char* weapon) {
    for (const auto& t : kRfgTitles)
        if (strcmp(t[0], weapon) == 0) return t[1];
    return weapon;
}
const RfgHandling* RfgDefaultHandling(const char* weapon) {
    for (const RfgHandling& h : kRfgHandling)
        if (strcmp(h.weapon, weapon) == 0) return &h;
    return nullptr;
}
std::string RfgNumber(float value) {
    if (value < 0.0f) return "-1";
    char text[32];
    snprintf(text, sizeof(text), "%g", static_cast<double>(value));
    return text;
}
std::string RfgWhole(int value) { return value < 0 ? std::string("-1") : std::to_string(value); }
void RfgWriteTweaks(const std::wstring& path) {
    const char* const nl = "\r\n";
    std::string out;
    auto line = [&](const std::string& text) { out += text; out += nl; };
    line("; Multiplayer weapon tweaks: every weapon's numbers in one place, for all the multiplayer game modes (RFA-Mod).");
    line("; Read as each multiplayer match starts: save the file, then start a match (no rebuild needed).");
    line("; -1, or deleting a line, keeps Armageddon's own value. Delete this file to get the defaults back.");
    line(";");
    line("; damage_close / damage_far    damage of one hit (one pellet for the shotgun) at or inside close_range_m,");
    line(";                              and at or past far_range_m (it blends in between). Health is in [general].");
    line("; headshot                     damage x this on a headshot");
    line("; fire_delay_ms                time between shots (bot_fire_delay_ms: the bots')");
    line("; pellets                      shots each trigger pull fires");
    line("; magazine                     rounds before a reload");
    line("; range_m / red_range_m        the weapon's range, and where the reticle turns red");
    line("; spread_min / spread_max      degrees of spread, settled / after shots_to_full_spread shots");
    line(";                              (aim_spread_*: aiming down the sights; bot_spread_*: the bots')");
    line("; spread_recovery_ms           time spread takes to settle back");
    line("; recoil                       camera kick each shot");
    line("; ragdoll_force                push on a body it kills");
    line("; aim_assist / bot_aim_assist  aim help (0 none)");
    line("; zoom                         zoom when aiming (2.5 = 2.5x)");
    line("; move_speed                   how fast its holder moves (1 = normal)");
    line("");
    line("[general]");
    line("; 1 on; 0 uses Armageddon's own numbers for everything in this file");
    line("enabled=1");
    line("; hit points (Guerrilla's 300; Armageddon's 1000). Health comes back in the same time whatever this is.");
    line("player_health=" + std::to_string(kRfgHitPoints));
    line("bot_health=" + std::to_string(kRfgHitPoints));
    line("; speed sideways and backwards, as a share of forward speed (Armageddon's 0.85)");
    line("strafe_speed=1");
    for (const RfgWeaponDamage& w : kRfgWeapons) {
        line("");
        line(std::string("; ") + RfgTitle(w.weapon));
        line(std::string("[") + w.weapon + "]");
        if (w.expect >= 0.0f) {
            line("damage_close=" + RfgNumber(w.nearDamage));
            line("damage_far=" + RfgNumber(w.farDamage));
            line("close_range_m=" + RfgNumber(w.nearThreshold));
            line("far_range_m=" + RfgNumber(w.farThreshold));
            line("headshot=" + RfgNumber(w.headshot));
        }
        line("fire_delay_ms=" + RfgWhole(w.refireMs > 0 ? w.refireMs : -1));
        line("bot_fire_delay_ms=" + RfgWhole(w.npcRefireMs > 0 ? w.npcRefireMs : -1));
        const RfgHandling* h = RfgDefaultHandling(w.weapon);
        if (!h) continue;
        line("pellets=" + RfgWhole(h->pellets));
        line("magazine=" + RfgWhole(h->magazine));
        line("range_m=" + RfgNumber(h->rangeMax));
        line("red_range_m=" + RfgNumber(h->rangeRed));
        line("spread_min=" + RfgNumber(h->spreadMin));
        line("spread_max=" + RfgNumber(h->spreadMax));
        line("aim_spread_min=" + RfgNumber(h->fineMin));
        line("aim_spread_max=" + RfgNumber(h->fineMax));
        line("bot_spread_min=" + RfgNumber(h->npcMin));
        line("bot_spread_max=" + RfgNumber(h->npcMax));
        line("shots_to_full_spread=" + RfgWhole(h->shotsToMax));
        line("spread_recovery_ms=" + RfgWhole(h->coolMs));
        line("recoil=" + RfgNumber(h->recoil));
        line("ragdoll_force=" + RfgNumber(h->ragdoll));
        line("aim_assist=" + RfgNumber(h->autoaim));
        line("bot_aim_assist=" + RfgNumber(h->npcAutoaim));
        line("zoom=" + RfgNumber(h->zoom));
        line("move_speed=" + RfgNumber(h->moveSpeed));
    }
    for (const RfgExplosionDamage& e : kRfgExplosions) {
        line("");
        line(std::string("; the ") + e.name + " explosion: damage at its middle, and at the edge of its blast radius");
        line(std::string("[") + e.name + "]");
        line("damage_direct=" + std::to_string(e.humanMax));
        line("damage_edge=" + std::to_string(e.humanMin));
        line("blast_radius_m=" + RfgNumber(e.knockdown));
    }
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) { rfa::Log("Weapon tweaks: couldn't write %ls", path.c_str()); return; }
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    rfa::Log("Weapon tweaks: wrote %ls with the built-in values", path.c_str());
}
float RfgTweak(const std::wstring& path, const char* section, const char* key, float value) {
    wchar_t s[64] = {}, k[64] = {}, text[64] = {};
    MultiByteToWideChar(CP_ACP, 0, section, -1, s, 64);
    MultiByteToWideChar(CP_ACP, 0, key, -1, k, 64);
    GetPrivateProfileStringW(s, k, L"", text, 64, path.c_str());
    if (!text[0]) return value;
    wchar_t* end = nullptr;
    const float read = wcstof(text, &end);
    return end == text ? value : read;
}
void RfgLoadTweaks() {
    g_rfgWeapons.assign(std::begin(kRfgWeapons), std::end(kRfgWeapons));
    g_rfgHandling.assign(std::begin(kRfgHandling), std::end(kRfgHandling));
    g_rfgExplosions.assign(std::begin(kRfgExplosions), std::end(kRfgExplosions));
    g_rfgPlayerHp = g_rfgBotHp = kRfgHitPoints;
    g_rfgStrafe = 1.0f;
    g_rfgEnabled = true;
    const std::wstring path = RfgTweakPath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) { RfgWriteTweaks(path); return; }
    g_rfgEnabled = RfgTweak(path, "general", "enabled", 1) != 0.0f;
    g_rfgPlayerHp = static_cast<int>(RfgTweak(path, "general", "player_health", static_cast<float>(g_rfgPlayerHp)));
    g_rfgBotHp = static_cast<int>(RfgTweak(path, "general", "bot_health", static_cast<float>(g_rfgBotHp)));
    if (g_rfgPlayerHp < 1) g_rfgPlayerHp = kRfgHitPoints;
    if (g_rfgBotHp < 1) g_rfgBotHp = kRfgHitPoints;
    g_rfgStrafe = RfgTweak(path, "general", "strafe_speed", g_rfgStrafe);
    auto whole = [&](const char* section, const char* key, int value) {
        return static_cast<int>(RfgTweak(path, section, key, static_cast<float>(value)));
    };
    for (RfgWeaponDamage& w : g_rfgWeapons) {
        const char* const n = w.weapon;
        if (w.expect >= 0.0f) {
            w.nearDamage = RfgTweak(path, n, "damage_close", w.nearDamage);
            w.farDamage = RfgTweak(path, n, "damage_far", w.farDamage);
            w.nearThreshold = RfgTweak(path, n, "close_range_m", w.nearThreshold);
            w.farThreshold = RfgTweak(path, n, "far_range_m", w.farThreshold);
            w.headshot = RfgTweak(path, n, "headshot", w.headshot);
        }
        w.refireMs = whole(n, "fire_delay_ms", w.refireMs);
        w.npcRefireMs = whole(n, "bot_fire_delay_ms", w.npcRefireMs);
    }
    for (RfgHandling& h : g_rfgHandling) {
        const char* const n = h.weapon;
        h.pellets = whole(n, "pellets", h.pellets);
        h.magazine = whole(n, "magazine", h.magazine);
        h.rangeMax = RfgTweak(path, n, "range_m", h.rangeMax);
        h.rangeRed = RfgTweak(path, n, "red_range_m", h.rangeRed);
        h.spreadMin = RfgTweak(path, n, "spread_min", h.spreadMin);
        h.spreadMax = RfgTweak(path, n, "spread_max", h.spreadMax);
        h.fineMin = RfgTweak(path, n, "aim_spread_min", h.fineMin);
        h.fineMax = RfgTweak(path, n, "aim_spread_max", h.fineMax);
        h.npcMin = RfgTweak(path, n, "bot_spread_min", h.npcMin);
        h.npcMax = RfgTweak(path, n, "bot_spread_max", h.npcMax);
        h.shotsToMax = whole(n, "shots_to_full_spread", h.shotsToMax);
        h.coolMs = whole(n, "spread_recovery_ms", h.coolMs);
        h.recoil = RfgTweak(path, n, "recoil", h.recoil);
        h.ragdoll = RfgTweak(path, n, "ragdoll_force", h.ragdoll);
        h.autoaim = RfgTweak(path, n, "aim_assist", h.autoaim);
        h.npcAutoaim = RfgTweak(path, n, "bot_aim_assist", h.npcAutoaim);
        h.zoom = RfgTweak(path, n, "zoom", h.zoom);
        h.moveSpeed = RfgTweak(path, n, "move_speed", h.moveSpeed);
    }
    for (RfgExplosionDamage& e : g_rfgExplosions) {
        e.humanMax = whole(e.name, "damage_direct", e.humanMax);
        e.humanMin = whole(e.name, "damage_edge", e.humanMin);
        e.knockdown = RfgTweak(path, e.name, "blast_radius_m", e.knockdown);
    }
    rfa::Log("Weapon tweaks: read %ls", path.c_str());
}

std::vector<std::pair<DWORD*, DWORD>> g_rfgSaved;  // (each word changed, and what it was)
bool g_rfgOn = false;

void RfgSet(void* at, DWORD value) {
    g_rfgSaved.push_back({static_cast<DWORD*>(at), *static_cast<DWORD*>(at)});
    *static_cast<DWORD*>(at) = value;
}
void RfgSetFloat(BYTE* at, float value) { DWORD v; memcpy(&v, &value, 4); RfgSet(at, v); }

void RfgDamage(bool on) {
    if (on == g_rfgOn) return;
    if (!on) {
        for (auto it = g_rfgSaved.rbegin(); it != g_rfgSaved.rend(); ++it) *it->first = it->second;
        rfa::Log("Weapon damage: Armageddon's own again (%u values put back)", static_cast<unsigned>(g_rfgSaved.size()));
        g_rfgSaved.clear();
        g_rfgOn = false;
        return;
    }
    if (!rfa::IniInt(L"Anarchy", L"RfgDamage", 1)) { RFA_LOG_DETAIL_FIRST(2, "Weapon damage: Armageddon's ([Anarchy] RfgDamage=0)"); return; }
    RfgLoadTweaks();  // (multiplayer_weapons.ini: the values for this match)
    if (!g_rfgEnabled) { rfa::Log("Weapon damage: Armageddon's (multiplayer_weapons.ini [general] enabled=0)"); return; }
    g_rfgOn = true;
    BYTE* const infos = *reinterpret_cast<BYTE**>(0x18F8048);
    const int count = *reinterpret_cast<const int*>(0x18F804C);
    std::string done, skipped;
    for (const RfgWeaponDamage& w : g_rfgWeapons) {
        BYTE* info = nullptr;
        for (int i = 0; infos && i < count && i < 1024; ++i) {
            const char* name = *reinterpret_cast<const char* const*>(infos + i * 0xE0);
            if (name && _stricmp(name, w.weapon) == 0) { info = infos + i * 0xE0; break; }
        }
        if (!info) { skipped += std::string(skipped.empty() ? "" : ", ") + w.weapon + " (none)"; continue; }
        const BYTE* const slots = *reinterpret_cast<BYTE* const*>(info + 0x98);
        const int slotCount = *reinterpret_cast<const int*>(info + 0x9C);
        int changed = 0;
        bool checked = false;
        for (int s = 0; slots && s < slotCount && s < 2; ++s) {
            BYTE* const modes = *reinterpret_cast<BYTE* const*>(slots + s * 8);
            const int modeCount = *reinterpret_cast<const int*>(slots + s * 8 + 4);
            for (int m = 0; modes && m < modeCount && m < 8; ++m) {
                BYTE* const mode = modes + m * 0x2C8;
                if (w.expect < 0.0f) {  // (fire rate only: the first slot's first mode, the launcher's)
                    if (s != 0 || m != 0) break;
                    if (w.refireMs > 0) RfgSetFloat(mode + 0x158, w.refireMs * 0.001f);
                    RfgHandle(w.weapon, info, mode);
                    ++changed;
                    break;
                }
                const float own = *reinterpret_cast<const float*>(mode + 0x25C);
                if (own <= 0.0f) continue;  // (a melee swing, a launcher: no bullet damage of its own)
                if (!checked && (own < w.expect * 0.5f || own > w.expect * 2.0f)) break;  // (not the record expected)
                checked = true;
                const float farDamage = w.farDamage * w.pellets * kRfgHealthScale, nearDamage = w.nearDamage * w.pellets * kRfgHealthScale;
                RfgSetFloat(mode + 0x254, w.farThreshold);
                RfgSetFloat(mode + 0x258, farDamage);
                RfgSetFloat(mode + 0x25C, farDamage);
                RfgSetFloat(mode + 0x23C, w.nearThreshold);
                RfgSetFloat(mode + 0x240, nearDamage);
                RfgSetFloat(mode + 0x244, nearDamage);
                RfgSetFloat(mode + 0x1B8, w.headshot);
                // (the fire rate, Player_Refire_Delay_ms +0x158 / NPC_Refire_Delay_ms +0x15C, kept in seconds)
                if (w.refireMs > 0) RfgSetFloat(mode + 0x158, w.refireMs * 0.001f);
                if (w.npcRefireMs > 0) RfgSetFloat(mode + 0x15C, w.npcRefireMs * 0.001f);
                RfgHandle(w.weapon, changed == 0 ? info : nullptr, mode);  // (how it handles: spread, range, magazine, recoil, zoom...)
                ++changed;
            }
        }
        char line[160];
        if (changed && w.expect < 0.0f) {
            snprintf(line, sizeof(line), "%s every %d ms", w.weapon, w.refireMs);
            done += std::string(done.empty() ? "" : ", ") + line;
        } else if (changed) {
            snprintf(line, sizeof(line), "%s %.0f-%.0f every %d ms", w.weapon, w.farDamage * w.pellets * kRfgHealthScale,
                     w.nearDamage * w.pellets * kRfgHealthScale, w.refireMs);
            done += std::string(done.empty() ? "" : ", ") + line;
        } else {
            skipped += std::string(skipped.empty() ? "" : ", ") + w.weapon + " (its record isn't as expected)";
        }
    }
    const BYTE start[] = {0x55, 0x8B, 0xEC};
    if (memcmp(reinterpret_cast<const void*>(0x6EAE30), start, 3) == 0) {
        auto const ExplosionNamed = reinterpret_cast<BYTE*(__cdecl*)(const char*)>(0x6EAE30);
        for (const RfgExplosionDamage& e : g_rfgExplosions) {
            BYTE* const x = ExplosionNamed(e.name);
            if (!x || *reinterpret_cast<const int*>(x + 0x44) != e.expectMax) {
                skipped += std::string(skipped.empty() ? "" : ", ") + e.name + (x ? " (its record isn't as expected)" : " (none)");
                continue;
            }
            RfgSetFloat(x + 0x34, e.knockdown);
            RfgSet(x + 0x40, static_cast<DWORD>(static_cast<int>(e.humanMin * kRfgHealthScale)));
            RfgSet(x + 0x44, static_cast<DWORD>(static_cast<int>(e.humanMax * kRfgHealthScale)));
            char line[96];
            snprintf(line, sizeof(line), "%s explosion %d-%d", e.name, static_cast<int>(e.humanMin * kRfgHealthScale), static_cast<int>(e.humanMax * kRfgHealthScale));
            done += std::string(done.empty() ? "" : ", ") + line;
        }
    }
    // Guerrilla's health (2026-12-26): 300 hit points, Armageddon's multiplayer 1000. A player's comes from
    // mp_player_overrides.xtbl's max_hit_points (0x26A0804, read into him as he spawns, 0x8BBE20: human +0xF20 and
    // +0xF1C); a bot's from its character record's +4 (character.xtbl max_hit_points, set by the parser 0x886840
    // through 0x58DCA0 on the record). Both set here and put back as the match ends. Healing (0x857E10: in multiplayer
    // the regen amount x mp_player_overrides' health_regen_factor, 0x26A0808) gets 300 / 1000 of its amount, so health
    // comes back over the same time as before. The player alive now gets the 300 at once (his record's next spawn
    // does it anyway).
    {
        int* const playerMax = reinterpret_cast<int*>(0x26A0804);
        float* const regen = reinterpret_cast<float*>(0x26A0808);
        if (*playerMax > 0 && *playerMax <= 100000) {
            const int was = *playerMax;
            RfgSet(playerMax, static_cast<DWORD>(g_rfgPlayerHp));
            if (*regen > 0.0f && *regen < 100.0f) RfgSetFloat(reinterpret_cast<BYTE*>(regen), *regen * g_rfgPlayerHp / static_cast<float>(was));
            char line[96];
            snprintf(line, sizeof(line), "player health %d -> %d", was, g_rfgPlayerHp);
            done += std::string(done.empty() ? "" : ", ") + line;
        }
        for (const char* name : kCharacters) {
            BYTE* const record = reinterpret_cast<BYTE*>(infestation_enemies::CharacterByName(name));
            if (!record) continue;
            const int was = *reinterpret_cast<const int*>(record + 4);
            if (was <= 0 || was > 100000) continue;
            RfgSet(record + 4, static_cast<DWORD>(g_rfgBotHp));
            char line[96];
            snprintf(line, sizeof(line), "%s health %d -> %d", name, was, g_rfgBotHp);
            done += std::string(done.empty() ? "" : ", ") + line;
        }
        if (BYTE* const me = Player()) {  // (not kept to put back: he may be gone by then)
            int* const max = reinterpret_cast<int*>(me + 0xF20);
            float* const hp = reinterpret_cast<float*>(me + 0xF24);
            float* const cap = reinterpret_cast<float*>(me + 0x1180);
            if (*max > g_rfgPlayerHp && *max <= 100000) {
                *max = g_rfgPlayerHp;
                *reinterpret_cast<int*>(me + 0xF1C) = g_rfgPlayerHp;
                if (*cap > static_cast<float>(g_rfgPlayerHp)) *cap = static_cast<float>(g_rfgPlayerHp);
                if (*hp > static_cast<float>(g_rfgPlayerHp)) *hp = static_cast<float>(g_rfgPlayerHp);
            }
        }
    }
    // Strafing as fast as walking forward, as in Guerrilla (2026-12-26): multiplayer's movement speed (0x8BD870)
    // multiplies the player's by ((Mp_player_move_multiplier_side - 1) x (1 - how far forward he moves) + 1), the
    // tweak at 0x2271468; at 1 sideways and backwards go at the forward speed.
    float* const side = reinterpret_cast<float*>(0x2271468);
    if (*side > 0.0f && *side < 2.0f && g_rfgStrafe > 0.0f) {
        char line[96];
        snprintf(line, sizeof(line), "strafing x%.2f -> x%.2f", *side, g_rfgStrafe);
        RfgSetFloat(reinterpret_cast<BYTE*>(side), g_rfgStrafe);
        done += std::string(done.empty() ? "" : ", ") + line;
    }
    rfa::Log("Weapon damage: Guerrilla's multiplayer damage and health: %s", done.empty() ? "none" : done.c_str());
    if (!skipped.empty()) rfa::Log("Weapon damage: left as they were: %s", skipped.c_str());
}

// ---- Weapon pickups (2026-12-24): weapons standing about each map, spinning in the game's own weapon glow, as
// items_3d has them (each weapon's item: Touch_Script give_item, spin, the item_weapon looping effect). Made on every
// machine as the banners are (FlagMakeProps / FlagCreate, no physics, preplaced), at up to kPickupMost of the level's
// respawn points, spread apart (each the farthest from those already chosen), a little above the ground. The player
// takes one by walking over it (within 1.6 m): it goes onto his wheel the way the weapon assign screen puts weapons
// there (AssignWheel: into the slot that already has that weapon, its ammo filled; else the slot he holds), and the
// pickup comes back kPickupBack ms later, as another weapon. Every machine's own: on a joiner's, the pickups he sees
// are his. How many: the lobby's WEAPON PICKUPS (g_pickupAmount; OFF none).
const char* const kPickupWeapons[] = {"rail_driver", "rpg_launcher", "nano_rifle", "shotgun", "grenade_launcher",
                                      "gravitic_imploder", "plasma_thrower", "magnet_gun", "phased_plasma_rifle"};
const char* const kPickupTitles[] = {"RAIL DRIVER", "RPG", "NANO RIFLE", "SHOTGUN", "GRENADE LAUNCHER",
                                     "GRAVITIC IMPLODER", "PLASMA THROWER", "MAGNET GUN", "PLASMA RIFLE"};
const int kPickupWeaponCount = sizeof(kPickupWeapons) / sizeof(kPickupWeapons[0]);
// Taken by holding the use key (E, or the pad's X) kPickupHold ms beside one (2026-12-24: walking over them took
// them by accident); the HUD shows "HOLD E TO PICK UP ..." while one's in reach (rfa_pickup_prompt).
const DWORD kPickupHold = 500;
volatile LONG g_pickupPrompt = -1;  // (kPickupWeapons: the one in reach; -1 none)
volatile LONG g_pickupHeldPct = 0;  // (how far along the hold is, 0..100)
DWORD g_pickupHoldFrom = 0;
const int kPickupMost = 8;
const DWORD kPickupBack = 30000;
struct Pickup {
    float at[3];
    int weapon = -1;  // (kPickupWeapons)
    DWORD item = 0xFFFFFFFF;
    DWORD backAt = 0;  // (taken: made again then)
    void* container = nullptr;  // (the weapon item's container, asked for here; let go as the match ends)
};
std::vector<Pickup> g_pickups;
DWORD g_pickupsLevel = 0;
bool g_pickupsPlaced = false;
DWORD g_pickupsTriedAt = 0;

int DrawPickupWeapon(int notThis) {
    static DWORD seed = GetTickCount() ^ 0x77A1u;
    for (int tries = 0; tries < 4; ++tries) {
        seed = seed * 1103515245u + 12345u;
        const int w = static_cast<int>((seed >> 16) % kPickupWeaponCount);
        if (w != notThis) return w;
    }
    return (notThis + 1) % kPickupWeaponCount;
}

void PickupsGone() {
    const BYTE start[] = {0x55, 0x8B, 0xEC};
    const bool release = memcmp(reinterpret_cast<const void*>(0x909100), start, 3) == 0;
    for (Pickup& p : g_pickups) {
        if (p.item != 0xFFFFFFFF)
            if (BYTE* object = FlagObjectAt(reinterpret_cast<void*>(0x1870630), nullptr, p.item)) FlagGone(object);
        p.item = 0xFFFFFFFF;
        if (p.container && release) FlagContainerRelease(p.container);
        p.container = nullptr;
    }
    if (!g_pickups.empty()) rfa::Log("Pickups: %u weapon pickup(s) taken away", static_cast<unsigned>(g_pickups.size()));
    g_pickups.clear();
    g_pickupsPlaced = false;
    InterlockedExchange(&g_pickupPrompt, -1);
}

void PlacePickups() {
    std::vector<std::pair<const float*, DWORD>> spawns;
    RespawnObjects(spawns);
    if (spawns.size() < 2) {
        RFA_LOG_DETAIL_FIRST(2, "Pickups: the level has %u respawn point(s); no weapon pickups", static_cast<unsigned>(spawns.size()));
        g_pickupsPlaced = true;
        return;
    }
    std::vector<size_t> chosen;
    // (the first: the respawn point farthest from the level's middle is a team's base in the team modes; start at
    // the one nearest the middle instead, then spread out)
    float middle[3] = {};
    for (const auto& sp : spawns) middle[0] += sp.first[0], middle[1] += sp.first[1], middle[2] += sp.first[2];
    for (float& m : middle) m /= static_cast<float>(spawns.size());
    size_t first = 0;
    for (size_t i = 1; i < spawns.size(); ++i)
        if (Distance2(spawns[i].first, middle) < Distance2(spawns[first].first, middle)) first = i;
    chosen.push_back(first);
    // (how many: the lobby's WEAPON PICKUPS, from half the respawn points (NORMAL, at most kPickupMost) down to a
    // quarter (FEW) or up to every one of them (LOTS), the closer together the more there are)
    const size_t half = std::max<size_t>(2, spawns.size() / 2);
    const size_t kMost[5] = {0, std::max<size_t>(1, half / 2), std::min<size_t>(kPickupMost, half),
                             std::min<size_t>(12, half * 3 / 2), std::min<size_t>(16, spawns.size())};
    const float kApart[5] = {10.0f, 14.0f, 10.0f, 7.0f, 4.0f};
    const int amount = std::max(0, std::min(4, g_pickupAmount));
    const size_t most = std::min(kMost[amount], spawns.size());
    const float apart = kApart[amount];
    while (chosen.size() < most) {
        size_t best = spawns.size();
        float bestNear = 0;
        for (size_t i = 0; i < spawns.size(); ++i) {
            float nearest = 1e30f;
            for (size_t c : chosen) nearest = std::min(nearest, Distance2(spawns[i].first, spawns[c].first));
            if (nearest > bestNear) bestNear = nearest, best = i;
        }
        if (best == spawns.size() || bestNear < apart * apart) break;  // (none left far enough from the others)
        chosen.push_back(best);
    }
    int last = -1;
    for (size_t c : chosen) {
        Pickup p;
        // (beside the respawn point, not on it: whoever comes back there isn't standing in it)
        p.at[0] = spawns[c].first[0] + 1.5f, p.at[1] = spawns[c].first[1] + 0.7f, p.at[2] = spawns[c].first[2] + 1.5f;
        p.weapon = last = DrawPickupWeapon(last);
        g_pickups.push_back(p);
    }
    g_pickupsPlaced = true;
    rfa::Log("Pickups: %u weapon pickup(s) placed at the level's respawn points (of %u; WEAPON PICKUPS %d)", static_cast<unsigned>(g_pickups.size()),
             static_cast<unsigned>(spawns.size()), amount);
}

// The weapon onto the player's wheel: into the slot that has it already (refilled), else the slot of what he holds
// (human +0x1388, the equipped inventory item, as the assign screen's code reads it (0x84E840, thiscall (human,
// hand): +0x1388 + hand * 4); its selection slot +0x10), else the first. (+0xC90 is Guerrilla's: here it read past
// the record, 2026-12-24's crash.)
bool PickupGive(BYTE* player, const char* weapon) {
    const BYTE expected[] = {0x55, 0x8B, 0xEC};
    if (memcmp(reinterpret_cast<const void*>(0x5AA490), expected, sizeof(expected)) != 0) return false;
    const int id = WeaponId(weapon);
    if (id < 0) {
        RunCommand("give_player_item %s", weapon);
        rfa::Log("Pickups: %s given the console's way (no inventory record)", weapon);
        return true;
    }
    const DWORD info = WeaponInfoByName(weapon);
    int slot = -1;
    const DWORD head = *reinterpret_cast<const DWORD*>(player + 0x109C);
    DWORD item = head;
    for (int n = 0; item && n < 16; ++n) {
        if (*reinterpret_cast<const DWORD*>(item + 8) == info) {
            const int s = *reinterpret_cast<const int*>(item + 0x10);
            if (s >= 0 && s < 4) slot = s;
        }
        item = *reinterpret_cast<const DWORD*>(item);
        if (item == head) break;
    }
    if (slot < 0) {
        const DWORD held = *reinterpret_cast<const DWORD*>(player + 0x1388);
        if (held) {
            const int s = *reinterpret_cast<const int*>(held + 0x10);
            if (s >= 0 && s < 4) slot = s;
        }
    }
    if (slot < 0) slot = 0;
    char ids[4] = {-1, -1, -1, -1};
    ids[slot] = static_cast<char>(id);
    AssignWheel(player, ids, 0);
    rfa::Log("Pickups: the player took the %s (wheel slot %d)", weapon, slot + 1);
    return true;
}

void Pickups() {
    if (!g_active || g_ended || !FlagItemCodeOk()) return;
    const DWORD level = infestation_waves::CurrentLevel();
    if (level != g_pickupsLevel) {  // (another level: the old ones went with it)
        g_pickups.clear();
        g_pickupsPlaced = false;
        g_pickupsLevel = level;
    }
    const DWORD now = GetTickCount();
    if (!g_pickupsPlaced) {
        if (now - g_pickupsTriedAt < 2000) return;
        g_pickupsTriedAt = now;
        if (g_pickupAmount <= 0) { g_pickupsPlaced = true; rfa::Log("Pickups: off (WEAPON PICKUPS)"); return; }
        PlacePickups();
    }
    BYTE* const me = Player();
    const bool alive = me && !g_playerDiedAt;
    const bool holding = GameFocused() && ((GetAsyncKeyState('E') & 0x8000) || (PadButtons() & 0x4000));  // (XINPUT_GAMEPAD_X)
    Pickup* reach = nullptr;
    float reachNear = 2.0f * 2.0f + 0.7f * 0.7f;
    for (Pickup& p : g_pickups) {
        BYTE* object = p.item == 0xFFFFFFFF ? nullptr : FlagObjectAt(reinterpret_cast<void*>(0x1870630), nullptr, p.item);
        if (p.item != 0xFFFFFFFF && !object) {  // (gone without us: the game's own touch took it)
            p.item = 0xFFFFFFFF;
            p.backAt = now + kPickupBack;
            rfa::Log("Pickups: the %s at %.1f %.1f %.1f went by itself (the game's own touch?)", kPickupWeapons[p.weapon], p.at[0], p.at[1], p.at[2]);
            continue;
        }
        if (object) {
            if (alive) {
                const float d = Distance2(reinterpret_cast<const float*>(me + 4), p.at);
                if (d < reachNear) reachNear = d, reach = &p;
            }
            continue;
        }
        if (p.backAt && static_cast<int>(now - p.backAt) < 0) continue;
        if (p.backAt) p.weapon = DrawPickupWeapon(p.weapon), p.backAt = 0;
        BYTE* const info = FlagItemInfo(kPickupWeapons[p.weapon]);
        void* const container = info ? *reinterpret_cast<void* const*>(info + 0x18) : nullptr;
        if (!container) {
            RFA_LOG_DETAIL_FIRST(4, "Pickups: items_3d has no %s; another weapon", kPickupWeapons[p.weapon]);
            p.weapon = DrawPickupWeapon(p.weapon);
            continue;
        }
        if (FlagContainerState(container) != 3) {
            if (!p.container && FlagContainerLoad(container)) p.container = container;
            continue;
        }
        static const float kUpright[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        DWORD flags = 0, word = 0;
        FlagInitFlags(&flags);
        flags |= 0x2 | 0x40;  // (no physics: it stays where it's put; preplaced)
        FlagInitWord(&word);
        alignas(16) BYTE props[64] = {};
        FlagMakeProps(props, nullptr, info, p.at, kUpright, &flags, &word, *reinterpret_cast<const DWORD*>(0x1975E94), -1.0f, -1);
        object = FlagCreate(reinterpret_cast<void*>(0x1870630), nullptr, props, 0xFFFFFFFF);
        FlagFreeProps(props);
        if (!object) { RFA_LOG_DETAIL_FIRST(4, "Pickups: the %s couldn't be made", kPickupWeapons[p.weapon]); p.backAt = now + 5000; continue; }
        p.item = *reinterpret_cast<const DWORD*>(object + 0x68);
        RFA_LOG_DETAIL_FIRST(24, "Pickups: a %s at %.1f %.1f %.1f (%08X)", kPickupWeapons[p.weapon], p.at[0], p.at[1], p.at[2], p.item);
    }
    if (!reach) {
        InterlockedExchange(&g_pickupPrompt, -1);
        InterlockedExchange(&g_pickupHeldPct, 0);
        g_pickupHoldFrom = 0;
        return;
    }
    InterlockedExchange(&g_pickupPrompt, reach->weapon);
    if (!holding) {
        g_pickupHoldFrom = 0;
        InterlockedExchange(&g_pickupHeldPct, 0);
        return;
    }
    if (!g_pickupHoldFrom) g_pickupHoldFrom = now | 1;
    const DWORD held = now - g_pickupHoldFrom;
    InterlockedExchange(&g_pickupHeldPct, static_cast<LONG>(std::min<DWORD>(100, held * 100 / kPickupHold)));
    if (held < kPickupHold) return;
    g_pickupHoldFrom = 0;
    InterlockedExchange(&g_pickupHeldPct, 0);
    InterlockedExchange(&g_pickupPrompt, -1);
    PickupGive(me, kPickupWeapons[reach->weapon]);
    if (BYTE* object = FlagObjectAt(reinterpret_cast<void*>(0x1870630), nullptr, reach->item)) FlagGone(object);
    reach->item = 0xFFFFFFFF;
    reach->backAt = now + kPickupBack;
}
// rfa_pickup_prompt() -> the weapon pickup in the player's reach ("RAIL DRIVER"; nil none), how far his hold is (0..100).
const char* PickupPromptTitle(int* pct) {
    const LONG w = g_pickupPrompt;
    if (pct) *pct = static_cast<int>(g_pickupHeldPct);
    return w >= 0 && w < kPickupWeaponCount && g_active && !g_ended ? kPickupTitles[w] : nullptr;
}

void FlagItems() {
    if (g_mode != 3 || !g_active || g_ended || !FlagItemCodeOk() || g_points.size() < 2) return;
    for (int t = 0; t < 2; ++t) {
        float at[3], turn[9];
        FlagPlace(t, at, turn);
        BYTE* const carrier = FlagCarrierHuman(t);
        const DWORD wearer = carrier ? *reinterpret_cast<const DWORD*>(carrier + 0x68) : 0xFFFFFFFF;
        BYTE* object = FlagObject(t);
        if (object && wearer != g_flagWornBy[t]) {  // (picked up, dropped, or another carrier: made again)
            // (a killed carrier's banner stays on his body, as the things a character carries do, for the game to
            // clear away with him: destroyed while it hung on him, it lived on, and once his body went the game's
            // placing of attached things, 0x7B0C80, read the parent that wasn't there and crashed, 2026-12-24)
            if (g_flagHung[t] && CarrierDead(g_flagWornBy[t]))
                RFA_LOG_DETAIL_FIRST(10, "Capture the Flag: team %d's banner left on its dead carrier %08X", t, g_flagWornBy[t]);
            else
                FlagGone(object);
            object = nullptr;
            g_flagItem[t] = 0xFFFFFFFF;
        }
        if (!object) {
            g_flagItem[t] = 0xFFFFFFFF;
            g_flagWornBy[t] = 0xFFFFFFFF;
            if (!g_flagInfo[t])
                for (int i = 0; kFlagItems[t][i] && !g_flagInfo[t]; ++i) {
                    BYTE* const info = FlagItemInfo(kFlagItems[t][i]);
                    if (info && *reinterpret_cast<void* const*>(info + 0x18)) {
                        g_flagInfo[t] = info;
                        rfa::Log("Capture the Flag: %s's flag is items_3d's %s", t == 0 ? "Red Faction" : "the Cultists", kFlagItems[t][i]);
                    }
                }
            if (!g_flagInfo[t]) {
                if (!g_flagToldMissing[t]) g_flagToldMissing[t] = true, rfa::Log("Capture the Flag: no banner item for team %d; its flag shows as a name only", t);
                continue;
            }
            void* const container = *reinterpret_cast<void* const*>(g_flagInfo[t] + 0x18);
            if (FlagContainerState(container) != 3) {
                if (!g_flagAsked[t] && !g_flagContainer[t]) {
                    g_flagAsked[t] = true;
                    if (FlagContainerLoad(container)) g_flagContainer[t] = container;
                    rfa::Log("Capture the Flag: loading team %d's banner", t);
                }
                continue;
            }
            DWORD flags = 0, word = 0;
            FlagInitFlags(&flags);
            flags |= 0x2 | 0x40;  // (no physics: it stays where it's put; preplaced: the game doesn't clear it away as a dropped item)
            if (carrier) flags |= 0x400;  // (a character's prop: worn)
            FlagInitWord(&word);
            if (carrier) word = *reinterpret_cast<const DWORD*>(carrier + 0x224);
            alignas(16) BYTE props[64] = {};
            FlagMakeProps(props, nullptr, g_flagInfo[t], at, turn, &flags, &word, *reinterpret_cast<const DWORD*>(0x1975E94), -1.0f, -1);
            object = FlagCreate(reinterpret_cast<void*>(0x1870630), nullptr, props, carrier ? wearer : 0xFFFFFFFF);
            FlagFreeProps(props);
            if (!object) { RFA_LOG_DETAIL_FIRST(4, "Capture the Flag: team %d's banner couldn't be made", t); continue; }
            g_flagItem[t] = *reinterpret_cast<const DWORD*>(object + 0x68);
            memcpy(g_flagPlaced[t], at, sizeof(at));
            if (carrier) {
                using SetOwnerFn = void(__fastcall*)(BYTE* object, void* edx, DWORD owner, int unknown);
                const SetOwnerFn setOwner = reinterpret_cast<SetOwnerFn>((*reinterpret_cast<void***>(object))[0xA0 / 4]);
                setOwner(object, nullptr, wearer, 0);
                const int point = FlagBackPoint(carrier);
                g_flagHung[t] = FlagAttach(carrier, nullptr, object, point, -1, false, true);
                if (g_flagHung[t]) {
                    g_flagWornBy[t] = wearer;
                    RFA_LOG_DETAIL_FIRST(20, "Capture the Flag: team %d's banner on %08X's back (point %d)", t, wearer, point);
                } else {
                    rfa::Log("Capture the Flag: team %d's banner couldn't be hung on its carrier (point %d); it follows him", t, point);
                    g_flagWornBy[t] = wearer;
                }
            } else {
                rfa::Log("Capture the Flag: team %d's banner made at %.1f %.1f %.1f (%08X)", t, at[0], at[1], at[2], g_flagItem[t]);
            }
            continue;
        }
        if (carrier && g_flagHung[t]) continue;  // (it rides on him)
        if (Distance2(at, g_flagPlaced[t]) < 0.0004f) continue;
        const FlagPlaceFn place = reinterpret_cast<FlagPlaceFn>((*reinterpret_cast<void***>(object))[10]);
        place(object, nullptr, at, turn, 1);
        memcpy(g_flagPlaced[t], at, sizeof(at));
    }
}

// The bots' orders in the point modes, the host's, every 2 s: given as the scripts give a squad orders (sf_af_orders,
// 0x800DB0): an orders record (0x425090 makes it: +0 the kind, +4 the team, +8 a place, +0x14 a target's handle) made
// into orders by the orders keeper (0x509B90, thiscall on 0x12E52A0; [0xF831A4] none) and handed to the squad
// (0x80F6F0, thiscall on the squad: SpawnCreate's). The kinds (0x1102128's names): 2 Defend (go to the place and hold
// it), 4 Immediate Attack (hunt the target). Capture the Flag: a bot carrying the flag goes home; the bots whose team's
// flag is carried hunt its carrier (all of them while it's on its way); else two in three of each team go for the
// other team's flag (to its base, or where it fell; once a teammate has it, home with him) and one in three holds the
// base (or goes to its flag where it fell, to send it home). Damage Control: each bot holds the nearest point its team
// doesn't hold (once all are, the nearest one being taken back, else its nearest).
using OrdersInitFn = void*(__fastcall*)(BYTE* orders);
using OrdersMakeFn = DWORD(__fastcall*)(void* keeper, void* edx, BYTE* orders);
using OrdersGiveFn = void(__fastcall*)(void* squad, void* edx, DWORD orders);
auto const OrdersInit = reinterpret_cast<OrdersInitFn>(0x425090);
auto const OrdersMake = reinterpret_cast<OrdersMakeFn>(0x509B90);
auto const OrdersGive = reinterpret_cast<OrdersGiveFn>(0x80F6F0);
void* g_botSquad[kMaxBots] = {};
struct BotOrder { int kind; DWORD target; float at[3]; DWORD at_ms; };
BotOrder g_botOrder[kMaxBots] = {};
DWORD g_ordersAt = 0;
bool OrdersCodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE make[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x89, 0x4D};
        const BYTE give[] = {0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC, 0x8B};
        ok = memcmp(reinterpret_cast<const void*>(0x509B90), make, sizeof(make)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0x80F6F0), give, sizeof(give)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0x425090), give, sizeof(give)) == 0;
        rfa::Log(ok ? "Bots: orders in the point modes" : "Bots: the squad orders code isn't as expected; the bots keep hunting");
    }
    return ok == 1;
}
void GiveOrders(int slot, int kind, const float* at, DWORD target, bool moving = false) {
    BotOrder& last = g_botOrder[slot];
    const DWORD now = GetTickCount();
    if (last.kind == kind && last.target == target && (moving || Distance2(last.at, at) < 3.0f * 3.0f) && now - last.at_ms < 20000) return;
    alignas(16) BYTE orders[0x40] = {};
    OrdersInit(orders);
    const int team = BotTeam(slot);
    *reinterpret_cast<int*>(orders + 0) = kind;
    *reinterpret_cast<int*>(orders + 4) = team == 0 || team == 1 ? kBotTeamSides[team] : SideOf(slot);
    memcpy(orders + 8, at, 3 * sizeof(float));
    *reinterpret_cast<DWORD*>(orders + 0x14) = target;
    const DWORD made = OrdersMake(reinterpret_cast<void*>(0x12E52A0), nullptr, orders);
    if (made == *reinterpret_cast<const DWORD*>(0xF831A4)) {
        static int told = 0;
        if (told < 20) ++told, rfa::Log("Bots: orders %d for bot %d not made (the orders keeper refused them)", kind, slot + 1);
        return;
    }
    OrdersGive(g_botSquad[slot], nullptr, made);
    // The squad's leash (squad +0x148 its kind: 0 none, 1 small sphere, 2 medium, 3 large, 4 box; +0x144 what it's
    // tied to; sf_update_leash sets them with 0x810990): tied to the place it's sent (its target there), with a medium
    // sphere, so the squad goes there and stays about it; hunting someone, no leash.
    BYTE* const squad = static_cast<BYTE*>(g_botSquad[slot]);
    static int toldLeash = 0;
    if (toldLeash < 3) ++toldLeash, rfa::Log("Bots: bot %d's squad leash was kind %d on %08X", slot + 1, *reinterpret_cast<const int*>(squad + 0x148),
                                         *reinterpret_cast<const DWORD*>(squad + 0x144));
    if (kind == 4 || target == 0xFFFFFFFF) {
        *reinterpret_cast<int*>(squad + 0x148) = 0;
        *reinterpret_cast<DWORD*>(squad + 0x144) = 0xFFFFFFFF;
    } else {
        *reinterpret_cast<int*>(squad + 0x148) = 2;
        *reinterpret_cast<DWORD*>(squad + 0x144) = target;
    }
    last.kind = kind, last.target = target, last.at_ms = now;
    memcpy(last.at, at, sizeof(last.at));
    static int logged = 0;
    if (logged < 150 && (kind != 4 || target != last.target || logged < 40))
        ++logged, rfa::Log("Bots: bot %d orders %d (%s) at %.1f %.1f %.1f (target %08X)", slot + 1, kind,
                           kind == 2 ? "Defend" : kind == 3 ? "Attack" : kind == 4 ? "Immediate Attack" : kind == 29 ? "Stalk" : kind == 31 ? "Move Attack" : kind == 34 ? "Chase and Shoot" : "?", at[0], at[1], at[2], target);
}
// A bot sent somewhere (the flag, home, a point): ordered to move there (the kinds below, on something there: the
// flag's banner, the base's or point's respawn point), then to defend the place once it's within 4 m. Defend, Attack
// and Immediate Attack on such a target left the bots where they stood (the user's 11:56 run: 160 m away for a minute
// under each), so the moving kinds come first: 31 Move Attack (moving while it fights), 34 Chase and Shoot, 29 Stalk,
// then 4 Immediate Attack. If a bot hasn't got 2 m nearer in 6 s, the next kind is tried, and said; the first kind
// seen to move a bot is the one every bot starts with from then on (said once).
const int kTravelKinds[] = {31, 34, 29, 4, 3};
const int kTravelKindCount = sizeof(kTravelKinds) / sizeof(kTravelKinds[0]);
int g_travelBest = 0;  // (the kind seen to work)
bool g_travelBestKnown = false;
int g_travelKind[kMaxBots] = {};
float g_travelFrom[kMaxBots] = {};
DWORD g_travelSince[kMaxBots] = {};
float g_travelGoal[kMaxBots][3] = {};
bool g_arrived[kMaxBots] = {};
float g_arrivedAt[kMaxBots][3] = {};
void Travel(int slot, const float* botAt, const float* at, DWORD target, bool moving = false) {
    const float d = sqrtf(Distance2(botAt, at));
    // (there: hold the place; once there, it holds until it's 12 m off, fighting about it, rather than turning back
    // and forth at the edge)
    if (g_arrived[slot] && Distance2(g_arrivedAt[slot], at) > 4.0f * 4.0f) g_arrived[slot] = false;
    if (d < 5.0f || (g_arrived[slot] && d < 12.0f && !moving)) {
        if (!g_arrived[slot]) g_arrived[slot] = true, memcpy(g_arrivedAt[slot], at, sizeof(g_arrivedAt[slot]));
        GiveOrders(slot, 2, at, target, moving);
        g_travelSince[slot] = 0;
        return;
    }
    g_arrived[slot] = false;
    const DWORD now = GetTickCount();
    if (!g_travelSince[slot] || Distance2(g_travelGoal[slot], at) > 4.0f * 4.0f) {
        if (!g_travelSince[slot]) g_travelKind[slot] = g_travelBest;
        g_travelSince[slot] = now, g_travelFrom[slot] = d;
        memcpy(g_travelGoal[slot], at, sizeof(g_travelGoal[slot]));
    } else if (now - g_travelSince[slot] >= 6000) {
        if (g_travelFrom[slot] - d < 2.0f && d > 15.0f) {  // (stuck far off: another kind; near, it's fighting there)
            g_travelKind[slot] = (g_travelKind[slot] + 1) % kTravelKindCount;
            rfa::Log("Bots: bot %d hasn't moved nearer (%.1f m away); trying orders %d", slot + 1, d, kTravelKinds[g_travelKind[slot]]);
            g_botOrder[slot].at_ms = 0;  // (given again now)
        } else if (!g_travelBestKnown || g_travelBest != g_travelKind[slot]) {
            if (!g_travelBestKnown) rfa::Log("Bots: orders %d move the bots (bot %d went %.1f m nearer in 6 s)", kTravelKinds[g_travelKind[slot]], slot + 1, g_travelFrom[slot] - d);
            g_travelBest = g_travelKind[slot], g_travelBestKnown = true;
        }
        g_travelSince[slot] = now, g_travelFrom[slot] = d;
    }
    GiveOrders(slot, kTravelKinds[g_travelKind[slot]], at, target, moving);
}
DWORD HumanHandle(const void* human) { return human ? *reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(human) + 0x68) : 0xFFFFFFFF; }
const BYTE* FlagCarrier(int team) {
    const Flag& f = g_flags[team];
    if (f.state != 1) return nullptr;
    if (f.holderBot >= 0) return static_cast<const BYTE*>(BotObject(f.holderBot));
    BYTE* const me = Player();
    if (me && PlayerName(me) == f.holder) return me;
    std::vector<BYTE*> players;
    WorldPlayers(players);
    for (BYTE* human : players)
        if (PlayerName(human) == f.holder) return human;
    return nullptr;
}
// The bots' brain (the host's, every 500 ms). Each bot has a lasting job, kept until there's a reason to change it
// (dep287: the jobs were worked out afresh every second from the bots' order in the list, so a death reshuffled
// every bot's, and the bots turned back and forth between two goals):
// Capture the Flag, by each bot's place among its team's bots (by slot, alive or not, so it doesn't shift): one in
// three defends (its base; an enemy within 25 m of it, it goes for him), the others attack (the other team's flag,
// at its base or where it fell). Over the jobs: the carrier goes straight home (and holds there while his own flag's
// away); the two nearest bots go to their own flag where it fell, to send it home; while the other team has their
// flag, the defenders and every bot within 60 m of the carrier (at least half the team) hunt him; while a teammate
// carries theirs, the attackers within 60 m escort him (with him, on him), the rest go on for... home, to meet him.
// Damage Control: the points shared out: each point the team holds keeps one defender (three while the other team's
// inside it), the rest go for the points it doesn't hold, spread across them (the nearest first); a bot keeps its
// point while it's still wanted there, else the nearest point still short of bots; once all are held they're spread
// over all three. A bot whose point is held and quiet for 20 s may be sent where it's wanted more.
struct BotBrain { int point; DWORD pointSince; int job; };  // (job: the last, for the log)
BotBrain g_brain[kMaxBots] = {};
DWORD g_brainLevel = 0;
const float* PersonAt(const std::vector<Person>& people, int bot) {
    for (const Person& one : people) if (one.bot == bot) return one.at;
    return nullptr;
}
int TeamRank(int slot, int* count) {  // (its place among its team's bots, by slot; and how many)
    const int team = BotTeam(slot);
    int rank = 0, n = 0;
    for (int i = 0; i < g_botCount && i < kMaxBots; ++i) {
        if (BotTeam(i) != team) continue;
        if (i < slot) ++rank;
        ++n;
    }
    if (count) *count = n;
    return rank;
}
void SayJob(int slot, int job, const char* what) {
    if (g_brain[slot].job == job) return;
    g_brain[slot].job = job;
    static int told = 0;
    if (told < 200) ++told, rfa::Log("Bots: bot %d (%ls) now %s", slot + 1, SlotName(slot) ? SlotName(slot) : L"?", what);
}
void CtfBrain(const std::vector<Person>& people) {
    const int home0 = 0, home1 = static_cast<int>(g_points.size()) - 1;
    // The bots of each team, by distance to its own fallen flag and to the other team's carrier
    for (int team = 0; team < 2; ++team) {
        const Flag& mine = g_flags[team];
        const Flag& theirs = g_flags[1 - team];
        const ControlPoint& home = g_points[team == 0 ? home0 : home1];
        const ControlPoint& away = g_points[team == 0 ? home1 : home0];
        const DWORD homeTarget = mine.state == 0 && g_flagItem[team] != 0xFFFFFFFF ? g_flagItem[team] : home.handle;
        const BYTE* const thief = mine.state == 1 ? FlagCarrier(team) : nullptr;  // (theirs, carrying ours)
        const BYTE* const ours = theirs.state == 1 ? FlagCarrier(1 - team) : nullptr;  // (ours, carrying theirs)
        std::vector<std::pair<float, int>> toFallen, toThief;
        int teamBots = 0;
        for (int i = 0; i < g_botCount && i < kMaxBots; ++i) {
            if (BotTeam(i) != team || !g_bots[i].alive || !g_botSquad[i]) continue;
            const float* at = PersonAt(people, i);
            if (!at) continue;
            ++teamBots;
            if (theirs.state == 1 && theirs.holderBot == i) continue;
            if (mine.state == 2) toFallen.push_back({Distance2(at, mine.at), i});
            if (thief) toThief.push_back({Distance2(at, reinterpret_cast<const float*>(thief + 4)), i});
        }
        std::sort(toFallen.begin(), toFallen.end());
        std::sort(toThief.begin(), toThief.end());
        for (int i = 0; i < g_botCount && i < kMaxBots; ++i) {
            if (BotTeam(i) != team || !g_bots[i].alive || !g_botSquad[i]) continue;
            const float* at = PersonAt(people, i);
            if (!at) continue;
            int count = 0;
            const int rank = TeamRank(i, &count);
            const bool defender = count >= 2 && rank % 3 == 1;
            // 1. Carrying theirs: home
            if (theirs.state == 1 && theirs.holderBot == i) {
                SayJob(i, 1, "carries the flag home");
                Travel(i, at, home.at, homeTarget);
                continue;
            }
            // 2. Our flag on the ground: the two nearest return it
            bool returning = false;
            for (size_t k = 0; k < toFallen.size() && k < 2; ++k) returning = returning || toFallen[k].second == i;
            if (returning) {
                SayJob(i, 2, "returns its flag");
                Travel(i, at, mine.at, g_flagItem[team] != 0xFFFFFFFF ? g_flagItem[team] : home.handle);
                continue;
            }
            // 3. Our flag carried off: hunt the carrier
            if (thief) {
                int rankThief = 0;
                for (size_t k = 0; k < toThief.size(); ++k) if (toThief[k].second == i) rankThief = static_cast<int>(k);
                const float d2 = Distance2(at, reinterpret_cast<const float*>(thief + 4));
                if (defender || d2 < 60.0f * 60.0f || rankThief < (teamBots + 1) / 2) {
                    SayJob(i, 3, "hunts the flag carrier");
                    GiveOrders(i, 4, reinterpret_cast<const float*>(thief + 4), HumanHandle(thief), true);
                    continue;
                }
            }
            // 4. A teammate has theirs: escort him
            if (ours && !defender) {
                const float* carrierAt = reinterpret_cast<const float*>(ours + 4);
                if (Distance2(at, carrierAt) < 60.0f * 60.0f) {
                    SayJob(i, 4, "escorts the flag carrier");
                    Travel(i, at, carrierAt, HumanHandle(ours), true);
                } else {
                    SayJob(i, 5, "heads home to meet the carrier");
                    Travel(i, at, home.at, homeTarget);
                }
                continue;
            }
            // 5. Defender: hold the base, or go for whoever's at it
            if (defender) {
                const Person* intruder = nullptr;
                float best = 25.0f * 25.0f;
                for (const Person& one : people) {
                    if (one.team != 1 - team) continue;
                    const float d = Distance2(one.at, home.at);
                    if (d < best) best = d, intruder = &one;
                }
                if (intruder) {
                    const BYTE* const human = reinterpret_cast<const BYTE*>(intruder->at) - 4;  // (People's: the human's +4)
                    if (human) {
                        SayJob(i, 6, "defends the base against an intruder");
                        GiveOrders(i, 4, intruder->at, HumanHandle(human), true);
                        continue;
                    }
                }
                SayJob(i, 7, "defends the base");
                Travel(i, at, home.at, homeTarget);
                continue;
            }
            // 6. Attacker: their flag
            SayJob(i, 8, theirs.state == 2 ? "goes for the dropped enemy flag" : "attacks the enemy flag");
            Travel(i, at, theirs.at, g_flagItem[1 - team] != 0xFFFFFFFF ? g_flagItem[1 - team] : away.handle);
        }
    }
}
void DcBrain(const std::vector<Person>& people) {
    const int n = static_cast<int>(g_points.size());
    if (n <= 0) return;
    const DWORD now = GetTickCount();
    for (int team = 0; team < 2; ++team) {
        std::vector<int> bots;
        for (int i = 0; i < g_botCount && i < kMaxBots; ++i)
            if (BotTeam(i) == team && g_bots[i].alive && g_botSquad[i] && PersonAt(people, i)) bots.push_back(i);
        if (bots.empty()) continue;
        // How many each point wants
        std::vector<int> want(n, 0), have(n, 0);
        int left = static_cast<int>(bots.size());
        int unheld = 0;
        for (int k = 0; k < n; ++k) if (g_points[k].owner != team) ++unheld;
        for (int k = 0; k < n && left > 0; ++k) {
            if (g_points[k].owner != team) continue;
            const int need = g_points[k].inside[1 - team] > 0 ? 3 : 1;
            want[k] = std::min(need, left), left -= want[k];
        }
        for (int round = 0; left > 0; ++round) {  // (the rest: the points not held, else all, in turn)
            bool any = false;
            for (int k = 0; k < n && left > 0; ++k) {
                if (unheld > 0 && g_points[k].owner == team) continue;
                ++want[k], --left, any = true;
            }
            if (!any) break;
        }
        // Keep the bots where they're still wanted
        std::vector<int> free;
        for (int i : bots) {
            BotBrain& brain = g_brain[i];
            const int k = brain.point;
            const bool quiet = k >= 0 && k < n && g_points[k].owner == team && g_points[k].inside[1 - team] == 0;
            if (k >= 0 && k < n && have[k] < want[k] && !(quiet && unheld > 0 && now - brain.pointSince > 20000)) {
                ++have[k];
                continue;
            }
            brain.point = -1;
            free.push_back(i);
        }
        // The others to the nearest point still short
        for (int i : free) {
            const float* at = PersonAt(people, i);
            int best = -1;
            float bestD = 1e30f;
            for (int k = 0; k < n; ++k) {
                if (have[k] >= want[k]) continue;
                const float d = Distance2(at, g_points[k].at);
                if (d < bestD) bestD = d, best = k;
            }
            if (best < 0) best = 0;
            ++have[best];
            g_brain[i].point = best, g_brain[i].pointSince = now;
        }
        for (int i : bots) {
            const int k = g_brain[i].point;
            const ControlPoint& p = g_points[k];
            static const char* const kJobs[2][3] = {{"takes point A", "takes point B", "takes point C"},
                                                    {"defends point A", "defends point B", "defends point C"}};
            const bool holding = p.owner == team;
            SayJob(i, 20 + k * 2 + (holding ? 1 : 0), kJobs[holding ? 1 : 0][k < 3 ? k : 2]);
            Travel(i, PersonAt(people, i), p.at, p.handle);
        }
    }
}
void BotOrders() {
    if (!PointsMode() || !g_active || Client() || g_points.empty() || !OrdersCodeOk()) return;
    const DWORD now = GetTickCount();
    if (g_ordersAt && now - g_ordersAt < 500) return;  // (twice a second: a flag taken or dropped, the bots turn at once)
    g_ordersAt = now;
    if (g_brainLevel != g_pointsLevel) {  // (a new match: no jobs yet)
        g_brainLevel = g_pointsLevel;
        for (int i = 0; i < kMaxBots; ++i) g_brain[i] = BotBrain{-1, 0, -1};
    }
    std::vector<Person> people;
    People(people);
    if (g_mode == 3 && g_points.size() >= 2) CtfBrain(people);
    else if (g_mode == 2) DcBrain(people);
}

void SetBotSquad(int slot, void* squad) {
    if (slot < 0 || slot >= kMaxBots) return;
    g_botSquad[slot] = squad;
    g_botOrder[slot] = BotOrder{};
    g_travelSince[slot] = 0;
    g_arrived[slot] = false;
    g_brain[slot].point = -1;  // (respawned: a point worked out afresh)
}
// A bot's goal as it spawns: a point its team doesn't hold (the nearest such), or any point.
bool BotGoal(int team, const float* from, float* out) {
    if (g_mode == 3 && (team == 0 || team == 1)) {  // (Capture the Flag: the other team's flag, or home with it)
        const Flag& theirs = g_flags[1 - team];
        if (theirs.state == 1 && theirs.holderBot >= 0 && BotTeam(theirs.holderBot) == team && !g_points.empty())
            memcpy(out, g_points[team == 0 ? 0 : g_points.size() - 1].at, 3 * sizeof(float));
        else
            memcpy(out, theirs.at, 3 * sizeof(float));
        return true;
    }
    if (g_mode != 2 || g_points.empty()) return false;
    const ControlPoint* best = nullptr;
    float bestD = 1e30f;
    for (int pass = 0; pass < 2 && !best; ++pass)
        for (const ControlPoint& p : g_points) {
            if (pass == 0 && p.owner == team) continue;
            const float d = Distance2(p.at, from);
            if (d < bestD) bestD = d, best = &p;
        }
    if (!best) return false;
    memcpy(out, best->at, 3 * sizeof(float));
    return true;
}
// The points' names over the level: an overhead name on each point's respawn point object (as NameTag gives the bots
// theirs), placed (PlaceTag -> PlacePoint) 2.5 m over the point, "A", "B", "C" (and the progress while it's being
// taken), white while no one's, red for Red Faction's, blue for the Cultists'; shown all the time.
void __cdecl DrawPointRing(float* screen, BYTE* entry);  // (below)
void PointTags() {
    for (size_t k = 0; k < g_points.size() && k < 3; ++k) {
        if (g_pointTags[k] || !g_points[k].handle) continue;
        g_pointTags[k] = true;
        BYTE* const entry = TagEntry(g_points[k].handle);
        if (!entry) { rfa::Log("Damage Control: no overhead name for point %c (the list is full)", static_cast<char>('A' + k)); continue; }
        const float scale = *reinterpret_cast<const float*>(0x26A08C4);
        *reinterpret_cast<float*>(entry + 0xC4) = (scale > 0.0f ? scale : 1.0f) * 1.6f;
        *reinterpret_cast<DWORD*>(entry + 0xCC) = *reinterpret_cast<const DWORD*>(0x110AB00);
        *reinterpret_cast<float*>(entry + 0xD4) = 1.0f;
        *reinterpret_cast<DWORD*>(entry + 0xDC) = 150;
        *reinterpret_cast<void**>(entry + 0xE8) = reinterpret_cast<void*>(&PlaceTag);
        *reinterpret_cast<void**>(entry + 0xEC) = reinterpret_cast<void*>(&DrawPointRing);  // (its ring, as it's drawn)
        entry[0xE4] |= 2;
        rfa::Log("Damage Control: point %c's name over it (entry %p)", static_cast<char>('A' + k), static_cast<void*>(entry));
    }
}
// Each point's ring on the ground, its radius (kPointRadius) drawn as the HUD draws: the overhead names' drawing
// (0x8EED00, in the HUD's 2D pass) calls an entry's drawing call (+0xEC, cdecl (screen position, entry)) as it draws
// the entry; the point's draws its ring there, 48 pieces of line between points on the circle 0.15 m over the point,
// each put on the screen as the names' are (0xD10730, cdecl (world position, out x, y, depth, 1: only what's behind
// the camera dropped) -> on the screen) and drawn as the game draws its own HUD lines (0xD04FD0, cdecl (x0, y0, x1,
// y1, the render mode 0x2DD7B30, 1); colour 0xD04E20, cdecl (r, g, b, a bytes)), three pixels thick. The ring is the
// owner's colour (white for no one); while it's being taken, the taken part (its progress) in the taking team's.
// Only what the camera sees: each point on the circle is drawn only if nothing's between the camera ([0x11B9C6C], as
// the names' placing reads it) and it, by the game's line test (0x799330, cdecl (from, to, the collision filter, 0,
// a filter call, 0) -> hit; the crosshair's own check that nothing's between the camera and its target, with its
// filter [0x1975F00]), tested to a spot 0.4 m over the ring and 0.6 m nearer the camera (so the ground it's on doesn't
// count as in the way).
using LineTestFn = char(__cdecl*)(const float* from, const float* to, DWORD filter, int a, void* filterCall, int b);
auto const LineBlocked = reinterpret_cast<LineTestFn>(0x799330);
const float* const kCameraPosition = reinterpret_cast<const float*>(0x11B9C6C);
bool LineTestOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE start[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x48, 0x68, 0xC0, 0x05, 0x9F, 0x01};
        ok = memcmp(reinterpret_cast<const void*>(0x799330), start, sizeof(start)) == 0 ? 1 : 0;
        if (!ok) rfa::Log("Damage Control: the line test (0x00799330) isn't as expected; the rings show through walls");
    }
    return ok == 1;
}
bool CameraSees(const float* at) {
    if (!LineTestOk()) return true;
    const float* const camera = kCameraPosition;
    float to[3] = {at[0], at[1] + 0.4f, at[2]};
    const float dx = camera[0] - to[0], dy = camera[1] - to[1], dz = camera[2] - to[2];
    const float length = sqrtf(dx * dx + dy * dy + dz * dz);
    if (length < 0.7f) return true;
    const float pull = 0.6f / length;
    to[0] += dx * pull, to[1] += dy * pull, to[2] += dz * pull;
    return LineBlocked(camera, to, *reinterpret_cast<const DWORD*>(0x1975F00), 0, nullptr, 0) == 0;
}
using ProjectFn = char(__cdecl*)(const float* world, float* x, float* y, float* depth, int behindOnly);
using Line2dFn = void(__cdecl*)(float x0, float y0, float x1, float y1, void* mode, int one);
using DrawColourFn = void(__cdecl*)(const BYTE* rgba);
auto const ProjectToScreen = reinterpret_cast<ProjectFn>(0xD10730);
auto const DrawLine2d = reinterpret_cast<Line2dFn>(0xD04FD0);
auto const SetDrawColour = reinterpret_cast<DrawColourFn>(0xD04E20);
bool RingCodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE project[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x40};
        const BYTE line[] = {0x55, 0x8B, 0xEC, 0x51, 0x8D, 0x4D, 0xFC};
        const BYTE colour[] = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x0F, 0xB6, 0x48, 0x03};
        ok = memcmp(reinterpret_cast<const void*>(0xD10730), project, sizeof(project)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0xD04FD0), line, sizeof(line)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0xD04E20), colour, sizeof(colour)) == 0;
        rfa::Log(ok ? "Damage Control: the points' rings are drawn" : "Damage Control: the HUD's drawing (0x00D10730 / 0x00D04FD0 / 0x00D04E20) isn't as expected; no rings");
    }
    return ok == 1;
}
void __cdecl DrawPointRing(float* /*screen*/, BYTE* entry) {
    if (!entry || !PointsMode() || !g_active || !RingCodeOk()) return;
    const DWORD handle = *reinterpret_cast<const DWORD*>(entry);
    for (size_t k = 0; k < g_points.size() && k < 3; ++k) {
        const ControlPoint& p = g_points[k];
        if (!p.handle || p.handle != handle) continue;
        static const BYTE kColours[3][4] = {{255, 255, 255, 220}, {224, 60, 50, 230}, {64, 144, 255, 230}};
        const int pieces = 48;
        const float progress = p.progress < 0 ? -p.progress : p.progress;
        const int taking = p.progress < 0 ? 0 : 1;  // (the team whose way it's moving)
        const int takenPieces = progress > 0.5f && progress < 99.5f ? static_cast<int>(pieces * progress / 100.0f + 0.5f) : 0;
        float sx[pieces + 1], sy[pieces + 1];
        bool on[pieces + 1];
        for (int i = 0; i <= pieces; ++i) {
            const float angle = 6.2831853f * static_cast<float>(i) / pieces;
            const float radius = g_mode == 3 ? kBaseRadius : kPointRadius;  // (Capture the Flag: a base's)
            const float world[3] = {p.at[0] + radius * cosf(angle), p.at[1] + 0.15f, p.at[2] + radius * sinf(angle)};
            float depth = 0.0f;
            on[i] = ProjectToScreen(world, &sx[i], &sy[i], &depth, 1) != 0 && CameraSees(world);
        }
        int drawn = -1;
        for (int i = 0; i < pieces; ++i) {
            if (!on[i] || !on[i + 1]) continue;
            const int colour = i < takenPieces ? taking + 1 : p.owner + 1;
            if (colour != drawn) SetDrawColour(kColours[colour]), drawn = colour;
            for (int t = -1; t <= 1; ++t)
                DrawLine2d(sx[i], sy[i] + t, sx[i + 1], sy[i + 1] + t, reinterpret_cast<void*>(0x2DD7B30), 1);
        }
        return;
    }
}
int ObjectiveIcon(int team, int k);
void TagNameIfAimed(const float* position, BYTE* entry, bool always = false);
extern int g_myTeam;
bool Flashing() { return GetTickCount() % 1400 >= 1000; }  // (on 1 s, off 0.4 s)
int PlacePoint(float* position, BYTE* entry) {
    const DWORD handle = *reinterpret_cast<const DWORD*>(entry);
    for (size_t k = 0; k < g_points.size() && k < 3; ++k) {
        const ControlPoint& p = g_points[k];
        if (!p.handle || p.handle != handle) continue;
        if (!PointsMode() || !g_active) return 0;
        if (g_mode == 3) {  // (Capture the Flag: the base's name is its flag's, shown where the flag is)
            const int team = k == 0 ? 0 : 1;
            FlagPosition(team, position);
            position[1] += g_flags[team].state == 1 ? 2.3f : 1.5f;
            const DWORD colour = team == 0 ? 0xFF323CE0 : 0xFFFF9040;
            *reinterpret_cast<DWORD*>(entry + 0xD8) = colour;
            *reinterpret_cast<DWORD*>(entry + 0xC8) = colour;
            wchar_t* const text = reinterpret_cast<wchar_t*>(entry + 4);
            const wchar_t* const name = team == 0 ? L"RED FLAG" : L"CULTIST FLAG";
            if (g_flags[team].state == 2) {
                const int secs = Client() ? g_flagSecs[team]
                                          : static_cast<int>((kFlagReturnMs - std::min(kFlagReturnMs, GetTickCount() - g_flags[team].droppedAt) + 999) / 1000);
                swprintf(text, 32, L"%ls  %d", name, secs);
            } else {
                swprintf(text, 32, L"%ls", name);
            }
            const int mine = g_myTeam;  // (your own flag's icon flashes while it's away: taken or dropped)
            *reinterpret_cast<int*>(entry + 0xD0) = team == mine && g_flags[team].state != 0 && Flashing() ? -1 : ObjectiveIcon(team, static_cast<int>(k));
            TagNameIfAimed(position, entry);
            // (carried: no flag name, the carrier's own name and the marker say it; four labels stacked at the
            // crosshair as one aimed at him, 2026-12-24)
            if (g_flags[team].state == 1) *reinterpret_cast<wchar_t*>(entry + 4) = 0;
            return 1;
        }
        memcpy(position, p.at, 3 * sizeof(float));
        position[1] += 2.5f;
        const DWORD colour = p.owner == 0 ? 0xFF323CE0 : p.owner == 1 ? 0xFFFF9040 : 0xFFFFFFFF;
        *reinterpret_cast<DWORD*>(entry + 0xD8) = colour;
        *reinterpret_cast<DWORD*>(entry + 0xC8) = colour;
        wchar_t* const text = reinterpret_cast<wchar_t*>(entry + 4);
        const int progress = static_cast<int>(p.progress < 0 ? -p.progress : p.progress);
        if (progress > 0 && progress < 100) swprintf(text, 32, L"%lc  %d%%", static_cast<wchar_t>(L'A' + k), progress);
        else swprintf(text, 32, L"%lc", static_cast<wchar_t>(L'A' + k));
        // (the icon flashes while the point's being taken; its letter always shows with it)
        *reinterpret_cast<int*>(entry + 0xD0) = progress > 0 && progress < 100 && Flashing() ? -1 : ObjectiveIcon(-1, static_cast<int>(k));
        TagNameIfAimed(position, entry, true);
        return 1;
    }
    return -1;
}
// The objective markers: the game's own icons (objective_icon_labels.xtbl's: as Extermination marks its hives, 0x914C30
// puts a purpose's icon, [0x25271E4 + purpose * 0x10], on an object's overhead entry, +0xD0, with the distance under
// it, +0xE4 bit 0), on the points' and flags' own overhead entries (so each sits on its objective: the point, the flag
// where it is, on its carrier or on the ground), for this machine's player: Damage Control's points "defend_medium"
// while his team holds them, else "attack_medium"; Capture the Flag his own flag "defend_small" (at home, dropped),
// "attack_small" while the other team carries it, "waypoint" at home while his team carries theirs; the other team's
// flag "attack_small", "defend_small" while a teammate carries it, none while he does. The game's own marking (an
// entry of its own at the object's place) isn't used: a carried banner's place is the ground, and a point's entry
// is already the name's. The names (the letters, the flags') show only while the player sees the objective (nothing
// between the camera and it, the line test the rings use) and it's near the crosshair.
using IconValidFn = int(__cdecl*)(int icon);
using ScreenSideFn = int(__cdecl*)();
auto const IconValid = reinterpret_cast<IconValidFn>(0x8F1BB0);
auto const ViewLeft = reinterpret_cast<ScreenSideFn>(0xD04A90);
auto const ViewWidth = reinterpret_cast<ScreenSideFn>(0xD04B10);
auto const ViewTop = reinterpret_cast<ScreenSideFn>(0xD04AD0);
auto const ViewHeight = reinterpret_cast<ScreenSideFn>(0xD04B30);
using PurposeNamedFn = int(__cdecl*)(const char* name);
auto const PurposeNamed = reinterpret_cast<PurposeNamedFn>(0x914E90);
int g_purposes[5] = {-2, -2, -2, -2, -2};  // defend_medium, attack_medium, attack_small, defend_small, waypoint
int g_myTeam = -1;  // (this machine's player's team, for the icons; Markers keeps it)
bool MarkerCodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE valid[] = {0x55, 0x8B, 0xEC};
        ok = memcmp(reinterpret_cast<const void*>(0x8F1BB0), valid, sizeof(valid)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0x914E90), valid, sizeof(valid)) == 0 &&
             memcmp(reinterpret_cast<const void*>(0xD04A90), valid, sizeof(valid)) == 0 ? 1 : 0;
        if (!ok) rfa::Log("Point modes: the objective icons' code isn't as expected; no objective markers");
    }
    return ok == 1;
}
int IconOf(int which) {
    if (which < 0 || which > 4 || !MarkerCodeOk()) return -1;
    const int purpose = g_purposes[which];
    if (purpose < 0 || purpose >= 0x12) return -1;
    const int icon = *reinterpret_cast<const int*>(0x25271E4 + purpose * 0x10);
    return IconValid(icon) != -1 ? icon : -1;
}
int ObjectiveIcon(int team, int k) {
    const int mine = g_myTeam;
    if (mine != 0 && mine != 1) return -1;
    if (g_mode == 2) {
        if (k < 0 || k >= static_cast<int>(g_points.size())) return -1;
        return IconOf(g_points[k].owner == mine ? 0 : 1);
    }
    if (g_mode != 3 || (team != 0 && team != 1)) return -1;
    const Flag& flag = g_flags[team];
    const Flag& theirs = g_flags[1 - mine];
    const BYTE* me = Player();
    if (team == mine) {
        if (flag.state == 1) return IconOf(2);
        if (flag.state == 0 && theirs.state == 1) {  // (bring theirs home)
            const BYTE* carrier = FlagCarrierHuman(1 - mine);
            const int carrierTeam = carrier && carrier == me ? mine
                                  : (theirs.holderBot >= 0 ? BotTeam(theirs.holderBot) : TeamOfPlayer(theirs.holder));
            if (carrierTeam == mine) return IconOf(4);
        }
        return IconOf(3);
    }
    if (flag.state == 1) {
        const BYTE* carrier = FlagCarrierHuman(team);
        if (carrier && carrier == me) return -1;
        return IconOf(3);  // (a teammate has it: cover him)
    }
    return IconOf(2);
}
void TagNameIfAimed(const float* position, BYTE* entry, bool always) {
    if (*reinterpret_cast<const int*>(entry + 0xD0) != -1) entry[0xE4] |= 1;  // (the distance under the icon)
    else entry[0xE4] = static_cast<BYTE>(entry[0xE4] & ~1);
    *reinterpret_cast<float*>(entry + 0xD4) = 1.0f;
    bool show = always;
    float sx = 0.0f, sy = 0.0f, depth = 0.0f;
    if (!show && RingCodeOk() && MarkerCodeOk() && ProjectToScreen(position, &sx, &sy, &depth, 1) != 0) {
        const float w = static_cast<float>(ViewWidth()), h = static_cast<float>(ViewHeight());
        const float cx = static_cast<float>(ViewLeft()) + w * 0.5f, cy = static_cast<float>(ViewTop()) + h * 0.5f;
        const float reach = (w > 0.0f ? w : 1280.0f) * 0.12f;
        const float dx = sx - cx, dy = sy - cy;
        float below[3] = {position[0], position[1] - 1.2f, position[2]};  // (the objective itself, not over it)
        show = dx * dx + dy * dy < reach * reach && CameraSees(below);
    }
    if (!show) *reinterpret_cast<wchar_t*>(entry + 4) = 0;
}
void MarkersGone() { g_myTeam = -1; }
void Markers() {
    if (g_purposes[0] == -2 && MarkerCodeOk()) {
        const char* const names[5] = {"defend_medium", "attack_medium", "attack_small", "defend_small", "waypoint"};
        for (int i = 0; i < 5; ++i) g_purposes[i] = PurposeNamed(names[i]);
        rfa::Log("Point modes: objective markers (purposes %d %d %d %d %d; icons %d %d %d %d %d)", g_purposes[0], g_purposes[1],
                 g_purposes[2], g_purposes[3], g_purposes[4], IconOf(0), IconOf(1), IconOf(2), IconOf(3), IconOf(4));
    }
    BYTE* const me = Player();
    g_myTeam = me ? TeamOfPlayer(PlayerName(me)) : -1;
}
// At a point match's start the player may have come before the teams were known, anywhere (an enemy base among
// them): once his team and the bases are known, he's put at a respawn point on his own side if he isn't on it, as
// the game puts a player at one (0x8BC5D0: cdecl (human, the respawn point's place in the respawn list, 1)). Once a match, each machine
// its own player.
void PlaceOnSide() {
    if (g_placedOnSide || g_points.size() < 2) return;
    BYTE* const me = Player();
    if (!me) return;
    const int team = TeamOfPlayer(PlayerName(me));
    if (team != 0 && team != 1) return;
    g_placedOnSide = true;
    if (OnTeamSide(team, reinterpret_cast<const float*>(me + 4))) return;
    const int place = TeamRespawnPlace(team, nullptr);
    const BYTE start[] = {0x55, 0x8B, 0xEC, 0x51};
    if (place < 0 || memcmp(reinterpret_cast<const void*>(0x8BC5D0), start, sizeof(start)) != 0) return;
    reinterpret_cast<void(__cdecl*)(void*, DWORD, int)>(0x8BC5D0)(me, static_cast<DWORD>(place), 1);
    rfa::Log("Point modes: the player started on the other team's side; put on his own (respawn point %d)", place);
}
void DcStep() {
    if (!PointsMode() || !g_active) return;
    if (Client()) {
        DcClient();
        if (g_mode == 3) CtfClient();
        ReadBanners();
    } else if (g_mode == 3) {
        CtfHost();
        DcPutPoints();  // (the bases, for the joiners)
    } else {
        DcHost();
    }
    PlaceOnSide();
    FlagItems();  // (Capture the Flag: the banners, every machine's own)
    Markers();  // (the game's objective markers on the points and flags, for this machine's player)
    BotOrders();  // (the host's bots: the points, the flags)
    PointTags();
}

namespace camos { void Step(); }
void Step() {
    if (!g_on) return;
    if (g_active) LogPlayerSides(), RelayHits(), Pickups();
    if (g_active && Client()) ReadFeed();  // (the host's kill feed)
    camos::Step();  // (each held gun its owner's camo)
    FriendlyFire(true);
    HeroSystem(true);
    NoDowning(true);
    CompassEnemyPlayers(true);
    SledgeMagnet(true);
    InstallRepair();
    InstallTeamRespawn();
    if (g_dispositionsSaved && g_active) {  // (kept: a level's load sets the matrix again)
        if (TeamMode()) AssignTeams(), TeamDispositions(), ApplySides();
        else SidesHostileToThemselves();
    }
    if (*kDiedSlot == 0xA30CA0 && CodeOk()) *kDiedSlot = reinterpret_cast<DWORD>(&Died);
    InstallHitSlot();  // (a joiner's hits on players)
    if (g_lan) LanPump(Host());
    const bool client = Client();  // (online, not the host: the match is the host's)
    if (client) ReadBoard(), TeamsFromRows();
    else QuickStart(infestation_extermination::InfestationState());
    if (client && g_active) ReadBots();  // (the host's bots: which is which, for their names and camos)
    const int state = infestation_extermination::InfestationState();
    if (state <= 2) CloseInventory();
    if (state <= 2) {
        *reinterpret_cast<BYTE*>(0x26A84B3) = 1;
        *reinterpret_cast<BYTE*>(0x26A84BC) = 1;
    }
    if (state == 1 && !*kCurrentWave) *kCurrentWave = g_standInWave;
    else if (state != 1 && *kCurrentWave == g_standInWave) *kCurrentWave = nullptr;
    if (state <= 1) {
        FlagItemsGone();  // (Capture the Flag's banners: the match is over)
        MarkersGone();
        if (g_active) rfa::Log("Anarchy: a new match");
        g_active = false;
        return;
    }
    Scoreboard(state);
    DeathScreen(state);
    if (state != 2) return;
    if (!g_active) StartMatch();
    PutBoard();
    PutBots();
    Progress();
    if (g_ended) return;
    DcStep();  // (Damage Control: the points, their captures and the score)
    if (!client && SecondsLeft() == 0) { End("the time limit"); return; }
    const DWORD now = GetTickCount();
    for (DWORD& at : g_giveAt)
        if (at && static_cast<int>(now - at) >= 0) {
            at = 0;
            if (AnySlotWeapon() && Player()) GiveLoadout();
        }
    if (client) return;
    MatchBots();
    Trail();
    Chatter();
    for (int i = 0; i < g_botCount; ++i) {
        Bot& bot = g_bots[i];
        if (bot.alive || static_cast<int>(now - bot.due) < 0) continue;
        if (SpawnBot(i)) {
            bot.alive = true;
            if (!g_botJoined[i]) {  // (its first spawn this match: in the feed as a player joining, "<name> connected")
                // (the match's own bots, as it starts: one line for them all, "<n> bots joined", once the last has come;
                // a line each buried the kills, 2026-12-24; a bot added later, its own line)
                g_botJoined[i] = true;
                int joined = 0;
                for (int j = 0; j < g_botCount && j < kMaxBots; ++j) joined += g_botJoined[j] ? 1 : 0;
                static DWORD firstAt = 0;
                if (joined == 1) firstAt = now;
                if (now - firstAt > 30000) {
                    if (const wchar_t* name = SlotName(i)) KillLine((Enemy(name) + L" connected").c_str());
                } else if (joined == std::min(g_botCount, kMaxBots)) {
                    KillLine((std::to_wstring(joined) + (joined == 1 ? L" bot joined" : L" bots joined")).c_str());
                }
            }
        } else {
            bot.due = now + kRespawnMs;  // (again later)
        }
        break;  // (one a frame)
    }
}

// Infestation's countdown words in Anarchy (each 32 characters at most: the HUD's objective text is 32, and longer
// overran its buffer, "Hud objective text ... too long (max supported length 32)", then crashed, dep130): the game's strings are found by their tag's hash (0x5B0720, cdecl: the
// hash of the lower case tag; the text, or null), hooked here; while Anarchy is on, the wave ones are its own.
//   MP_PREPARE_FOR_WAVE_X "PREPARE FOR WAVE %i" (0xA2B000 state 0, swprintf'd with the wave: ours has no %i)
//   "WAVE START... " / "WAVE END... " (the countdown's label) and "WAVE: %d" (multiplayer_us.le_strings).
using StringFn = const wchar_t*(__cdecl*)(DWORD hash);
StringFn g_string = nullptr;
struct Replacement { DWORD hash; const wchar_t* text; };
const Replacement kStrings[] = {
    {0x008D316E, L"THE MATCH IS ABOUT TO BEGIN"},  // PREPARE FOR WAVE %i (the HUD's objective text: 32 at most)
    {0xEDB1B611, L"MATCH BEGINS IN... "},                     // WAVE START...
    {0x5B910EE8, L"MATCH ENDS IN... "},                       // WAVE END...
    {0x052143A7, L"ANARCHY"},                                 // WAVE: %d
};

const wchar_t* __cdecl StringHook(DWORD hash) {
    if (g_on) {
        if (hash == kUnknownParen && g_feedName) return g_feedName;  // (a bot's kill: its name)
        for (const Replacement& r : kStrings)
            if (r.hash == hash) return r.text;
    }
    return g_string(hash);
}

const wchar_t* GameString(DWORD hash, const wchar_t* fallback) {
    const wchar_t* text = g_string ? g_string(hash) : nullptr;
    return text && *text ? text : fallback;
}

// Online Anarchy's lobbies (Steam). Armageddon's online play is Steam lobbies: a host's lobby has the data
// "in_game" = "false" while it's open ("true" in a match; 0x9B9480, 0x9B8EF0, 0x9B8E20), and matchmaking looks for
// lobbies with "in_game" = "false" (and the host's "tier" first; 0x9E7590's filters, 0x9A2F70). While Anarchy is on,
// an open lobby's "in_game" is "rfa_anarchy" instead, and matchmaking looks for that: vanilla players (and Infestation)
// never find an Anarchy lobby, and Anarchy finds only RFA-Mod's. ISteamMatchmaking is the game's (SteamMatchmaking,
// its import slot [0xF68530]); its methods (the game's own slots): 5 AddRequestLobbyListStringFilter (key, value,
// comparison), 19 SetLobbyData (lobby id, key, value). The object's methods are swapped for a copy with these two
// wrapped (thiscall: a fastcall with edx unused is the same call).
const char kAnarchyLobby[] = "rfa_anarchy";
const int kMatchmakingMethods = 36;
void* g_matchmakingMethods[kMatchmakingMethods] = {};  // the game's Steam's own
void* g_matchmakingCopy[kMatchmakingMethods] = {};
void* g_matchmakingObject = nullptr;
using SteamInterfaceFn = void*(__cdecl*)();
SteamInterfaceFn g_steamMatchmaking = nullptr;
using SetLobbyDataFn = bool(__thiscall*)(void* self, DWORD idLow, DWORD idHigh, const char* key, const char* value);
using StringFilterFn = void(__thiscall*)(void* self, const char* key, const char* value, int comparison);

const char* AnarchyLobbyValue(const char* key, const char* value) {
    if (g_on && key && value && strcmp(key, "in_game") == 0 && strcmp(value, "false") == 0) return kAnarchyLobby;
    return value;
}

// The lobby the game is in (the host's, as it sets its data; a joiner's, as it joins; none once it leaves:
// LeaveLobby, the game's slot 14).
DWORD g_lobbyLow = 0, g_lobbyHigh = 0;
bool SteamLobby() { return g_lobbyHigh != 0 && g_matchmakingObject; }

// LAN Anarchy (Armageddon's System Link lobby; main menu > Multiplayer > ANARCHY (LAN), rfa_anarchy(1, 1)): no Steam
// lobby, so the host's settings and scores go round the LAN as UDP broadcasts of their own (port kLanPort, from the
// loader of every RFA-Mod player there: "RFAA1\n" key "\n" value), sent as they change and again every 2 s for
// those who join late; every other loader keeps the last of each.
bool g_lan = false;
const unsigned short kLanPort = 47521;
struct LanAddress { short family; unsigned short port; unsigned long address; char zero[8]; };
struct LanSockets {
    bool tried = false, ok = false;
    UINT_PTR socket = ~static_cast<UINT_PTR>(0);
    int(WINAPI* startup)(WORD, void*) = nullptr;
    UINT_PTR(WINAPI* open)(int, int, int) = nullptr;
    int(WINAPI* bind)(UINT_PTR, const void*, int) = nullptr;
    int(WINAPI* sendto)(UINT_PTR, const char*, int, int, const void*, int) = nullptr;
    int(WINAPI* recvfrom)(UINT_PTR, char*, int, int, void*, int*) = nullptr;
    int(WINAPI* ioctl)(UINT_PTR, long, unsigned long*) = nullptr;
    int(WINAPI* option)(UINT_PTR, int, int, const char*, int) = nullptr;
} g_lanNet;
std::map<std::string, std::string> g_lanData;
std::map<std::string, DWORD> g_lanVoteAt;  // (when each player's vote was last heard: the players still there)
DWORD g_lanSentAt = 0;

bool LanReady() {
    LanSockets& n = g_lanNet;
    if (n.tried) return n.ok;
    n.tried = true;
    HMODULE ws = LoadLibraryA("ws2_32.dll");
    if (!ws) return false;
    n.startup = reinterpret_cast<decltype(n.startup)>(GetProcAddress(ws, "WSAStartup"));
    n.open = reinterpret_cast<decltype(n.open)>(GetProcAddress(ws, "socket"));
    n.bind = reinterpret_cast<decltype(n.bind)>(GetProcAddress(ws, "bind"));
    n.sendto = reinterpret_cast<decltype(n.sendto)>(GetProcAddress(ws, "sendto"));
    n.recvfrom = reinterpret_cast<decltype(n.recvfrom)>(GetProcAddress(ws, "recvfrom"));
    n.ioctl = reinterpret_cast<decltype(n.ioctl)>(GetProcAddress(ws, "ioctlsocket"));
    n.option = reinterpret_cast<decltype(n.option)>(GetProcAddress(ws, "setsockopt"));
    if (!n.startup || !n.open || !n.bind || !n.sendto || !n.recvfrom || !n.ioctl || !n.option) return false;
    char data[512];
    n.startup(0x0202, data);
    n.socket = n.open(2, 2, 17);  // AF_INET, SOCK_DGRAM, IPPROTO_UDP
    if (n.socket == ~static_cast<UINT_PTR>(0)) return false;
    const int yes = 1;
    n.option(n.socket, 0xFFFF, 0x20, reinterpret_cast<const char*>(&yes), sizeof(yes));  // SO_BROADCAST
    n.option(n.socket, 0xFFFF, 0x04, reinterpret_cast<const char*>(&yes), sizeof(yes));  // SO_REUSEADDR
    unsigned long nonblocking = 1;
    n.ioctl(n.socket, static_cast<long>(0x8004667E), &nonblocking);  // FIONBIO
    LanAddress at = {2, static_cast<unsigned short>((kLanPort >> 8) | (kLanPort << 8)), 0, {}};
    if (n.bind(n.socket, &at, sizeof(at)) != 0) rfa::Log("Anarchy LAN: port %u is taken; only sending", kLanPort);
    n.ok = true;
    rfa::Log("Anarchy LAN: the scores go round the LAN on port %u", kLanPort);
    return true;
}

void LanSend(const std::string& key, const std::string& value) {
    if (!LanReady()) return;
    const std::string packet = "RFAA1\n" + key + "\n" + value;
    LanAddress to = {2, static_cast<unsigned short>((kLanPort >> 8) | (kLanPort << 8)), 0xFFFFFFFFul, {}};
    g_lanNet.sendto(g_lanNet.socket, packet.data(), static_cast<int>(packet.size()), 0, &to, sizeof(to));
}

void LanPump(bool host) {
    if (!LanReady()) return;
    if (host && GetTickCount() - g_lanSentAt > 2000) {
        g_lanSentAt = GetTickCount();
        for (const auto& item : g_lanData) LanSend(item.first, item.second);
    }
    static char buffer[16384];
    for (int n = 0; n < 32; ++n) {
        LanAddress from = {};
        int size = sizeof(from);
        const int got = g_lanNet.recvfrom(g_lanNet.socket, buffer, sizeof(buffer) - 1, 0, &from, &size);
        if (got <= 0) break;
        const std::string packet(buffer, static_cast<size_t>(got));
        if (packet.compare(0, 6, "RFAA1\n") != 0) continue;
        const size_t split = packet.find('\n', 6);
        if (split == std::string::npos) continue;
        const std::string key = packet.substr(6, split - 6);
        if (host && key.compare(0, 5, "camo.") != 0 && key.compare(0, 5, "vote.") != 0 && key.compare(0, 6, "stats.") != 0 && key.compare(0, 4, "dmg.") != 0 && key.compare(0, 5, "team.") != 0) continue;  // (the host's own data is its own; only the players' camos, votes, stats and hits)
        g_lanData[key] = packet.substr(split + 1);
        if (key.compare(0, 5, "vote.") == 0) g_lanVoteAt[key] = GetTickCount();
    }
}

bool Host();
bool Online() { return SteamLobby() || (g_lan && g_on); }

bool LobbyData(const char* key, std::string& value) {
    if (!SteamLobby()) {
        if (!g_lan) return false;
        LanPump(false);
        const auto found = g_lanData.find(key);
        if (found == g_lanData.end() || found->second.empty()) return false;
        value = found->second;
        return true;
    }
    using GetFn = const char*(__thiscall*)(void* self, DWORD idLow, DWORD idHigh, const char* key);
    const char* text = reinterpret_cast<GetFn>(g_matchmakingMethods[18])(g_matchmakingObject, g_lobbyLow, g_lobbyHigh, key);
    if (!text || !*text) return false;
    value = text;
    return true;
}

void PutLobbyData(const char* key, const std::string& value) {
    if (!SteamLobby()) {
        if (!g_lan) return;
        g_lanData[key] = value;
        LanSend(key, value);
        return;
    }
    reinterpret_cast<SetLobbyDataFn>(g_matchmakingMethods[19])(g_matchmakingObject, g_lobbyLow, g_lobbyHigh, key, value.c_str());
}

// ---- Map voting (MATCH OPTIONS' MAP VOTING, g_mapVote) ----
// The host's lobby draws two maps (rfa_anarchy_vote_ballot: the lobby's map list, at random) with NONE OF THE ABOVE
// as the third choice, and every player votes for one. The host counts down kVoteSeconds (while two or more are in the
// lobby, or offline at once); at 0, if NONE OF THE ABOVE has the most votes, two new maps are drawn for a last vote of
// kVoteSecondsAgain (no NONE then); otherwise its lobby starts the match on the map with the most votes (a tie: one of
// the tied, at random). (The veto calls are kept, unused.) The host puts the round in its lobby's data "rfa_vote"
// ("round|seconds|file1|name1|file2|name2|file3|name3|votes1|votes2|votes3|vetoes|players|rerolled"); each player
// puts his vote, "round,choice,veto", in his lobby member data "rfa_vote" (Steam) or a LAN message "vote.<id>".
const int kVoteSeconds = 30, kVoteSecondsAgain = 20;
struct Ballot {
    int round = 0;
    std::string file[3], name[3];
    DWORD deadline = 0;  // (0: not counting down)
    int seconds = kVoteSeconds, length = kVoteSeconds;  // (length: the countdown's, shorter for the vote after NONE OF THE ABOVE)
    int votes[3] = {0, 0, 0};
    int vetoes = 0, players = 1;
    bool rerolled = false, used = false;
};
Ballot g_ballot;
int g_myVote = 0, g_myVoteRound = -1;
bool g_myVeto = false;
DWORD g_voteSentAt = 0, g_votePutAt = 0;
std::string g_votePut, g_voteSeen;
std::string g_voterId;  // (a LAN message's own: this run's)

std::string VoterId() {
    if (g_voterId.empty()) g_voterId = std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount() & 0xFFFFFF);
    return g_voterId;
}
std::string MyVoteText() {
    return std::to_string(g_ballot.round) + "," + std::to_string(g_myVote) + "," + (g_myVeto ? "1" : "0");
}
// The player's own vote, to the host: as it changes, and again every 2 s (a LAN message can go missing).
void SendMyVote(bool force) {
    if (!Online() || (!force && GetTickCount() - g_voteSentAt < 2000)) return;
    g_voteSentAt = GetTickCount();
    const std::string text = MyVoteText();
    if (SteamLobby()) {
        using SetMemberFn = void(__thiscall*)(void*, DWORD, DWORD, const char*, const char*);
        reinterpret_cast<SetMemberFn>(g_matchmakingMethods[24])(g_matchmakingObject, g_lobbyLow, g_lobbyHigh, "rfa_vote", text.c_str());
    } else if (g_lan) {
        LanSend("vote." + VoterId(), text);
    }
}
// One vote ("round,choice,veto") counted, if it's this round's.
void CountVote(const char* text) {
    if (!text || !*text) return;
    const std::vector<std::string> v = Split(text, ',');
    if (v.size() < 3 || atoi(v[0].c_str()) != g_ballot.round) return;
    const int choice = atoi(v[1].c_str());
    if (choice >= 1 && choice <= 3) ++g_ballot.votes[choice - 1];
    if (v[2] == "1") ++g_ballot.vetoes;
}
// The host: everyone's votes counted, the countdown kept, and the round put in the lobby's data.
void HostBallot() {
    Ballot& b = g_ballot;
    for (int& v : b.votes) v = 0;
    b.vetoes = 0;
    b.players = 1;
    if (g_myVoteRound == b.round) CountVote(MyVoteText().c_str());
    if (SteamLobby()) {
        using CountFn = int(__thiscall*)(void*, DWORD, DWORD);
        using MemberFn = DWORD*(__thiscall*)(void*, DWORD* id, DWORD, DWORD, int);
        using GetMemberFn = const char*(__thiscall*)(void*, DWORD, DWORD, DWORD, DWORD, const char*);
        using OwnerFn = DWORD*(__thiscall*)(void*, DWORD* id, DWORD, DWORD);
        void* const mm = g_matchmakingObject;
        DWORD owner[2] = {};
        reinterpret_cast<OwnerFn>(g_matchmakingMethods[34])(mm, owner, g_lobbyLow, g_lobbyHigh);
        const int members = reinterpret_cast<CountFn>(g_matchmakingMethods[16])(mm, g_lobbyLow, g_lobbyHigh);
        b.players = std::max(1, std::min(members, 32));
        for (int i = 0; i < members && i < 32; ++i) {
            DWORD id[2] = {};
            reinterpret_cast<MemberFn>(g_matchmakingMethods[17])(mm, id, g_lobbyLow, g_lobbyHigh, i);
            if ((!id[0] && !id[1]) || (id[0] == owner[0] && id[1] == owner[1])) continue;  // (the host's own: counted above)
            CountVote(reinterpret_cast<GetMemberFn>(g_matchmakingMethods[23])(mm, g_lobbyLow, g_lobbyHigh, id[0], id[1], "rfa_vote"));
        }
    } else if (g_lan) {
        LanPump(true);
        const DWORD now = GetTickCount();
        for (const auto& item : g_lanVoteAt) {
            if (now - item.second > 6000) continue;  // (gone: not heard for a while)
            ++b.players;
            const auto found = g_lanData.find(item.first);
            if (found != g_lanData.end()) CountVote(found->second.c_str());
        }
    }
    b.players = std::min(32, b.players + std::max(0, g_botCount));  // (the lobby's bots count as players: a public
                                                                    // match with bots starts its vote)
    // The countdown runs only while the lobby is up (its screens ask every moment; the screens it opens keep asking too):
    // asked again after a while (a match, the main menu) it starts over; MAP VOTING off, or a player leaving the lobby
    // (fewer players than before), start it over too (2026-12-24).
    static DWORD askedAt = 0;
    static int playersBefore = 0;
    const DWORD askedNow = GetTickCount();
    bool restart = !g_mapVote || (askedAt && askedNow - askedAt > 1500);
    if (b.players < playersBefore && b.deadline) {
        rfa::Log("Anarchy: map vote: a player left the lobby (%d, was %d); the countdown starts over", b.players, playersBefore);
        restart = true;
    }
    askedAt = askedNow, playersBefore = b.players;
    if (restart) b.deadline = 0;
    const bool counting = g_mapVote && b.round > 0 && !b.used && (!Online() || b.players >= 2);
    if (!counting) {
        b.deadline = 0, b.seconds = b.length;
    } else {
        if (!b.deadline) b.deadline = GetTickCount() + static_cast<DWORD>(b.length) * 1000;
        const int left = static_cast<int>(b.deadline - GetTickCount());
        b.seconds = left <= 0 ? 0 : (left + 999) / 1000;
    }
    if (!Online()) return;
    std::string text = std::to_string(b.round) + "|" + std::to_string(b.seconds);
    for (int i = 0; i < 3; ++i) text += "|" + b.file[i] + "|" + b.name[i];
    for (int i = 0; i < 3; ++i) text += "|" + std::to_string(b.votes[i]);
    text += "|" + std::to_string(b.vetoes) + "|" + std::to_string(b.players) + "|" + (b.rerolled ? "1" : "0");
    if (text == g_votePut && GetTickCount() - g_votePutAt < 2000) return;
    g_votePut = text, g_votePutAt = GetTickCount();
    PutLobbyData("rfa_vote", text);
}
// A client: the host's round, from the lobby's data.
void ReadBallot() {
    std::string text;
    if (!LobbyData("rfa_vote", text)) return;
    const std::vector<std::string> f = Split(text, '|');
    if (f.size() < 14) return;
    Ballot& b = g_ballot;
    b.round = atoi(f[0].c_str());
    b.seconds = atoi(f[1].c_str());
    for (int i = 0; i < 3; ++i) b.file[i] = f[2 + 2 * i], b.name[i] = f[3 + 2 * i];
    for (int i = 0; i < 3; ++i) b.votes[i] = atoi(f[8 + i].c_str());
    b.vetoes = atoi(f[11].c_str()), b.players = atoi(f[12].c_str());
    b.rerolled = f[13] == "1";
    b.used = false;
    if (text != g_voteSeen) g_voteSeen = text;
}
void BallotUsed() { g_ballot.used = true; }

using LeaveLobbyFn = void(__thiscall*)(void* self, DWORD idLow, DWORD idHigh);
void __fastcall LeaveLobbyHook(void* self, void* /*edx*/, DWORD idLow, DWORD idHigh) {
    if (idLow == g_lobbyLow && idHigh == g_lobbyHigh) {
        g_lobbyLow = g_lobbyHigh = 0;
        g_ballot.round = 0, g_ballot.deadline = 0, g_ballot.used = false;  // (backed out: the next lobby draws a new vote)
    }
    reinterpret_cast<LeaveLobbyFn>(g_matchmakingMethods[14])(self, idLow, idHigh);
}

void* __cdecl SteamMatchmakingHook();

// The host's Steam name, for the lobby browser (ISteamFriends, slot 0: GetPersonaName).
std::string HostName() {
    HMODULE steam = GetModuleHandleA("steam_api.dll");
    auto const friends = steam ? reinterpret_cast<SteamInterfaceFn>(GetProcAddress(steam, "SteamFriends")) : nullptr;
    void* const object = friends ? friends() : nullptr;
    if (!object) return std::string();
    using NameFn = const char*(__thiscall*)(void* self);
    const char* name = reinterpret_cast<NameFn>((*reinterpret_cast<void***>(object))[0])(object);
    return name ? name : "";
}

// ---- Each player's Anarchy stats for the others' stats cards ----
// Every 2 s (from the lobby's rfa_anarchy_sync and the match's camo sync) the player's own go out as
// "level,into,need,kills,deaths,owned,total,next level,next camo" (next: the next level camo's level and number, 0 0
// none): his lobby member data "rfa_stats" on Steam, the LAN message "stats.<name key>" on a LAN; the others' are kept
// by their name keys (NameKey of the Steam name, or rfa_mods.ini's [Anarchy] Name, the name the cards show).
std::map<std::wstring, std::string> g_playerStats;
DWORD g_statsSentAt = 0;
std::wstring NameKey(const std::wstring& name);
std::wstring MyStatsName() {
    const std::string steam = HostName();
    if (!steam.empty()) return Wide(steam);
    wchar_t name[128] = {};
    GetPrivateProfileStringW(L"Anarchy", L"Name", L"", name, 128, rfa::IniPath().c_str());
    return name;
}
std::string MyStatsText() {
    int into = 0, need = 0;
    const int level = LevelOf(CareerValue(L"XP"), &into, &need);
    int owned = 0, nextLevel = 0, nextCamo = 0;
    for (int c = 0; c < kCamoCount; ++c) {
        bool any = false;
        for (int w = 0; w < kCamoWeaponCount && !any; ++w) any = CamoOwned(w, c);
        if (any) ++owned;
        if (kCamos[c].level > level && (!nextLevel || kCamos[c].level < nextLevel)) nextLevel = kCamos[c].level, nextCamo = c + 1;
    }
    char text[160];
    snprintf(text, sizeof(text), "%d,%d,%d,%d,%d,%d,%d,%d,%d", level, into, need, CareerValue(L"Kills"), CareerValue(L"Deaths"), owned,
             kCamoCount, nextLevel, nextCamo);
    return text;
}
void SyncStats() {
    if (!Online() || (g_statsSentAt && GetTickCount() - g_statsSentAt < 2000)) return;
    g_statsSentAt = GetTickCount();
    const std::string mine = MyStatsText();
    if (SteamLobby()) {
        using SetMemberFn = void(__thiscall*)(void*, DWORD, DWORD, const char*, const char*);
        using CountFn = int(__thiscall*)(void*, DWORD, DWORD);
        using MemberFn = DWORD*(__thiscall*)(void*, DWORD* id, DWORD, DWORD, int);
        using GetMemberFn = const char*(__thiscall*)(void*, DWORD, DWORD, DWORD, DWORD, const char*);
        void* const mm = g_matchmakingObject;
        reinterpret_cast<SetMemberFn>(g_matchmakingMethods[24])(mm, g_lobbyLow, g_lobbyHigh, "rfa_stats", mine.c_str());
        HMODULE steam = GetModuleHandleA("steam_api.dll");
        auto const friendsFn = steam ? reinterpret_cast<SteamInterfaceFn>(GetProcAddress(steam, "SteamFriends")) : nullptr;
        void* const friends = friendsFn ? friendsFn() : nullptr;
        const int members = reinterpret_cast<CountFn>(g_matchmakingMethods[16])(mm, g_lobbyLow, g_lobbyHigh);
        for (int i = 0; friends && i < members && i < 32; ++i) {
            DWORD id[2] = {};
            reinterpret_cast<MemberFn>(g_matchmakingMethods[17])(mm, id, g_lobbyLow, g_lobbyHigh, i);
            if (!id[0] && !id[1]) continue;
            const char* stats = reinterpret_cast<GetMemberFn>(g_matchmakingMethods[23])(mm, g_lobbyLow, g_lobbyHigh, id[0], id[1], "rfa_stats");
            using NameFn = const char*(__thiscall*)(void*, DWORD, DWORD);
            const char* name = reinterpret_cast<NameFn>((*reinterpret_cast<void***>(friends))[7])(friends, id[0], id[1]);
            if (name && *name && stats && *stats) g_playerStats[NameKey(Wide(name))] = stats;
        }
    } else if (g_lan) {
        const std::wstring me = NameKey(MyStatsName());
        if (!me.empty()) LanSend("stats." + Narrow(me), mine);
        for (const auto& item : g_lanData)
            if (item.first.compare(0, 6, "stats.") == 0) g_playerStats[Wide(item.first.substr(6))] = item.second;
    }
}

// ---- Team Anarchy's lobby: the teams before the match, and each player's pick ----
// Each player may pick his team in the lobby (its TEAM line: rfa_anarchy_team_pick); the pick goes to the host, as a
// vote does ("name|team": Steam lobby member data "rfa_team", or the LAN message "team.<id>"), every 2 s. The host
// decides the lobby's teams: its players in the lobby's order (rfa_anarchy_lobby_order), each on the team he picked,
// else the team with fewer (Red on a tie), then the bots, each to the team with fewer; and puts them in the lobby's
// data "rfa_teams" ("name\tteam" lines, then "#" and the bots' teams). Every lobby shows them (its cards grouped and
// coloured by team) and the match's teams start from them (StartTeams).
DWORD g_pickSentAt = 0, g_teamsPutAt = 0;
std::string g_teamsPut, g_teamsSeen;
std::wstring MyStatsName();
// The same player's name keys: equal, or one the end of the other (a card's name can have a character in front).
bool SameNameKey(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty()) return false;
    if (a == b) return true;
    const std::wstring& shorter = a.size() < b.size() ? a : b;
    const std::wstring& longer = a.size() < b.size() ? b : a;
    return shorter.size() >= 3 && longer.compare(longer.size() - shorter.size(), shorter.size(), shorter) == 0;
}
void SendMyPick() {
    if (!Online() || !Teams() || (g_pickSentAt && GetTickCount() - g_pickSentAt < 2000)) return;
    g_pickSentAt = GetTickCount();
    const std::string text = Narrow(MyStatsName()) + "|" + std::to_string(g_myPick);
    if (SteamLobby()) {
        using SetMemberFn = void(__thiscall*)(void*, DWORD, DWORD, const char*, const char*);
        reinterpret_cast<SetMemberFn>(g_matchmakingMethods[24])(g_matchmakingObject, g_lobbyLow, g_lobbyHigh, "rfa_team", text.c_str());
    } else if (g_lan) {
        LanSend("team." + VoterId(), text);
    }
}
void HostLobbyTeams() {
    g_lobbyTeams.clear();
    g_lobbyBotTeams.assign(static_cast<size_t>(std::max(0, std::min(g_botCount, kMaxBots))), 0);
    if (!Teams()) return;
    std::map<std::wstring, int> picks;
    picks[NameKey(MyStatsName())] = g_myPick;
    auto take = [&](const char* text) {
        if (!text || !*text) return;
        const std::vector<std::string> v = Split(text, '|');
        if (v.size() >= 2) picks[NameKey(Wide(v[0]))] = atoi(v[1].c_str());
    };
    if (SteamLobby()) {
        using CountFn = int(__thiscall*)(void*, DWORD, DWORD);
        using MemberFn = DWORD*(__thiscall*)(void*, DWORD* id, DWORD, DWORD, int);
        using GetMemberFn = const char*(__thiscall*)(void*, DWORD, DWORD, DWORD, DWORD, const char*);
        void* const mm = g_matchmakingObject;
        const int members = reinterpret_cast<CountFn>(g_matchmakingMethods[16])(mm, g_lobbyLow, g_lobbyHigh);
        for (int i = 0; i < members && i < 32; ++i) {
            DWORD id[2] = {};
            reinterpret_cast<MemberFn>(g_matchmakingMethods[17])(mm, id, g_lobbyLow, g_lobbyHigh, i);
            if (id[0] || id[1]) take(reinterpret_cast<GetMemberFn>(g_matchmakingMethods[23])(mm, g_lobbyLow, g_lobbyHigh, id[0], id[1], "rfa_team"));
        }
    } else if (g_lan) {
        for (const auto& item : g_lanData)
            if (item.first.compare(0, 5, "team.") == 0) take(item.second.c_str());
    }
    int count[2] = {0, 0};
    std::string text;
    for (const std::wstring& name : g_lobbyOrder) {
        const std::wstring key = NameKey(name);
        if (key.empty() || g_lobbyTeams.count(key)) continue;
        int picked = -1;
        for (const auto& pick : picks)
            if (SameNameKey(pick.first, key)) picked = pick.second;
        const int team = picked == 0 || picked == 1 ? picked : (count[1] < count[0] ? 1 : 0);
        g_lobbyTeams[key] = team;
        ++count[team];
        text += Narrow(name) + "\t" + std::to_string(team) + "\n";
    }
    text += "#";
    // The bots: the teams as even as can be (Red Faction the one more), and each team a mix of the four bot characters
    // (a bot's character is its slot's, slot % 4: filled in turn, the even slots all went to one team and the odd to
    // the other, so each team had two of the characters, and the Cultists the stronger, 2026-12-24's 9-2)
    const int total = count[0] + count[1] + static_cast<int>(g_lobbyBotTeams.size());
    int need[2] = {std::max(0, (total + 1) / 2 - count[0]), std::max(0, total / 2 - count[1])};
    int characters[2][4] = {};
    for (size_t i = 0; i < g_lobbyBotTeams.size(); ++i) {
        const int c = static_cast<int>(i % 4);
        int team;
        if (need[0] > 0 && need[1] > 0) {
            if (characters[0][c] != characters[1][c]) team = characters[0][c] < characters[1][c] ? 0 : 1;
            else team = need[1] > need[0] ? 1 : 0;
        } else if (need[0] > 0 || need[1] > 0) {
            team = need[0] > 0 ? 0 : 1;
        } else {
            team = count[1] < count[0] ? 1 : 0;
        }
        if (need[team] > 0) --need[team];
        ++characters[team][c];
        g_lobbyBotTeams[i] = team;
        ++count[team];
        text += (i ? "," : "") + std::to_string(team);
    }
    if (!Online() || (text == g_teamsPut && GetTickCount() - g_teamsPutAt < 3000)) return;
    g_teamsPut = text, g_teamsPutAt = GetTickCount();
    PutLobbyData("rfa_teams", text);
}
void ReadLobbyTeams() {
    std::string text;
    if (!Teams() || !LobbyData("rfa_teams", text) || text == g_teamsSeen) return;
    g_teamsSeen = text;
    g_lobbyTeams.clear();
    g_lobbyBotTeams.clear();
    const size_t hash = text.rfind('#');
    for (const std::string& line : Split(text.substr(0, hash == std::string::npos ? text.size() : hash), '\n')) {
        const std::vector<std::string> f = Split(line, '\t');
        if (f.size() >= 2 && !f[0].empty()) g_lobbyTeams[NameKey(Wide(f[0]))] = atoi(f[1].c_str());
    }
    if (hash != std::string::npos)
        for (const std::string& b : Split(text.substr(hash + 1), ','))
            if (!b.empty()) g_lobbyBotTeams.push_back(atoi(b.c_str()));
}
int LobbyTeamOf(const std::wstring& name) {
    const std::wstring key = NameKey(name);
    const auto found = g_lobbyTeams.find(key);
    if (found != g_lobbyTeams.end()) return found->second;
    for (const auto& item : g_lobbyTeams)
        if (SameNameKey(item.first, key)) return item.second;
    return -1;
}


// ---- A joiner's hits on other players (2026-12-24) ----
// Online, only the host's machine changes a player's health (0x85E0C0: a joiner's ends early, after the mode's damage
// slot), and a joiner's hits on enemies reach the host some other way, but not his hits on players: so a joiner
// couldn't hurt the host or anyone (seen live 2026-12-24: on the joiner, both players side 0, their sides hostile,
// friendly fire on, the match on). So the joiner's own hits on players are counted here, in the mode's damage slot
// (Infestation's table 0x26A83B8 +0x6C = [0x26A8424], empty; 0xA02F40 calls it, cdecl (the damage record), from
// 0x85E0C0 on every machine: on a joiner after the hit's been worked out, before it's thrown away), and sent to the host
// as running totals: "match|his name|victim:total;victim:total" (names as the game has them, the network records' that
// show over players), his lobby member data "rfa_dmg" on Steam, the LAN message "dmg.<his name>" on a LAN. The host
// applies each increase as a hit of the joiner's player on the victim (a damage record made as 0x42E960 makes one,
// through 0x85E0C0 itself: the kill is his, as the game counts it). A joiner's totals start again each match (its own
// match number), and the host takes the first totals it sees from a joiner as already applied.
using DamageRecordFn = void*(__fastcall*)(void* record);
DWORD* const kModeDamageSlot = reinterpret_cast<DWORD*>(0x26A8424);
std::map<std::wstring, float> g_hitsOut;  // a joiner's: victim's name -> the damage dealt this match
int g_hitsMatch = 0;                      // (a joiner's own count of its matches)
std::string g_hitsSent;
DWORD g_hitsSentAt = 0, g_hitsReadAt = 0;
struct HitsIn { int match = -1; std::map<std::string, float> applied; };
std::map<std::string, HitsIn> g_hitsIn;   // the host's: each joiner's (by his name), what of his totals is applied
int g_hitsLogged = 0;

// No downing (with two or more players): Infestation's own damage step (0xA251E0, what 0xA02F40 calls when the slot
// answers other than 1) downs a player a lethal hit would kill while two or more are standing (0xA267A0 counts them):
// his health is left at 1 and he lies there, bleeding out or waiting for a revive, and a downed player (0xA26730, through
// 0x999080) takes no damage at all, so another player could never finish him. In Anarchy a player's damage skips it
// (the slot answers 1): the hit goes through and he dies, as a bot does (with the bleed-out threshold read as 0, below,
// NoDowning). Offline, alone, Infestation's step already let him die (no one else standing).
char __cdecl ModeDamage(int* record) {
    if (!g_on || !record || !record[0] || !PlayerOf(reinterpret_cast<void*>(record[0]))) return 0;
    BYTE* const victim = reinterpret_cast<BYTE*>(record[0]);
    BYTE* const attacker = reinterpret_cast<BYTE*>(record[1]);
    float amount = *reinterpret_cast<const float*>(&record[2]);
    if (g_active && Client() && attacker && attacker == Player() && victim != Player()) {  // (a joiner's hit: sent to the host)
        if (reinterpret_cast<const BYTE*>(record)[0x29]) amount = 100000.f;  // (a hit that kills outright)
        if (amount > 0.f) {
            const std::wstring name = PlayerName(victim);
            if (!name.empty()) g_hitsOut[name] += amount;
        }
    }
    return 1;  // (Infestation's step skipped: no downing)
}

// The world's player with this name (the network records' names), or null.
BYTE* PlayerNamed(const std::wstring& name) {
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    BYTE* const* objects = *reinterpret_cast<BYTE* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    const short* const indices = *reinterpret_cast<const short* const*>(world + 0x68);
    const int count = *reinterpret_cast<const int*>(world + 0x68 + 8);
    if (!objects || !indices || objectCount <= 0 || objectCount > 65536 || count < 0 || count > 64 || name.empty()) return nullptr;
    for (int i = 0; i < count; ++i) {
        const int index = indices[i];
        if (index < 0 || index >= objectCount || !objects[index]) continue;
        if (PlayerName(objects[index]) == name) return objects[index];
    }
    return nullptr;
}

void HitOnPlayer(BYTE* victim, BYTE* attacker, float amount) {
    alignas(16) BYTE record[0x40] = {};
    reinterpret_cast<DamageRecordFn>(0x42E960)(record);
    *reinterpret_cast<BYTE**>(record + 0) = victim;
    *reinterpret_cast<BYTE**>(record + 4) = attacker;
    *reinterpret_cast<float*>(record + 8) = amount;
    reinterpret_cast<DamageFn>(0x85E0C0)(reinterpret_cast<DWORD*>(record));
}

void ResetHits() { g_hitsOut.clear(), g_hitsSent.clear(), ++g_hitsMatch, g_hitsIn.clear(), g_hitsLogged = 0; }
void InstallHitSlot() {
    if (*kModeDamageSlot == 0 && CodeOk()) *kModeDamageSlot = reinterpret_cast<DWORD>(&ModeDamage);
}
void RelayHits() {
    if (!g_on || !g_active || !Online()) return;
    const DWORD now = GetTickCount();
    if (Client()) {
        if (g_hitsOut.empty() || (g_hitsSentAt && now - g_hitsSentAt < 100)) return;
        const std::wstring me = PlayerName(Player());
        if (me.empty()) return;
        std::string text = std::to_string(g_hitsMatch) + "|" + Narrow(me) + "|";
        for (const auto& hit : g_hitsOut) text += Narrow(hit.first) + ":" + std::to_string(static_cast<int>(hit.second + 0.5f)) + ";";
        if (text == g_hitsSent) return;
        g_hitsSent = text, g_hitsSentAt = now;
        if (SteamLobby()) {
            using SetMemberFn = void(__thiscall*)(void*, DWORD, DWORD, const char*, const char*);
            reinterpret_cast<SetMemberFn>(g_matchmakingMethods[24])(g_matchmakingObject, g_lobbyLow, g_lobbyHigh, "rfa_dmg", text.c_str());
        } else if (g_lan) {
            LanSend("dmg." + Narrow(me), text);
        }
        return;
    }
    // the host: each joiner's totals, the increases applied
    if (g_hitsReadAt && now - g_hitsReadAt < 50) return;
    g_hitsReadAt = now;
    std::vector<std::string> texts;
    if (SteamLobby()) {
        using CountFn = int(__thiscall*)(void*, DWORD, DWORD);
        using MemberFn = DWORD*(__thiscall*)(void*, DWORD* id, DWORD, DWORD, int);
        using GetMemberFn = const char*(__thiscall*)(void*, DWORD, DWORD, DWORD, DWORD, const char*);
        void* const mm = g_matchmakingObject;
        const int members = reinterpret_cast<CountFn>(g_matchmakingMethods[16])(mm, g_lobbyLow, g_lobbyHigh);
        for (int i = 0; i < members && i < 32; ++i) {
            DWORD id[2] = {};
            reinterpret_cast<MemberFn>(g_matchmakingMethods[17])(mm, id, g_lobbyLow, g_lobbyHigh, i);
            if (!id[0] && !id[1]) continue;
            const char* text = reinterpret_cast<GetMemberFn>(g_matchmakingMethods[23])(mm, g_lobbyLow, g_lobbyHigh, id[0], id[1], "rfa_dmg");
            if (text && *text) texts.push_back(text);
        }
    } else if (g_lan) {
        for (const auto& item : g_lanData)
            if (item.first.compare(0, 4, "dmg.") == 0) texts.push_back(item.second);
    }
    for (const std::string& text : texts) {
        const std::vector<std::string> part = Split(text, '|');
        if (part.size() < 3) continue;
        const int match = atoi(part[0].c_str());
        HitsIn& in = g_hitsIn[part[1]];
        const bool first = in.match < 0;
        if (in.match != match) {
            in.applied.clear();
            in.match = match;
        }
        BYTE* const attacker = PlayerNamed(Wide(part[1]));
        for (const std::string& item : Split(part[2], ';')) {
            const size_t colon = item.rfind(':');
            if (colon == std::string::npos) continue;
            const std::string victimName = item.substr(0, colon);
            const float total = static_cast<float>(atof(item.c_str() + colon + 1));
            float& applied = in.applied[victimName];
            const float more = total - applied;
            applied = total;
            if (first || more < 0.5f || !attacker) continue;  // (the first totals seen: already applied, or from before)
            BYTE* const victim = PlayerNamed(Wide(victimName));
            if (!victim || victim == attacker) continue;
            HitOnPlayer(victim, attacker, more);
            if (g_hitsLogged < 20 && ++g_hitsLogged)
                rfa::Log("Anarchy online: %s hit %s for %.0f (his hit, sent from his game)", part[1].c_str(), victimName.c_str(), more);
        }
    }
}

// ---- Weapon camos at run time (2026-12-23): each gun its own look ----
// Each camo is a texture pack of its own (camos\<key>.cpeg_pc / .gpeg_pc beside rfa_mods.ini, made by
// tools\camos\make_camos.py): every weapon colour map painted, named "rfac_<key>_" + the game's name. While Anarchy is on,
// a camo's pack is loaded the first time a gun needs it (bm_load_peg 0xCAEC90; kept for the rest of the run), and each
// held gun (an item with a render record, item +0xB8 == 1) gets its own material map: the third-person mesh instance at
// item +0xA4 and the held view's at +0xAC (rl_mesh_instance, vtable 0x108117C; +0x120 its map, set through vfunc +0x6C).
// A map's materials are rl_layered_material (vtable 0x1082C84: +0x28 layer count, +0x30 layers {material handle, flags})
// over rl_static_material (vtable 0x1081934: +0x18 rl_material_data: +0xC texture count, +0x10 textures {bitmap handle,
// crc, slot, flags}). The copies differ from the game's only in the colour map's bitmap, are registered with the material
// library (0xD3B7A0) and kept (never freed, made once per material and camo).
// Whose camo: the player's own the one equipped; a bot's random (drawn once a run per slot); another player's the one he
// equipped, by name: on Steam each player's lobby member data "rfa_camo", on a LAN each loader's broadcast
// "camo.<name key>" (LanSend).
namespace camos {
using BmLoadFn = int(__cdecl*)(const char* name, int flags);
using BmLoadPegFn = int(__cdecl*)(const char* name, void* cpu, int cpuSize, void* gpu, int gpuSize, char registerIt);
using MaterialFn = BYTE*(__cdecl*)(int handle, char variant);
using CreateFn = BYTE*(__cdecl*)();
using RegisterFn = int(__cdecl*)(void* material);
using SetLayersFn = void(__thiscall*)(void* material, int unused, void* layers, int count);
using SetMapFn = void(__thiscall*)(void* instance, void* map);
BmLoadFn const BmLoad = reinterpret_cast<BmLoadFn>(0xCAFD90);
BmLoadPegFn const BmLoadPeg = reinterpret_cast<BmLoadPegFn>(0xCAEC90);
MaterialFn const MaterialOf = reinterpret_cast<MaterialFn>(0xD3BE60);
CreateFn const CreateStatic = reinterpret_cast<CreateFn>(0xD3D010);
CreateFn const CreateLayered = reinterpret_cast<CreateFn>(0xD4E5D0);
CreateFn const CreateMap = reinterpret_cast<CreateFn>(0xD3AD80);
RegisterFn const Register = reinterpret_cast<RegisterFn>(0xD3B7A0);
SetLayersFn const SetLayers = reinterpret_cast<SetLayersFn>(0xD4F850);
const DWORD kStaticVtable = 0x1081934, kLayeredVtable = 0x1082C84, kMeshInstanceVtable = 0x108117C;
const DWORD kSetMapCode = 0xD5E850;  // (the instance vtable's +0x6C, checked before it's called)

bool CodeOk() {
    static int ok = -1;
    if (ok == -1) {
        const BYTE prologue[] = {0x55, 0x8B, 0xEC};
        const DWORD fns[] = {0xCAFD90, 0xCAEC90, 0xD3BE60, 0xD3D010, 0xD4E5D0, 0xD3AD80, 0xD3B7A0, 0xD4F850, 0xD5E850};
        ok = 1;
        for (DWORD f : fns)
            if (memcmp(reinterpret_cast<const void*>(f), prologue, sizeof(prologue)) != 0) ok = 0;
        if (*reinterpret_cast<const DWORD*>(kMeshInstanceVtable + 0x6C) != kSetMapCode) ok = 0;
        if (!ok) rfa::Log("Anarchy: camos: the game's render code isn't as expected; no camos");
    }
    return ok == 1;
}

struct PackName { std::string game, camo; int frame; };
struct Pack {
    bool tried = false, loaded = false;
    std::vector<PackName> names;            // each texture: the game's name, the camo's, its frame (0 for a still camo)
    std::vector<std::map<int, int>> bitmaps;  // per frame: the game's bitmap handle -> the camo's
    std::vector<size_t> perFrame;             // per frame: how many of its textures there are
    size_t resolved = 0;
    DWORD lastResolve = 0;
};
Pack g_packs[kCamoCount];

bool ReadAll(const std::wstring& path, void*& data, int& size) {
    std::string bytes;
    if (!ReadWholeFile(path, bytes) || bytes.size() <= 0x18 || bytes.size() >= 0x10000000) return false;
    BYTE* const block = static_cast<BYTE*>(HeapAlloc(GetProcessHeap(), 0, bytes.size() + 16));  // (kept: the game points into it)
    if (!block) return false;
    data = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(block) + 15) & ~static_cast<uintptr_t>(15));
    memcpy(data, bytes.data(), bytes.size());
    size = static_cast<int>(bytes.size());
    return true;
}

// The game's bitmaps the camo stands in for (a texture not loaded yet is looked for again later: a gun's textures load
// with it).
void Resolve(Pack& pack) {
    if (pack.resolved == pack.names.size()) return;
    const DWORD now = GetTickCount();
    if (now - pack.lastResolve < 1000 && pack.lastResolve) return;
    pack.lastResolve = now;
    pack.resolved = 0;
    for (const auto& n : pack.names) {
        std::map<int, int>& frame = pack.bitmaps[n.frame];
        const int game = reinterpret_cast<int(__cdecl*)(const char*)>(0xCAF200)(n.game.c_str());
        if (game >= 0 && !frame.count(game)) {
            const int camo = BmLoad(n.camo.c_str(), 0);
            if (camo >= 0 && camo != game) frame[game] = camo;
        }
        if (game >= 0 && frame.count(game)) ++pack.resolved;
    }
}
bool FrameResolved(const Pack& pack, int frame) {
    return frame >= 0 && frame < static_cast<int>(pack.bitmaps.size()) && pack.bitmaps[frame].size() == pack.perFrame[frame];
}

Pack* Loaded(int camo) {
    if (camo < 0 || camo >= kCamoCount) return nullptr;
    Pack& pack = g_packs[camo];
    if (!pack.tried) {
        pack.tried = true;
        const std::wstring base = rfa::RootDir() + L"\\camos\\" + Wide(kCamos[camo].key);
        void *cpu = nullptr, *gpu = nullptr;
        int cpuSize = 0, gpuSize = 0;
        if (!ReadAll(base + L".cpeg_pc", cpu, cpuSize) || !ReadAll(base + L".gpeg_pc", gpu, gpuSize)) {
            rfa::Log("Anarchy: camos: %ls.cpeg_pc / .gpeg_pc missing or unreadable", base.c_str());
            return nullptr;
        }
        const BYTE* c = static_cast<const BYTE*>(cpu);
        const int count = *reinterpret_cast<const short*>(c + 0x14);
        if (memcmp(c, "GEKV", 4) != 0 || *reinterpret_cast<const short*>(c + 4) != 10 || count <= 0 || 0x18 + count * 48 > cpuSize) {
            rfa::Log("Anarchy: camos: %ls.cpeg_pc isn't a texture pack the game reads", base.c_str());
            return nullptr;
        }
        // Names: "rfac_<key>_" + the game's name; an animated camo's "rfac_<key>_<frame, two digits>_" + the game's name.
        const std::string prefix = std::string("rfac_") + kCamos[camo].key + "_";
        const int frames = kCamos[camo].frames > 0 ? kCamos[camo].frames : 1;
        pack.bitmaps.assign(frames, std::map<int, int>());
        pack.perFrame.assign(frames, 0);
        const char* text = reinterpret_cast<const char*>(c + 0x18 + count * 48);
        const char* const end = reinterpret_cast<const char*>(c + cpuSize);
        for (int i = 0; i < count && text < end; ++i) {
            const std::string name(text, strnlen(text, static_cast<size_t>(end - text)));
            text += name.size() + 1;
            if (name.compare(0, prefix.size(), prefix) != 0) continue;
            std::string rest = name.substr(prefix.size());
            int frame = 0;
            if (kCamos[camo].frames > 0) {
                if (rest.size() < 4 || !isdigit(static_cast<unsigned char>(rest[0])) || !isdigit(static_cast<unsigned char>(rest[1])) || rest[2] != '_') continue;
                frame = (rest[0] - '0') * 10 + (rest[1] - '0');
                rest = rest.substr(3);
                if (frame >= frames) continue;
            }
            pack.names.push_back({rest, name, frame});
            ++pack.perFrame[frame];
        }
        const std::string pegName = std::string("rfac_") + kCamos[camo].key + ".cpeg_pc";
        if (!BmLoadPeg(pegName.c_str(), cpu, cpuSize, gpu, gpuSize, 1)) {
            rfa::Log("Anarchy: camos: the game didn't take the %s texture pack", kCamos[camo].key);
            return nullptr;  // (the buffers stay: the game may point into them)
        }
        pack.loaded = true;
        rfa::Log("Anarchy: camos: the %s pack loaded (%d textures, %d KB)", kCamos[camo].key, count, gpuSize / 1024);
    }
    if (!pack.loaded) return nullptr;
    Resolve(pack);
    return &pack;
}

// The CAMOS screen's turning guns: for each weapon, camos\views_<weapon>.cpeg_pc / .gpeg_pc
// (tools\camos\render_views.py), kViewFrames pictures of its model turning once round for no camo and then for each
// camo (kCamos' order), every look's named "rfac_view_<i>.tga": the game's bitmap slots are handed out once and never
// freed (bmpman, 0xCAE2E0 / 0xCAF0B0: a name's first load takes a slot; a few thousand are spare), so kViewFrames names
// serve every look of every weapon. A peg's entries for names already loaded are chained to them (0xCAEF50) without
// new slots, and the look shown is made the current one, picture by picture, as the game itself switches a bitmap to
// another peg's texture (0xCAF7F0): its detach callback ([0x290F9F8]), the bitmap's +4 set to the peg entry, its attach
// callback ([0x290F9F4]). A weapon's pack is loaded the first time it's shown (kept for the rest of the run).
const int kViewFrames = 72;
struct ViewPack { bool tried = false, loaded = false; BYTE* cpu = nullptr; int count = 0; };
ViewPack g_views[kCamoWeaponCount];
int g_viewsWeapon = -1, g_viewsLook = -1;  // the weapon and look (camo + 1; 0 none) whose pictures are current
using BitmapFn = void(__cdecl*)(void* bitmap);
bool ShowViews(int weapon, int look) {
    ViewPack& pack = g_views[weapon];
    if (!pack.loaded || (look + 1) * kViewFrames > pack.count) return false;
    BYTE* const bitmaps = *reinterpret_cast<BYTE* const*>(0x290F9E4);
    const DWORD total = *reinterpret_cast<const DWORD*>(0x290F9DC);
    auto const detach = *reinterpret_cast<BitmapFn const*>(0x290F9F8);
    auto const attach = *reinterpret_cast<BitmapFn const*>(0x290F9F4);
    for (int i = 0; i < kViewFrames; ++i) {
        BYTE* const entry = pack.cpu + 0x18 + (look * kViewFrames + i) * 48;
        const char* const name = *reinterpret_cast<const char* const*>(entry + 0x14);  // (set as the peg loaded, 0xCAF240)
        const int handle = name ? reinterpret_cast<int(__cdecl*)(const char*)>(0xCAF200)(name) : -1;
        if (handle < 0 || static_cast<DWORD>(handle) >= total || !bitmaps) continue;
        BYTE* const slot = bitmaps + handle * 12;
        if (*reinterpret_cast<BYTE**>(slot + 4) == entry) continue;
        if (detach) detach(slot);
        *reinterpret_cast<BYTE**>(slot + 4) = entry;
        if (attach) attach(slot);
    }
    g_viewsWeapon = weapon, g_viewsLook = look;
    return true;
}
std::string View(int weapon, int camo, int frame) {
    if (weapon < 0 || weapon >= kCamoWeaponCount || camo < -1 || camo >= kCamoCount || !CodeOk()) return "";  // (camo -1: none)
    const std::string key = kCamoWeapons[weapon].key;
    ViewPack& pack = g_views[weapon];
    if (!pack.tried) {
        pack.tried = true;
        const std::wstring base = rfa::RootDir() + L"\\camos\\views_" + Wide(key);
        void *cpu = nullptr, *gpu = nullptr;
        int cpuSize = 0, gpuSize = 0;
        const std::string pegName = "rfac_views_" + key + ".cpeg_pc";
        if (!ReadAll(base + L".cpeg_pc", cpu, cpuSize) || !ReadAll(base + L".gpeg_pc", gpu, gpuSize)) {
            rfa::Log("Anarchy: camos: %ls.cpeg_pc / .gpeg_pc missing or unreadable (no turning gun)", base.c_str());
        } else if (memcmp(cpu, "GEKV", 4) != 0 || !BmLoadPeg(pegName.c_str(), cpu, cpuSize, gpu, gpuSize, 1)) {
            rfa::Log("Anarchy: camos: the game didn't take the %s views", key.c_str());
        } else {
            pack.loaded = true;
            pack.cpu = static_cast<BYTE*>(cpu);
            pack.count = *reinterpret_cast<const short*>(pack.cpu + 0x14);
            rfa::Log("Anarchy: camos: the %s views loaded (%d pictures, %d KB; bitmap slots used %lu of %lu)", key.c_str(),
                     pack.count, gpuSize / 1024, static_cast<unsigned long>(*reinterpret_cast<const DWORD*>(0x290F9E0)),
                     static_cast<unsigned long>(*reinterpret_cast<const DWORD*>(0x290F9DC)));
        }
    }
    if (!pack.loaded) return "";
    if ((g_viewsWeapon != weapon || g_viewsLook != camo + 1) && !ShowViews(weapon, camo + 1)) return "";
    frame = ((frame % kViewFrames) + kViewFrames) % kViewFrames;
    return "rfac_view_" + std::to_string(frame) + ".tga";
}

// A camo's swatch: its pattern alone (camos\swatches.cpeg_pc / .gpeg_pc, made by tools\camos\make_swatches.py:
// "rfac_swatch_<key>.tga", an animated camo's frames "rfac_swatch_<key>_<frame>.tga"), loaded the first time one is
// asked for; "" if it isn't there. frame: the animated camo's frame (wrapped); locked: a level camo's look with a
// padlock over it ("..._locked.tga").
bool g_swatchesTried = false, g_swatchesLoaded = false;
std::string Swatch(int camo, int frame, bool locked = false) {
    if (camo < 0 || camo >= kCamoCount || !CodeOk()) return "";
    if (!g_swatchesTried) {
        g_swatchesTried = true;
        const std::wstring base = rfa::RootDir() + L"\\camos\\swatches";
        void *cpu = nullptr, *gpu = nullptr;
        int cpuSize = 0, gpuSize = 0;
        if (!ReadAll(base + L".cpeg_pc", cpu, cpuSize) || !ReadAll(base + L".gpeg_pc", gpu, gpuSize)) {
            rfa::Log("Anarchy: camos: %ls.cpeg_pc / .gpeg_pc missing or unreadable (no swatches)", base.c_str());
        } else if (memcmp(cpu, "GEKV", 4) != 0 || !BmLoadPeg("rfac_swatches.cpeg_pc", cpu, cpuSize, gpu, gpuSize, 1)) {
            rfa::Log("Anarchy: camos: the game didn't take the swatches");
        } else {
            g_swatchesLoaded = true;
            rfa::Log("Anarchy: camos: the swatches loaded (%d KB)", gpuSize / 1024);
        }
    }
    if (!g_swatchesLoaded) return "";
    const Camo& c = kCamos[camo];
    const char* const lock = locked && c.level > 0 ? "_locked" : "";  // (a level camo's padlocked look)
    if (c.frames <= 0) return std::string("rfac_swatch_") + c.key + lock + ".tga";
    char name[112];
    snprintf(name, sizeof(name), "rfac_swatch_%s_%02d%s.tga", c.key, ((frame % c.frames) + c.frames) % c.frames, lock);
    return name;
}

// A level's picture for the map vote's cards (camos\mapcards.cpeg_pc / .gpeg_pc, made by tools\camos\make_mapcards.py:
// "rfac_map_<file name>.tga" for each level the game's tables give a lobby picture, "rfac_map_random.tga" for the
// rest), loaded the first time one is asked for; "" if the pictures aren't there.
bool g_cardsTried = false, g_cardsLoaded = false;
std::string g_cardNames;  // (the pack's names, each followed by its 0)
std::string MapCard(const std::string& level) {
    if (!CodeOk()) return "";
    if (!g_cardsTried) {
        g_cardsTried = true;
        const std::wstring base = rfa::RootDir() + L"\\camos\\mapcards";
        void *cpu = nullptr, *gpu = nullptr;
        int cpuSize = 0, gpuSize = 0;
        if (!ReadAll(base + L".cpeg_pc", cpu, cpuSize) || !ReadAll(base + L".gpeg_pc", gpu, gpuSize)) {
            rfa::Log("Anarchy: map vote: %ls.cpeg_pc / .gpeg_pc missing or unreadable (no card pictures)", base.c_str());
        } else if (memcmp(cpu, "GEKV", 4) != 0 || cpuSize < 0x18) {
            rfa::Log("Anarchy: map vote: the card pictures aren't a peg");
        } else {
            const int count = *reinterpret_cast<const short*>(static_cast<BYTE*>(cpu) + 0x10);
            const int names = 0x18 + count * 48;
            if (names < cpuSize) g_cardNames.assign(static_cast<const char*>(cpu) + names, static_cast<size_t>(cpuSize - names));
            if (!BmLoadPeg("rfac_mapcards.cpeg_pc", cpu, cpuSize, gpu, gpuSize, 1)) {
                rfa::Log("Anarchy: map vote: the game didn't take the card pictures");
            } else {
                g_cardsLoaded = true;
                rfa::Log("Anarchy: map vote: the card pictures loaded (%d)", count);
            }
        }
    }
    if (!g_cardsLoaded) return "";
    std::string key = level;
    for (char& c : key) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    const std::string name = "rfac_map_" + key + ".tga";
    if (g_cardNames.find(name + std::string(1, '\0')) != std::string::npos) return name;
    return "rfac_map_random.tga";
}

// ---- Custom reticles (CUSTOMIZATION's RETICLES screen, [Reticle] Style / Colour in rfa_mods.ini) ----
// The HUD's (ui_hud.lua's override) crosshair, in every mode: the game's own (four ticks round a dot, spreading with the
// weapon's accuracy), or a style of ours, its pictures in camos\reticles.cpeg_pc / .gpeg_pc (made by
// tools\camos\make_reticles.py: white on clear, so any colour tints them): a centre picture "rfac_ret_<name>.tga"
// (64 x 64, shown at half size) and/or a ring "rfac_ret_<name>.tga" (128 x 128) that spreads as the game's ticks do;
// the game's ticks can stay (all four or all but the top). Some styles unlock with the Anarchy level. The colour is the
// crosshair's when it's on nothing; on an enemy it's red as ever.
struct ReticleStyle { const char* label; int level; const char* center; const char* ring; float ringScale; bool ticks, top, dot; const char* preview; };
const ReticleStyle kReticles[] = {
    {"DEFAULT", 0, "", "", 0.f, true, true, true, "rfac_retprev_default.tga"},  // (the game's own)
    {"PER WEAPON", 0, "", "", 0.f, true, true, true, "rfac_retprev_per_weapon.tga"},  // (each weapon its own: ReticleFor)
    {"DOT", 0, "rfac_ret_dot.tga", "", 0.f, false, false, false, "rfac_retprev_dot.tga"},
    {"CIRCLE", 0, "rfac_ret_dot.tga", "rfac_ret_ring.tga", 1.f, false, false, false, "rfac_retprev_circle.tga"},
    {"PLUS", 0, "rfac_ret_plus.tga", "", 0.f, false, false, false, "rfac_retprev_plus.tga"},
    {"T-SHAPE", 8, "", "", 0.f, true, false, true, "rfac_retprev_t_shape.tga"},
    {"CHEVRON", 12, "rfac_ret_chevron.tga", "", 0.f, false, false, false, "rfac_retprev_chevron.tga"},
    {"DIAMOND", 18, "rfac_ret_diamond.tga", "", 0.f, false, false, false, "rfac_retprev_diamond.tga"},
    {"BRACKETS", 25, "rfac_ret_dot.tga", "rfac_ret_brackets.tga", 1.f, false, false, false, "rfac_retprev_brackets.tga"},
};
const int kReticleCount = sizeof(kReticles) / sizeof(kReticles[0]);
struct ReticleColour { const char* label; int r, g, b; };
const ReticleColour kReticleColours[] = {
    {"WHITE", 230, 230, 230}, {"GREEN", 60, 230, 90}, {"CYAN", 60, 210, 240}, {"YELLOW", 240, 220, 60},
    {"MAGENTA", 230, 80, 220}, {"ORANGE", 250, 150, 40},
};
const int kReticleColourCount = sizeof(kReticleColours) / sizeof(kReticleColours[0]);

bool g_reticlesTried = false, g_reticlesLoaded = false;
bool ReticlesLoaded() {
    if (!g_reticlesTried && CodeOk()) {
        g_reticlesTried = true;
        const std::wstring base = rfa::RootDir() + L"\\camos\\reticles";
        void *cpu = nullptr, *gpu = nullptr;
        int cpuSize = 0, gpuSize = 0;
        if (!ReadAll(base + L".cpeg_pc", cpu, cpuSize) || !ReadAll(base + L".gpeg_pc", gpu, gpuSize)) {
            rfa::Log("Reticles: %ls.cpeg_pc / .gpeg_pc missing or unreadable (the game's crosshair only)", base.c_str());
        } else if (memcmp(cpu, "GEKV", 4) != 0 || !BmLoadPeg("rfac_reticles.cpeg_pc", cpu, cpuSize, gpu, gpuSize, 1)) {
            rfa::Log("Reticles: the game didn't take the reticles' pictures");
        } else {
            g_reticlesLoaded = true;
            rfa::Log("Reticles: the pictures loaded");
        }
    }
    return g_reticlesLoaded;
}

// The team logos (the team modes): Armageddon's own white badge pictures first, ui_badge_icon_fiststar (Red Faction's
// star and fist) and ui_badge_icon_edf, on its badges sheet (interface.vpp_pc's badges_bitmap_sheet container, which
// the lobby's badges load): the container is asked for (found by name 0x90A290, asked 0x908F10, 3 from 0x909210 once
// in) and kept. Else (if that never comes in) the logos made from Guerrilla's (below).
auto const LogoFindContainer = reinterpret_cast<void*(__cdecl*)(const char* name)>(0x90A290);
auto const LogoContainerLoad = reinterpret_cast<bool(__cdecl*)(void* container)>(0x908F10);
auto const LogoContainerState = reinterpret_cast<int(__cdecl*)(void* container)>(0x909210);
int BadgeLogos() {  // 1 in, 0 coming, -1 not to be had
    static void* container = nullptr;
    static int state = 0;
    static DWORD since = 0;
    if (state != 0) return state;
    if (!container) {
        const BYTE start[] = {0x55, 0x8B, 0xEC};
        if (memcmp(reinterpret_cast<const void*>(0x90A290), start, 3) != 0 || memcmp(reinterpret_cast<const void*>(0x908F10), start, 3) != 0 ||
            memcmp(reinterpret_cast<const void*>(0x909210), start, 3) != 0) return state = -1;
        container = LogoFindContainer("badges_bitmap_sheet");
        if (!container) { rfa::Log("Logos: no badges_bitmap_sheet container"); return state = -1; }
        since = GetTickCount();
    }
    const int now = LogoContainerState(container);
    if (now == 3) { rfa::Log("Logos: Armageddon's badge pictures are in (the team logos)"); return state = 1; }
    if (now == 4 || GetTickCount() - since > 15000) { rfa::Log("Logos: the badges sheet didn't come in (state %d)", now); return state = -1; }
    static bool asked = false;
    if (!asked) asked = true, LogoContainerLoad(container);
    return 0;
}
// The team logos (the team modes: Red Faction's and the blue team's), camos\logos.cpeg_pc / .gpeg_pc, made on the
// user's machine from Red Faction: Guerrilla's own interface by tools\camos\make_logos.py (nothing of Guerrilla's is
// in RFA-Mod): rfac_logo_rf.tga, rfac_logo_edf.tga (coloured), rfac_logo_rf_white.tga, rfac_logo_edf_white.tga.
bool g_logosTried = false, g_logosLoaded = false;
bool LogosLoaded() {
    if (!g_logosTried && CodeOk()) {
        g_logosTried = true;
        const std::wstring base = rfa::RootDir() + L"\\camos\\logos";
        void *cpu = nullptr, *gpu = nullptr;
        int cpuSize = 0, gpuSize = 0;
        if (!ReadAll(base + L".cpeg_pc", cpu, cpuSize) || !ReadAll(base + L".gpeg_pc", gpu, gpuSize)) {
            rfa::Log("Logos: %ls.cpeg_pc / .gpeg_pc missing (run tools\\camos\\make_logos.py with Red Faction: Guerrilla installed); no team logos", base.c_str());
        } else if (memcmp(cpu, "GEKV", 4) != 0 || !BmLoadPeg("rfac_logos.cpeg_pc", cpu, cpuSize, gpu, gpuSize, 1)) {
            rfa::Log("Logos: the game didn't take the team logos");
        } else {
            g_logosLoaded = true;
            rfa::Log("Logos: the team logos loaded");
        }
    }
    return g_logosLoaded;
}

// The player's Anarchy level, read again every few seconds (the HUD asks every moment).
// (and [Anarchy] Reticles: the reticles given early, by the pause menu's TEST UNLOCK POPUP, by their labels)
std::vector<std::string> g_givenReticles;
DWORD g_reticleLevelAt = 0;
int ReticleLevel() {
    static int level = 1;
    if (!g_reticleLevelAt || GetTickCount() - g_reticleLevelAt > 3000) {
        g_reticleLevelAt = GetTickCount() | 1;
        level = LevelOf(CareerValue(L"XP"));
        g_givenReticles = Split(IniString(L"Reticles"), ',');
    }
    return level;
}
bool ReticleUnlocked(int style) {
    if (style < 0 || style >= kReticleCount) return false;
    if (ReticleLevel() >= kReticles[style].level) return true;
    for (const std::string& label : g_givenReticles)
        if (label == kReticles[style].label) return true;
    return false;
}

// PER WEAPON's: a weapon's style by its name (the HUD's weapon name): shotguns a wide ring, the long guns a T, the
// launchers and cannons a ring, melee a dot, the plasma guns brackets; the rest the game's own. (A style not unlocked
// yet counts as the game's.)
const ReticleStyle* ReticleFor(int style, const std::string& weapon, float* ringScale) {
    *ringScale = 1.f;
    if (style == 1) {
        auto has = [&](const char* part) { return weapon.find(part) != std::string::npos; };
        int pick = 0;
        if (has("shotgun")) pick = 3, *ringScale = 1.6f;
        else if (has("rail") || has("nano_rifle") || has("sniper")) pick = 5;
        else if (has("rpg") || has("cannon") || has("imploder") || has("singularity")) pick = 3;
        else if (has("hammer") || has("melee") || has("maul") || has("claw")) pick = 2;
        else if (has("plasma") || has("thrower") || has("beam")) pick = 8;
        if (!ReticleUnlocked(pick)) pick = 0;
        return &kReticles[pick];
    }
    if (style < 0 || style >= kReticleCount || !ReticleUnlocked(style)) return &kReticles[0];
    return &kReticles[style];
}

// The unlock popups: what a level reached in a match unlocked (a level camo, a reticle), each shown by the HUD
// (ui_hud.lua's override, rfa_unlock_popup) as the game shows an achievement's progress: a line that slides in at the
// side and fades by itself after a few seconds, not stopping the game or hiding the view.
SRWLOCK g_popupLock = SRWLOCK_INIT;
// (the line, the small words under it, and the unlock's picture in place of the popup's own fist: a camo's swatch,
// a reticle's preview; "" keeps the fist)
struct Popup {
    std::string first, second, image;
    Popup() {}
    Popup(std::string line, std::string words, std::string picture = std::string())
        : first(std::move(line)), second(std::move(words)), image(std::move(picture)) {}
};
std::deque<Popup> g_popups;
std::string UnlockPicture(bool camo, int i) {
    if (camo) return Swatch(i, 0, false);
    return ReticlesLoaded() && i >= 0 && i < kReticleCount && kReticles[i].preview ? std::string(kReticles[i].preview) : std::string();
}
std::vector<std::string> g_matchUnlocks;  // (this match's: "CIRCUIT CAMO", for the results' card; rfa_match_unlocks)
void ClearMatchUnlocks() {
    AcquireSRWLockExclusive(&g_popupLock);
    g_matchUnlocks.clear();
    ReleaseSRWLockExclusive(&g_popupLock);
}
std::string CamoUnlockName(int i) {
    std::string label = kCamos[i].label;
    for (char& c : label) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    return label + " CAMO";
}
void QueueUnlocks(int was, int now, bool popups) {
    AcquireSRWLockExclusive(&g_popupLock);
    for (int level = was + 1; level <= now; ++level) {
        const int reward = LevelReward(level);  // (every level reached says so, with its salvage; then what it unlocked)
        if (popups) g_popups.emplace_back("LEVEL " + std::to_string(level) + " REACHED", reward > 0 ? "+" + std::to_string(reward) + " SALVAGE" : std::string());
        for (int i = 0; i < kCamoCount; ++i)
            if (kCamos[i].level == level) {
                g_matchUnlocks.push_back(CamoUnlockName(i));
                if (popups) g_popups.emplace_back(CamoUnlockName(i) + " UNLOCKED", "AVAILABLE IN CUSTOMIZATION", UnlockPicture(true, i));
            }
        for (int i = 0; i < kReticleCount; ++i)
            if (kReticles[i].level == level) {
                g_matchUnlocks.push_back(std::string(kReticles[i].label) + " RETICLE");
                if (popups) g_popups.emplace_back(std::string(kReticles[i].label) + " RETICLE UNLOCKED", "AVAILABLE IN CUSTOMIZATION", UnlockPicture(false, i));
            }
    }
    while (g_popups.size() > 8) g_popups.pop_front();
    ReleaseSRWLockExclusive(&g_popupLock);
}

std::map<std::pair<int, int>, int> g_materials;  // (the game's material handle, camo × 64 + frame) -> the camo's (or the same)

int Material(int handle, int camo, int frame, Pack& pack, int depth = 0) {
    const auto key = std::make_pair(handle, camo * 64 + frame);
    const auto found = g_materials.find(key);
    if (found != g_materials.end()) return found->second;
    int result = handle;
    BYTE* const m = handle == -1 || depth > 2 ? nullptr : MaterialOf(handle, 0);
    const DWORD vtable = m ? *reinterpret_cast<const DWORD*>(m) : 0;
    bool known = true;  // (false: a gun's texture not loaded yet; not kept, tried again)
    if (vtable == kStaticVtable) {
        const BYTE* const data = *reinterpret_cast<BYTE* const*>(m + 0x18);
        const int count = data ? *reinterpret_cast<const WORD*>(data + 0xC) : 0;
        const BYTE* const textures = data ? *reinterpret_cast<BYTE* const*>(data + 0x10) : nullptr;
        bool swapped = false;
        if (textures && count > 0 && count < 64) {
            BYTE* const copy = static_cast<BYTE*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 0x20 + count * 12 + 16));
            if (copy) {
                BYTE* const aligned = reinterpret_cast<BYTE*>((reinterpret_cast<uintptr_t>(copy) + 15) & ~static_cast<uintptr_t>(15));
                memcpy(aligned, data, 0x20);
                memcpy(aligned + 0x20, textures, count * 12);
                *reinterpret_cast<BYTE**>(aligned + 0x10) = aligned + 0x20;
                for (int i = 0; i < count; ++i) {
                    int& bitmap = *reinterpret_cast<int*>(aligned + 0x20 + i * 12);
                    const auto to = pack.bitmaps[frame].find(bitmap);
                    if (to != pack.bitmaps[frame].end()) bitmap = to->second, swapped = true;
                }
                BYTE* const made = swapped ? CreateStatic() : nullptr;
                if (made) {
                    *reinterpret_cast<DWORD*>(made + 0x14) = *reinterpret_cast<const DWORD*>(m + 0x14);
                    *reinterpret_cast<BYTE**>(made + 0x18) = aligned;
                    const int h = Register(made);
                    if (h != -1) result = h;
                }
                if (result == handle) HeapFree(GetProcessHeap(), 0, copy);
            }
        }
        if (!swapped) known = FrameResolved(pack, frame);
    } else if (vtable == kLayeredVtable) {
        const int count = *reinterpret_cast<const int*>(m + 0x28);
        const DWORD* const layers = *reinterpret_cast<DWORD* const*>(m + 0x30);
        if (layers && count > 0 && count < 16) {
            DWORD* const copy = static_cast<DWORD*>(HeapAlloc(GetProcessHeap(), 0, count * 8));
            bool changed = false;
            if (copy) {
                for (int i = 0; i < count; ++i) {
                    copy[i * 2] = static_cast<DWORD>(Material(static_cast<int>(layers[i * 2]), camo, frame, pack, depth + 1));
                    copy[i * 2 + 1] = layers[i * 2 + 1];
                    if (copy[i * 2] != layers[i * 2]) changed = true;
                    if (g_materials.find(std::make_pair(static_cast<int>(layers[i * 2]), camo * 64 + frame)) == g_materials.end()) known = false;
                }
                BYTE* const made = changed ? CreateLayered() : nullptr;
                if (made) {
                    SetLayers(made, 0, copy, count);
                    // (as the game's: the counts come from the render thread's context, which this thread may lack)
                    memcpy(made + 0x14, m + 0x14, 4);
                    memcpy(made + 0x1C, m + 0x1C, 0x14);
                    const int h = Register(made);
                    if (h != -1) result = h;
                }
                if (result == handle) HeapFree(GetProcessHeap(), 0, copy);
            }
        }
    }
    if (known || result != handle) g_materials[key] = result;
    return result;
}

// A material map's camo copy (or the map itself, nothing to paint), kept with the handles it was made from: a map the
// game frees and makes again at the same place is told apart.
struct MapCopy { std::vector<DWORD> from; BYTE* map; };
std::map<std::pair<BYTE*, int>, MapCopy> g_maps;
std::map<BYTE*, BYTE*> g_ours;  // a camo map -> the game's it was made from

bool Handles(BYTE* map, std::vector<DWORD>& out) {
    const DWORD* const runtime = *reinterpret_cast<DWORD* const*>(map + 4);
    if (!runtime || !runtime[0] || runtime[1] == 0 || runtime[1] > 256) return false;
    const DWORD* const handles = reinterpret_cast<const DWORD*>(runtime[0]);
    out.assign(handles, handles + runtime[1]);
    return true;
}

BYTE* MapFor(BYTE* game, int camo, int frame) {
    std::vector<DWORD> handles;
    if (!Handles(game, handles)) return game;
    const auto key = std::make_pair(game, camo * 64 + frame);
    const auto found = g_maps.find(key);
    if (found != g_maps.end() && found->second.from == handles) return found->second.map;
    Pack* const pack = Loaded(camo);
    if (!pack) return game;
    std::vector<DWORD> painted(handles);
    bool changed = false, settled = true;
    for (DWORD& h : painted) {
        const DWORD was = h;
        h = static_cast<DWORD>(Material(static_cast<int>(h), camo, frame, *pack));
        if (h != was) changed = true;
        if (g_materials.find(std::make_pair(static_cast<int>(was), camo * 64 + frame)) == g_materials.end()) settled = false;
    }
    BYTE* result = game;
    if (changed) {
        BYTE* const map = CreateMap();
        DWORD* const runtime = static_cast<DWORD*>(HeapAlloc(GetProcessHeap(), 0, 8 + painted.size() * 4));
        if (map && runtime) {
            DWORD* const list = runtime + 2;
            memcpy(list, painted.data(), painted.size() * 4);
            runtime[0] = reinterpret_cast<DWORD>(list);
            runtime[1] = static_cast<DWORD>(painted.size());
            *reinterpret_cast<DWORD**>(map + 4) = runtime;  // (set_map_data 0xD3B140)
            result = map;
            g_ours[map] = game;
        }
    }
    if (changed || settled) g_maps[key] = {handles, result};
    return result;
}

// ---- whose camo ----
// Another player's camos (by his name key): each weapon's, -1 none.
struct Camos { int of[kCamoWeaponCount]; };
std::map<std::wstring, Camos> g_remote;
int g_botCamo[kMaxBots][kCamoWeaponCount];
bool g_botCamosDrawn = false;

int CamoByKey(const std::string& key) { return CamoIndex(key); }

// The camos another player sends: "<weapon>=<camo>,..." (or, from a loader of before camos were per weapon, one
// camo's key: every weapon's).
Camos ParseCamos(const std::string& text) {
    Camos camos;
    for (int& c : camos.of) c = -1;
    if (text.find('=') == std::string::npos) {
        const int camo = CamoIndex(text);
        for (int& c : camos.of) c = camo;
        return camos;
    }
    for (const std::string& item : Split(text, ',')) {
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const int weapon = CamoWeaponIndex(item.substr(0, eq));
        if (weapon >= 0) camos.of[weapon] = CamoIndex(item.substr(eq + 1));
    }
    return camos;
}

int BotCamo(int slot, int weapon) {
    if (!g_botCamosDrawn) {
        g_botCamosDrawn = true;
        DWORD seed = GetTickCount() * 2654435761u | 1;
        for (auto& bot : g_botCamo)
            for (int& c : bot) {
                seed = seed * 1103515245u + 12345u;
                // (still camos only: an animated one's pack holds twelve of every texture, and the game's bitmap
                // slots are few: kept for the players who buy them)
                int stills = 0;
                while (stills < kCamoCount && kCamos[stills].frames == 0) ++stills;
                const int pick = static_cast<int>((seed >> 16) % (stills + 3));
                c = pick >= stills ? -1 : pick;  // (now and then none)
            }
    }
    return slot >= 0 && slot < kMaxBots && weapon >= 0 && weapon < kCamoWeaponCount ? g_botCamo[slot][weapon] : -1;
}

int CamoOf(BYTE* human, int weapon) {
    if (!human || weapon < 0 || weapon >= kCamoWeaponCount) return -1;
    if (human == Player()) return CamoEquipped(weapon);
    if (NpcOf(human)) {  // (a bot: by its handle only; SlotOf would match an unknown one to a slot)
        const DWORD handle = *reinterpret_cast<const DWORD*>(human + 0x68);
        for (int i = 0; i < g_botCount; ++i)
            if (g_bots[i].handle && g_bots[i].handle == handle) return BotCamo(i, weapon);
        return -1;
    }
    if (PlayerOf(human)) {
        const auto found = g_remote.find(NameKey(PlayerName(human)));
        return found == g_remote.end() ? -1 : found->second.of[weapon];
    }
    return -1;
}

// Everyone's choice, every 2 s: the player's own sent, the others' read.
DWORD g_syncAt = 0;
std::wstring g_myKey;
void Sync() {
    SyncStats();
    const DWORD now = GetTickCount();
    if (now - g_syncAt < 2000 && g_syncAt) return;
    g_syncAt = now;
    if (Player()) g_myKey = NameKey(PlayerName(Player()));
    const std::string myCamo = EquippedText();
    if (g_lan) {
        if (!g_myKey.empty()) LanSend("camo." + Narrow(g_myKey), myCamo);
        for (const auto& item : g_lanData)
            if (item.first.compare(0, 5, "camo.") == 0) g_remote[Wide(item.first.substr(5))] = ParseCamos(item.second);
    }
    if (SteamLobby()) {
        using SetMemberFn = void(__thiscall*)(void*, DWORD, DWORD, const char*, const char*);
        using CountFn = int(__thiscall*)(void*, DWORD, DWORD);
        using MemberFn = DWORD*(__thiscall*)(void*, DWORD* id, DWORD, DWORD, int);
        using GetMemberFn = const char*(__thiscall*)(void*, DWORD, DWORD, DWORD, DWORD, const char*);
        void* const mm = g_matchmakingObject;
        reinterpret_cast<SetMemberFn>(g_matchmakingMethods[24])(mm, g_lobbyLow, g_lobbyHigh, "rfa_camo", myCamo.c_str());
        HMODULE steam = GetModuleHandleA("steam_api.dll");
        auto const friendsFn = steam ? reinterpret_cast<SteamInterfaceFn>(GetProcAddress(steam, "SteamFriends")) : nullptr;
        void* const friends = friendsFn ? friendsFn() : nullptr;
        const int members = reinterpret_cast<CountFn>(g_matchmakingMethods[16])(mm, g_lobbyLow, g_lobbyHigh);
        for (int i = 0; friends && i < members && i < 32; ++i) {
            DWORD id[2] = {};
            reinterpret_cast<MemberFn>(g_matchmakingMethods[17])(mm, id, g_lobbyLow, g_lobbyHigh, i);
            if (!id[0] && !id[1]) continue;
            const char* camo = reinterpret_cast<GetMemberFn>(g_matchmakingMethods[23])(mm, g_lobbyLow, g_lobbyHigh, id[0], id[1], "rfa_camo");
            using NameFn = const char*(__thiscall*)(void*, DWORD, DWORD);
            const char* name = reinterpret_cast<NameFn>((*reinterpret_cast<void***>(friends))[7])(friends, id[0], id[1]);
            if (name && *name && camo && *camo) g_remote[NameKey(Wide(name))] = ParseCamos(camo);
        }
    }
}

// The human holding an item (its parent, item +0x164, up through items), or null.
// An rl_mesh_instance or a kind of it (its vtable +0x6C the set_material_map 0xD5E850), readable.
bool InstanceOk(BYTE* instance) {
    if (!instance || IsBadReadPtr(instance, 0x128)) return false;
    const DWORD vtable = *reinterpret_cast<const DWORD*>(instance);
    if (vtable == kMeshInstanceVtable) return true;
    return vtable >= 0x1000000 && vtable < 0x1200000 && !IsBadReadPtr(reinterpret_cast<const void*>(vtable + 0x6C), 4) &&
           *reinterpret_cast<const DWORD*>(vtable + 0x6C) == kSetMapCode;
}

// The human holding an item: up its parents (object +0x164, a handle; the game's lookup 0x6CB9E0, thiscall on the
// world, RET 4: the world's own objects array doesn't hold everything, e.g. the bots), or null.
BYTE* ObjectOf(DWORD handle) {
    if (handle == 0xFFFFFFFF || !handle) return nullptr;
    return reinterpret_cast<BYTE*(__thiscall*)(void*, DWORD)>(0x6CB9E0)(reinterpret_cast<void*>(0x1870630), handle);
}
BYTE* Holder(BYTE* item, std::string* chain = nullptr) {
    for (int depth = 0; item && depth < 5; ++depth) {
        const DWORD parentHandle = *reinterpret_cast<const DWORD*>(item + 0x164);
        BYTE* const parent = ObjectOf(parentHandle);
        if (chain) {
            char step[64];
            snprintf(step, sizeof(step), " -> %08lX %p type %d", static_cast<unsigned long>(parentHandle), parent,
                     parent ? *reinterpret_cast<const char*>(parent + 0x7A) : -1);
            *chain += step;
        }
        if (!parent) return nullptr;
        if (*reinterpret_cast<const char*>(parent + 0x7A) == 0) return parent;  // (a human)
        item = parent;
    }
    return nullptr;
}

// (camos not showing, 2026-12-23: what each held gun is drawn with, logged once per gun and view, the first 24)
std::string BitmapName(int handle) {
    const DWORD count = *reinterpret_cast<const DWORD*>(0x290F9E0);
    const BYTE* const bitmaps = *reinterpret_cast<BYTE* const*>(0x290F9E4);
    if (handle < 0 || static_cast<DWORD>(handle) >= count || !bitmaps) return "?";
    const char* const name = *reinterpret_cast<const char* const*>(bitmaps + handle * 12);
    return name ? std::string(name, strnlen(name, 64)) : "?";
}
std::string Describe(int handle, int depth = 0) {
    BYTE* const m = handle == -1 || depth > 2 ? nullptr : MaterialOf(handle, 0);
    if (!m) return "none";
    const DWORD vtable = *reinterpret_cast<const DWORD*>(m);
    char head[48];
    if (vtable == kStaticVtable) {
        const BYTE* const data = *reinterpret_cast<BYTE* const*>(m + 0x18);
        const int count = data ? *reinterpret_cast<const WORD*>(data + 0xC) : 0;
        const BYTE* const textures = data ? *reinterpret_cast<BYTE* const*>(data + 0x10) : nullptr;
        std::string out = "static[";
        for (int i = 0; textures && i < count && i < 8; ++i) {
            const int bitmap = *reinterpret_cast<const int*>(textures + i * 12);
            snprintf(head, sizeof(head), "%s%d:", i ? " " : "", bitmap);
            out += head + BitmapName(bitmap);
        }
        return out + "]";
    }
    if (vtable == kLayeredVtable) {
        const int count = *reinterpret_cast<const int*>(m + 0x28);
        const DWORD* const layers = *reinterpret_cast<DWORD* const*>(m + 0x30);
        std::string out = "layered{";
        for (int i = 0; layers && i < count && i < 6; ++i) {
            snprintf(head, sizeof(head), "%s%08lX/%lu=", i ? " " : "", static_cast<unsigned long>(layers[i * 2]), static_cast<unsigned long>(layers[i * 2 + 1]));
            out += head + Describe(static_cast<int>(layers[i * 2]), depth + 1);
        }
        return out + "}";
    }
    snprintf(head, sizeof(head), "vtable %08lX", static_cast<unsigned long>(vtable));
    return head;
}
// A gun's weapon (kCamoWeapons; -1 not one camos are for), by the names of the colour maps its materials draw with,
// kept per material map with the handles it was told from.
int WeaponOfMaterial(int handle, int depth = 0) {
    BYTE* const m = handle == -1 || depth > 2 ? nullptr : MaterialOf(handle, 0);
    if (!m) return -1;
    const DWORD vtable = *reinterpret_cast<const DWORD*>(m);
    if (vtable == kStaticVtable) {
        const BYTE* const data = *reinterpret_cast<BYTE* const*>(m + 0x18);
        const int count = data ? *reinterpret_cast<const WORD*>(data + 0xC) : 0;
        const BYTE* const textures = data ? *reinterpret_cast<BYTE* const*>(data + 0x10) : nullptr;
        for (int i = 0; textures && i < count && i < 64; ++i) {
            std::string name = BitmapName(*reinterpret_cast<const int*>(textures + i * 12));
            for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            for (int w = 0; w < kCamoWeaponCount; ++w) {
                const char* const families[2] = {kCamoWeapons[w].family, kCamoWeapons[w].family2};
                for (const char* family : families)
                    if (family && name.compare(0, strlen(family), family) == 0) return w;
            }
        }
    } else if (vtable == kLayeredVtable) {
        const int count = *reinterpret_cast<const int*>(m + 0x28);
        const DWORD* const layers = *reinterpret_cast<DWORD* const*>(m + 0x30);
        for (int i = 0; layers && i < count && i < 16; ++i) {
            const int w = WeaponOfMaterial(static_cast<int>(layers[i * 2]), depth + 1);
            if (w >= 0) return w;
        }
    }
    return -1;
}
std::map<BYTE*, std::pair<std::vector<DWORD>, int>> g_mapWeapon;
int WeaponOf(BYTE* map) {
    std::vector<DWORD> handles;
    if (!Handles(map, handles)) return -1;
    const auto found = g_mapWeapon.find(map);
    if (found != g_mapWeapon.end() && found->second.first == handles) return found->second.second;
    int weapon = -1;
    for (DWORD h : handles)
        if ((weapon = WeaponOfMaterial(static_cast<int>(h))) >= 0) break;
    g_mapWeapon[map] = std::make_pair(handles, weapon);
    return weapon;
}

std::set<std::pair<BYTE*, int>> g_described;
void DescribeGun(BYTE* item, int at, BYTE* holder, int weapon, int camo, BYTE* map) {
    if (g_described.size() >= 60 || !g_described.insert(std::make_pair(item, at)).second) return;
    std::vector<DWORD> handles;
    std::string text;
    if (Handles(map, handles))
        for (DWORD h : handles) text += " | " + Describe(static_cast<int>(h));
    Pack* const pack = camo >= 0 ? Loaded(camo) : nullptr;
    rfa::Log("Anarchy: camos: gun %p %s held by %s (%s, camo %s; pack %u of %u textures found): map %p%s", item,
             at == 0xA4 ? "third person" : at == 0xAC ? "held view" : "in hand", holder == Player() ? "the player" : NpcOf(holder) ? "a bot" : "a player",
             weapon >= 0 ? kCamoWeapons[weapon].key : "a weapon camos aren't for", camo >= 0 ? kCamos[camo].key : "none", pack ? static_cast<unsigned>(pack->bitmaps.size()) : 0u,
             pack ? static_cast<unsigned>(pack->names.size()) : 0u, map, text.c_str());
}

DWORD g_stepAt = 0;
LONG g_logged = 0;
void Step() {
    if (!CodeOk()) return;  // (game wide: every mode, the campaign too; only the player's guns outside Anarchy)
    if (g_on && Online()) Sync();
    const DWORD now = GetTickCount();
    if (now - g_stepAt < 33 && g_stepAt) return;  // (often enough for the animated camos' frames)
    g_stepAt = now;
    BYTE* const world = reinterpret_cast<BYTE*>(0x1870630);
    BYTE* const* objects = *reinterpret_cast<BYTE* const* const*>(world + 0x5C);
    const int objectCount = *reinterpret_cast<const int*>(world + 0x5C + 8);
    if (!objects || objectCount <= 0 || objectCount > 65536) return;
    std::vector<BYTE*> items;
    for (int type = 0; type < 2; ++type) {  // (the world's type lists: world +0x68 + type * 0xC {indices (shorts), capacity, count})
        const short* const indices = *reinterpret_cast<const short* const*>(world + 0x68 + type * 0xC);
        const int count = *reinterpret_cast<const int*>(world + 0x68 + type * 0xC + 8);
        if (!indices || count < 0 || count > 8192) continue;
        for (int i = 0; i < count; ++i) {
            const int index = indices[i];
            if (index < 0 || index >= objectCount || !objects[index]) continue;
            BYTE* const object = objects[index];
            if (type == 1) items.push_back(object);
        }
    }
    for (BYTE* item : items) {
        BYTE* const holder = Holder(item);
        if (!holder) continue;
        // The gun as drawn: the item's own instances (+0xA4 third person, +0xAC held view: a gun lying about), and,
        // for a gun someone holds, the visual its +0xBC points to: its render record at +0x6C (valid when byte +0x84
        // is 1, as 0x86F600 checks), whose +4 (visual +0x70) is the instance, a kind of rl_mesh_instance (vtable
        // 0x10810DC; read live 2026-12-23, the player's guns; item::update_render 0x7D3530 draws it so).
        BYTE* const visual = *reinterpret_cast<BYTE* const*>(item + 0xBC);
        BYTE* const held = visual && !IsBadReadPtr(visual, 0x88) && visual[0x84] == 1 ? *reinterpret_cast<BYTE* const*>(visual + 0x70) : nullptr;
        BYTE* const candidates[3] = {*reinterpret_cast<BYTE* const*>(item + 0xA4), *reinterpret_cast<BYTE* const*>(item + 0xAC), held};
        for (int which = 0; which < 3; ++which) {
            const int at = which == 0 ? 0xA4 : which == 1 ? 0xAC : 0xBC;
            BYTE* const instance = candidates[which];
            if (!InstanceOk(instance)) continue;
            BYTE* const current = *reinterpret_cast<BYTE* const*>(instance + 0x120);
            if (!current) continue;
            const auto ours = g_ours.find(current);
            BYTE* const game = ours == g_ours.end() ? current : ours->second;
            const int weapon = WeaponOf(game);  // (each of a gun's views told apart: the same weapon's either way)
            const int camo = CamoOf(holder, weapon);
            DescribeGun(item, at, holder, weapon, camo, game);
            // An animated camo's frame: by the clock, the same on every gun (each frame's map made once, then kept).
            const int frame = camo >= 0 && kCamos[camo].frames > 0 ? static_cast<int>((now / static_cast<DWORD>(kCamos[camo].frameMs)) % kCamos[camo].frames) : 0;
            BYTE* const want = camo < 0 ? game : MapFor(game, camo, frame);
            if (want == current) continue;
            reinterpret_cast<SetMapFn>(kSetMapCode)(instance, want);
            if (frame == 0 && InterlockedIncrement(&g_logged) <= 40)
                rfa::Log("Anarchy: camos: a gun (item %p, %s, %s) now %s", item, at == 0xA4 ? "third person" : at == 0xAC ? "held view" : "in hand",
                         weapon >= 0 ? kCamoWeapons[weapon].key : "?", camo >= 0 ? kCamos[camo].key : "its own");
        }
    }
}
}  // namespace camos

bool __fastcall SetLobbyDataHook(void* self, void* /*edx*/, DWORD idLow, DWORD idHigh, const char* key, const char* value) {
    if (key && strcmp(key, "in_game") == 0) g_lobbyLow = idLow, g_lobbyHigh = idHigh;  // (only the lobby's owner sets it)
    const char* const was = value;
    value = AnarchyLobbyValue(key, value);
    const bool set = reinterpret_cast<SetLobbyDataFn>(g_matchmakingMethods[19])(self, idLow, idHigh, key, value);
    if (value != was) {
        rfa::Log("Anarchy online: the lobby is open, as an Anarchy lobby");
        const std::string host = HostName();
        if (!host.empty()) reinterpret_cast<SetLobbyDataFn>(g_matchmakingMethods[19])(self, idLow, idHigh, "rfa_host", host.c_str());
    }
    return set;
}

// The lobby browser: the open Anarchy lobbies (AddRequestLobbyListStringFilter, slot 5; RequestLobbyList, slot 4;
// then GetLobbyByIndex, slot 11, (out id, index) -> the id, nil until the list is in; GetNumLobbyMembers, slot 16;
// GetLobbyMemberLimit, slot 31), and one joined as an invite is accepted (steam_platform [0x2686910]'s handler for
// GameLobbyJoinRequested, 0x9AA1D0, thiscall (the request: the lobby id at +0 and +8), as Steam's overlay asks).
void* MatchmakingObject() {
    if (!g_steamMatchmaking) return nullptr;
    return SteamMatchmakingHook();
}

void RefreshLobbies() {
    void* const object = MatchmakingObject();
    if (!object) return;
    using RequestFn = unsigned long long(__thiscall*)(void* self);
    reinterpret_cast<StringFilterFn>(g_matchmakingMethods[5])(object, "in_game", kAnarchyLobby, 0);
    reinterpret_cast<RequestFn>(g_matchmakingMethods[4])(object);
    rfa::Log("Anarchy online: looking for lobbies to list");
}

bool LobbyAt(int index, DWORD& low, DWORD& high) {
    void* const object = MatchmakingObject();
    if (!object || index < 0) return false;
    using ByIndexFn = DWORD*(__thiscall*)(void* self, DWORD* out, int index);
    DWORD id[2] = {0, 0};
    reinterpret_cast<ByIndexFn>(g_matchmakingMethods[11])(object, id, index);
    low = id[0], high = id[1];
    return high != 0;
}

std::string LobbyLabel(DWORD low, DWORD high) {
    void* const object = MatchmakingObject();
    using GetFn = const char*(__thiscall*)(void* self, DWORD idLow, DWORD idHigh, const char* key);
    using CountFn = int(__thiscall*)(void* self, DWORD idLow, DWORD idHigh);
    const char* host = reinterpret_cast<GetFn>(g_matchmakingMethods[18])(object, low, high, "rfa_host");
    const int players = reinterpret_cast<CountFn>(g_matchmakingMethods[16])(object, low, high);
    const int limit = reinterpret_cast<CountFn>(g_matchmakingMethods[31])(object, low, high);
    std::string label = host && *host ? host : "ANARCHY LOBBY";
    label += "   " + std::to_string(players) + "/" + std::to_string(limit > 0 ? limit : 4);
    return label;
}

bool JoinListedLobby(int index) {
    DWORD low = 0, high = 0;
    if (!LobbyAt(index, low, high)) return false;
    const BYTE start[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC};
    if (memcmp(reinterpret_cast<const void*>(0x9AA1D0), start, sizeof(start)) != 0) {
        rfa::Log("Anarchy online: the game's lobby join (0x009AA1D0) isn't as expected");
        return false;
    }
    DWORD request[4] = {low, high, low, high};
    using JoinRequestedFn = void(__fastcall*)(void* platform, void* edx, DWORD* request);
    reinterpret_cast<JoinRequestedFn>(0x9AA1D0)(reinterpret_cast<void*>(0x2686910), nullptr, request);
    rfa::Log("Anarchy online: joining a listed lobby");
    return true;
}

void __fastcall StringFilterHook(void* self, void* /*edx*/, const char* key, const char* value, int comparison) {
    const char* const was = value;
    value = AnarchyLobbyValue(key, value);
    if (value != was) rfa::Log("Anarchy online: looking for Anarchy lobbies");
    reinterpret_cast<StringFilterFn>(g_matchmakingMethods[5])(self, key, value, comparison);
}

// A lobby joined (an invite, a friend's game, the browser): once Steam has its data, Anarchy is on if it's an Anarchy
// lobby and off if it's an open vanilla one, so the joiner plays the host's mode (JoinLobby: the game's slot 13,
// (lobby id) -> a Steam call; GetLobbyData: slot 18, (lobby id, key) -> the value, "" until known).
void Set(bool on);
using JoinLobbyFn = unsigned long long(__thiscall*)(void* self, DWORD idLow, DWORD idHigh);
using GetLobbyDataFn = const char*(__thiscall*)(void* self, DWORD idLow, DWORD idHigh, const char* key);
DWORD g_joiningLow = 0, g_joiningHigh = 0;
DWORD g_joiningSince = 0;

unsigned long long __fastcall JoinLobbyHook(void* self, void* /*edx*/, DWORD idLow, DWORD idHigh) {
    g_joiningLow = idLow, g_joiningHigh = idHigh, g_joiningSince = GetTickCount();
    g_lobbyLow = idLow, g_lobbyHigh = idHigh;
    return reinterpret_cast<JoinLobbyFn>(g_matchmakingMethods[13])(self, idLow, idHigh);
}

void CheckJoinedLobby(void* object) {
    if (!g_joiningSince) return;
    if (GetTickCount() - g_joiningSince > 60000) { g_joiningSince = 0; return; }
    const char* mode = reinterpret_cast<GetLobbyDataFn>(g_matchmakingMethods[18])(object, g_joiningLow, g_joiningHigh, "in_game");
    if (!mode || !*mode) return;
    g_joiningSince = 0;
    if (strcmp(mode, kAnarchyLobby) == 0) {
        if (!g_on) Set(true);
        rfa::Log("Anarchy online: joined an Anarchy lobby");
    } else if (strcmp(mode, "false") == 0 && g_on) {
        Set(false);
        g_lobbyLow = g_joiningLow, g_lobbyHigh = g_joiningHigh;  // (the joined lobby stays known: its data, the host's enemy set)
        rfa::Log("Anarchy online: joined an Infestation lobby; Anarchy is off");
    }
}

void* __cdecl SteamMatchmakingHook() {
    void* const object = g_steamMatchmaking();
    if (object && object != g_matchmakingObject) {
        void** const methods = *reinterpret_cast<void***>(object);
        if (methods != g_matchmakingCopy) {
            memcpy(g_matchmakingMethods, methods, sizeof(g_matchmakingMethods));
            memcpy(g_matchmakingCopy, methods, sizeof(g_matchmakingCopy));
            g_matchmakingCopy[5] = reinterpret_cast<void*>(&StringFilterHook);
            g_matchmakingCopy[19] = reinterpret_cast<void*>(&SetLobbyDataHook);
            g_matchmakingCopy[13] = reinterpret_cast<void*>(&JoinLobbyHook);
            g_matchmakingCopy[14] = reinterpret_cast<void*>(&LeaveLobbyHook);
            *reinterpret_cast<void***>(object) = g_matchmakingCopy;
            rfa::Log("Anarchy online: Steam's matchmaking wrapped");
        }
        g_matchmakingObject = object;
    }
    if (object && g_joiningSince) {
        static bool checking = false;  // (CheckJoinedLobby's own call goes to Steam directly, not through here)
        if (!checking) { checking = true; CheckJoinedLobby(object); checking = false; }
    }
    return object;
}

void InstallLobbies() {
    void** const slot = reinterpret_cast<void**>(0xF68530);
    HMODULE steam = GetModuleHandleA("steam_api.dll");
    void* const real = steam ? reinterpret_cast<void*>(GetProcAddress(steam, "SteamMatchmaking")) : nullptr;
    if (!real || *slot != real) {
        rfa::Log("Anarchy online: Steam's matchmaking import isn't as expected; online Anarchy isn't available");
        return;
    }
    g_steamMatchmaking = reinterpret_cast<SteamInterfaceFn>(real);
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return;
    *slot = reinterpret_cast<void*>(&SteamMatchmakingHook);
    VirtualProtect(slot, sizeof(void*), old, &old);
}

// ---- Without Steam (LAN with Steam closed) -------------------------------------------------------------------------
// With Steam not running, SteamAPI_Init fails and Steam's interfaces (SteamFriends(), SteamNetworking(), ...) are null.
// The menus cope, but System Link doesn't: its network thread polls SteamNetworking() (0xCCC1C0, 0xCCBDD0) and the
// multiplayer step sets Steam's presence through SteamUser()/SteamFriends() (0x9C14F0), all without a check, and the
// game crashed entering the LAN lobby (dep166, 2026-12-23). So while an interface is null, the game's import of it
// answers a stand-in instead: an object whose every method does nothing and answers 0 (an empty string or a zeroed
// Steam ID where the method answers those). Steam's methods are __thiscall and take their own arguments off the stack,
// so each must know how many to take: the game's code (frame pointers throughout) has nothing pushed when it asks for
// the interface, so the stand-in remembers the stack as it was then (per thread, with the frame it was asked in), and a
// method called from that frame takes off whatever was pushed since. The interfaces the game checks before use
// (SteamApps, SteamUserStats, SteamRemoteStorage) are left as they are; with Steam running nothing changes.
namespace steamless {

enum Interface { kNetworking, kUser, kFriends, kUtils, kClient, kMatchmaking, kInterfaces };
const char* const kNames[kInterfaces] = {"SteamNetworking", "SteamUser", "SteamFriends", "SteamUtils", "SteamClient", "SteamMatchmaking"};
const DWORD kSlots[kInterfaces] = {0xF6850C, 0xF6852C, 0xF68544, 0xF68540, 0xF68528, 0xF68530};  // (the game's imports)
const int kMethods = 64;

// What a method answers besides 0: 1 a Steam ID through the hidden pointer (its first argument, which it answers),
// 2 a string. (Steamworks of the game's time: ISteamUser 2 GetSteamID; ISteamFriends 0 GetPersonaName, 4
// GetFriendByIndex, 7 GetFriendPersonaName, 9 GetFriendPersonaNameHistory, 12 GetClanByIndex, 13 GetClanName, 14
// GetClanTag; ISteamUtils 4 GetIPCountry; ISteamMatchmaking 11 GetLobbyByIndex, 17 GetLobbyMemberByIndex, 18
// GetLobbyData, 23 GetLobbyMemberData, 34 GetLobbyOwner.)
int Answer(int iface, int slot) {
    switch (iface) {
    case kUser: return slot == 2 ? 1 : 0;
    case kFriends: return slot == 4 || slot == 12 ? 1 : slot == 0 || slot == 7 || slot == 9 || slot == 13 || slot == 14 ? 2 : 0;
    case kUtils: return slot == 4 ? 2 : 0;
    case kMatchmaking: return slot == 11 || slot == 17 || slot == 34 ? 1 : slot == 18 || slot == 23 ? 2 : 0;
    default: return 0;
    }
}

// How many bytes of arguments a method takes, where Steamworks of the game's time says (-1: not known, worked out from
// the stack as below). The stack alone isn't always right: the game's code can push an argument of another call before
// it asks for the interface (0x9AAD00 pushes strcmp's second argument before calling GetLobbyData for its first), and
// taking those off too crashed it in the LAN lobby (dep171).
int ArgBytes(int iface, int slot) {
    static const signed char kMatchmakingBytes[36] = {0, 28, 24, 20, 0, 12, 12, 8, 4, 4, 4, 8, 8, 8, 8, 16, 8, 16, 12, 16,
                                                 8, 24, 12, 20, 16, 16, 28, 8, 24, 20, 12, 8, 12, 12, 12, 16};
    static const signed char kNetworkingBytes[8] = {24, 8, 20, 8, 8, 12, 12, 4};
    if (iface == kMatchmaking && slot < 36) return kMatchmakingBytes[slot];
    if (iface == kNetworking && slot < 8) return kNetworkingBytes[slot];
    return -1;
}

struct StandIn { void** methods; };
StandIn g_standIns[kInterfaces] = {};
void* g_methods[kInterfaces][kMethods] = {};
char g_empty[64] = {};
void* g_real[kInterfaces] = {};
struct Asked { DWORD esp = 0, ebp = 0; };
thread_local Asked t_asked;
volatile LONG g_logged[kInterfaces][kMethods] = {};
volatile LONG g_loggedInterface[kInterfaces] = {};

// Whether the game's code that asked checks the answer for null first (test eax,eax; or stores it and compares the
// store with 0): the game tells whether Steam is there that way (SteamUser() before its cloud saves, 0x54C9C0), and
// a stand-in there sent it down Steam's paths and the game never finished loading (dep167). Those get null, as Steam
// gave; only code that uses the interface straight away gets the stand-in.
bool ChecksForNull(const BYTE* code) {
    if (code[0] == 0x85 && code[1] == 0xC0) return true;                                        // test eax,eax
    if (code[0] == 0x89 && code[1] == 0x45 && code[3] == 0x83 && code[4] == 0x7D && code[5] == code[2] && code[6] == 0)
        return true;                                                                            // mov [ebp+d8],eax; cmp [ebp+d8],0
    if (code[0] == 0x89 && code[1] == 0x85 && code[6] == 0x83 && code[7] == 0xBD && memcmp(code + 2, code + 8, 4) == 0 &&
        code[12] == 0)
        return true;                                                                            // mov [ebp+d32],eax; cmp [ebp+d32],0
    if (code[0] == 0x83 && code[1] == 0xF8 && code[2] == 0) return true;                        // cmp eax,0
    return false;
}

// (from the generated asker, below: the real interface was null) the stack and frame it was asked from
void* __cdecl Record(DWORD iface, DWORD callerEsp, DWORD callerEbp) {
    if (ChecksForNull(*reinterpret_cast<const BYTE* const*>(callerEsp - 4))) return nullptr;
    t_asked.esp = callerEsp;
    t_asked.ebp = callerEbp;
    if (iface >= kInterfaces) return nullptr;
    if (InterlockedExchange(&g_loggedInterface[iface], 1) == 0)
        rfa::Log("Steam: %s is null (Steam isn't running): the game gets a stand-in that does nothing", kNames[iface]);
    return &g_standIns[iface];
}

// (from a stand-in's method) entryEsp: the stack at the method's start (its return address); returns the answer in the
// low half and how many bytes of arguments to take off in the high half
unsigned long long __cdecl Resolve(DWORD entryEsp, DWORD callerEbp, DWORD code) {
    const int iface = static_cast<int>(code >> 8), slot = static_cast<int>(code & 0xFF);
    const DWORD argsStart = entryEsp + 4;
    DWORD bytes = 0;
    bool known = false;
    const int listed = iface < kInterfaces ? ArgBytes(iface, slot) : -1;
    if (listed >= 0) {
        bytes = static_cast<DWORD>(listed);
        known = true;
    } else if (t_asked.esp && t_asked.ebp == callerEbp && t_asked.esp >= argsStart && t_asked.esp - argsStart <= 64 &&
        (t_asked.esp - argsStart) % 4 == 0) {
        bytes = t_asked.esp - argsStart;
        known = true;
    }
    DWORD answer = 0;
    const int kind = iface < kInterfaces ? Answer(iface, slot) : 0;
    if (kind == 1 && known && bytes >= 4) {
        DWORD* const id = *reinterpret_cast<DWORD**>(argsStart);
        if (id) id[0] = id[1] = 0;
        answer = reinterpret_cast<DWORD>(id);
    } else if (kind != 0) {
        g_empty[0] = 0;
        answer = reinterpret_cast<DWORD>(g_empty);
    }
    if (iface < kInterfaces && slot < kMethods && InterlockedExchange(&g_logged[iface][slot], 1) == 0)
        rfa::Log("Steam: %s method %d called without Steam (%s%lu bytes of arguments)", kNames[iface], slot,
                 known ? "" : "UNKNOWN, taking ", static_cast<unsigned long>(bytes));
    return (static_cast<unsigned long long>(bytes) << 32) | answer;
}

BYTE* Code(size_t size) {
    return static_cast<BYTE*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
}
void Put32(BYTE*& at, DWORD value) { memcpy(at, &value, 4); at += 4; }
void PutRel(BYTE*& at, const void* target) { Put32(at, reinterpret_cast<DWORD>(target) - (reinterpret_cast<DWORD>(at) + 4)); }

void Install() {
    HMODULE steam = GetModuleHandleA("steam_api.dll");
    if (!steam) { rfa::Log("Steam: no steam_api.dll loaded; no stand-ins"); return; }
    BYTE* const code = Code(0x4000);
    if (!code) return;
    BYTE* at = code;

    // The methods' common part: (eax = interface << 8 | method)
    //   push eax; push ebp; lea edx,[esp+8]; push edx; call Resolve; add esp,12
    //   mov ecx,[esp]; lea esp,[esp+edx+4]; xor edx,edx; jmp ecx
    BYTE* const common = at;
    *at++ = 0x50; *at++ = 0x55; *at++ = 0x8D; *at++ = 0x54; *at++ = 0x24; *at++ = 0x08; *at++ = 0x52;
    *at++ = 0xE8; PutRel(at, reinterpret_cast<const void*>(&Resolve));
    *at++ = 0x83; *at++ = 0xC4; *at++ = 0x0C;
    *at++ = 0x8B; *at++ = 0x0C; *at++ = 0x24;
    *at++ = 0x8D; *at++ = 0x64; *at++ = 0x14; *at++ = 0x04;
    *at++ = 0x33; *at++ = 0xD2;
    *at++ = 0xFF; *at++ = 0xE1;
    at = code + 0x40;

    // Each method: mov eax, interface << 8 | method; jmp common
    for (int i = 0; i < kInterfaces; ++i) {
        for (int m = 0; m < kMethods; ++m) {
            g_methods[i][m] = at;
            *at++ = 0xB8; Put32(at, static_cast<DWORD>(i << 8 | m));
            *at++ = 0xE9; PutRel(at, common);
            at += 6;  // (16 bytes each)
        }
        g_standIns[i].methods = g_methods[i];
    }

    // Each import's asker: call the real one; if it's null, Record (the caller's stack and frame) answers the stand-in
    //   mov eax, real; call eax; test eax,eax; jnz done
    //   lea edx,[esp+4]; push ebp; push edx; push interface; call Record; add esp,12
    //   done: ret
    for (int i = 0; i < kInterfaces; ++i) {
        void** const slot = reinterpret_cast<void**>(kSlots[i]);
        void* const named = reinterpret_cast<void*>(GetProcAddress(steam, kNames[i]));
        void* real = *slot;
        if (i == kMatchmaking) {
            if (real != named && real != reinterpret_cast<void*>(&anarchy::SteamMatchmakingHook)) continue;
        } else if (!named || real != named) {
            rfa::Log("Steam: the game's import of %s isn't as expected; no stand-in for it", kNames[i]);
            continue;
        }
        g_real[i] = real;
        BYTE* const asker = at;
        *at++ = 0xB8; Put32(at, reinterpret_cast<DWORD>(real));
        *at++ = 0xFF; *at++ = 0xD0;
        *at++ = 0x85; *at++ = 0xC0;
        *at++ = 0x75; *at++ = 0x13;  // (to done: the 19 bytes below)
        *at++ = 0x8D; *at++ = 0x54; *at++ = 0x24; *at++ = 0x04;
        *at++ = 0x55;
        *at++ = 0x52;
        *at++ = 0x68; Put32(at, static_cast<DWORD>(i));
        *at++ = 0xE8; PutRel(at, reinterpret_cast<const void*>(&Record));
        *at++ = 0x83; *at++ = 0xC4; *at++ = 0x0C;
        *at++ = 0xC3;
        at = asker + 0x20;
        DWORD old = 0;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) continue;
        *slot = asker;
        VirtualProtect(slot, sizeof(void*), old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), code, 0x4000);
}

}  // namespace steamless

// No announcer in Anarchy: the levels' scripts play the multiplayer announcer (persona mpannounce) through
// sf_audio_play_persona_line (0x94B440), and Infestation's own queue of them (0xA300D0), both by 0x55C1C0 (cdecl:
// persona, line, -, -, audio object, -; true if played); while Anarchy is on, its lines aren't played.
using PersonaLineFn = DWORD(__cdecl*)(DWORD persona, DWORD line, DWORD a, DWORD b, int object, DWORD c);
PersonaLineFn g_personaLine = nullptr;
const DWORD kAnnouncer = 562346747;  // mpannounce (audio_personas.xtbl)

DWORD __cdecl PersonaLineHook(DWORD persona, DWORD line, DWORD a, DWORD b, int object, DWORD c) {
    if (g_on && persona == kAnnouncer) return 0;
    return g_personaLine(persona, line, a, b, object, c);
}

void Install() {
    const BYTE start[] = {0x55, 0x8B, 0xEC, 0x51, 0x83, 0x7D, 0x08, 0x00};  // push ebp / mov ebp,esp / push ecx / cmp [ebp+8],0
    if (memcmp(reinterpret_cast<const void*>(0x5B0720), start, sizeof(start)) != 0) {
        rfa::Log("Anarchy: the game's string lookup (0x005B0720) isn't as expected; the countdown keeps Infestation's words");
        return;
    }
    g_string = reinterpret_cast<StringFn>(rfa::HookFunction(0x5B0720, sizeof(start), reinterpret_cast<const void*>(&StringHook)));
    if (!g_string) rfa::Log("Anarchy: hooking the game's string lookup failed");
    const BYTE feed[] = {0x55, 0x8B, 0xEC, 0xB8, 0xA8, 0x15, 0x00, 0x00};  // push ebp / mov ebp,esp / mov eax,15A8h
    if (memcmp(reinterpret_cast<const void*>(0x581EB0), feed, sizeof(feed)) == 0)
        g_feed = reinterpret_cast<FeedFn>(rfa::HookFunction(0x581EB0, sizeof(feed), reinterpret_cast<const void*>(&FeedHook)));
    if (!g_feed) rfa::Log("Anarchy: the kill feed (0x00581EB0) isn't as expected; bots' kills show \"(Unknown)\"");
    const BYTE line[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x83, 0x7D, 0x08, 0x00};  // push ebp / mov ebp,esp / sub esp,8 / cmp [ebp+8],0
    if (memcmp(reinterpret_cast<const void*>(0x55C1C0), line, sizeof(line)) == 0)
        g_personaLine = reinterpret_cast<PersonaLineFn>(rfa::HookFunction(0x55C1C0, 6, reinterpret_cast<const void*>(&PersonaLineHook)));
    if (!g_personaLine) rfa::Log("Anarchy: the voice line code (0x0055C1C0) isn't as expected; the announcer still speaks");
    // push ebp / mov ebp,esp / push ecx / movzx eax, byte [0x2685118]
    const BYTE respawn[] = {0x55, 0x8B, 0xEC, 0x51, 0x0F, 0xB6, 0x05, 0x18, 0x51, 0x68, 0x02};
    if (memcmp(reinterpret_cast<const void*>(0xA31600), respawn, sizeof(respawn)) == 0)
        g_canRespawn = reinterpret_cast<CanRespawnFn>(rfa::HookFunction(0xA31600, sizeof(respawn), reinterpret_cast<const void*>(&CanRespawnHook)));
    if (!g_canRespawn) rfa::Log("Anarchy: Infestation's respawn rule (0x00A31600) isn't as expected; online, lives still count");
    for (const DWORD site : {0x87BFC7ul, 0x873173ul}) {
        const BYTE* const at = reinterpret_cast<const BYTE*>(site);
        LONG to = 0;
        memcpy(&to, at + 1, 4);
        if (at[0] != 0xE8 || site + 5 + static_cast<DWORD>(to) != 0x85E0C0) {
            rfa::Log("Anarchy: the damage call at %08lX isn't as expected; a death there with no killer counts for no one", site);
            continue;
        }
        BYTE call[5] = {0xE8};
        const LONG rel = static_cast<LONG>(reinterpret_cast<DWORD>(&DamageHook) - (site + 5));
        memcpy(call + 1, &rel, 4);
        rfa::PatchCode(reinterpret_cast<void*>(site), call, sizeof(call));
    }
    const BYTE heal[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18};  // push ebp / mov ebp,esp / sub esp,18h
    if (memcmp(reinterpret_cast<const void*>(0x857E10), heal, sizeof(heal)) == 0)
        g_heal = reinterpret_cast<HealFn>(rfa::HookFunction(0x857E10, sizeof(heal), reinterpret_cast<const void*>(&HealHook)));
    if (!g_heal) rfa::Log("Anarchy: the healing (0x00857E10) isn't as expected; health comes back in Anarchy");
    const BYTE message[] = {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x88, 0x04, 0x00, 0x00};  // push ebp / mov ebp,esp / sub esp,488h
    if (memcmp(reinterpret_cast<const void*>(0x581820), message, sizeof(message)) == 0)
        g_message = reinterpret_cast<MessageFn>(rfa::HookFunction(0x581820, sizeof(message), reinterpret_cast<const void*>(&MessageHook)));
    if (!g_message) rfa::Log("Anarchy: the HUD messages (0x00581820) aren't as expected; pickups stay in the kill feed");
    InstallLobbies();
    steamless::Install();  // (after the lobbies: its matchmaking stand-in asks through their hook)
}

// The pregame screen: a multiplayer match's common state (0xA22760, [0x26A7FD0]) keeps it up for [0x26A7FD8] ms,
// set to 10000 as the match is set up (0xA23510: mov [0x26A7FD8], 10000; its immediate at 0xA2356C). In Anarchy it's
// kPregameScreenMs.
const DWORD kPregameScreenMs = 3000;
void PregameScreen(bool anarchy) {
    const BYTE expected[] = {0xC7, 0x05, 0xD8, 0x7F, 0x6A, 0x02};
    BYTE* const at = reinterpret_cast<BYTE*>(0xA23566);
    if (memcmp(at, expected, sizeof(expected)) != 0) return;
    const DWORD ms = anarchy ? kPregameScreenMs : 10000;
    DWORD old = 0;
    if (!VirtualProtect(at + 6, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(at + 6, &ms, 4);
    VirtualProtect(at + 6, 4, old, &old);
}

// The DARK maps unlocked in Anarchy (they're Infestation's, unlocked by its own progress; Anarchy plays them all, so the
// map picker's lock on their names was wrong): the game's own switch for it, the console's
// Mp_infestation_unlock_dark_mode_levels (a byte, 0x026A31EA, set by 0x009F9690), on while Anarchy is, as it was after.
void DarkMaps(bool anarchy) {
    static int ok = -1;
    static BYTE saved = 0;
    static bool set = false;
    if (ok == -1) {
        const BYTE* const code = reinterpret_cast<const BYTE*>(0x9F9690);
        // (its reading of the byte: ... A0 EA 31 6A 02 / or 0F B6 05 EA 31 6A 02; checked by the address in it)
        ok = 0;
        for (int i = 0; i < 0x30; ++i)
            if (*reinterpret_cast<const DWORD*>(code + i) == 0x026A31EA) { ok = 1; break; }
        if (!ok) rfa::Log("Anarchy: the DARK maps' switch (0x009F9690) isn't as expected; their lock stays");
    }
    if (ok != 1) return;
    BYTE* const flag = reinterpret_cast<BYTE*>(0x26A31EA);
    if (anarchy && !set) saved = *flag, *flag = 1, set = true;
    else if (!anarchy && set) *flag = saved, set = false;
}

void Set(bool on) {
    if (on == g_on) return;
    g_on = on;
    PregameScreen(on);
    DarkMaps(on);
    g_active = false;
    g_ended = false;
    if (!on && *kDiedSlot == reinterpret_cast<DWORD>(&Died)) *kDiedSlot = 0xA30CA0;
    if (!on && *anarchy::kModeDamageSlot == reinterpret_cast<DWORD>(&anarchy::ModeDamage)) *anarchy::kModeDamageSlot = 0;
    if (!on && *kCurrentWave == g_standInWave) *kCurrentWave = nullptr;
    if (!on) Dispositions(false);
    if (!on) BotAim(false), BotAi(false);
    if (!on) RespawnTime(false);
    if (!on) RespawnSubtitle(0);
    if (!on) FriendlyFire(false);
    if (!on) HeroSystem(false);
    if (!on) NoDowning(false);
    if (!on) CompassEnemyPlayers(false);
    if (!on) SledgeMagnet(false);
    if (!on && !g_joiningSince) g_lobbyLow = g_lobbyHigh = 0;  // (offline after online: no lobby; but a joiner's lobby stays)
    if (!on) g_lan = false, g_lanData.clear();
    if (!on) g_settingsPut.clear(), g_cfgSeen.clear();
    g_board = false;
    rfa::Log(on ? "Anarchy: on (the next multiplayer match)" : "Anarchy: off");
}

}  // namespace anarchy

// rfa_anarchy([n[, lan]]) -> 1 when the next multiplayer match is Anarchy, else 0; with n, sets it (1 on, 0 off; lan 1:
// on a LAN, the System Link lobby).
int __cdecl LuaAnarchy(lua_State* L) {
    const int top = rfa::game::lua_gettop(L);
    if (top >= 1) {
        const bool on = rfa::game::lua_tonumber(L, 1) != 0;
        anarchy::Set(on);
        anarchy::g_lan = on && top >= 2 && rfa::game::lua_tonumber(L, 2) != 0;
        if (anarchy::g_lan) {
            anarchy::g_lobbyLow = anarchy::g_lobbyHigh = 0;  // (no Steam lobby on a LAN)
            rfa::Log("Anarchy: on a LAN (System Link)");
        }
    }
    rfa::game::lua_pushnumber(L, anarchy::g_on ? 1 : 0);
    return 1;
}

// rfa_anarchy_settings(minutes, kills[, bots[, weapon[, difficulty]]]): the lobby's time limit (minutes, 0 none), kill limit (0 none),
// bots (0..24) and weapon (an index of anarchy::kWeapons; 0 the level's own).
int __cdecl LuaAnarchySettings(lua_State* L) {
    const int top = rfa::game::lua_gettop(L);
    if (anarchy::Client()) {  // (a client plays by the host's settings: rfa_anarchy_sync / ReadCfg)
        anarchy::ReadCfg();
        return 0;
    }
    const std::string before = anarchy::SettingsText();
    if (top >= 1) anarchy::g_minutes = std::max(0, std::min(60, static_cast<int>(rfa::game::lua_tonumber(L, 1))));
    if (top >= 2) anarchy::g_killLimit = std::max(0, std::min(100, static_cast<int>(rfa::game::lua_tonumber(L, 2))));
    if (top >= 3) anarchy::g_botCount = std::max(0, std::min(anarchy::kMaxBots, static_cast<int>(rfa::game::lua_tonumber(L, 3))));
    if (top >= 4) anarchy::g_weapon = std::max(0, std::min(anarchy::kWeaponCount - 1, static_cast<int>(rfa::game::lua_tonumber(L, 4))));
    if (top >= 5) anarchy::g_difficulty = std::max(0, std::min(3, static_cast<int>(rfa::game::lua_tonumber(L, 5))));
    if (top >= 6) anarchy::g_respawnSeconds = std::max(1, std::min(15, static_cast<int>(rfa::game::lua_tonumber(L, 6))));
    if (top >= 7) anarchy::g_compass = rfa::game::lua_tonumber(L, 7) != 0;
    if (top >= 8) anarchy::g_mapVote = rfa::game::lua_tonumber(L, 8) != 0;
    if (top >= 9) anarchy::g_regen = rfa::game::lua_tonumber(L, 9) != 0;
    for (int i = 0; i < 3; ++i)  // (10-12: WEAPON 2, 3, 4)
        if (top >= 10 + i)
            anarchy::g_slotWeapons[i] = std::max(0, std::min(anarchy::kWeaponCount - 1, static_cast<int>(rfa::game::lua_tonumber(L, 10 + i))));
    if (top >= 13) anarchy::g_mode = std::max(0, std::min(3, static_cast<int>(rfa::game::lua_tonumber(L, 13))));  // (MODE)
    if (top >= 14) anarchy::g_botAi = std::max(0, std::min(4, static_cast<int>(rfa::game::lua_tonumber(L, 14))));  // (BOT AI)
    if (top >= 15) anarchy::g_pickupAmount = std::max(0, std::min(4, static_cast<int>(rfa::game::lua_tonumber(L, 15))));  // (WEAPON PICKUPS)
    const std::string now = anarchy::SettingsText();
    if (now != before)
        rfa::Log("Anarchy: %d min, %d kills, %d bots, weapon %d, difficulty %d, respawn %d s", anarchy::g_minutes, anarchy::g_killLimit,
                 anarchy::g_botCount, anarchy::g_weapon, anarchy::g_difficulty, anarchy::g_respawnSeconds);
    anarchy::PublishSettings();
    return 0;
}

// rfa_anarchy_sync() -> whether this is a client, then the match's settings: minutes, kills, bots, weapon, difficulty,
// respawn seconds, compass, map voting, health regen. The lobby calls it every moment: it keeps the LAN's messages going, and a client takes the
// host's settings (its lobby shows them), so the host's always reach everyone, in the lobby as in the match.
int __cdecl LuaAnarchySync(lua_State* L) {
    // (rfa_anarchy_sync(host): the lobby says whether it's the host, mp_is_host(); the loader's own guess otherwise)
    const bool host = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_toboolean(L, 1) != 0 : anarchy::Host();
    const bool client = anarchy::Online() && !host;
    if (anarchy::g_on && anarchy::g_lan) anarchy::LanPump(host);
    if (client) anarchy::ReadCfg();
    else if (host) anarchy::PublishSettings();
    anarchy::SyncStats();
    if (client) anarchy::ReadLobbyTeams();  // (Team Anarchy's lobby teams: the host decides, from each player's pick)
    else anarchy::HostLobbyTeams();
    anarchy::SendMyPick();
    rfa::game::lua_pushboolean(L, client);
    rfa::game::lua_pushnumber(L, anarchy::g_minutes);
    rfa::game::lua_pushnumber(L, anarchy::g_killLimit);
    rfa::game::lua_pushnumber(L, anarchy::g_botCount);
    rfa::game::lua_pushnumber(L, anarchy::g_weapon);
    rfa::game::lua_pushnumber(L, anarchy::g_difficulty);
    rfa::game::lua_pushnumber(L, anarchy::g_respawnSeconds);
    rfa::game::lua_pushboolean(L, anarchy::g_compass);
    rfa::game::lua_pushboolean(L, anarchy::g_mapVote);
    rfa::game::lua_pushboolean(L, anarchy::g_regen);
    for (int i = 0; i < 3; ++i) rfa::game::lua_pushnumber(L, anarchy::g_slotWeapons[i]);  // (WEAPON 2, 3, 4)
    rfa::game::lua_pushnumber(L, anarchy::g_mode);  // (MODE: 0 Anarchy, 1 Team Anarchy)
    rfa::game::lua_pushnumber(L, anarchy::g_botAi);  // (BOT AI)
    rfa::game::lua_pushnumber(L, anarchy::g_pickupAmount);  // (WEAPON PICKUPS)
    return 16;
}

std::string Utf8(const wchar_t* text) {
    if (!text) return std::string();
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return std::string();
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, &out[0], size, nullptr, nullptr);
    return out;
}

// rfa_anarchy_bot(i) -> bot i's (1-based) name, portrait (mp_character.xtbl's list image), score (kills less suicides),
// kills, deaths, alive; how many bots the match has; and whether it's a bot (online, in a match, the rows are the
// other players and then the bots). Names are there in the lobby too.
int __cdecl LuaAnarchyBot(lua_State* L) {
    static const char* const kPortraits[] = {"ui_mp_port_marauder2", "ui_mp_port_darius", "ui_mp_port_kara", "ui_mp_port_marauder1"};
    const int i = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1 : 0;
    // (lobby: the lobby's bot slots and cards ask for the bots alone; after a match a client's g_active stays on, and
    // the match's rows, the other players first, gave the first bot slot the host's name, 2026-12-24)
    const bool lobby = rfa::game::lua_gettop(L) >= 2 && rfa::game::lua_toboolean(L, 2) != 0;
    const bool rows = !lobby && anarchy::Online() && anarchy::g_active;
    if (i < 0 || (i >= anarchy::kMaxBots && !rows)) {
        rfa::game::lua_pushstring(L, "");
        rfa::game::lua_pushstring(L, "");
        for (int n = 0; n < 3; ++n) rfa::game::lua_pushnumber(L, 0);
        rfa::game::lua_pushboolean(L, false);
        rfa::game::lua_pushnumber(L, rows ? static_cast<int>(anarchy::OtherRows().size()) : anarchy::g_botCount);
        rfa::game::lua_pushboolean(L, true);
        return 8;
    }
    if (rows) {
        // Online, in a match: the other players, then the bots (the host's; a client's from the host's lobby data)
        const std::vector<anarchy::Row> rows = anarchy::OtherRows();
        const int count = static_cast<int>(rows.size());
        const bool real = i < count;
        rfa::game::lua_pushstring(L, real ? Utf8(rows[i].name.c_str()).c_str() : "");
        rfa::game::lua_pushstring(L, kPortraits[i % 4]);
        rfa::game::lua_pushnumber(L, real ? rows[i].score : 0);
        rfa::game::lua_pushnumber(L, real ? rows[i].kills : 0);
        rfa::game::lua_pushnumber(L, real ? rows[i].deaths : 0);
        rfa::game::lua_pushboolean(L, real && rows[i].alive);
        rfa::game::lua_pushnumber(L, count);
        rfa::game::lua_pushboolean(L, !real || rows[i].bot);
        rfa::game::lua_pushnumber(L, real ? rows[i].team : -1);
        return 9;
    }
    const anarchy::Bot& bot = anarchy::g_bots[i];
    rfa::game::lua_pushstring(L, Utf8(anarchy::SlotName(i)).c_str());
    rfa::game::lua_pushstring(L, kPortraits[i % 4]);
    rfa::game::lua_pushnumber(L, bot.kills);
    rfa::game::lua_pushnumber(L, bot.kills + bot.suicides);
    rfa::game::lua_pushnumber(L, bot.deaths);
    rfa::game::lua_pushboolean(L, bot.alive);
    rfa::game::lua_pushnumber(L, anarchy::g_botCount);
    rfa::game::lua_pushboolean(L, true);
    rfa::game::lua_pushnumber(L, anarchy::BotTeam(i));
    return 9;
}

// rfa_anarchy_team() -> the mode (0 Anarchy, 1 Team Anarchy, 2 Damage Control), the player's team (0 Red, 1 Blue, -1 none), Red's score,
// Blue's score. rfa_anarchy_bot's ninth value is a row's team.
int __cdecl LuaAnarchyTeam(lua_State* L) {
    rfa::game::lua_pushnumber(L, anarchy::g_mode);
    rfa::game::lua_pushnumber(L, anarchy::TeamOfPlayer(anarchy::PlayerName(anarchy::Player())));
    rfa::game::lua_pushnumber(L, anarchy::TeamScore(0));
    rfa::game::lua_pushnumber(L, anarchy::TeamScore(1));
    return 4;
}

// rfa_anarchy_points() -> Damage Control's points: how many (0 in the other modes), the one the player stands in (1-based,
// 0 none), then each point's owner (0 Red Faction, 1 the Cultists, -1 no one) and progress (-100 Red Faction's to 100).
int __cdecl LuaAnarchyPoints(lua_State* L) {
    const int count = anarchy::PointsMode() && anarchy::g_active ? static_cast<int>(std::min<size_t>(3, anarchy::g_points.size())) : 0;
    rfa::game::lua_pushnumber(L, count);
    rfa::game::lua_pushnumber(L, count ? anarchy::PointOfPlayer() : 0);
    for (int k = 0; k < 3; ++k) {
        rfa::game::lua_pushnumber(L, k < count ? anarchy::g_points[static_cast<size_t>(k)].owner : -1);
        rfa::game::lua_pushnumber(L, k < count ? static_cast<int>(anarchy::g_points[static_cast<size_t>(k)].progress) : 0);
    }
    return 8;
}

// rfa_anarchy_flags() -> Capture the Flag's flags, Red Faction's then the Cultists': each one's state (0 at home, 1
// carried, 2 dropped; -1 not Capture the Flag), whether the player carries it, and the seconds before a dropped one
// goes home.
int __cdecl LuaAnarchyFlags(lua_State* L) {
    const bool on = anarchy::g_mode == 3 && anarchy::g_active;
    const DWORD now = GetTickCount();
    for (int t = 0; t < 2; ++t) {
        const anarchy::Flag& f = anarchy::g_flags[t];
        rfa::game::lua_pushnumber(L, on ? f.state : -1);
        rfa::game::lua_pushboolean(L, on && anarchy::CarryingFlag(t));
        int secs = 0;
        if (on && f.state == 2)
            secs = anarchy::Client() ? anarchy::g_flagSecs[t]
                                     : static_cast<int>((anarchy::kFlagReturnMs - std::min(anarchy::kFlagReturnMs, now - f.droppedAt) + 999) / 1000);
        rfa::game::lua_pushnumber(L, secs);
    }
    return 6;
}

// rfa_anarchy_team_pick(team): the player's pick in the lobby (0 Red, 1 Blue; -1 none). rfa_anarchy_lobby_team(name)
// -> that player's team in the lobby (-1 none); rfa_anarchy_lobby_bot_team(i) -> bot i's (1-based).
int __cdecl LuaAnarchyTeamPick(lua_State* L) {
    const int team = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) : -1;
    if (team != anarchy::g_myPick) {
        anarchy::g_myPick = team == 0 || team == 1 ? team : -1;
        anarchy::g_pickSentAt = 0;  // (sent now)
        anarchy::SendMyPick();
        rfa::Log("Team Anarchy: the player picks %s", team == 0 ? "Red" : team == 1 ? "Blue" : "no team");
    }
    return 0;
}
int __cdecl LuaAnarchyLobbyTeam(lua_State* L) {
    const char* name = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;  // (none: the player's own)
    rfa::game::lua_pushnumber(L, anarchy::Teams() ? anarchy::LobbyTeamOf(name ? anarchy::Wide(name) : anarchy::MyStatsName()) : -1);
    return 1;
}
int __cdecl LuaAnarchyLobbyBotTeam(lua_State* L) {
    const int i = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1 : -1;
    rfa::game::lua_pushnumber(L, anarchy::Teams() && i >= 0 && static_cast<size_t>(i) < anarchy::g_lobbyBotTeams.size() ? anarchy::g_lobbyBotTeams[static_cast<size_t>(i)] : -1);
    return 1;
}

// rfa_anarchy_lobby_order(name1, name2, ...): the lobby's players in its order (its cards are coloured by team in it:
// Red, Blue, Red..., then the bots); Team Anarchy's teams start from it.
int __cdecl LuaAnarchyLobbyOrder(lua_State* L) {
    const int top = rfa::game::lua_gettop(L);
    anarchy::g_lobbyOrder.clear();
    for (int i = 1; i <= top && i <= 32; ++i) {
        const char* name = rfa::game::lua_tolstring(L, i, nullptr);
        anarchy::g_lobbyOrder.push_back(name ? anarchy::Wide(name) : std::wstring());
    }
    return 0;
}

// rfa_anarchy_player_name() -> the player's name from his network record (as the lobby shows it; the results list's
// own has a character in front, which pushed the name onto two lines), or "".
int __cdecl LuaAnarchyPlayerName(lua_State* L) {
    rfa::game::lua_pushstring(L, Utf8(anarchy::PlayerName(anarchy::Player()).c_str()).c_str());
    return 1;
}

// rfa_anarchy_player_kills(name) -> a player's kills and deaths for his stats card in Anarchy: the player's own career
// (rfa_mods.ini [Anarchy]) when the name is his (the card's may have a character in front: matched by its end), else
// that player's in the match now or last (the scoreboard's rows), else -1, -1.
int __cdecl LuaAnarchyPlayerKills(lua_State* L) {
    const char* const given = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;
    const std::wstring name = given ? anarchy::Wide(given) : std::wstring();
    auto same = [&](const std::wstring& other) {
        return !other.empty() && name.size() >= other.size() && name.compare(name.size() - other.size(), other.size(), other) == 0;
    };
    int kills = -1, deaths = -1;
    if (same(anarchy::PlayerName(anarchy::Player()))) {
        kills = anarchy::CareerValue(L"Kills"), deaths = anarchy::CareerValue(L"Deaths");
    } else {
        for (const anarchy::Row& row : anarchy::OtherRows())
            if (!row.bot && same(row.name)) { kills = row.score, deaths = row.deaths; break; }
    }
    rfa::game::lua_pushnumber(L, kills);
    rfa::game::lua_pushnumber(L, deaths);
    return 2;
}

// rfa_anarchy_last_match(name, bot) -> that player's (bot true: that bot's) kills and deaths in the last Anarchy match
// (the lobby's slots show them), else -1, -1. Names are compared by their letters and digits alone, any case (the
// lobby's carry bytes of the game's own in them, seen 2026-12-23: "\x80\xaaNot \xaaPark\ner" for "Not Parker"), exactly,
// else when either ends with the other (either can carry more in front, a character's name say). A player's name with
// no match is logged, once each.
std::set<std::wstring> g_lastMatchMissed;
int __cdecl LuaAnarchyLastMatch(lua_State* L) {
    const int args = rfa::game::lua_gettop(L);
    const char* const given = args >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;
    const bool bot = args >= 2 && rfa::game::lua_toboolean(L, 2) != 0;
    std::wstring name = given ? anarchy::Wide(given) : std::wstring();
    int kills = -1, deaths = -1;
    if (anarchy::g_on && !name.empty() && !anarchy::g_lastMatch.empty()) {
        auto lower = [](const std::wstring& s) { return anarchy::NameKey(s); };
        auto ends = [](const std::wstring& s, const std::wstring& end) {
            return !end.empty() && s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
        };
        const std::wstring want = lower(name);
        const anarchy::Row* found = nullptr;
        for (const anarchy::Row& row : anarchy::g_lastMatch)
            if (!want.empty() && row.bot == bot && lower(row.name) == want) { found = &row; break; }
        if (!found)
            for (const anarchy::Row& row : anarchy::g_lastMatch) {
                const std::wstring have = lower(row.name);
                if (row.bot == bot && (ends(want, have) || ends(have, want))) { found = &row; break; }
            }
        if (!found && !bot && !want.empty() && want == lower(anarchy::Wide(anarchy::HostName())))  // (the lobby has the player as his Steam name)
            for (const anarchy::Row& row : anarchy::g_lastMatch)
                if (row.me) { found = &row; break; }
        if (found) kills = found->score, deaths = found->deaths;
        else if (!bot && g_lastMatchMissed.insert(name).second)
            rfa::Log("Anarchy: the lobby's \"%s\" wasn't in the last match's scores", given);
    }
    rfa::game::lua_pushnumber(L, kills);
    rfa::game::lua_pushnumber(L, deaths);
    return 2;
}

// rfa_anarchy_progress() -> the player's Anarchy level, XP into it, XP it needs, salvage (Anarchy's balance), how long
// ago a level was gained in the match (ms; -1 none or over 10 s ago), that level, the XP this match has given, and the
// XP in all. rfa_anarchy_xp_level(xp) -> the level, XP into it and XP it needs, at that much XP (the results' bar,
// filling from the match's start to now).
int __cdecl LuaAnarchyProgress(lua_State* L) {
    int into = 0, need = 0;
    const int xp = anarchy::CareerValue(L"XP");
    const int level = anarchy::LevelOf(xp, &into, &need);
    const DWORD age = anarchy::g_levelUpAt ? GetTickCount() - anarchy::g_levelUpAt : 0;
    const bool recent = anarchy::g_on && anarchy::g_levelUpAt && age < 10000;
    rfa::game::lua_pushnumber(L, level);
    rfa::game::lua_pushnumber(L, into);
    rfa::game::lua_pushnumber(L, need);
    rfa::game::lua_pushnumber(L, anarchy::CareerValue(L"Salvage"));
    rfa::game::lua_pushnumber(L, recent ? static_cast<double>(age) : -1);
    rfa::game::lua_pushnumber(L, anarchy::g_levelUpTo);
    rfa::game::lua_pushnumber(L, anarchy::g_matchXp);
    rfa::game::lua_pushnumber(L, xp);
    return 8;
}
// rfa_anarchy_match_xp() -> this match's XP from kills, from finishing (500), from winning (1,000 or 0), the salvage
// the levels gained paid, and the levels gained (the first, the last; 0 0 none). rfa_anarchy_level_reward(level) -> the
// salvage reaching that level pays. (The XP screen after the match: ui_wrecking_crew_end_score.lua.)
int __cdecl LuaAnarchyMatchXp(lua_State* L) {
    const int total = anarchy::CareerValue(L"XP");
    const int now = anarchy::LevelOf(total), was = anarchy::LevelOf(total - anarchy::g_matchXp);
    const int win = anarchy::g_matchWon ? anarchy::kXpPerWin : 0;
    rfa::game::lua_pushnumber(L, anarchy::g_matchKillXp);
    rfa::game::lua_pushnumber(L, anarchy::g_matchEndXp - win);
    rfa::game::lua_pushnumber(L, win);
    rfa::game::lua_pushnumber(L, anarchy::g_matchReward);
    rfa::game::lua_pushnumber(L, now > was ? was + 1 : 0);
    rfa::game::lua_pushnumber(L, now > was ? now : 0);
    return 6;
}
// Map voting (the lobby): rfa_anarchy_vote_ballot(file1, name1, file2, name2, file3, name3, reroll) the host's new round
// of three maps (reroll: drawn again after a veto); rfa_anarchy_vote(i) the player's vote (1-3; 0 none);
// rfa_anarchy_veto(on) his veto; rfa_anarchy_vote_state(host) -> whether there's a round, the seconds left, the three
// names, the three files, the three vote counts, vetoes, players, the player's vote, his veto, whether it's been
// rerolled, the round's number, and whether MAP VOTING is on (the host's lobby calls it every moment: it counts and puts the round in the lobby).
int __cdecl LuaAnarchyVoteBallot(lua_State* L) {
    anarchy::Ballot& b = anarchy::g_ballot;
    const int top = rfa::game::lua_gettop(L);
    b.round = (b.round > 0 ? b.round : static_cast<int>(GetTickCount() % 90000)) + 1;
    for (int i = 0; i < 3; ++i) {
        const char* file = top >= 1 + 2 * i ? rfa::game::lua_tolstring(L, 1 + 2 * i, nullptr) : nullptr;
        const char* name = top >= 2 + 2 * i ? rfa::game::lua_tolstring(L, 2 + 2 * i, nullptr) : nullptr;
        b.file[i] = file ? file : "", b.name[i] = name ? name : "";
    }
    b.rerolled = top >= 7 && rfa::game::lua_toboolean(L, 7) != 0;
    b.length = b.rerolled ? anarchy::kVoteSecondsAgain : anarchy::kVoteSeconds;
    b.deadline = 0, b.seconds = b.length, b.used = false;
    rfa::Log("Anarchy: map vote round %d: %s, %s, %s%s", b.round, b.file[0].c_str(), b.file[1].c_str(), b.file[2].c_str(), b.rerolled ? " (vetoed: drawn again)" : "");
    return 0;
}
int __cdecl LuaAnarchyVote(lua_State* L) {
    anarchy::g_myVote = std::max(0, std::min(3, rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) : 0));
    anarchy::g_myVoteRound = anarchy::g_ballot.round;
    anarchy::SendMyVote(true);
    return 0;
}
int __cdecl LuaAnarchyVeto(lua_State* L) {
    anarchy::g_myVeto = rfa::game::lua_gettop(L) >= 1 && rfa::game::lua_toboolean(L, 1) != 0;
    anarchy::g_myVoteRound = anarchy::g_ballot.round;
    anarchy::SendMyVote(true);
    return 0;
}
int __cdecl LuaAnarchyVoteState(lua_State* L) {
    const bool host = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_toboolean(L, 1) != 0 : anarchy::Host();
    anarchy::Ballot& b = anarchy::g_ballot;
    if (host || !anarchy::Online()) {
        anarchy::HostBallot();
    } else {
        anarchy::ReadBallot();
    }
    if (anarchy::g_myVoteRound != b.round) anarchy::g_myVote = 0, anarchy::g_myVeto = false, anarchy::g_myVoteRound = b.round;
    if (!host) anarchy::SendMyVote(false);
    rfa::game::lua_pushboolean(L, b.round > 0 && !b.used);
    rfa::game::lua_pushnumber(L, b.seconds);
    for (int i = 0; i < 3; ++i) rfa::game::lua_pushstring(L, b.name[i].c_str());
    for (int i = 0; i < 3; ++i) rfa::game::lua_pushstring(L, b.file[i].c_str());
    for (int i = 0; i < 3; ++i) rfa::game::lua_pushnumber(L, b.votes[i]);
    rfa::game::lua_pushnumber(L, b.vetoes);
    rfa::game::lua_pushnumber(L, b.players);
    rfa::game::lua_pushnumber(L, anarchy::g_myVote);
    rfa::game::lua_pushboolean(L, anarchy::g_myVeto);
    rfa::game::lua_pushboolean(L, b.rerolled);
    rfa::game::lua_pushnumber(L, b.round);
    rfa::game::lua_pushboolean(L, anarchy::g_mapVote);  // (18th, after the lobby's 17: MAP VOTING on, as the host set it)
    return 18;
}

// rfa_anarchy_xp_screen() -> whether the XP screen has been opened after this match (then it has: the results open it
// once, even if they're made again as it closes).
int __cdecl LuaAnarchyXpScreen(lua_State* L) {
    rfa::game::lua_pushboolean(L, anarchy::g_xpScreenShown);
    anarchy::g_xpScreenShown = true;
    return 1;
}
int __cdecl LuaAnarchyLevelReward(lua_State* L) {
    const int level = static_cast<int>(rfa::game::lua_tonumber(L, 1));
    rfa::game::lua_pushnumber(L, level > anarchy::kMaxLevel ? 0 : anarchy::LevelReward(level));
    return 1;
}
// rfa_anarchy_bot_level(bot) -> a bot's (1-based slot) made-up level, XP into it and XP it needs: random, drawn once a
// run of the game for each slot (levels 1 to 50, the low ones likelier), so a bot keeps its level all session.
int __cdecl LuaAnarchyBotLevel(lua_State* L) {
    static int levels[anarchy::kMaxBots] = {}, into[anarchy::kMaxBots] = {};
    static DWORD seed = 0;
    if (!seed) {
        seed = GetTickCount() | 1;
        auto next = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7FFF; };
        for (int i = 0; i < anarchy::kMaxBots; ++i) {
            const int a = static_cast<int>(next() % 50), b = static_cast<int>(next() % 50);
            levels[i] = 1 + std::min(a, b);  // (the lower of two: the low levels likelier)
            into[i] = static_cast<int>(next() % 1000);  // (thousandths of the way to the next)
        }
    }
    const int slot = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1 : -1;
    const int i = slot >= 0 && slot < anarchy::kMaxBots ? slot : 0;
    const int need = anarchy::XpForLevel(levels[i]);
    rfa::game::lua_pushnumber(L, levels[i]);
    rfa::game::lua_pushnumber(L, need * into[i] / 1000);
    rfa::game::lua_pushnumber(L, need);
    return 3;
}

// Camos, bought and equipped per weapon (w: 1..the weapon count; i: 1..the camo count, 0 NONE).
// rfa_anarchy_camo_weapon(w) -> the weapon's name, its equipped camo's name ("NONE"), the weapon count, and how many
//   camos it owns.
// rfa_anarchy_camo_info(w, i) -> camo i's name, its section ("CLASSIC", "MAGMA", ...), its price, owned (for that
//   weapon), equipped (on it), the camo count, whether it's animated, and the Anarchy level it comes with (0: sold).
// rfa_anarchy_camo_buy_for(w, i) -> "bought" (the salvage taken; it's equipped on that weapon), "owned" or "short" (too
//   little salvage). For testing, [Anarchy] FreePurchases=1 makes every purchase free.
// rfa_anarchy_camo_equip_for(w, i) -> whether it's equipped on that weapon now (0 none; else only an owned one).
// (rfa_anarchy_camo / _buy / _equip, the calls of before camos were per weapon, are kept: they act on every weapon.)
namespace {
int LuaInt(lua_State* L, int at) {
    return rfa::game::lua_gettop(L) >= at ? static_cast<int>(rfa::game::lua_tonumber(L, at)) : 0;
}
// Buys a camo for one weapon (weapon -1: for every weapon, at kCamoWeaponCount / 4 times its price).
const char* BuyCamo(int weapon, int camo) {
    if (camo < 0 || camo >= anarchy::kCamoCount) return "short";
    if (weapon >= 0 ? anarchy::CamoOwned(weapon, camo) : anarchy::CamoOwned(-1, camo)) return "owned";
    if (anarchy::kCamos[camo].level > 0) return "locked";  // (a level camo isn't sold)
    const int balance = anarchy::CareerValue(L"Salvage");
    // (testing: [Anarchy] FreePurchases=1 in rfa_mods.ini makes every camo free; the salvage isn't touched)
    const bool freeBuy = anarchy::CareerValue(L"FreePurchases") != 0;
    const int price = freeBuy ? 0 : anarchy::kCamos[camo].price * (weapon >= 0 ? 1 : anarchy::kCamoWeaponCount / 4);
    if (balance < price) return "short";
    std::string owned = anarchy::IniString(L"Camos");
    const std::string entry = weapon >= 0 ? std::string(anarchy::kCamoWeapons[weapon].key) + ":" + anarchy::kCamos[camo].key
                                          : std::string(anarchy::kCamos[camo].key);
    owned += (owned.empty() ? "" : ",") + entry;
    WritePrivateProfileStringW(L"Anarchy", L"Salvage", std::to_wstring(balance - price).c_str(), rfa::IniPath().c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Camos", anarchy::Wide(owned).c_str(), rfa::IniPath().c_str());
    anarchy::OwnedCamosChanged();
    rfa::Log("Anarchy: bought the %s camo for %s for %d salvage (%d left)%s", anarchy::kCamos[camo].key,
             weapon >= 0 ? anarchy::kCamoWeapons[weapon].key : "every weapon", price, balance - price, freeBuy ? " (FreePurchases is on)" : "");
    if (weapon >= 0) {
        anarchy::EquipCamo(weapon, camo);
    } else {
        for (int w = 0; w < anarchy::kCamoWeaponCount; ++w) anarchy::EquipCamo(w, camo);
    }
    return "bought";
}
}  // namespace

int __cdecl LuaAnarchyCamoWeapon(lua_State* L) {
    const int weapon = LuaInt(L, 1) - 1;
    const bool valid = weapon >= 0 && weapon < anarchy::kCamoWeaponCount;
    const int camo = valid ? anarchy::CamoEquipped(weapon) : -1;
    int owned = 0;
    for (int i = 0; valid && i < anarchy::kCamoCount; ++i)
        if (anarchy::CamoOwned(weapon, i)) ++owned;
    rfa::game::lua_pushstring(L, valid ? anarchy::kCamoWeapons[weapon].label : "");
    rfa::game::lua_pushstring(L, camo >= 0 ? anarchy::kCamos[camo].label : "NONE");
    rfa::game::lua_pushnumber(L, anarchy::kCamoWeaponCount);
    rfa::game::lua_pushnumber(L, owned);
    return 4;
}
int __cdecl LuaAnarchyCamoInfo(lua_State* L) {
    const int weapon = LuaInt(L, 1) - 1;
    const int camo = LuaInt(L, 2) - 1;
    const bool valid = camo >= 0 && camo < anarchy::kCamoCount;
    rfa::game::lua_pushstring(L, valid ? anarchy::kCamos[camo].label : "NONE");
    rfa::game::lua_pushstring(L, valid ? anarchy::kCamos[camo].section : "");
    rfa::game::lua_pushnumber(L, valid ? anarchy::kCamos[camo].price : 0);
    rfa::game::lua_pushboolean(L, !valid || anarchy::CamoOwned(weapon, camo));
    rfa::game::lua_pushboolean(L, anarchy::CamoEquipped(weapon) == (valid ? camo : -1));
    rfa::game::lua_pushnumber(L, anarchy::kCamoCount);
    rfa::game::lua_pushboolean(L, valid && anarchy::kCamos[camo].frames > 0);
    rfa::game::lua_pushnumber(L, valid ? anarchy::kCamos[camo].level : 0);
    return 8;
}
// rfa_anarchy_career() -> the player's Anarchy kills and deaths (all his matches), the camos he has on at least one
// weapon and how many there are, and the level camos unlocked and how many there are (his stats card).
int __cdecl LuaAnarchyCareer(lua_State* L) {
    int owned = 0, levelOwned = 0, levelTotal = 0;
    for (int c = 0; c < anarchy::kCamoCount; ++c) {
        bool any = false;
        for (int w = 0; w < anarchy::kCamoWeaponCount && !any; ++w) any = anarchy::CamoOwned(w, c);
        if (any) ++owned;
        if (anarchy::kCamos[c].level > 0) {
            ++levelTotal;
            if (any) ++levelOwned;
        }
    }
    rfa::game::lua_pushnumber(L, anarchy::CareerValue(L"Kills"));
    rfa::game::lua_pushnumber(L, anarchy::CareerValue(L"Deaths"));
    rfa::game::lua_pushnumber(L, owned);
    rfa::game::lua_pushnumber(L, anarchy::kCamoCount);
    rfa::game::lua_pushnumber(L, levelOwned);
    rfa::game::lua_pushnumber(L, levelTotal);
    return 6;
}
// rfa_anarchy_player_stats(name) -> whether that player's Anarchy stats are known (the player's own always), then his
// level, XP into it, XP it needs, kills, deaths, camos owned, camos in all, the next level camo's name ("" none), its
// level and its number (for the stats card).
int __cdecl LuaAnarchyPlayerStats(lua_State* L) {
    const char* const given = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;
    const std::wstring key = given ? anarchy::NameKey(anarchy::Wide(given)) : std::wstring();
    std::string text;
    const bool mine = !key.empty() && key == anarchy::NameKey(anarchy::MyStatsName());
    if (mine || key.empty()) {
        text = anarchy::MyStatsText();
    } else {
        const auto found = anarchy::g_playerStats.find(key);
        if (found != anarchy::g_playerStats.end()) text = found->second;
    }
    const std::vector<std::string> v = anarchy::Split(text, ',');
    const bool known = v.size() >= 9;
    rfa::game::lua_pushboolean(L, known);
    for (int i = 0; i < 7; ++i) rfa::game::lua_pushnumber(L, known ? atoi(v[i].c_str()) : 0);
    const int camo = known ? atoi(v[8].c_str()) : 0;
    rfa::game::lua_pushstring(L, camo >= 1 && camo <= anarchy::kCamoCount ? anarchy::kCamos[camo - 1].label : "");
    rfa::game::lua_pushnumber(L, known ? atoi(v[7].c_str()) : 0);
    rfa::game::lua_pushnumber(L, camo);
    return 11;
}
// rfa_anarchy_level_camo(level) -> the name of the camo reaching that Anarchy level unlocks ("" none) and its number
// (as rfa_anarchy_camo_info / _view number it; 0 none).
int __cdecl LuaAnarchyLevelCamo(lua_State* L) {
    const int level = LuaInt(L, 1);
    const char* name = "";
    int number = 0;
    for (int i = 0; i < anarchy::kCamoCount; ++i)
        if (level > 0 && anarchy::kCamos[i].level == level) name = anarchy::kCamos[i].label, number = i + 1;
    rfa::game::lua_pushstring(L, name);
    rfa::game::lua_pushnumber(L, number);
    return 2;
}
// rfa_anarchy_camo_view(w, i, frame) -> the name of weapon w's turning-gun picture number frame with camo i (0 NONE),
// "" if its pictures aren't there, and how many pictures a turn has.
// rfa_anarchy_camo_swatch(i, frame, locked) -> camo i's swatch (locked: a level camo with a padlock over it) (its pattern alone; as rfa_anarchy_camo_info numbers it), ""
// if it isn't there; and its frames (0: still) and each frame's milliseconds.
int __cdecl LuaAnarchyCamoSwatch(lua_State* L) {
    const int camo = LuaInt(L, 1) - 1;
    const bool valid = camo >= 0 && camo < anarchy::kCamoCount;
    const bool locked = rfa::game::lua_gettop(L) >= 3 && rfa::game::lua_toboolean(L, 3) != 0;
    rfa::game::lua_pushstring(L, valid ? anarchy::camos::Swatch(camo, LuaInt(L, 2), locked).c_str() : "");
    rfa::game::lua_pushnumber(L, valid ? anarchy::kCamos[camo].frames : 0);
    rfa::game::lua_pushnumber(L, valid ? anarchy::kCamos[camo].frameMs : 0);
    return 3;
}
// rfa_anarchy_map_card(file name) -> the picture for that level's card in the map vote ("" if there are none).
int __cdecl LuaAnarchyMapCard(lua_State* L) {
    const char* const level = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;
    rfa::game::lua_pushstring(L, anarchy::camos::MapCard(level ? level : "").c_str());
    return 1;
}
// rfa_reticle(weapon) -> the HUD's crosshair for the weapon (its name, as the HUD has it): the centre picture, the ring
// picture ("" none), the ring's size (times the game's spread), whether the game's ticks show, whether the top one does,
// whether the game's dot does, and the colour (r, g, b, 0 to 255). [Reticle] Style / Colour read again every second.
// rfa_anarchy_logos() -> the team logos' pictures, Red Faction's and the blue team's, and how much to size them (nil:
// none yet): Armageddon's own badge pictures, else the ones made from Guerrilla's.
int __cdecl LuaAnarchyLogos(lua_State* L) {
    const int badges = anarchy::camos::BadgeLogos();
    if (badges == 1) {
        rfa::game::lua_pushstring(L, "ui_badge_icon_fiststar");
        rfa::game::lua_pushstring(L, "ui_badge_icon_edf");
        rfa::game::lua_pushnumber(L, 0.42);  // (the badges' pictures are twice the size of Guerrilla's HUD logos: shown smaller)
        return 3;
    }
    if (badges < 0 && anarchy::camos::LogosLoaded()) {
        rfa::game::lua_pushstring(L, "rfac_logo_rf_white.tga");
        rfa::game::lua_pushstring(L, "rfac_logo_edf_white.tga");
        rfa::game::lua_pushnumber(L, 1.0);
        return 3;
    }
    return 0;
}
int __cdecl LuaReticle(lua_State* L) {
    static int style = 0, colour = 0;
    static DWORD at = 0;
    if (!at || GetTickCount() - at > 1000) {
        at = GetTickCount() | 1;
        style = rfa::IniInt(L"Reticle", L"Style", 0);
        colour = rfa::IniInt(L"Reticle", L"Colour", 0);
        if (colour < 0 || colour >= anarchy::camos::kReticleColourCount) colour = 0;
    }
    const char* const weapon = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;
    float ringScale = 1.f;
    const anarchy::camos::ReticleStyle* r = anarchy::camos::ReticleFor(style, weapon ? weapon : "", &ringScale);
    if ((r->center[0] || r->ring[0]) && !anarchy::camos::ReticlesLoaded()) r = &anarchy::camos::kReticles[0];
    const anarchy::camos::ReticleColour& c = anarchy::camos::kReticleColours[colour];
    rfa::game::lua_pushstring(L, r->center);
    rfa::game::lua_pushstring(L, r->ring);
    rfa::game::lua_pushnumber(L, r->ringScale * ringScale);
    rfa::game::lua_pushboolean(L, r->ticks);
    rfa::game::lua_pushboolean(L, r->top);
    rfa::game::lua_pushboolean(L, r->dot);
    rfa::game::lua_pushnumber(L, c.r);
    rfa::game::lua_pushnumber(L, c.g);
    rfa::game::lua_pushnumber(L, c.b);
    return 9;
}
// rfa_reticle_choices() -> the styles' names for a list of them (a style not unlocked yet: "CHEVRON
// (LEVEL 12)"), then RETICLE COLOUR's: the count of styles, the styles' names, the count of colours, their names.
// rfa_anarchy_reset_progress(): the player's own stats card's RESET PROGRESS, once he's said yes: his Anarchy level
// back to the start (XP 0) and every unlock gone (the camos bought, those equipped on each weapon, a reticle that
// unlocked with the level: back to the game's own). His salvage, kills and deaths stay. [Anarchy] as it was is kept
// first as [AnarchyBeforeReset] in rfa_mods.ini (to put back by hand if it was a mistake).
int __cdecl LuaAnarchyResetProgress(lua_State*) {
    using namespace anarchy;
    const std::wstring ini = rfa::IniPath();
    std::vector<wchar_t> section(65536);
    const DWORD got = GetPrivateProfileSectionW(L"Anarchy", section.data(), static_cast<DWORD>(section.size()), ini.c_str());
    if (got > 0 && got < section.size() - 2) {
        WritePrivateProfileSectionW(L"AnarchyBeforeReset", nullptr, ini.c_str());  // (an older one replaced)
        WritePrivateProfileSectionW(L"AnarchyBeforeReset", section.data(), ini.c_str());
    }
    WritePrivateProfileStringW(L"Anarchy", L"XP", L"0", ini.c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Camos", L"", ini.c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Reticles", L"", ini.c_str());  // (the test unlock's)
    WritePrivateProfileStringW(L"Anarchy", L"Camo", L"", ini.c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Effects", L"", ini.c_str());
    WritePrivateProfileStringW(L"Anarchy", L"Effect", L"", ini.c_str());
    for (int w = 0; w < kCamoWeaponCount; ++w)
        WritePrivateProfileStringW(L"Anarchy", (L"Camo_" + Wide(kCamoWeapons[w].key)).c_str(), nullptr, ini.c_str());
    AcquireSRWLockExclusive(&g_camoLock);
    g_camoEquippedRead = false;  // (read again: none now)
    ReleaseSRWLockExclusive(&g_camoLock);
    OwnedCamosChanged();
    const int style = rfa::IniInt(L"Reticle", L"Style", 0);
    if (style >= 0 && style < camos::kReticleCount && camos::kReticles[style].level > 1)
        WritePrivateProfileStringW(L"Reticle", L"Style", L"0", ini.c_str());
    rfa::Log("Anarchy: progress reset (level, camos and unlocks; the old [Anarchy] kept as [AnarchyBeforeReset])");
    return 0;
}
// rfa_next_unlock(level, frame) -> what the next Anarchy level with an unlock gives after "level" (a level camo or a
// reticle, whichever comes first; both: the camo): its name ("CIRCUIT CAMO", "CHEVRON RETICLE"), the level, its locked
// picture (a camo's swatch with a padlock, frame "frame" of an animated one; a reticle's look with a padlock:
// "rfac_retlock_<style>.tga"; "" if the pictures aren't there), and the picture's frames (0: still) and each frame's
// milliseconds. Nothing once everything's unlocked.
int __cdecl LuaNextUnlock(lua_State* L) {
    using namespace anarchy::camos;
    const int level = LuaInt(L, 1), frame = LuaInt(L, 2);
    int best = 0, camo = -1, reticle = -1;
    for (int i = 0; i < anarchy::kCamoCount; ++i) {
        const int at = anarchy::kCamos[i].level;
        if (at > level && (!best || at < best)) best = at, camo = i, reticle = -1;
    }
    for (int i = 0; i < kReticleCount; ++i) {
        const int at = kReticles[i].level;
        if (at > level && (!best || at < best)) best = at, camo = -1, reticle = i;
    }
    if (!best) return 0;
    std::string name, picture;
    int frames = 0, frameMs = 0;
    if (camo >= 0) {
        name = std::string(anarchy::kCamos[camo].label) + " CAMO";
        picture = Swatch(camo, frame, true);
        frames = anarchy::kCamos[camo].frames, frameMs = anarchy::kCamos[camo].frameMs;
    } else {
        name = std::string(kReticles[reticle].label) + " RETICLE";
        if (ReticlesLoaded()) {
            picture = kReticles[reticle].preview;  // ("rfac_retprev_<style>.tga" -> "rfac_retlock_<style>.tga")
            const size_t at = picture.find("retprev_");
            if (at != std::string::npos) picture.replace(at, 8, "retlock_");
        }
    }
    for (char& c : name) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    rfa::game::lua_pushstring(L, name.c_str());
    rfa::game::lua_pushnumber(L, best);
    rfa::game::lua_pushstring(L, picture.c_str());
    rfa::game::lua_pushnumber(L, frames);
    rfa::game::lua_pushnumber(L, frameMs);
    return 5;
}
// rfa_unlock_popup() -> the next unlock popup's line and the words under it, or nothing (the HUD asks every moment).
// rfa_unlock_test(): a test popup queued (the pause menu's TEST UNLOCK POPUP), shown once the HUD is back.
// (the test: one of the real unlocks still locked, at random, a level camo or a reticle, given for real: a camo's key
// added to [Anarchy] Camos, as a bought one's, a reticle's label to [Anarchy] Reticles; its popup queued. RESET
// PROGRESS clears both.)
int __cdecl LuaUnlockTest(lua_State* L) {
    using namespace anarchy::camos;
    struct Pick { bool camo; int i; };
    std::vector<Pick> locked;
    for (int i = 0; i < anarchy::kCamoCount; ++i)
        if (anarchy::kCamos[i].level > 0 && !anarchy::CamoOwned(-1, i)) locked.push_back({true, i});
    for (int i = 0; i < kReticleCount; ++i)
        if (kReticles[i].level > 0 && !ReticleUnlocked(i)) locked.push_back({false, i});
    std::string name, words = "AVAILABLE IN CUSTOMIZATION", picture;
    if (locked.empty()) {
        name = "EVERYTHING", words = "NOTHING LEFT TO UNLOCK";
    } else {
        const Pick pick = locked[(GetTickCount() / 13) % locked.size()];
        const wchar_t* const key = pick.camo ? L"Camos" : L"Reticles";
        std::string list = anarchy::IniString(key);
        const std::string entry = pick.camo ? anarchy::kCamos[pick.i].key : kReticles[pick.i].label;
        list += (list.empty() ? "" : ",") + entry;
        WritePrivateProfileStringW(L"Anarchy", key, anarchy::Wide(list).c_str(), rfa::IniPath().c_str());
        if (pick.camo) anarchy::OwnedCamosChanged();
        else g_reticleLevelAt = 0;
        name = pick.camo ? CamoUnlockName(pick.i) : std::string(kReticles[pick.i].label) + " RETICLE";
        picture = UnlockPicture(pick.camo, pick.i);
    }
    AcquireSRWLockExclusive(&g_popupLock);
    g_popups.emplace_back(name + " UNLOCKED", words, picture);
    ReleaseSRWLockExclusive(&g_popupLock);
    if (locked.empty()) rfa::Log("Anarchy: the test unlock: everything's unlocked already");
    else rfa::Log("Anarchy: the test unlock gave %s (%d still locked before it; picture %s)", name.c_str(), static_cast<int>(locked.size()), picture.empty() ? "none" : picture.c_str());
    return 0;
}
int __cdecl LuaPickupPrompt(lua_State* L) {
    int pct = 0;
    const char* title = anarchy::PickupPromptTitle(&pct);
    if (!title) return 0;
    rfa::game::lua_pushstring(L, title);
    rfa::game::lua_pushnumber(L, pct);
    return 2;
}
// rfa_match_unlocks() -> how many things the levels reached this match unlocked, then each one's name ("CIRCUIT CAMO").
int __cdecl LuaMatchUnlocks(lua_State* L) {
    using namespace anarchy::camos;
    AcquireSRWLockExclusive(&g_popupLock);
    const std::vector<std::string> unlocks = g_matchUnlocks;
    ReleaseSRWLockExclusive(&g_popupLock);
    const int n = static_cast<int>(std::min<size_t>(unlocks.size(), 8));
    rfa::game::lua_pushnumber(L, n);
    for (int i = 0; i < n; ++i) rfa::game::lua_pushstring(L, unlocks[i].c_str());
    return 1 + n;
}
int __cdecl LuaUnlockPopup(lua_State* L) {
    AcquireSRWLockExclusive(&anarchy::camos::g_popupLock);
    const bool any = !anarchy::camos::g_popups.empty();
    anarchy::camos::Popup popup;
    if (any) popup = anarchy::camos::g_popups.front(), anarchy::camos::g_popups.pop_front();
    ReleaseSRWLockExclusive(&anarchy::camos::g_popupLock);
    if (!any) return 0;
    rfa::game::lua_pushstring(L, popup.first.c_str());
    rfa::game::lua_pushstring(L, popup.second.c_str());
    rfa::game::lua_pushstring(L, popup.image.c_str());  // (the picture for the icon: "" the popup's own)
    return 3;
}
int __cdecl LuaReticleChoices(lua_State* L) {
    using namespace anarchy::camos;
    rfa::game::lua_pushnumber(L, kReticleCount);
    for (int i = 0; i < kReticleCount; ++i) {
        std::string label = kReticles[i].label;
        if (!ReticleUnlocked(i)) label += " (LEVEL " + std::to_string(kReticles[i].level) + ")";
        rfa::game::lua_pushstring(L, label.c_str());
    }
    rfa::game::lua_pushnumber(L, kReticleColourCount);
    for (int i = 0; i < kReticleColourCount; ++i) rfa::game::lua_pushstring(L, kReticleColours[i].label);
    return 2 + kReticleCount + kReticleColourCount;
}
int __cdecl LuaAnarchyCamoView(lua_State* L) {
    rfa::game::lua_pushstring(L, anarchy::camos::View(LuaInt(L, 1) - 1, LuaInt(L, 2) - 1, LuaInt(L, 3)).c_str());
    rfa::game::lua_pushnumber(L, anarchy::camos::kViewFrames);
    return 2;
}
// rfa_anarchy_camo_screen(true): the lobby's CAMOS is opening the map select's screen as the CAMOS screen;
// rfa_anarchy_camo_screen() -> whether it is (asked once, as that screen opens: then false again). (The menus'
// documents don't share their Lua globals, so the lobby tells the screen through the loader.)
bool g_camoScreen = false;
// rfa_reticle_screen(true): CUSTOMIZATION's RETICLES is opening the map select's screen as the RETICLES screen;
// rfa_reticle_screen() -> whether it is (asked once, as that screen opens: then false again).
bool g_reticleScreen = false;
int __cdecl LuaReticleScreen(lua_State* L) {
    if (rfa::game::lua_gettop(L) >= 1) {
        g_reticleScreen = rfa::game::lua_toboolean(L, 1) != 0;
        return 0;
    }
    rfa::game::lua_pushboolean(L, g_reticleScreen);
    g_reticleScreen = false;
    return 1;
}
// rfa_reticle_style(i) -> style i's (1-based) name, the Anarchy level it unlocks at (0: always), whether it's unlocked,
// its preview picture ("" if the pictures aren't there; 256 x 128, the HUD's look at twice the size, white) and the
// count of styles. rfa_reticle_colour(i) -> colour i's name, r, g, b and the count of colours.
int __cdecl LuaReticleStyle(lua_State* L) {
    using namespace anarchy::camos;
    const int i = std::max(0, std::min(kReticleCount - 1, LuaInt(L, 1) - 1));
    rfa::game::lua_pushstring(L, kReticles[i].label);
    rfa::game::lua_pushnumber(L, kReticles[i].level);
    rfa::game::lua_pushboolean(L, ReticleUnlocked(i));
    rfa::game::lua_pushstring(L, ReticlesLoaded() ? kReticles[i].preview : "");
    rfa::game::lua_pushnumber(L, kReticleCount);
    return 5;
}
int __cdecl LuaReticleColour(lua_State* L) {
    using namespace anarchy::camos;
    const int i = std::max(0, std::min(kReticleColourCount - 1, LuaInt(L, 1) - 1));
    rfa::game::lua_pushstring(L, kReticleColours[i].label);
    rfa::game::lua_pushnumber(L, kReticleColours[i].r);
    rfa::game::lua_pushnumber(L, kReticleColours[i].g);
    rfa::game::lua_pushnumber(L, kReticleColours[i].b);
    rfa::game::lua_pushnumber(L, kReticleColourCount);
    return 5;
}
int __cdecl LuaAnarchyCamoScreen(lua_State* L) {
    if (rfa::game::lua_gettop(L) >= 1) {
        g_camoScreen = rfa::game::lua_toboolean(L, 1) != 0;
        return 0;
    }
    rfa::game::lua_pushboolean(L, g_camoScreen);
    g_camoScreen = false;
    return 1;
}
// rfa_anarchy_camo_unlocked(w, i): the CAMOS screen has bought camo i for weapon w and opens the game's NEW WEAPON
// popup to show it; rfa_anarchy_camo_unlocked() -> w, i (asked once, as the popup opens; 0, 0 when it's the game's).
int g_unlockedWeapon = 0, g_unlockedCamo = 0;
int __cdecl LuaAnarchyCamoUnlocked(lua_State* L) {
    if (rfa::game::lua_gettop(L) >= 2) {
        g_unlockedWeapon = LuaInt(L, 1), g_unlockedCamo = LuaInt(L, 2);
        return 0;
    }
    rfa::game::lua_pushnumber(L, g_unlockedWeapon);
    rfa::game::lua_pushnumber(L, g_unlockedCamo);
    g_unlockedWeapon = g_unlockedCamo = 0;
    return 2;
}
int __cdecl LuaAnarchyCamoBuyFor(lua_State* L) {
    const int weapon = LuaInt(L, 1) - 1;
    const int camo = LuaInt(L, 2) - 1;
    rfa::game::lua_pushstring(L, weapon >= 0 && weapon < anarchy::kCamoWeaponCount ? BuyCamo(weapon, camo) : "short");
    return 1;
}
int __cdecl LuaAnarchyCamoEquipFor(lua_State* L) {
    const int weapon = LuaInt(L, 1) - 1;
    const int camo = LuaInt(L, 2) - 1;
    const bool ok = weapon >= 0 && weapon < anarchy::kCamoWeaponCount && (camo < 0 || anarchy::CamoOwned(weapon, camo));
    if (ok) anarchy::EquipCamo(weapon, camo >= 0 && camo < anarchy::kCamoCount ? camo : -1);
    rfa::game::lua_pushboolean(L, ok);
    return 1;
}

// The calls of before camos were per weapon: rfa_anarchy_camo(i) -> camo i's name, price, owned (for every weapon),
// equipped (on every weapon), the count, false; rfa_anarchy_camo_buy(i) buys it for every weapon;
// rfa_anarchy_camo_equip(i) equips it on every weapon.
int __cdecl LuaAnarchyCamo(lua_State* L) {
    const int camo = LuaInt(L, 1) - 1;
    const bool valid = camo >= 0 && camo < anarchy::kCamoCount;
    bool everywhere = true;
    for (int w = 0; w < anarchy::kCamoWeaponCount; ++w)
        if (anarchy::CamoEquipped(w) != (valid ? camo : -1)) everywhere = false;
    rfa::game::lua_pushstring(L, valid ? anarchy::kCamos[camo].label : "NONE");
    rfa::game::lua_pushnumber(L, valid ? anarchy::kCamos[camo].price * (anarchy::kCamoWeaponCount / 4) : 0);
    rfa::game::lua_pushboolean(L, !valid || anarchy::CamoOwned(-1, camo));
    rfa::game::lua_pushboolean(L, everywhere);
    rfa::game::lua_pushnumber(L, anarchy::kCamoCount);
    rfa::game::lua_pushboolean(L, false);
    return 6;
}
int __cdecl LuaAnarchyCamoBuy(lua_State* L) {
    rfa::game::lua_pushstring(L, BuyCamo(-1, LuaInt(L, 1) - 1));
    return 1;
}
int __cdecl LuaAnarchyCamoEquip(lua_State* L) {
    const int camo = LuaInt(L, 1) - 1;
    bool ok = camo < 0 || camo >= anarchy::kCamoCount;
    for (int w = 0; !ok && w < anarchy::kCamoWeaponCount; ++w) ok = anarchy::CamoOwned(w, camo);
    if (ok)
        for (int w = 0; w < anarchy::kCamoWeaponCount; ++w)
            if (camo < 0 || camo >= anarchy::kCamoCount || anarchy::CamoOwned(w, camo)) anarchy::EquipCamo(w, camo);
    rfa::game::lua_pushboolean(L, ok);
    return 1;
}

// rfa_anarchy_kill_xp() -> the XP the latest kill(s) gave and how long ago (ms); 0, -1 when there's been none.
int __cdecl LuaAnarchyKillXp(lua_State* L) {
    const bool any = anarchy::g_on && anarchy::g_killXpAt;
    rfa::game::lua_pushnumber(L, any ? anarchy::g_killXp : 0);
    rfa::game::lua_pushnumber(L, any ? static_cast<double>(GetTickCount() - anarchy::g_killXpAt) : -1);
    return 2;
}
int __cdecl LuaAnarchyXpLevel(lua_State* L) {
    const int xp = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) : 0;
    int into = 0, need = 0;
    const int level = anarchy::LevelOf(xp, &into, &need);
    rfa::game::lua_pushnumber(L, level);
    rfa::game::lua_pushnumber(L, into);
    rfa::game::lua_pushnumber(L, need);
    return 3;
}

// rfa_anarchy_is_me(name) -> whether a lobby slot's name is the player's: his name in the game (the last match's,
// kept as [Anarchy] Name), his Steam name, or, offline, any player's (offline there's only him).
int __cdecl LuaAnarchyIsMe(lua_State* L) {
    const char* const given = rfa::game::lua_gettop(L) >= 1 ? rfa::game::lua_tolstring(L, 1, nullptr) : nullptr;
    const std::wstring key = given ? anarchy::NameKey(anarchy::Wide(given)) : std::wstring();
    bool me = false;
    if (anarchy::g_on && !key.empty()) {
        wchar_t saved[64] = {};
        GetPrivateProfileStringW(L"Anarchy", L"Name", L"", saved, 64, rfa::IniPath().c_str());
        const std::wstring names[] = {saved, anarchy::Wide(anarchy::HostName()), anarchy::PlayerName(anarchy::Player())};
        for (const std::wstring& name : names) {
            const std::wstring other = anarchy::NameKey(name);
            if (!other.empty() && (other == key || (key.size() > other.size() && key.compare(key.size() - other.size(), other.size(), other) == 0)))
                me = true;
        }
        if (!anarchy::Online()) me = true;
    }
    rfa::game::lua_pushboolean(L, me);
    return 1;
}

// rfa_anarchy_pickup() -> the latest pickup message (ammo, weapons and the like: Anarchy's kill feed has only kills)
// and how long ago it came (ms); "", -1 when there's none.
int __cdecl LuaAnarchyPickup(lua_State* L) {
    const bool any = anarchy::g_on && !anarchy::g_pickup.empty() && anarchy::g_pickupAt;
    rfa::game::lua_pushstring(L, any ? Utf8(anarchy::g_pickup.c_str()).c_str() : "");
    rfa::game::lua_pushnumber(L, any ? static_cast<double>(GetTickCount() - anarchy::g_pickupAt) : -1);
    return 2;
}

// rfa_anarchy_compass() -> whether the HUD's compass shows in Anarchy (MATCH OPTIONS; online, the host's).
int __cdecl LuaAnarchyCompass(lua_State* L) {
    rfa::game::lua_pushboolean(L, !anarchy::g_on || anarchy::g_compass);
    return 1;
}

// rfa_anarchy_respawn() -> seconds until the player respawns (-1 when not waiting), and who killed him last.
int __cdecl LuaAnarchyRespawn(lua_State* L) {
    rfa::game::lua_pushnumber(L, anarchy::g_on ? anarchy::RespawnSecondsLeft() : -1);
    rfa::game::lua_pushstring(L, Utf8(anarchy::g_lastKiller.c_str()).c_str());
    return 2;
}

// rfa_anarchy_scoreboard() -> true while the results screen is up as the match's scoreboard (Tab / Back held), the
// player's suicides, and the first row it shows (scrolled with up / down).
int __cdecl LuaAnarchyScoreboard(lua_State* L) {
    rfa::game::lua_pushboolean(L, anarchy::g_on && anarchy::g_board);
    rfa::game::lua_pushnumber(L, anarchy::g_suicides);
    rfa::game::lua_pushnumber(L, anarchy::g_boardScroll);
    return 3;
}

// rfa_anarchy_hud() -> playing (a match on), kills, kill limit, seconds left (-1 none), deaths, the bots' kills, over,
// the time limit in minutes (0 none)
int __cdecl LuaAnarchyHud(lua_State* L) {
    const bool playing = anarchy::g_on && anarchy::g_active;
    rfa::game::lua_pushboolean(L, playing);
    rfa::game::lua_pushnumber(L, anarchy::g_kills);
    rfa::game::lua_pushnumber(L, anarchy::ScoreLimit());
    rfa::game::lua_pushnumber(L, playing ? anarchy::SecondsLeft() : -1);
    rfa::game::lua_pushnumber(L, anarchy::g_deaths);
    rfa::game::lua_pushnumber(L, anarchy::g_botKills);
    rfa::game::lua_pushboolean(L, anarchy::g_ended);
    rfa::game::lua_pushnumber(L, anarchy::g_minutes);
    return 8;
}


// rfa_lobbies_refresh(): asks Steam for the open Anarchy lobbies (the list fills in a moment later).
int __cdecl LuaLobbiesRefresh(lua_State* L) {
    anarchy::RefreshLobbies();
    return 0;
}

// rfa_lobby(i) -> whether lobby i (1-based) of the list is there, and its label (the host's name, players/limit).
int __cdecl LuaLobby(lua_State* L) {
    const int i = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1 : -1;
    DWORD low = 0, high = 0;
    if (i < 0 || i >= 50 || !anarchy::LobbyAt(i, low, high)) {
        rfa::game::lua_pushboolean(L, false);
        rfa::game::lua_pushstring(L, "");
        return 2;
    }
    rfa::game::lua_pushboolean(L, true);
    rfa::game::lua_pushstring(L, anarchy::LobbyLabel(low, high).c_str());
    return 2;
}

// rfa_lobby_join(i) -> true if lobby i (1-based) of the list is being joined (as an accepted invite is).
int __cdecl LuaLobbyJoin(lua_State* L) {
    const int i = rfa::game::lua_gettop(L) >= 1 ? static_cast<int>(rfa::game::lua_tonumber(L, 1)) - 1 : -1;
    rfa::game::lua_pushboolean(L, anarchy::JoinListedLobby(i));
    return 1;
}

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
    InstallMissionPoolSize();
    InstallMoreMissions();
    InstallInfestationLevels();
    InstallInfestationWaves();
    InstallInfestationSpecials();
    infestation_extermination::Install();
    infestation_enemies::Install();
    anarchy::Install();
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

// Lua: rfa_anarchy_build_ruin_maps() -> true if the editor was started to make Anarchy's Ruin maps (--anarchy-ruin-maps:
// each Ruin map an Infestation level of its own, anarchy_<map>, with respawn points spread over it)
int __cdecl LuaAnarchyBuildRuinMaps(lua_State* L) {
    const bool started = StartEditor(L"--anarchy-ruin-maps", true, nullptr);
    rfa::Log(started ? "Anarchy: the editor started to make the Ruin maps" : "Anarchy: the editor couldn't be started to make the Ruin maps");
    rfa::game::lua_pushboolean(L, started);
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
    lua_register(L, "rfa_anarchy_build_ruin_maps", LuaAnarchyBuildRuinMaps);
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
    lua_register(L, "rfa_anarchy", LuaAnarchy);
    lua_register(L, "rfa_anarchy_settings", LuaAnarchySettings);
    lua_register(L, "rfa_anarchy_hud", LuaAnarchyHud);
    lua_register(L, "rfa_anarchy_bot", LuaAnarchyBot);
    lua_register(L, "rfa_anarchy_scoreboard", LuaAnarchyScoreboard);
    lua_register(L, "rfa_anarchy_respawn", LuaAnarchyRespawn);
    lua_register(L, "rfa_anarchy_compass", LuaAnarchyCompass);
    lua_register(L, "rfa_anarchy_player_name", LuaAnarchyPlayerName);
    lua_register(L, "rfa_anarchy_pickup", LuaAnarchyPickup);
    lua_register(L, "rfa_anarchy_sync", LuaAnarchySync);
    lua_register(L, "rfa_anarchy_player_kills", LuaAnarchyPlayerKills);
    lua_register(L, "rfa_anarchy_last_match", LuaAnarchyLastMatch);
    lua_register(L, "rfa_anarchy_progress", LuaAnarchyProgress);
    lua_register(L, "rfa_anarchy_xp_level", LuaAnarchyXpLevel);
    lua_register(L, "rfa_anarchy_match_xp", LuaAnarchyMatchXp);
    lua_register(L, "rfa_anarchy_level_camo", LuaAnarchyLevelCamo);
    lua_register(L, "rfa_anarchy_career", LuaAnarchyCareer);
    lua_register(L, "rfa_anarchy_player_stats", LuaAnarchyPlayerStats);
    lua_register(L, "rfa_anarchy_xp_screen", LuaAnarchyXpScreen);
    lua_register(L, "rfa_anarchy_vote_ballot", LuaAnarchyVoteBallot);
    lua_register(L, "rfa_anarchy_vote", LuaAnarchyVote);
    lua_register(L, "rfa_anarchy_veto", LuaAnarchyVeto);
    lua_register(L, "rfa_anarchy_vote_state", LuaAnarchyVoteState);
    lua_register(L, "rfa_anarchy_level_reward", LuaAnarchyLevelReward);
    lua_register(L, "rfa_anarchy_kill_xp", LuaAnarchyKillXp);
    lua_register(L, "rfa_anarchy_bot_level", LuaAnarchyBotLevel);
    lua_register(L, "rfa_anarchy_camo", LuaAnarchyCamo);
    lua_register(L, "rfa_anarchy_camo_buy", LuaAnarchyCamoBuy);
    lua_register(L, "rfa_anarchy_camo_equip", LuaAnarchyCamoEquip);
    lua_register(L, "rfa_anarchy_camo_weapon", LuaAnarchyCamoWeapon);
    lua_register(L, "rfa_anarchy_camo_info", LuaAnarchyCamoInfo);
    lua_register(L, "rfa_anarchy_camo_buy_for", LuaAnarchyCamoBuyFor);
    lua_register(L, "rfa_anarchy_camo_equip_for", LuaAnarchyCamoEquipFor);
    lua_register(L, "rfa_anarchy_camo_view", LuaAnarchyCamoView);
    lua_register(L, "rfa_anarchy_camo_swatch", LuaAnarchyCamoSwatch);
    lua_register(L, "rfa_anarchy_map_card", LuaAnarchyMapCard);
    lua_register(L, "rfa_reticle", LuaReticle);
    lua_register(L, "rfa_anarchy_logos", LuaAnarchyLogos);
    lua_register(L, "rfa_reticle_choices", LuaReticleChoices);
    lua_register(L, "rfa_reticle_screen", LuaReticleScreen);
    lua_register(L, "rfa_unlock_popup", LuaUnlockPopup);
    lua_register(L, "rfa_unlock_test", LuaUnlockTest);
    lua_register(L, "rfa_anarchy_team", LuaAnarchyTeam);
    lua_register(L, "rfa_anarchy_lobby_order", LuaAnarchyLobbyOrder);
    lua_register(L, "rfa_anarchy_team_pick", LuaAnarchyTeamPick);
    lua_register(L, "rfa_anarchy_points", LuaAnarchyPoints);
    lua_register(L, "rfa_anarchy_flags", LuaAnarchyFlags);
    lua_register(L, "rfa_anarchy_lobby_team", LuaAnarchyLobbyTeam);
    lua_register(L, "rfa_anarchy_lobby_bot_team", LuaAnarchyLobbyBotTeam);
    lua_register(L, "rfa_next_unlock", LuaNextUnlock);
    lua_register(L, "rfa_match_unlocks", LuaMatchUnlocks);
    lua_register(L, "rfa_pickup_prompt", LuaPickupPrompt);
    lua_register(L, "rfa_anarchy_reset_progress", LuaAnarchyResetProgress);
    lua_register(L, "rfa_reticle_style", LuaReticleStyle);
    lua_register(L, "rfa_reticle_colour", LuaReticleColour);
    lua_register(L, "rfa_anarchy_camo_screen", LuaAnarchyCamoScreen);
    lua_register(L, "rfa_anarchy_camo_unlocked", LuaAnarchyCamoUnlocked);
    lua_register(L, "rfa_anarchy_is_me", LuaAnarchyIsMe);
    lua_register(L, "rfa_lobbies_refresh", LuaLobbiesRefresh);
    lua_register(L, "rfa_lobby", LuaLobby);
    lua_register(L, "rfa_lobby_join", LuaLobbyJoin);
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
