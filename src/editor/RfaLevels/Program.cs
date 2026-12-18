using System.Text.RegularExpressions;
using RfaFormats;
using RfaFormats.Missions;
using RfaFormats.Packages;

namespace RfaLevels;

/// <summary>
/// Custom levels for players with RFA-Mod or only its Runtime: RFAL v2 level packfiles (docs/rfal-2.md) in RFA-Mod's
/// user_maps\, one packfile per level. It needs the loader (rfa_loader.dll serves the packfiles and puts CUSTOM
/// MISSIONS in the menu), not the editor.
///
///   RfaLevels.exe &lt;file&gt;...          add levels (.vpp_pc, or a .zip of them); what dropping files on it does
///   RfaLevels.exe add &lt;file&gt;...
///   RfaLevels.exe remove &lt;name&gt;        to the recycle bin
///   RfaLevels.exe on|off &lt;name&gt;        switch one on or off
///   RfaLevels.exe first-level &lt;level&gt;  play its missions first (when there are more than the game holds); - for none
///   RfaLevels.exe mount               what the launcher runs before the game starts
///   RfaLevels.exe list [--plain]      the levels in user_maps
///   RfaLevels.exe check &lt;file&gt;        what a level packfile holds, and whether it can be used
///   RfaLevels.exe features            the RFAL features this RFA-Mod has
///   --game &lt;folder&gt; and --root &lt;folder&gt; before the command: the game's folder, and RFA-Mod's (the one with rfa_mods.ini)
/// </summary>
static class Program
{
    static readonly string[] LevelExtensions = [LevelFile.Extension, ".zip"];

    static bool IsLevelFile(string a) => LevelExtensions.Any(e => a.EndsWith(e, StringComparison.OrdinalIgnoreCase));

