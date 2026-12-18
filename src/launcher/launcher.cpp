// RFAModLauncher: starts Red Faction: Armageddon with the mod loader injected.
//
// It opens a window in the look of the game's own launcher (launcher_window.h): PLAY, PLAY WITHOUT MODS,
// DIRECTX 9, CUSTOM LEVELS, MODS, the editor and the Guerrilla builder, SETTINGS. With Steam's launch options
// "<launcher> %command%" it takes the game launcher's place. -play starts the game with the mods straight away,
// without the window.
//
// Nothing in the game folder is modified. The game is started suspended and parked at its
// entry point while rfa_loader.dll is loaded into it, then released. All patches live in memory.
//
// The game folder is GameDir from rfa_mods.ini, or the launcher's own folder when the mod files
// were copied into the game folder, or (with Steam launch options "<launcher> %command%") the
// folder of the exe Steam passes on the command line.
//
// Before anything reads them, it adds the settings a newer RFA-Mod brings to your rfa_mods.ini and
// console.ini, from the templates in defaults\ (see settings_update.h).
//
// With LargeAddressAware=1 it starts the game from a copy of its exe in large_address\ with the
// "large address aware" mark set, so the 32-bit game gets 4 GB of memory to work in instead of 2
// (see LargeAddressCopy).
//
// If there's a Guerrilla world here built by an older (or newer) world builder than this RFA-Mod
// needs, it says so and asks before starting the game (see CheckGuerrillaWorld).
#define RFA_MOD_NAME "launcher"
#include "rfa_mod.h"
#include "rfa_game.h"
#include "settings_update.h"
#include <winternl.h>
#include <shellapi.h>
#include <vector>

static_assert(sizeof(void*) == 4, "Build the launcher as 32-bit: the game is a 32-bit process.");

namespace {

constexpr wchar_t kSteamAppId[] = L"55110";
constexpr wchar_t kDefaultExe[] = L"RedFactionArmageddon_DX11.exe";
// rf4_launcher.exe always passes this. Without it the engine expects loose dev files instead of
// the shipped .vpp_pc archives and the first frames fail with DXGI_ERROR_DEVICE_REMOVED.
constexpr wchar_t kDefaultArgs[] = L"-packfiles";

bool FileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ParentDir(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

std::wstring QuoteArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"') out += L'\\';
        out += c;
    }
    if (!arg.empty() && arg.back() == L'\\') out += L'\\';
    return out + L"\"";
}

std::wstring ErrorText(DWORD code) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::wstring text = L"error " + std::to_wstring(code) + (msg ? L": " + std::wstring(msg) : L"");
    LocalFree(msg);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r')) text.pop_back();
    return text;
}

// The Guerrilla world's format this RFA-Mod's mods need: the world builder's GuerrillaWorld.Format
// (raised whenever a world built before won't work with the mods any more), which it writes into
// mods\guerrilla_world\world.txt ("RFA-Mod Guerrilla world, format N") once a world is built.
constexpr int kGuerrillaWorldFormat = 10;

