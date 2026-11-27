// Animations from a folder: every `.anim_pc` in `mods\animations\` is put in the game's animation library at its
// start, in place of the game's animation of that name (wherever the game keeps its own: anims.vpp_pc, a level's or a
// vehicle's .str2_pc container, the DLC's), or as a new animation when the game has none of that name. A part of
// rfa_qol.dll; [Mods] animations=0 turns it off. The Blender add-on's "Export to Game" writes here.
//
// The library (0x34C7570, 4500 places of 32 bytes: +0x0C flags, bit 0 "kept"; +0x18 the size, +0x1C the data) is
// emptied once, at the game's start (0x967B90, run once: 0xD89F00 from 0x967BD2), before the animation archives load
// (0x95DF70) and the sets that name them (0x96A9D0). Every way the game puts data in a place goes through 0xD8C000
// (place, data, size, keep): anims.vpp_pc's preload (0x8E800D, with the whole file, read into a 16-aligned buffer)
// and the containers' streaming alike. It leaves a place that is kept or already has data as it is; the streaming
// skips loading into a place that has data (0xD8C220), and the unloading (0xD8C120) skips kept places.
// So the call at 0x967BD2 is pointed here: the library is emptied as before, then each file of the folder is read
// into a 16-aligned buffer that is never freed, given a place by its name (0xD875F0: the place of that name, or a new
// one) and put there kept (0xD8C0F0 (name, data, size, keep): through 0xD8C000, which also resolves the file's own
// offsets). The game's own animation of that name then never loads over it.
//
// A new name plays only where an anim set names it (a state or action of a Skeleton_Set table, "name.animx"), as the
// game's own do: the editor's table editor makes those.
#define RFA_MOD_NAME "animations"
#include "rfa_mod.h"
#include "rfa_qol.h"

#include <malloc.h>
#include <cstring>
#include <string>

