// The launcher's MOD SETTINGS: every setting in rfa_mods.ini, read with the comments above it, so the window
// (launcher_window.h) can show each as the control that fits it:
//   a switch    a 0 or 1 whose comment says what 1 is ("1 = ...", "1 gives ...")
//   a slider    a number whose comment gives its range ("0-100", "30-170")
//   a number    any other number: - and + beside it, or typed
//   a list      a setting whose value is one of the game's names (or several, by commas): its choices are read
//               from the game's own tables (xtbl, through RfaLevels.exe) or, for keys, the names the mods know
//   text        anything else, typed
// Headings are the comments' "--- Sky" lines. Changes are written straight into rfa_mods.ini with
// WritePrivateProfileString, which keeps its comments. The [Mods] switches have their own page (MODS).
#include <cmath>
#include <cwctype>
#include <string>
#include <vector>

namespace settings_page {

enum class Kind { Heading, Switch, Slider, Number, Text, Choice };

struct Setting {
    Kind kind = Kind::Text;
    std::wstring key;    // as in the file; a heading's text
    std::wstring value;  // as in the file
    std::wstring what;   // its comment
    bool live = false;   // "(live)": changes while the game runs
    double low = 0, high = 0;
    int decimals = 0;    // shown with this many decimals
    // A list: its choices are the entries of one of the game's tables (`table`, only those with `filter`, as
    // "VehicleClass=Flyer"), after `fixed` ones; `multi`: several, by commas; `none`: empty is a choice.
    std::wstring table, filter;
    std::vector<std::wstring> fixed;
    bool multi = false, none = false;
};

// The keys the mods read by name ([GuerrillaKeys] and the keys like it): a letter, a digit, F1-F12, ...
inline std::vector<std::wstring> KeyNames(bool menuKey) {
    std::vector<std::wstring> keys;
    for (int i = 1; i <= 12; ++i) keys.push_back(L"F" + std::to_wstring(i));
    if (menuKey) {
        for (const wchar_t* k : {L"Insert", L"Home", L"End", L"PageUp", L"PageDown", L"Delete", L"Pause"}) keys.push_back(k);
    } else {
        for (const wchar_t* k : {L"Tab", L"Enter", L"Space", L"Backspace", L"PageUp", L"PageDown", L"Insert", L"Home", L"End", L"Up", L"Down",
                                 L"Left", L"Right", L"Shift", L"Ctrl", L"Alt", L"CapsLock"})
            keys.push_back(k);
    }
    for (wchar_t c = L'A'; c <= L'Z'; ++c) keys.push_back(std::wstring(1, c));
    for (wchar_t c = L'0'; c <= L'9'; ++c) keys.push_back(std::wstring(1, c));
    if (!menuKey) {
        for (int i = 0; i <= 9; ++i) keys.push_back(L"Num" + std::to_wstring(i));
        for (const wchar_t* k : {L"NumPlus", L"NumMinus", L"NumStar", L"NumSlash", L"NumDot", L"Minus", L"Equals", L"LeftBracket", L"RightBracket",
                                 L"Semicolon", L"Quote", L"Comma", L"Period", L"Slash", L"Backslash", L"Mouse3", L"Mouse4", L"Mouse5"})
            keys.push_back(k);
    }
    return keys;
}

struct Section {
    std::wstring name;   // as in the file: GuerrillaWorld
    std::wstring title;  // the comment over it: "guerrilla_world: the world ported from Red Faction: Guerrilla"
    std::vector<Setting> settings;
};

inline std::wstring Trim(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && iswspace(s[i])) ++i;
    return s.substr(i);
}

inline bool IsNumber(const std::wstring& s, int& decimals) {
    if (s.empty()) return false;
    size_t i = s[0] == L'-' ? 1 : 0, digits = 0;
    decimals = 0;
    bool dot = false;
    for (; i < s.size(); ++i) {
        if (iswdigit(s[i])) {
            ++digits;
            if (dot) ++decimals;
        } else if (s[i] == L'.' && !dot) {
            dot = true;
        } else {
            return false;
        }
    }
    return digits > 0;
}

