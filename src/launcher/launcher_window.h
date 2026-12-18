// RFAModLauncher's window: one place for everything RFA-Mod, in the look of the game's own launcher
// (rf4_launcher.exe): its 640x480 picture, borderless, with the choices beside it.
//
//   PLAY                  the game with the mods (DirectX 10 & 11), as the launcher always did
//   PLAY WITHOUT MODS     the game as its own launcher starts it (DirectX 10 & 11, or DIRECTX 9)
//   CUSTOM LEVELS         the levels in user_maps\ (RFAL v2 level packfiles, one per level):
//                         add, switch on or off, remove, which one's missions the game plays first; your own
//                         missions, to export (through RfaLevels.exe, beside the launcher or in editor\)
//   MODS                  the switches under [Mods] in rfa_mods.ini, with what each one does
//   EDITOR, GUERRILLA BUILDER   editor\RfaEditor.exe and editor\GuerrillaBuilder.exe, when they are here
//   SETTINGS              the game's folder, large address aware, waiting for the game, checking for
//                         updates; the settings file, the mod's folder, the log, the readme
//   MOD SETTINGS          every other setting in rfa_mods.ini as a switch, slider, number or text
//                         (launcher_settings.h): from MODS (the > beside a mod) or SETTINGS
//   UPDATE                a newer RFA-Mod on GitHub (launcher_update.h): what's new, its download
//
// While something takes a while (the game starting, a level installing, a download, a table being read) the game's
// own loading animation turns at the bottom left, as on its loading screen: its five rings, cut from the player's
// copy of the game by RfaLevels.exe into launcher\loading_rings.bin the first time.
//
// The picture is the game launcher's own (its bitmap 131), read from rf4_launcher.exe in the game's folder each
// time: RFA-Mod doesn't ship it. Without it the window is a plain dark one. Included by launcher.cpp, after
// Game, StartGame and FindGameDir.
#include <commdlg.h>
#include <objbase.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <map>
#include <set>
#include <thread>
#include "launcher_settings.h"
#include "launcher_update.h"

namespace window {

constexpr int kWidth = 640, kHeight = 480;
constexpr UINT kWorkDone = WM_APP + 1;  // RfaLevels.exe finished: wParam = what it did, lParam = new std::wstring (its output)
constexpr UINT kUpdateChecked = WM_APP + 2;  // lParam = new update::Release
constexpr UINT kDownloadProgress = WM_APP + 3;  // wParam = KB so far, lParam = KB in all (0: not known)
constexpr UINT kDownloadDone = WM_APP + 4;  // wParam = 1 if it worked, lParam = new std::wstring (the file, or why not)
constexpr UINT kEndEdit = WM_APP + 5;  // the typing box is done: wParam = 1 to keep what was typed
constexpr UINT kNamesRead = WM_APP + 6;  // a game table's names for a list: lParam = new TableNames
constexpr UINT kRingsMade = WM_APP + 7;  // RfaLevels.exe cut the loading rings out of the game's pictures
constexpr UINT kGameDone = WM_APP + 8;   // the game ended (or didn't start: wParam = 1)
constexpr UINT_PTR kSpinTimer = 7;

// The colours of the game launcher's picture: its "ARMAGEDDON" blue, light grey text.
constexpr COLORREF kAccent = RGB(52, 160, 222);
constexpr COLORREF kAccentDim = RGB(62, 128, 170);
constexpr COLORREF kText = RGB(196, 204, 212);
constexpr COLORREF kTextHot = RGB(255, 255, 255);
constexpr COLORREF kTextOff = RGB(92, 98, 106);

// The panel beside the figure, under the title; wider for the pages with more in them (a mod's settings, an update).
constexpr RECT kNarrowPanel = {340, 132, 628, 446};
constexpr RECT kWidePanel = {232, 132, 628, 446};
RECT kPanel = kNarrowPanel;

enum class Page { Main, Mods, Levels, Settings, AllSettings, Section, Update };

enum Action {
    kNone, kClose, kMinimize, kBack,
    kPlay, kPlayWithoutMods, kPlayDx9, kOpenLevels, kOpenMods, kEditor, kBuilder, kOpenSettings,
    kModSwitch, kLevelRow, kInstallLevel, kUninstallLevel, kRefreshLevels,
    kGameFolder, kLargeAddress, kWaitForExit, kOpenIni, kOpenFolder, kOpenLog, kReadme,
    kModSettings, kAllSettings, kSectionRow, kSettingSwitch, kSettingMinus, kSettingPlus, kSettingSlider, kSettingEdit,
    kUpdateNotice, kDownloadUpdate, kReleasePage, kCheckForUpdates, kCheckNow, kShowDownload,
    kSettingChoice, kDropOption, kDropType, kExportLevel, kLevelSwitch, kLevelsFolder,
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

// One choice of a list setting: its value, and what the game calls it (vehicles' Display_Name), if anything.
struct Choice {
    std::wstring value, display;
};

// RfaLevels.exe's answer: a table's names (for kNamesRead).
struct TableNames {
    std::wstring key;  // table|filter
    std::wstring output;
    DWORD code = 0;
};

struct Level {
    // A level in user_maps: id = its packfile's name, name = its title.
    std::wstring id, name, version, author, plays;  // plays: "2/3", of its missions and hubs, how many the game plays
    std::wstring place;   // ruin, infestation, single, projects
    std::wstring state;   // on, off, refused, replaced
    std::wstring why;     // why it's refused or replaced
    std::wstring preview; // its picture (user_maps\.mount\previews\<id>.png, which RfaLevels.exe writes), or empty
    bool built = false;   // built from a loose-file folder in projects\ (can't be removed here)
    // One of your own levels (custom missions in the editor's list), by its level's name.
    bool mine = false;
    bool own = false;                // the level is one you made (not one of the game's)
    std::wstring missions, hubs;     // comma-separated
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
    Action hotAction = kNone;  // what the pointer is on, as the last drawing had it (the items are made again as it draws)
    int hotIndex = -1;
    bool tracking = false;
    std::wstring status;
    std::vector<ModSwitch> mods;
    int modScroll = 0;
    std::vector<Level> levels;
    int levelPick = -1;
    int levelScroll = 0;
    // The picked level's picture, as last read (again when the file or its time changes).
    std::wstring previewFile;
    FILETIME previewTime{};
    HBITMAP preview = nullptr;
    int previewWidth = 0, previewHeight = 0;
    bool busy = false;
    bool levelsRead = false;
    std::wstring version;     // as shown: "RFA-MOD V0.5.8-BETA"
    std::wstring versionTag;  // as released: "v0.5.8-beta"; empty for a build of your own (no version.txt)
    // MOD SETTINGS
    std::vector<settings_page::Section> sections;
    int section = -1, sectionScroll = 0, sectionsScroll = 0;
    Page sectionFrom = Page::Main;  // where BACK goes from a mod's settings
    int dragging = -1;              // the slider being dragged (its setting's index)
    // Lists: the game's tables' names, read once each (by "table|filter"); what's open.
    std::map<std::wstring, std::vector<Choice>> tables;
    std::map<std::wstring, std::wstring> tableErrors;
    std::set<std::wstring> tablesAsked;
    int drop = -1;                  // the setting whose list is open
    int dropScroll = 0;
    RECT dropAnchor{};
    HWND edit = nullptr;            // the typing box, over a number's or text's value
    int editing = -1;
    WNDPROC editProc = nullptr;
    HBRUSH editBrush = nullptr;
    // UPDATE
    bool checking = false;
    bool checked = false;
    update::Release release;
    bool downloading = false;
    std::wstring downloaded;  // the zip, once fetched
    int notesScroll = 0;
    // The game's loading animation (its loading screen's five turning rings, from the player's copy of the game:
    // launcher\loading_rings.bin), turned while something takes a while.
    struct Ring {
        int size = 0;               // drawn this big (square)
        std::vector<BYTE> bgra;     // premultiplied, already at that size
    };
    std::vector<Ring> rings;
    bool ringsAsked = false;
    bool spinning = false;
    DWORD spinStart = 0;
    bool starting = false;          // the game is being started (on a thread of its own)
    HICON iconSmall = nullptr;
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

bool IsRuntime() { return Editor(L"RfaEditor.exe").empty(); }

std::wstring Ini() { return rfa::IniPath(); }

// ---- MOD SETTINGS ------------------------------------------------------------------------------------------

void ReadSections() { g.sections = settings_page::Read(Ini()); }

// The section of rfa_mods.ini with a mod's settings: [GuerrillaWorld] for guerrilla_world, [FOV] for fov. -1: none.
int SectionOf(const std::wstring& mod) {
    std::wstring want;
    for (wchar_t c : mod)
        if (c != L'_') want += towlower(c);
    for (size_t i = 0; i < g.sections.size(); ++i) {
        std::wstring name;
        for (wchar_t c : g.sections[i].name) name += towlower(c);
        if (name == want) return static_cast<int>(i);
    }
    return -1;
}

void WriteSetting(settings_page::Setting& s, const std::wstring& value) {
    s.value = value;
    WritePrivateProfileStringW(g.sections[g.section].name.c_str(), s.key.c_str(), value.c_str(), Ini().c_str());
    rfa::Log("Launcher: [%ls] %ls=%ls", g.sections[g.section].name.c_str(), s.key.c_str(), value.c_str());
}

// A number typed or slid into a setting's place: within a slider's range, with its decimals.
std::wstring Tidy(const settings_page::Setting& s, double value) {
    if (s.kind == settings_page::Kind::Slider) value = std::max(s.low, std::min(s.high, value));
    const double unit = std::pow(10.0, s.decimals);
    value = std::round(value * unit) / unit;
    return settings_page::Format(value, s.decimals);
}

void EndEdit(bool keep);

LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    if (msg == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE)) {
        PostMessageW(g.hwnd, kEndEdit, wp == VK_RETURN ? 1 : 0, 0);
        return 0;
    }
    if (msg == WM_CHAR && (wp == L'\r' || wp == 27)) return 0;  // (no beep)
    if (msg == WM_KILLFOCUS) PostMessageW(g.hwnd, kEndEdit, 1, 0);
    return CallWindowProcW(g.editProc, hwnd, msg, wp, lp);
}

// A typing box over a number's or text's value.
void StartEdit(int index, const RECT& r) {
    EndEdit(true);
    settings_page::Setting& s = g.sections[g.section].settings[index];
    g.editing = index;
    g.edit = CreateWindowExW(0, L"EDIT", s.value.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, r.left, r.top, r.right - r.left,
                             r.bottom - r.top, g.hwnd, nullptr, reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(g.hwnd, GWLP_HINSTANCE)), nullptr);
    if (!g.edit) return;
    SendMessageW(g.edit, WM_SETFONT, reinterpret_cast<WPARAM>(g.normal), TRUE);
    g.editProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g.edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&EditProc)));
    SendMessageW(g.edit, EM_SETSEL, 0, -1);
    SetFocus(g.edit);
}