// When a Guerrilla world is here (overrides\build\pc\cache\rfg_l0.vpp_pc) but its stamp is missing
// (built before worlds were stamped) or names another format, says what to do and asks whether to
// start the game anyway. False: don't start it.
bool CheckGuerrillaWorld() {
    const std::wstring root = rfa::RootDir();
    if (!FileExists(root + L"\\overrides\\build\\pc\\cache\\rfg_l0.vpp_pc")) return true;  // no world built here
    int format = 0;
    FILE* file = nullptr;
    if (_wfopen_s(&file, (root + L"\\mods\\guerrilla_world\\world.txt").c_str(), L"r") == 0 && file) {
        char line[128] = "";
        if (fgets(line, sizeof(line), file)) sscanf_s(line, "RFA-Mod Guerrilla world, format %d", &format);
        fclose(file);
    }
    if (format == kGuerrillaWorldFormat) return true;
    const bool newer = format > kGuerrillaWorldFormat;
    if (format == 0)
        rfa::Log("Guerrilla world: built by an older RFA-Mod (no world.txt); this one needs format %d", kGuerrillaWorldFormat);
    else
        rfa::Log("Guerrilla world: format %d, but this RFA-Mod needs format %d", format, kGuerrillaWorldFormat);
    const std::wstring message =
        std::wstring(L"Your Guerrilla world was built by ") + (newer ? L"a newer" : L"an older") +
        L" version of RFA-Mod, so it won't look right with this one: the ground can show as a grid, and parts "
        L"of the world can be missing or out of place.\n\n"
        L"Build it again with this version's builder, editor\\GuerrillaBuilder.exe (a minute or more): "
        L"choose No and it opens, with what to build ticked.\n\n"
        L"Start the game anyway?";
    const int answer = MessageBoxW(nullptr, message.c_str(), L"RFA Mod Launcher", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2);
    if (answer != IDYES) {
        rfa::Log("Guerrilla world: not starting the game (you chose to build the world again first)");
        const std::wstring builder = root + L"\\editor\\GuerrillaBuilder.exe";
        if (FileExists(builder))
            ShellExecuteW(nullptr, L"open", builder.c_str(), nullptr, (root + L"\\editor").c_str(), SW_SHOWNORMAL);
        return false;
    }
    rfa::Log("Guerrilla world: starting the game anyway");
    return true;
}

std::wstring TrimSlashes(std::wstring dir) {
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    return dir;
}

// Windows gives a 32-bit program 4 GB of memory to work in (on 64-bit Windows) only if its exe is
// marked "large address aware" (IMAGE_FILE_LARGE_ADDRESS_AWARE in its file header), and reads the
// mark only as the process starts; the game's exe hasn't it. So the game is started from a copy of
// its exe with that one mark set, kept in large_address\ in the mod folder, the game folder left as
// it is. The copy carries the installed exe's last-write time, so it is made again whenever the
// game updates. The game runs in the game folder as before (the loader tells it the installed exe's
// path; see the loader). Returns the exe to start: the copy, or the installed one if it already
// has the mark; empty on failure, with `err` set.
std::wstring LargeAddressCopy(const std::wstring& exe, const std::wstring& exeName, std::wstring& err) {
    WIN32_FILE_ATTRIBUTE_DATA installed;
    if (!GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &installed)) {
        err = L"could not read " + exe + L", " + ErrorText(GetLastError());
        return L"";
    }
    // Reads the file header's characteristics (or writes them, with `set`).
    auto characteristics = [](const std::wstring& path, WORD& value, bool set) {
        HANDLE file = CreateFileW(path.c_str(), set ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        IMAGE_DOS_HEADER dos{};
        DWORD done = 0;
        bool ok = ReadFile(file, &dos, sizeof(dos), &done, nullptr) && done == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE;
        // The characteristics: after the "PE\0\0" signature, the file header's last word.
        const LONG at = dos.e_lfanew + sizeof(DWORD) + offsetof(IMAGE_FILE_HEADER, Characteristics);
        ok = ok && SetFilePointer(file, at, nullptr, FILE_BEGIN) == static_cast<DWORD>(at);
        if (ok && set) ok = WriteFile(file, &value, sizeof(value), &done, nullptr) && done == sizeof(value);
        else if (ok) ok = ReadFile(file, &value, sizeof(value), &done, nullptr) && done == sizeof(value);
        CloseHandle(file);
        return ok;
    };
    WORD flags = 0;
    if (!characteristics(exe, flags, false)) {
        err = L"could not read the file header of " + exe;
        return L"";
    }
    if (flags & IMAGE_FILE_LARGE_ADDRESS_AWARE) {
        rfa::Log("Large address aware: the game's own program already is");
        return exe;
    }

    const std::wstring folder = rfa::RootDir() + L"\\large_address";
    const std::wstring copy = folder + L"\\" + exeName;
    WIN32_FILE_ATTRIBUTE_DATA kept;
    WORD keptFlags = 0;
    if (GetFileAttributesExW(copy.c_str(), GetFileExInfoStandard, &kept) && kept.nFileSizeLow == installed.nFileSizeLow &&
        kept.nFileSizeHigh == installed.nFileSizeHigh && CompareFileTime(&kept.ftLastWriteTime, &installed.ftLastWriteTime) == 0 &&
        characteristics(copy, keptFlags, false) && (keptFlags & IMAGE_FILE_LARGE_ADDRESS_AWARE)) {
        rfa::Log("Large address aware: starting the game from %ls", copy.c_str());
        return copy;
    }
    CreateDirectoryW(folder.c_str(), nullptr);
    if (!CopyFileW(exe.c_str(), copy.c_str(), FALSE)) {
        err = L"could not copy " + exe + L" to " + copy + L", " + ErrorText(GetLastError());
        return L"";
    }
    WORD marked = flags | IMAGE_FILE_LARGE_ADDRESS_AWARE;
    if (!characteristics(copy, marked, true)) {
        err = L"could not mark " + copy + L" large address aware";
        return L"";
    }
    // (The header's checksum is left as it was: Windows checks it only for drivers and boot files.)
    HANDLE file = CreateFileW(copy.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        SetFileTime(file, nullptr, nullptr, &installed.ftLastWriteTime);
        CloseHandle(file);
    }
    rfa::Log("Large address aware: made %ls (a copy of the game's program with that mark set); starting the game from it", copy.c_str());
    return copy;
}