// The first range a comment gives, "30-170", "0.5-4" or "0 to 255": two numbers with a dash between, or " to ".
inline bool RangeIn(const std::wstring& what, double& low, double& high, int& decimals) {
    for (size_t i = 0; i < what.size(); ++i) {
        if (!iswdigit(what[i]) || (i > 0 && (iswalnum(what[i - 1]) || what[i - 1] == L'.' || what[i - 1] == L'_'))) continue;
        size_t a = i;
        while (a < what.size() && (iswdigit(what[a]) || what[a] == L'.')) ++a;
        size_t gap = 1;  // "30-170", or "0 to 255"
        if (a < what.size() && what.compare(a, 4, L" to ") == 0) gap = 4;
        else if (a >= what.size() || what[a] != L'-') continue;
        if (a + gap >= what.size() || !iswdigit(what[a + gap])) continue;
        size_t b = a + gap;
        while (b < what.size() && (iswdigit(what[b]) || what[b] == L'.')) ++b;
        if (b < what.size() && (iswalpha(what[b]) || what[b] == L'_')) continue;  // "1-F12", "64-bit"
        std::wstring first = what.substr(i, a - i), second = what.substr(a + gap, b - a - gap);
        while (!second.empty() && second.back() == L'.') second.pop_back();
        while (!first.empty() && first.back() == L'.') first.pop_back();
        int d1 = 0, d2 = 0;
        if (!IsNumber(first, d1) || !IsNumber(second, d2)) continue;
        low = _wtof(first.c_str());
        high = _wtof(second.c_str());
        if (high <= low) continue;
        decimals = d1 > d2 ? d1 : d2;
        return true;
    }
    return false;
}

// Whether a comment is about an amount ("How strong ...", "... times this", "higher brighter"): its 1 is a size.
inline bool IsAmount(const std::wstring& what) {
    for (const wchar_t* word : {L"How ", L" times", L"strong", L"higher", L"thick"})
        if (what.find(word) != std::wstring::npos) return true;
    return false;
}

// Whether a 0-or-1 setting is a switch: a line of its comment starts "1 =", "1:" or "1 gives"; or the comment says
// "1 = ..." elsewhere, or names it "(Key=1)", and isn't about an amount ("How strong ...", "... times this", where 1
// is a size, not "on"); or it is one of the mods' Log switches (DriveLog, ...).
inline bool IsSwitch(const std::wstring& key, const std::vector<std::wstring>& lines, const std::wstring& what) {
    for (std::wstring line : lines) {
        if (line.rfind(L"(live)", 0) == 0) line = Trim(line.substr(6));
        if (line.size() >= 2 && line[0] == L'1' && (line[1] == L' ' || line[1] == L'=' || line[1] == L':')) return true;
    }
    if (key.size() > 3 && key.compare(key.size() - 3, 3, L"Log") == 0) return true;
    if (what.find(L"(" + key + L"=1)") != std::wstring::npos) return true;
    if (IsAmount(what)) return false;
    if (what.find(L"1, 2") != std::wstring::npos || what.find(L"2 =") != std::wstring::npos) return false;  // a choice of several (Monitor)
    for (const wchar_t* says : {L"1 =", L"0 ="})
        for (size_t at = what.find(says); at != std::wstring::npos; at = what.find(says, at + 1))
            if ((at == 0 || what[at - 1] == L' ') && (at < 2 || !iswdigit(what[at - 2]))) return true;
    return false;
}

inline std::wstring Join(const std::vector<std::wstring>& lines) {
    std::wstring all;
    for (const std::wstring& line : lines) {
        if (all.empty()) all = line;
        else if (!line.empty() && (line[0] == L' ' || all.back() == L'.' || all.back() == L':')) all += L" " + Trim(line);
        else all += L" " + line;
    }
    return all;
}