void EndEdit(bool keep) {
    if (!g.edit) return;
    HWND edit = g.edit;
    g.edit = nullptr;  // (destroying it sends WM_KILLFOCUS, which asks again: by then there's nothing to end)
    if (keep && g.section >= 0 && g.editing >= 0) {
        wchar_t text[1024] = {};
        GetWindowTextW(edit, text, ARRAYSIZE(text));
        settings_page::Setting& s = g.sections[g.section].settings[g.editing];
        std::wstring typed = Trim(text);
        int decimals = 0;
        if (s.kind == settings_page::Kind::Text || s.kind == settings_page::Kind::Choice) {
            if (typed != s.value) WriteSetting(s, typed);
        } else if (settings_page::IsNumber(typed, decimals)) {
            if (decimals > s.decimals && s.kind == settings_page::Kind::Number) s.decimals = decimals;
            std::wstring value = Tidy(s, _wtof(typed.c_str()));
            if (value != s.value) WriteSetting(s, value);
        } else {
            g.status = L"NOT A NUMBER: " + typed;
        }
    }
    DestroyWindow(edit);
    g.editing = -1;
    SetFocus(g.hwnd);
}

// ---- UPDATE ------------------------------------------------------------------------------------------------

// Asks GitHub for the newest RFA-Mod, on a thread of its own; kUpdateChecked brings the answer.
void CheckForUpdate() {
    if (g.checking) return;
    g.checking = true;
    HWND hwnd = g.hwnd;
    std::wstring tag = g.versionTag;
    bool runtime = IsRuntime();
    std::thread([hwnd, tag, runtime] {
        auto release = new update::Release(update::Check(tag, runtime));
        if (!PostMessageW(hwnd, kUpdateChecked, 0, reinterpret_cast<LPARAM>(release))) delete release;
    }).detach();
}

// The release's zip into Downloads, on a thread of its own.
void DownloadUpdate() {
    if (g.downloading || g.release.zip.empty()) return;
    wchar_t profile[MAX_PATH] = {};
    std::wstring folder = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) ? std::wstring(profile) + L"\\Downloads" : L"";
    if (folder.empty() || GetFileAttributesW(folder.c_str()) == INVALID_FILE_ATTRIBUTES) folder = rfa::RootDir();
    const std::wstring file = folder + L"\\" + g.release.zipName;
    g.downloading = true;
    g.status = L"DOWNLOADING " + Upper(g.release.zipName) + L"...";
    HWND hwnd = g.hwnd;
    std::wstring url = g.release.zip;
    std::thread([hwnd, url, file] {
        std::wstring err;
        DWORD last = GetTickCount();
        bool ok = update::Get(url, nullptr, file, err, [&](unsigned long long got, unsigned long long total) {
            if (GetTickCount() - last < 150) return;
            last = GetTickCount();
            PostMessageW(hwnd, kDownloadProgress, static_cast<WPARAM>(got / 1024), static_cast<LPARAM>(total / 1024));
        });
        auto said = new std::wstring(ok ? file : err);
        if (!PostMessageW(hwnd, kDownloadDone, ok ? 1 : 0, reinterpret_cast<LPARAM>(said))) delete said;
    }).detach();
}

// ---- Lists --------------------------------------------------------------------------------------------------

std::wstring TableKey(const settings_page::Setting& s) { return s.table + L"|" + s.filter; }

// Asks RfaLevels.exe for the names in each table the open section's lists need (once each, on threads of their own).
void ReadTables() {
    if (g.section < 0) return;
    const std::wstring exe = RfaLevels();
    for (const settings_page::Setting& s : g.sections[g.section].settings) {
        if (s.kind != settings_page::Kind::Choice || s.table.empty()) continue;
        const std::wstring key = TableKey(s);
        if (!g.tablesAsked.insert(key).second) continue;
        if (exe.empty()) {
            g.tableErrors[key] = L"RfaLevels.exe isn't here to read the game's tables";
            continue;
        }
        std::wstring args = L"--root " + QuoteArg(rfa::RootDir()) + (g.game->dir.empty() ? L"" : L" --game " + QuoteArg(g.game->dir)) +
                            L" names " + QuoteArg(s.table) + (s.filter.empty() ? L"" : L" " + QuoteArg(s.filter));
        HWND hwnd = g.hwnd;
        std::thread([exe, args, key, hwnd] {
            auto answer = new TableNames{key, L"", 0};
            answer->output = RunCapture(exe, args, answer->code);
            if (!PostMessageW(hwnd, kNamesRead, 0, reinterpret_cast<LPARAM>(answer))) delete answer;
        }).detach();
    }
}

// A list setting's choices: its fixed ones, then its table's (if read yet).
std::vector<Choice> ChoicesOf(const settings_page::Setting& s) {
    std::vector<Choice> all;
    for (const std::wstring& f : s.fixed) all.push_back({f, L""});
    if (!s.table.empty()) {
        auto at = g.tables.find(TableKey(s));
        if (at != g.tables.end())
            for (const Choice& c : at->second)
                if (std::none_of(all.begin(), all.end(), [&](const Choice& a) { return _wcsicmp(a.value.c_str(), c.value.c_str()) == 0; }))
                    all.push_back(c);
    }
    return all;
}

bool Has(const std::vector<std::wstring>& values, const std::wstring& v) {
    return std::any_of(values.begin(), values.end(), [&](const std::wstring& x) { return _wcsicmp(x.c_str(), v.c_str()) == 0; });
}

// ---- The loading animation ---------------------------------------------------------------------------------

std::wstring RingsFile() { return rfa::RootDir() + L"\\launcher\\loading_rings.bin"; }

// The loading screen's rings as its document has them (ui_loading_screen.vint_doc): each one's scale in its group,
// and the time it takes to turn once (its rotation tween's duration; negative: the other way round).
constexpr double kRingScale[5] = {0.70, 0.90, 0.97, 1.04, 1.10};
constexpr double kRingTurn[5] = {6.6668, -5.83345, 11.6669, -10.0002, 19.9998};
constexpr double kRingsSize = 0.36;  // the group's scale (0.35 on its 960x720 screen), a little bigger here
constexpr int kSpinBox = 104;        // the box they're drawn in

// Reads launcher\loading_rings.bin (RfaLevels.exe rings) and shrinks each ring to the size it is drawn at, once.
bool LoadRings() {
    g.rings.clear();
    FILE* file = nullptr;
    if (_wfopen_s(&file, RingsFile().c_str(), L"rb") != 0 || !file) return false;
    char magic[4] = {};
    uint32_t count = 0;
    bool ok = fread(magic, 1, 4, file) == 4 && memcmp(magic, "RFAR", 4) == 0 && fread(&count, 4, 1, file) == 1 && count == 5;
    for (uint32_t i = 0; ok && i < count; ++i) {
        uint32_t w = 0, h = 0;
        ok = fread(&w, 4, 1, file) == 1 && fread(&h, 4, 1, file) == 1 && w > 0 && h > 0 && w <= 1024 && h <= 1024;
        if (!ok) break;
        std::vector<BYTE> source(static_cast<size_t>(w) * h * 4);
        ok = fread(source.data(), 1, source.size(), file) == source.size();
        if (!ok) break;
        // Area average down to its drawn size (premultiplying as it goes), so it turns without shimmering.
        State::Ring ring;
        ring.size = std::max(4, static_cast<int>(w * kRingScale[i] * kRingsSize + 0.5));
        const int n = ring.size;
        ring.bgra.assign(static_cast<size_t>(n) * n * 4, 0);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const int x0 = x * static_cast<int>(w) / n, x1 = std::max(x0 + 1, (x + 1) * static_cast<int>(w) / n);
                const int y0 = y * static_cast<int>(h) / n, y1 = std::max(y0 + 1, (y + 1) * static_cast<int>(h) / n);
                double b = 0, gr = 0, r = 0, a = 0;
                for (int sy = y0; sy < y1; ++sy)
                    for (int sx = x0; sx < x1; ++sx) {
                        const BYTE* p = &source[(static_cast<size_t>(sy) * w + sx) * 4];
                        const double pa = p[3] / 255.0;
                        b += p[0] * pa, gr += p[1] * pa, r += p[2] * pa, a += p[3];
                    }
                const double k = 1.0 / ((x1 - x0) * (y1 - y0));
                BYTE* q = &ring.bgra[(static_cast<size_t>(y) * n + x) * 4];
                q[0] = static_cast<BYTE>(b * k), q[1] = static_cast<BYTE>(gr * k), q[2] = static_cast<BYTE>(r * k), q[3] = static_cast<BYTE>(a * k);
            }
        g.rings.push_back(std::move(ring));
    }
    fclose(file);
    if (!ok) g.rings.clear();
    return ok;
}

// Has RfaLevels.exe cut the rings out of the game's own interface pictures (once; they're kept in launcher\).
void MakeRings() {
    if (g.ringsAsked || RfaLevels().empty() || g.game->dir.empty()) return;
    g.ringsAsked = true;
    const std::wstring exe = RfaLevels();
    const std::wstring args = L"--root " + QuoteArg(rfa::RootDir()) + L" --game " + QuoteArg(g.game->dir) + L" rings " + QuoteArg(RingsFile());
    HWND hwnd = g.hwnd;
    std::thread([exe, args, hwnd] {
        DWORD code = 0;
        std::wstring out = RunCapture(exe, args, code);
        if (code != 0) rfa::Log("Launcher: couldn't make the loading rings: %ls", out.c_str());
        PostMessageW(hwnd, kRingsMade, code == 0, 0);
    }).detach();
}

