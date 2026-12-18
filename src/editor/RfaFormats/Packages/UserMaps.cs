using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using RfaFormats.Missions;

namespace RfaFormats.Packages;

/// <summary>
/// The levels players drop in RFA-Mod's user_maps\ (RFAL v2, docs/rfal-2.md):
/// packfiles in ruin\, infestation\, single\ and projects\, each folder in alphabetical order, a later packfile of the same name
/// winning. The loader serves them to the game by name; the mount step (<see cref="Mount"/>, RfaLevels.exe mount,
/// which the launcher runs before each start) reads their info files, builds the custom missions pack from their
/// missions and the player's own, and writes what it refused for the loader (.mount\refused.txt).
/// </summary>
public static class UserMaps
{
    /// <summary>The folders, in load order.</summary>
    /// <summary>
    /// How many custom missions and hubs the game takes at once: the loader's room for 256 missions (the game's own 32)
    /// less the 28 the campaign and the other packs take.
    /// </summary>
    public const int MissionsThatFit = 256 - 28;

    public static readonly string[] Places = ["ruin", "infestation", "single", "projects"];

    /// <summary>The folder a level of this mode goes in (its info's mode: single, ruin, infestation).</summary>
    public static string PlaceOf(string? mode) => mode is "ruin" or "infestation" ? mode : "single";

    public static string Folder(string root) => Path.Combine(root, "user_maps");
    public static string PlaceFolder(string root, string place) => Path.Combine(Folder(root), place);
    /// <summary>The runtime's own folder: safe to delete at any time.</summary>
    public static string MountFolder(string root) => Path.Combine(Folder(root), ".mount");
    /// <summary>Packfiles built from the loose-file folders in projects\ (they load with projects\).</summary>
    public static string BuiltFolder(string root) => Path.Combine(MountFolder(root), "projects");
    /// <summary>Packfile names switched off, a line each (the launcher writes it; people can too).</summary>
    public static string OffFile(string root) => Path.Combine(Folder(root), "off.txt");
    /// <summary>The level whose missions are put first (the game plays only a few at once).</summary>
    public static string FirstFile(string root) => Path.Combine(Folder(root), "first.txt");
    /// <summary>Packfiles the mount step refused, a line each by their path in user_maps (single\x.vpp_pc), which the loader doesn't serve.</summary>
    public static string RefusedFile(string root) => Path.Combine(MountFolder(root), "refused.txt");
    public static string PlanFile(string root) => Path.Combine(MountFolder(root), "plan.json");
    /// <summary>Each level's picture for the launcher (its preview, or its first mission's thumbnail): previews\&lt;name&gt;.png.</summary>
    public static string PreviewsFolder(string root) => Path.Combine(MountFolder(root), "previews");

    /// <summary>
    /// Writes a level's picture into <see cref="PreviewsFolder"/> (only when its packfile is newer than the copy) and
    /// returns the file, or null when it has none (its old copy, if any, is deleted). Needs the level read with pictures.
    /// </summary>
    public static string? WritePreview(string root, MapLevel level)
    {
        string file = Path.Combine(PreviewsFolder(root), level.Name + ".png");
        byte[]? picture = level.Opened?.Preview;
        if (picture == null && level.Opened is { } o)
            foreach (string name in o.Content.Hubs.Select(h => h.Name).Concat(o.Content.Missions.Select(m => m.Name)))
                if (o.Thumbnails.TryGetValue(name, out picture)) break;
        bool png = picture is { Length: > 8 } && picture[0] == 0x89 && picture[1] == (byte)'P' && picture[2] == (byte)'N' && picture[3] == (byte)'G';
        try
        {
            if (!png)
            {
                if (File.Exists(file)) File.Delete(file);
                return null;
            }
            if (!File.Exists(file) || File.GetLastWriteTimeUtc(file) < File.GetLastWriteTimeUtc(level.Path))
            {
                Directory.CreateDirectory(PreviewsFolder(root));
                File.WriteAllBytes(file, picture!);
            }
            return file;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return File.Exists(file) ? file : null;
        }
    }

