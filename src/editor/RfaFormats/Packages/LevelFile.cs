using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using RfaFormats.Missions;

namespace RfaFormats.Packages;

/// <summary>
/// RFAL v2 level packfiles (docs/rfal-2.md): a level is one packfile, &lt;zone&gt;.vpp_pc, its
/// own game files plus a few RFAL files named after it: &lt;name&gt;_info.json (<see cref="LevelInfo"/>), one JSON file per
/// mission, hub and sector (the mission builder's model), and PNG pictures. Players drop it in user_maps\single\
/// (<see cref="UserMaps"/>). A packfile of only missions, for the game's own levels, is named after its id.
/// </summary>
public static class LevelFile
{
    public const string FormatName = "rfal";
    /// <summary>The formatVersion this code writes.</summary>
    public const string WrittenVersion = "2.0";
    /// <summary>The newest major version this code reads.</summary>
    public const int ReadsMajor = 2;
    public const string Extension = ".vpp_pc";

    /// <summary>The features this runtime supports; a level requiring another is refused.</summary>
    public static readonly string[] Features = ["missions@1", "sectors@1", "media@1", "menu@1", "replacements@1", "tables@1", "strings@1", "settings@1"];

    // File roles of the core features.
    public const string RoleMission = "mission", RoleHub = "hub", RoleSector = "sector", RolePreview = "preview", RoleThumbnail = "thumbnail";
    // menu@1's (LevelMenu): rows of a table (of: the table), the strings, a picture's container (of: the picture).
    public const string RoleRows = "rows", RoleStrings = "strings", RoleImage = "image";
    // replacements@1: the level's own copy of one of the game's files (of: its name), used in place of the game's only
    // while that level is loaded (the loader's per-level replacements).
    public const string RoleReplacement = "replacement";
    // strings@1: text by key, in each language (<name>_text.json: key → language → text); a mission's, hub's or
    // sector's text that is "@key" is shown in the player's language ([Levels] Language in rfa_mods.ini, us to start).
    public const string RoleText = "text";
    // settings@1 (LevelSettings): what the level changes while it is loaded (<name>_settings.json): data only.
    public const string RoleSettings = "settings";

    /// <summary>The kinds of the game's files no level may replace (they change the game itself): tables, scripts, strings, interface documents.</summary>
    public static readonly string[] Unreplaceable = [".xtbl", ".lua", ".le_strings", ".vint_doc", ".dll", ".exe"];

    public static bool IsReplaceable(string name) =>
        name.Length > 0 && name.IndexOfAny(['/', '\\', ':']) < 0 && !name.Contains("..") &&
        !Unreplaceable.Any(e => name.EndsWith(e, StringComparison.OrdinalIgnoreCase));

    static readonly JsonSerializerOptions InfoJson = new()
    {
        WriteIndented = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };
    /// <summary>Missions, hubs and sectors as custom_missions.json has them (CustomMissionList's own settings), so nothing is lost between them.</summary>
    static readonly JsonSerializerOptions MissionJson = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    public static string InfoName(string packName) => packName + "_info.json";

    public static bool TryParseFormatVersion(string? text, out int major, out int minor)
    {
        major = minor = 0;
        string[] parts = (text ?? "").Split('.');
        return parts.Length == 2 && int.TryParse(parts[0], out major) && int.TryParse(parts[1], out minor) && major >= 0 && minor >= 0;
    }

