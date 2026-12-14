// msimg32.dll beside the game's own launcher (rf4_launcher.exe, which Steam's Play starts): RFA-Mod in the
// game's launcher.
//
// rf4_launcher.exe imports msimg32.dll (AlphaBlend, TransparentBlt), which isn't one of Windows' KnownDLLs, so
// Windows loads it from the launcher's folder first: this one. It hands those calls on to the real msimg32.dll
// (System32, SysWOW64 for 32-bit programs) and, in rf4_launcher.exe only:
//   - catches the launcher starting the DirectX 10 & 11 game (RedFactionArmageddon_DX11.exe; its CreateProcessA)
//     and starts RFAModLauncher.exe instead, given the game's path and arguments as Steam's "%command%" does, so
//     the game starts with the mods; DirectX 9 starts as it always did (the mods are for the DirectX 11 game);
//   - adds to the launcher's window "Start with RFA-Mod" (on unless unticked; kept in
//     HKCU\Software\RFA-Mod\GameLauncher, StartWithMod), "Custom levels..." (RfaLevels.exe: what is installed,
//     uninstall, which ones the game plays) and "Install a level..." (a .rfalevel file, by RfaLevels.exe).
// Nothing of the game's is changed: Steam's verify leaves it, and taking this file away takes it all away.
// RFA-Mod is found as rfa_loader.dll finds it (the folder with rfa_mods.ini, up from here), else where the RFA
// Mod launcher last ran from (it writes HKCU\Software\RFA-Mod, Root). Without RFAModLauncher.exe there, the
// launcher is left as it is. It logs to logs\rf4hook.log there.
#define RFA_MOD_NAME "rf4hook"
#include "rfa_mod.h"
#include <commdlg.h>
#include <shellapi.h>
#include <string>

