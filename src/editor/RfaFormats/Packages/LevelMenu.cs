using System.Text;
using System.Text.RegularExpressions;
using RfaFormats.Interface;
using RfaFormats.Levels;

namespace RfaFormats.Packages;

/// <summary>
/// RFAL's menu@1 (docs/rfal-2.md): what puts a level in its game mode's map list, as the editor's New level does in
/// overrides\, carried in its packfile instead: its rows of the game's tables (Ruin: wrecking_crew_maps.xtbl;
/// Infestation: mp_levels.xtbl and rf4_mp_pregame.xtbl; either: its own spawn_resource.xtbl entry), its name in each
/// language (the multiplayer strings), and its own pictures (image containers, listed in ui_images.asm_pc). The mount
/// step (<see cref="Apply"/>) merges every level's into copies of those files in user_maps\.mount\overrides\, which
/// the loader serves in place of the game's (and of overrides\'s, which they include), as long as they are newer.
/// </summary>
public sealed class LevelMenu
{
    /// <summary>The tables a level may add rows to: its file, the row's element and the key in it.</summary>
    public static readonly (string Table, string Row, string Key)[] Tables =
    [
        ("wrecking_crew_maps.xtbl", "wc_map_list", "file_name"),
        ("mp_levels.xtbl", "mp_level_list", "Filename"),
        ("rf4_mp_pregame.xtbl", "pregame", "Name"),
        ("spawn_resource.xtbl", "spawn_resource_entry", "Name"),
        // tables@1: rows a level's missions need (its own squads and vehicle groups), merged the same way.
        ("squads.xtbl", "Squads", "Name"),
        ("spawn_group_vehicle.xtbl", "spawn_group_vehicle", "Name"),
    ];

    /// <summary>The tables of menu@1 (a map list's rows and their spawn resources); the others are tables@1's.</summary>
    public static bool IsMenuTable(string table) => Array.FindIndex(Tables, t => t.Table.Equals(table, StringComparison.OrdinalIgnoreCase)) is >= 0 and < 4;

    /// <summary>Whether it has any of menu@1's parts (map list rows, names, pictures), which need a level of its own.</summary>
    public bool HasMenu => Rows.Keys.Any(IsMenuTable) || Strings.Count > 0 || Images.Count > 0;
    /// <summary>Whether it has rows of tables@1's tables.</summary>
    public bool HasTables => Rows.Keys.Any(t => !IsMenuTable(t));

    public const string TableArchive = @"build\pc\cache\table.vpp_pc";
    public const string MiscArchive = @"build\pc\cache\misc.vpp_pc";
    public const string InterfaceArchive = @"build\pc\cache\interface.vpp_pc";
    const string Cache = @"build\pc\cache";

    /// <summary>Rows by table file name: one or more of its row elements, as XML text.</summary>
    public Dictionary<string, string> Rows { get; } = new(StringComparer.OrdinalIgnoreCase);
    /// <summary>String tag → language (the strings file's: us, de, fr, ...; "" for any) → text.</summary>
    public Dictionary<string, Dictionary<string, string>> Strings { get; } = new(StringComparer.OrdinalIgnoreCase);
    /// <summary>Its pictures: image name → its container (&lt;image&gt;.str2_pc).</summary>
    public Dictionary<string, byte[]> Images { get; } = new(StringComparer.OrdinalIgnoreCase);

    public bool IsEmpty => Rows.Count == 0 && Strings.Count == 0 && Images.Count == 0;

    /// <summary>The mode its rows list it under: ruin, infestation, or null.</summary>
    public string? Mode =>
        Rows.ContainsKey("wrecking_crew_maps.xtbl") ? "ruin" : Rows.ContainsKey("mp_levels.xtbl") ? "infestation" : null;

    static readonly Regex ImageName = new("^[A-Za-z0-9_]{1,59}$");

    // ---- Tables ------------------------------------------------------------------------------------

