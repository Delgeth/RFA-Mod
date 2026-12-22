using System.IO;
using System.Text;
using RfaFormats;
using RfaFormats.Levels;

namespace RfaEditor;

// A level's name in the game's menus: the strings its map list row names (Ruin: wrecking_crew_maps.xtbl's display_name
// and display_name_uppercase, and its row's Name; Infestation: mp_levels.xtbl's Display_name and Display_name_uppercase),
// in every language's multiplayer strings (misc.vpp_pc's multiplayer_*.le_strings). New level writes them; Rename level
// and Export level change them. The level's file name (what the game finds it by) stays.
sealed partial class NewLevel
{
    /// <summary>The row of a level in its mode's map list, and the tags of its name and capitals name there; null if in none.</summary>
    static (Mode Mode, string Table, string Row, string Key, string NameTag, string UpperTag)? MenuRow(Workspace workspace, string level)
    {
        foreach (Mode mode in new[] { Mode.Ruin, Mode.Infestation })
        {
            var (table, row, key) = TableOf(mode);
            string text;
            try { text = Encoding.Latin1.GetString(workspace.Read(Tables, table)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { continue; }
            string nameField = mode == Mode.Ruin ? "display_name" : "Display_name";
            if (LevelFiles.RowValue(text, row, key, level, nameField) is not { Length: > 0 } nameTag) continue;
            string upperTag = LevelFiles.RowValue(text, row, key, level, nameField + "_uppercase") is { Length: > 0 } u ? u : nameTag + "_UC";
            return (mode, table, row, key, nameTag, upperTag);
        }
        return null;
    }

    /// <summary>A level's name as the game's menus show it (US English, else any language); null if it's in no map list.</summary>
    public static string? MenuName(Workspace workspace, string level)
    {
        if (MenuRow(workspace, level) is not { } menu) return null;
        string? any = null;
        foreach (PackfileEntry entry in StringFiles(workspace))
        {
            byte[] file;
            try { file = workspace.Read(Misc, entry.Name); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { continue; }
            if (RfaFormats.Packages.LevelMenu.ReadString(file, menu.NameTag) is not { Length: > 0 } text) continue;
            if (entry.Name.Equals("multiplayer_us.le_strings", StringComparison.OrdinalIgnoreCase)) return text;
            any ??= text;
        }
        return any;
    }

    static IEnumerable<PackfileEntry> StringFiles(Workspace workspace) =>
        workspace.Archive(Misc).Entries.Where(e => e.Name.StartsWith("multiplayer_", StringComparison.OrdinalIgnoreCase) &&
                                                   e.Name.EndsWith(".le_strings", StringComparison.OrdinalIgnoreCase));

    /// <summary>What's wrong with a name for the menus, or null.</summary>
    public static string? MenuNameProblem(string name)
    {
        if (name.Trim().Length == 0) return "A name is needed.";
        if (name.Trim().Length > 40) return "40 characters at most (the map lists are narrow).";
        if (name.Any(c => c < ' ' || c is '<' or '>' or '&')) return "No < > & or line breaks.";
        return null;
    }

    /// <summary>
    /// Gives a level made with New level a new name in the game's menus: its name strings in every language (its capitals
    /// name in capitals), and a Ruin row's Name. Says what it did. Throws InvalidDataException if the level is in no map
    /// list (a mission's level: no menu shows its name).
    /// </summary>
    public static List<string> Rename(Workspace workspace, string level, string displayName)
    {
        displayName = displayName.Trim();
        if (MenuNameProblem(displayName) is { } problem) throw new InvalidDataException(problem);
        if (MenuRow(workspace, level) is not { } menu)
            throw new InvalidDataException($"{level} is in no map list (a mission's level): no menu shows its name. Its missions' names are what CUSTOM MISSIONS lists");
        var report = new List<string>();
        var strings = new List<(string Tag, string Text)> { (menu.NameTag, displayName), (menu.UpperTag, displayName.ToUpperInvariant()) };
        int languages = 0;
        foreach (PackfileEntry entry in StringFiles(workspace).ToList())
        {
            workspace.WriteOverride(Misc, entry.Name, LevelFiles.WithStrings(workspace.Read(Misc, entry.Name), strings));
            languages++;
        }
        report.Add($"its name \"{displayName}\" in {languages} languages' multiplayer strings ({menu.NameTag}, {menu.UpperTag})");
        if (menu.Mode == Mode.Ruin)
        {
            string table = Encoding.Latin1.GetString(workspace.Read(Tables, menu.Table));
            if (LevelFiles.WithRowValue(table, menu.Row, menu.Key, level, "Name", displayName) is { } changed)
            {
                workspace.WriteOverride(Tables, menu.Table, Encoding.Latin1.GetBytes(changed));
                report.Add($"{menu.Table}: its row's Name");
            }
        }
        return report;
    }
}