namespace {

HMODULE g_self = nullptr;
HMODULE g_real = nullptr;
HWND g_dialog = nullptr;
WNDPROC g_dialogProc = nullptr;
HHOOK g_cbt = nullptr;
HBRUSH g_black = nullptr;

constexpr int kStartWithMod = 0x7A01, kCustomLevels = 0x7A02, kInstallLevel = 0x7A03;
constexpr wchar_t kKey[] = L"Software\\RFA-Mod";
constexpr wchar_t kLauncherKey[] = L"Software\\RFA-Mod\\GameLauncher";

FARPROC Real(const char* name) {
    if (!g_real) {
        wchar_t dir[MAX_PATH] = {};
        GetSystemDirectoryW(dir, MAX_PATH);  // a 32-bit program's System32 is SysWOW64, as Windows redirects it
        g_real = LoadLibraryW((std::wstring(dir) + L"\\msimg32.dll").c_str());
    }
    return g_real ? GetProcAddress(g_real, name) : nullptr;
}

bool FileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

std::wstring RegString(const wchar_t* key, const wchar_t* name) {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return L"";
    return buf;
}

DWORD RegDword(const wchar_t* key, const wchar_t* name, DWORD def) {
    DWORD value = def, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return def;
    return value;
}

void SetRegDword(const wchar_t* key, const wchar_t* name, DWORD value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(k);
}

// RFA-Mod's folder: the one with rfa_mods.ini up from here, else where its launcher last ran from.
const std::wstring& Root() {
    static const std::wstring root = [] {
        const std::wstring& here = rfa::RootDir();
        if (FileExists(here + L"\\RFAModLauncher.exe")) return here;
        std::wstring last = RegString(kKey, L"Root");
        if (!last.empty() && FileExists(last + L"\\RFAModLauncher.exe")) return last;
        return std::wstring();
    }();
    return root;
}

void Log(const char* format, ...) {
    if (Root().empty()) return;
    CreateDirectoryW((Root() + L"\\logs").c_str(), nullptr);
    FILE* f = nullptr;
    if (_wfopen_s(&f, (Root() + L"\\logs\\rf4hook.log").c_str(), L"a") != 0 || !f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

bool StartWithMod() { return RegDword(kLauncherKey, L"StartWithMod", 1) != 0; }

std::wstring Widen(const char* s) {
    if (!s) return L"";
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_ACP, 0, s, -1, w.data(), n);
    return w;
}

// Splits a command line's first word (the program) from the rest.
void SplitCommandLine(const std::wstring& line, std::wstring& program, std::wstring& rest) {
    size_t i = 0;
    while (i < line.size() && line[i] == L' ') ++i;
    size_t end;
    if (i < line.size() && line[i] == L'"') {
        end = line.find(L'"', i + 1);
        program = line.substr(i + 1, end == std::wstring::npos ? std::wstring::npos : end - i - 1);
        end = end == std::wstring::npos ? line.size() : end + 1;
    } else {
        end = line.find(L' ', i);
        if (end == std::wstring::npos) end = line.size();
        program = line.substr(i, end - i);
    }
    rest = line.substr(end);
}

// The arguments the launcher gives the game, less -packfiles: RFAModLauncher.exe gives the game that itself.
std::wstring WithoutPackfiles(std::wstring args) {
    for (size_t at; (at = args.find(L"-packfiles")) != std::wstring::npos;) args.erase(at, 10);
    while (!args.empty() && args.back() == L' ') args.pop_back();
    while (!args.empty() && args.front() == L' ') args.erase(0, 1);
    return args;
}

using CreateProcessAFn = BOOL(WINAPI*)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                                       LPSTARTUPINFOA, LPPROCESS_INFORMATION);
CreateProcessAFn g_createProcessA = nullptr;

BOOL WINAPI HookedCreateProcessA(LPCSTR application, LPSTR commandLine, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta,
                                 BOOL inherit, DWORD flags, LPVOID environment, LPCSTR directory, LPSTARTUPINFOA si,
                                 LPPROCESS_INFORMATION pi) {
    std::wstring line = Widen(commandLine), program, rest;
    SplitCommandLine(line, program, rest);
    if (application) program = Widen(application);
    if (!EndsWithNoCase(program, L"RedFactionArmageddon_DX11.exe") || Root().empty() || !StartWithMod())
        return g_createProcessA(application, commandLine, pa, ta, inherit, flags, environment, directory, si, pi);

    // The game's full path: as given, or in the launcher's folder (its own current folder, where it starts it).
    if (program.find(L'\\') == std::wstring::npos && program.find(L'/') == std::wstring::npos) {
        std::wstring dir = directory ? Widen(directory) : L"";
        if (dir.empty()) {
            wchar_t self[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, self, MAX_PATH);
            dir = self;
            dir.resize(dir.find_last_of(L'\\'));
        }
        program = dir + L"\\" + program;
    }
    const std::wstring launcher = Root() + L"\\RFAModLauncher.exe";
    std::wstring args = WithoutPackfiles(rest);
    std::wstring newLine = L"\"" + launcher + L"\" \"" + program + L"\"" + (args.empty() ? L"" : L" " + args);
    Log("Starting the game with RFA-Mod: %ls (the launcher asked for: %s)", newLine.c_str(), commandLine ? commandLine : "");
    STARTUPINFOW siw{sizeof(siw)};
    if (si) {
        siw.dwFlags = si->dwFlags;
        siw.wShowWindow = si->wShowWindow;
    }
    PROCESS_INFORMATION local{};
    if (!pi) pi = &local;
    BOOL ok = CreateProcessW(launcher.c_str(), newLine.data(), pa, ta, FALSE, flags & ~CREATE_SUSPENDED, environment,
                             Root().c_str(), &siw, pi);
    if (!ok) {
        DWORD error = GetLastError();
        Log("Couldn't start RFAModLauncher.exe (error %lu): starting the game without mods", error);
        return g_createProcessA(application, commandLine, pa, ta, inherit, flags, environment, directory, si, pi);
    }
    AllowSetForegroundWindow(pi->dwProcessId);
    if (pi == &local) {
        CloseHandle(local.hThread);
        CloseHandle(local.hProcess);
    }
    return TRUE;
}

// Points the launcher's import of kernel32's CreateProcessA at ours.
void HookImport() {
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    FARPROC target = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateProcessA");
    for (auto imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
        if (_stricmp(reinterpret_cast<char*>(base + imp->Name), "kernel32.dll") != 0) continue;
        for (auto thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk); thunk->u1.Function; ++thunk) {
            if (reinterpret_cast<FARPROC>(thunk->u1.Function) != target) continue;
            DWORD old;
            VirtualProtect(&thunk->u1.Function, sizeof(thunk->u1.Function), PAGE_READWRITE, &old);
            g_createProcessA = reinterpret_cast<CreateProcessAFn>(thunk->u1.Function);
            thunk->u1.Function = reinterpret_cast<ULONG_PTR>(&HookedCreateProcessA);
            VirtualProtect(&thunk->u1.Function, sizeof(thunk->u1.Function), old, &old);
            Log("Hooked the game launcher's CreateProcessA");
            return;
        }
    }
    Log("The game launcher doesn't import CreateProcessA: it will start the game without mods");
}