    /// <summary>Deletes the pictures of levels no longer in user_maps.</summary>
    public static void TidyPreviews(string root, IEnumerable<MapLevel> levels)
    {
        string folder = PreviewsFolder(root);
        if (!Directory.Exists(folder)) return;
        var names = levels.Select(l => l.Name + ".png").ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (string file in Directory.GetFiles(folder, "*.png"))
            if (!names.Contains(Path.GetFileName(file)))
                try { File.Delete(file); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }
    static string MissionsKeyFile(string root) => Path.Combine(MountFolder(root), "missions.key");

    /// <summary>A packfile found in user_maps.</summary>
    public sealed class MapLevel
    {
        public required string Name { get; init; }
        public required string Path { get; init; }
        /// <summary>ruin, infestation, single or projects.</summary>
        public required string Place { get; init; }
        /// <summary>Built from a loose-file folder in projects\.</summary>
        public bool Built { get; init; }
        public bool Off { get; set; }
        /// <summary>Why it can't be used (refused), or null.</summary>
        public string? Problem { get; set; }
        /// <summary>The later packfile of the same name that the game gets instead, or null.</summary>
        public string? LostTo { get; set; }
        public LevelFile.Opened? Opened { get; set; }
        /// <summary>What the mount step left out of it, and why.</summary>
        public List<string> Notes { get; } = [];

        public bool Active => !Off && Problem == null && LostTo == null;
        public string State => Off ? "off" : LostTo != null ? "replaced" : Problem != null ? "refused" : "on";
        public string Title => Opened?.Title ?? Name;
        public CustomMissionList Content => Opened?.Content ?? new CustomMissionList();
    }

    /// <summary>The language a level's text is shown in (strings@1): [Levels] Language in rfa_mods.ini; us to start.</summary>
    public static string Language(string root)
    {
        string ini = Path.Combine(root, "rfa_mods.ini");
        if (!File.Exists(ini)) return "us";
        bool inLevels = false;
        foreach (string raw in File.ReadLines(ini))
        {
            string line = raw.Trim();
            if (line.StartsWith('[')) { inLevels = line.Equals("[Levels]", StringComparison.OrdinalIgnoreCase); continue; }
            if (!inLevels || line.StartsWith(';')) continue;
            int eq = line.IndexOf('=');
            if (eq > 0 && line[..eq].Trim().Equals("Language", StringComparison.OrdinalIgnoreCase) && line[(eq + 1)..].Trim() is { Length: > 0 } value)
                return value.ToLowerInvariant();
        }
        return "us";
    }

    // ---- Small files ------------------------------------------------------------------------------

    static List<string> ReadLines(string path)
    {
        if (!File.Exists(path)) return [];
        return File.ReadAllLines(path).Select(l => l.Trim()).Where(l => l.Length > 0 && !l.StartsWith('#')).ToList();
    }

    static void WriteLines(string path, IEnumerable<string> lines)
    {
        Directory.CreateDirectory(System.IO.Path.GetDirectoryName(path)!);
        File.WriteAllText(path + ".new", string.Concat(lines.Select(l => l + "\r\n")));
        File.Move(path + ".new", path, overwrite: true);
    }

    static string NameOf(string fileOrName)
    {
        string name = System.IO.Path.GetFileName(fileOrName.Trim());
        return name.EndsWith(LevelFile.Extension, StringComparison.OrdinalIgnoreCase) ? name[..^LevelFile.Extension.Length] : name;
    }

    public static HashSet<string> OffNames(string root) => ReadLines(OffFile(root)).Select(NameOf).ToHashSet(StringComparer.OrdinalIgnoreCase);

    /// <summary>Switches a packfile off (the loader leaves it out) or on again.</summary>
    public static void SetOff(string root, string name, bool off)
    {
        name = NameOf(name);
        var lines = ReadLines(OffFile(root)).Where(l => !NameOf(l).Equals(name, StringComparison.OrdinalIgnoreCase)).ToList();
        if (off) lines.Add(name);
        WriteLines(OffFile(root), lines);
    }

    public static string? First(string root) => ReadLines(FirstFile(root)).FirstOrDefault();

    /// <summary>Puts a level's missions first (by its zone or its packfile's name); null: none chosen.</summary>
    public static void SetFirst(string root, string? level)
    {
        if (level == null) { if (File.Exists(FirstFile(root))) File.Delete(FirstFile(root)); }
        else WriteLines(FirstFile(root), [level.Trim()]);
    }

    // ---- Finding them ----------------------------------------------------------------------------

    /// <summary>
    /// Every packfile in user_maps in load order (ruin, infestation, single, projects with the packfiles built from its folders;
    /// alphabetical in each), each read and checked: switched off, refused (and why), or replaced by a later one of
    /// the same name. Writes nothing.
    /// </summary>
    public static List<MapLevel> Scan(string gameFolder, string root, bool withPictures = false, bool withReplacements = false)
    {
        var levels = new List<MapLevel>();
        foreach (string place in Places)
        {
            string folder = PlaceFolder(root, place);
            if (Directory.Exists(folder))
                foreach (string file in Directory.EnumerateFiles(folder, "*" + LevelFile.Extension).Order(StringComparer.OrdinalIgnoreCase))
                    levels.Add(new MapLevel { Name = NameOf(file), Path = file, Place = place });
            if (place == "projects" && Directory.Exists(BuiltFolder(root)))
                foreach (string file in Directory.EnumerateFiles(BuiltFolder(root), "*" + LevelFile.Extension).Order(StringComparer.OrdinalIgnoreCase))
                    levels.Add(new MapLevel { Name = NameOf(file), Path = file, Place = place, Built = true });
        }

        HashSet<string> off = OffNames(root);
        foreach (MapLevel level in levels)
        {
            level.Off = off.Contains(level.Name);
            if (File.Exists(System.IO.Path.Combine(gameFolder, "build", "pc", "cache", level.Name + LevelFile.Extension)))
            {
                level.Problem = $"it has the name of one of the game's own archives ({level.Name}{LevelFile.Extension})";
                continue;
            }
            // The game's tables and scripts in a level packfile would change the game while it's loaded: refused:
            // its map rows go in its menu, its copies of assets in replacements.
            if (GameTableIn(gameFolder, level.Path) is { } table)
            {
                level.Problem = $"it carries {table}, one of the game's own tables or scripts: a level can't change those " +
                                "(its map list rows go in its menu, menu@1; its own copies of game files in replacements@1)";
                continue;
            }
            try { level.Opened = LevelFile.Read(level.Path, withPictures, withReplacements); }
            catch (Exception ex) when (ex is InvalidDataException or IOException or UnauthorizedAccessException or EndOfStreamException or ArgumentException)
            {
                level.Problem = ex.Message;
            }
            if (level.Opened is { } o && level.Place is "ruin" or "infestation" && o.Menu?.HasMenu != true)
                level.Notes.Add($"it isn't a {level.Place} map (it has no row in the {level.Place} map list), so nothing shows in that menu" +
                                (o.Content.Missions.Count + o.Content.Hubs.Count > 0 ? "; its missions are under CUSTOM MISSIONS" : ""));
        }

        bool Usable(MapLevel l) => !l.Off && l.Problem == null;

        // The same level (id) twice under different names: the newest version is used.
        foreach (var sameId in levels.Where(l => Usable(l) && l.Opened?.Info != null).GroupBy(l => l.Opened!.Info!.Id, StringComparer.Ordinal))
        {
            var ordered = sameId.OrderBy(l => SemVersion.FromLoose(l.Opened!.Info!.Version)).ThenBy(l => levels.IndexOf(l)).ToList();
            MapLevel winner = ordered[^1];
            foreach (MapLevel older in ordered.Take(ordered.Count - 1))
                older.Problem = $"{winner.Name}{LevelFile.Extension} is version {winner.Opened!.Info!.Version} of the same level ({sameId.Key}), which is used instead";
        }

        // Levels it needs, by id and version range; a level refused for this can leave another without what it needs.
        for (bool changed = true; changed;)
        {
            changed = false;
            foreach (MapLevel level in levels.Where(l => Usable(l) && l.Opened?.Info?.Requires?.Levels != null))
                foreach (LevelDependency need in level.Opened!.Info!.Requires!.Levels!)
                {
                    SemRange.TryParse(need.Version ?? "*", out SemRange range);
                    bool there = levels.Any(l => Usable(l) && l.Opened?.Info is { } i && i.Id == need.Id &&
                                                 SemVersion.TryParse(i.Version, out SemVersion v) && range.Matches(v));
                    if (there) continue;
                    level.Problem = $"it needs the level {need.Id} {need.Version ?? ""}".TrimEnd() + ", which isn't in user_maps (or is off)";
                    changed = true;
                    break;
                }
        }

        // The same name twice (in different folders, or built from a project): the game gets the last usable one,
        // as the loader finds them (it leaves out those switched off or refused).
        var last = new Dictionary<string, MapLevel>(StringComparer.OrdinalIgnoreCase);
        foreach (MapLevel level in levels.Where(Usable))
        {
            if (last.TryGetValue(level.Name, out MapLevel? earlier)) earlier.LostTo = level.Path;
            last[level.Name] = level;
        }
        return levels;
    }

    static HashSet<string>? gameTables;
    static string? gameTablesFor;

    /// <summary>The first file in a packfile named as one of the game's tables, scripts, strings or interface documents; null if none.</summary>
    static string? GameTableIn(string gameFolder, string packfile)
    {
        if (gameTables == null || gameTablesFor != gameFolder)
        {
            gameTables = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            gameTablesFor = gameFolder;
            foreach (string archive in new[] { LevelMenu.TableArchive, LevelMenu.MiscArchive, LevelMenu.InterfaceArchive })
            {
                try
                {
                    foreach (PackfileEntry e in Packfile.Open(Path.Combine(gameFolder, archive)).Entries)
                        if (!LevelFile.IsReplaceable(e.Name)) gameTables.Add(e.Name);
                }
                catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { }
            }
        }
        try { return Packfile.Open(packfile).Entries.Select(e => e.Name).FirstOrDefault(gameTables.Contains); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or EndOfStreamException) { return null; }
    }

    // ---- Projects: loose-file folders -------------------------------------------------------------

    /// <summary>
    /// Builds a packfile from each loose-file folder in projects\ (projects\&lt;name&gt;\ into .mount\projects\&lt;name&gt;.vpp_pc,
    /// compressed file by file as the game needs its zone files) when the folder changed since; takes away those whose
    /// folder is gone.
    /// </summary>
    public static List<string> BuildProjects(string root)
    {
        var said = new List<string>();
        string projects = PlaceFolder(root, "projects");
        List<string> folders = Directory.Exists(projects)
            ? Directory.EnumerateDirectories(projects).Where(d => !System.IO.Path.GetFileName(d).StartsWith('.')).ToList()
            : new List<string>();
        string built = BuiltFolder(root);
        if (Directory.Exists(built))
            foreach (string old in Directory.EnumerateFiles(built, "*" + LevelFile.Extension))
                if (!folders.Any(d => System.IO.Path.GetFileName(d).Equals(NameOf(old), StringComparison.OrdinalIgnoreCase)))
                    File.Delete(old);
        foreach (string folder in folders)
        {
            string name = System.IO.Path.GetFileName(folder);
            string output = System.IO.Path.Combine(built, name + LevelFile.Extension);
            var files = Directory.EnumerateFiles(folder).Where(f => !System.IO.Path.GetFileName(f).StartsWith('.')).Order(StringComparer.OrdinalIgnoreCase).ToList();
            if (files.Count == 0) continue;
            DateTime newest = files.Select(f => File.GetLastWriteTimeUtc(f)).Append(Directory.GetLastWriteTimeUtc(folder)).Max();
            if (File.Exists(output) && File.GetLastWriteTimeUtc(output) >= newest) continue;
            Directory.CreateDirectory(built);
            string temp = output + ".new";
            Packfile.Write(temp, files.Select(f => (System.IO.Path.GetFileName(f), File.ReadAllBytes(f))).ToList(), compressed: true);
            File.Move(temp, output, overwrite: true);
            said.Add($"Built projects\\{name}\\ ({files.Count} files) into {name}{LevelFile.Extension}");
        }
        return said;
    }

    // ---- The mount step ---------------------------------------------------------------------------

    /// <summary>
    /// What runs before the game starts: builds the projects' packfiles, checks
    /// every packfile, builds the custom missions pack from the player's own missions and those of the levels in
    /// user_maps (only when they changed), and writes .mount\refused.txt and .mount\plan.json. What it did, line by line.
    /// </summary>
    public static List<string> Mount(string gameFolder, string root, out List<MapLevel> levels)
    {
        var said = new List<string>();
        foreach (string place in Places) Directory.CreateDirectory(PlaceFolder(root, place));
        Directory.CreateDirectory(MountFolder(root));
        try { said.AddRange(BuildProjects(root)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { said.Add("A project folder wasn't built: " + ex.Message); }
        levels = Scan(gameFolder, root, withReplacements: true);

        // The missions: the player's own (custom_missions.json), then each level's, in load order. A level whose
        // missions clash with ones already in (by name), or whose hubs offer missions it hasn't, keeps its map but not
        // its missions.
        CustomMissionList own = CustomMissionList.Load(MissionPack.MissionsFile(root));
        var combined = new CustomMissionList { Missions = [.. own.Missions], Hubs = [.. own.Hubs], Sectors = [.. own.Sectors] };
        var origin = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);  // a mission or hub's packfile
        foreach (MapLevel level in levels.Where(l => l.Active))
        {
            CustomMissionList content = level.Opened is { Text.Count: > 0 } withText
                ? LevelFile.Localized(level.Content, withText.Text, Language(root))  // (strings@1: "@key" in the player's language)
                : level.Content;
            var taken = combined.Missions.Select(m => m.Name).Concat(combined.Hubs.Select(h => h.Name)).Concat(combined.Sectors.Select(s => s.Name))
                                .ToHashSet(StringComparer.OrdinalIgnoreCase);
            string? clash = content.Missions.Select(m => m.Name).Concat(content.Hubs.Select(h => h.Name)).Concat(content.Sectors.Select(s => s.Name))
                                   .FirstOrDefault(taken.Contains);
            string? hubProblem = content.Hubs.Select(h => h.Problem(content.Missions) is { } p ? $"hub {h.Name}: {p}" : null).FirstOrDefault(p => p != null);
            if (clash != null) { level.Notes.Add($"its missions are left out: {clash} has the name of one already in (yours, or another level's)"); continue; }
            if (hubProblem != null) { level.Notes.Add($"its missions are left out: {hubProblem}"); continue; }
            combined.Missions.AddRange(content.Missions);
            combined.Hubs.AddRange(content.Hubs);
            combined.Sectors.AddRange(content.Sectors);
            foreach (string n in content.Missions.Select(m => m.Name).Concat(content.Hubs.Select(h => h.Name))) origin[n] = level.Name;
        }
        // The chosen level's first: the game plays only the first few.
        if (First(root) is { } first)
        {
            bool Chosen(string name, string level) => level.Equals(first, StringComparison.OrdinalIgnoreCase) ||
                                                      origin.TryGetValue(name, out string? pack) && pack.Equals(first, StringComparison.OrdinalIgnoreCase);
            combined.Missions = [.. combined.Missions.Where(m => Chosen(m.Name, m.Level)), .. combined.Missions.Where(m => !Chosen(m.Name, m.Level))];
            combined.Hubs = [.. combined.Hubs.Where(h => Chosen(h.Name, h.Level)), .. combined.Hubs.Where(h => !Chosen(h.Name, h.Level))];
        }
        // The squads and vehicle groups the levels add (tables@1), for their missions' spawn resources.
        var menus = levels.Where(l => l.Active && l.Opened?.Menu != null).Select(l => l.Opened!.Menu!).ToList();
        said.AddRange(BuildMissions(gameFolder, root, combined,
                                    LevelMenu.MergedTable(gameFolder, root, "squads.xtbl", menus),
                                    LevelMenu.MergedTable(gameFolder, root, "spawn_group_vehicle.xtbl", menus)));

        // The levels' own copies of game files, for the loader to use while each is loaded (replacements@1).
        try { said.AddRange(WriteReplacements(root, levels.Where(l => l.Active && l.Opened?.Info?.Zone != null).ToList())); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            said.Add("The levels' replacements weren't written: " + ex.Message);
        }
        // What each level changes while it is loaded (settings@1), for the loader to apply once it has loaded.
        try { said.AddRange(WriteSettings(root, levels.Where(l => l.Active && l.Opened?.Info?.Zone != null).ToList())); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            said.Add("The levels' settings weren't written: " + ex.Message);
        }

        // The Ruin and Infestation levels' rows, names and pictures, merged into the game's map lists.
        try
        {
            said.AddRange(LevelMenu.Apply(gameFolder, root, levels.Where(l => l.Active && l.Opened?.Menu != null)
                                                                 .Select(l => (l.Name, l.Opened!.Menu!)).ToList()));
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or EndOfStreamException)
        {
            said.Add("The levels' menu rows weren't merged: " + ex.Message);
        }

        // For the loader: what not to serve. For the launcher and people: everything.
        // (By path in user_maps, as the loader finds them: another packfile of the same name may still be served.)
        WriteLines(RefusedFile(root), levels.Where(l => !l.Off && l.Problem != null).Select(l => System.IO.Path.GetRelativePath(Folder(root), l.Path)));
        var played = combined.Hubs.Select(h => h.Name).Concat(combined.Missions.Select(m => m.Name)).Take(MissionsThatFit).ToList();
        WritePlan(root, levels, played);

        int on = levels.Count(l => l.Active);
        said.Add($"{on} level{(on == 1 ? "" : "s")} in user_maps on" + (on > 0 ? ": " + string.Join(", ", levels.Where(l => l.Active).Select(l => l.Name)) : ""));
        foreach (MapLevel l in levels)
        {
            if (l.Problem != null && !l.Off) said.Add($"Refused {l.Name}{LevelFile.Extension} ({l.Place}): {l.Problem}");
            if (l.LostTo != null) said.Add($"{l.Name}{LevelFile.Extension} in {l.Place} is replaced by {System.IO.Path.GetRelativePath(Folder(root), l.LostTo)}");
            foreach (string note in l.Notes) said.Add($"{l.Name}: {note}");
            if (l.Active && l.Opened is { } o)
            {
                if (o.Ignored.Count > 0) said.Add($"{l.Name}: uses {string.Join(", ", o.Ignored)}, which this RFA-Mod doesn't have (it plays without)");
                if (o.Mods.Count > 0) said.Add($"{l.Name}: says it needs the mods {string.Join(", ", o.Mods.Select(m => m[4..^2]))}");
            }
        }
        int rows = combined.Hubs.Count + combined.Missions.Count;
        if (rows > MissionsThatFit)
            said.Add($"Only {MissionsThatFit} of the {rows} custom missions and hubs can be played at once (the game's limit): {string.Join(", ", played)}. " +
                     "Choose a level to play first in the launcher (or RfaLevels.exe first-level <level>).");
        return said;
    }

    /// <summary>Where the mount step puts a level's replacements: .mount\replacements\&lt;zone&gt;\&lt;file&gt;.</summary>
    public static string ReplacementsFolder(string root) => Path.Combine(MountFolder(root), "replacements");

    /// <summary>Each level's replacements in .mount\replacements\&lt;zone&gt;\ (written when they changed); those no level gives now go.</summary>
    static List<string> WriteReplacements(string root, List<MapLevel> levels)
    {
        var said = new List<string>();
        string folder = ReplacementsFolder(root);
        var keep = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (MapLevel level in levels)
        {
            var replacements = level.Opened!.Replacements;
            if (replacements.Count == 0) continue;
            string zone = level.Opened.Info!.Zone!;
            foreach (var (name, data) in replacements)
            {
                string path = Path.Combine(folder, zone, name);
                keep.Add(path);
                if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(data)) continue;
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllBytes(path + ".new", data);
                File.Move(path + ".new", path, overwrite: true);
            }
            said.Add($"{level.Name}: {replacements.Count} replacement(s) of game files, used while it is loaded ({string.Join(", ", replacements.Keys.Take(6))}{(replacements.Count > 6 ? ", ..." : "")})");
        }
        if (Directory.Exists(folder))
        {
            foreach (string old in Directory.EnumerateFiles(folder, "*", SearchOption.AllDirectories))
                if (!keep.Contains(old)) File.Delete(old);
            foreach (string empty in Directory.EnumerateDirectories(folder).Where(d => !Directory.EnumerateFileSystemEntries(d).Any()).ToList())
                Directory.Delete(empty);
        }
        return said;
    }

    /// <summary>Where the mount step puts a level's settings for the loader: .mount\settings\&lt;zone&gt;.txt.</summary>
    public static string SettingsFolder(string root) => Path.Combine(MountFolder(root), "settings");

    /// <summary>
    /// Each level's settings (settings@1) as the loader applies them, in .mount\settings\&lt;zone&gt;.txt, a line each
    /// (LevelSettings.LoaderLines); settings it can't use are left out, with why. Those no level gives now go.
    /// </summary>
    static List<string> WriteSettings(string root, List<MapLevel> levels)
    {
        var said = new List<string>();
        string folder = SettingsFolder(root);
        var keep = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (MapLevel level in levels)
        {
            if (level.Opened!.Settings is not { IsEmpty: false } settings) continue;
            if (settings.Problem() is { } problem) said.Add($"{level.Name}: some of its settings are left out: {problem}");
            List<string> lines = settings.LoaderLines();
            if (lines.Count == 0) continue;
            string path = Path.Combine(folder, level.Opened.Info!.Zone! + ".txt");
            keep.Add(path);
            string text = string.Join("\n", lines) + "\n";
            if (!File.Exists(path) || File.ReadAllText(path) != text)
            {
                Directory.CreateDirectory(folder);
                File.WriteAllText(path, text);
            }
            said.Add($"{level.Name}: {lines.Count} setting(s) applied when it loads");
        }
        if (Directory.Exists(folder))
            foreach (string old in Directory.EnumerateFiles(folder, "*.txt"))
                if (!keep.Contains(old)) File.Delete(old);
        return said;
    }

    /// <summary>
    /// The custom missions pack built from these missions, if they or the pack changed since the last mount (the
    /// editor's Build pack builds it from your missions alone; this notices). With none, the pack's archives go.
    /// </summary>
    static List<string> BuildMissions(string gameFolder, string root, CustomMissionList combined, string? squads, string? vehicleGroups)
    {
        var said = new List<string>();
        string misc = Path.Combine(MissionPack.PackFolder(root), "dlcp07_misc.vpp_pc");
        string keyFile = MissionsKeyFile(root);
        if (combined.Missions.Count == 0)
        {
            bool had = false;
            foreach (string file in new[] { "dlcp07_misc.vpp_pc", "dlcp07_missions.vpp_pc" })
            {
                string path = Path.Combine(MissionPack.PackFolder(root), file);
                if (File.Exists(path)) { File.Delete(path); had = true; }
            }
            if (File.Exists(keyFile)) File.Delete(keyFile);
            if (had) said.Add("No custom missions: the custom missions pack was taken away");
            return said;
        }
        string Stamp() => File.Exists(misc) ? $"{File.GetLastWriteTimeUtc(misc).Ticks}:{new FileInfo(misc).Length}" : "none";
        string content = Convert.ToHexString(SHA256.HashData(
            JsonSerializer.SerializeToUtf8Bytes(combined).Concat(Encoding.UTF8.GetBytes((squads ?? "") + "\0" + (vehicleGroups ?? ""))).ToArray()));
        string[] key = File.Exists(keyFile) ? File.ReadAllLines(keyFile) : [];
        if (key.Length == 2 && key[0] == content && key[1] == Stamp())
        {
            said.Add($"Custom missions pack: up to date ({combined.Missions.Count} missions, {combined.Hubs.Count} hubs)");
            return said;
        }
        try
        {
            MissionPack.Build(gameFolder, root, combined, squads ?? GameTables.Table(gameFolder, root, "squads.xtbl"),
                              vehicleGroups ?? GameTables.Table(gameFolder, root, "spawn_group_vehicle.xtbl"));
            File.WriteAllLines(keyFile, [content, Stamp()]);
            said.Add($"Custom missions pack built: {combined.Missions.Count} missions, {combined.Hubs.Count} hubs, {combined.Sectors.Count} sectors");
        }
        catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException or NotSupportedException)
        {
            said.Add("The custom missions pack wasn't built: " + ex.Message);
        }
        return said;
    }

