using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using RfaFormats;
using RfaFormats.Levels;
using RfaFormats.Zones;

namespace RfaEditor;

/// <summary>
/// The Infestation builder's part that reads and writes the game's files (see <see cref="InfestationSetup"/>): the script
/// it starts from (a map of the game's, <see cref="InfestationScript.TemplateLevel"/>), and the level's rows and strings:
/// <list type="bullet">
/// <item>mp_levels.xtbl: resource_reservation mp_infestation_base (a level's own spawn resources reload their slot after
/// the player is made, destroying him), is_defend_objective and IgnoreTentacles as the game's maps of its kind,
/// the music, and its own description;</item>
/// <item>rf4_mp_pregame.xtbl: its own three lines, and the kind's icon (defend, or survive);</item>
/// <item>every language's multiplayer strings: the lines, the banner (line 1 in capitals) and the description.</item>
/// </list>
/// </summary>
static class InfestationGame
{
    const string Cache = @"build\pc\cache\";
    const string Tables = Cache + "table.vpp_pc", Misc = Cache + "misc.vpp_pc";

    /// <summary>The game's script for a kind of level (read from its map, the game's own or your override of it); throws if it can't be.</summary>
    public static LogicScript Template(Workspace workspace, InfestationKind kind)
    {
        string level = InfestationScript.TemplateLevel(kind);
        string archive = Cache + level + ".vpp_pc", file = "p_" + level + ".rfgzone_pc";
        byte[] bytes;
        try { bytes = workspace.Read(archive, file); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException)
        {
            throw new InvalidDataException($"the game's {level} couldn't be read ({archive}, {file}): {ex.Message}");
        }
        ZoneObject handler = InfestationScript.GameplayHandler(ZoneFile.Read(bytes))
                             ?? throw new InvalidDataException($"the game's {level} has no Gameplay script in {file}");
        return LogicScript.Read(handler.Property("logic_handler_buffer")!.Value)
               ?? throw new InvalidDataException($"the game's {level} Gameplay script couldn't be read");
    }

    /// <summary>The level's script for a setup, as the handler's buffer.</summary>
    public static byte[] Script(Workspace workspace, InfestationSetup setup, string level)
    {
        uint owner = setup.Rounds[0].Objectives[0].Marker;
        LogicScript script = InfestationScript.Build(Template(workspace, setup.Kind), setup, owner, level);
        return script.Write();
    }