// Whether something is taking a while: the game starting, RfaLevels.exe working, a download, an update check
// being looked at, a game table being read for an open list.
bool Loading() {
    if (g.starting || g.busy || g.downloading) return true;
    if (g.page == Page::Update && g.checking) return true;
    if (g.page == Page::Levels && !g.levelsRead && !RfaLevels().empty()) return true;
    if (g.page == Page::Section && g.drop >= 0 && g.section >= 0) {
        const settings_page::Setting& s = g.sections[g.section].settings[g.drop];
        const std::wstring key = s.table + L"|" + s.filter;
        if (!s.table.empty() && !g.tables.count(key) && !g.tableErrors.count(key)) return true;
    }
    return false;
}

// The rings, each turned to where it is now, centred on (cx, cy): drawn into a box of their own and laid over
// the picture with their transparency. Without the rings (no game files yet), three plain arcs turn instead.
void DrawSpinner(HDC dc, int cx, int cy) {
    const double t = (GetTickCount() - g.spinStart) / 1000.0;
    const double pi2 = 6.283185307179586;
    if (g.rings.size() != 5) {
        for (int i = 0; i < 3; ++i) {
            const int r = 16 + i * 9;
            const double a = pi2 * t / (i % 2 ? -1.6 - i : 1.2 + i);
            HPEN pen = CreatePen(PS_SOLID, 3, i == 1 ? kAccent : kAccentDim);
            HGDIOBJ old = SelectObject(dc, pen);
            SetArcDirection(dc, AD_CLOCKWISE);
            Arc(dc, cx - r, cy - r, cx + r, cy + r, cx + static_cast<int>(r * cos(a)), cy + static_cast<int>(r * sin(a)),
                cx + static_cast<int>(r * cos(a + 2.2)), cy + static_cast<int>(r * sin(a + 2.2)));
            SelectObject(dc, old);
            DeleteObject(pen);
        }
        return;
    }
    const int box = kSpinBox;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = box;
    bi.bmiHeader.biHeight = -box;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return;
    BYTE* out = static_cast<BYTE*>(bits);
    memset(out, 0, static_cast<size_t>(box) * box * 4);
    // Over what's there: premultiplied colour times `tint`, its alpha times `alpha`.
    auto put = [&](int x, int y, const double c[4], const double tint[3], double alpha) {
        BYTE* q = &out[(static_cast<size_t>(y) * box + x) * 4];
        const double a = c[3] / 255.0 * alpha;
        if (a <= 0) return;
        for (int k = 0; k < 3; ++k) q[k] = static_cast<BYTE>(std::min(255.0, c[k] * tint[k] * alpha + q[k] * (1 - a)));
        q[3] = static_cast<BYTE>(std::min(255.0, a * 255 + q[3] * (1 - a)));
    };
    const double white[3] = {0.90, 0.90, 0.90}, blue[3] = {0.196, 0.706, 1.0};  // the two groups' tints
    for (int pass = 0; pass < 2; ++pass)  // the blue glow behind (the glow group, blurred), then the rings
        for (int i = 0; i < 5; ++i) {
            const State::Ring& ring = g.rings[i];
            const int n = ring.size;
            const double angle = pi2 * t / kRingTurn[i], cs = cos(angle), sn = sin(angle);
            const double spread = pass == 0 ? 1.04 : 1.0;  // the glow a touch bigger, so it shows round the edges
            const int half = std::min(box / 2, static_cast<int>(n * spread / 2) + 1);
            for (int y = -half; y < half; ++y)
                for (int x = -half; x < half; ++x) {
                    // Where this pixel is on the ring before it turned (bilinear).
                    const double u = (x * cs + y * sn) / spread + n / 2.0 - 0.5, v = (-x * sn + y * cs) / spread + n / 2.0 - 0.5;
                    const int u0 = static_cast<int>(floor(u)), v0 = static_cast<int>(floor(v));
                    if (u0 < -1 || v0 < -1 || u0 >= n || v0 >= n) continue;
                    const double fu = u - u0, fv = v - v0;
                    double c[4] = {0, 0, 0, 0};
                    for (int k = 0; k < 4; ++k) {
                        const int su = u0 + (k & 1), sv = v0 + (k >> 1);
                        if (su < 0 || sv < 0 || su >= n || sv >= n) continue;
                        const double wgt = ((k & 1) ? fu : 1 - fu) * ((k >> 1) ? fv : 1 - fv);
                        const BYTE* p = &ring.bgra[(static_cast<size_t>(sv) * n + su) * 4];
                        for (int ch = 0; ch < 4; ++ch) c[ch] += p[ch] * wgt;
                    }
                    put(box / 2 + x, box / 2 + y, c, pass == 0 ? blue : white, pass == 0 ? 0.55 : 1.0);
                }
        }
    HDC mem = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mem, dib);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(dc, cx - box / 2, cy - box / 2, box, box, mem, 0, 0, box, box, blend);
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteObject(dib);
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
    for (std::wstring raw : Split(out, L'\n')) {
        // (Only the line's end goes: a Trim would take a last empty field's tab with it.)
        while (!raw.empty() && (raw.back() == L'\r' || raw.back() == L'\n')) raw.pop_back();
        std::vector<std::wstring> f = Split(raw, L'\t');
        if (f.size() >= 9 && f[0] == L"LEVEL") {  // LEVEL, name, place, state, title, version, authors, plays, built, why, picture
            Level l;
            l.id = f[1];
            l.place = f[2];
            l.state = f[3];
            l.name = f[4].empty() ? f[1] : f[4];
            l.version = f[5];
            l.author = f[6];
            l.plays = f[7];
            l.built = f[8] == L"1";
            l.why = f.size() > 9 ? f[9] : L"";
            l.preview = f.size() > 10 ? f[10] : L"";
            g.levels.push_back(l);
        }
        if (f.size() >= 6 && f[0] == L"MINE") {  // MINE, level, missions, hubs, plays, own
            Level l;
            l.id = l.name = f[1];
            l.missions = f[2];
            l.hubs = f[3];
            l.plays = f[4];
            l.mine = true;
            l.own = f[5] == L"1";
            g.levels.push_back(l);
        }
    }
    if (g.levelPick >= static_cast<int>(g.levels.size())) g.levelPick = -1;
    g.levelsRead = true;
}