    static int Main(string[] args)
    {
        // Read by another program (RFAModLauncher.exe): UTF-8, whatever the console's code page.
        if (Console.IsOutputRedirected) Console.OutputEncoding = new System.Text.UTF8Encoding(false);
        // Started by dropping files on it: the window closes at the end, so it waits.
        // (--pause: wait anyway.)
        bool pause = args.Any(a => a.Equals("--pause", StringComparison.OrdinalIgnoreCase)) ||
                     args.Length > 0 && args.All(IsLevelFile);
        args = [.. args.Where(a => !a.Equals("--pause", StringComparison.OrdinalIgnoreCase))];
        int code;
        try { code = Run([.. args]); }
        catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException
                                       or System.Text.Json.JsonException or NotSupportedException)
        {
            Console.ForegroundColor = ConsoleColor.Red;
            Console.WriteLine("Not done: " + ex.Message);
            Console.ResetColor();
            code = 1;
            pause = !Console.IsOutputRedirected;  // (its window would close before it could be read)
        }
        if (pause && !Console.IsOutputRedirected)
        {
            Console.WriteLine();
            Console.WriteLine("Press a key to close.");
            try { Console.ReadKey(true); } catch (InvalidOperationException) { }
        }
        return code;
    }

    static int Run(List<string> args)
    {
        string? game = Option(args, "--game"), root = Option(args, "--root");
        root ??= FindRoot();
        game ??= FindGame(root);
        if (args.Count > 0 && args[0].Equals("features", StringComparison.OrdinalIgnoreCase)) { Features(); return 0; }
        if (args.Count > 0 && args[0].Equals("check", StringComparison.OrdinalIgnoreCase) || args.Count > 0 && args[0].Equals("info", StringComparison.OrdinalIgnoreCase))
        {
            if (args.Count < 2) throw new InvalidOperationException("check what? (a .vpp_pc level packfile)");
            return Check(Path.GetFullPath(args[1]));
        }
        if (game == null)
            throw new InvalidOperationException($"the game's folder isn't known: put RFA-Mod in the game's folder, set GameDir in {Path.Combine(root, "rfa_mods.ini")}, or pass --game <folder>");
        if (!GameFolder.IsGameFolder(game)) throw new InvalidOperationException($"{game} isn't the game's folder (no {GameFolder.ExeName} there)");
        if (!File.Exists(Path.Combine(root, "rfa_loader.dll")))
            Warn($"{root} has no rfa_loader.dll: levels in user_maps need RFA-Mod or its Runtime there to be played");

        if (args.Count == 0) return Menu(game, root);  // started on its own
        string command = args[0].ToLowerInvariant();
        if (IsLevelFile(command)) { command = "add"; args.Insert(0, command); }
        switch (command)
        {
            case "add" or "install":
                if (args.Count < 2) throw new InvalidOperationException("add what? (a .vpp_pc level, or a .zip of them)");
                var installed = args.Skip(1).SelectMany(file => Add(Path.GetFullPath(file), root)).ToList();
                Mount(game, root, quiet: true);
                Console.WriteLine($"Installed {string.Join(", ", installed)}. Restart the game if it is running to play it.");
                return 0;
            case "remove" or "uninstall":
                if (args.Count < 2) throw new InvalidOperationException("remove which? (its name: see list)");
                Remove(game, root, args[1]);
                Mount(game, root, quiet: true);
                return 0;
            case "on" or "off":
                if (args.Count < 2) throw new InvalidOperationException($"switch which {command}? (its name: see list)");
                UserMaps.SetOff(root, args[1], command == "off");
                Console.WriteLine($"{args[1]} is {command}.");
                Mount(game, root, quiet: true);
                return 0;
            case "first" or "first-level":
                if (args.Count < 2) throw new InvalidOperationException("which level's missions first? (- for none)");
                UserMaps.SetFirst(root, args[1] == "-" ? null : args[1]);
                Console.WriteLine(args[1] == "-" ? "No level's missions are put first." : $"{args[1]}'s missions are put first.");
                Mount(game, root, quiet: true);
                return 0;
            case "mount":
                Mount(game, root, quiet: false);
                return 0;
            case "list":
                if (args.Contains("--plain", StringComparer.OrdinalIgnoreCase))
                {
                    ListPlain(game, root);
                    Mine(root);  // and your own, after them
                }
                else List(game, root);
                return 0;
            case "mine":
                Mine(root);
                return 0;
            case "rings":
                if (args.Count < 2) throw new InvalidOperationException("rings into which file?");
                Rings(game, root, args[1]);
                return 0;
            case "names":
                if (args.Count < 2) throw new InvalidOperationException("names of which table? (names vehicles.xtbl [VehicleClass=Flyer])");
                Names(game, root, args[1], args.Count > 2 ? args[2] : null);
                return 0;
            default:
                Usage();
                return 1;
        }
    }

    /// <summary>The levels in user_maps, and what to do with them, until the player quits.</summary>
    static int Menu(string game, string root)
    {
        Console.Title = "RFA-Mod custom levels";
        while (true)
        {
            Console.Clear();
            Console.WriteLine("RFA-Mod custom levels (" + UserMaps.Folder(root) + ")");
            Console.WriteLine();
            List(game, root);
            Console.WriteLine();
            Console.WriteLine("  A  add a level (.vpp_pc, or a .zip of them; or drop one on this window and press Enter)");
            Console.WriteLine("  O  switch one on or off");
            Console.WriteLine("  D  remove one (to the recycle bin)");
            Console.WriteLine("  F  play one level's missions first (when there are more than the game holds)");
            Console.WriteLine("  M  mount again (what the launcher does before the game starts)");
            Console.WriteLine("  Q  quit");
            Console.WriteLine();
            Console.Write("> ");
            string? line = Console.ReadLine()?.Trim().Trim('"');
            if (line == null) return 0;
            try
            {
                if (IsLevelFile(line))
                {
                    Add(line, root);
                    Mount(game, root, quiet: true);
                }
                else switch (line.ToUpperInvariant())
                {
                    case "Q" or "":
                        if (line.Length == 0) continue;
                        return 0;
                    case "A":
                        Console.Write("The file (drop it here): ");
                        string? file = Console.ReadLine()?.Trim().Trim('"');
                        if (!string.IsNullOrEmpty(file))
                        {
                            Add(file, root);
                            Mount(game, root, quiet: true);
                        }
                        break;
                    case "O":
                        if (Pick(game, root, "Switch on or off") is { } o)
                        {
                            UserMaps.SetOff(root, o.Name, !o.Off);
                            Console.WriteLine($"{o.Name} is {(o.Off ? "on" : "off")}.");
                            Mount(game, root, quiet: true);
                        }
                        break;
                    case "D":
                        if (Pick(game, root, "Remove") is { } gone)
                        {
                            Remove(game, root, gone.Name);
                            Mount(game, root, quiet: true);
                        }
                        break;
                    case "F":
                        if (Pick(game, root, "Play first") is { } first)
                        {
                            UserMaps.SetFirst(root, first.Name);
                            Mount(game, root, quiet: true);
                        }
                        break;
                    case "M":
                        Mount(game, root, quiet: false);
                        break;
                    default:
                        continue;
                }
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException
                                           or System.Text.Json.JsonException or NotSupportedException)
            {
                Console.ForegroundColor = ConsoleColor.Red;
                Console.WriteLine("Not done: " + ex.Message);
                Console.ResetColor();
            }
            Console.WriteLine();
            Console.Write("Press Enter to go on.");
            Console.ReadLine();
        }
    }

    static UserMaps.MapLevel? Pick(string game, string root, string what)
    {
        List<UserMaps.MapLevel> levels = UserMaps.Scan(game, root).Where(l => !l.Built).ToList();
        for (int i = 0; i < levels.Count; i++) Console.WriteLine($"  {i + 1}  {levels[i].Name} ({levels[i].Place}, {levels[i].State})  {levels[i].Title}");
        Console.Write($"{what} which (its number)? ");
        return int.TryParse(Console.ReadLine(), out int n) && n >= 1 && n <= levels.Count ? levels[n - 1] : null;
    }

    static List<string> Add(string file, string root)
    {
        Console.WriteLine($"Installing {Path.GetFileName(file)} ...");
        var titles = new List<string>();
        foreach (string path in UserMaps.Add(root, file))
        {
            Console.WriteLine($"  {Path.GetRelativePath(root, path)}");
            LevelFile.Opened opened = LevelFile.Read(path);
            Show(opened);
            titles.Add(opened.Title);
        }
        return titles;
    }

    /// <summary>A level's packfile to the recycle bin (or, where that can't be, to user_maps\removed\).</summary>
    static void Remove(string game, string root, string name)
    {
        List<UserMaps.MapLevel> levels = UserMaps.Scan(game, root);
        UserMaps.MapLevel level = UserMaps.Find(levels, name) ?? throw new InvalidOperationException($"there is no level {name} in user_maps");
        if (level.Built) throw new InvalidOperationException($"{level.Name} is built from the folder user_maps\\projects\\{level.Name}\\: move or delete that folder");
        if (OperatingSystem.IsWindows() && Recycle(level.Path))
            Console.WriteLine($"{Path.GetFileName(level.Path)} is in the recycle bin.");
        else
        {
            string removed = Path.Combine(UserMaps.Folder(root), "removed");
            Directory.CreateDirectory(removed);
            File.Move(level.Path, Path.Combine(removed, Path.GetFileName(level.Path)), overwrite: true);
            Console.WriteLine($"{Path.GetFileName(level.Path)} is moved to user_maps\\removed\\ (delete it there).");
        }
        UserMaps.SetOff(root, level.Name, false);
    }

    // SHFileOperationW (shell32), to send a file to the recycle bin.
    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    struct FileOperation
    {
        public IntPtr Window;
        public uint Function;    // FO_DELETE = 3
        public string From;      // double-NUL-terminated
        public string? To;
        public ushort Flags;     // FOF_ALLOWUNDO 0x40 | FOF_NOCONFIRMATION 0x10 | FOF_SILENT 0x4 | FOF_NOERRORUI 0x400
        public int Aborted;
        public IntPtr Mappings;
        public string? Title;
    }

    [System.Runtime.InteropServices.DllImport("shell32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern int SHFileOperationW(ref FileOperation operation);

    static bool Recycle(string path)
    {
        var op = new FileOperation { Function = 3, From = Path.GetFullPath(path) + "\0\0", Flags = 0x40 | 0x10 | 0x4 | 0x400 };
        return SHFileOperationW(ref op) == 0 && op.Aborted == 0 && !File.Exists(path);
    }

    static void Mount(string game, string root, bool quiet)
    {
        List<string> said = UserMaps.Mount(game, root, out _);
        foreach (string line in said)
            if (!quiet || line.StartsWith("Refused") || line.Contains(" isn't ") || line.StartsWith("Only "))
                Console.WriteLine("  " + line);
    }

    static void Features()
    {
        Console.WriteLine($"RFAL {LevelFile.WrittenVersion} (reads {LevelFile.ReadsMajor}.x)");
        foreach (string f in LevelFile.Features) Console.WriteLine("FEATURE\t" + f);
    }

    /// <summary>What a level packfile holds, and whether it can be used. 0 if so.</summary>
    static int Check(string file)
    {
        LevelFile.Opened opened = LevelFile.Read(file);
        Show(opened);
        Console.WriteLine(opened.Info == null ? "OK: a plain level (no info file)." : "OK.");
        return 0;
    }
    /// <summary>
    /// The entries of one of the game's tables as the game reads it (an override in overrides\ if there is one), for a
    /// program to read (RFAModLauncher.exe's lists of choices for a setting), a line each: NAME, the entry's name, its
    /// Display_Name if it has one, separated by tabs. With "Element=Value", only the entries whose Element is that value
    /// (VehicleClass=Flyer).
    /// </summary>
    static void Names(string game, string root, string table, string? filter)
    {
        string text = GameTables.Table(game, root, table) ?? throw new InvalidOperationException($"the game has no {table}");
        int start = text.IndexOf("<Table>", StringComparison.Ordinal), end = text.IndexOf("</Table>", StringComparison.Ordinal);
        if (start < 0 || end < start) throw new InvalidDataException($"{table} has no <Table>");
        string body = text[(start + 7)..end];
        string? whereElement = null, whereValue = null;
        if (filter != null && filter.IndexOf('=') is > 0 and var eq)
        {
            whereElement = filter[..eq].Trim();
            whereValue = filter[(eq + 1)..].Trim();
        }
        // Each entry: an element of <Table>, its opening tag one tab in, up to the next such tag (closing tags are
        // indented as their children are, so they mark nothing).
        body = body.Replace("\r", "");
        var starts = System.Text.RegularExpressions.Regex.Matches(body, @"\n\t<\w+>").Select(m => m.Index).ToList();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < starts.Count; i++)
        {
            string inner = body[starts[i]..(i + 1 < starts.Count ? starts[i + 1] : body.Length)];
            string? Child(string element)
            {
                var c = System.Text.RegularExpressions.Regex.Match(inner, $@"<{element}>([^<]*)</{element}>");
                return c.Success ? System.Net.WebUtility.HtmlDecode(c.Groups[1].Value).Trim() : null;
            }
            string? name = Child("Name");
            if (string.IsNullOrEmpty(name) || !seen.Add(name)) continue;
            if (whereElement != null && !string.Equals(Child(whereElement), whereValue, StringComparison.OrdinalIgnoreCase)) continue;
            string display = Child("Display_Name") ?? "";
            Console.WriteLine($"NAME\t{name.Replace('\t', ' ')}\t{display.Replace('\t', ' ')}");
        }
    }

    /// <summary>
    /// The game's loading animation's five rings (nano_circle_1 to _5, which its loading screen turns at their own speeds)
    /// cut from the interface's picture sheet (bitmap_sheets.xtbl says where each is, in which texture of
    /// interface-backend.cpeg_pc), for RFAModLauncher.exe to turn the same way while it works: into one file, "RFAR",
    /// their count, then each one's width and height (u32) and its pixels, blue, green, red, alpha, row by row.
    /// RFA-Mod ships no picture of the game's: it is made from the player's own copy.
    /// </summary>
    static void Rings(string game, string root, string file)
    {
        string sheets = GameTables.Table(game, root, "bitmap_sheets.xtbl") ?? throw new InvalidOperationException("the game has no bitmap_sheets.xtbl");
        byte[] header = GameTables.Read(game, root, "interface-backend.cpeg_pc") ?? throw new InvalidOperationException("the game has no interface-backend.cpeg_pc");
        byte[] data = GameTables.Read(game, root, "interface-backend.gpeg_pc") ?? throw new InvalidOperationException("the game has no interface-backend.gpeg_pc");
        var peg = RfaFormats.Textures.PegFile.Read(header, data);
        var decoded = new Dictionary<string, RfaFormats.Textures.RgbaImage>(StringComparer.OrdinalIgnoreCase);
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output);
        writer.Write("RFAR"u8.ToArray());
        writer.Write(5u);
        for (int ring = 1; ring <= 5; ring++)
        {
            string name = $"nano_circle_{ring}";
            int at = sheets.IndexOf($"<Name>{name}</Name>", StringComparison.Ordinal);
            if (at < 0) throw new InvalidDataException($"bitmap_sheets.xtbl has no {name}");
            int sheetAt = sheets.LastIndexOf("<BitmapSheets>", at, StringComparison.Ordinal);
            string sheet = System.Text.RegularExpressions.Regex.Match(sheets[sheetAt..], @"<Name>([^<]*)</Name>").Groups[1].Value;
            int Number(string element) => int.Parse(System.Text.RegularExpressions.Regex.Match(sheets[at..], $@"<{element}>(\d+)</{element}>").Groups[1].Value);
            int x = Number("StartX"), y = Number("StartY"), w = Number("ImageWidth"), h = Number("ImageHeight");
            if (!decoded.TryGetValue(sheet, out var image))
            {
                var texture = peg.Textures.FirstOrDefault(t => Path.GetFileNameWithoutExtension(t.Name).Equals(sheet, StringComparison.OrdinalIgnoreCase))
                              ?? throw new InvalidDataException($"interface-backend.cpeg_pc has no {sheet}");
                decoded[sheet] = image = peg.Decode(texture);
            }
            if (x + w > image.Width || y + h > image.Height) throw new InvalidDataException($"{name} is outside {sheet}");
            writer.Write((uint)w);
            writer.Write((uint)h);
            for (int row = 0; row < h; row++)
                for (int col = 0; col < w; col++)
                {
                    int p = ((y + row) * image.Width + x + col) * 4;
                    writer.Write(image.Pixels[p + 2]);
                    writer.Write(image.Pixels[p + 1]);
                    writer.Write(image.Pixels[p]);
                    writer.Write(image.Pixels[p + 3]);
                }
        }
        writer.Flush();
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(file))!);
        File.WriteAllBytes(file, output.ToArray());
        Console.WriteLine($"RINGS\t{file}");
    }

    /// <summary>
    /// Your own custom missions and hubs (custom_missions.json, the editor's), by level, for a program to read (the
    /// launcher's CUSTOM LEVELS, YOURS), a line each: MINE, the level, its missions and its hubs (comma-separated), how
    /// many of them the game plays of how many ("2/3"), and 1 if the level is one of yours (an archive in overrides\),
    /// separated by tabs.
    /// </summary>
    static void Mine(string root)
    {
        CustomMissionList list = CustomMissionList.Load(MissionPack.MissionsFile(root));
        var playable = Played(root, list);
        var levels = list.Hubs.Select(h => h.Level).Concat(list.Missions.Select(m => m.Level))
                         .Where(l => l.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        // And your Ruin and Infestation levels (New level's: a row in overrides\'s map list, the level's archive in overrides\).
        foreach (var (table, row, key) in new[] { LevelMenu.Tables[0], LevelMenu.Tables[1] })
        {
            string path = Path.Combine(root, "overrides", LevelMenu.TableArchive, table);
            if (!File.Exists(path)) continue;
            foreach (Match m in Regex.Matches(System.Text.Encoding.Latin1.GetString(File.ReadAllBytes(path)), $@"<{row}>.*?</{row}>", RegexOptions.Singleline))
            {
                string level = Regex.Match(m.Value, $@"<{key}>([^<]*)</{key}>").Groups[1].Value.Trim();
                if (level.Length > 0 && File.Exists(Path.Combine(GameTables.ArchiveFolder(root), level + ".vpp_pc")) &&
                    !levels.Contains(level, StringComparer.OrdinalIgnoreCase))
                    levels.Add(level);
            }
        }
        foreach (string level in levels)
        {
            bool Here(string l) => l.Equals(level, StringComparison.OrdinalIgnoreCase);
            var missions = list.Missions.Where(m => Here(m.Level)).Select(m => m.Name).ToList();
            var hubs = list.Hubs.Where(h => Here(h.Level)).Select(h => h.Name).ToList();
            int played = missions.Concat(hubs).Count(playable.Contains);
            bool own = File.Exists(Path.Combine(GameTables.ArchiveFolder(root), level + ".vpp_pc"));
            Console.WriteLine($"MINE\t{level}\t{string.Join(",", missions)}\t{string.Join(",", hubs)}\t{played}/{missions.Count + hubs.Count}\t{(own ? 1 : 0)}");
        }
    }

    /// <summary>The missions and hubs the game plays (the last mount's; before any, the first few of yours).</summary>
    static HashSet<string> Played(string root, CustomMissionList? own = null)
    {
        try
        {
            if (File.Exists(UserMaps.PlanFile(root)))
            {
                using var plan = System.Text.Json.JsonDocument.Parse(File.ReadAllBytes(UserMaps.PlanFile(root)));
                if (plan.RootElement.TryGetProperty("playedMissions", out var played))
                    return played.EnumerateArray().Select(e => e.GetString() ?? "").ToHashSet(StringComparer.OrdinalIgnoreCase);
            }
        }
        catch (Exception ex) when (ex is IOException or System.Text.Json.JsonException or InvalidOperationException) { }
        own ??= CustomMissionList.Load(MissionPack.MissionsFile(root));
        return own.Hubs.Select(h => h.Name).Concat(own.Missions.Select(m => m.Name)).Take(UserMaps.MissionsThatFit).ToHashSet(StringComparer.OrdinalIgnoreCase);
    }

    static string Clean(string? text) => (text ?? "").Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' ');

    /// <summary>
    /// The levels in user_maps for a program to read (RFAModLauncher.exe's CUSTOM LEVELS), a line each, separated by
    /// tabs: LEVEL, its name, its folder (ruin, infestation, single, projects), its state (on, off, refused, replaced), its title,
    /// version, authors, how many of its missions and hubs the game plays of how many ("2/3"), 1 if built from a
    /// project folder, why it's refused or replaced, or what the mount left out of it, and its picture (a .png in
    /// user_maps\.mount\previews\, or empty).
    /// </summary>
    static void ListPlain(string game, string root)
    {
        var playable = Played(root);
        List<UserMaps.MapLevel> levels = UserMaps.Scan(game, root, withPictures: true);
        UserMaps.TidyPreviews(root, levels);
        foreach (UserMaps.MapLevel l in levels)
        {
            CustomMissionList c = l.Content;
            var rows = c.Hubs.Select(h => h.Name).Concat(c.Missions.Select(m => m.Name)).ToList();
            string why = l.Problem ?? (l.LostTo != null ? "replaced by " + Path.GetRelativePath(UserMaps.Folder(root), l.LostTo) : "");
            LevelInfo? info = l.Opened?.Info;
            Console.WriteLine($"LEVEL\t{Clean(l.Name)}\t{l.Place}\t{l.State}\t{Clean(l.Title)}\t{Clean(info?.Version)}\t" +
                              $"{Clean(string.Join(", ", info?.Authors.Select(a => a.Name) ?? []))}\t{rows.Count(playable.Contains)}/{rows.Count}\t{(l.Built ? 1 : 0)}\t{Clean(why)}\t" +
                              Clean(UserMaps.WritePreview(root, l)));
        }
    }

    static void List(string game, string root)
    {
        List<UserMaps.MapLevel> levels = UserMaps.Scan(game, root);
        if (levels.Count == 0) Console.WriteLine($"No levels in {UserMaps.Folder(root)} (single\\, ruin\\, infestation\\, projects\\).");
        foreach (UserMaps.MapLevel l in levels)
        {
            LevelInfo? info = l.Opened?.Info;
            Console.WriteLine($"{l.Place}\\{l.Name}: {l.Title}{(info != null ? " " + info.Version : "")} [{l.State}]" +
                              (info != null && info.Authors.Count > 0 ? " by " + string.Join(", ", info.Authors.Select(a => a.Name)) : ""));
            if (l.Problem != null && !l.Off) Console.WriteLine("   refused: " + l.Problem);
            if (l.LostTo != null) Console.WriteLine("   replaced by " + Path.GetRelativePath(UserMaps.Folder(root), l.LostTo));
            if (l.Content.Hubs.Count > 0) Console.WriteLine("   hubs: " + string.Join(", ", l.Content.Hubs.Select(h => h.Name)));
            if (l.Content.Missions.Count > 0) Console.WriteLine("   missions: " + string.Join(", ", l.Content.Missions.Select(m => m.Name)));
        }
        var played = Played(root);
        if (played.Count == 0) return;
        Console.WriteLine();
        Console.WriteLine($"The game plays these custom missions (the first {UserMaps.MissionsThatFit}): {string.Join(", ", played)}");
    }

    static void Show(LevelFile.Opened o)
    {
        LevelInfo? m = o.Info;
        if (m == null)
        {
            Console.WriteLine($"  {o.Name}: a plain level (no info file)");
            return;
        }
        Console.WriteLine($"  {m.Title.Best()} {m.Version}{(m.Authors.Count > 0 ? " by " + string.Join(", ", m.Authors.Select(a => a.Name)) : "")} ({m.Id})");
        if (m.Description?.Best() is { Length: > 0 } d) Console.WriteLine("  " + d);
        Console.WriteLine(m.Zone != null ? $"  A level of its own ({m.Zone}, {m.Mode})" : $"  Missions on {string.Join(", ", o.Content.Missions.Select(x => x.Level).Distinct(StringComparer.OrdinalIgnoreCase))}");
        if (o.Content.Missions.Count > 0) Console.WriteLine("  Missions: " + string.Join(", ", o.Content.Missions.Select(x => x.Name)));
        if (o.Content.Hubs.Count > 0) Console.WriteLine("  Hubs: " + string.Join(", ", o.Content.Hubs.Select(h => h.Name)));
        if (o.Ignored.Count > 0) Warn("It uses features this RFA-Mod doesn't have (it plays without them): " + string.Join(", ", o.Ignored));
        if (o.Mods.Count > 0) Warn("It says it also needs these mods: " + string.Join(", ", o.Mods.Select(x => x[4..^2])));
    }

    static void Say(IEnumerable<string> lines)
    {
        foreach (string line in lines) Console.WriteLine("  " + line);
    }

    static void Warn(string text)
    {
        Console.ForegroundColor = ConsoleColor.Yellow;
        Console.WriteLine(text);
        Console.ResetColor();
    }

    static string? Option(List<string> args, string name)
    {
        int i = args.FindIndex(a => a.Equals(name, StringComparison.OrdinalIgnoreCase));
        if (i < 0) return null;
        if (i + 1 >= args.Count) throw new InvalidOperationException($"{name} needs a folder after it");
        string value = args[i + 1].TrimEnd('\\', '/');
        args.RemoveRange(i, 2);
        return value;
    }

    /// <summary>The folder with rfa_mods.ini: this program's, or one of the two above it (bin\editor\ in a full RFA-Mod), as the loader finds its own.</summary>
    static string FindRoot()
    {
        string here = AppContext.BaseDirectory.TrimEnd('\\', '/');
        string? d = here;
        for (int i = 0; i < 3 && d != null; i++, d = Path.GetDirectoryName(d))
            if (File.Exists(Path.Combine(d, "rfa_mods.ini"))) return d;
        return here;
    }

    /// <summary>GameDir in rfa_mods.ini, else the root itself when RFA-Mod was put in the game's folder.</summary>
    static string? FindGame(string root)
    {
        string? gameDir = IniFile.Read(Path.Combine(root, "rfa_mods.ini"), "Launcher", "GameDir");
        if (GameFolder.IsGameFolder(gameDir)) return gameDir!.TrimEnd('\\');
        return GameFolder.IsGameFolder(root) ? root : null;
    }

    static void Usage()
    {
        Console.WriteLine("""
            RfaLevels: custom levels for Red Faction: Armageddon with RFA-Mod: a level
            is one packfile (<zone>.vpp_pc) in RFA-Mod's user_maps\single\ (ruin\ and infestation\ for those modes' maps,
            projects\ while you make it).

              Drop levels on RfaLevels.exe to add them, or:
              RfaLevels.exe add <file>...                 a .vpp_pc, or a .zip of them
              RfaLevels.exe remove <name>                 to the recycle bin
              RfaLevels.exe on <name> / off <name>        switch one on or off
              RfaLevels.exe first-level <level>           play its missions first (when there are too many); - for none
              RfaLevels.exe list                          the levels in user_maps
              RfaLevels.exe mount                         check them and build the custom missions pack (the launcher does it)
              RfaLevels.exe check <file>                  what a level packfile holds, and whether it can be used
              RfaLevels.exe features                      the RFAL features this RFA-Mod has
              RfaLevels.exe mine                          your own custom missions, by level
              RfaLevels.exe                               a menu of these
              --game <folder>, --root <folder>            the game's folder; RFA-Mod's (with rfa_mods.ini)

            Custom missions need Path to War (the game's DLC) installed: their pack is made from it.
            """);
    }
}
