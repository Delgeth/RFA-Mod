using RfaFormats;
using RfaFormats.Missions;
using RfaFormats.Packages;

namespace RfaLevels;

/// <summary>
/// Installs custom levels and missions shared as .rfalevel packages. Works with RFA-Mod or only its Runtime: it needs the
/// loader (rfa_loader.dll, which mounts the level and puts CUSTOM MISSIONS in the menu), not the editor.
///
///   RfaLevels.exe &lt;file.rfalevel&gt;...        install (or update) them; what dropping files on it does
///   RfaLevels.exe install &lt;file.rfalevel&gt;...
///   RfaLevels.exe uninstall &lt;id&gt;
///   RfaLevels.exe list                        what is installed, and which missions the game can play
///   RfaLevels.exe first &lt;id&gt;                 put its missions first (the game plays only the first few)
///   RfaLevels.exe info &lt;file.rfalevel&gt;        what a package holds, without installing it
///   --game &lt;folder&gt; and --root &lt;folder&gt; before the command: the game's folder, and RFA-Mod's (the one with rfa_mods.ini)
/// </summary>
static class Program
{
    static int Main(string[] args)
    {
        // Read by another program (RFAModLauncher.exe): UTF-8, whatever the console's code page.
        if (Console.IsOutputRedirected) Console.OutputEncoding = new System.Text.UTF8Encoding(false);
        // Started by dropping files on it (or double-clicking a package): the window closes at the end, so it waits.
        // (--pause: wait anyway.)
        bool pause = args.Any(a => a.Equals("--pause", StringComparison.OrdinalIgnoreCase)) ||
                     args.Length > 0 && args.All(a => a.EndsWith(LevelPackage.Extension, StringComparison.OrdinalIgnoreCase));
        args = [.. args.Where(a => !a.Equals("--pause", StringComparison.OrdinalIgnoreCase))];
        int code;
        try { code = Run([.. args]); }
        catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException or System.Text.Json.JsonException)
        {
            Console.ForegroundColor = ConsoleColor.Red;
            Console.WriteLine("Not done: " + ex.Message);
            Console.ResetColor();
            code = 1;
            pause = true;  // (its window would close before it could be read)
        }
        if (pause)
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
        if (game == null)
            throw new InvalidOperationException($"the game's folder isn't known: put RFA-Mod in the game's folder, set GameDir in {Path.Combine(root, "rfa_mods.ini")}, or pass --game <folder>");
        if (!GameFolder.IsGameFolder(game)) throw new InvalidOperationException($"{game} isn't the game's folder (no {GameFolder.ExeName} there)");
        if (!File.Exists(Path.Combine(root, "rfa_loader.dll")))
            Warn($"{root} has no rfa_loader.dll: installed levels need RFA-Mod or its Runtime there to be played");

