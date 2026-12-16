// RFAModLauncher's window: one place for everything RFA-Mod, in the look of the game's own launcher
// (rf4_launcher.exe): its 640x480 picture, borderless, with the choices beside it.
//
//   PLAY                  the game with the mods (DirectX 10 & 11), as the launcher always did
//   PLAY WITHOUT MODS     the game as its own launcher starts it (DirectX 10 & 11, or DIRECTX 9)
//   CUSTOM LEVELS         installed .rfalevel packages: install, uninstall, which ones the game plays
//                         (through RfaLevels.exe, beside the launcher or in editor\)
//   MODS                  the switches under [Mods] in rfa_mods.ini, with what each one does
//   EDITOR, GUERRILLA BUILDER   editor\RfaEditor.exe and editor\GuerrillaBuilder.exe, when they are here
//   SETTINGS              the game's folder, large address aware, waiting for the game; the settings
//                         file, the mod's folder, the log, the readme
//
// The picture is the game launcher's own (its bitmap 131), read from rf4_launcher.exe in the game's folder each
// time: RFA-Mod doesn't ship it. Without it the window is a plain dark one. Included by launcher.cpp, after
// Game, StartGame and FindGameDir.
#include <commdlg.h>
#include <objbase.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <algorithm>
#include <memory>
#include <string>
#include <thread>

namespace window {

constexpr int kWidth = 640, kHeight = 480;
constexpr UINT kWorkDone = WM_APP + 1;  // RfaLevels.exe finished: wParam = what it did, lParam = new std::wstring (its output)

// The colours of the game launcher's picture: its "ARMAGEDDON" blue, light grey text.
constexpr COLORREF kAccent = RGB(52, 160, 222);
constexpr COLORREF kAccentDim = RGB(62, 128, 170);
constexpr COLORREF kText = RGB(196, 204, 212);
constexpr COLORREF kTextHot = RGB(255, 255, 255);
constexpr COLORREF kTextOff = RGB(92, 98, 106);

// The panel beside the figure, under the title.
constexpr RECT kPanel = {340, 132, 628, 446};

enum class Page { Main, Mods, Levels, Settings };

enum Action {
    kNone, kClose, kMinimize, kBack,
    kPlay, kPlayWithoutMods, kPlayDx9, kOpenLevels, kOpenMods, kEditor, kBuilder, kOpenSettings,
    kModSwitch, kLevelRow, kInstallLevel, kUninstallLevel, kLevelFirst, kRefreshLevels,
    kGameFolder, kLargeAddress, kWaitForExit, kOpenIni, kOpenFolder, kOpenLog, kReadme,
};

enum Work { kWorkList, kWorkChange };

struct Item {
    RECT rect;
    Action action;
    int index;
    bool enabled;
    std::wstring tip;  // said in the status line while the pointer is on it
};

struct ModSwitch {
    std::wstring key;   // as in [Mods]: borderless, guerrilla_world, ...
    std::wstring what;  // its comment in rfa_mods.ini
    bool on;
};

struct Level {
    std::wstring id, name, version, author, plays;  // plays: "2/3", of its missions and hubs, how many the game plays
};

struct State {
    Game* game = nullptr;
    HWND hwnd = nullptr;
    HBITMAP picture = nullptr;
    HICON icon = nullptr;
    HFONT big = nullptr, normal = nullptr, tiny = nullptr, heading = nullptr;  // (not "small": a macro of rpcndr.h)
    // (Text outside ASCII is written as \x escapes: the compiler reads this file as the PC's code page.)
    Page page = Page::Main;
    std::vector<Item> items;
    int hot = -1;
    bool tracking = false;
    std::wstring status;
    std::vector<ModSwitch> mods;
    int modScroll = 0;
    std::vector<Level> levels;
    int levelPick = -1;
    bool busy = false;
    bool levelsRead = false;
    std::wstring version;
};

State g;

// ---- Files and programs ------------------------------------------------------------------------------------

std::wstring Editor(const wchar_t* exe) {
    std::wstring path = rfa::RootDir() + L"\\editor\\" + exe;
    return FileExists(path) ? path : L"";
}

// RfaLevels.exe: beside the launcher (RFA-Mod Runtime) or in editor\ (RFA-Mod with its editor).
std::wstring RfaLevels() {
    for (const wchar_t* at : {L"\\RfaLevels.exe", L"\\editor\\RfaLevels.exe"})
        if (FileExists(rfa::RootDir() + at)) return rfa::RootDir() + at;
    return L"";
}

void Open(const std::wstring& path, const wchar_t* verb = L"open") {
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(g.hwnd, verb, path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        g.status = L"COULDN'T OPEN " + path;
}

void StartProgram(const std::wstring& exe) {
    const std::wstring dir = ParentDir(exe);
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(g.hwnd, L"open", exe.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL)) <= 32)
        g.status = L"COULDN'T START " + exe;
}