    static readonly JsonSerializerOptions PlanJson = new()
    {
        WriteIndented = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    static void WritePlan(string root, List<MapLevel> levels, List<string> played)
    {
        var plan = new
        {
            formatVersion = LevelFile.WrittenVersion,
            mountedAt = DateTime.UtcNow,
            playedMissions = played,
            levels = levels.Select(l => new
            {
                name = l.Name, place = l.Place, path = l.Path, built = l.Built ? true : (bool?)null, state = l.State, problem = l.Problem,
                replacedBy = l.LostTo, id = l.Opened?.Info?.Id, version = l.Opened?.Info?.Version, title = l.Opened?.Info?.Title.Best(),
                mode = l.Opened?.Info?.Mode, mapList = l.Opened?.Menu?.Mode,
                missions = l.Content.Missions.Select(m => m.Name).ToList(), hubs = l.Content.Hubs.Select(h => h.Name).ToList(),
                notes = l.Notes.Count > 0 ? l.Notes : null,
            }).ToList(),
        };
        string path = PlanFile(root);
        File.WriteAllText(path + ".new", JsonSerializer.Serialize(plan, PlanJson));
        File.Move(path + ".new", path, overwrite: true);
    }

    // ---- Adding ----------------------------------------------------------------------------------

    /// <summary>
    /// Puts a level into user_maps: a .vpp_pc into single\, ruin\ or infestation\ (by its info's mode), a ZIP's packfiles the same
    /// way. Replaces one of the same name there, and switches it on.
    /// The packfiles put in.
    /// </summary>
    public static List<string> Add(string root, string file)
    {
        var added = new List<string>();
        if (file.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
        {
            string temp = Path.Combine(Path.GetTempPath(), $"rfal_{Guid.NewGuid():N}");
            Directory.CreateDirectory(temp);
            try
            {
                using (ZipArchive zip = ZipFile.OpenRead(file))
                    foreach (ZipArchiveEntry entry in zip.Entries.Where(e => e.Name.EndsWith(LevelFile.Extension, StringComparison.OrdinalIgnoreCase)))
                    {
                        string out1 = Path.Combine(temp, entry.Name);  // (its name alone: never a path out of temp)
                        entry.ExtractToFile(out1, overwrite: true);
                        added.AddRange(Add(root, out1));
                    }
                if (added.Count == 0) throw new InvalidDataException($"{Path.GetFileName(file)} has no {LevelFile.Extension} levels in it");
            }
            finally { Directory.Delete(temp, recursive: true); }
        }
        else if (file.EndsWith(LevelFile.Extension, StringComparison.OrdinalIgnoreCase))
        {
            LevelFile.Opened opened = LevelFile.Read(file);  // (checked first: a broken level isn't put in)
            string place = PlaceOf(opened.Info?.Mode);
            string dest = Path.Combine(PlaceFolder(root, place), Path.GetFileName(file));
            Directory.CreateDirectory(PlaceFolder(root, place));
            if (!Path.GetFullPath(dest).Equals(Path.GetFullPath(file), StringComparison.OrdinalIgnoreCase))
            {
                File.Copy(file, dest + ".new", overwrite: true);
                File.Move(dest + ".new", dest, overwrite: true);
            }
            SetOff(root, NameOf(dest), false);
            added.Add(dest);
        }
        else throw new InvalidOperationException($"{Path.GetFileName(file)} isn't a level ({LevelFile.Extension}, or a .zip of them)");
        return added;
    }

    /// <summary>A packfile in user_maps by name (the one the game gets, if there are several), or null.</summary>
    public static MapLevel? Find(List<MapLevel> levels, string name)
    {
        name = NameOf(name);
        var same = levels.Where(l => l.Name.Equals(name, StringComparison.OrdinalIgnoreCase)).ToList();
        return same.LastOrDefault(l => l.LostTo == null && !l.Off) ?? same.LastOrDefault();
    }
}