    static string Sha256(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    public static byte[] InfoBytes(LevelInfo info) => Encoding.UTF8.GetBytes(JsonSerializer.Serialize(info, InfoJson));

    public static LevelInfo ParseInfo(byte[] data) =>
        JsonSerializer.Deserialize<LevelInfo>(data, InfoJson) ?? throw new InvalidDataException("its info file is empty");

    // ---- Writing ---------------------------------------------------------------------------------

    /// <summary>
    /// Writes a level packfile to <paramref name="path"/>: the level's archive (<paramref name="archiveSource"/>, a
    /// .vpp_pc on disk, copied and never changed; RFAL files an earlier export left in it are replaced) with the RFAL
    /// files added, or with no archive a missions-only packfile. Fills in the info's zone, files, preview and first
    /// mission. The path's file name must be the archive's (a level) or the id's (missions only).
    /// </summary>
    public static void Write(string path, LevelInfo info, string? archiveSource, CustomMissionList content,
                             IReadOnlyDictionary<string, byte[]> thumbnails, byte[]? preview, LevelMenu? menu = null,
                             IReadOnlyDictionary<string, byte[]>? replacements = null,
                             Dictionary<string, Dictionary<string, string>>? text = null, LevelSettings? settings = null)
    {
        if (settings is { IsEmpty: true }) settings = null;
        if (settings?.Problem() is { } settingsProblem) throw new InvalidOperationException("its settings: " + settingsProblem);
        if (settings != null && archiveSource == null) throw new InvalidOperationException("settings change a level of its own while it is loaded: they can only be shared with its level");
        if (replacements is { Count: 0 }) replacements = null;
        if (replacements != null && archiveSource == null) throw new InvalidOperationException("replacements are used while a level of its own is loaded: they can only be shared with its level");
        foreach (string replaced in replacements?.Keys ?? Enumerable.Empty<string>())
            if (!IsReplaceable(replaced)) throw new InvalidOperationException($"{replaced} can't be replaced by a level (tables, scripts and strings change the game itself)");
        if (menu != null && menu.IsEmpty) menu = null;
        if (menu?.Problem() is { } menuProblem) throw new InvalidOperationException("its menu: " + menuProblem);
        if (menu is { HasMenu: true } && archiveSource == null) throw new InvalidOperationException("a menu lists a level of its own: it can only be shared with its level");
        if (text is { Count: 0 }) text = null;
        string packName = Path.GetFileNameWithoutExtension(path);
        if (!path.EndsWith(Extension, StringComparison.OrdinalIgnoreCase)) throw new InvalidOperationException($"a level packfile is a {Extension} file");
        if (archiveSource != null)
        {
            string zone = Path.GetFileNameWithoutExtension(archiveSource);
            if (!packName.Equals(zone, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"the level's packfile must keep its archive's name, {zone}{Extension}: the game finds the level by it");
            info.Zone = zone;
        }
        else
        {
            info.Zone = null;
            if (content.Hubs.Count > 0 || content.Sectors.Count > 0)
                throw new InvalidOperationException("hubs and sectors live in the level's own zone: they can only be shared with a level of its own");
            if (!packName.Equals(LevelInfo.PackfileNameOf(info.Id), StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"a packfile of missions only is named after its id: {LevelInfo.PackfileNameOf(info.Id)}{Extension}");
        }
        if (menu?.Mode is { } listed) info.Mode = listed;
        else if (info.Mode is "ruin" or "infestation")
            throw new InvalidOperationException($"a {info.Mode} map needs a level of its own with its row in the {info.Mode} map list (the editor's New level makes one): " +
                                                "missions on another level are single-player (mode single), played under CUSTOM MISSIONS");
        if (content.Missions.Count == 0 && content.Hubs.Count == 0 && archiveSource == null)
            throw new InvalidOperationException("there are no missions to share");

        // The RFAL files, each listed in the info with its size and checksum.
        var files = new List<(string Name, byte[] Data)>();
        info.Files = [];
        void Add(string name, string role, byte[] data, string? of = null)
        {
            files.Add((name, data));
            info.Files.Add(new LevelFileEntry { Name = name, Role = role, Size = data.Length, Sha256 = Sha256(data), Of = of });
        }
        foreach (CustomMission m in content.Missions)
            Add($"{packName}_m_{m.Name}.json", RoleMission, Encoding.UTF8.GetBytes(JsonSerializer.Serialize(m, MissionJson)));
        foreach (MissionHub h in content.Hubs)
            Add($"{packName}_h_{h.Name}.json", RoleHub, Encoding.UTF8.GetBytes(JsonSerializer.Serialize(h, MissionJson)));
        foreach (MissionSector s in content.Sectors)
            Add($"{packName}_s_{s.Name}.json", RoleSector, Encoding.UTF8.GetBytes(JsonSerializer.Serialize(s, MissionJson)));
        foreach (var (owner, png) in thumbnails)
            Add($"{packName}_m_{owner}.png", RoleThumbnail, png, owner);
        if (menu != null)
        {
            foreach (var (table, rows) in menu.Rows)
                Add($"{packName}_rows_{Path.GetFileNameWithoutExtension(table)}.xtbl", RoleRows, Encoding.Latin1.GetBytes(rows), table);
            if (menu.Strings.Count > 0) Add($"{packName}_strings.json", RoleStrings, menu.StringsBytes());
            foreach (var (image, container) in menu.Images)
                Add($"{packName}_image_{image}.str2_pc", RoleImage, container, image);
        }
        if (text != null) Add($"{packName}_text.json", RoleText, JsonSerializer.SerializeToUtf8Bytes(text, MissionJson));
        if (settings != null) Add($"{packName}_settings.json", RoleSettings, settings.ToBytes());
        foreach (var (replaced, data) in replacements ?? new Dictionary<string, byte[]>())
            Add($"{packName}_r_{replaced}", RoleReplacement, data, replaced);
        info.Preview = null;
        if (preview != null)
        {
            Add($"{packName}_preview.png", RolePreview, preview);
            info.Preview = $"{packName}_preview.png";
        }
        if (info.FirstMission != null && !content.Missions.Any(m => m.Name.Equals(info.FirstMission, StringComparison.OrdinalIgnoreCase))
                                      && !content.Hubs.Any(h => h.Name.Equals(info.FirstMission, StringComparison.OrdinalIgnoreCase)))
            info.FirstMission = null;
        info.FirstMission ??= content.Hubs.Select(h => h.Name).Concat(content.Missions.Select(m => m.Name)).FirstOrDefault();
        var features = new List<string>();
        if (content.Missions.Count > 0 || content.Hubs.Count > 0) features.Add("missions@1");
        if (menu is { HasMenu: true }) features.Add("menu@1");
        if (menu is { HasTables: true }) features.Add("tables@1");
        if (replacements != null) features.Add("replacements@1");
        if (text != null) features.Add("strings@1");
        info.Requires ??= new LevelRequires();
        info.Requires.Features = [.. (info.Requires.Features ?? []).Where(f => f is not ("missions@1" or "menu@1" or "replacements@1" or "tables@1" or "strings@1")), .. features];
        if (info.Requires.Features.Count == 0) info.Requires.Features = null;
        if (info.Requires.Features == null && info.Requires.Levels is null or { Count: 0 }) info.Requires = null;
        var uses = new List<string>();
        if (content.Sectors.Count > 0) uses.Add("sectors@1");
        if (thumbnails.Count > 0 || preview != null) uses.Add("media@1");
        if (settings != null) uses.Add("settings@1");  // (a runtime without it plays the level as it is)
        info.Uses = [.. (info.Uses ?? []).Where(u => u is not ("sectors@1" or "media@1" or "settings@1")), .. uses];
        if (info.Uses.Count == 0) info.Uses = null;
        if (info.Problem() is { } problem) throw new InvalidOperationException("its details: " + problem);
        files.Add((InfoName(packName), InfoBytes(info)));

        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        string temp = path + ".new";
        try
        {
            if (archiveSource != null)
            {
                File.Copy(archiveSource, temp, overwrite: true);
                var changes = new Dictionary<string, byte[]?>(StringComparer.OrdinalIgnoreCase);
                // An earlier export's RFAL files, if the archive has them, go: the new ones replace them.
                Packfile before = Packfile.Open(temp);
                if (before.Find(InfoName(packName)) is { } oldInfo)
                {
                    try
                    {
                        foreach (LevelFileEntry f in ParseInfo(before.Read(oldInfo)).Files) changes[f.Name] = null;
                    }
                    catch (JsonException) { }
                }
                foreach (var (name, data) in files) changes[name] = data;
                Packfile.RewriteArchive(temp, changes);
            }
            else Packfile.Write(temp, files);
            File.Move(temp, path, overwrite: true);
        }
        finally
        {
            if (File.Exists(temp)) File.Delete(temp);
        }
    }

    // ---- Reading ---------------------------------------------------------------------------------

    /// <summary>A level packfile read: its info (null for a plain packfile with none) and what it carries.</summary>
    public sealed class Opened
    {
        public required string Name { get; init; }
        public LevelInfo? Info { get; init; }
        public CustomMissionList Content { get; init; } = new();
        /// <summary>Thumbnails by the mission or hub they are of.</summary>
        public Dictionary<string, byte[]> Thumbnails { get; init; } = new(StringComparer.OrdinalIgnoreCase);
        public byte[]? Preview { get; init; }
        /// <summary>Features it uses that this runtime ignores.</summary>
        public List<string> Ignored { get; init; } = [];
        /// <summary>Other mods it says it needs (mod.&lt;name&gt;@1), which aren't checked.</summary>
        public List<string> Mods { get; init; } = [];
        /// <summary>Its own copies of the game's files, by the name they replace (replacements@1), used while it is loaded.</summary>
        public Dictionary<string, byte[]> Replacements { get; init; } = new(StringComparer.OrdinalIgnoreCase);
        /// <summary>Its text by key and language (strings@1): "@key" in its missions is shown in the player's language.</summary>
        public Dictionary<string, Dictionary<string, string>> Text { get; init; } = new(StringComparer.OrdinalIgnoreCase);
        /// <summary>What lists it in its mode's map list (menu@1), or null.</summary>
        public LevelMenu? Menu { get; init; }
        /// <summary>What it changes while it is loaded (settings@1), or null.</summary>
        public LevelSettings? Settings { get; init; }
        public string Title => Info?.Title.Best() is { Length: > 0 } t ? t : Name;
    }

    /// <summary>
    /// Reads a level packfile's RFAL files, checked as the spec says: its info file's format, version and required
    /// features, and every listed file's size and checksum. Throws with why the level can't be used. A packfile with
    /// no info file is a plain level (Info null). <paramref name="withPictures"/>: read the PNGs too;
    /// <paramref name="withReplacements"/>: the replacements too (they can be large).
    /// </summary>
    public static Opened Read(string path, bool withPictures = false, bool withReplacements = false)
    {
        string packName = Path.GetFileNameWithoutExtension(path);
        Packfile pack = Packfile.Open(path);
        if (pack.FormatVersion != Packfile.Version) throw new InvalidDataException($"it is a version {pack.FormatVersion} packfile, not an Armageddon one (6)");
        if (pack.Find(InfoName(packName)) is not { } infoEntry) return new Opened { Name = packName };
        LevelInfo info;
        try { info = ParseInfo(pack.Read(infoEntry)); }
        catch (JsonException ex) { throw new InvalidDataException($"its info file isn't readable JSON ({ex.Message})"); }
        if (info.Problem() is { } problem) throw new InvalidDataException(problem);
        if (info.Zone != null && !info.Zone.Equals(packName, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"its zone is {info.Zone}, but the packfile is named {packName}: the game finds a level by its packfile's name");
        // mod.<name>@1: another mod it needs: said, not checked.
        var mods = info.RequiredFeatures.Where(f => f.StartsWith("mod.", StringComparison.Ordinal)).ToList();
        foreach (string feature in info.RequiredFeatures.Except(mods))
            if (!Features.Contains(feature, StringComparer.Ordinal))
                throw new InvalidDataException($"it needs {feature}, which this RFA-Mod doesn't have: update RFA-Mod");
        var ignored = (info.Uses ?? []).Where(u => !Features.Contains(u, StringComparer.Ordinal)).ToList();

        var content = new CustomMissionList();
        var thumbnails = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        byte[]? preview = null;
        var menu = new LevelMenu();
        var replacements = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        var text = new Dictionary<string, Dictionary<string, string>>(StringComparer.OrdinalIgnoreCase);
        LevelSettings? settings = null;
        foreach (LevelFileEntry f in info.Files)
        {
            bool picture = f.Role is RolePreview or RoleThumbnail;
            bool known = f.Role is RoleMission or RoleHub or RoleSector or RoleRows or RoleStrings or RoleImage or RoleReplacement or RoleText or RoleSettings || picture;
            if (!known || picture && !withPictures || f.Role == RoleReplacement && !withReplacements)
            {
                // Not read; still there, as listed.
                if (pack.Find(f.Name) == null) throw new InvalidDataException($"{f.Name} is missing");
                continue;
            }
            PackfileEntry entry = pack.Find(f.Name) ?? throw new InvalidDataException($"{f.Name} is missing");
            byte[] data = pack.Read(entry);
            if (data.Length != f.Size || Sha256(data) != f.Sha256.ToLowerInvariant()) throw new InvalidDataException($"{f.Name} is damaged (its size or checksum doesn't match)");
            try
            {
                switch (f.Role)
                {
                    case RoleMission:
                        content.Missions.Add(JsonSerializer.Deserialize<CustomMission>(data, MissionJson) ?? throw new InvalidDataException($"{f.Name} is empty"));
                        break;
                    case RoleHub:
                        content.Hubs.Add(JsonSerializer.Deserialize<MissionHub>(data, MissionJson) ?? throw new InvalidDataException($"{f.Name} is empty"));
                        break;
                    case RoleSector:
                        content.Sectors.Add(JsonSerializer.Deserialize<MissionSector>(data, MissionJson) ?? throw new InvalidDataException($"{f.Name} is empty"));
                        break;
                    case RoleThumbnail when f.Of != null:
                        thumbnails[f.Of] = data;
                        break;
                    case RolePreview:
                        preview = data;
                        break;
                    case RoleRows when f.Of != null:
                        menu.Rows[f.Of] = Encoding.Latin1.GetString(data);
                        break;
                    case RoleStrings:
                        menu.ReadStrings(data);
                        break;
                    case RoleImage when f.Of != null:
                        menu.Images[f.Of] = data;
                        break;
                    case RoleText:
                        foreach (var (key, texts) in JsonSerializer.Deserialize<Dictionary<string, Dictionary<string, string>>>(data, MissionJson) ?? [])
                            text[key] = new Dictionary<string, string>(texts, StringComparer.OrdinalIgnoreCase);
                        break;
                    case RoleSettings:
                        settings = LevelSettings.Parse(data);
                        break;
                    case RoleReplacement when f.Of != null:
                        if (!IsReplaceable(f.Of)) throw new InvalidDataException($"it replaces {f.Of}: a level can't replace the game's tables, scripts or strings");
                        if (info.Zone == null) throw new InvalidDataException("it replaces game files but has no level of its own to use them with");
                        replacements[f.Of] = data;
                        break;
                }
            }
            catch (JsonException ex) { throw new InvalidDataException($"{f.Name} isn't readable ({ex.Message})"); }
        }
        foreach (CustomMission m in content.Missions)
            if (m.Problem() is { } wrong) throw new InvalidDataException($"its mission {m.Name}: {wrong}");
        if (menu.Problem() is { } menuWrong) throw new InvalidDataException($"its menu: {menuWrong}");
        return new Opened
        {
            Name = packName, Info = info, Content = content, Thumbnails = thumbnails, Preview = preview, Ignored = ignored, Mods = mods,
            Menu = menu.IsEmpty ? null : menu, Replacements = replacements, Text = text, Settings = settings,
        };
    }

    // ---- strings@1 -------------------------------------------------------------------------------

    /// <summary>
    /// The missions, hubs and sectors with each text that is "@key" (a key of <paramref name="text"/>) given in the
    /// language (else US English, English, any, the first). A key it hasn't is left as it is.
    /// </summary>
    public static CustomMissionList Localized(CustomMissionList content, Dictionary<string, Dictionary<string, string>> text, string language)
    {
        if (text.Count == 0) return content;
        string? Lookup(string key)
        {
            if (!text.TryGetValue(key, out var texts)) return null;
            foreach (string l in new[] { language, "us", "en", "" })
                if (texts.TryGetValue(l, out string? t)) return t;
            return texts.Values.FirstOrDefault();
        }
        void Walk(System.Text.Json.Nodes.JsonNode? node)
        {
            if (node is System.Text.Json.Nodes.JsonObject o)
            {
                foreach (var (name, value) in o.ToList())
                    if (value is System.Text.Json.Nodes.JsonValue v && v.TryGetValue(out string? s) && s.StartsWith('@') && Lookup(s[1..]) is { } t) o[name] = t;
                    else Walk(value);
            }
            else if (node is System.Text.Json.Nodes.JsonArray a)
            {
                for (int i = 0; i < a.Count; i++)
                    if (a[i] is System.Text.Json.Nodes.JsonValue v && v.TryGetValue(out string? s) && s.StartsWith('@') && Lookup(s[1..]) is { } t) a[i] = t;
                    else Walk(a[i]);
            }
        }
        T Each<T>(T item)
        {
            System.Text.Json.Nodes.JsonNode? node = JsonSerializer.SerializeToNode(item, MissionJson);
            Walk(node);
            return node.Deserialize<T>(MissionJson)!;
        }
        return new CustomMissionList
        {
            Missions = content.Missions.Select(m => Each(m)).ToList(),
            Hubs = content.Hubs.Select(h => Each(h)).ToList(),
            Sectors = content.Sectors.Select(x => Each(x)).ToList(),
        };
    }
}