std::wstring Utf8ToWide(const std::string& text) {
    int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), n);
    return wide;
}

// Runs a program without a window and returns what it wrote (its output and errors).
std::wstring RunCapture(const std::wstring& exe, const std::wstring& args, DWORD& code) {
    code = static_cast<DWORD>(-1);
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &sa, 0)) return L"Couldn't start " + exe;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write;
    si.hStdError = write;
    PROCESS_INFORMATION pi{};
    std::wstring line = QuoteArg(exe) + L" " + args;
    std::vector<wchar_t> buf(line.begin(), line.end());
    buf.push_back(L'\0');
    const std::wstring dir = ParentDir(exe);
    BOOL started = CreateProcessW(exe.c_str(), buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi);
    CloseHandle(write);
    if (!started) {
        CloseHandle(read);
        return L"Couldn't start " + exe + L", " + ErrorText(GetLastError());
    }
    std::string out;
    char chunk[4096];
    DWORD got = 0;
    while (ReadFile(read, chunk, sizeof(chunk), &got, nullptr) && got) out.append(chunk, got);
    CloseHandle(read);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return Utf8ToWide(out);
}

// RfaLevels.exe with these arguments, on a thread of its own; kWorkDone says when it's done.
void RunLevels(Work work, const std::wstring& args) {
    const std::wstring exe = RfaLevels();
    if (exe.empty() || g.busy) return;
    g.busy = true;
    std::wstring all = L"--root " + QuoteArg(rfa::RootDir()) + (g.game->dir.empty() ? L"" : L" --game " + QuoteArg(g.game->dir)) + L" " + args;
    HWND hwnd = g.hwnd;
    std::thread([exe, all, work, hwnd] {
        DWORD code = 0;
        auto out = new std::wstring(RunCapture(exe, all, code));
        if (code != 0 && out->empty()) *out = L"RfaLevels.exe stopped (code " + std::to_wstring(code) + L")";
        if (!PostMessageW(hwnd, kWorkDone, work, reinterpret_cast<LPARAM>(out))) delete out;
    }).detach();
}

std::vector<std::wstring> Split(const std::wstring& text, wchar_t by) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (size_t at; (at = text.find(by, start)) != std::wstring::npos; start = at + 1) parts.push_back(text.substr(start, at - start));
    parts.push_back(text.substr(start));
    return parts;
}

std::wstring Trim(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && iswspace(s[i])) ++i;
    return s.substr(i);
}

std::wstring Upper(std::wstring s) {
    CharUpperBuffW(s.data(), static_cast<DWORD>(s.size()));
    return s;
}

// The switches under [Mods], each with the comment above it in rfa_mods.ini, and any mod in mods\ without one.
void ReadMods() {
    g.mods.clear();
    FILE* file = nullptr;
    if (_wfopen_s(&file, rfa::IniPath().c_str(), L"rb") == 0 && file) {
        std::string text;
        char chunk[8192];
        size_t got;
        while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0) text.append(chunk, got);
        fclose(file);
        bool inMods = false;
        std::wstring comment;
        for (const std::wstring& raw : Split(Utf8ToWide(text), L'\n')) {
            std::wstring line = Trim(raw);
            if (!line.empty() && line[0] == L'[') {
                inMods = _wcsicmp(line.c_str(), L"[Mods]") == 0;
                comment.clear();
                continue;
            }
            if (!inMods) continue;
            if (line.empty()) {
                comment.clear();
            } else if (line[0] == L';') {
                std::wstring part = Trim(line.substr(1));
                comment += (comment.empty() ? L"" : L" ") + part;
            } else if (size_t eq = line.find(L'='); eq != std::wstring::npos) {
                std::wstring key = Trim(line.substr(0, eq));
                g.mods.push_back({key, comment, rfa::IniInt(L"Mods", key.c_str(), 1) != 0});
                comment.clear();
            }
        }
    }
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW((rfa::RootDir() + L"\\mods\\*.dll").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = fd.cFileName;
            name.resize(name.size() - 4);
            bool listed = std::any_of(g.mods.begin(), g.mods.end(), [&](const ModSwitch& m) { return _wcsicmp(m.key.c_str(), name.c_str()) == 0; });
            if (!listed) g.mods.push_back({name, L"A mod in mods\\ (" + std::wstring(fd.cFileName) + L")", rfa::IniInt(L"Mods", name.c_str(), 1) != 0});
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
}