    static Regex RowPattern(string rowTag) => new($@"[ \t]*<{rowTag}>.*?</{rowTag}>\r?\n?", RegexOptions.Singleline);

    static string KeyOf(string row, string keyTag) => Regex.Match(row, $@"<{keyTag}>([^<]*)</{keyTag}>").Groups[1].Value.Trim();

    public static (string Table, string Row, string Key)? TableOf(string table) =>
        Tables.Where(t => t.Table.Equals(table, StringComparison.OrdinalIgnoreCase)).Select(t => ((string, string, string)?)t).FirstOrDefault();

    /// <summary>A table's row (its XML text, as in the table) whose key is <paramref name="key"/>; null if none.</summary>
    public static string? Row(string table, string rowTag, string keyTag, string key) =>
        RowPattern(rowTag).Matches(table).FirstOrDefault(m => KeyOf(m.Value, keyTag).Equals(key, StringComparison.OrdinalIgnoreCase))?.Value;

    /// <summary>The keys of the rows in a piece of table text.</summary>
    public static List<string> KeysIn(string rows, string rowTag, string keyTag) =>
        RowPattern(rowTag).Matches(rows).Select(m => KeyOf(m.Value, keyTag)).Where(k => k.Length > 0).ToList();

    /// <summary>
    /// A table with these rows added after its last row (or before &lt;/Table&gt;), leaving out those whose key it has
    /// already (named in <paramref name="skipped"/>).
    /// </summary>
    public static string WithRows(string table, string rowTag, string keyTag, string rows, List<string> skipped)
    {
        var pattern = RowPattern(rowTag);
        var have = pattern.Matches(table).Select(m => KeyOf(m.Value, keyTag)).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var add = new StringBuilder();
        foreach (Match m in pattern.Matches(rows))
        {
            string key = KeyOf(m.Value, keyTag);
            if (key.Length == 0 || !have.Add(key)) { skipped.Add(key); continue; }
            add.Append(m.Value);
            if (!m.Value.EndsWith('\n')) add.Append("\r\n");
        }
        if (add.Length == 0) return table;
        Match? last = pattern.Matches(table).LastOrDefault();
        if (last != null) return table.Insert(last.Index + last.Length, add.ToString());
        int end = table.IndexOf("</Table>", StringComparison.OrdinalIgnoreCase);
        if (end < 0) throw new InvalidDataException("the table has no rows and no </Table>");
        return table.Insert(end, add.ToString());
    }

    // ---- Strings -----------------------------------------------------------------------------------

    /// <summary>The language of a multiplayer strings file (multiplayer_us.le_strings: us); null if it isn't one.</summary>
    public static string? LanguageOf(string fileName)
    {
        Match m = Regex.Match(fileName, @"^multiplayer_(.+)\.le_strings$", RegexOptions.IgnoreCase);
        return m.Success ? m.Groups[1].Value.ToLowerInvariant() : null;
    }

    /// <summary>A string's text in a strings file (.le_strings: hashed tags, UTF-16 text); null if it hasn't it.</summary>
    public static string? ReadString(byte[] file, string tag)
    {
        if (file.Length < 10) return null;
        uint want = VintDocument.Hash(tag.ToLowerInvariant());
        int count = (int)BitConverter.ToUInt32(file, 6);
        int at = 10;
        for (int i = 0; i < count && at + 6 <= file.Length; i++)
        {
            uint hash = BitConverter.ToUInt32(file, at);
            int length = BitConverter.ToUInt16(file, at + 4);
            if (at + 6 + length > file.Length) break;
            if (hash == want) return Encoding.Unicode.GetString(file, at + 6, length).TrimEnd('\0');
            at = (at + 6 + length + 3) & ~3;
        }
        return null;
    }

    /// <summary>A string's text for a language: that language's, else US English, English, any, or the first.</summary>
    static string? TextFor(Dictionary<string, string> texts, string language)
    {
        foreach (string l in new[] { language, "us", "en", "" })
            if (texts.TryGetValue(l, out string? t)) return t;
        return texts.Values.FirstOrDefault();
    }

