using System.IO;
using RfaFormats;
using RfaFormats.Packages;

namespace RfaEditor;

// The explorer's Custom levels: the level packfiles installed in user_maps (RFAL v2, docs/rfal-2.md), by the folder
// they're in (ruin, infestation, single, projects), each with its title, version and state, and the files inside it
// (read only). The explorer's context menu installs, switches and removes them through RfaLevels.exe, as the launcher
// does, so the mount step runs the same way.

/// <summary>Custom levels: user_maps, its folders with levels in them.</summary>
sealed class UserMapsNode : TreeNode
{
    public string Root { get; }
    public IReadOnlyList<UserMaps.MapLevel> Levels { get; }

    public UserMapsNode(string root, IReadOnlyList<UserMaps.MapLevel> levels)
    {
        Root = root;
        Levels = levels;
        Label = "Custom levels";
        Kind = FileKind.Folder;
        int on = levels.Count(l => l.Active);
        Note = levels.Count == 0 ? "user_maps: none installed" : $"user_maps: {levels.Count} installed, {on} on";
        foreach (string place in UserMaps.Places)
        {
            var here = levels.Where(l => l.Place.Equals(place, StringComparison.OrdinalIgnoreCase)).ToList();
            if (here.Count > 0) Children.Add(new LevelPlaceNode(root, place, here));
        }
    }
}

/// <summary>One of user_maps' folders (ruin, infestation, single, projects) and its levels.</summary>
sealed class LevelPlaceNode : TreeNode
{
    public string Root { get; }
    public string Place { get; }

    public LevelPlaceNode(string root, string place, IEnumerable<UserMaps.MapLevel> levels)
    {
        Root = root;
        Place = place;
        Label = place;
        Kind = FileKind.Folder;
        foreach (UserMaps.MapLevel level in levels.OrderBy(l => l.Name, StringComparer.OrdinalIgnoreCase)) Children.Add(new LevelNode(root, level));
        Note = Children.Count == 1 ? "1 level" : $"{Children.Count} levels";
    }
}

/// <summary>An installed level packfile: its title, version and state; its files when expanded.</summary>
sealed class LevelNode : TreeNode
{
    public string Root { get; }
    public UserMaps.MapLevel Level { get; }

    /// <summary>Your own archive of the same name in overrides\ that this packfile is played in place of, if any.</summary>
    public string? ReplacesOverride { get; }

    public LevelNode(string root, UserMaps.MapLevel level)
    {
        Root = root;
        Level = level;
        Label = level.Name + LevelFile.Extension;
        Kind = FileKind.Archive;
        string over = Path.Combine(root, "overrides", "build", "pc", "cache", level.Name + LevelFile.Extension);
        ReplacesOverride = level.Active && File.Exists(over) ? over : null;
        string version = level.Opened?.Info?.Version is { } v ? " " + v : "";
        string state = level.State switch
        {
            "off" => "off",
            "refused" => "refused",
            "replaced" => "replaced by another copy",
            _ => ReplacesOverride != null ? "on, played in place of your copy in overrides" : "on",
        };
        Note = (level.Title.Equals(level.Name, StringComparison.OrdinalIgnoreCase) ? "" : level.Title) + version + "  ·  " + state;
        AddPlaceholder();
    }

    public Packfile Open() => Packfile.Open(Level.Path);

    protected override IEnumerable<TreeNode> CreateChildren()
    {
        Packfile pack = Open();
        var roles = (Level.Opened?.Info?.Files ?? []).GroupBy(f => f.Name, StringComparer.OrdinalIgnoreCase)
            .ToDictionary(g => g.Key, g => g.First(), StringComparer.OrdinalIgnoreCase);
        return pack.Entries
            .OrderBy(e => roles.ContainsKey(e.Name) ? 1 : 0).ThenBy(e => e.Name, StringComparer.OrdinalIgnoreCase)
            .Select(e => new LevelFileNode(this, pack, e, roles.GetValueOrDefault(e.Name)));
    }
}

/// <summary>A file inside an installed level packfile: the level's own (zone, containers) or one of its RFAL files.</summary>
sealed class LevelFileNode : TreeNode
{
    public LevelNode Owner { get; }
    public Packfile Pack { get; }
    public PackfileEntry Entry { get; }
    /// <summary>Its entry in the info file (an RFAL file: mission, preview, settings...), or null for the level's own files.</summary>
    public LevelFileEntry? Listed { get; }

    public LevelFileNode(LevelNode owner, Packfile pack, PackfileEntry entry, LevelFileEntry? listed)
    {
        Owner = owner;
        Pack = pack;
        Entry = entry;
        Listed = listed;
        Label = entry.Name;
        Kind = FileKind.Of(entry.Name);
        Note = entry.Name.Equals(LevelFile.InfoName(owner.Level.Name), StringComparison.OrdinalIgnoreCase) ? "the level's info"
             : listed != null ? RoleText(listed) : "";
    }

    static string RoleText(LevelFileEntry f) => f.Role switch
    {
        LevelFile.RoleMission => "mission",
        LevelFile.RoleHub => "hub",
        LevelFile.RoleSector => "sector",
        LevelFile.RolePreview => "preview picture",
        LevelFile.RoleThumbnail => $"thumbnail of {f.Of}",
        LevelFile.RoleRows => $"map list rows ({f.Of})",
        LevelFile.RoleStrings => "names in each language",
        LevelFile.RoleImage => $"map list picture ({f.Of})",
        LevelFile.RoleReplacement => $"its own {f.Of}",
        LevelFile.RoleText => "text in each language",
        LevelFile.RoleSettings => "settings",
        _ => f.Role,
    };

    public byte[] Read() => Pack.Read(Entry);
}