void ReadLevels(const std::wstring& out) {
    g.levels.clear();
    for (const std::wstring& raw : Split(out, L'\n')) {
        std::vector<std::wstring> f = Split(Trim(raw), L'\t');
        if (f.size() >= 6 && f[0] == L"PKG") g.levels.push_back({f[1], f[2], f[3], f[4], f[5]});
    }
    if (g.levelPick >= static_cast<int>(g.levels.size())) g.levelPick = -1;
    g.levelsRead = true;
}

// The last lines RfaLevels.exe wrote that say something (for the status line).
std::wstring LastWords(const std::wstring& out) {
    std::wstring said;
    for (const std::wstring& raw : Split(out, L'\n')) {
        std::wstring line = Trim(raw);
        if (!line.empty() && line.rfind(L"PKG\t", 0) != 0) said = line;
    }
    return said;
}

void ChooseGameFolder() {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(L"The Red Faction: Armageddon folder (with RedFactionArmageddon_DX11.exe)");
    std::wstring chosen;
    if (SUCCEEDED(dialog->Show(g.hwnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                chosen = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dialog->Release();
    if (chosen.empty()) return;
    chosen = TrimSlashes(chosen);
    if (!FileExists(chosen + L"\\" + g.game->exeName)) {
        g.status = L"THAT FOLDER HASN'T " + Upper(g.game->exeName);
        return;
    }
    WritePrivateProfileStringW(L"Launcher", L"GameDir", chosen.c_str(), rfa::IniPath().c_str());
    FindGameDir(*g.game);
    g.status = L"GAME FOLDER: " + Upper(g.game->dir);
    rfa::Log("Game folder set to %ls", g.game->dir.c_str());
}

void InstallLevel() {
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = g.hwnd;
    ofn.lpstrFilter = L"Custom levels (*.rfalevel)\0*.rfalevel\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = ARRAYSIZE(file);
    ofn.lpstrTitle = L"Install a custom level";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;
    g.status = L"INSTALLING...";
    RunLevels(kWorkChange, L"install " + QuoteArg(file));
}

// ---- Drawing -----------------------------------------------------------------------------------------------

HFONT Font(int height, int weight, const wchar_t* face = L"Bahnschrift") {
    return CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
}

void Shade(HDC dc, const RECT& r, COLORREF colour, BYTE alpha) {
    HDC one = CreateCompatibleDC(dc);
    HBITMAP pixel = CreateCompatibleBitmap(dc, 1, 1);
    HGDIOBJ old = SelectObject(one, pixel);
    SetPixel(one, 0, 0, colour);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, 0};
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, one, 0, 0, 1, 1, blend);
    SelectObject(one, old);
    DeleteObject(pixel);
    DeleteDC(one);
}

void Fill(HDC dc, const RECT& r, COLORREF colour) {
    HBRUSH brush = CreateSolidBrush(colour);
    FillRect(dc, &r, brush);
    DeleteObject(brush);
}

// Text with a dark shadow under it, readable on the picture. Never cut off: text too wide for its place is
// drawn in a smaller size of its font, down to 9 pixels (only past that would a path lose its middle).
void Text(HDC dc, const std::wstring& text, RECT r, HFONT font, COLORREF colour, UINT format = DT_LEFT) {
    HFONT fitted = nullptr;
    SelectObject(dc, font);
    RECT need{0, 0, 0, 0};
    DrawTextW(dc, text.c_str(), -1, &need, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    if (need.right > r.right - r.left) {
        LOGFONTW lf{};
        GetObjectW(font, sizeof(lf), &lf);
        for (LONG height = (lf.lfHeight < 0 ? -lf.lfHeight : lf.lfHeight) - 1; height >= 9; --height) {
            if (fitted) DeleteObject(fitted);
            lf.lfHeight = -height;
            fitted = CreateFontIndirectW(&lf);
            SelectObject(dc, fitted);
            need = RECT{0, 0, 0, 0};
            DrawTextW(dc, text.c_str(), -1, &need, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
            if (need.right <= r.right - r.left) break;
        }
    }
    format |= DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
    RECT shadow = r;
    OffsetRect(&shadow, 1, 1);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextW(dc, text.c_str(), -1, &shadow, format);
    SetTextColor(dc, colour);
    DrawTextW(dc, text.c_str(), -1, &r, format);
    if (fitted) {
        SelectObject(dc, font);
        DeleteObject(fitted);
    }
}

int Add(const RECT& r, Action action, int index = 0, bool enabled = true, std::wstring tip = L"") {
    g.items.push_back({r, action, index, enabled, std::move(tip)});
    return static_cast<int>(g.items.size()) - 1;
}

bool Hot(int item) { return item == g.hot && g.items[item].enabled; }

// A choice of the menu: big text, a line under it, blue bar beside it when the pointer is on it.
void MenuItem(HDC dc, int& y, const std::wstring& label, const std::wstring& under, Action action, bool enabled = true, std::wstring tip = L"") {
    const int height = under.empty() ? 30 : 42;
    RECT r{kPanel.left + 8, y, kPanel.right - 8, y + height};
    int item = Add(r, action, 0, enabled, std::move(tip));
    if (Hot(item)) {
        Shade(dc, r, kAccent, 40);
        Fill(dc, RECT{r.left, r.top + 4, r.left + 3, r.bottom - 4}, kAccent);
    }
    COLORREF colour = !enabled ? kTextOff : Hot(item) ? kTextHot : kText;
    Text(dc, label, RECT{r.left + 14, r.top + 2, r.right - 6, r.top + 30}, g.big, colour);
    if (!under.empty()) Text(dc, under, RECT{r.left + 15, r.top + 26, r.right - 6, r.bottom - 2}, g.tiny, enabled ? kAccentDim : kTextOff);
    y += height + 2;
}

// A smaller choice: a line of text, or one with a box ticked or not.
void SmallItem(HDC dc, RECT r, const std::wstring& label, Action action, int index, int box, bool enabled = true, std::wstring tip = L"") {
    int item = Add(r, action, index, enabled, std::move(tip));
    if (Hot(item)) Shade(dc, r, kAccent, 40);
    int x = r.left + 8;
    if (box >= 0) {
        RECT b{x, (r.top + r.bottom) / 2 - 6, x + 12, (r.top + r.bottom) / 2 + 6};
        HBRUSH frame = CreateSolidBrush(enabled ? kAccent : kTextOff);
        FrameRect(dc, &b, frame);
        DeleteObject(frame);
        if (box) Fill(dc, RECT{b.left + 3, b.top + 3, b.right - 3, b.bottom - 3}, enabled ? kAccent : kTextOff);
        x += 20;
    }
    Text(dc, label, RECT{x, r.top, r.right - 6, r.bottom}, g.normal, !enabled ? kTextOff : Hot(item) ? kTextHot : kText);
}

// A button along the panel's bottom.
void Button(HDC dc, RECT r, const std::wstring& label, Action action, bool enabled = true, std::wstring tip = L"") {
    int item = Add(r, action, 0, enabled, std::move(tip));
    Shade(dc, r, Hot(item) ? kAccent : RGB(0, 0, 0), Hot(item) ? 90 : 120);
    HBRUSH frame = CreateSolidBrush(enabled ? (Hot(item) ? kTextHot : kAccentDim) : kTextOff);
    FrameRect(dc, &r, frame);
    DeleteObject(frame);
    Text(dc, label, r, g.tiny, !enabled ? kTextOff : Hot(item) ? kTextHot : kText, DT_CENTER);
}

void Heading(HDC dc, const std::wstring& text) {
    Text(dc, text, RECT{kPanel.left + 16, kPanel.top + 6, kPanel.right - 8, kPanel.top + 34}, g.heading, kAccent);
    Fill(dc, RECT{kPanel.left + 16, kPanel.top + 36, kPanel.right - 16, kPanel.top + 37}, kAccentDim);
}

void BackButton(HDC dc) {
    Button(dc, RECT{kPanel.right - 88, kPanel.bottom - 30, kPanel.right - 12, kPanel.bottom - 8}, L"BACK", kBack);
}

void DrawMain(HDC dc) {
    int y = kPanel.top + 10;
    const bool known = !g.game->dir.empty();
    MenuItem(dc, y, L"PLAY", L"WITH RFA-MOD  \x00B7  DIRECTX 10 & 11", kPlay, known,
             known ? L"Start the game with the mods" : L"Choose the game's folder in SETTINGS first");
    MenuItem(dc, y, L"PLAY WITHOUT MODS", L"DIRECTX 10 & 11", kPlayWithoutMods, known, L"Start the game as its own launcher does");
    MenuItem(dc, y, L"DIRECTX 9", L"WITHOUT MODS", kPlayDx9, known && FileExists(g.game->dir + L"\\RedFactionArmageddon.exe"),
             L"The game's DirectX 9 version (the mods are for DirectX 11)");
    y += 6;
    MenuItem(dc, y, L"CUSTOM LEVELS", L"", kOpenLevels, true, L"Levels and missions others made: install them, choose which ones you play");
    MenuItem(dc, y, L"MODS", L"", kOpenMods, true, L"Turn RFA-Mod's mods on and off");
    if (!Editor(L"RfaEditor.exe").empty()) MenuItem(dc, y, L"EDITOR", L"", kEditor, true, L"RFA-Mod's level editor");
    if (!Editor(L"GuerrillaBuilder.exe").empty())
        MenuItem(dc, y, L"GUERRILLA BUILDER", L"", kBuilder, true, L"Build Red Faction: Guerrilla's world, people and gear into the game");
    MenuItem(dc, y, L"SETTINGS", L"", kOpenSettings, true, L"The game's folder, memory, the settings file, logs");
}

void DrawMods(HDC dc) {
    Heading(dc, L"MODS");
    const int rowHeight = 21, top = kPanel.top + 44, rows = (kPanel.bottom - 40 - top) / rowHeight;
    g.modScroll = std::max(0, std::min(g.modScroll, static_cast<int>(g.mods.size()) - rows));
    for (int i = 0; i < rows && g.modScroll + i < static_cast<int>(g.mods.size()); ++i) {
        const ModSwitch& m = g.mods[g.modScroll + i];
        std::wstring label = Upper(m.key);
        std::replace(label.begin(), label.end(), L'_', L' ');
        SmallItem(dc, RECT{kPanel.left + 8, top + i * rowHeight, kPanel.right - 14, top + (i + 1) * rowHeight}, label, kModSwitch,
                  g.modScroll + i, m.on ? 1 : 0, true, m.what.empty() ? m.key : m.what);
    }
    if (static_cast<int>(g.mods.size()) > rows) {  // where the list is: a thin bar on the right
        const int trackTop = top, trackBottom = top + rows * rowHeight;
        const int barTop = trackTop + (trackBottom - trackTop) * g.modScroll / static_cast<int>(g.mods.size());
        const int barBottom = trackTop + (trackBottom - trackTop) * (g.modScroll + rows) / static_cast<int>(g.mods.size());
        Fill(dc, RECT{kPanel.right - 8, trackTop, kPanel.right - 6, trackBottom}, RGB(40, 50, 60));
        Fill(dc, RECT{kPanel.right - 9, barTop, kPanel.right - 5, barBottom}, kAccentDim);
    }
    if (g.mods.empty())
        Text(dc, L"NO [MODS] IN RFA_MODS.INI", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
    Text(dc, L"FROM THE GAME'S NEXT START", RECT{kPanel.left + 16, kPanel.bottom - 30, kPanel.right - 96, kPanel.bottom - 8}, g.tiny, kAccentDim);
    BackButton(dc);
}

void DrawLevels(HDC dc) {
    Heading(dc, L"CUSTOM LEVELS");
    const int top = kPanel.top + 44, rowHeight = 34;
    const bool have = !RfaLevels().empty();
    if (!have) {
        Text(dc, L"RFALEVELS.EXE ISN'T HERE", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
    } else if (!g.levelsRead) {
        Text(dc, L"READING...", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
    } else if (g.levels.empty()) {
        Text(dc, L"NONE INSTALLED YET", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
        Text(dc, L"INSTALL A .RFALEVEL FILE TO PLAY ONE", RECT{kPanel.left + 16, top + 22, kPanel.right - 8, top + 42}, g.tiny, kAccentDim);
    }
    const int rows = (kPanel.bottom - 64 - top) / rowHeight;
    for (int i = 0; i < rows && i < static_cast<int>(g.levels.size()); ++i) {
        const Level& l = g.levels[i];
        RECT r{kPanel.left + 8, top + i * rowHeight, kPanel.right - 8, top + (i + 1) * rowHeight - 2};
        int item = Add(r, kLevelRow, i, !g.busy, l.author.empty() ? l.id : l.id + L", by " + l.author);
        if (i == g.levelPick) Shade(dc, r, kAccent, 70);
        else if (Hot(item)) Shade(dc, r, kAccent, 35);
        if (i == g.levelPick) Fill(dc, RECT{r.left, r.top + 3, r.left + 3, r.bottom - 3}, kAccent);
        Text(dc, Upper(l.name), RECT{r.left + 10, r.top, r.right - 6, r.top + 19}, g.normal, i == g.levelPick || Hot(item) ? kTextHot : kText);
        size_t slash = l.plays.find(L'/');
        std::wstring plays = l.plays;
        if (slash != std::wstring::npos) {
            std::wstring played = l.plays.substr(0, slash), all = l.plays.substr(slash + 1);
            plays = played == all ? L"PLAYABLE" : played == L"0" ? L"NOT PLAYED" : played + L" OF " + all + L" PLAYED";
        }
        Text(dc, L"V" + Upper(l.version) + L"  \x00B7  " + plays, RECT{r.left + 10, r.top + 17, r.right - 6, r.bottom}, g.tiny, kAccentDim);
    }
    const int by = kPanel.bottom - 56;
    const bool picked = g.levelPick >= 0 && !g.busy;
    Button(dc, RECT{kPanel.left + 12, by, kPanel.left + 92, by + 22}, L"INSTALL...", kInstallLevel, have && !g.busy, L"Install a .rfalevel file");
    Button(dc, RECT{kPanel.left + 96, by, kPanel.left + 176, by + 22}, L"PLAY FIRST", kLevelFirst, have && picked,
           L"The game plays four custom missions and hubs at a time: put this one's first");
    Button(dc, RECT{kPanel.left + 180, by, kPanel.right - 12, by + 22}, L"UNINSTALL", kUninstallLevel, have && picked, L"Take it away");
    Text(dc, L"UNDER CUSTOM MISSIONS IN THE GAME", RECT{kPanel.left + 16, kPanel.bottom - 30, kPanel.right - 96, kPanel.bottom - 8}, g.tiny, kAccentDim);
    BackButton(dc);
}

void DrawSettings(HDC dc) {
    Heading(dc, L"SETTINGS");
    int y = kPanel.top + 44;
    const int w = kPanel.right - 8;
    RECT r{kPanel.left + 8, y, w, y + 36};
    int item = Add(r, kGameFolder, 0, true, L"Choose the folder Red Faction: Armageddon is in");
    if (Hot(item)) Shade(dc, r, kAccent, 40);
    Text(dc, L"GAME FOLDER", RECT{r.left + 8, r.top, r.right - 6, r.top + 19}, g.normal, Hot(item) ? kTextHot : kText);
    Text(dc, g.game->dir.empty() ? L"NOT FOUND: CHOOSE IT" : g.game->dir, RECT{r.left + 8, r.top + 17, r.right - 6, r.bottom},
         g.tiny, g.game->dir.empty() ? RGB(230, 120, 80) : kAccentDim, DT_PATH_ELLIPSIS);
    y += 40;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"4 GB OF MEMORY FOR THE GAME", kLargeAddress, 0,
              rfa::IniInt(L"Launcher", L"LargeAddressAware", 1) ? 1 : 0, true,
              L"Start the game from a copy of its program marked large address aware (with the mods)");
    y += 24;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"WAIT WHILE THE GAME RUNS", kWaitForExit, 0,
              rfa::IniInt(L"Launcher", L"WaitForExit", 1) ? 1 : 0, true, L"Stay running (hidden) until the game ends, so Steam counts it as playing");
    y += 32;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"OPEN THE SETTINGS FILE", kOpenIni, 0, -1, true, rfa::IniPath());
    y += 24;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"OPEN RFA-MOD'S FOLDER", kOpenFolder, 0, -1, true, rfa::RootDir());
    y += 24;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"OPEN THE LOG", kOpenLog, 0, -1, FileExists(rfa::RootDir() + L"\\logs\\rfa_mods.prev.log"),
              L"logs\\rfa_mods.prev.log: the last time the game ran");
    y += 24;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"README", kReadme, 0, -1, FileExists(rfa::RootDir() + L"\\README.md"), L"README.md");
    BackButton(dc);
}

void Paint(HDC target) {
    HDC dc = CreateCompatibleDC(target);
    HBITMAP frame = CreateCompatibleBitmap(target, kWidth, kHeight);
    HGDIOBJ oldFrame = SelectObject(dc, frame);
    SetBkMode(dc, TRANSPARENT);
    g.items.clear();

    if (g.picture) {
        HDC pic = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(pic, g.picture);
        BitBlt(dc, 0, 0, kWidth, kHeight, pic, 0, 0, SRCCOPY);
        SelectObject(pic, old);
        DeleteDC(pic);
    } else {  // without the game launcher's picture: dark, with the name where its title would be
        TRIVERTEX v[2] = {{0, 0, 0x0800, 0x0C00, 0x1400, 0}, {kWidth, kHeight, 0x0000, 0x0000, 0x0000, 0}};
        GRADIENT_RECT gr{0, 1};
        GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_V);
        Text(dc, L"RED FACTION", RECT{340, 22, 620, 72}, g.heading, kText, DT_RIGHT);
        Text(dc, L"A R M A G E D D O N", RECT{340, 70, 620, 96}, g.normal, kAccent, DT_RIGHT);
    }
    Shade(dc, kPanel, RGB(0, 0, 0), 150);
    Fill(dc, RECT{kPanel.left, kPanel.top, kPanel.left + 1, kPanel.bottom}, kAccentDim);

    switch (g.page) {
    case Page::Main: DrawMain(dc); break;
    case Page::Mods: DrawMods(dc); break;
    case Page::Levels: DrawLevels(dc); break;
    case Page::Settings: DrawSettings(dc); break;
    }

    // Minimize and close, top right; the status line and RFA-Mod's version along the bottom.
    int minimize = Add(RECT{kWidth - 58, 4, kWidth - 32, 26}, kMinimize);
    int close = Add(RECT{kWidth - 30, 4, kWidth - 4, 26}, kClose);
    if (Hot(minimize)) Shade(dc, g.items[minimize].rect, kAccent, 80);
    if (Hot(close)) Shade(dc, g.items[close].rect, RGB(200, 40, 40), 160);
    Text(dc, L"\x2013", g.items[minimize].rect, g.normal, Hot(minimize) ? kTextHot : kText, DT_CENTER);
    Text(dc, L"\x00D7", g.items[close].rect, g.big, Hot(close) ? kTextHot : kText, DT_CENTER);

    std::wstring status = g.status;
    if (g.hot >= 0 && g.hot < static_cast<int>(g.items.size()) && !g.items[g.hot].tip.empty()) status = g.items[g.hot].tip;
    Shade(dc, RECT{0, kHeight - 26, kWidth, kHeight}, RGB(0, 0, 0), 110);
    Text(dc, status, RECT{12, kHeight - 24, kWidth - 12, kHeight - 2}, g.tiny, kText);
    Text(dc, g.version, RECT{10, 6, 330, 24}, g.tiny, kAccentDim);

    BitBlt(target, 0, 0, kWidth, kHeight, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFrame);
    DeleteObject(frame);
    DeleteDC(dc);
}