    // ---- In a packfile -----------------------------------------------------------------------------

    /// <summary>The strings as their file in a packfile holds them: JSON, tag → language → text.</summary>
    public byte[] StringsBytes() => System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(Strings, new System.Text.Json.JsonSerializerOptions { WriteIndented = true });

    public void ReadStrings(byte[] json)
    {
        var read = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, Dictionary<string, string>>>(json) ?? [];
        foreach (var (tag, texts) in read) Strings[tag] = new Dictionary<string, string>(texts, StringComparer.OrdinalIgnoreCase);
    }

    /// <summary>What's wrong with it, or null: only the known tables, rows with keys, plain picture names.</summary>
    public string? Problem()
    {
        foreach (var (table, rows) in Rows)
        {
            if (TableOf(table) is not { } t) return $"it adds rows to {table}, which isn't one of the tables a level's menu may change";
            if (KeysIn(rows, t.Row, t.Key).Count == 0) return $"its rows for {table} have no <{t.Row}> with a <{t.Key}>";
        }
        foreach (string image in Images.Keys)
            if (!ImageName.IsMatch(image)) return $"its picture name \"{image}\" isn't a plain name";
        return null;
    }

    // ---- The mount step's merge --------------------------------------------------------------------

    /// <summary>Where the mount step writes the files it merged (mirroring overrides\).</summary>
    public static string GeneratedFolder(string root) => Path.Combine(UserMaps.MountFolder(root), "overrides");

    /// <summary>The archive a table is in: table.vpp_pc, else misc.vpp_pc if that has it.</summary>
    public static string ArchiveOf(string gameFolder, string table)
    {
        foreach (string archive in new[] { TableArchive, MiscArchive })
        {
            try
            {
                if (Packfile.Open(Path.Combine(gameFolder, archive)).Find(table) != null) return archive;
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { }
        }
        return TableArchive;
    }

    /// <summary>A table as the game reads it with these levels' rows merged in (for the mount step's mission pack). Null if the game hasn't it.</summary>
    public static string? MergedTable(string gameFolder, string root, string table, IEnumerable<LevelMenu> menus)
    {
        if (TableOf(table) is not { } t) return null;
        if (BaseFile(gameFolder, root, ArchiveOf(gameFolder, table), table) is not { } bytes) return null;
        string text = Encoding.Latin1.GetString(bytes);
        foreach (LevelMenu menu in menus)
            if (menu.Rows.TryGetValue(table, out string? rows)) text = WithRows(text, t.Row, t.Key, rows, []);
        return text;
    }

    /// <summary>A file of a game archive as the game reads it without user_maps: overrides\'s copy, else the archive's. Null if neither.</summary>
    static byte[]? BaseFile(string gameFolder, string root, string archive, string name)
    {
        string loose = Path.Combine(root, "overrides", archive, name);
        if (File.Exists(loose)) return File.ReadAllBytes(loose);
        string path = Path.Combine(gameFolder, archive);
        if (!File.Exists(path)) return null;
        Packfile pack = Packfile.Open(path);
        return pack.Find(name) is { } entry ? pack.Read(entry) : null;
    }

    static int writtenCount;

    static void WriteIfChanged(string path, byte[] data)
    {
        if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(data)) return;
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllBytes(path + ".new", data);
        File.Move(path + ".new", path, overwrite: true);
        writtenCount++;
    }