// "IgnoreFocusLoss" -> "IGNORE FOCUS LOSS", "HUDScale" -> "HUD SCALE", "guerrilla_world" -> "GUERRILLA WORLD".
inline std::wstring Words(const std::wstring& name) {
    std::wstring out;
    for (size_t i = 0; i < name.size(); ++i) {
        wchar_t c = name[i];
        if (c == L'_') {
            out += L' ';
            continue;
        }
        if (i > 0 && iswupper(c) &&
            (iswlower(name[i - 1]) || iswdigit(name[i - 1]) || (i + 1 < name.size() && iswlower(name[i + 1]) && iswupper(name[i - 1]))))
            out += L' ';
        out += towupper(c);
    }
    return out;
}

// Which settings are lists, and of what. (The settings file doesn't say in a way a program can read, so they are
// named here, from what each one's comment says it takes.)
inline void MakeList(const std::wstring& section, Setting& s) {
    auto is = [](const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; };
    if (is(s.key, L"Worlds") || is(s.key, L"TrafficWorlds")) {
        // The worlds by their level's name: the Guerrilla world (rfg) and the game's levels (its multiplayer and
        // Ruin maps, mp_levels.xtbl).
        s.kind = Kind::Choice;
        s.table = L"mp_levels.xtbl";
        s.fixed = {L"rfg"};
        s.multi = true;
        s.none = is(s.key, L"TrafficWorlds");
    } else if (is(section, L"GuerrillaVehicles") && is(s.key, L"FlyerControlsLike")) {
        s.kind = Kind::Choice;  // an Armageddon flyer, from vehicles.xtbl
        s.table = L"vehicles.xtbl";
        s.filter = L"VehicleClass=Flyer";
    } else if (is(section, L"GuerrillaVehicles") && is(s.key, L"TeleportInteractions")) {
        s.kind = Kind::Choice;  // vehicle interactions, from vehicle_interactions.xtbl
        s.table = L"vehicle_interactions.xtbl";
        s.multi = true;
        s.none = true;
    } else if (is(section, L"GuerrillaKeys") || (is(section, L"GuerrillaGear") && is(s.key, L"BackpackKey")) ||
               (is(section, L"GuerrillaHud") && is(s.key, L"MapKey"))) {
        s.kind = Kind::Choice;
        s.fixed = KeyNames(false);
        s.none = true;
    } else if (is(section, L"Loader") && is(s.key, L"MenuKey")) {
        s.kind = Kind::Choice;
        s.fixed = KeyNames(true);
        s.none = true;
    }
}

// The values of a list setting: "rfg,mp_inf01" -> {rfg, mp_inf01}.
inline std::vector<std::wstring> Values(const std::wstring& value) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= value.size()) {
        size_t comma = value.find(L',', start);
        if (comma == std::wstring::npos) comma = value.size();
        std::wstring one = Trim(value.substr(start, comma - start));
        if (!one.empty()) out.push_back(one);
        start = comma + 1;
    }
    return out;
}