bool ReadMem(HANDLE proc, const void* addr, void* out, size_t size) {
    SIZE_T done = 0;
    return ReadProcessMemory(proc, addr, out, size, &done) && done == size;
}

bool WriteMem(HANDLE proc, void* addr, const void* data, size_t size) {
    SIZE_T done = 0;
    bool ok = WriteProcessMemory(proc, addr, data, size, &done) && done == size;
    FlushInstructionCache(proc, addr, size);
    return ok;
}

// Runs fn(arg) on a new thread inside the game and returns the thread's exit code.
bool RemoteCall(HANDLE proc, const void* fn, void* arg, DWORD timeoutMs, DWORD& result, std::wstring& err) {
    HANDLE thread = CreateRemoteThread(proc, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(const_cast<void*>(fn)),
                                       arg, 0, nullptr);
    if (!thread) {
        err = L"CreateRemoteThread failed, " + ErrorText(GetLastError());
        return false;
    }
    bool done = WaitForSingleObject(thread, timeoutMs) == WAIT_OBJECT_0;
    if (done) GetExitCodeThread(thread, &result);
    else err = L"timed out waiting for the mod loader inside the game";
    CloseHandle(thread);
    return done;
}

bool InjectLoader(const PROCESS_INFORMATION& pi, const std::wstring& loaderPath, std::wstring& err) {
    HANDLE proc = pi.hProcess;

    // Locate the game's entry point through its PEB.
    auto queryProcess = reinterpret_cast<decltype(&NtQueryInformationProcess)>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    PROCESS_BASIC_INFORMATION pbi{};
    PEB peb{};
    if (!queryProcess || queryProcess(proc, ProcessBasicInformation, &pbi, sizeof(pbi), nullptr) < 0 ||
        !ReadMem(proc, pbi.PebBaseAddress, &peb, sizeof(peb))) {
        err = L"could not read the game's process information";
        return false;
    }
    auto image = static_cast<BYTE*>(peb.Reserved3[1]);  // PEB::ImageBaseAddress
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS32 nt;
    if (!ReadMem(proc, image, &dos, sizeof(dos)) || !ReadMem(proc, image + dos.e_lfanew, &nt, sizeof(nt))) {
        err = L"could not read the game's executable headers";
        return false;
    }
    BYTE* entry = image + nt.OptionalHeader.AddressOfEntryPoint;
    rfa::Log("Game image at %p, entry point %p", image, entry);

    // Park the main thread at the entry point: Windows finishes loading the game's DLLs first, then
    // the thread loops there before any game code has run. This is the launcher's only machine
    // code: the two bytes of the x86 instruction "jump to yourself". The game's original two bytes
    // are put back before it is released.
    const BYTE spin[2] = {0xEB, 0xFE};
    BYTE saved[2];
    DWORD oldProtect;
    if (!ReadMem(proc, entry, saved, 2) || !VirtualProtectEx(proc, entry, 2, PAGE_EXECUTE_READWRITE, &oldProtect) ||
        !WriteMem(proc, entry, spin, 2)) {
        err = L"could not patch the entry point in memory, " + ErrorText(GetLastError());
        return false;
    }
    ResumeThread(pi.hThread);
    bool parked = false;
    for (int i = 0; i < 1500 && !parked; ++i) {
        Sleep(10);
        if (WaitForSingleObject(proc, 0) == WAIT_OBJECT_0) {
            err = L"the game exited during startup";
            return false;
        }
        SuspendThread(pi.hThread);
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(pi.hThread, &ctx) && ctx.Eip == reinterpret_cast<DWORD>(entry)) parked = true;
        else ResumeThread(pi.hThread);
    }
    if (!parked) {
        err = L"the game never reached its entry point";
        return false;
    }

    // LoadLibraryW(loader) inside the game. kernel32 sits at the same address in every
    // 32-bit process, so our own LoadLibraryW address is valid there too.
    size_t bytes = (loaderPath.size() + 1) * sizeof(wchar_t);
    void* remotePath = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remotePath || !WriteMem(proc, remotePath, loaderPath.c_str(), bytes)) {
        err = L"could not write into the game's memory";
        return false;
    }
    DWORD remoteBase = 0;
    auto loadLibrary = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    if (!RemoteCall(proc, loadLibrary, remotePath, 30000, remoteBase, err)) return false;
    VirtualFreeEx(proc, remotePath, 0, MEM_RELEASE);
    if (!remoteBase) {
        err = L"Windows refused to load " + loaderPath + L" into the game (antivirus?)";
        return false;
    }

    // Find RFALoader_Init's offset by loading the same DLL here (its DllMain does nothing).
    HMODULE local = LoadLibraryW(loaderPath.c_str());
    auto init = local ? reinterpret_cast<BYTE*>(GetProcAddress(local, "RFALoader_Init")) : nullptr;
    if (!init) {
        err = L"rfa_loader.dll is missing its RFALoader_Init export";
        return false;
    }
    const void* remoteInit = reinterpret_cast<BYTE*>(remoteBase) + (init - reinterpret_cast<BYTE*>(local));
    DWORD modCount = 0;
    if (!RemoteCall(proc, remoteInit, nullptr, 60000, modCount, err)) return false;
    rfa::Log("Mod loader ready, %lu mod(s) loaded", modCount);

    // Restore the original entry-point bytes and let the game run.
    if (!WriteMem(proc, entry, saved, 2)) {
        err = L"could not restore the entry point";
        return false;
    }
    VirtualProtectEx(proc, entry, 2, oldProtect, &oldProtect);
    ResumeThread(pi.hThread);
    return true;
}