// The last lines RfaLevels.exe wrote that say something (for the status line).
std::wstring LastWords(const std::wstring& out) {
    std::wstring said;
    for (const std::wstring& raw : Split(out, L'\n')) {
        std::wstring line = Trim(raw);
        if (!line.empty() && line.rfind(L"LEVEL\t", 0) != 0 && line.rfind(L"MINE\t", 0) != 0) said = line;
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
    ofn.lpstrFilter = L"Level files (*.vpp_pc, *.zip)\0*.vpp_pc;*.zip\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = ARRAYSIZE(file);
    ofn.lpstrTitle = L"Install a level";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;
    g.status = L"INSTALLING...";
    RunLevels(kWorkChange, L"add " + QuoteArg(file));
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

// Text over several lines, broken at words, in a smaller size of its font if it needs one to fit (down to 9 pixels);
// with `scroll`, drawn that many pixels up instead (and clipped to its place), for text longer than its place.
// Returns how tall it is in all.
int Paragraph(HDC dc, const std::wstring& text, RECT r, HFONT font, COLORREF colour, int scroll = -1) {
    HFONT fitted = nullptr;
    SelectObject(dc, font);
    const UINT format = DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;
    RECT need{0, 0, r.right - r.left, 0};
    DrawTextW(dc, text.c_str(), -1, &need, format | DT_CALCRECT);
    if (scroll < 0 && need.bottom > r.bottom - r.top) {
        LOGFONTW lf{};
        GetObjectW(font, sizeof(lf), &lf);
        for (LONG height = (lf.lfHeight < 0 ? -lf.lfHeight : lf.lfHeight) - 1; height >= 9; --height) {
            if (fitted) DeleteObject(fitted);
            lf.lfHeight = -height;
            fitted = CreateFontIndirectW(&lf);
            SelectObject(dc, fitted);
            need = RECT{0, 0, r.right - r.left, 0};
            DrawTextW(dc, text.c_str(), -1, &need, format | DT_CALCRECT);
            if (need.bottom <= r.bottom - r.top) break;
        }
    }
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
    RECT at = r;
    if (scroll > 0) at.top -= scroll;
    at.bottom = at.top + need.bottom;
    RECT shadow = at;
    OffsetRect(&shadow, 1, 1);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextW(dc, text.c_str(), -1, &shadow, format);
    SetTextColor(dc, colour);
    DrawTextW(dc, text.c_str(), -1, &at, format);
    RestoreDC(dc, saved);
    if (fitted) {
        SelectObject(dc, font);
        DeleteObject(fitted);
    }
    return need.bottom;
}

void Frame(HDC dc, const RECT& r, COLORREF colour) {
    HBRUSH brush = CreateSolidBrush(colour);
    FrameRect(dc, &r, brush);
    DeleteObject(brush);
}

// Where a list is: a thin bar on the right of it.
void ScrollBar(HDC dc, int right, int top, int bottom, int first, int shown, int all) {
    if (all <= shown) return;
    const int barTop = top + (bottom - top) * first / all, barBottom = top + (bottom - top) * (first + shown) / all;
    Fill(dc, RECT{right - 3, top, right - 1, bottom}, RGB(40, 50, 60));
    Fill(dc, RECT{right - 4, barTop, right, barBottom}, kAccentDim);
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
    MenuItem(dc, y, L"SETTINGS", L"", kOpenSettings, true, L"The game's folder, memory, updates, every mod's settings, logs");
}

// "UPDATE AVAILABLE" under RFA-Mod's version, top left, on every page but the update's own.
void UpdateNotice(HDC dc) {
    if (!g.release.newer || g.page == Page::Update) return;
    RECT r{8, 26, 300, 48};
    int item = Add(r, kUpdateNotice, 0, true, L"RFA-Mod " + g.release.tag + L" is out: see what's new and download it");
    Shade(dc, r, kAccent, Hot(item) ? 110 : 55);
    Frame(dc, r, Hot(item) ? kTextHot : kAccent);
    Text(dc, L"UPDATE AVAILABLE: " + Upper(g.release.tag) + L"  \x203A", RECT{r.left + 8, r.top, r.right - 6, r.bottom}, g.normal,
         Hot(item) ? kTextHot : kText);
}

// The tip of what the pointer is on, in a box over the picture's left, for the pages whose tips are long.
void TipBox(HDC dc, const std::wstring& tip) {
    if (tip.empty()) return;
    RECT box{12, kPanel.top, kPanel.left - 12, kPanel.bottom};
    if (box.right - box.left < 120) return;
    Shade(dc, box, RGB(0, 0, 0), 185);
    Fill(dc, RECT{box.right - 1, box.top, box.right, box.bottom}, kAccentDim);
    Paragraph(dc, tip, RECT{box.left + 12, box.top + 10, box.right - 12, box.bottom - 10}, g.normal, kText);
}

void DrawMods(HDC dc) {
    Heading(dc, L"MODS");
    const int rowHeight = 21, top = kPanel.top + 44, rows = (kPanel.bottom - 40 - top) / rowHeight;
    g.modScroll = std::max(0, std::min(g.modScroll, static_cast<int>(g.mods.size()) - rows));
    for (int i = 0; i < rows && g.modScroll + i < static_cast<int>(g.mods.size()); ++i) {
        const ModSwitch& m = g.mods[g.modScroll + i];
        std::wstring label = Upper(m.key);
        std::replace(label.begin(), label.end(), L'_', L' ');
        const int section = SectionOf(m.key);
        const RECT row{kPanel.left + 8, top + i * rowHeight, kPanel.right - 14, top + (i + 1) * rowHeight};
        SmallItem(dc, RECT{row.left, row.top, section >= 0 ? row.right - 30 : row.right, row.bottom}, label, kModSwitch,
                  g.modScroll + i, m.on ? 1 : 0, true, m.what.empty() ? m.key : m.what);
        if (section >= 0) {  // > : its settings
            RECT arrow{row.right - 28, row.top + 1, row.right, row.bottom - 1};
            int item = Add(arrow, kModSettings, section, true, L"Its settings: " + g.sections[section].title);
            if (Hot(item)) Shade(dc, arrow, kAccent, 70);
            Text(dc, L"\x203A", arrow, g.big, Hot(item) ? kTextHot : kAccent, DT_CENTER);
        }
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
    Button(dc, RECT{kPanel.left + 12, kPanel.bottom - 30, kPanel.left + 120, kPanel.bottom - 8}, L"ALL SETTINGS", kAllSettings, true,
           L"Every mod's settings, and RFA-Mod's own");
    BackButton(dc);
}

void DrawAllSettings(HDC dc) {
    Heading(dc, L"MOD SETTINGS");
    const int rowHeight = 22, top = kPanel.top + 44, rows = (kPanel.bottom - 40 - top) / rowHeight;
    const int all = static_cast<int>(g.sections.size());
    g.sectionsScroll = std::max(0, std::min(g.sectionsScroll, all - rows));
    for (int i = 0; i < rows && g.sectionsScroll + i < all; ++i) {
        const settings_page::Section& sec = g.sections[g.sectionsScroll + i];
        SmallItem(dc, RECT{kPanel.left + 8, top + i * rowHeight, kPanel.right - 14, top + (i + 1) * rowHeight},
                  settings_page::Words(sec.name), kSectionRow, g.sectionsScroll + i, -1, true, sec.title);
    }
    ScrollBar(dc, kPanel.right - 5, top, top + rows * rowHeight, g.sectionsScroll, rows, all);
    if (g.sections.empty()) Text(dc, L"NO SETTINGS IN RFA_MODS.INI", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
    Text(dc, L"SAVED AS YOU CHANGE THEM", RECT{kPanel.left + 16, kPanel.bottom - 30, kPanel.right - 96, kPanel.bottom - 8}, g.tiny, kAccentDim);
    BackButton(dc);
}

void DrawDropDown(HDC dc);

// One mod's settings, each as the control that fits it.
void DrawSection(HDC dc) {
    if (g.section < 0 || g.section >= static_cast<int>(g.sections.size())) return;
    settings_page::Section& sec = g.sections[g.section];
    Heading(dc, settings_page::Words(sec.name));
    const int rowHeight = 24, top = kPanel.top + 44, rows = (kPanel.bottom - 40 - top) / rowHeight;
    const int all = static_cast<int>(sec.settings.size());
    g.sectionScroll = std::max(0, std::min(g.sectionScroll, all - rows));
    const int labelRight = kPanel.left + 212, control = kPanel.left + 218, controlRight = kPanel.right - 14;
    for (int i = 0; i < rows && g.sectionScroll + i < all; ++i) {
        const int index = g.sectionScroll + i;
        settings_page::Setting& s = sec.settings[index];
        const RECT row{kPanel.left + 8, top + i * rowHeight, controlRight, top + (i + 1) * rowHeight};
        const int mid = (row.top + row.bottom) / 2;
        if (s.kind == settings_page::Kind::Heading) {
            Text(dc, Upper(s.key), RECT{row.left + 8, row.top + 4, row.right, row.bottom}, g.tiny, kAccent);
            Fill(dc, RECT{row.left + 8, row.bottom - 2, row.right, row.bottom - 1}, RGB(40, 60, 80));
            continue;
        }
        std::wstring tip = s.key + (s.what.empty() ? L"" : L": " + s.what) + (s.live ? L"\n\nChanges as you go while the game runs." : L"");
        const bool hotRow = g.hotIndex == index && ((g.hotAction >= kSettingSwitch && g.hotAction <= kSettingEdit) || g.hotAction == kSettingChoice);
        Text(dc, settings_page::Words(s.key), RECT{row.left + 8, row.top, labelRight, row.bottom}, g.normal, hotRow ? kTextHot : kText);
        switch (s.kind) {
        case settings_page::Kind::Switch: {
            const bool on = s.value == L"1";
            RECT r{control, row.top + 2, controlRight, row.bottom - 2};
            int item = Add(r, kSettingSwitch, index, true, tip);
            if (Hot(item)) Shade(dc, r, kAccent, 40);
            RECT b{control + 4, mid - 6, control + 16, mid + 6};
            Frame(dc, b, kAccent);
            if (on) Fill(dc, RECT{b.left + 3, b.top + 3, b.right - 3, b.bottom - 3}, kAccent);
            Text(dc, on ? L"ON" : L"OFF", RECT{control + 24, row.top, controlRight, row.bottom}, g.tiny, on ? kText : kTextOff);
            break;
        }
        case settings_page::Kind::Slider: {
            const double v = _wtof(s.value.c_str());
            const double t = (v - s.low) / (s.high - s.low);
            RECT track{control + 4, mid - 8, controlRight - 52, mid + 8};
            int item = Add(track, kSettingSlider, index, true, tip + L"\n\n" + settings_page::Format(s.low, s.decimals) + L" to " +
                                                              settings_page::Format(s.high, s.decimals) + L". Drag, or click the number to type one.");
            const int x = track.left + static_cast<int>((track.right - track.left) * std::max(0.0, std::min(1.0, t)));
            Fill(dc, RECT{track.left, mid - 1, track.right, mid + 1}, RGB(50, 64, 78));
            Fill(dc, RECT{track.left, mid - 1, x, mid + 1}, kAccent);
            Fill(dc, RECT{x - 3, mid - 7, x + 3, mid + 7}, Hot(item) || g.dragging == index ? kTextHot : kAccent);
            RECT number{controlRight - 48, row.top + 2, controlRight, row.bottom - 2};
            int edit = Add(number, kSettingEdit, index, true, tip);
            if (Hot(edit)) Shade(dc, number, kAccent, 50);
            Text(dc, s.value, number, g.tiny, Hot(edit) ? kTextHot : kText, DT_RIGHT);
            break;
        }
        case settings_page::Kind::Number: {
            RECT minus{control, row.top + 3, control + 22, row.bottom - 3};
            RECT plus{controlRight - 22, row.top + 3, controlRight, row.bottom - 3};
            RECT number{minus.right + 4, row.top + 2, plus.left - 4, row.bottom - 2};
            int m = Add(minus, kSettingMinus, index, true, tip);
            int p = Add(plus, kSettingPlus, index, true, tip);
            int e = Add(number, kSettingEdit, index, true, tip + L"\n\nClick the number to type one.");
            for (int k : {m, p}) {
                const RECT& r = g.items[k].rect;
                Shade(dc, r, Hot(k) ? kAccent : RGB(0, 0, 0), Hot(k) ? 90 : 110);
                Frame(dc, r, Hot(k) ? kTextHot : kAccentDim);
                Text(dc, k == m ? L"\x2212" : L"+", r, g.normal, Hot(k) ? kTextHot : kText, DT_CENTER);
            }
            if (Hot(e)) Shade(dc, number, kAccent, 50);
            Text(dc, s.value, number, g.normal, Hot(e) ? kTextHot : kText, DT_CENTER);
            break;
        }
        case settings_page::Kind::Choice: {  // a list: its value, and the arrow that opens its choices
            RECT r{control, row.top + 2, controlRight, row.bottom - 2};
            std::wstring choices = s.table.empty() ? L"" : L"\n\nIts choices are from the game's " + s.table + L".";
            int item = Add(r, kSettingChoice, index, true, tip + choices + L" Click to choose.");
            const bool open = g.drop == index;
            Shade(dc, r, Hot(item) || open ? kAccent : RGB(0, 0, 0), Hot(item) || open ? 60 : 90);
            Frame(dc, r, Hot(item) || open ? kTextHot : kAccentDim);
            Text(dc, s.value.empty() ? L"(NONE)" : s.value, RECT{r.left + 6, r.top, r.right - 18, r.bottom}, g.tiny,
                 s.value.empty() ? kTextOff : Hot(item) ? kTextHot : kText);
            Text(dc, open ? L"\x25B4" : L"\x25BE", RECT{r.right - 16, r.top, r.right - 2, r.bottom}, g.tiny, kAccent, DT_CENTER);
            break;
        }
        default: {  // text
            RECT r{control, row.top + 2, controlRight, row.bottom - 2};
            int item = Add(r, kSettingEdit, index, true, tip + L"\n\nClick to type.");
            Shade(dc, r, Hot(item) ? kAccent : RGB(0, 0, 0), Hot(item) ? 50 : 90);
            Frame(dc, r, Hot(item) ? kTextHot : RGB(50, 64, 78));
            Text(dc, s.value.empty() ? L"(EMPTY)" : s.value, RECT{r.left + 6, r.top, r.right - 4, r.bottom}, g.tiny,
                 s.value.empty() ? kTextOff : Hot(item) ? kTextHot : kText);
            break;
        }
        }
    }
    ScrollBar(dc, kPanel.right - 5, top, top + rows * rowHeight, g.sectionScroll, rows, all);
    Text(dc, L"SAVED AS YOU CHANGE THEM", RECT{kPanel.left + 16, kPanel.bottom - 30, kPanel.right - 96, kPanel.bottom - 8}, g.tiny, kAccentDim);
    BackButton(dc);
    DrawDropDown(dc);
}

// An open list's choices, over everything, under its setting (or over it, if there's no room under): a row each, ticked
// for those chosen; (NONE) first where empty is a choice; TYPE A NAME... last, for one the list hasn't.
void DrawDropDown(HDC dc) {
    if (g.drop < 0 || g.section < 0 || g.drop >= static_cast<int>(g.sections[g.section].settings.size())) return;
    const settings_page::Setting& s = g.sections[g.section].settings[g.drop];
    std::vector<Choice> choices = ChoicesOf(s);
    if (s.none) choices.insert(choices.begin(), Choice{L"", L""});
    const std::wstring key = s.table.empty() ? L"" : TableKey(s);
    const bool reading = !key.empty() && !g.tables.count(key) && !g.tableErrors.count(key);
    std::wstring note = reading ? L"READING THE GAME'S " + Upper(s.table) + L"..." : g.tableErrors.count(key) ? Upper(g.tableErrors[key]) : L"";
    const int rowHeight = 20, shown = std::min(10, static_cast<int>(choices.size()) + 1 + (note.empty() ? 0 : 1));
    const int width = 230;
    RECT box{g.dropAnchor.right - width, g.dropAnchor.bottom + 1, g.dropAnchor.right, g.dropAnchor.bottom + 1 + shown * rowHeight + 4};
    if (box.bottom > kHeight - 30) OffsetRect(&box, 0, -(box.bottom - box.top) - (g.dropAnchor.bottom - g.dropAnchor.top) - 2);
    if (box.top < 4) OffsetRect(&box, 0, 4 - box.top);
    Fill(dc, box, RGB(8, 14, 20));
    Frame(dc, box, kAccent);
    const std::vector<std::wstring> chosen = settings_page::Values(s.value);
    const int listRows = shown - 1 - (note.empty() ? 0 : 1);
    const int all = static_cast<int>(choices.size());
    g.dropScroll = std::max(0, std::min(g.dropScroll, all - listRows));
    int y = box.top + 2;
    if (!note.empty()) {
        Text(dc, note, RECT{box.left + 8, y, box.right - 8, y + rowHeight}, g.tiny, kTextOff);
        y += rowHeight;
    }
    for (int i = 0; i < listRows && g.dropScroll + i < all; ++i) {
        const Choice& c = choices[g.dropScroll + i];
        RECT r{box.left + 2, y, box.right - 8, y + rowHeight};
        const bool on = c.value.empty() ? s.value.empty() : s.multi ? Has(chosen, c.value) : _wcsicmp(s.value.c_str(), c.value.c_str()) == 0;
        int item = Add(r, kDropOption, g.dropScroll + i, true, c.value.empty() ? L"None" : c.display.empty() ? c.value : c.value + L": " + c.display);
        if (Hot(item)) Shade(dc, r, kAccent, 70);
        int x = r.left + 6;
        if (s.multi && !c.value.empty()) {
            RECT b{x, (r.top + r.bottom) / 2 - 5, x + 10, (r.top + r.bottom) / 2 + 5};
            Frame(dc, b, kAccent);
            if (on) Fill(dc, RECT{b.left + 2, b.top + 2, b.right - 2, b.bottom - 2}, kAccent);
            x += 16;
        } else if (on) {
            Fill(dc, RECT{r.left, r.top + 3, r.left + 3, r.bottom - 3}, kAccent);
        }
        std::wstring label = c.value.empty() ? L"(NONE)" : c.display.empty() ? c.value : c.value + L"  \x00B7  " + c.display;
        Text(dc, label, RECT{x, r.top, r.right - 4, r.bottom}, g.tiny, on || Hot(item) ? kTextHot : kText);
        y += rowHeight;
    }
    RECT type{box.left + 2, y, box.right - 8, y + rowHeight};
    int item = Add(type, kDropType, 0, true, L"Type a name the list hasn't");
    if (Hot(item)) Shade(dc, type, kAccent, 70);
    Text(dc, L"TYPE A NAME...", RECT{type.left + 6, type.top, type.right - 4, type.bottom}, g.tiny, kAccentDim);
    ScrollBar(dc, box.right - 3, box.top + 2 + (note.empty() ? 0 : rowHeight), box.top + 2 + (shown - 1) * rowHeight, g.dropScroll, listRows, all);
    // (Clicks anywhere else close it: the whole window is an item under it.)
}

void DrawUpdate(HDC dc) {
    const update::Release& r = g.release;
    if (g.checking && r.tag.empty()) {
        Heading(dc, L"UPDATES");
        Text(dc, L"ASKING GITHUB...", RECT{kPanel.left + 16, kPanel.top + 48, kPanel.right - 8, kPanel.top + 70}, g.normal, kTextOff);
        BackButton(dc);
        return;
    }
    if (r.tag.empty()) {
        Heading(dc, L"UPDATES");
        Paragraph(dc, L"Couldn't find out: " + (r.error.empty() ? std::wstring(L"no answer") : r.error) + L".",
                  RECT{kPanel.left + 16, kPanel.top + 48, kPanel.right - 12, kPanel.top + 120}, g.normal, kText);
        Button(dc, RECT{kPanel.left + 12, kPanel.bottom - 30, kPanel.left + 112, kPanel.bottom - 8}, L"TRY AGAIN", kCheckNow);
        BackButton(dc);
        return;
    }
    Heading(dc, r.newer ? L"UPDATE: " + Upper(r.tag) : g.versionTag.empty() ? L"NEWEST: " + Upper(r.tag) : L"UP TO DATE");
    std::wstring about = Upper(r.title) + L"  \x00B7  " + r.date;
    if (r.zipSize) about += L"  \x00B7  " + std::to_wstring((r.zipSize + 524288) / 1048576) + L" MB";
    Text(dc, about, RECT{kPanel.left + 16, kPanel.top + 42, kPanel.right - 12, kPanel.top + 60}, g.tiny, kAccentDim);
    std::wstring yours = g.versionTag.empty() ? L"YOURS IS A BUILD OF YOUR OWN (NO VERSION.TXT)" : L"YOURS: " + Upper(g.versionTag);
    Text(dc, yours, RECT{kPanel.left + 16, kPanel.top + 58, kPanel.right - 12, kPanel.top + 76}, g.tiny, kTextOff);
    RECT notes{kPanel.left + 16, kPanel.top + 82, kPanel.right - 14, kPanel.bottom - 64};
    std::wstring text = r.notes.empty() ? L"(No notes with this release.)" : r.notes;
    if (!g.downloaded.empty())
        text = L"Downloaded to " + g.downloaded + L".\n\nTo update: close this launcher and the game, then unzip it over RFA-Mod's folder, "
               L"except your own rfa_mods.ini and console.ini (don't replace those: the launcher adds the new settings to them from "
               L"defaults\\ when it next starts).\n\n" + text;
    const int tall = Paragraph(dc, text, notes, g.tiny, kText, std::max(0, g.notesScroll));
    g.notesScroll = std::max(0, std::min(g.notesScroll, tall - static_cast<int>(notes.bottom - notes.top)));
    ScrollBar(dc, kPanel.right - 5, notes.top, notes.bottom, g.notesScroll, notes.bottom - notes.top, std::max(tall, 1));
    const int by = kPanel.bottom - 56;
    if (!g.downloaded.empty())
        Button(dc, RECT{kPanel.left + 12, by, kPanel.left + 132, by + 22}, L"SHOW THE ZIP", kShowDownload, true, g.downloaded);
    else
        Button(dc, RECT{kPanel.left + 12, by, kPanel.left + 132, by + 22}, g.downloading ? L"DOWNLOADING..." : L"DOWNLOAD", kDownloadUpdate,
               !r.zip.empty() && !g.downloading, r.zip.empty() ? L"This release has no zip to download" : L"Download " + r.zipName + L" into Downloads");
    Button(dc, RECT{kPanel.left + 136, by, kPanel.left + 256, by + 22}, L"RELEASE PAGE", kReleasePage, true, r.page);
    Button(dc, RECT{kPanel.left + 12, kPanel.bottom - 30, kPanel.left + 132, kPanel.bottom - 8}, L"CHECK AGAIN", kCheckNow, !g.checking);
    BackButton(dc);
}

// "2/3" as words: PLAYABLE, NOT PLAYED, 2 OF 3 PLAYED.
std::wstring PlaysText(const std::wstring& plays) {
    size_t slash = plays.find(L'/');
    if (slash == std::wstring::npos) return plays;
    std::wstring played = plays.substr(0, slash), all = plays.substr(slash + 1);
    if (all == L"0") return L"NO MISSIONS";
    return played == all ? L"PLAYABLE" : played == L"0" ? L"NOT PLAYED" : played + L" OF " + all + L" PLAYED";
}

// A picture file (a level's .png) read through Windows' own decoders (WIC), made to fit in width x height (keeping
// its shape) as a premultiplied 32-bit DIB for AlphaBlend; null if it can't be read. The class and the pixel
// format's ids are spelled out here, so no import library beyond ole32 is needed.
constexpr CLSID kWicFactory = {0xCACAF262, 0x9370, 0x4615, {0xA1, 0x3B, 0x9F, 0x55, 0x39, 0xDA, 0x4C, 0x0A}};
constexpr GUID kWicPremultipliedBgra = {0x6FDDC324, 0x4E03, 0x4BFE, {0xB1, 0x85, 0x3D, 0x77, 0x76, 0x8D, 0xC9, 0x10}};
HBITMAP ReadPicture(const std::wstring& file, int width, int height, int& madeWidth, int& madeHeight) {
    madeWidth = madeHeight = 0;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HBITMAP made = nullptr;
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(CoCreateInstance(kWicFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), reinterpret_cast<void**>(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w > 0 && h > 0) {
        const double scale = std::min(static_cast<double>(width) / w, static_cast<double>(height) / h);
        const UINT tw = std::max(1u, static_cast<UINT>(w * scale + 0.5)), th = std::max(1u, static_cast<UINT>(h * scale + 0.5));
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(frame, tw, th, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(scaler, kWicPremultipliedBgra, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = static_cast<LONG>(tw);
            bi.bmiHeader.biHeight = -static_cast<LONG>(th);
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            void* bits = nullptr;
            made = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (made && FAILED(converter->CopyPixels(nullptr, tw * 4, tw * th * 4, static_cast<BYTE*>(bits)))) {
                DeleteObject(made);
                made = nullptr;
            }
            if (made) madeWidth = static_cast<int>(tw), madeHeight = static_cast<int>(th);
        }
    }
    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (SUCCEEDED(com)) CoUninitialize();
    return made;
}

// The picked level's picture, left of the list (over the figure), with its title and who made it under it.
void DrawLevelPreview(HDC dc) {
    const Level* l = g.levelPick >= 0 && g.levelPick < static_cast<int>(g.levels.size()) ? &g.levels[g.levelPick] : nullptr;
    const std::wstring file = l && !l->mine ? l->preview : L"";
    WIN32_FILE_ATTRIBUTE_DATA about{};
    const bool there = !file.empty() && GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &about);
    if (!there || _wcsicmp(file.c_str(), g.previewFile.c_str()) != 0 || CompareFileTime(&about.ftLastWriteTime, &g.previewTime) != 0) {
        if (g.preview) DeleteObject(g.preview);
        g.preview = there ? ReadPicture(file, 300, 169, g.previewWidth, g.previewHeight) : nullptr;
        g.previewFile = there ? file : L"";
        g.previewTime = there ? about.ftLastWriteTime : FILETIME{};
    }
    if (!g.preview) return;
    const RECT box{16, kPanel.top, 324, kPanel.top + 177 + 44};
    Shade(dc, box, RGB(0, 0, 0), 170);
    Fill(dc, RECT{box.left, box.top, box.right, box.top + 1}, kAccentDim);
    const int x = box.left + 4 + (300 - g.previewWidth) / 2, y = box.top + 4 + (169 - g.previewHeight) / 2;
    HDC pic = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(pic, g.preview);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(dc, x, y, g.previewWidth, g.previewHeight, pic, 0, 0, g.previewWidth, g.previewHeight, blend);
    SelectObject(pic, old);
    DeleteDC(pic);
    Text(dc, Upper(l->name), RECT{box.left + 8, box.top + 177, box.right - 8, box.top + 197}, g.normal, kTextHot);
    const std::wstring by = (l->author.empty() ? L"" : L"BY " + Upper(l->author)) + (l->version.empty() ? L"" : std::wstring(l->author.empty() ? L"" : L"  \x00B7  ") + L"V" + Upper(l->version));
    Text(dc, by.empty() ? Upper(l->place) : by, RECT{box.left + 8, box.top + 197, box.right - 8, box.top + 215}, g.tiny, kAccentDim);
}

size_t CountOf(const std::wstring& commas) { return commas.empty() ? 0 : std::count(commas.begin(), commas.end(), L',') + 1; }

// The levels in user_maps, then your own levels (made in the editor), with a heading over each; scrolled with the wheel.
void DrawLevels(HDC dc) {
    Heading(dc, L"CUSTOM LEVELS");
    DrawLevelPreview(dc);
    const int top = kPanel.top + 44, rowHeight = 34, headingHeight = 18;
    const bool have = !RfaLevels().empty();
    if (!have) {
        Text(dc, L"RFALEVELS.EXE ISN'T HERE", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
    } else if (!g.levelsRead) {
        Text(dc, L"READING...", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
    } else if (g.levels.empty()) {
        Text(dc, L"NONE YET", RECT{kPanel.left + 16, top, kPanel.right - 8, top + 24}, g.normal, kTextOff);
        Text(dc, L"PRESS ADD... TO INSTALL A LEVEL FILE", RECT{kPanel.left + 16, top + 22, kPanel.right - 8, top + 42}, g.tiny, kAccentDim);
    }
    // The list as drawn: headings (-1, -2) and rows (their index).
    std::vector<int> lines;
    bool packages = false, mine = false;
    for (int i = 0; i < static_cast<int>(g.levels.size()); ++i) {
        if (!g.levels[i].mine && !packages) lines.push_back(-1), packages = true;
        if (g.levels[i].mine && !mine) lines.push_back(-2), mine = true;
        lines.push_back(i);
    }
    const int bottom = kPanel.bottom - 64;
    g.levelScroll = std::max(0, std::min(g.levelScroll, static_cast<int>(lines.size()) - 1));
    int y = top;
    int shown = 0;
    for (size_t k = g.levelScroll; k < lines.size(); ++k) {
        const int line = lines[k];
        const int height = line < 0 ? headingHeight : rowHeight;
        if (y + height > bottom) break;
        ++shown;
        if (line < 0) {
            Text(dc, line == -1 ? L"INSTALLED" : L"MADE BY YOU", RECT{kPanel.left + 14, y, kPanel.right - 8, y + headingHeight - 2}, g.tiny, kAccent);
            Fill(dc, RECT{kPanel.left + 14, y + headingHeight - 3, kPanel.right - 14, y + headingHeight - 2}, RGB(40, 60, 80));
            y += headingHeight;
            continue;
        }
        const Level& l = g.levels[line];
        RECT r{kPanel.left + 8, y, kPanel.right - 8, y + rowHeight - 2};
        std::wstring tip = l.mine ? (l.missions.empty() ? L"" : L"Missions: " + l.missions) + (l.hubs.empty() ? L"" : std::wstring(l.missions.empty() ? L"" : L". ") + L"Hubs: " + l.hubs)
                                  : L"user_maps\\" + l.place + L"\\" + l.id + L".vpp_pc" + (l.author.empty() ? L"" : L", by " + l.author) +
                                        (l.why.empty() ? L"" : L". " + l.why);
        const bool dim = !l.mine && l.state != L"on";
        int item = Add(r, kLevelRow, line, !g.busy, tip);
        if (line == g.levelPick) Shade(dc, r, kAccent, 70);
        else if (Hot(item)) Shade(dc, r, kAccent, 35);
        if (line == g.levelPick) Fill(dc, RECT{r.left, r.top + 3, r.left + 3, r.bottom - 3}, kAccent);
        Text(dc, Upper(l.name), RECT{r.left + 10, r.top, r.right - 6, r.top + 19}, g.normal,
             line == g.levelPick || Hot(item) ? kTextHot : dim ? kTextOff : kText);
        std::wstring under;
        if (l.mine) {
            const size_t missions = CountOf(l.missions), hubs = CountOf(l.hubs);
            under = std::wstring(l.own ? L"YOUR LEVEL" : L"ON THE GAME'S LEVEL") + L"  \x00B7  " + std::to_wstring(missions) + (missions == 1 ? L" MISSION" : L" MISSIONS") +
                    (hubs ? L", " + std::to_wstring(hubs) + (hubs == 1 ? L" HUB" : L" HUBS") : L"") + L"  \x00B7  " + PlaysText(l.plays);
        } else if (l.state == L"refused") {
            under = L"REFUSED: " + Upper(l.why);
        } else if (l.state == L"replaced") {
            under = Upper(l.place) + L"  \x00B7  " + Upper(l.why);
        } else {
            under = Upper(l.place) + (l.built ? L" (FOLDER)" : L"") + (l.version.empty() ? L"" : L"  \x00B7  V" + Upper(l.version)) + L"  \x00B7  " +
                    (l.state == L"off" ? std::wstring(L"OFF")
                     : (l.place == L"ruin" || l.place == L"infestation") && PlaysText(l.plays) == L"NO MISSIONS" ? std::wstring(L"IN THE MODE'S MAP LIST")
                     : PlaysText(l.plays));
        }
        Text(dc, under, RECT{r.left + 10, r.top + 17, r.right - 6, r.bottom}, g.tiny, kAccentDim);
        y += rowHeight;
    }
    ScrollBar(dc, kPanel.right - 3, top, bottom, g.levelScroll, shown, static_cast<int>(lines.size()));
    const int by = kPanel.bottom - 56;
    const bool picked = g.levelPick >= 0 && g.levelPick < static_cast<int>(g.levels.size()) && !g.busy;
    const bool pickedMine = picked && g.levels[g.levelPick].mine;
    Button(dc, RECT{kPanel.left + 12, by, kPanel.left + 92, by + 22}, L"ADD...", kInstallLevel, have && !g.busy,
           L"Install a level file (.vpp_pc, or a .zip of them)");
    if (pickedMine) {
        const bool editor = !Editor(L"RfaEditor.exe").empty();
        Button(dc, RECT{kPanel.left + 96, by, kPanel.right - 12, by + 22}, L"EXPORT...", kExportLevel, editor,
               editor ? L"Make a file of it to share" : L"Exporting needs RFA-Mod's editor (editor\\RfaEditor.exe)");
    } else {
        const Level* l = picked ? &g.levels[g.levelPick] : nullptr;
        Button(dc, RECT{kPanel.left + 96, by, kPanel.right - 12, by + 22}, l && l->state == L"off" ? L"SWITCH ON" : L"SWITCH OFF", kLevelSwitch,
               have && l != nullptr, L"Keep it installed but out of the game, or back in");
        Button(dc, RECT{kPanel.left + 96, kPanel.bottom - 30, kPanel.left + 176, kPanel.bottom - 8}, L"REMOVE", kUninstallLevel,
               have && l != nullptr && !l->built,
               l && l->built ? L"Built from a folder in user_maps\\projects: move or delete that folder" : L"To the recycle bin");
    }
    Button(dc, RECT{kPanel.left + 12, kPanel.bottom - 30, kPanel.left + 92, kPanel.bottom - 8}, L"FOLDER", kLevelsFolder, true,
           L"Open the levels folder (user_maps). Ruin and Infestation maps show in those modes' map lists; missions under CUSTOM MISSIONS");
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
    y += 32;
    SmallItem(dc, RECT{kPanel.left + 8, y, w, y + 22}, L"CHECK FOR UPDATES", kCheckForUpdates, 0,
              rfa::IniInt(L"Launcher", L"CheckForUpdates", 1) ? 1 : 0, true,
              L"Ask GitHub (github.com/FragsAreUs/RFA-Mod) for a newer RFA-Mod each time the launcher opens");
    Button(dc, RECT{kPanel.left + 12, kPanel.bottom - 30, kPanel.left + 102, kPanel.bottom - 8}, L"CHECK NOW", kCheckNow, !g.checking,
           L"Ask GitHub for the newest RFA-Mod now");
    Button(dc, RECT{kPanel.left + 106, kPanel.bottom - 30, kPanel.left + 196, kPanel.bottom - 8}, L"MOD SETTINGS", kAllSettings, true,
           L"Every mod's settings, and RFA-Mod's own");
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
    kPanel = g.page == Page::Section || g.page == Page::Update ? kWidePanel : kNarrowPanel;
    Shade(dc, kPanel, RGB(0, 0, 0), g.page == Page::Section || g.page == Page::Update ? 175 : 150);
    Fill(dc, RECT{kPanel.left, kPanel.top, kPanel.left + 1, kPanel.bottom}, kAccentDim);

    switch (g.page) {
    case Page::Main: DrawMain(dc); break;
    case Page::Mods: DrawMods(dc); break;
    case Page::Levels: DrawLevels(dc); break;
    case Page::Settings: DrawSettings(dc); break;
    case Page::AllSettings: DrawAllSettings(dc); break;
    case Page::Section: DrawSection(dc); break;
    case Page::Update: DrawUpdate(dc); break;
    }
    UpdateNotice(dc);

    // Minimize and close, top right; the status line and RFA-Mod's version along the bottom.
    int minimize = Add(RECT{kWidth - 58, 4, kWidth - 32, 26}, kMinimize);
    int close = Add(RECT{kWidth - 30, 4, kWidth - 4, 26}, kClose);
    if (Hot(minimize)) Shade(dc, g.items[minimize].rect, kAccent, 80);
    if (Hot(close)) Shade(dc, g.items[close].rect, RGB(200, 40, 40), 160);
    Text(dc, L"\x2013", g.items[minimize].rect, g.normal, Hot(minimize) ? kTextHot : kText, DT_CENTER);
    Text(dc, L"\x00D7", g.items[close].rect, g.big, Hot(close) ? kTextHot : kText, DT_CENTER);

    // Something taking a while: the game's loading rings, where its own loading screen has them (bottom left).
    const bool loading = Loading();
    if (loading) {
        if (!g.spinning) g.spinStart = GetTickCount();
        DrawSpinner(dc, 70, 392);
    }
    if (loading != g.spinning) {
        g.spinning = loading;
        if (loading) SetTimer(g.hwnd, kSpinTimer, 33, nullptr);
        else KillTimer(g.hwnd, kSpinTimer);
    }

    // What the pointer is on: in the status line, or for the pages whose tips are long, in a box on the left.
    std::wstring status = g.status, tip;
    Action hotAction = kNone;
    if (g.hot >= 0 && g.hot < static_cast<int>(g.items.size())) tip = g.items[g.hot].tip, hotAction = g.items[g.hot].action;
    const bool longTips = g.page == Page::Mods || g.page == Page::AllSettings || g.page == Page::Section;
    if (longTips && hotAction != kNone && hotAction != kBack && hotAction != kUpdateNotice && hotAction != kAllSettings) TipBox(dc, tip);
    else if (!tip.empty()) status = tip;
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
    g.hotAction = kNone;
    g.hotIndex = -1;
    g.status.clear();
    EndEdit(true);
    g.drop = -1;
    if (page == Page::Mods || page == Page::AllSettings) ReadSections();
    if (page == Page::Mods) {
        ReadMods();
        g.status = L"FROM THE GAME'S NEXT START";
    }
    if (page == Page::Update) g.notesScroll = 0;
    if (page == Page::Levels) {
        g.levelsRead = false;
        RunLevels(kWorkList, L"list --plain");
    }
    Redraw();
}

// Starts the game on a thread of its own (so the rings turn while the mods load into it): kGameDone says when it
// has ended, or that it didn't start.
void Play(StartMode mode) {
    if (g.starting) return;
    g.starting = true;
    g.status = mode == StartMode::WithMods ? L"STARTING THE GAME WITH RFA-MOD..." : L"STARTING THE GAME...";
    Redraw();
    Game game = *g.game;
    HWND hwnd = g.hwnd;
    std::thread([game, mode, hwnd] {
        int code = StartGame(game, mode, hwnd);
        PostMessageW(hwnd, kGameDone, code < 0 ? 1 : 0, 0);
    }).detach();
}

void Do(const Item& item) {
    switch (item.action) {
    case kClose: DestroyWindow(g.hwnd); break;
    case kMinimize: ShowWindow(g.hwnd, SW_MINIMIZE); break;
    case kBack: ShowPage(g.page == Page::Section ? g.sectionFrom : Page::Main); break;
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
        if (g.levelPick >= 0 && !g.levels[g.levelPick].mine && !g.levels[g.levelPick].built) {
            const Level& l = g.levels[g.levelPick];
            if (MessageBoxW(g.hwnd, (L"Remove " + l.name + L" (user_maps\\" + l.place + L"\\" + l.id + L".vpp_pc) to the recycle bin?").c_str(),
                            L"Custom levels", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                g.status = L"REMOVING...";
                RunLevels(kWorkChange, L"remove " + QuoteArg(l.id));
            }
        }
        break;
    case kLevelSwitch:
        if (g.levelPick >= 0 && !g.levels[g.levelPick].mine) {
            const Level& l = g.levels[g.levelPick];
            const bool on = l.state == L"off";
            g.status = on ? L"SWITCHING IT ON..." : L"SWITCHING IT OFF...";
            RunLevels(kWorkChange, (on ? L"on " : L"off ") + QuoteArg(l.id));
        }
        break;
    case kLevelsFolder: {
        const std::wstring folder = rfa::RootDir() + L"\\user_maps";
        CreateDirectoryW(folder.c_str(), nullptr);
        CreateDirectoryW((folder + L"\\single").c_str(), nullptr);
        CreateDirectoryW((folder + L"\\ruin").c_str(), nullptr);
        CreateDirectoryW((folder + L"\\infestation").c_str(), nullptr);
        CreateDirectoryW((folder + L"\\projects").c_str(), nullptr);
        Open(folder, L"explore");
        break;
    }
    case kExportLevel:
        if (g.levelPick >= 0 && g.levels[g.levelPick].mine) {
            // The editor, with no window but its export's: RfaEditor.exe --export-level <level>.
            const std::wstring exe = Editor(L"RfaEditor.exe");
            const std::wstring args = L"--export-level " + QuoteArg(g.levels[g.levelPick].id);
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(g.hwnd, L"open", exe.c_str(), args.c_str(), ParentDir(exe).c_str(), SW_SHOWNORMAL)) <= 32)
                g.status = L"COULDN'T START THE EDITOR";
            else
                g.status = L"EXPORTING " + Upper(g.levels[g.levelPick].name) + L": THE EDITOR ASKS FOR ITS DETAILS";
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
    case kModSettings:
    case kSectionRow:
        if (g.sections.empty()) ReadSections();
        if (item.index < static_cast<int>(g.sections.size())) {
            const Page from = g.page;
            g.section = item.index;
            g.sectionScroll = 0;
            ShowPage(Page::Section);
            g.sectionFrom = from;
            ReadTables();
        }
        break;
    case kAllSettings: ShowPage(Page::AllSettings); break;
    case kSettingSwitch: {
        settings_page::Setting& s = g.sections[g.section].settings[item.index];
        WriteSetting(s, s.value == L"1" ? L"0" : L"1");
        break;
    }
    case kSettingMinus:
    case kSettingPlus: {
        settings_page::Setting& s = g.sections[g.section].settings[item.index];
        const double step = settings_page::Step(s);
        if (s.decimals == 0 && step < 1) s.decimals = 1;
        WriteSetting(s, Tidy(s, _wtof(s.value.c_str()) + (item.action == kSettingPlus ? step : -step)));
        break;
    }
    case kSettingEdit: StartEdit(item.index, item.rect); break;
    case kSettingChoice:
        if (g.drop == item.index) {
            g.drop = -1;
        } else {
            EndEdit(true);
            g.drop = item.index;
            g.dropScroll = 0;
            g.dropAnchor = item.rect;
            ReadTables();
            // Start the list at what's chosen.
            const settings_page::Setting& s = g.sections[g.section].settings[item.index];
            std::vector<Choice> choices = ChoicesOf(s);
            const std::vector<std::wstring> chosen = settings_page::Values(s.value);
            for (size_t i = 0; i < choices.size(); ++i)
                if (!chosen.empty() && _wcsicmp(choices[i].value.c_str(), chosen[0].c_str()) == 0) g.dropScroll = static_cast<int>(i) - 3 + (s.none ? 1 : 0);
        }
        break;
    case kDropOption:
        if (g.drop >= 0) {
            settings_page::Setting& s = g.sections[g.section].settings[g.drop];
            std::vector<Choice> choices = ChoicesOf(s);
            if (s.none) choices.insert(choices.begin(), Choice{L"", L""});
            if (item.index < static_cast<int>(choices.size())) {
                const std::wstring& picked = choices[item.index].value;
                if (!s.multi || picked.empty()) {
                    WriteSetting(s, picked);
                    g.drop = -1;
                } else {  // several: tick or untick it, the rest as they were
                    std::vector<std::wstring> values = settings_page::Values(s.value), kept;
                    bool had = false;
                    for (const std::wstring& v : values) {
                        if (_wcsicmp(v.c_str(), picked.c_str()) == 0) had = true;
                        else kept.push_back(v);
                    }
                    if (!had) kept.push_back(picked);
                    std::wstring joined;
                    for (const std::wstring& v : kept) joined += (joined.empty() ? L"" : L",") + v;
                    WriteSetting(s, joined);
                }
            }
        }
        break;
    case kDropType:
        if (g.drop >= 0) {
            const int index = g.drop;
            g.drop = -1;
            StartEdit(index, g.dropAnchor);
        }
        break;
    case kUpdateNotice: ShowPage(Page::Update); break;
    case kDownloadUpdate: DownloadUpdate(); break;
    case kReleasePage: Open(g.release.page.empty() ? update::kReleasesPage : g.release.page); break;
    case kShowDownload: ShellExecuteW(g.hwnd, nullptr, L"explorer.exe", (L"/select,\"" + g.downloaded + L"\"").c_str(), nullptr, SW_SHOWNORMAL); break;
    case kCheckForUpdates:
        WritePrivateProfileStringW(L"Launcher", L"CheckForUpdates", rfa::IniInt(L"Launcher", L"CheckForUpdates", 1) ? L"0" : L"1", Ini().c_str());
        break;
    case kCheckNow:
        g.release = update::Release();
        g.checked = false;
        CheckForUpdate();
        ShowPage(Page::Update);
        break;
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
    case WM_LBUTTONDOWN: {
        int at = ItemAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (at >= 0 && g.items[at].action == kSettingSlider) {
            EndEdit(true);
            g.dragging = g.items[at].index;
            SetCapture(hwnd);
            SendMessageW(hwnd, WM_MOUSEMOVE, wp, lp);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (g.dragging >= 0 && g.section >= 0) {  // a slider: its value follows the pointer
            for (const Item& item : g.items) {
                if (item.action != kSettingSlider || item.index != g.dragging) continue;
                settings_page::Setting& s = g.sections[g.section].settings[g.dragging];
                const double t = static_cast<double>(GET_X_LPARAM(lp) - item.rect.left) / (item.rect.right - item.rect.left);
                s.value = Tidy(s, s.low + std::max(0.0, std::min(1.0, t)) * (s.high - s.low));
                Redraw();
                break;
            }
            return 0;
        }
        if (!g.tracking) {
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd, 0};
            g.tracking = TrackMouseEvent(&t) != FALSE;
        }
        int hot = ItemAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (hot != g.hot) {
            g.hot = hot;
            g.hotAction = hot >= 0 ? g.items[hot].action : kNone;
            g.hotIndex = hot >= 0 ? g.items[hot].index : -1;
            Redraw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        g.tracking = msg == WM_NCMOUSEMOVE && g.tracking;
        if (g.hot != -1) {
            g.hot = -1;
            g.hotAction = kNone;
            g.hotIndex = -1;
            Redraw();
        }
        break;
    case WM_LBUTTONUP: {
        if (g.starting) return 0;  // the game is starting: nothing else meanwhile
        if (g.dragging >= 0) {  // let go of a slider: its value is saved
            ReleaseCapture();
            settings_page::Setting& s = g.sections[g.section].settings[g.dragging];
            g.dragging = -1;
            WriteSetting(s, s.value);
            Redraw();
            return 0;
        }
        int at = ItemAt(POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (at < 0 && g.drop >= 0) {
            g.drop = -1;
            Redraw();
            return 0;
        }
        if (at >= 0 && g.items[at].enabled) {
            Item item = g.items[at];  // (Do can redraw, which makes the items again)
            if (g.drop >= 0 && item.action != kDropOption && item.action != kDropType && item.action != kSettingChoice) {
                g.drop = -1;  // a click away from an open list closes it, and does nothing else
                Redraw();
                return 0;
            }
            if (item.action != kSettingSlider) Do(item);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        const int notches = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
        EndEdit(true);
        if (g.page == Page::Mods) g.modScroll -= notches * 3;
        if (g.page == Page::Levels) g.levelScroll -= notches * 2;
        if (g.page == Page::AllSettings) g.sectionsScroll -= notches * 3;
        if (g.page == Page::Section && g.drop >= 0) g.dropScroll -= notches * 3;
        else if (g.page == Page::Section) g.sectionScroll -= notches * 3;
        if (g.page == Page::Update) g.notesScroll = std::max(0, g.notesScroll - notches * 40);
        Redraw();
        return 0;
    }
    case WM_CTLCOLOREDIT: {  // the typing box: light on dark
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, kTextHot);
        SetBkColor(dc, RGB(12, 22, 32));
        if (!g.editBrush) g.editBrush = CreateSolidBrush(RGB(12, 22, 32));
        return reinterpret_cast<LRESULT>(g.editBrush);
    }
    case WM_TIMER:
        if (wp == kSpinTimer) Redraw();
        return 0;
    case kRingsMade:
        if (wp && LoadRings()) Redraw();
        return 0;
    case kGameDone:
        g.starting = false;
        if (wp) {  // it didn't start: said why; stay
            g.status.clear();
            ShowWindow(hwnd, SW_SHOW);
            Redraw();
        } else {
            DestroyWindow(hwnd);
        }
        return 0;
    case kNamesRead: {
        std::unique_ptr<TableNames> answer(reinterpret_cast<TableNames*>(lp));
        std::vector<Choice> names;
        for (const std::wstring& raw : Split(answer->output, L'\n')) {
            std::vector<std::wstring> f = Split(Trim(raw), L'\t');
            if (f.size() >= 2 && f[0] == L"NAME") names.push_back({f[1], f.size() > 2 ? f[2] : L""});
        }
        if (names.empty()) {
            std::wstring why = LastWords(answer->output);
            g.tableErrors[answer->key] = why.empty() ? L"no names in the game's table" : why;
            rfa::Log("Launcher: couldn't read %ls: %ls", answer->key.c_str(), answer->output.c_str());
        } else {
            g.tables[answer->key] = std::move(names);
        }
        Redraw();
        return 0;
    }
    case kEndEdit:
        EndEdit(wp != 0);
        Redraw();
        return 0;
    case kUpdateChecked: {
        std::unique_ptr<update::Release> release(reinterpret_cast<update::Release*>(lp));
        g.checking = false;
        g.checked = true;
        g.release = *release;
        if (!release->error.empty()) rfa::Log("Launcher: couldn't check for updates: %ls", release->error.c_str());
        else rfa::Log("Launcher: newest RFA-Mod %ls (this one %ls)%s", release->tag.c_str(), g.versionTag.empty() ? L"unknown" : g.versionTag.c_str(),
                      release->newer ? ": an update" : "");
        Redraw();
        return 0;
    }
    case kDownloadProgress: {
        const unsigned long long got = wp, total = static_cast<unsigned long long>(lp);
        wchar_t text[96];
        if (total) swprintf_s(text, L"DOWNLOADING: %.1f OF %.1f MB", got / 1024.0, total / 1024.0);
        else swprintf_s(text, L"DOWNLOADING: %.1f MB", got / 1024.0);
        g.status = text;
        Redraw();
        return 0;
    }
    case kDownloadDone: {
        std::unique_ptr<std::wstring> said(reinterpret_cast<std::wstring*>(lp));
        g.downloading = false;
        if (wp) {
            g.downloaded = *said;
            g.notesScroll = 0;
            g.status = L"DOWNLOADED: " + Upper(*said);
            rfa::Log("Launcher: downloaded %ls", said->c_str());
        } else {
            g.status = L"THE DOWNLOAD FAILED: " + Upper(*said);
        }
        Redraw();
        return 0;
    }
    case WM_CLOSE:
        if (g.starting) return 0;  // not while the mods are going into the game: it would be left half started
        break;
    case WM_KEYDOWN:
        if (g.starting) return 0;
        if (wp == VK_ESCAPE && g.drop >= 0) {
            g.drop = -1;
            Redraw();
        } else if (wp == VK_ESCAPE) {
            if (g.page == Page::Main) DestroyWindow(hwnd);
            else ShowPage(g.page == Page::Section ? g.sectionFrom : Page::Main);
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
    FreeLibrary(launcher);
}

int Run(HINSTANCE instance, Game& game) {
    g.game = &game;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ReadGameLauncher();
    // Its own icon (launcher.rc), big for Alt+Tab and Explorer, small for the title and taskbar.
    g.icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
    g.iconSmall = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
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
            size_t v = text.find(" v");
            if (v != std::string::npos && v < comma) g.versionTag = Trim(Utf8ToWide(text.substr(v + 1, comma - v - 1)));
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
    wc.hIconSm = g.iconSmall;
    wc.lpszClassName = L"RFAModLauncher";
    RegisterClassExW(&wc);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int x = work.left + (work.right - work.left - kWidth) / 2, y = work.top + (work.bottom - work.top - kHeight) / 2;
    g.hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"RFA-Mod: Red Faction: Armageddon", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                             x, y, kWidth, kHeight, nullptr, nullptr, instance, nullptr);
    if (!g.hwnd) return Fail(nullptr, L"Could not make the launcher's window, " + ErrorText(GetLastError()));
    if (g.icon) SendMessageW(g.hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g.icon));
    if (g.iconSmall) SendMessageW(g.hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g.iconSmall));
    if (game.dir.empty()) g.status = L"CHOOSE THE GAME'S FOLDER IN SETTINGS";
    ShowWindow(g.hwnd, SW_SHOW);
    SetForegroundWindow(g.hwnd);
    if (!LoadRings()) MakeRings();
    // A newer RFA-Mod? Asked each time (unless CheckForUpdates=0), for a release build (one with version.txt).
    if (rfa::IniInt(L"Launcher", L"CheckForUpdates", 1) && !g.versionTag.empty()) CheckForUpdate();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}

}  // namespace window