// RfaLevels.exe: beside the RFA Mod launcher (the Runtime), or in editor\ (RFA-Mod with its editor).
std::wstring RfaLevels() {
    for (const wchar_t* at : {L"\\RfaLevels.exe", L"\\editor\\RfaLevels.exe"})
        if (FileExists(Root() + at)) return Root() + at;
    return L"";
}

void RunRfaLevels(HWND owner, const std::wstring& args) {
    std::wstring exe = RfaLevels();
    if (exe.empty()) {
        MessageBoxW(owner, (L"RfaLevels.exe isn't in " + Root() + L" or its editor folder.").c_str(), L"RFA-Mod", MB_ICONWARNING);
        return;
    }
    std::wstring dir = exe.substr(0, exe.find_last_of(L'\\'));
    ShellExecuteW(owner, L"open", exe.c_str(), args.empty() ? nullptr : args.c_str(), dir.c_str(), SW_SHOWNORMAL);
}

void InstallLevel(HWND owner) {
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Custom levels (*.rfalevel)\0*.rfalevel\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = ARRAYSIZE(file);
    ofn.lpstrTitle = L"Install a custom level";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) RunRfaLevels(owner, L"install \"" + std::wstring(file) + L"\" --pause");
}

LRESULT CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kStartWithMod:
            if (HIWORD(wp) == BN_CLICKED) {
                bool on = SendMessageW(reinterpret_cast<HWND>(lp), BM_GETCHECK, 0, 0) == BST_CHECKED;
                SetRegDword(kLauncherKey, L"StartWithMod", on ? 1 : 0);
                Log("Start with RFA-Mod: %s", on ? "on" : "off");
            }
            return 0;
        case kCustomLevels:
            if (HIWORD(wp) == BN_CLICKED) RunRfaLevels(hwnd, L"");
            return 0;
        case kInstallLevel:
            if (HIWORD(wp) == BN_CLICKED) InstallLevel(hwnd);
            return 0;
        }
        break;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        if (id == kStartWithMod) {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, RGB(220, 230, 240));
            SetBkColor(dc, RGB(0, 0, 0));
            return reinterpret_cast<LRESULT>(g_black);
        }
        break;
    }
    case WM_NCDESTROY:
        g_dialog = nullptr;
        break;
    }
    return CallWindowProcW(g_dialogProc, hwnd, msg, wp, lp);
}

BOOL CALLBACK ClipSiblings(HWND child, LPARAM) {
    SetWindowLongW(child, GWL_STYLE, GetWindowLongW(child, GWL_STYLE) | WS_CLIPSIBLINGS);
    return TRUE;
}