// Reads every section but [Mods] from rfa_mods.ini (UTF-8 or the PC's code page; its text is ASCII).
inline std::vector<Section> Read(const std::wstring& path) {
    std::vector<Section> sections;
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || !file) return sections;
    std::string bytes;
    char chunk[8192];
    size_t got;
    while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0) bytes.append(chunk, got);
    fclose(file);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    std::wstring text(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), n);

    std::vector<std::wstring> comment;  // the comment lines since the last blank line or setting
    std::wstring title;                 // the last line of a "; ----" box: the next section's title
    Section* section = nullptr;
    bool skip = false;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(L'\n', start);
        if (end == std::wstring::npos) end = text.size();
        std::wstring line = Trim(text.substr(start, end - start));
        start = end + 1;
        if (line.empty()) {
            comment.clear();
            title.clear();
            continue;
        }
        if (line[0] == L';') {
            std::wstring words = line.substr(1);
            std::wstring trimmed = Trim(words);
            if (trimmed.rfind(L"----", 0) == 0 || trimmed.rfind(L"====", 0) == 0) {
                comment.clear();
                continue;
            }
            if (trimmed.rfind(L"---", 0) == 0) {  // "; --- Sky": a heading in the section
                std::wstring heading = Trim(trimmed.substr(3));
                if (section && !skip && !heading.empty()) section->settings.push_back({Kind::Heading, heading});
                comment.clear();
                continue;
            }
            // Continuation lines are indented ";     ..."; keep that so they join on.
            comment.push_back(words.size() > 1 && words[0] == L' ' && words[1] == L' ' ? L" " + trimmed : trimmed);
            if (!section || comment.size() == 1) title = trimmed;
            continue;
        }
        if (line[0] == L'[') {
            std::wstring name = line.substr(1, line.find(L']') - 1);
            skip = _wcsicmp(name.c_str(), L"Mods") == 0;
            // Its title: the comment box over it ("guerrilla_world: the world ported from ..."), unless that's just its name.
            sections.push_back({name, title.find(L' ') == std::wstring::npos ? Words(name) : title, {}});
            section = &sections.back();
            title.clear();
            comment.clear();
            continue;
        }
        size_t eq = line.find(L'=');
        if (!section || skip || eq == std::wstring::npos) continue;
        Setting s;
        s.key = Trim(line.substr(0, eq));
        s.value = Trim(line.substr(eq + 1));
        s.what = Join(comment);
        s.live = s.what.find(L"(live)") != std::wstring::npos;
        int decimals = 0;
        double low = 0, high = 0;
        int rangeDecimals = 0;
        if ((s.value == L"0" || s.value == L"1") && IsSwitch(s.key, comment, s.what)) {
            s.kind = Kind::Switch;
        } else if (IsNumber(s.value, decimals)) {
            s.decimals = decimals;
            if (RangeIn(s.what, low, high, rangeDecimals)) {
                double v = _wtof(s.value.c_str());
                if (v >= low && v <= high) {
                    s.kind = Kind::Slider;
                    s.low = low;
                    s.high = high;
                    s.decimals = decimals > rangeDecimals ? decimals : rangeDecimals;
                } else {
                    s.kind = Kind::Number;
                }
            } else {
                s.kind = Kind::Number;
                // An amount like "the sky's brightness times this" moves in tenths, not ones.
                if (decimals == 0 && IsAmount(s.what) && _wtof(s.value.c_str()) < 10) s.decimals = 1;
            }
        } else {
            s.kind = Kind::Text;
        }
        MakeList(section->name, s);
        section->settings.push_back(s);
        comment.clear();
        title.clear();
    }
    // Sections with nothing to show ([Mods], and any empty) go.
    std::vector<Section> shown;
    for (Section& s : sections) {
        bool any = false;
        for (const Setting& setting : s.settings) any = any || setting.kind != Kind::Heading;
        if (any) shown.push_back(std::move(s));
    }
    return shown;
}

// A number as the setting shows it: its decimals, no "-0".
inline std::wstring Format(double value, int decimals) {
    wchar_t buf[64];
    swprintf_s(buf, L"%.*f", decimals, value);
    std::wstring s = buf;
    if (s == L"-0" || (s.rfind(L"-0.", 0) == 0 && s.find_first_not_of(L"-0.") == std::wstring::npos)) s = s.substr(1);
    return s;
}

// The step - and + take: 1 for whole numbers, else one in the last decimal shown (at least 0.05, at most 0.1).
inline double Step(const Setting& s) {
    if (s.decimals <= 0) return 1;
    return s.decimals == 1 ? 0.1 : 0.05;
}

}  // namespace settings_page