void Redraw() { InvalidateRect(g.hwnd, nullptr, FALSE); }

// ---- What the choices do -----------------------------------------------------------------------------------

void ShowPage(Page page) {
    g.page = page;
    g.hot = -1;
    g.status.clear();
    if (page == Page::Mods) ReadMods();
    if (page == Page::Levels) {
        g.levelsRead = false;
        RunLevels(kWorkList, L"list --plain");
    }
    Redraw();
}

void Play(StartMode mode) {
    g.status = mode == StartMode::WithMods ? L"STARTING THE GAME WITH RFA-MOD..." : L"STARTING THE GAME...";
    Redraw();
    UpdateWindow(g.hwnd);
    int code = StartGame(*g.game, mode, g.hwnd);
    if (code < 0) {  // it didn't start: said why; stay
        g.status.clear();
        Redraw();
        return;
    }
    DestroyWindow(g.hwnd);
}

void Do(const Item& item) {
    switch (item.action) {
    case kClose: DestroyWindow(g.hwnd); break;
    case kMinimize: ShowWindow(g.hwnd, SW_MINIMIZE); break;
    case kBack: ShowPage(Page::Main); break;
    case kPlay: Play(StartMode::WithMods); break;
    case kPlayWithoutMods: Play(StartMode::WithoutMods); break;
    case kPlayDx9: Play(StartMode::DirectX9); break;
    case kOpenLevels: ShowPage(Page::Levels); break;
    case kOpenMods: ShowPage(Page::Mods); break;
    case kOpenSettings: ShowPage(Page::Settings); break;
    case kEditor: StartProgram(Editor(L"RfaEditor.exe")); break;
    case kBuilder: StartProgram(Editor(L"GuerrillaBuilder.exe")); break;
    case kModSwitch: {
        ModSwitch& m = g.mods[item.index];
        m.on = !m.on;
        WritePrivateProfileStringW(L"Mods", m.key.c_str(), m.on ? L"1" : L"0", rfa::IniPath().c_str());
        rfa::Log("Launcher: [Mods] %ls=%d", m.key.c_str(), m.on ? 1 : 0);
        break;
    }
    case kLevelRow: g.levelPick = item.index; break;
    case kInstallLevel: InstallLevel(); break;
    case kUninstallLevel:
        if (g.levelPick >= 0) {
            const Level& l = g.levels[g.levelPick];
            if (MessageBoxW(g.hwnd, (L"Uninstall " + l.name + L"?").c_str(), L"Custom levels", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                g.status = L"UNINSTALLING...";
                RunLevels(kWorkChange, L"uninstall " + QuoteArg(l.id));
            }
        }
        break;
    case kLevelFirst:
        if (g.levelPick >= 0) {
            g.status = L"PUTTING IT FIRST...";
            RunLevels(kWorkChange, L"first " + QuoteArg(g.levels[g.levelPick].id));
        }
        break;
    case kGameFolder: ChooseGameFolder(); break;
    case kLargeAddress:
        WritePrivateProfileStringW(L"Launcher", L"LargeAddressAware", rfa::IniInt(L"Launcher", L"LargeAddressAware", 1) ? L"0" : L"1",
                                   rfa::IniPath().c_str());
        break;
    case kWaitForExit:
        WritePrivateProfileStringW(L"Launcher", L"WaitForExit", rfa::IniInt(L"Launcher", L"WaitForExit", 1) ? L"0" : L"1", rfa::IniPath().c_str());
        break;
    case kOpenIni: Open(rfa::IniPath()); break;
    case kOpenFolder: Open(rfa::RootDir(), L"explore"); break;
    case kOpenLog: Open(rfa::RootDir() + L"\\logs\\rfa_mods.prev.log"); break;
    case kReadme: Open(rfa::RootDir() + L"\\README.md"); break;
    default: break;
    }
    Redraw();
}

int ItemAt(POINT p) {
    for (int i = static_cast<int>(g.items.size()) - 1; i >= 0; --i)
        if (PtInRect(&g.items[i].rect, p)) return i;
    return -1;
}

LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        Paint(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST: {  // drag the window by anything that isn't a choice
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        return ItemAt(p) >= 0 ? HTCLIENT : HTCAPTION;
    }
    case WM_MOUSEMOVE: {
        if (!g.tracking) {
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd, 0};
            g.tracking = TrackMouseEvent(&t) != FALSE;
        }
        int hot = ItemAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (hot != g.hot) {
            g.hot = hot;
            Redraw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        g.tracking = msg == WM_NCMOUSEMOVE && g.tracking;
        if (g.hot != -1) {
            g.hot = -1;
            Redraw();
        }
        break;
    case WM_LBUTTONUP: {
        int at = ItemAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (at >= 0 && g.items[at].enabled) {
            Item item = g.items[at];  // (Do can redraw, which makes the items again)
            Do(item);
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (g.page == Page::Mods) {
            g.modScroll -= GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 3;
            Redraw();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            if (g.page == Page::Main) DestroyWindow(hwnd);
            else ShowPage(Page::Main);
        } else if (wp == VK_RETURN && g.page == Page::Main && !g.game->dir.empty()) {
            Play(StartMode::WithMods);
        }
        return 0;
    case kWorkDone: {
        std::unique_ptr<std::wstring> out(reinterpret_cast<std::wstring*>(lp));
        g.busy = false;
        if (wp == kWorkList) {
            ReadLevels(*out);
        } else {
            g.status = Upper(LastWords(*out));
            rfa::Log("Launcher: RfaLevels.exe said: %ls", out->c_str());
            RunLevels(kWorkList, L"list --plain");
        }
        Redraw();
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// The game launcher's picture and icon, from rf4_launcher.exe in the game's folder (without running it).
void ReadGameLauncher() {
    if (g.game->dir.empty()) return;
    HMODULE launcher = LoadLibraryExW((g.game->dir + L"\\rf4_launcher.exe").c_str(), nullptr,
                                      LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!launcher) {
        rfa::Log("Launcher: no rf4_launcher.exe in the game's folder: the window is a plain one");
        return;
    }
    g.picture = static_cast<HBITMAP>(LoadImageW(launcher, MAKEINTRESOURCEW(131), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
    g.icon = static_cast<HICON>(LoadImageW(launcher, MAKEINTRESOURCEW(128), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE));
    FreeLibrary(launcher);
}

int Run(HINSTANCE instance, Game& game) {
    g.game = &game;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ReadGameLauncher();
    g.big = Font(21, FW_SEMIBOLD);
    g.heading = Font(24, FW_BOLD);
    g.normal = Font(16, FW_NORMAL);
    g.tiny = Font(13, FW_NORMAL);
    FILE* file = nullptr;  // version.txt: "RFA-Mod v0.7.0, built from ..." in a release
    if (_wfopen_s(&file, (rfa::RootDir() + L"\\version.txt").c_str(), L"r") == 0 && file) {
        char line[128] = "";
        if (fgets(line, sizeof(line), file)) {
            std::string text = line;
            size_t comma = text.find(',');
            g.version = Upper(Trim(Utf8ToWide(text.substr(0, comma))));
        }
        fclose(file);
    }
    if (g.version.empty()) g.version = L"RFA-MOD";

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = g.icon;
    wc.lpszClassName = L"RFAModLauncher";
    RegisterClassExW(&wc);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int x = work.left + (work.right - work.left - kWidth) / 2, y = work.top + (work.bottom - work.top - kHeight) / 2;
    g.hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"RFA-Mod: Red Faction: Armageddon", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                             x, y, kWidth, kHeight, nullptr, nullptr, instance, nullptr);
    if (!g.hwnd) return Fail(nullptr, L"Could not make the launcher's window, " + ErrorText(GetLastError()));
    if (g.icon) SendMessageW(g.hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g.icon));
    if (game.dir.empty()) g.status = L"CHOOSE THE GAME'S FOLDER IN SETTINGS";
    ShowWindow(g.hwnd, SW_SHOW);
    SetForegroundWindow(g.hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}

}  // namespace window