        if (args.Count == 0) return Menu(game, root);  // started on its own
        string command = args[0].ToLowerInvariant();
        if (command.EndsWith(LevelPackage.Extension)) { command = "install"; args.Insert(0, command); }
        switch (command)
        {
            case "install":
                if (args.Count < 2) throw new InvalidOperationException("install what? (a .rfalevel file)");
                foreach (string file in args.Skip(1))
                {
                    Console.WriteLine($"Installing {Path.GetFileName(file)} ...");
                    Show(LevelPackage.Open(Path.GetFullPath(file)).Manifest);
                    Say(LevelPackage.Install(Path.GetFullPath(file), game, root));
                }
                Console.WriteLine("Restart the game if it is running: it reads the missions when it starts. They are under CUSTOM MISSIONS in the main menu.");
                return 0;
            case "uninstall" or "remove":
                if (args.Count < 2) throw new InvalidOperationException("uninstall which? (its id: see list)");
                Say(LevelPackage.Uninstall(args[1], game, root));
                return 0;
            case "first":
                if (args.Count < 2) throw new InvalidOperationException("which package's missions first? (its id: see list)");
                Say(LevelPackage.PutFirst(args[1], game, root));
                return 0;
            case "list":
                if (args.Contains("--plain", StringComparer.OrdinalIgnoreCase)) ListPlain(root);
                else List(root);
                return 0;
            case "register":
                Register();
                return 0;
            case "rings":
                if (args.Count < 2) throw new InvalidOperationException("rings into which file?");
                Rings(game, root, args[1]);
                return 0;
            case "names":
                if (args.Count < 2) throw new InvalidOperationException("names of which table? (names vehicles.xtbl [VehicleClass=Flyer])");
                Names(game, root, args[1], args.Count > 2 ? args[2] : null);
                return 0;
            case "info":
                if (args.Count < 2) throw new InvalidOperationException("info on what? (a .rfalevel file)");
                Show(LevelPackage.Open(Path.GetFullPath(args[1])).Manifest);
                return 0;
            default:
                Usage();
                return 1;
        }
    }

    /// <summary>What is installed, and what to do with it, until the player quits.</summary>
    static int Menu(string game, string root)
    {
        Console.Title = "RFA-Mod custom levels";
        while (true)
        {
            Console.Clear();
            Console.WriteLine("RFA-Mod custom levels");
            Console.WriteLine();
            List(root);
            List<InstalledPackage> installed = LevelPackage.Installed(root);
            Console.WriteLine();
            Console.WriteLine("  I  install a .rfalevel file (or drop one on this window and press Enter)");
            if (installed.Count > 0)
            {
                Console.WriteLine("  U  uninstall one");
                Console.WriteLine("  F  put one's missions first (the game plays only the first few)");
            }
            Console.WriteLine("  R  open .rfalevel files with this, when double-clicked");
            Console.WriteLine("  Q  quit");
            Console.WriteLine();
            Console.Write("> ");
            string? line = Console.ReadLine()?.Trim().Trim('"');
            if (line == null) return 0;
            try
            {
                if (line.EndsWith(LevelPackage.Extension, StringComparison.OrdinalIgnoreCase)) Install(line, game, root);
                else switch (line.ToUpperInvariant())
                {
                    case "Q" or "":
                        if (line.Length == 0) continue;
                        return 0;
                    case "I":
                        Console.Write("The .rfalevel file (drop it here): ");
                        string? file = Console.ReadLine()?.Trim().Trim('"');
                        if (!string.IsNullOrEmpty(file)) Install(file, game, root);
                        break;
                    case "U" when installed.Count > 0:
                        if (Pick(installed, "Uninstall") is { } gone) Say(LevelPackage.Uninstall(gone.Id, game, root));
                        break;
                    case "F" when installed.Count > 0:
                        if (Pick(installed, "Put first") is { } first) Say(LevelPackage.PutFirst(first.Id, game, root));
                        break;
                    case "R":
                        Register();
                        break;
                    default:
                        continue;
                }
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException or System.Text.Json.JsonException)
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

    static InstalledPackage? Pick(List<InstalledPackage> installed, string what)
    {
        for (int i = 0; i < installed.Count; i++) Console.WriteLine($"  {i + 1}  {installed[i].Name} ({installed[i].Id})");
        Console.Write($"{what} which (its number)? ");
        return int.TryParse(Console.ReadLine(), out int n) && n >= 1 && n <= installed.Count ? installed[n - 1] : null;
    }

    static void Install(string file, string game, string root)
    {
        Console.WriteLine($"Installing {Path.GetFileName(file)} ...");
        Show(LevelPackage.Open(Path.GetFullPath(file)).Manifest);
        Say(LevelPackage.Install(Path.GetFullPath(file), game, root));
        Console.WriteLine("Restart the game if it is running. The missions are under CUSTOM MISSIONS in the main menu.");
    }

    /// <summary>
    /// The entries of one of the game's tables as the game reads it (an override in overrides\ if there is one), for a
    /// program to read (RFAModLauncher.exe's lists of choices for a setting), a line each: NAME, the entry's name, its
    /// Display_Name if it has one, separated by tabs. With "Element=Value", only the entries whose Element is that value
    /// (VehicleClass=Flyer).
    /// </summary>
    static void Names(string game, string root, string table, string? filter)
    {
        string text = LevelPackage.GameTable(game, root, table) ?? throw new InvalidOperationException($"the game has no {table}");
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
        string sheets = LevelPackage.GameTable(game, root, "bitmap_sheets.xtbl") ?? throw new InvalidOperationException("the game has no bitmap_sheets.xtbl");
        byte[] header = LevelPackage.GameFile(game, root, "interface-backend.cpeg_pc") ?? throw new InvalidOperationException("the game has no interface-backend.cpeg_pc");
        byte[] data = LevelPackage.GameFile(game, root, "interface-backend.gpeg_pc") ?? throw new InvalidOperationException("the game has no interface-backend.gpeg_pc");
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

    /// <summary>Double-clicking a .rfalevel file installs it with this program (for this Windows user).</summary>
    static void Register()
    {
        if (!OperatingSystem.IsWindows()) throw new InvalidOperationException("only on Windows");
        string exe = Environment.ProcessPath ?? throw new InvalidOperationException("this program's path isn't known");
        using (var ext = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\Classes\" + LevelPackage.Extension))
            ext.SetValue("", "RFAMod.Level");
        using (var type = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\Classes\RFAMod.Level"))
        {
            type.SetValue("", "Red Faction: Armageddon custom level");
            using (var icon = type.CreateSubKey("DefaultIcon")) icon.SetValue("", $"\"{exe}\",0");
            using (var open = type.CreateSubKey(@"shell\open\command")) open.SetValue("", $"\"{exe}\" \"%1\"");
        }
        Console.WriteLine($"Double-clicking a {LevelPackage.Extension} file now installs it with {exe}.");
    }

    /// <summary>
    /// The installed packages for a program to read (RFAModLauncher.exe's CUSTOM LEVELS page), a line each:
    /// PKG, id, name, version, author, and how many of its missions and hubs the game plays of how many ("2/3"),
    /// separated by tabs.
    /// </summary>
    static void ListPlain(string root)
    {
        CustomMissionList list = CustomMissionList.Load(MissionPack.MissionsFile(root));
        var playable = list.Hubs.Select(h => h.Name).Concat(list.Missions.Select(m => m.Name)).Take(LevelPackage.MissionsThatFit)
                           .ToHashSet(StringComparer.OrdinalIgnoreCase);
        static string Clean(string text) => text.Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' ');
        foreach (InstalledPackage p in LevelPackage.Installed(root))
        {
            var rows = p.Hubs.Concat(p.Missions).ToList();
            Console.WriteLine($"PKG\t{Clean(p.Id)}\t{Clean(p.Name)}\t{Clean(p.Version)}\t{Clean(p.Author)}\t{rows.Count(playable.Contains)}/{rows.Count}");
        }
    }

    static void List(string root)
    {
        List<InstalledPackage> installed = LevelPackage.Installed(root);
        if (installed.Count == 0) Console.WriteLine("No level packages are installed.");
        foreach (InstalledPackage p in installed)
        {
            Console.WriteLine($"{p.Id}: {p.Name} {p.Version}{(p.Author.Length > 0 ? " by " + p.Author : "")}{(p.Archive != null ? $" (level {p.Archive})" : "")}");
            if (p.Hubs.Count > 0) Console.WriteLine("   hubs: " + string.Join(", ", p.Hubs));
            if (p.Missions.Count > 0) Console.WriteLine("   missions: " + string.Join(", ", p.Missions));
        }
        CustomMissionList list = CustomMissionList.Load(MissionPack.MissionsFile(root));
        var rows = list.Hubs.Select(h => h.Name).Concat(list.Missions.Select(m => m.Name)).ToList();
        if (rows.Count == 0) return;
        Console.WriteLine();
        Console.WriteLine($"The game plays these (the first {LevelPackage.MissionsThatFit}): {string.Join(", ", rows.Take(LevelPackage.MissionsThatFit))}");
        if (rows.Count > LevelPackage.MissionsThatFit)
            Console.WriteLine($"Not these, for now: {string.Join(", ", rows.Skip(LevelPackage.MissionsThatFit))} (RfaLevels.exe first <id> to choose)");
    }

    static void Show(PackageManifest m)
    {
        Console.WriteLine($"  {m.Name} {m.Version}{(m.Author.Length > 0 ? " by " + m.Author : "")} ({m.Id})");
        if (m.Description.Length > 0) Console.WriteLine("  " + m.Description);
        Console.WriteLine(m.Kind == PackageKind.Level ? $"  A level of its own ({m.Archive})" : $"  Missions on {string.Join(", ", m.Levels)}");
        if (m.Missions.Count > 0) Console.WriteLine("  Missions: " + string.Join(", ", m.Missions));
        if (m.Hubs.Count > 0) Console.WriteLine("  Hubs: " + string.Join(", ", m.Hubs));
        if (m.Requires.Count > 0) Warn("It also needs these mods: " + string.Join(", ", m.Requires));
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
            RfaLevels: installs custom levels and missions (.rfalevel files) for Red Faction: Armageddon with RFA-Mod.

              Drop .rfalevel files on RfaLevels.exe to install them, or:
              RfaLevels.exe install <file.rfalevel>...   install or update
              RfaLevels.exe uninstall <id>               take one away
              RfaLevels.exe list                         what is installed
              RfaLevels.exe first <id>                   put its missions first: the game plays only the first few
              RfaLevels.exe info <file.rfalevel>         what a package holds
              RfaLevels.exe register                     double-clicking a .rfalevel file installs it
              RfaLevels.exe                              a menu of these
              --game <folder>, --root <folder>           the game's folder; RFA-Mod's (with rfa_mods.ini)

            Custom missions need Path to War (the game's DLC) installed: their pack is made from it.
            """);
    }
}
