using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using RfaFormats;
using RfaFormats.Missions;
using RfaFormats.Packages;

namespace RfaEditor;

// Export level: a level as an RFAL v2 level packfile to share (LevelFile, docs/rfal-2.md): the editor's own level, its
// archive with every edit folded in plus its info file, missions, hubs, sectors and pictures, as <zone>.vpp_pc; or the
// missions on one of the game's levels alone, as <id>.vpp_pc. A Ruin or Infestation level the editor made (New level)
// carries its menu too: its rows in the map lists, its name in each language and its pictures (LevelMenu). Players drop
// it in user_maps\single\, ruin\ or infestation\ (or use the
// launcher's CUSTOM LEVELS, ADD). From the mission builder (its Export level... button), or with no editor window:
// RfaEditor.exe --export-level <level> (the launcher's CUSTOM LEVELS, EXPORT... on one of your levels).
// The details asked for are kept for the next export (build\dlc07\package_details\<level>.json).
static class LevelExport
{
    static readonly JsonSerializerOptions DetailsJson = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    static string DetailsFile(string root, string level) => Path.Combine(root, "build", "dlc07", "package_details", level + ".json");

    /// <summary>The level's settings (settings@1) for its export, which you edit: build\dlc07\package_details\&lt;level&gt;_settings.json.</summary>
    public static string SettingsFile(string root, string level) => Path.Combine(root, "build", "dlc07", "package_details", level + "_settings.json");

    /// <summary>The level's settings from <see cref="SettingsFile"/>, or null with none; throws with why they can't be used.</summary>
    public static LevelSettings? ReadSettings(string root, string level)
    {
        string file = SettingsFile(root, level);
        if (!File.Exists(file)) return null;
        LevelSettings settings;
        try { settings = LevelSettings.Parse(File.ReadAllBytes(file)); }
        catch (JsonException ex) { throw new InvalidDataException($"its settings ({file}) aren't readable JSON: {ex.Message}"); }
        if (settings.Problem() is { } problem) throw new InvalidDataException($"its settings ({file}): {problem}");
        return settings.IsEmpty ? null : settings;
    }

    /// <summary>A level's own archive (build\pc\cache\&lt;level&gt;.vpp_pc in overrides\), or null for one of the game's.</summary>
    public static string? OwnArchive(Workspace workspace, string level)
    {
        string archive = $@"build\pc\cache\{level}.vpp_pc";
        return workspace.IsNewArchive(archive) ? archive : null;
    }

    /// <summary>An archive of the editor's with every file as the game sees it (its containers' edits, ns_base with the zone, ... folded in).</summary>
    public static (string FileName, byte[] Data) BakeArchive(Workspace workspace, string archive)
    {
        Packfile own = workspace.Archive(archive);
        var files = own.Entries.Select(e => (e.Name, workspace.Read(archive, e.Name))).ToList();
        string temp = Path.Combine(Path.GetTempPath(), $"rfa_export_{Guid.NewGuid():N}.vpp_pc");
        try
        {
            Packfile.Write(temp, files, own.IsCompressed);
            return (Path.GetFileName(archive), File.ReadAllBytes(temp));
        }
        finally
        {
            if (File.Exists(temp)) File.Delete(temp);
        }
    }

    /// <summary>What a level's package holds: its missions, hubs and sectors in the custom missions list.</summary>
    public static CustomMissionList ContentOf(CustomMissionList list, string level)
    {
        bool Here(string l) => l.Equals(level, StringComparison.OrdinalIgnoreCase);
        return new CustomMissionList
        {
            Missions = list.Missions.Where(m => Here(m.Level)).ToList(),
            Hubs = list.Hubs.Where(h => Here(h.Level)).ToList(),
            Sectors = list.Sectors.Where(s => Here(s.Level)).ToList(),
        };
    }

    const string Tables = @"build\pc\cache\table.vpp_pc", Misc = @"build\pc\cache\misc.vpp_pc";

