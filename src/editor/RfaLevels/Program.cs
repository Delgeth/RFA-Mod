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
        // Started by dropping files on it (or double-clicking a package): the window closes at the end, so it waits.
        bool pause = args.Length > 0 && args.All(a => a.EndsWith(LevelPackage.Extension, StringComparison.OrdinalIgnoreCase));
        int code;
        try { code = Run([.. args]); }
        catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException or System.Text.Json.JsonException)
        {
            Console.ForegroundColor = ConsoleColor.Red;
            Console.WriteLine("Not done: " + ex.Message);
            Console.ResetColor();
            code = 1;
        }
        if (pause || args.Length == 0)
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
        if (args.Count == 0)
        {
            Usage();
            return 0;
        }
        if (game == null)
            throw new InvalidOperationException($"the game's folder isn't known: put RFA-Mod in the game's folder, set GameDir in {Path.Combine(root, "rfa_mods.ini")}, or pass --game <folder>");
        if (!GameFolder.IsGameFolder(game)) throw new InvalidOperationException($"{game} isn't the game's folder (no {GameFolder.ExeName} there)");
        if (!File.Exists(Path.Combine(root, "rfa_loader.dll")))
            Warn($"{root} has no rfa_loader.dll: installed levels need RFA-Mod or its Runtime there to be played");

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
                List(root);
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
              --game <folder>, --root <folder>           the game's folder; RFA-Mod's (with rfa_mods.ini)

            Custom missions need Path to War (the game's DLC) installed: their pack is made from it.
            """);
    }
}