    /// <summary>
    /// Merges the menus of these levels (in load order) into copies of the game's tables, multiplayer strings and
    /// ui_images.asm_pc in user_maps\.mount\overrides\ (based on overrides\'s where there are, so the editor's own
    /// levels stay), with their pictures beside them; takes the folder away when none has a menu. A level whose row
    /// the table has already (a level of that name) is left out of it. What it did, line by line.
    /// </summary>
    public static List<string> Apply(string gameFolder, string root, IReadOnlyList<(string Level, LevelMenu Menu)> menus)
    {
        var said = new List<string>();
        string folder = GeneratedFolder(root);
        if (menus.All(m => m.Menu.IsEmpty))
        {
            if (Directory.Exists(folder)) Directory.Delete(folder, recursive: true);
            return said;
        }
        writtenCount = 0;
        var keep = new HashSet<string>(StringComparer.OrdinalIgnoreCase);  // the files written now (any others go)
        // What each level's menu left out because the game (or your own copy in overrides\) has it already: one line each.
        var already = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);
        void Already(string level, string what)
        {
            if (!already.TryGetValue(level, out var list)) already[level] = list = [];
            list.Add(what);
        }

        // The tables.
        foreach (var (table, rowTag, keyTag) in Tables)
        {
            var with = menus.Where(m => m.Menu.Rows.ContainsKey(table)).ToList();
            if (with.Count == 0) continue;
            string archive = ArchiveOf(gameFolder, table);
            byte[]? baseBytes = BaseFile(gameFolder, root, archive, table);
            if (baseBytes == null) { said.Add($"Menus: the game has no {table}; rows for it left out"); continue; }
            string text = Encoding.Latin1.GetString(baseBytes);
            foreach (var (level, menu) in with)
            {
                var skipped = new List<string>();
                text = WithRows(text, rowTag, keyTag, menu.Rows[table], skipped);
                foreach (string key in skipped) Already(level, $"{table} row {key}");
            }
            string path = Path.Combine(folder, archive, table);
            WriteIfChanged(path, Encoding.Latin1.GetBytes(text));
            keep.Add(path);
            // The Guerrilla world reads its own spawn_resource.xtbl in place of the table's: the entries go in there too.
            if (table == "spawn_resource.xtbl")
            {
                string guerrilla = Path.Combine(root, "mods", "guerrilla_world", table);
                if (File.Exists(guerrilla))
                {
                    string theirs = Encoding.Latin1.GetString(File.ReadAllBytes(guerrilla));
                    string merged = theirs;
                    foreach (var (_, menu) in with) merged = WithRows(merged, rowTag, keyTag, menu.Rows[table], []);
                    if (merged != theirs)
                    {
                        File.WriteAllBytes(guerrilla, Encoding.Latin1.GetBytes(merged));
                        said.Add("Menus: the levels' spawn resources added to mods\\guerrilla_world\\spawn_resource.xtbl (read in place of the table's)");
                    }
                }
            }
        }

        // Their names, in every language's multiplayer strings.
        var strings = menus.Where(m => m.Menu.Strings.Count > 0).ToList();
        if (strings.Count > 0)
        {
            Packfile misc = Packfile.Open(Path.Combine(gameFolder, MiscArchive));
            int languages = 0;
            foreach (PackfileEntry entry in misc.Entries)
            {
                if (LanguageOf(entry.Name) is not { } language) continue;
                byte[] file = BaseFile(gameFolder, root, MiscArchive, entry.Name) ?? misc.Read(entry);
                var add = new List<(string Tag, string Text)>();
                foreach (var (_, menu) in strings)
                    foreach (var (tag, texts) in menu.Strings)
                        if (TextFor(texts, language) is { } t && ReadString(file, tag) == null) add.Add((tag, t));
                if (add.Count == 0) continue;
                string path = Path.Combine(folder, MiscArchive, entry.Name);
                WriteIfChanged(path, LevelFiles.WithStrings(file, add));
                keep.Add(path);
                languages++;
            }
            if (languages > 0) said.Add($"Menus: the levels' names in {languages} languages' multiplayer strings");
        }