namespace animations {

namespace {

constexpr DWORD kEmptyLibraryCall = 0x967BD2;  // call 0xD89F00, in 0x967B90
constexpr DWORD kEmptyLibrary = 0xD89F00;
constexpr DWORD kFindAnimation = 0xD8C2C0;     // cdecl (name) -> place, or -1
constexpr DWORD kNewAnimation = 0xD875F0;      // cdecl (name) -> place (the one of that name, or a new one), or -1
constexpr DWORD kOverlayAnimation = 0xD8C0F0;  // cdecl (name, data, size, keep) -> place, or -1
constexpr size_t kLongestName = 58;            // "stem.anim"
constexpr DWORD kLargestFile = 64u << 20;

using EmptyLibraryFn = void(__cdecl*)();
using FindAnimationFn = int(__cdecl*)(const char* name);
using NewAnimationFn = int(__cdecl*)(const char* name);
using OverlayAnimationFn = int(__cdecl*)(const char* name, void* data, DWORD size, bool keep);

std::wstring Folder() { return rfa::RootDir() + L"\\mods\\animations"; }

// The whole file in a 16-aligned buffer (as the game reads them), or null.
void* ReadAnimation(const std::wstring& path, DWORD& size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER length{};
    void* data = nullptr;
    DWORD read = 0;
    if (GetFileSizeEx(file, &length) && length.QuadPart >= 0x30 && length.QuadPart <= kLargestFile &&
        (data = _aligned_malloc(static_cast<size_t>(length.QuadPart), 16)) != nullptr &&
        (!ReadFile(file, data, static_cast<DWORD>(length.QuadPart), &read, nullptr) || read != length.QuadPart)) {
        _aligned_free(data);
        data = nullptr;
    }
    CloseHandle(file);
    size = read;
    return data;
}

void LoadFolder() {
    const std::wstring folder = Folder();
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((folder + L"\\*.anim_pc").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) return;
    int replaced = 0, added = 0, failed = 0;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring stem = found.cFileName;
        stem.resize(stem.size() - 8);  // ".anim_pc"
        char name[kLongestName + 8] = {};
        const int length = WideCharToMultiByte(CP_ACP, 0, stem.c_str(), -1, name, sizeof(name) - 5, nullptr, nullptr);
        if (length <= 1 || length - 1 + 5 > static_cast<int>(kLongestName)) {
            rfa::Log("Animations: %ls is skipped: its name is longer than %u characters", found.cFileName, unsigned(kLongestName - 5));
            ++failed;
            continue;
        }
        for (char* c = name; *c; ++c) *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
        strcat_s(name, ".anim");
        DWORD size = 0;
        void* data = ReadAnimation(folder + L"\\" + found.cFileName, size);
        const BYTE* bytes = static_cast<const BYTE*>(data);
        if (!data || memcmp(bytes, "ANIM", 4) != 0 || bytes[4] != 10) {
            rfa::Log("Animations: %ls is skipped: it isn't an animation file (version 10) that could be read", found.cFileName);
            if (data) _aligned_free(data);
            ++failed;
            continue;
        }
        const bool had = reinterpret_cast<FindAnimationFn>(kFindAnimation)(name) != -1;
        if (reinterpret_cast<NewAnimationFn>(kNewAnimation)(name) == -1 ||
            reinterpret_cast<OverlayAnimationFn>(kOverlayAnimation)(name, data, size, true) == -1) {
            rfa::Log("Animations: %s has no place in the game's animation library (it holds 4500)", name);
            _aligned_free(data);
            ++failed;
            continue;
        }
        // The buffer stays the library's for as long as the game runs.
        rfa::LogDetail("Animations: %s (%lu bytes) %s", name, size, had ? "in place of the game's" : "added");
        ++(had ? replaced : added);
    } while (FindNextFileW(search, &found));
    FindClose(search);
    rfa::Log("Animations from %ls: %d in place of the game's, %d new%s", folder.c_str(), replaced, added,
             failed ? " (some skipped: see above)" : "");
}

// The list of animation set files (anim_set_filenames.xtbl) is read at start-up by 0x979C20 into an array on its
// stack, 32 bytes a name at ebp-0xB48, with room for 89 (up to ebp-0x28) and no check: a 90th name (a mod's own set,
// such as the Blender add-on's vehicle sets) runs over the function's locals, the set fails to open ("unable to
// open rfa_Z": the name overwritten by the count) and the game crashes soon after. The six places that index the
// array (lea r32,[ebp+idx*1-0xB48]) are pointed at an array of the mod's instead: lea r32,[idx+array], and a nop.
constexpr int kAnimSetFileSlots = 1024;
alignas(16) char g_animSetFiles[kAnimSetFileSlots][32];
struct AnimSetFileUse {
    DWORD at;
    BYTE modrm, sib;  // the lea's own (mod 10, rm 100: SIB with base ebp, index idx, scale 1)
};
constexpr AnimSetFileUse kAnimSetFileUses[] = {
    {0x979CEA, 0x84, 0x15}, {0x97A6A1, 0x94, 0x0D}, {0x97A6C6, 0x8C, 0x05},
    {0x97A719, 0x94, 0x0D}, {0x97A993, 0x94, 0x0D}, {0x97A9B8, 0x8C, 0x05},
};

void RoomForAnimSetFiles() {
    for (const AnimSetFileUse& use : kAnimSetFileUses) {
        const BYTE* code = reinterpret_cast<const BYTE*>(use.at);
        if (code[0] != 0x8D || code[1] != use.modrm || code[2] != use.sib || rfa::CodeValue(use.at + 3) != 0xFFFFF4B8u) {
            rfa::Log("Animation set files: the game's list isn't as expected at 0x%08lX; it keeps room for 89", use.at);
            return;
        }
    }
    for (const AnimSetFileUse& use : kAnimSetFileUses) {
        const BYTE reg = (use.modrm >> 3) & 7, index = (use.sib >> 3) & 7;
        BYTE code[7] = {0x8D, static_cast<BYTE>(0x80 | (reg << 3) | index), 0, 0, 0, 0, 0x90};
        const DWORD array = reinterpret_cast<DWORD>(&g_animSetFiles[0][0]);
        memcpy(code + 2, &array, 4);
        if (!rfa::PatchCode(reinterpret_cast<BYTE*>(use.at), code, sizeof(code))) {
            rfa::Log("Animation set files: couldn't change the game at 0x%08lX", use.at);
            return;
        }
    }
    rfa::Log("Animation set files: the game's list holds %d (its own 89)", kAnimSetFileSlots);
}

void __cdecl EmptyLibraryThenLoad() {
    reinterpret_cast<EmptyLibraryFn>(kEmptyLibrary)();
    LoadFolder();
}

}  // namespace

