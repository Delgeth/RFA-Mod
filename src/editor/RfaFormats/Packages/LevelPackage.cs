using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using RfaFormats.Missions;

namespace RfaFormats.Packages;

/// <summary>
/// A custom level packaged to share (a .rfalevel file): a zip with manifest.json, the level's archive with the editor's
/// changes folded in (level/&lt;name&gt;.vpp_pc; none for missions on one of the game's own levels), its missions, hubs and
/// sectors as the mission builder keeps them (missions.json), their thumbnails and a preview picture.
/// Installing takes two folders: the game's (its archives are read, never changed) and RFA-Mod's root, the folder with
/// rfa_mods.ini (where the loader looks for overrides\ and build\dlc07\; the game folder itself when RFA-Mod or its
/// Runtime was put there).
/// It carries the missions' source, not a built pack: every custom mission shares one pack (build\dlc07), whose layer
/// numbers and table rows depend on what else is installed, so installing merges the missions into the player's
/// list (build\dlc07\custom_missions.json) and builds the pack again. RFA-Mod Runtime's RfaLevels.exe installs them
/// (and the editor can).
/// </summary>
public static class LevelPackage
{
    public const string Extension = ".rfalevel";
    /// <summary>The format this code writes and the newest it reads.</summary>
    public const int Format = 1;
    /// <summary>The packages installed in a game folder (build\dlc07\installed_levels.json).</summary>
    public static string RegistryFile(string root) => Path.Combine(root, "build", "dlc07", "installed_levels.json");
    /// <summary>Where a level's archive goes: overrides\build\pc\cache\ (the loader gives the game a new archive there as its own).</summary>
    public static string ArchiveFolder(string root) => Path.Combine(root, "overrides", "build", "pc", "cache");
    /// <summary>The thumbnails of installed packages, kept for the day the runtime can put them in the game's pictures.</summary>
    public static string ThumbnailFolder(string root) => Path.Combine(root, "build", "dlc07", "package_thumbnails");

    static readonly JsonSerializerOptions Json = new() { WriteIndented = true, PropertyNameCaseInsensitive = true, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };
    /// <summary>missions.json as custom_missions.json is written (CustomMissionList's own settings), so nothing is lost between them.</summary>
    static readonly JsonSerializerOptions ContentJson = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    // ---- Writing (the editor's Export) ----------------------------------------------------------------

    /// <summary>
    /// Writes a package. <paramref name="archive"/> is the level's archive (its file name and bytes, changes folded in),
    /// or null for missions on one of the game's own levels.
    /// </summary>
    public static void Write(string path, PackageManifest manifest, (string FileName, byte[] Data)? archive, CustomMissionList content,
                             IReadOnlyDictionary<string, byte[]> thumbnails, byte[]? preview)
    {
        if (manifest.Problem() is { } problem) throw new InvalidOperationException("the package's details: " + problem);
        var files = new List<(string Name, byte[] Data)>();
        if (archive is { } a)
        {
            manifest.Kind = PackageKind.Level;
            manifest.Archive = a.FileName;
            files.Add(("level/" + a.FileName, a.Data));
        }
        else
        {
            manifest.Kind = PackageKind.Missions;
            manifest.Archive = null;
            if (content.Hubs.Count > 0 || content.Sectors.Count > 0)
                throw new InvalidOperationException("hubs and sectors live in the level's own zone: they can only be packaged with a level of its own");
        }
        manifest.Format = Format;
        manifest.Missions = content.Missions.Select(m => m.Name).ToList();
        manifest.Hubs = content.Hubs.Select(h => h.Name).ToList();
        manifest.Sectors = content.Sectors.Select(s => s.Name).ToList();
        manifest.Levels = content.Missions.Select(m => m.Level).Concat(content.Hubs.Select(h => h.Level)).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        files.Add(("missions.json", Encoding.UTF8.GetBytes(JsonSerializer.Serialize(content, ContentJson))));
        foreach (var (mission, png) in thumbnails) files.Add(($"thumbnails/{mission}.png", png));
        if (preview != null) files.Add(("preview.png", preview));
        manifest.Files = files.ToDictionary(f => f.Name, f => Sha256(f.Data));

        string temp = path + ".new";
        using (var stream = File.Create(temp))
        using (var zip = new ZipArchive(stream, ZipArchiveMode.Create))
        {
            WriteEntry(zip, "manifest.json", Encoding.UTF8.GetBytes(JsonSerializer.Serialize(manifest, Json)), CompressionLevel.Optimal);
            foreach (var (name, data) in files)
                WriteEntry(zip, name, data, name.EndsWith(".png", StringComparison.OrdinalIgnoreCase) ? CompressionLevel.NoCompression : CompressionLevel.Optimal);
        }
        File.Move(temp, path, overwrite: true);
    }