        // Their pictures: each container beside interface.vpp_pc, listed in ui_images.asm_pc as the game's of its kind.
        var images = menus.SelectMany(m => m.Menu.Images.Select(i => (m.Level, Image: i.Key, Bytes: i.Value))).ToList();
        if (images.Count > 0)
        {
            Packfile ui = Packfile.Open(Path.Combine(gameFolder, InterfaceArchive));
            byte[]? listBytes = BaseFile(gameFolder, root, InterfaceArchive, "ui_images.asm_pc");
            if (listBytes == null) said.Add("Menus: the game has no ui_images.asm_pc; the levels' pictures left out");
            else
            {
                AsmFile list = AsmFile.Read(listBytes);
                int added = 0;
                foreach (var (level, image, bytes) in images)
                {
                    if (ui.Find(image + ".str2_pc") != null || File.Exists(Path.Combine(root, "overrides", Cache, image + ".str2_pc")))
                    {
                        Already(level, $"picture {image}");
                        continue;
                    }
                    Packfile container;
                    try { container = Packfile.FromBytes(image + ".str2_pc", bytes); }
                    catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException or ArgumentException)
                    {
                        said.Add($"{level}: its picture {image} isn't a readable container ({ex.Message})");
                        continue;
                    }
                    PackfileEntry? header = container.Entries.FirstOrDefault(e => e.Name.EndsWith(".cvbm_pc", StringComparison.OrdinalIgnoreCase));
                    PackfileEntry? data = container.Entries.FirstOrDefault(e => e.Name.EndsWith(".gvbm_pc", StringComparison.OrdinalIgnoreCase));
                    string prefix = image.StartsWith("ui_mp_lobby_", StringComparison.OrdinalIgnoreCase) ? "ui_mp_lobby_"
                                  : image.StartsWith("ui_mp_load_", StringComparison.OrdinalIgnoreCase) ? "ui_mp_load_"
                                  : image.StartsWith("ui_ruin_", StringComparison.OrdinalIgnoreCase) ? "ui_ruin_" : "ui_";
                    AsmContainer? like = list.Containers.FirstOrDefault(c => c.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) &&
                                                                              c.Primitives.Count > 0 && ui.Find(c.FileName) != null);
                    if (header == null || data == null || like == null)
                    {
                        said.Add($"{level}: its picture {image} is left out (it isn't an image container like the menu's)");
                        continue;
                    }
                    string path = Path.Combine(folder, Cache, image + ".str2_pc");
                    WriteIfChanged(path, bytes);
                    keep.Add(path);
                    list.Containers.RemoveAll(c => c.Name.Equals(image, StringComparison.OrdinalIgnoreCase));
                    var entry = new AsmContainer
                    {
                        Name = image, Type = like.Type, Flags = like.Flags, DataOffset = (uint)container.DataStart,
                        CompressedSize = container.CompressedDataSize,
                    };
                    entry.Sizes.AddRange(container.Entries.Select(e => (int)e.Size));
                    AsmPrimitive p = like.Primitives[0];
                    entry.Primitives.Add(new AsmPrimitive
                    {
                        Name = header.Name, Type = p.Type, Allocator = p.Allocator, Flags = p.Flags, SplitIndex = p.SplitIndex,
                        HeaderSize = (int)header.Size, DataSize = (int)data.Size,
                    });
                    list.Containers.Add(entry);
                    added++;
                }
                if (added > 0)
                {
                    string path = Path.Combine(folder, InterfaceArchive, "ui_images.asm_pc");
                    WriteIfChanged(path, list.ToBytes());
                    keep.Add(path);
                    said.Add($"Menus: {added} of the levels' pictures");
                }
            }
        }

        // Files of an earlier mount that no level gives now.
        if (Directory.Exists(folder))
            foreach (string old in Directory.EnumerateFiles(folder, "*", SearchOption.AllDirectories))
                if (!keep.Contains(old)) File.Delete(old);
        var levels = menus.Where(m => m.Menu.Mode != null).Select(m => $"{m.Level} ({m.Menu.Mode})").ToList();
        if (levels.Count > 0)
            said.Add($"Menus: {string.Join(", ", levels)} in the game's map lists" + (writtenCount > 0 ? " (restart the game if it is running)" : ""));
        foreach (var (level, what) in already)
            said.Add($"{level}: kept the game's (or overrides\\') own {string.Join(", ", what)} of the same names");
        return said;
    }
}