    /// <summary>Whether a level is in Infestation's map list (mp_levels, mode_flags infestation).</summary>
    public static bool IsInfestationLevel(Workspace workspace, string level)
    {
        try
        {
            string table = Encoding.Latin1.GetString(workspace.Read(Tables, "mp_levels.xtbl"));
            return Row(table, "mp_level_list", "Filename", level) is { } row && row.Contains("<Flag>infestation</Flag>", StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { return false; }
    }

    /// <summary>
    /// The level's rows and strings for its setup (see the class). Returns what was done, a line each. A row the level
    /// hasn't in rf4_mp_pregame is made from mp_inf06's. <paramref name="tentacles"/>: a tentacle is among the special
    /// enemies (the game then mustn't ignore tentacles, IgnoreTentacles False, as Defend maps have it).
    /// </summary>
    public static List<string> WriteTables(Workspace workspace, string level, InfestationSetup setup, bool tentacles)
    {
        var said = new List<string>();
        var tags = InfestationSetup.Tags(level);

        // mp_levels.xtbl
        string levels = Encoding.Latin1.GetString(workspace.Read(Tables, "mp_levels.xtbl"));
        if (Row(levels, "mp_level_list", "Filename", level) == null) throw new InvalidDataException($"mp_levels.xtbl has no row for {level}: make the level with New level (Infestation)");
        var changes = new (string Tag, string Text)[]
        {
            ("resource_reservation", InfestationSetup.SpawnResources),
            ("is_defend_objective", setup.IsDefend ? "True" : "False"),
            ("IgnoreTentacles", setup.IsDefend || tentacles || setup.TentaclesFromWave > 0 ? "False" : "True"),
            ("Music_Mode_Name", setup.Music),
            ("Description", tags.Description),
            // (read by RFA-Mod's loader, not the game: see InfestationSetup.TentaclesFromWave)
            ("RFA_Tentacles_From_Wave", setup.TentaclesFromWave.ToString(System.Globalization.CultureInfo.InvariantCulture)),
            ("RFA_Tentacles_Per_Group", setup.TentaclesPerGroup.ToString(System.Globalization.CultureInfo.InvariantCulture)),
            ("RFA_Monoliths_From_Wave", setup.MonolithsFromWave.ToString(System.Globalization.CultureInfo.InvariantCulture)),
            ("RFA_Monoliths_Per_Group", setup.MonolithsPerGroup.ToString(System.Globalization.CultureInfo.InvariantCulture)),
        };
        var missing = new List<string>();
        foreach (var (tag, text) in changes)
        {
            if (WithRowTag(levels, "mp_level_list", "Filename", level, tag, text) is { } changed) levels = changed;
            else missing.Add(tag);
        }
        workspace.WriteOverride(Tables, "mp_levels.xtbl", Encoding.Latin1.GetBytes(levels));
        said.Add($"mp_levels.xtbl: {level}'s row ({(setup.IsDefend ? "defend" : "survive")}, spawn resources {InfestationSetup.SpawnResources}, music {setup.Music})" +
                 (missing.Count > 0 ? $"; it has no {string.Join(", ", missing)}" : ""));

        // rf4_mp_pregame.xtbl
        string pregame = Encoding.Latin1.GetString(workspace.Read(Tables, "rf4_mp_pregame.xtbl"));
        if (Row(pregame, "pregame", "Name", level) == null)
            pregame = LevelFiles.WithRowCopied(pregame, "pregame", "Name", "mp_inf06", level, new Dictionary<string, string> { ["Name"] = level })
                      ?? throw new InvalidDataException("rf4_mp_pregame.xtbl has no row for mp_inf06 to copy");
        foreach (var (tag, text) in new[] { ("display_1", tags.Line1), ("display_2", tags.Line2), ("display_3", tags.Line3) })
            pregame = WithRowTag(pregame, "pregame", "Name", level, tag, text) ?? pregame;
        string icon = setup.IsDefend
            ? "<icon_id>map_icon_defend</icon_id><short_name>MP_ICON_DEFEND_SHORT</short_name><long_name>MP_ICON_DEFEND_LONG</long_name>"
            : "<icon_id>map_icon_kill</icon_id><short_name>MP_ICON_SURVIVE_SHORT</short_name><long_name>MP_ICON_SURVIVE_LONG</long_name>";
        pregame = WithRowBlock(pregame, "pregame", "Name", level, "icon_info", $"<icon_info><icon>{icon}</icon></icon_info>") ?? pregame;
        workspace.WriteOverride(Tables, "rf4_mp_pregame.xtbl", Encoding.Latin1.GetBytes(pregame));
        said.Add($"rf4_mp_pregame.xtbl: its pre-game lines and the {(setup.IsDefend ? "defend" : "survive")} icon");

        // The strings, in every language.
        var strings = new List<(string Tag, string Text)>
        {
            (tags.Line1, setup.Line1), (tags.Line2, setup.Line2), (tags.Line3, setup.Line3),
            (tags.Banner, setup.Line1.ToUpperInvariant()), (tags.Description, setup.Description),
        };
        if (setup.AreaBanners)
            for (int i = 0; i < setup.Rounds.Count; i++)
                if (setup.Rounds[i].Banner.Trim() is { Length: > 0 } own)
                    strings.Add((InfestationSetup.AreaBannerTag(level, i), own.ToUpperInvariant()));
        int languages = 0;
        foreach (PackfileEntry entry in workspace.Archive(Misc).Entries.Where(e => e.Name.StartsWith("multiplayer_", StringComparison.OrdinalIgnoreCase) && e.Name.EndsWith(".le_strings", StringComparison.OrdinalIgnoreCase)))
        {
            workspace.WriteOverride(Misc, entry.Name, LevelFiles.WithStrings(workspace.Read(Misc, entry.Name), strings));
            languages++;
        }
        said.Add($"its lines, banner and description in {languages} languages' multiplayer strings ({InfestationSetup.StringPrefix(level)}_...)");
        return said;
    }

    /// <summary>
    /// The weapons an Infestation weapon spawn can hold: those with a multiplayer tier (weapons.xtbl mp_tier 1 and up; a
    /// wave's Weapon_tier in mp_infestation_waves.xtbl unlocks them), by tier then name. Empty if the table can't be read.
    /// </summary>
    public static List<(string Name, int Tier)> TieredWeapons(Workspace workspace)
    {
        var found = new List<(string, int)>();
        try
        {
            string table = Encoding.Latin1.GetString(workspace.Read(Tables, "weapons.xtbl"));
            foreach (Match m in Regex.Matches(table, @"<Weapon>\s*<Name>([^<]*)</Name>(.*?)</Weapon>", Single))
            {
                Match tier = Regex.Match(m.Groups[2].Value, @"<mp_tier>(\d+)</mp_tier>");
                if (tier.Success && int.TryParse(tier.Groups[1].Value, out int t) && t is > 0 and < 64) found.Add((m.Groups[1].Value.Trim(), t));
            }
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { }
        return found.OrderBy(w => w.Item2).ThenBy(w => w.Item1, StringComparer.OrdinalIgnoreCase).ToList();
    }

    // ---- Table text ---------------------------------------------------------------------------------------------------

    static readonly RegexOptions Single = RegexOptions.Singleline;

    static Match? RowMatch(string table, string rowTag, string keyTag, string key) =>
        Regex.Matches(table, $@"<{rowTag}>.*?</{rowTag}>", Single).FirstOrDefault(m =>
            Regex.Match(m.Value, $@"<{keyTag}>([^<]*)</{keyTag}>").Groups[1].Value.Trim().Equals(key, StringComparison.OrdinalIgnoreCase));

    static string? Row(string table, string rowTag, string keyTag, string key) => RowMatch(table, rowTag, keyTag, key)?.Value;

    /// <summary>The table with one tag of a row given a text (added before the row's end if it hasn't the tag); null without the row.</summary>
    static string? WithRowTag(string table, string rowTag, string keyTag, string key, string tag, string text)
    {
        if (RowMatch(table, rowTag, keyTag, key) is not { } m) return null;
        string escaped = System.Security.SecurityElement.Escape(text) ?? "";
        var value = new Regex($@"<{tag}>[^<]*</{tag}>");
        string row = value.IsMatch(m.Value)
            ? value.Replace(m.Value, $"<{tag}>{escaped.Replace("$", "$$")}</{tag}>", 1)
            : m.Value.Insert(m.Value.LastIndexOf($"</{rowTag}>", StringComparison.Ordinal), $"\t<{tag}>{escaped}</{tag}>\r\n\t\t");
        return table.Remove(m.Index, m.Length).Insert(m.Index, row);
    }

    /// <summary>The table with a block of a row (&lt;tag&gt;...&lt;/tag&gt;) replaced, or added before the row's end; null without the row.</summary>
    static string? WithRowBlock(string table, string rowTag, string keyTag, string key, string tag, string block)
    {
        if (RowMatch(table, rowTag, keyTag, key) is not { } m) return null;
        var old = new Regex($@"<{tag}>.*?</{tag}>", Single);
        string row = old.IsMatch(m.Value)
            ? old.Replace(m.Value, block.Replace("$", "$$"), 1)
            : m.Value.Insert(m.Value.LastIndexOf($"</{rowTag}>", StringComparison.Ordinal), block + "\r\n\t\t");
        return table.Remove(m.Index, m.Length).Insert(m.Index, row);
    }
}