    static void WriteEntry(ZipArchive zip, string name, byte[] data, CompressionLevel level)
    {
        using Stream s = zip.CreateEntry(name, level).Open();
        s.Write(data);
    }

    static string Sha256(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    // ---- Reading ---------------------------------------------------------------------------------

    /// <summary>A package opened: its manifest and its files, each checked against the manifest's checksum.</summary>
    public sealed class Opened
    {
        public required PackageManifest Manifest { get; init; }
        public required Dictionary<string, byte[]> Files { get; init; }
        public CustomMissionList Content => JsonSerializer.Deserialize<CustomMissionList>(Files["missions.json"], ContentJson) ?? new CustomMissionList();
    }

    public static Opened Open(string path)
    {
        using ZipArchive zip = ZipFile.OpenRead(path);
        byte[] Read(ZipArchiveEntry e)
        {
            using Stream s = e.Open();
            using var memory = new MemoryStream();
            s.CopyTo(memory);
            return memory.ToArray();
        }
        ZipArchiveEntry manifestEntry = zip.GetEntry("manifest.json") ?? throw new InvalidDataException("it isn't a level package (no manifest.json)");
        PackageManifest manifest = JsonSerializer.Deserialize<PackageManifest>(Read(manifestEntry), Json) ?? throw new InvalidDataException("its manifest is empty");
        if (manifest.Format > Format) throw new InvalidDataException($"it is format {manifest.Format}; this RFA-Mod reads up to {Format}: update RFA-Mod");
        if (manifest.Problem() is { } problem) throw new InvalidDataException("its manifest: " + problem);
        var files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var (name, sum) in manifest.Files)
        {
            if (name.Contains("..") || Path.IsPathRooted(name)) throw new InvalidDataException($"it names a file outside itself ({name})");
            ZipArchiveEntry entry = zip.GetEntry(name) ?? throw new InvalidDataException($"{name} is missing");
            byte[] data = Read(entry);
            if (Sha256(data) != sum) throw new InvalidDataException($"{name} is damaged (its checksum doesn't match)");
            files[name] = data;
        }
        if (!files.ContainsKey("missions.json")) throw new InvalidDataException("it has no missions.json");
        if (manifest.Kind == PackageKind.Level && (manifest.Archive == null || !files.ContainsKey("level/" + manifest.Archive)))
            throw new InvalidDataException("it is a level, but its archive is missing");
        return new Opened { Manifest = manifest, Files = files };
    }

    // ---- Installing ------------------------------------------------------------------------------

    public static List<InstalledPackage> Installed(string root)
    {
        string file = RegistryFile(root);
        if (!File.Exists(file)) return [];
        return JsonSerializer.Deserialize<List<InstalledPackage>>(File.ReadAllText(file), Json) ?? [];
    }