// Where the game is and how it's started, worked out once (and again when the game folder is changed).
struct Game {
    std::wstring dir;          // the game's folder; empty if not known
    std::wstring exeName;      // RedFactionArmageddon_DX11.exe, or GameExe from the ini
    std::wstring passthrough;  // arguments for the game given to us (after Steam's game path, if any)
    std::wstring commandLineDir;
};

// The game's folder: GameDir from the ini, else our own folder (mod installed into the game folder), else the
// folder Steam passed on the command line.
void FindGameDir(Game& game) {
    game.exeName = rfa::IniString(L"Launcher", L"GameExe", kDefaultExe);
    game.dir = TrimSlashes(rfa::IniString(L"Launcher", L"GameDir"));
    if (game.dir.empty() && FileExists(rfa::RootDir() + L"\\" + game.exeName)) game.dir = rfa::RootDir();
    if (game.dir.empty()) game.dir = game.commandLineDir;
}

enum class StartMode { WithMods, WithoutMods, DirectX9 };

int Fail(HWND owner, const std::wstring& message) {
    rfa::Log("ERROR: %ls", message.c_str());
    MessageBoxW(owner, message.c_str(), L"RFA Mod Launcher", MB_ICONERROR | MB_OK);
    return 1;
}

// The mount step before the game starts with the mods (RFAL v2, docs/rfal-2.md): RfaLevels.exe mount checks the levels
// in user_maps\ and builds the custom missions pack from their missions and the player's own. What it wrote goes to
// user_maps\.mount\mount.log. Without RfaLevels.exe, or if it takes over a minute, the game starts anyway: the
// loader serves the levels without it (only their missions wait for it).
void MountLevels(const Game& game) {
    std::wstring exe;
    for (const wchar_t* at : {L"\\RfaLevels.exe", L"\\editor\\RfaLevels.exe"})
        if (exe.empty() && FileExists(rfa::RootDir() + at)) exe = rfa::RootDir() + at;
    if (exe.empty()) return;
    const std::wstring mount = rfa::RootDir() + L"\\user_maps\\.mount";
    CreateDirectoryW((rfa::RootDir() + L"\\user_maps").c_str(), nullptr);
    CreateDirectoryW(mount.c_str(), nullptr);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE log = CreateFileW((mount + L"\\mount.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{sizeof(si)};
    if (log != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = log;
        si.hStdError = log;
    }
    std::wstring line = QuoteArg(exe) + L" --root " + QuoteArg(rfa::RootDir()) + (game.dir.empty() ? L"" : L" --game " + QuoteArg(game.dir)) + L" mount";
    std::vector<wchar_t> buf(line.begin(), line.end());
    buf.push_back(L'\0');
    PROCESS_INFORMATION pi{};
    const std::wstring dir = ParentDir(exe);
    const BOOL started = CreateProcessW(exe.c_str(), buf.data(), nullptr, nullptr, log != INVALID_HANDLE_VALUE, CREATE_NO_WINDOW, nullptr,
                                        dir.c_str(), &si, &pi);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!started) {
        rfa::Log("Levels: couldn't start %ls to mount user_maps (error %lu); the game starts without it", exe.c_str(), GetLastError());
        return;
    }
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_TIMEOUT)
        rfa::Log("Levels: RfaLevels.exe mount took over a minute; the game starts without waiting (user_maps\\.mount\\mount.log)");
    else {
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        rfa::Log("Levels: user_maps mounted (RfaLevels.exe mount, code %lu: user_maps\\.mount\\mount.log says what it did)", code);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

// Starts the game: with the mod loader injected, or as the game's own launcher does (DirectX 10 & 11, or
// DirectX 9). Hides `window` (the launcher's) once the game runs and, with WaitForExit, waits for it to end, as
// Steam counts the game as running while we do. -1: it didn't start (said why), the launcher stays.
int StartGame(const Game& game, StartMode mode, HWND window) {
    if (game.dir.empty())
        return Fail(window, L"Don't know where the game is installed.\n\nChoose it in SETTINGS (GAME FOLDER), or copy the "
                            L"mod files into the game folder."), -1;
    const std::wstring exeName = mode == StartMode::DirectX9 ? L"RedFactionArmageddon.exe" : game.exeName;
    const std::wstring exe = game.dir + L"\\" + exeName;
    if (!FileExists(exe))
        return Fail(window, L"Could not find the game executable:\n" + exe + L"\n\nCheck the game folder in SETTINGS (GameDir "
                            L"and GameExe in " + rfa::IniPath() + L")."), -1;
    const bool mods = mode == StartMode::WithMods;
    const std::wstring loader = rfa::RootDir() + L"\\rfa_loader.dll";
    if (mods && !FileExists(loader)) return Fail(window, L"Missing " + loader), -1;
    if (mods && !CheckGuerrillaWorld()) return -1;
    if (mods) MountLevels(game);

    std::wstring args = mods ? rfa::IniString(L"Launcher", L"GameArgs", kDefaultArgs) : std::wstring(kDefaultArgs);
    std::wstring cmdLine = QuoteArg(exe) + (args.empty() ? L"" : L" " + args) + game.passthrough;
    rfa::Log("Starting %ls (%s)", cmdLine.c_str(), mods ? "with mods" : mode == StartMode::DirectX9 ? "DirectX 9, no mods" : "no mods");

    // Without an app id the game asks Steam to restart it, which would drop our mods.
    if (!GetEnvironmentVariableW(L"SteamAppId", nullptr, 0)) SetEnvironmentVariableW(L"SteamAppId", kSteamAppId);
    if (!GetEnvironmentVariableW(L"SteamGameId", nullptr, 0)) SetEnvironmentVariableW(L"SteamGameId", kSteamAppId);

    // The program to start: the game's own, or its large-address-aware copy. Started from the copy,
    // the game is told the installed exe's path (rfa::game::kInstalledExeVariable) and finds its DLLs
    // (steam_api.dll, binkw32.dll) in the game folder, which leads its PATH as well as being its
    // current folder. (Only with the mods: the loader is what tells the game where it really is.)
    std::wstring program = exe;
    if (mods && rfa::IniInt(L"Launcher", L"LargeAddressAware", 1)) {
        std::wstring copyErr;
        program = LargeAddressCopy(exe, exeName, copyErr);
        if (program.empty()) {
            rfa::Log("Large address aware: %ls; starting the game's own program (2 GB)", copyErr.c_str());
            program = exe;
        }
    }
    if (program != exe) {
        SetEnvironmentVariableW(rfa::game::kInstalledExeVariable, exe.c_str());
        const DWORD pathLength = GetEnvironmentVariableW(L"PATH", nullptr, 0);
        std::wstring path(pathLength, L'\0');
        if (pathLength) path.resize(GetEnvironmentVariableW(L"PATH", path.data(), pathLength));
        SetEnvironmentVariableW(L"PATH", (game.dir + (path.empty() ? L"" : L";" + path)).c_str());
    }

    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');
    if (!CreateProcessW(program.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, mods ? CREATE_SUSPENDED : 0, nullptr,
                        game.dir.c_str(), &si, &pi))
        return Fail(window, L"Could not start the game, " + ErrorText(GetLastError())), -1;

    // Hand our right to take the foreground to the game; without it the game starts behind
    // other windows and immediately runs its "alt-tabbed away" code.
    AllowSetForegroundWindow(pi.dwProcessId);

    if (mods) {
        std::wstring err;
        if (!InjectLoader(pi, loader, err)) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return Fail(window, L"Could not load mods into the game:\n" + err), -1;
        }
    }
    rfa::Log("Game running (pid %lu)", pi.dwProcessId);
    if (window) ShowWindow(window, SW_HIDE);

    DWORD exitCode = 0;
    if (rfa::IniInt(L"Launcher", L"WaitForExit", 1)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &exitCode);
        rfa::Log("Game exited with code %lu", exitCode);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
}

}  // namespace

