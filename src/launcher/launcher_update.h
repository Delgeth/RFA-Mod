// The launcher's update checker: is there a newer RFA-Mod at https://github.com/FragsAreUs/RFA-Mod (its releases,
// prereleases included: RFA-Mod's are betas), and fetching it. Read by the window (launcher_window.h), which asks
// on a thread of its own: these block. Nothing here installs anything: the zip goes to Downloads.
// [Launcher] CheckForUpdates=0 in rfa_mods.ini stops the launcher asking GitHub at all.
#include <winhttp.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace update {

constexpr wchar_t kRepo[] = L"FragsAreUs/RFA-Mod";
constexpr wchar_t kReleasesPage[] = L"https://github.com/FragsAreUs/RFA-Mod/releases";

// ---- A little JSON reader: enough for GitHub's answers -----------------------------------------------------

struct Json {
    enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
    bool boolean = false;
    double number = 0;
    std::string text;  // UTF-8
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> fields;  // (a vector: it may hold Json before Json is complete)

    const Json& operator[](const char* name) const {
        static const Json none;
        for (const auto& field : fields)
            if (field.first == name) return field.second;
        return none;
    }
};

struct JsonReader {
    const std::string& s;
    size_t i = 0;
    bool ok = true;

    void Space() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool Take(char c) {
        Space();
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    }
    static void PutUtf8(std::string& out, unsigned code) {
        if (code < 0x80) out += static_cast<char>(code);
        else if (code < 0x800) out += static_cast<char>(0xC0 | (code >> 6)), out += static_cast<char>(0x80 | (code & 0x3F));
        else if (code < 0x10000)
            out += static_cast<char>(0xE0 | (code >> 12)), out += static_cast<char>(0x80 | ((code >> 6) & 0x3F)),
                out += static_cast<char>(0x80 | (code & 0x3F));
        else
            out += static_cast<char>(0xF0 | (code >> 18)), out += static_cast<char>(0x80 | ((code >> 12) & 0x3F)),
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F)), out += static_cast<char>(0x80 | (code & 0x3F));
    }
    unsigned Hex4() {
        unsigned v = 0;
        for (int k = 0; k < 4 && i < s.size(); ++k, ++i) {
            char c = s[i];
            v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
        }
        return v;
    }
    std::string Str() {
        std::string out;
        ++i;  // the opening quote
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                unsigned code = Hex4();
                if (code >= 0xD800 && code < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    unsigned low = Hex4();
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                }
                PutUtf8(out, code);
                break;
            }
            default: out += e;  // \" \\ \/
            }
        }
        ++i;  // the closing quote
        return out;
    }
    Json Value(int depth = 0) {
        Json v;
        Space();
        if (i >= s.size() || depth > 64) {
            ok = false;
            return v;
        }
        char c = s[i];
        if (c == '{') {
            v.kind = Json::Object;
            ++i;
            if (Take('}')) return v;
            do {
                Space();
                if (i >= s.size() || s[i] != '"') {
                    ok = false;
                    return v;
                }
                std::string name = Str();
                if (!Take(':')) {
                    ok = false;
                    return v;
                }
                Json field = Value(depth + 1);
                v.fields.emplace_back(std::move(name), std::move(field));
            } while (ok && Take(','));
            if (!Take('}')) ok = false;
        } else if (c == '[') {
            v.kind = Json::Array;
            ++i;
            if (Take(']')) return v;
            do v.items.push_back(Value(depth + 1));
            while (ok && Take(','));
            if (!Take(']')) ok = false;
        } else if (c == '"') {
            v.kind = Json::String;
            v.text = Str();
        } else if (s.compare(i, 4, "true") == 0) {
            v.kind = Json::Bool, v.boolean = true, i += 4;
        } else if (s.compare(i, 5, "false") == 0) {
            v.kind = Json::Bool, i += 5;
        } else if (s.compare(i, 4, "null") == 0) {
            i += 4;
        } else {
            size_t start = i;
            while (i < s.size() && (isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-' || s[i] == '+' || s[i] == '.' || s[i] == 'e' || s[i] == 'E')) ++i;
            if (i == start) {
                ok = false;
                return v;
            }
            v.kind = Json::Number;
            v.number = atof(s.substr(start, i - start).c_str());
        }
        return v;
    }
};

inline std::wstring Wide(const std::string& utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
    return w;
}

// ---- HTTP ---------------------------------------------------------------------------------------------------

struct Handle {
    HINTERNET h = nullptr;
    explicit Handle(HINTERNET handle) : h(handle) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

// Fetches a URL (following GitHub's redirects to its download servers): into `body`, or with `file` into that
// file, telling `progress` (bytes so far, of how many; 0 if not said) as it goes. False with `err` set.
inline bool Get(const std::wstring& url, std::string* body, const std::wstring& file, std::wstring& err,
                const std::function<void(unsigned long long, unsigned long long)>& progress = nullptr) {
    URL_COMPONENTS parts{sizeof(parts)};
    wchar_t host[256] = {}, path[2048] = {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = ARRAYSIZE(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = ARRAYSIZE(path);
    wchar_t extra[2048] = {};
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = ARRAYSIZE(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        err = L"not an address: " + url;
        return false;
    }
    Handle session(WinHttpOpen(L"RFAModLauncher", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) session.h = WinHttpOpen(L"RFAModLauncher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        err = L"couldn't use the internet (WinHTTP " + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    Handle connection(WinHttpConnect(session.h, host, parts.nPort, 0));
    std::wstring object = std::wstring(path) + extra;
    Handle request(connection.h ? WinHttpOpenRequest(connection.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                     parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                                : nullptr);
    if (!request.h) {
        err = L"couldn't reach " + std::wstring(host);
        return false;
    }
    const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\nX-GitHub-Api-Version: 2022-11-28";
    if (!WinHttpSendRequest(request.h, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        err = L"couldn't reach " + std::wstring(host) + L" (are you online? error " + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        err = std::wstring(host) + L" answered " + std::to_wstring(status) + (status == 403 ? L" (asked too often: try again in an hour)" : L"");
        return false;
    }
    unsigned long long total = 0;
    wchar_t length[32] = {};
    size = sizeof(length);
    if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &size, WINHTTP_NO_HEADER_INDEX))
        total = _wcstoui64(length, nullptr, 10);

    FILE* out = nullptr;
    const std::wstring partial = file + L".part";
    if (!file.empty() && (_wfopen_s(&out, partial.c_str(), L"wb") != 0 || !out)) {
        err = L"couldn't write " + partial;
        return false;
    }
    unsigned long long got = 0;
    std::vector<char> buffer(64 * 1024);
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.h, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            err = L"the download stopped (error " + std::to_wstring(GetLastError()) + L")";
            if (out) fclose(out), DeleteFileW(partial.c_str());
            return false;
        }
        if (!read) break;
        if (out) fwrite(buffer.data(), 1, read, out);
        else body->append(buffer.data(), read);
        got += read;
        if (progress) progress(got, total);
    }
    if (out) {
        fclose(out);
        if (!MoveFileExW(partial.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            err = L"couldn't write " + file;
            return false;
        }
    }
    return true;
}

// ---- Versions -----------------------------------------------------------------------------------------------

// "v0.5.8-beta" -> {0, 5, 8} and "beta".
struct Version {
    std::vector<int> numbers;
    std::wstring suffix;
    bool known = false;
};

inline Version Parse(std::wstring tag) {
    Version v;
    size_t i = 0;
    while (i < tag.size() && !iswdigit(tag[i])) ++i;  // "v", "RFA-Mod v"
    while (i < tag.size() && iswdigit(tag[i])) {
        int n = 0;
        while (i < tag.size() && iswdigit(tag[i])) n = n * 10 + (tag[i++] - L'0');
        v.numbers.push_back(n);
        v.known = true;
        if (i < tag.size() && tag[i] == L'.') ++i;
        else break;
    }
    if (i < tag.size() && (tag[i] == L'-' || tag[i] == L'+')) v.suffix = tag.substr(i + 1);
    for (auto& c : v.suffix) c = towlower(c);
    return v;
}

// Whether `a` is newer than `b`: higher numbers; with the same numbers, a release over a prerelease (no suffix
// over "beta"), else the suffix later in the alphabet and by its number (beta2 over beta).
inline bool Newer(const Version& a, const Version& b) {
    for (size_t k = 0; k < std::max(a.numbers.size(), b.numbers.size()); ++k) {
        int x = k < a.numbers.size() ? a.numbers[k] : 0, y = k < b.numbers.size() ? b.numbers[k] : 0;
        if (x != y) return x > y;
    }
    if (a.suffix.empty() != b.suffix.empty()) return a.suffix.empty();
    return a.suffix > b.suffix;
}

// ---- The newest release -------------------------------------------------------------------------------------

struct Release {
    bool newer = false;    // newer than this RFA-Mod
    std::wstring tag;      // v0.6.0-beta
    std::wstring title;    // its name on GitHub
    std::wstring date;     // 2026-12-20
    std::wstring notes;    // what's new (its description, Markdown marks taken out)
    std::wstring page;     // its page on GitHub
    std::wstring zip;      // the download for this kind of install (RFA-Mod, or the Runtime)
    std::wstring zipName;
    unsigned long long zipSize = 0;
    std::wstring error;    // why there's no answer
};

// Its description without the Markdown marks a reader doesn't need: headings' #, bold's **, list stars, code ticks.
inline std::wstring PlainNotes(const std::wstring& markdown) {
    std::wstring out, line;
    auto flush = [&] {
        size_t k = 0;
        while (k < line.size() && line[k] == L'#') ++k;
        std::wstring rest = line.substr(k);
        if (rest.size() > 1 && (rest[0] == L'*' || rest[0] == L'-') && rest[1] == L' ') rest = L"\x2022" + rest.substr(1);
        std::wstring clean;
        for (size_t j = 0; j < rest.size(); ++j) {
            if (rest[j] == L'`' || rest[j] == L'\r') continue;
            if (rest[j] == L'*' && j + 1 < rest.size() && rest[j + 1] == L'*') {
                ++j;
                continue;
            }
            clean += rest[j];
        }
        while (!clean.empty() && clean[0] == L' ') clean.erase(0, 1);
        out += clean + L"\n";
        line.clear();
    };
    for (wchar_t c : markdown) {
        if (c == L'\n') flush();
        else line += c;
    }
    if (!line.empty()) flush();
    while (!out.empty() && (out.back() == L'\n' || out.back() == L' ')) out.pop_back();
    return out;
}

// Asks GitHub for the newest release (prereleases too) and whether it is newer than `current`. `runtime`: this is
// RFA-Mod Runtime, so its download is the Runtime's zip.
inline Release Check(const std::wstring& current, bool runtime) {
    Release r;
    std::string body;
    if (!Get(std::wstring(L"https://api.github.com/repos/") + kRepo + L"/releases?per_page=10", &body, L"", r.error)) return r;
    JsonReader reader{body};
    Json all = reader.Value();
    if (!reader.ok || all.kind != Json::Array) {
        r.error = L"GitHub's answer wasn't readable";
        return r;
    }
    const Json* newest = nullptr;
    for (const Json& release : all.items)
        if (!release["draft"].boolean) {
            newest = &release;
            break;
        }
    if (!newest) {
        r.error = L"there are no releases yet";
        return r;
    }
    r.tag = Wide((*newest)["tag_name"].text);
    r.title = Wide((*newest)["name"].text);
    if (r.title.empty()) r.title = r.tag;
    r.date = Wide((*newest)["published_at"].text).substr(0, 10);
    r.notes = PlainNotes(Wide((*newest)["body"].text));
    r.page = Wide((*newest)["html_url"].text);
    const Json* best = nullptr;
    for (const Json& asset : (*newest)["assets"].items) {
        std::wstring name = Wide(asset["name"].text);
        if (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".zip") != 0) continue;
        bool isRuntime = name.find(L"Runtime") != std::wstring::npos || name.find(L"runtime") != std::wstring::npos;
        if (isRuntime == runtime) {
            best = &asset;
            break;
        }
        if (!best) best = &asset;
    }
    if (best) {
        r.zip = Wide((*best)["browser_download_url"].text);
        r.zipName = Wide((*best)["name"].text);
        r.zipSize = static_cast<unsigned long long>((*best)["size"].number);
    }
    Version theirs = Parse(r.tag), ours = Parse(current);
    r.newer = theirs.known && ours.known && Newer(theirs, ours);
    return r;
}

}  // namespace update