    static void SaveInstalled(string root, List<InstalledPackage> installed)
    {
        string file = RegistryFile(root);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file + ".new", JsonSerializer.Serialize(installed, Json));
        File.Move(file + ".new", file, overwrite: true);
    }

    /// <summary>
    /// Installs a package into a game folder: its level's archive into overrides\, its missions, hubs and sectors into
    /// the custom missions list, then the pack built again. Installing a package already installed (the same id)
    /// replaces it. What was done, line by line; throws with why if it can't (nothing is changed then, but for a pack
    /// that couldn't be built, which is said).
    /// </summary>
    public static List<string> Install(string packagePath, string gameFolder, string root, Func<string?>? baseSquadsTable = null, Func<string?>? vehicleGroupsTable = null)
    {
        if (!GameFolder.IsGameFolder(gameFolder)) throw new InvalidOperationException($"{gameFolder} isn't the game's folder (no {GameFolder.ExeName})");
        Opened package = Open(packagePath);
        PackageManifest m = package.Manifest;
        var said = new List<string>();
        List<InstalledPackage> installed = Installed(root);
        InstalledPackage? before = installed.FirstOrDefault(p => p.Id.Equals(m.Id, StringComparison.OrdinalIgnoreCase));

        // Its level: a new archive, not one of the game's, nor another package's.
        string? archivePath = null;
        if (m.Kind == PackageKind.Level)
        {
            string name = Path.GetFileName(m.Archive!);
            if (!name.EndsWith(".vpp_pc", StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException($"its archive {name} isn't a .vpp_pc");
            if (File.Exists(Path.Combine(gameFolder, "build", "pc", "cache", name))) throw new InvalidOperationException($"its level {name} has the name of one of the game's own archives");
            InstalledPackage? owner = installed.FirstOrDefault(p => p != before && name.Equals(p.Archive, StringComparison.OrdinalIgnoreCase));
            if (owner != null) throw new InvalidOperationException($"its level {name} is the installed package {owner.Name}'s ({owner.Id})");
            archivePath = Path.Combine(ArchiveFolder(root), name);
            if (File.Exists(archivePath) && before == null)
                throw new InvalidOperationException($"there is a level {name} already (made in the editor, or copied in): rename it or take it away first");
        }
        else
        {
            foreach (string level in m.Levels)
                if (!LevelExists(gameFolder, root, level)) throw new InvalidOperationException($"its missions are on the level {level}, which this game hasn't");
        }

        // Its missions, merged into the list: the same names as another package's or the player's own are refused.
        string missionsFile = MissionPack.MissionsFile(root);
        CustomMissionList list = CustomMissionList.Load(missionsFile);
        CustomMissionList content = package.Content;
        if (before != null) RemoveFrom(list, before);
        var names = list.Missions.Select(x => x.Name).Concat(list.Hubs.Select(h => h.Name)).Concat(list.Sectors.Select(s => s.Name)).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (string name in content.Missions.Select(x => x.Name).Concat(content.Hubs.Select(h => h.Name)).Concat(content.Sectors.Select(s => s.Name)))
            if (names.Contains(name)) throw new InvalidOperationException($"a mission, hub or sector named {name} is installed already (another package's, or one of yours)");
        foreach (CustomMission x in content.Missions)
            if (x.Problem() is { } problem) throw new InvalidDataException($"its mission {x.Name}: {problem}");

        // Done checking: write.
        if (archivePath != null)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(archivePath)!);
            File.WriteAllBytes(archivePath + ".new", package.Files["level/" + m.Archive]);
            File.Move(archivePath + ".new", archivePath, overwrite: true);
            said.Add($"Level {Path.GetFileName(archivePath)} put in overrides\\build\\pc\\cache");
        }
        list.Missions.AddRange(content.Missions);
        list.Hubs.AddRange(content.Hubs);
        list.Sectors.AddRange(content.Sectors);
        list.Save(missionsFile);
        foreach (var (name, data) in package.Files.Where(f => f.Key.StartsWith("thumbnails/", StringComparison.OrdinalIgnoreCase)))
        {
            Directory.CreateDirectory(ThumbnailFolder(root));
            File.WriteAllBytes(Path.Combine(ThumbnailFolder(root), Path.GetFileName(name)), data);
        }
        installed.Remove(before!);
        installed.Add(new InstalledPackage
        {
            Id = m.Id, Name = m.Name, Version = m.Version, Author = m.Author, Archive = archivePath != null ? Path.GetFileName(archivePath) : null,
            Missions = content.Missions.Select(x => x.Name).ToList(), Hubs = content.Hubs.Select(h => h.Name).ToList(),
            Sectors = content.Sectors.Select(s => s.Name).ToList(), InstalledAt = DateTime.UtcNow,
        });
        SaveInstalled(root, installed);
        said.Add($"{(before != null ? "Updated" : "Installed")} {m.Name} {m.Version}: {content.Missions.Count} mission{(content.Missions.Count == 1 ? "" : "s")}" +
                 (content.Hubs.Count > 0 ? $", {content.Hubs.Count} hub{(content.Hubs.Count == 1 ? "" : "s")}" : "") +
                 (content.Sectors.Count > 0 ? $", {content.Sectors.Count} sector{(content.Sectors.Count == 1 ? "" : "s")}" : ""));
        said.AddRange(Rebuild(gameFolder, root, list, baseSquadsTable, vehicleGroupsTable));
        return said;
    }

    /// <summary>Takes an installed package away: its level's archive, its missions, hubs and sectors; then the pack built again.</summary>
    public static List<string> Uninstall(string id, string gameFolder, string root, Func<string?>? baseSquadsTable = null, Func<string?>? vehicleGroupsTable = null)
    {
        List<InstalledPackage> installed = Installed(root);
        InstalledPackage p = installed.FirstOrDefault(x => x.Id.Equals(id, StringComparison.OrdinalIgnoreCase))
                             ?? throw new InvalidOperationException($"no package {id} is installed");
        var said = new List<string>();
        string missionsFile = MissionPack.MissionsFile(root);
        CustomMissionList list = CustomMissionList.Load(missionsFile);
        RemoveFrom(list, p);
        list.Save(missionsFile);
        if (p.Archive != null)
        {
            string path = Path.Combine(ArchiveFolder(root), p.Archive);
            if (File.Exists(path)) File.Delete(path);
            said.Add($"Level {p.Archive} taken away");
        }
        foreach (string mission in p.Missions)
        {
            string png = Path.Combine(ThumbnailFolder(root), mission + ".png");
            if (File.Exists(png)) File.Delete(png);
        }
        installed.Remove(p);
        SaveInstalled(root, installed);
        said.Add($"Uninstalled {p.Name}");
        said.AddRange(Rebuild(gameFolder, root, list, baseSquadsTable, vehicleGroupsTable));
        return said;
    }

    static void RemoveFrom(CustomMissionList list, InstalledPackage p)
    {
        list.Missions.RemoveAll(x => p.Missions.Contains(x.Name, StringComparer.OrdinalIgnoreCase));
        list.Hubs.RemoveAll(h => p.Hubs.Contains(h.Name, StringComparer.OrdinalIgnoreCase));
        list.Sectors.RemoveAll(s => p.Sectors.Contains(s.Name, StringComparer.OrdinalIgnoreCase));
    }

    /// <summary>The pack built again from the list; with no missions left, the pack's two archives taken away (the menu then has none).</summary>
    static List<string> Rebuild(string gameFolder, string root, CustomMissionList list, Func<string?>? baseSquadsTable, Func<string?>? vehicleGroupsTable)
    {
        var said = new List<string>();
        if (list.Missions.Count == 0)
        {
            foreach (string file in new[] { "dlcp07_misc.vpp_pc", "dlcp07_missions.vpp_pc" })
            {
                string path = Path.Combine(MissionPack.PackFolder(root), file);
                if (File.Exists(path)) File.Delete(path);
            }
            said.Add("No custom missions are left: the pack was taken away");
            return said;
        }
        said.AddRange(MissionPack.Build(gameFolder, root, list, (baseSquadsTable ?? (() => GameTable(gameFolder, root, "squads.xtbl")))(),
                                        (vehicleGroupsTable ?? (() => GameTable(gameFolder, root, "spawn_group_vehicle.xtbl")))()));
        // The game holds 32 missions in all; the campaign and the other packs take 28 of them, so only the pack's first
        // few get in (hubs first, then missions, in the list's order).
        var rows = list.Hubs.Select(h => h.Name).Concat(list.Missions.Select(x => x.Name)).ToList();
        if (rows.Count > MissionsThatFit)
            said.Add($"Only the first {MissionsThatFit} of the {rows.Count} custom missions and hubs can be played at once (the game's limit): " +
                     $"{string.Join(", ", rows.Take(MissionsThatFit))}. Use RfaLevels.exe order to choose.");
        return said;
    }

    /// <summary>How many of the pack's missions and hubs the game takes (its 32 less the campaign's and the other packs').</summary>
    public const int MissionsThatFit = 4;

    /// <summary>Moves a package's missions and hubs to the front of the list, so they are among those that fit; then the pack built again.</summary>
    public static List<string> PutFirst(string id, string gameFolder, string root, Func<string?>? baseSquadsTable = null, Func<string?>? vehicleGroupsTable = null)
    {
        InstalledPackage p = Installed(root).FirstOrDefault(x => x.Id.Equals(id, StringComparison.OrdinalIgnoreCase))
                             ?? throw new InvalidOperationException($"no package {id} is installed");
        string missionsFile = MissionPack.MissionsFile(root);
        CustomMissionList list = CustomMissionList.Load(missionsFile);
        list.Missions = [.. list.Missions.Where(x => p.Missions.Contains(x.Name, StringComparer.OrdinalIgnoreCase)), .. list.Missions.Where(x => !p.Missions.Contains(x.Name, StringComparer.OrdinalIgnoreCase))];
        list.Hubs = [.. list.Hubs.Where(h => p.Hubs.Contains(h.Name, StringComparer.OrdinalIgnoreCase)), .. list.Hubs.Where(h => !p.Hubs.Contains(h.Name, StringComparer.OrdinalIgnoreCase))];
        list.Save(missionsFile);
        var said = new List<string> { $"{p.Name}'s missions put first" };
        said.AddRange(Rebuild(gameFolder, root, list, baseSquadsTable, vehicleGroupsTable));
        return said;
    }

    /// <summary>
    /// A table of the game's as the game reads it (as the editor's Workspace.ReadAsGameSeesIt does): from the first of the
    /// game's archives holding it, the override in overrides\ (overrides\&lt;archive&gt;\&lt;file&gt;) if there is one. Null if none has it.
    /// </summary>
    public static string? GameTable(string gameFolder, string root, string fileName) =>
        GameFile(gameFolder, root, fileName) is { } bytes ? Encoding.Latin1.GetString(bytes) : null;

    /// <summary>Any file of the game's as the game reads it, as <see cref="GameTable"/> finds it. Null if no archive has it.</summary>
    public static byte[]? GameFile(string gameFolder, string root, string fileName)
    {
        foreach (string archive in GameFolder.Archives(gameFolder))
        {
            Packfile pack;
            try { pack = Packfile.Open(Path.Combine(gameFolder, archive)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { continue; }
            if (pack.Find(fileName) is not { } entry) continue;
            string loose = Path.Combine(root, "overrides", archive, fileName);
            return File.Exists(loose) ? File.ReadAllBytes(loose) : pack.Read(entry);
        }
        return null;
    }

    /// <summary>Whether a level is in the game (an archive of its own, or a zone of the world).</summary>
    static bool LevelExists(string gameFolder, string root, string level) =>
        System.Text.RegularExpressions.Regex.IsMatch(level, @"^world_\d\d_\d\d$", System.Text.RegularExpressions.RegexOptions.IgnoreCase)
        || GameFolder.Archives(gameFolder).Any(a => Path.GetFileNameWithoutExtension(a).Equals(level, StringComparison.OrdinalIgnoreCase))
        || File.Exists(Path.Combine(ArchiveFolder(root), level + ".vpp_pc"));
}

[JsonConverter(typeof(JsonStringEnumConverter))]
public enum PackageKind
{
    /// <summary>A level of its own (its archive) and its missions.</summary>
    Level,
    /// <summary>Missions only, on one of the game's levels (or one installed already).</summary>
    Missions,
}

/// <summary>A package's manifest.json.</summary>
public sealed class PackageManifest
{
    public int Format { get; set; } = LevelPackage.Format;
    /// <summary>Lower case letters, digits, _ and -: the package's name to the installer (an update keeps it).</summary>
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string Version { get; set; } = "1.0";
    public string Author { get; set; } = "";
    public string Description { get; set; } = "";
    /// <summary>The RFA-Mod (or Runtime) version it was made with; the oldest it needs.</summary>
    public string MadeWith { get; set; } = "";
    public PackageKind Kind { get; set; }
    /// <summary>The level's archive's file name (Kind Level).</summary>
    public string? Archive { get; set; }
    /// <summary>The levels its missions are on.</summary>
    public List<string> Levels { get; set; } = [];
    public List<string> Missions { get; set; } = [];
    public List<string> Hubs { get; set; } = [];
    public List<string> Sectors { get; set; } = [];
    /// <summary>Other mods it needs (by their DLL's name, as guerrilla_world), said before installing.</summary>
    public List<string> Requires { get; set; } = [];
    /// <summary>Every file of the package but this one, with its SHA-256.</summary>
    public Dictionary<string, string> Files { get; set; } = [];

    public string? Problem() =>
        !System.Text.RegularExpressions.Regex.IsMatch(Id, "^[a-z0-9_-]{2,48}$") ? "its id must be 2 to 48 lower case letters, digits, _ or -"
        : Name.Trim().Length == 0 ? "it has no name"
        : Version.Trim().Length == 0 ? "it has no version"
        : null;

    public static string IdFrom(string name)
    {
        string id = System.Text.RegularExpressions.Regex.Replace(name.Trim().ToLowerInvariant().Replace(' ', '_'), "[^a-z0-9_-]", "");
        return id.Length > 48 ? id[..48] : id.Length < 2 ? "level_" + id : id;
    }
}

/// <summary>An installed package, in build\dlc07\installed_levels.json.</summary>
public sealed class InstalledPackage
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string Version { get; set; } = "";
    public string Author { get; set; } = "";
    public string? Archive { get; set; }
    public List<string> Missions { get; set; } = [];
    public List<string> Hubs { get; set; } = [];
    public List<string> Sectors { get; set; } = [];
    public DateTime InstalledAt { get; set; }
}