#include "launcher_window.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // Keep the previous session's log around for comparison.
    CreateDirectoryW((rfa::RootDir() + L"\\logs").c_str(), nullptr);
    MoveFileExW(rfa::LogPath().c_str(), (rfa::RootDir() + L"\\logs\\rfa_mods.prev.log").c_str(),
                MOVEFILE_REPLACE_EXISTING);
    rfa::Log("RFA mod launcher starting from %ls", rfa::RootDir().c_str());

    // An update keeps your own settings files: give them the settings it brings, keeping your values.
    settings::Update(rfa::RootDir(), L"rfa_mods.ini");
    settings::Update(rfa::RootDir(), L"console.ini");

    // When Steam launches us via "%command%", argv[1] is the game's own launcher exe (rf4_launcher.exe): this
    // launcher's window takes its place. -play starts the game with the mods straight away, without the window
    // (as the launcher did before it had one).
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    Game game;
    bool play = false;
    int firstArg = 1;
    if (argc > 1 && EndsWithNoCase(argv[1], L".exe") && FileExists(argv[1])) {
        game.commandLineDir = ParentDir(argv[1]);
        firstArg = 2;
        rfa::Log("Started with game path %ls", argv[1]);
    }
    for (int i = firstArg; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"-play") == 0) play = true;
        else game.passthrough += L" " + QuoteArg(argv[i]);
    }
    LocalFree(argv);
    FindGameDir(game);

    if (play) {
        int code = StartGame(game, StartMode::WithMods, nullptr);
        return code < 0 ? 1 : code;
    }
    return window::Run(instance, game);
}