// ---- Live (the editor link: the Blender add-on's Push live) -----------------------------------------------
// editor_reload_anim <stem>: mods\animations\<stem>.anim_pc read again into the running game's library. A place
// holds its data while it is kept (+0x0C bit 0) or has data (+0x1C), so both are cleared first and the new file put
// there kept, as at the start (0xD8C000 resolves its offsets). The old buffer is never freed: whatever plays the
// clip now keeps its pointers into it, and the next play takes the new one.
//
// editor_reload_anim_table <stem>...: the triggers and sounds of anim_files.xtbl read again for those animations.
// At its start (0x979C20) each Anim_file gets a record (0x2597D30, 0x34 bytes each, the count at 0x25CD738):
// +0 its name, +8 its library place, +0x12 how many sounds, +0x28 where they are (16 bytes each, in 0x261D2D0, the
// next free at 0x2632188, no check of room); then its triggers are added to its place (0x97ACD0 (node, record):
// each through 0xD877B0 into the place's list, +0x10 how many, +0x14 where: 8 bytes each in 0x34BB9B8, the next free
// at 0x34C6D68, room for 0x1676, appended only when the place's are the last) and its sounds read (0x97B640 (node,
// record): appended at the next free, the count and where set). For each Anim_file of the table read again, its
// record is found by its place, the place's trigger count set to 0 and both read again: they go at the end of the
// lists (the old entries stay where they were, unused).
namespace {

constexpr DWORD kRecords = 0x2597D30, kRecordCount = 0x25CD738, kRecordSize = 0x34;
constexpr DWORD kSoundPool = 0x261D2D0, kSoundsUsed = 0x2632188;
constexpr DWORD kSoundRoom = (kSoundsUsed - kSoundPool) / 16;
constexpr DWORD kTriggersUsed = 0x34C6D68, kTriggerRoom = 0x1676;
constexpr DWORD kLibrary = 0x34C7570, kLibraryPlaces = 4500;
constexpr DWORD kReadTable = 0xC8C4D0;      // cdecl (file, 0, 1) -> document
constexpr DWORD kChild = 0xC8C710;          // cdecl (node, tag) -> node
constexpr DWORD kFirst = 0xC8F730;          // cdecl (node, tag) -> first child of that tag
constexpr DWORD kNext = 0xC8F780;           // cdecl (parent, child, tag) -> the next of that tag
constexpr DWORD kChildIfAny = 0xC8C7A0;    // cdecl (node, tag) -> node, or null (as the trigger and sound readers look)
constexpr DWORD kNextIfAny = 0xC8C7C0;     // cdecl (parent, child, tag) -> the next of that tag, or null
constexpr DWORD kAnimationFile = 0xC8D510;  // cdecl (node, "Animation") -> its Filename
constexpr DWORD kReleaseTable = 0xC8C700;   // cdecl (document)
constexpr DWORD kReadTriggers = 0x97ACD0, kReadSounds = 0x97B640;  // cdecl (Anim_file node, record)

using NodeFn = void*(__cdecl*)(void*, const char*);
using NextFn = void*(__cdecl*)(void*, void*, const char*);

BYTE* Place(int place) { return reinterpret_cast<BYTE*>(kLibrary + static_cast<DWORD>(place) * 32); }

void LibraryName(const char* file, char* name, size_t room) {  // "stem.animx" -> "stem.anim", lower case
    strncpy_s(name, room, file, _TRUNCATE);
    if (char* dot = strrchr(name, '.')) *dot = 0;
    for (char* c = name; *c; ++c) *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
    strcat_s(name, room, ".anim");
}

int GuardedOverlay(const char* name, void* data, DWORD size) {
    __try {
        int place = reinterpret_cast<FindAnimationFn>(kFindAnimation)(name);
        const bool had = place >= 0;
        if (!had) place = reinterpret_cast<NewAnimationFn>(kNewAnimation)(name);
        if (place < 0 || static_cast<DWORD>(place) >= kLibraryPlaces) return -1;
        BYTE* entry = Place(place);
        *reinterpret_cast<DWORD*>(entry + 0x0C) &= ~1u;
        *reinterpret_cast<void**>(entry + 0x1C) = nullptr;
        *reinterpret_cast<DWORD*>(entry + 0x18) = 0;
        if (reinterpret_cast<OverlayAnimationFn>(kOverlayAnimation)(name, data, size, true) < 0) return -1;
        return had ? 1 : 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}

struct TableResult { int read, named, triggers, sounds, missing, full; };

int CountSounds(void* node) {
    void* sounds = reinterpret_cast<NodeFn>(kChildIfAny)(node, "Sounds");
    int n = 0;
    if (sounds)
        for (void* s = reinterpret_cast<NodeFn>(kChildIfAny)(sounds, "Sound"); s; s = reinterpret_cast<NextFn>(kNextIfAny)(sounds, s, "Sound")) ++n;
    return n;
}

BYTE* RecordOf(int place) {
    const int count = *reinterpret_cast<int*>(kRecordCount);
    for (int i = 0; i < count; ++i) {
        BYTE* record = reinterpret_cast<BYTE*>(kRecords + static_cast<DWORD>(i) * kRecordSize);
        if (*reinterpret_cast<int*>(record + 8) == place) return record;
    }
    return nullptr;
}

// Is "stem.anim" one of the list's stems (space-separated, lower case, each without extension)?
bool Wanted(const char* list, const char* name) {
    const size_t stem = strlen(name) - 5;  // without ".anim"
    for (const char* p = list; *p;) {
        while (*p == ' ') ++p;
        const char* end = p;
        while (*end && *end != ' ') ++end;
        if (static_cast<size_t>(end - p) == stem && strncmp(p, name, stem) == 0) return true;
        p = end;
    }
    return false;
}

bool GuardedReloadTable(const char* list, TableResult& r) {
    __try {
        void* doc = reinterpret_cast<void*(__cdecl*)(const char*, int, int)>(kReadTable)("anim_files.xtbl", 0, 1);
        if (!doc) return false;
        void* files = reinterpret_cast<NodeFn>(kChild)(doc, "Files");
        if (files) files = reinterpret_cast<NodeFn>(kChild)(files, "Anim_files");
        for (void* node = files ? reinterpret_cast<NodeFn>(kFirst)(files, "Anim_file") : nullptr; node;
             node = reinterpret_cast<NextFn>(kNext)(files, node, "Anim_file")) {
            ++r.read;
            const char* file = static_cast<const char*>(reinterpret_cast<NodeFn>(kAnimationFile)(node, "Animation"));
            if (!file || !*file) continue;
            char name[96];
            LibraryName(file, name, sizeof(name));
            if (!Wanted(list, name)) continue;
            ++r.named;
            const int place = reinterpret_cast<FindAnimationFn>(kFindAnimation)(name);
            BYTE* record = place >= 0 ? RecordOf(place) : nullptr;
            if (!record) {
                ++r.missing;
                continue;
            }
            DWORD& triggers = *reinterpret_cast<DWORD*>(Place(place) + 0x10);
            if (reinterpret_cast<NodeFn>(kChildIfAny)(node, "Triggers") || triggers) {
                if (*reinterpret_cast<DWORD*>(kTriggersUsed) + 16 > kTriggerRoom) {
                    ++r.full;
                } else {
                    triggers = 0;  // read again at the end of the list
                    reinterpret_cast<void(__cdecl*)(void*, void*)>(kReadTriggers)(node, record);
                    ++r.triggers;
                }
            }
            const int sounds = CountSounds(node);
            if (sounds > 0 || record[0x12] != 0) {
                if (*reinterpret_cast<DWORD*>(kSoundsUsed) + static_cast<DWORD>(sounds) > kSoundRoom) {
                    ++r.full;
                } else {
                    reinterpret_cast<void(__cdecl*)(void*, void*)>(kReadSounds)(node, record);
                    ++r.sounds;
                }
            }
        }
        reinterpret_cast<void(__cdecl*)(void*)>(kReleaseTable)(doc);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

void ReloadClip(const char* stemIn) {
    std::string stem = stemIn;
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '\r')) stem.pop_back();
    if (stem.size() > 8 && _stricmp(stem.c_str() + stem.size() - 8, ".anim_pc") == 0) stem.resize(stem.size() - 8);
    if (stem.empty() || stem.size() + 5 > kLongestName) {
        rfa::Log("Editor link: editor_reload_anim needs the clip's name (up to %u characters)", unsigned(kLongestName - 5));
        return;
    }
    const std::wstring path = Folder() + L"\\" + std::wstring(stem.begin(), stem.end()) + L".anim_pc";
    DWORD size = 0;
    void* data = ReadAnimation(path, size);
    const BYTE* bytes = static_cast<const BYTE*>(data);
    if (!data || memcmp(bytes, "ANIM", 4) != 0 || bytes[4] != 10) {
        rfa::Log("Editor link: %ls isn't an animation file (version 10) that could be read", path.c_str());
        if (data) _aligned_free(data);
        return;
    }
    char name[kLongestName + 8];
    LibraryName((stem + ".anim_pc").c_str(), name, sizeof(name));
    const int result = GuardedOverlay(name, data, size);
    if (result < 0) {
        rfa::Log("Editor link: %s couldn't be put in the animation library%s", name, result == -2 ? " (the game's code faulted)" : "");
        _aligned_free(data);
        return;
    }
    rfa::Log("Editor link: %s read again (%lu bytes)%s", name, size, result == 2 ? ", new: it plays where an anim set names it" : "");
}

void ReloadTable(const char* names) {
    // Only the animations named: every re-read adds its triggers and sounds at the end of the game's lists, which
    // have room for a few thousand, so the whole table read again each time would soon fill them.
    std::string list;
    for (const char* c = names; *c; ++c) {
        const char ch = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
        list += (ch == '\r' || ch == '\t' || ch == ',') ? ' ' : ch;
    }
    for (size_t at; (at = list.find(".anim_pc")) != std::string::npos;) list.erase(at, 8);
    for (size_t at; (at = list.find(".animx")) != std::string::npos;) list.erase(at, 6);
    if (list.find_first_not_of(' ') == std::string::npos) {
        rfa::Log("Editor link: editor_reload_anim_table needs the names of the animations to read again");
        return;
    }
    TableResult r{};
    if (!GuardedReloadTable(list.c_str(), r)) {
        rfa::Log("Editor link: anim_files.xtbl couldn't be read again (or the game's code faulted); the game keeps what it had");
        return;
    }
    rfa::Log("Editor link: anim_files.xtbl read again: %d named entries (%d not among the game's animations), triggers of %d and sounds of %d set again%s",
             r.named, r.missing, r.triggers, r.sounds,
             r.full ? " (some left as they were: the game's lists are full; restart the game)" : "");
}

void Init() {
    RoomForAnimSetFiles();
    const BYTE* call = reinterpret_cast<const BYTE*>(kEmptyLibraryCall);
    if (call[0] != 0xE8 || kEmptyLibraryCall + 5 + rfa::CodeValue(kEmptyLibraryCall + 1) != kEmptyLibrary) {
        rfa::Log("Animations: the game's start isn't as expected; animations in mods\\animations aren't loaded");
        return;
    }
    BYTE code[5];
    rfa::MakeJump(code, call, reinterpret_cast<const void*>(&EmptyLibraryThenLoad));
    code[0] = 0xE8;  // a call, as it was
    if (!rfa::PatchCode(const_cast<BYTE*>(call), code, sizeof(code))) {
        rfa::Log("Animations: couldn't change the game's start; animations in mods\\animations aren't loaded");
        return;
    }
    rfa::LogDetail("Animations: the files in mods\\animations are loaded at the game's start");
}

}  // namespace animations