// Our controls, at the top left of the launcher's window (black there in its picture, clear of its buttons).
void Decorate(HWND dialog) {
    g_dialog = dialog;
    if (!g_black) g_black = CreateSolidBrush(RGB(0, 0, 0));
    EnumChildWindows(dialog, ClipSiblings, 0);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(dialog, WM_GETFONT, 0, 0));
    HINSTANCE instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(dialog, GWLP_HINSTANCE));
    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | style, x, y, w, h, dialog,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        if (c && font) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (c) SetWindowPos(c, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        return c;
    };
    HWND check = make(L"BUTTON", L"Start with RFA-Mod (DirectX 10 && 11)", BS_AUTOCHECKBOX, 14, 12, 250, 20, kStartWithMod);
    if (check) SendMessageW(check, BM_SETCHECK, StartWithMod() ? BST_CHECKED : BST_UNCHECKED, 0);
    if (!RfaLevels().empty()) {
        make(L"BUTTON", L"Custom levels...", BS_PUSHBUTTON, 14, 38, 120, 24, kCustomLevels);
        make(L"BUTTON", L"Install a level...", BS_PUSHBUTTON, 140, 38, 120, 24, kInstallLevel);
    }
    g_dialogProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(dialog, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&DialogProc)));
    Log("Added RFA-Mod's controls to the game launcher's window");
}

// Watches the launcher's thread for its window (its one dialog, 640x480 or near) being shown the first time.
LRESULT CALLBACK CbtProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HCBT_ACTIVATE && !g_dialog) {
        HWND hwnd = reinterpret_cast<HWND>(wp);
        wchar_t cls[32] = {};
        GetClassNameW(hwnd, cls, 32);
        RECT r{};
        GetClientRect(hwnd, &r);
        if (wcscmp(cls, L"#32770") == 0 && !GetParent(hwnd) && r.right >= 500 && r.bottom >= 360) {
            Decorate(hwnd);
            UnhookWindowsHookEx(g_cbt);
            g_cbt = nullptr;
            return 0;
        }
    }
    return CallNextHookEx(g_cbt, code, wp, lp);
}

bool InGameLauncher() {
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    return EndsWithNoCase(self, L"\\rf4_launcher.exe");
}

}  // namespace

// The real msimg32.dll's functions, handed on (exported under their own names by rf4hook.def).
extern "C" BOOL WINAPI Proxy_AlphaBlend(HDC dest, int x, int y, int w, int h, HDC src, int sx, int sy, int sw, int sh, BLENDFUNCTION blend) {
    using Fn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);
    static auto fn = reinterpret_cast<Fn>(Real("AlphaBlend"));
    return fn ? fn(dest, x, y, w, h, src, sx, sy, sw, sh, blend) : FALSE;
}

extern "C" BOOL WINAPI Proxy_TransparentBlt(HDC dest, int x, int y, int w, int h, HDC src, int sx, int sy, int sw, int sh, UINT colour) {
    using Fn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, UINT);
    static auto fn = reinterpret_cast<Fn>(Real("TransparentBlt"));
    return fn ? fn(dest, x, y, w, h, src, sx, sy, sw, sh, colour) : FALSE;
}

extern "C" BOOL WINAPI Proxy_GradientFill(HDC dc, PTRIVERTEX vertices, ULONG count, PVOID mesh, ULONG meshCount, ULONG mode) {
    using Fn = BOOL(WINAPI*)(HDC, PTRIVERTEX, ULONG, PVOID, ULONG, ULONG);
    static auto fn = reinterpret_cast<Fn>(Real("GradientFill"));
    return fn ? fn(dc, vertices, count, mesh, meshCount, mode) : FALSE;
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        if (InGameLauncher() && !Root().empty()) {
            Log("In the game launcher; RFA-Mod at %ls", Root().c_str());
            HookImport();
            g_cbt = SetWindowsHookExW(WH_CBT, CbtProc, nullptr, GetCurrentThreadId());
        }
    }
    return TRUE;
}