    /// <summary>
    /// What lists one of the editor's levels in its game mode's map list, as New level wrote it in overrides\: its row
    /// (Ruin's wrecking_crew_maps, Infestation's mp_levels with its rf4_mp_pregame row), its own spawn resources (if the
    /// game hasn't the entry its row names), its name and description in each language (those the game hasn't), and
    /// its own pictures. Null if no map list has it.
    /// </summary>
    public static LevelMenu? MenuOf(Workspace workspace, string level)
    {
        var menu = new LevelMenu();
        string Text(string archive, string name)
        {
            try { return System.Text.Encoding.Latin1.GetString(workspace.Read(archive, name)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { return ""; }
        }
        byte[]? Original(string archive, string name)
        {
            try
            {
                Packfile pack = Packfile.Open(Path.Combine(workspace.GameFolder, archive));
                return pack.Find(name) is { } e ? pack.Read(e) : null;
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { return null; }
        }
        var tags = new List<string>();
        var images = new List<string>();
        string? resources = null;
        foreach (var (table, rowTag, keyTag) in new[] { LevelMenu.Tables[0], LevelMenu.Tables[1] })
        {
            if (LevelMenu.Row(Text(Tables, table), rowTag, keyTag, level) is not { } row) continue;
            menu.Rows[table] = row;
            string? Value(string tag) => System.Text.RegularExpressions.Regex.Match(row, $@"<{tag}>([^<]*)</{tag}>") is { Success: true } m ? m.Groups[1].Value.Trim() : null;
            foreach (string tag in new[] { "display_name", "display_name_uppercase", "Display_name", "Display_name_uppercase", "Description" })
                if (Value(tag) is { Length: > 0 } t) tags.Add(t);
            foreach (string tag in new[] { "image_name", "level_image_name", "Load_image" })
                if (Value(tag) is { Length: > 0 } i) images.Add(i);
            resources ??= Value("resource_reservation") is { Length: > 0 } r ? r : null;
            if (table == "mp_levels.xtbl" && LevelMenu.Row(Text(Tables, "rf4_mp_pregame.xtbl"), "pregame", "Name", level) is { } pregame)
            {
                menu.Rows["rf4_mp_pregame.xtbl"] = pregame;
                // Its pre-game lines (the Infestation builder's own strings), and the banner its script shows (line 1 in capitals).
                foreach (System.Text.RegularExpressions.Match line in System.Text.RegularExpressions.Regex.Matches(pregame, @"<display_\d>([^<]*)</display_\d>"))
                    if (line.Groups[1].Value.Trim() is { Length: > 0 } t) tags.Add(t);
                tags.Add(RfaFormats.Levels.InfestationSetup.Tags(level).Banner);
            }
            break;  // (in one mode's list)
        }
        if (menu.Rows.Count == 0) return null;
        // Its own spawn resources: those the game hasn't.
        if (resources != null && Original(Tables, "spawn_resource.xtbl") is { } gameSpawn &&
            LevelMenu.Row(System.Text.Encoding.Latin1.GetString(gameSpawn), "spawn_resource_entry", "Name", resources) == null &&
            LevelMenu.Row(Text(Tables, "spawn_resource.xtbl"), "spawn_resource_entry", "Name", resources) is { } entry)
            menu.Rows["spawn_resource.xtbl"] = entry;
        // Its name, in each language: the strings the game hasn't.
        foreach (PackfileEntry file in workspace.Archive(Misc).Entries)
        {
            if (LevelMenu.LanguageOf(file.Name) is not { } language) continue;
            byte[] strings = workspace.Read(Misc, file.Name);
            byte[]? original = Original(Misc, file.Name);
            foreach (string tag in tags.Distinct(StringComparer.OrdinalIgnoreCase))
            {
                if (original != null && LevelMenu.ReadString(original, tag) != null) continue;
                if (LevelMenu.ReadString(strings, tag) is not { } text) continue;
                if (!menu.Strings.TryGetValue(tag, out var texts)) menu.Strings[tag] = texts = new(StringComparer.OrdinalIgnoreCase);
                texts[language] = text;
            }
        }
        // Its own pictures (the containers New level wrote beside interface.vpp_pc).
        foreach (string image in images.Distinct(StringComparer.OrdinalIgnoreCase))
        {
            string container = Path.Combine(workspace.OverridesFolder, "build", "pc", "cache", image + ".str2_pc");
            if (File.Exists(container)) menu.Images[image] = File.ReadAllBytes(container);
        }
        return menu;
    }

    /// <summary>
    /// The level's missions' own squads and vehicle groups (tables@1): those its missions use that the game's tables
    /// (as the game has them, and Path to War's, which players have too) haven't but yours (overrides\) have, added to
    /// <paramref name="menu"/> (made if null). Null if none and no menu.
    /// </summary>
    public static LevelMenu? WithTableRows(Workspace workspace, CustomMissionList content, LevelMenu? menu)
    {
        var squads = content.Missions.SelectMany(m => MissionPack.SquadsOf(m).Select(q => q.Squad))
                            .Concat(content.Hubs.SelectMany(h => h.Givers.Select(g => g.Squad)));
        var groups = content.Missions.SelectMany(m => MissionPack.RidesOf(m)).Where(r => r.Kind == VehicleKind.Vehicle).Select(r => r.Type);
        foreach (var (table, names) in new[] { ("squads.xtbl", squads), ("spawn_group_vehicle.xtbl", groups) })
        {
            if (LevelMenu.TableOf(table) is not { } t) continue;
            string archive = LevelMenu.ArchiveOf(workspace.GameFolder, table);
            string mine;
            try { mine = System.Text.Encoding.Latin1.GetString(workspace.Read(archive, table)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { continue; }
            string? original = null;
            try
            {
                Packfile pack = Packfile.Open(Path.Combine(workspace.GameFolder, archive));
                if (pack.Find(table) is { } e) original = System.Text.Encoding.Latin1.GetString(pack.Read(e));
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { }
            var known = MissionPack.SquadNames(workspace.GameFolder, table == "squads.xtbl" ? original : null).ToHashSet(StringComparer.OrdinalIgnoreCase);
            var rows = new System.Text.StringBuilder();
            foreach (string name in names.Select(n => n.Trim()).Where(n => n.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase))
            {
                if (original != null && LevelMenu.Row(original, t.Row, t.Key, name) != null) continue;  // the game's own
                if (table == "squads.xtbl" && known.Contains(name)) continue;                          // (or Path to War's)
                if (LevelMenu.Row(mine, t.Row, t.Key, name) is { } row) rows.Append(row);
            }
            if (rows.Length == 0) continue;
            menu ??= new LevelMenu();
            menu.Rows[table] = rows.ToString();
        }
        return menu;
    }

    /// <summary>The missions' thumbnails, as the package carries them.</summary>
    public static Dictionary<string, byte[]> Thumbnails(string root, CustomMissionList content)
    {
        var thumbnails = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (CustomMission m in content.Missions)
            if (File.Exists(MissionPack.ThumbnailFile(root, m.Name))) thumbnails[m.Name] = File.ReadAllBytes(MissionPack.ThumbnailFile(root, m.Name));
        return thumbnails;
    }

    /// <summary>
    /// Says what's wrong with exporting this content, if anything, asking where it can go on without part of it
    /// (a game level's hubs and sectors, which live in its zone). False: don't export.
    /// </summary>
    public static bool Check(Window? owner, string level, bool own, CustomMissionList content)
    {
        if (content.Missions.Count == 0 && content.Hubs.Count == 0 && !own)
        {
            Say(owner, $"{level} has no missions or hubs to share yet.");
            return false;
        }
        if (!own && (content.Hubs.Count > 0 || content.Sectors.Count > 0))
        {
            if (Ask(owner, $"{level} is one of the game's levels: its hubs and sectors live in its zone, which isn't shared, so only its missions go in the package. Go on?") != MessageBoxResult.OK)
                return false;
            content.Hubs.Clear();
            content.Sectors.Clear();
            if (content.Missions.Count == 0) return false;
        }
        foreach (CustomMission m in content.Missions)
            if (m.Problem() is { } problem)
            {
                Say(owner, $"{m.Name}: {problem}");
                return false;
            }
        return true;
    }

    static void Say(Window? owner, string text)
    {
        if (owner != null) MessageBox.Show(owner, text, "Export level");
        else MessageBox.Show(text, "Export level");
    }

    static MessageBoxResult Ask(Window? owner, string text) =>
        owner != null ? MessageBox.Show(owner, text, "Export level", MessageBoxButton.OKCancel)
                      : MessageBox.Show(text, "Export level", MessageBoxButton.OKCancel);

    /// <summary>The packfile's name: the level's archive's for a level of its own, else the id's.</summary>
    public static string PackfileName(LevelInfo details, string? archiveFileName) =>
        archiveFileName ?? LevelInfo.PackfileNameOf(details.Id) + LevelFile.Extension;

    /// <summary>Where to save the level packfile (its name is fixed: the game finds a level by it); null if cancelled.</summary>
    public static string? AskWhere(Window? owner, string fileName)
    {
        var save = new Microsoft.Win32.SaveFileDialog
        {
            Title = "Export level: where to (the file keeps its name, " + fileName + ")", FileName = fileName,
            Filter = $"Level packfiles (*{LevelFile.Extension})|*{LevelFile.Extension}", DefaultExt = LevelFile.Extension,
        };
        if ((owner != null ? save.ShowDialog(owner) : save.ShowDialog()) != true) return null;
        return Path.Combine(Path.GetDirectoryName(save.FileName)!, fileName);
    }

    /// <summary>
    /// Writes the level packfile: the baked archive (if any) put in a file of its own name first, as LevelFile.Write
    /// reads it. Its path: in <paramref name="path"/>'s folder, named after the archive (the game finds the level by it).
    /// </summary>
    public static string WriteLevel(string path, LevelInfo info, (string FileName, byte[] Data)? archive, CustomMissionList content,
                                    IReadOnlyDictionary<string, byte[]> thumbnails, byte[]? preview, LevelMenu? menu = null,
                                    IReadOnlyDictionary<string, byte[]>? replacements = null, LevelSettings? settings = null)
    {
        if (archive is { } named) path = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(path))!, named.FileName);
        string? temp = null;
        try
        {
            string? source = null;
            if (archive is { } a)
            {
                temp = Path.Combine(Path.GetTempPath(), $"rfa_export_{Guid.NewGuid():N}");
                Directory.CreateDirectory(temp);
                source = Path.Combine(temp, a.FileName);
                File.WriteAllBytes(source, a.Data);
            }
            LevelFile.Write(path, info, source, content, thumbnails, preview, menu, replacements, settings: source != null ? settings : null);
            return path;
        }
        finally
        {
            if (temp != null && Directory.Exists(temp)) Directory.Delete(temp, recursive: true);
        }
    }

    /// <summary>
    /// With no editor window (RfaEditor.exe --export-level &lt;level&gt;): asks the level's details and where to save it,
    /// writes it, and says how it went. Exit code: 0 exported, 1 not (cancelled, or nothing to export), 2 it failed.
    /// </summary>
    public static int FromCommandLine(Workspace workspace, string level) => Export(null, workspace, level, null);

    /// <summary>
    /// Your overrides that can go with a level as its own copies of game files (replacements@1, used only while it is
    /// loaded): files in overrides\&lt;game archive&gt;\ that aren't tables, scripts or strings. Name → path, the first of a name.
    /// </summary>
    public static Dictionary<string, string> OverrideFiles(string overridesFolder, string gameFolder)
    {
        var files = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (!Directory.Exists(overridesFolder)) return files;
        foreach (string archive in Directory.EnumerateDirectories(overridesFolder, "*.vpp_pc", SearchOption.AllDirectories))
        {
            if (!File.Exists(Path.Combine(gameFolder, Path.GetRelativePath(overridesFolder, archive)))) continue;  // (a game archive's)
            foreach (string file in Directory.EnumerateFiles(archive))
            {
                string name = Path.GetFileName(file);
                if (LevelFile.IsReplaceable(name) && !name.StartsWith("README", StringComparison.OrdinalIgnoreCase)) files.TryAdd(name, file);
            }
        }
        return files;
    }

    /// <summary>
    /// Exports a level (the editor's Export level, or --export-level): asks its details and where to save it, writes
    /// its packfile and says how it went (in <paramref name="log"/> too, if given). 0 exported, 1 not (cancelled, or
    /// nothing to export), 2 it failed.
    /// </summary>
    public static int Export(Window? owner, Workspace workspace, string level, Action<string>? log, bool toProjects = false)
    {
        string root = workspace.GameFolder;
        try
        {
            CustomMissionList content = ContentOf(CustomMissionList.Load(MissionPack.MissionsFile(root)), level);
            string? archive = OwnArchive(workspace, level);
            if (!Check(owner, level, archive != null, content)) return 1;
            LevelMenu? menu = WithTableRows(workspace, content, archive != null ? MenuOf(workspace, level) : null);
            // A map's name in the game's menus is its title: the window starts with it, and a title changed there renames it.
            string? menuName = archive != null && menu?.Mode != null ? NewLevel.MenuName(workspace, level) : null;
            Answers? answers = AskExport(owner, root, level, archive != null, menu?.Mode, workspace.OverridesFolder, workspace.GameFolder, menuName);
            if (answers == null) return 1;
            LevelInfo details = answers.Info;
            string title = details.Title.Best().Trim();
            if (menuName != null && !title.Equals(menuName, StringComparison.Ordinal) && NewLevel.MenuNameProblem(title) == null)
            {
                foreach (string line in NewLevel.Rename(workspace, level, title))
                {
                    EditorLog.Write($"Export level {level}: renamed: {line}");
                    log?.Invoke($"Export level: {level} renamed: {line}");
                }
                menu = WithTableRows(workspace, content, MenuOf(workspace, level));  // (its strings as they are now)
            }
            Dictionary<string, byte[]>? replacements = archive != null ? answers.Replacements : null;
            string fileName = PackfileName(details, archive != null ? Path.GetFileName(archive) : null);
            // To test: straight into user_maps\projects\ (it loads last, so it wins over an installed copy), no file to save.
            string? path = toProjects ? Path.Combine(UserMaps.PlaceFolder(root, "projects"), fileName) : AskWhere(owner, fileName);
            if (path == null) return 1;
            (string FileName, byte[] Data)? baked = archive != null ? BakeArchive(workspace, archive) : null;
            // The preview: the first mission's thumbnail, if it has one (there's no view to take a picture of here).
            var thumbnails = Thumbnails(root, content);
            byte[]? preview = thumbnails.Values.FirstOrDefault();
            LevelSettings? settings = archive != null ? ReadSettings(root, level) : null;
            path = WriteLevel(path, details, baked, content, thumbnails, preview, menu, replacements, settings);
            string said = $"{details.Title} {details.Version} exported ({new FileInfo(path).Length / 1024:N0} KB): {path}\n\n" +
                          (toProjects ? "It's in user_maps\\projects\\ for testing: start the game to play it as players will. Delete it from there when you're done."
                                      : $"Players add it with the launcher's CUSTOM LEVELS > ADD, or drop it in user_maps\\{UserMaps.PlaceOf(details.Mode)}\\.");
            string logged = $"{details.Title} {details.Version} exported to {path}: " +
                            (baked != null ? $"the level {baked.Value.FileName}, " : $"missions on the game's {level}, ") +
                            $"{content.Missions.Count} missions, {content.Hubs.Count} hubs, {content.Sectors.Count} sectors" +
                            (menu?.Mode is { } listed ? $", in the {listed} map list" : "") +
                            (replacements is { Count: > 0 } ? $", {replacements.Count} included override(s)" : "") +
                            (settings != null ? $", {settings.LoaderLines().Count} setting(s)" : "");
            if (toProjects)
                foreach (string line in UserMaps.Mount(root, root, out _)) log?.Invoke("  user_maps: " + line);
            EditorLog.Write($"Export level {level}: {logged}");
            log?.Invoke($"Export level: {logged}");
            if (owner != null) MessageBox.Show(owner, said, "Export level");
            else MessageBox.Show(said, "Export level");
            return 0;
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or InvalidDataException or UnauthorizedAccessException or JsonException or NotSupportedException)
        {
            EditorLog.Write($"Export level {level}: not exported: {ex.Message}");
            log?.Invoke($"Export level: {level} wasn't exported: {ex.Message}");
            if (owner != null) MessageBox.Show(owner, $"{level} wasn't exported: {ex.Message}", "Export level", MessageBoxButton.OK, MessageBoxImage.Warning);
            else MessageBox.Show($"{level} wasn't exported: {ex.Message}", "Export level", MessageBoxButton.OK, MessageBoxImage.Warning);
            return 2;
        }
    }

    /// <summary>What the details window keeps between exports (build\dlc07\package_details\&lt;level&gt;.json).</summary>
    public sealed class Details
    {
        public string Title { get; set; } = "";
        public string Id { get; set; } = "";
        public string Version { get; set; } = "1.0.0";
        public string Author { get; set; } = "";
        public string Description { get; set; } = "";
        public string Mode { get; set; } = "single";
    }

    /// <summary>What the export window answers: the level's details, and the overrides that go with it (none: empty).</summary>
    public sealed record Answers(LevelInfo Info, Dictionary<string, byte[]> Replacements);

    /// <summary>
    /// The export window: the level's title, author, version, description and mode (the last export's kept), and under
    /// More options its id, its settings file and which of your overrides go with it. Null if cancelled.
    /// </summary>
    public static Answers? AskExport(Window? owner, string root, string levelName, bool own, string? listedMode,
                                     string overridesFolder, string gameFolder, string? menuName = null)
    {
        string detailsFile = DetailsFile(root, levelName);
        Details details;
        try { details = File.Exists(detailsFile) ? JsonSerializer.Deserialize<Details>(File.ReadAllText(detailsFile), DetailsJson) ?? new() : new(); }
        catch (Exception ex) when (ex is IOException or JsonException) { details = new(); }
        if (menuName != null) details.Title = menuName;  // (a map's title is its name in the game's menus)
        if (details.Title.Length == 0) details.Title = levelName;
        if (!details.Id.Contains('.')) details.Id = LevelInfo.IdFrom(details.Author, details.Title);
        details.Version = SemVersion.FromLoose(details.Version).ToString();
        if (listedMode != null) details.Mode = listedMode;  // (its map list says)
        if (!LevelInfo.Modes.Contains(details.Mode)) details.Mode = "single";

        var window = new Window
        {
            Title = $"Export {levelName}", Owner = owner, SizeToContent = SizeToContent.WidthAndHeight, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = owner != null ? WindowStartupLocation.CenterOwner : WindowStartupLocation.CenterScreen,
        };
        if (Application.Current?.TryFindResource("WindowBrush") is System.Windows.Media.Brush back) window.Background = back;
        if (Application.Current?.TryFindResource("TextBrush") is System.Windows.Media.Brush fore) window.Foreground = fore;
        var panel = new StackPanel { Margin = new Thickness(12), Width = 420 };
        panel.Children.Add(new TextBlock
        {
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 8), Opacity = 0.8,
            Text = own ? $"{levelName} and its missions, as one file to share."
                       : $"Your missions on {levelName} (a level players already have), as one file to share.",
        });
        Grid NewGrid()
        {
            var g = new Grid();
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(90) });
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            return g;
        }
        void Row(Grid g, string label, FrameworkElement input, string tip, bool tall = false)
        {
            int row = g.RowDefinitions.Count;
            g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var text = new TextBlock { Text = label, Margin = new Thickness(0, 4, 10, 4), VerticalAlignment = tall ? VerticalAlignment.Top : VerticalAlignment.Center, ToolTip = tip };
            input.Margin = new Thickness(0, 3, 0, 3);
            input.ToolTip = tip;
            Grid.SetRow(text, row);
            Grid.SetRow(input, row);
            Grid.SetColumn(input, 1);
            g.Children.Add(text);
            g.Children.Add(input);
        }
        TextBox Field(Grid g, string label, string value, string tip, bool tall = false)
        {
            var box = new TextBox { Text = value };
            if (tall) { box.AcceptsReturn = true; box.TextWrapping = TextWrapping.Wrap; box.Height = 54; box.VerticalScrollBarVisibility = ScrollBarVisibility.Auto; }
            Row(g, label, box, tip, tall);
            return box;
        }
        Grid grid = NewGrid();
        TextBox title = Field(grid, "Title", details.Title, menuName != null
            ? "The name players see, in the launcher and in the game's map list (changing it here renames the map, as Rename level does)"
            : "The name players see");
        TextBox author = Field(grid, "Author", details.Author, "Your name");
        TextBox version = Field(grid, "Version", details.Version, "1.0.0 to start; give each update a higher one (1.1.0, 2.0.0)");
        TextBox description = Field(grid, "Description", details.Description, "A line or two (optional)", tall: true);
        // The mode follows from the level: a Ruin or Infestation map is one with its row in that map list (New level
        // makes it); anything else is single-player missions, played under CUSTOM MISSIONS.
        string modeChosen = listedMode ?? "single";
        var mode = new TextBlock
        {
            Text = listedMode != null ? $"{listedMode} (in the {listedMode} map list)" : "single (missions, under CUSTOM MISSIONS)",
            VerticalAlignment = VerticalAlignment.Center,
        };
        Row(grid, "Mode", mode, listedMode != null ? $"Set by its row in the {listedMode} map list"
                                                   : "A Ruin or Infestation map is a level made with New level in that mode, with its row in the map list");
        panel.Children.Add(grid);

        // More options: the id, the settings file, the overrides that go with it.
        Grid more = NewGrid();
        TextBox id = Field(more, "Id", details.Id, "author.name, made from the author and title. Keep it the same for every update");
        string Suggested() => LevelInfo.IdFrom(author.Text, title.Text);
        string lastSuggested = Suggested();
        void Suggest(object? _, TextChangedEventArgs __)
        {
            if (id.Text == lastSuggested || id.Text.Length == 0) id.Text = Suggested();
            lastSuggested = Suggested();
        }
        title.TextChanged += Suggest;
        author.TextChanged += Suggest;
        string settingsFile = SettingsFile(root, levelName);
        var boxes = new List<CheckBox>();
        Dictionary<string, string> overrides = own ? OverrideFiles(overridesFolder, gameFolder) : new();
        if (own)
        {
            var edit = new Button { Content = File.Exists(settingsFile) ? "Edit settings..." : "Add settings...", HorizontalAlignment = HorizontalAlignment.Left, Padding = new Thickness(8, 1, 8, 1) };
            edit.Click += (_, _) =>
            {
                try
                {
                    if (!File.Exists(settingsFile))
                    {
                        Directory.CreateDirectory(Path.GetDirectoryName(settingsFile)!);
                        File.WriteAllText(settingsFile, LevelSettings.Template());
                    }
                    edit.Content = "Edit settings...";
                    System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(settingsFile) { UseShellExecute = true });
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.ComponentModel.Win32Exception)
                {
                    MessageBox.Show(window, $"Couldn't open {settingsFile}: {ex.Message}", "Export level");
                }
            };
            Row(more, "Settings", edit, "The time of day, clock, music, lighting and fog while the level is loaded (docs\\rfal-2.md, settings@1). Optional");
            if (overrides.Count > 0)
            {
                var list = new StackPanel();
                foreach (var (name, path) in overrides.OrderBy(f => f.Key, StringComparer.OrdinalIgnoreCase))
                {
                    var box = new CheckBox { Content = $"{name}  ({new FileInfo(path).Length / 1024:N0} KB)", Tag = name, Margin = new Thickness(0, 1, 0, 1) };
                    boxes.Add(box);
                    list.Children.Add(box);
                }
                Row(more, "Include", new ScrollViewer { Content = list, MaxHeight = 140, VerticalScrollBarVisibility = ScrollBarVisibility.Auto },
                    "Your overrides this level needs: players get them only while this level is loaded. Tables, scripts and strings can't go", tall: true);
            }
        }
        panel.Children.Add(new Expander { Header = "More options", Content = more, Margin = new Thickness(0, 6, 0, 0) });

        var problem = new TextBlock { Foreground = System.Windows.Media.Brushes.OrangeRed, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 6, 0, 0) };
        panel.Children.Add(problem);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 10, 0, 0) };
        var ok = new Button { Content = "Export", IsDefault = true, MinWidth = 80, Margin = new Thickness(0, 0, 6, 0) };
        var cancel = new Button { Content = "Cancel", IsCancel = true, MinWidth = 80 };
        buttons.Children.Add(ok);
        buttons.Children.Add(cancel);
        panel.Children.Add(buttons);
        window.Content = panel;

        LevelInfo? result = null;
        ok.Click += (_, _) =>
        {
            var info = new LevelInfo
            {
                Id = id.Text.Trim(), Version = version.Text.Trim(), Mode = modeChosen,
                Title = new LocalText(title.Text.Trim()),
                Description = description.Text.Trim().Length > 0 ? new LocalText(description.Text.Trim()) : null,
                Authors = [new LevelAuthor { Name = author.Text.Trim() }],
                MadeWith = "RFA-Mod editor",
            };
            if (info.Problem() is { } wrong) { problem.Text = wrong; return; }
            if (menuName != null && NewLevel.MenuNameProblem(title.Text) is { } badName) { problem.Text = "Title: " + badName; return; }
            if (own)
                try { ReadSettings(root, levelName); }
                catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { problem.Text = ex.Message; return; }
            result = info;
            window.DialogResult = true;
        };
        if (window.ShowDialog() != true || result == null) return null;
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(detailsFile)!);
            File.WriteAllText(detailsFile, JsonSerializer.Serialize(new Details
            {
                Title = title.Text.Trim(), Id = result.Id, Version = result.Version, Author = author.Text.Trim(),
                Description = description.Text.Trim(), Mode = result.Mode,
            }, DetailsJson));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        var replacements = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (CheckBox box in boxes.Where(b => b.IsChecked == true))
            replacements[(string)box.Tag] = File.ReadAllBytes(overrides[(string)box.Tag]);
        return new Answers(result, replacements);
    }
}
