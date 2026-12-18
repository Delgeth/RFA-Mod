using System.Text;
using System.Text.RegularExpressions;
using RfaFormats.Levels;

namespace RfaFormats.Missions;

/// <summary>
/// Writes RFA-Mod's custom missions pack (pack 7: build\dlc07\pc\cache, which the loader has the game take as a DLC
/// pack, and the main menu's CUSTOM MISSIONS starts) from the custom missions, with Path to War's pack
/// (build\dlc04\pc\cache) as the template for its tables:
/// <list type="bullet">
/// <item>dlcp07_misc.vpp_pc: Path to War's tables renamed dlc07_. Most are emptied (the pack has no DLC content of its
///   own); squads, spawn_resource, mission_objectives, text, the audio tables and voice tables keep their entries (the
///   game needs some there). Added: a sp_levels row per mission (the menu's rows, in order), a missions row, a layer
///   definition, a spawn resource (the people its squads need, with Path to War's last mission's), its objectives'
///   rows, and their HUD lines in each language's strings (dlc07_us.le_strings, ...).</item>
/// <item>dlcp07_missions.vpp_pc: DLC_Layer_Container.asm_pc and a &lt;mission&gt;.str2_pc per mission holding its layer
///   (<see cref="MissionLayer"/>).</item>
/// <item>the archives the mode mounts, empty (Path to War's empty precache), dlcp07_voices and dlcp07_sounds copies of
///   Path to War's, and dlc07_id.txt.</item>
/// </list>
/// </summary>
public static class MissionPack
{
    public const int Pack = 7;
    const string Template = "dlc04";
    const string Ours = "dlc07";
    const string TemplateMission = "DLC04_Mission4";  // the spawn resource each mission's starts from
    const int MostCharacters = 16;                     // a spawn resource streams at most 16 characters (17 slots less the player)

    static readonly HashSet<string> KeptTables = new(StringComparer.OrdinalIgnoreCase)
    {
        "squads", "spawn_resource", "mission_objectives", "text",
        "audio_banks", "audio_events", "audio_syncs", "voice_conversations", "voice_dynamic_dialog_events",
    };

    static readonly string[] EmptyArchives = ["effects", "items", "anims", "activities", "humans", "vehicles", "interface",
                                              "voices_AR", "voices_CZ", "voices_DE", "voices_ES", "voices_FR", "voices_IT",
                                              "voices_JP", "voices_KO", "voices_PL", "voices_RU"];

    /// <summary>Path to War's folder, the template.</summary>
    public static string TemplateFolder(string gameFolder) => Path.Combine(gameFolder, "build", Template, "pc", "cache");

    /// <summary>The pack's folder.</summary>
    public static string PackFolder(string root) => Path.Combine(root, "build", Ours, "pc", "cache");

    /// <summary>Where the missions are kept: beside the pack (build\dlc07\custom_missions.json; the game doesn't read it).</summary>
    /// <summary>The pack's list of the missions its hubs offer (one name a line), which the loader keeps out of the menu.</summary>
    public const string HubMissionsFile = "dlc07_hub_missions.txt";

    public static string MissionsFile(string root) => Path.Combine(root, "build", Ours, "custom_missions.json");

    /// <summary>
    /// A mission's thumbnail picture, if it has one (build\dlc07\thumbnails\&lt;mission&gt;.png; the editor makes it from the
    /// level's view): the editor puts it into the game's interface pictures as <see cref="ThumbnailImage"/>, which the
    /// mission's row names, and the save and load screens show it beside its saves.
    /// </summary>
    public static string ThumbnailFile(string root, string mission) => Path.Combine(root, "build", Ours, "thumbnails", mission + ".png");
    public static string ThumbnailImage(string mission) => "ui_mission_rfa_" + mission.ToLowerInvariant();

    /// <summary>
    /// The squads a mission can spawn: the game's (squads.xtbl, given as its text) and Path to War's, by name, each once.
    /// </summary>
    public static List<string> SquadNames(string gameFolder, string? baseSquadsTable)
    {
        var names = new List<string>();
        if (baseSquadsTable != null) names.AddRange(LevelFiles.Keys(baseSquadsTable, "Squads", "Name"));
        if (TemplateTable(gameFolder, "squads") is { } pack) names.AddRange(LevelFiles.Keys(pack, "Squads", "Name"));
        return names.Where(n => n.Trim().Length > 0).Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.OrdinalIgnoreCase).ToList();
    }

    static string? TemplateTable(string gameFolder, string key)
    {
        string path = Path.Combine(TemplateFolder(gameFolder), $"dlcp{Template[3..]}_misc.vpp_pc");
        if (!File.Exists(path)) return null;
        Packfile misc = Packfile.Open(path);
        return misc.Find($"{Template}_{key}.xtbl") is { } entry ? Encoding.Latin1.GetString(misc.Read(entry)) : null;
    }

    /// <summary>
    /// Builds the pack into <paramref name="root"/>\build\dlc07\pc\cache (the game's folder) from every mission. What
    /// it did, line by line; throws with why if it can't.
    /// </summary>
    /// <param name="gameFolder">The game's folder (Path to War's pack, the template, is read from it).</param>
    /// <param name="root">Where the pack goes: the folder the game runs in, with build\ in it.</param>
    /// <param name="baseSquadsTable">The game's squads.xtbl, as text (for the people each squad needs); null leaves Path to War's only.</param>
    public static List<string> Build(string gameFolder, string root, CustomMissionList list, string? baseSquadsTable, string? vehicleGroupsTable = null)
    {
        var said = new List<string>();
        string template = TemplateFolder(gameFolder);
        string miscPath = Path.Combine(template, $"dlcp{Template[3..]}_misc.vpp_pc");
        if (!File.Exists(miscPath))
            throw new InvalidOperationException($"Path to War's pack isn't in the game folder ({miscPath}): the custom missions pack is made from its tables");
        List<CustomMission> missions = list.Missions;
        if (missions.Count == 0) throw new InvalidOperationException("there are no missions to build");
        foreach (CustomMission m in missions)
            if (m.Problem() is { } problem) throw new InvalidOperationException($"mission {m.Name}: {problem}");
        if (missions.GroupBy(m => m.Name, StringComparer.OrdinalIgnoreCase).FirstOrDefault(g => g.Count() > 1) is { } twice)
            throw new InvalidOperationException($"two missions are named {twice.Key}");
        foreach (MissionHub h in list.Hubs)
            if (h.Problem(missions) is { } problem) throw new InvalidOperationException($"hub {h.Name}: {problem}");
        if (missions.Select(m => m.Name).Concat(list.Hubs.Select(h => h.Name)).GroupBy(n => n, StringComparer.OrdinalIgnoreCase).FirstOrDefault(g => g.Count() > 1) is { } twiceAll)
            throw new InvalidOperationException($"two missions or hubs are named {twiceAll.Key}");
        if (missions.FirstOrDefault(m => m.Name.EndsWith(MissionHub.Suffix, StringComparison.OrdinalIgnoreCase)) is { } hubLike)
            throw new InvalidOperationException($"mission {hubLike.Name}: a mission's name can't end in {MissionHub.Suffix} (the loader takes those for hubs)");
        Dictionary<string, int> layers = list.LayerNumbers();
        if (layers.Values.Any(n => n > 255)) throw new InvalidOperationException("a level has more than 127 missions");
        // A hub is a mission to the game's tables (its row in the menu, its layer, its spawn resource): the same rows,
        // from a stand-in. Hubs come first in the menu.
        List<CustomMission> hubRows = list.Hubs.Select(h => new CustomMission { Name = h.Name, Level = h.Level, HandleZone = h.HandleZone, Description = h.Description }).ToList();
        List<CustomMission> rows = [.. hubRows, .. missions];
        var squadsOf = new Dictionary<string, IEnumerable<string>>(StringComparer.OrdinalIgnoreCase);
        foreach (CustomMission m in missions)
            squadsOf[m.Name] = SquadsOf(m).Select(q => q.Squad);
        foreach (MissionHub h in list.Hubs) squadsOf[h.Name] = h.Givers.Select(g => g.Squad);

        // The missions' layers, each in a container, listed in the asset list
        var asm = new AsmFile();
        var missionFiles = new List<(string Name, byte[] Data)>();
        var containers = new List<(string Name, byte[] Data)>();
        var layerFiles = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);  // each mission's layers' names (without .layer_pc)
        foreach (CustomMission m in missions)
        {
            // Its layers (one a zone of the world it stands in), all in its container, as the campaign's missions'.
            List<(string Name, byte[] Data)> built = MissionLayer.BuildLayers(m, layers[m.Name]);
            byte[] container = Packfile.CreateContainer(built);
            Packfile packed = Packfile.FromBytes(m.Name + ".str2_pc", container);
            var entry = new AsmContainer { Name = m.Name, Type = 6, Flags = 128, DataOffset = (uint)packed.DataStart, CompressedSize = packed.CompressedDataSize };
            foreach (var (layerFile, layer) in built)
            {
                entry.Sizes.Add(layer.Length);
                entry.Primitives.Add(new AsmPrimitive { Name = layerFile, Type = 3, HeaderSize = layer.Length });
            }
            asm.Containers.Add(entry);
            containers.Add((m.Name + ".str2_pc", container));
            layerFiles[m.Name] = built.Select(b => b.Name[..^".layer_pc".Length]).ToList();
            said.Add($"{m.Name}: on {m.Level}, layer{(built.Count == 1 ? "" : "s")} {string.Join(", ", built.Select(b => $"{b.Name} ({b.Data.Length:N0} bytes)"))}, " +
                     $"{m.Objectives.Count} objective{(m.Objectives.Count == 1 ? "" : "s")}" + (m.Objects.Count > 0 ? $", {m.Objects.Count} object{(m.Objects.Count == 1 ? "" : "s")} of its own." : "."));
        }
        foreach (MissionHub h in list.Hubs)
        {
            string layerFile = HubLayer.LayerName(h, layers[h.Name]) + ".layer_pc";
            byte[] layer = HubLayer.Build(h, layers[h.Name]);
            byte[] container = Packfile.CreateContainer([(layerFile, layer)]);
            Packfile packed = Packfile.FromBytes(h.Name + ".str2_pc", container);
            var entry = new AsmContainer { Name = h.Name, Type = 6, Flags = 128, DataOffset = (uint)packed.DataStart, CompressedSize = packed.CompressedDataSize };
            entry.Sizes.Add(layer.Length);
            entry.Primitives.Add(new AsmPrimitive { Name = layerFile, Type = 3, HeaderSize = layer.Length });
            asm.Containers.Add(entry);
            containers.Add((h.Name + ".str2_pc", container));
            said.Add($"{h.Name}: a hub on {h.Level} ({h.Givers.Count} mission giver{(h.Givers.Count == 1 ? "" : "s")}, in the level itself: save the level after saving the missions).");
        }
        missionFiles.Add(("DLC_Layer_Container.asm_pc", asm.ToBytes()));
        missionFiles.AddRange(containers);

        // The tables and strings
        Packfile misc = Packfile.Open(miscPath);
        var squadTables = new List<string>();
        if (baseSquadsTable != null) squadTables.Add(baseSquadsTable);
        var miscFiles = new List<(string Name, byte[] Data)>();
        var strings = new List<(string Tag, string Text)>();
        foreach (CustomMission m in missions) strings.AddRange(MissionLayer.Strings(m));
        foreach (MissionHub h in list.Hubs) strings.AddRange(HubLayer.Strings(h, list.Missions));
        strings.AddRange(MissionLayer.HubStrings);
        strings = strings.DistinctBy(t => t.Tag, StringComparer.OrdinalIgnoreCase).ToList();
        foreach (PackfileEntry entry in misc.Entries)
        {
            string name = entry.Name;
            byte[] data = misc.Read(entry);
            string renamed = name.Replace(Template + "_", Ours + "_", StringComparison.OrdinalIgnoreCase);
            if (name.EndsWith(".xtbl", StringComparison.OrdinalIgnoreCase) && name.StartsWith(Template + "_", StringComparison.OrdinalIgnoreCase))
            {
                string key = name[(Template.Length + 1)..^".xtbl".Length];
                string table = Encoding.Latin1.GetString(data);
                if (key.Equals("squads", StringComparison.OrdinalIgnoreCase)) squadTables.Add(table);
                table = key.ToLowerInvariant() switch
                {
                    "sp_levels" => WithRows(table, rows.Select(SpLevelRow), replace: true),
                    "missions" => WithRows(table, rows.Select(m => MissionRow(m, File.Exists(ThumbnailFile(root, m.Name)))), replace: true),
                    "rf4_layer_definition" => WithRows(table, rows.Select(m => LayerRow(m, layerFiles.GetValueOrDefault(m.Name) ?? new List<string> { MissionLayer.LayerName(m, layers[m.Name]) })), replace: true),
                    "mission_objectives" => WithRows(table, missions.SelectMany(m => Enumerable.Range(0, m.Objectives.Count).Select(i => ObjectiveRow(m, i))), replace: false),
                    "text" => WithRows(table, strings.Select(s => TextRow(s.Tag)), replace: false),
                    "spawn_resource" => table,  // (below, once every squads table is known)
                    _ when KeptTables.Contains(key) => table,
                    _ => WithRows(table, [], replace: true),
                };
                data = Encoding.Latin1.GetBytes(Crlf(table));
            }
            else if (name.EndsWith(".le_strings", StringComparison.OrdinalIgnoreCase))
            {
                data = LevelFiles.WithStrings(data, strings);
            }
            miscFiles.Add((renamed, data));
        }
        int spawnAt = miscFiles.FindIndex(f => f.Name.Equals($"{Ours}_spawn_resource.xtbl", StringComparison.OrdinalIgnoreCase));
        if (spawnAt >= 0)
        {
            string table = Encoding.Latin1.GetString(miscFiles[spawnAt].Data);
            var spawnRows = new List<string>();
            foreach (CustomMission m in rows)
            {
                var (row, left) = SpawnResourceRow(m, squadsOf[m.Name], table, squadTables, vehicleGroupsTable);
                spawnRows.Add(row);
                if (left.Count > 0) said.Add($"{m.Name}: its spawn resource holds {MostCharacters} characters at most; left out: {string.Join(", ", left)} (their squads won't spawn).");
            }
            miscFiles[spawnAt] = (miscFiles[spawnAt].Name, Encoding.Latin1.GetBytes(Crlf(WithRows(table, spawnRows, replace: false))));
        }

        // Written
        string folder = PackFolder(root);
        Directory.CreateDirectory(folder);
        WriteArchive(Path.Combine(folder, $"dlcp{Ours[3..]}_misc.vpp_pc"), miscFiles);
        WriteArchive(Path.Combine(folder, $"dlcp{Ours[3..]}_missions.vpp_pc"), missionFiles);
        string emptySource = Path.Combine(template, $"{Template}_precache.vpp_pc");
        byte[] empty = File.Exists(emptySource) ? File.ReadAllBytes(emptySource) : Packfile.Create([]);
        foreach (string a in EmptyArchives) WriteIfChanged(Path.Combine(folder, $"dlcp{Ours[3..]}_{a}.vpp_pc"), empty);
        WriteIfChanged(Path.Combine(folder, $"{Ours}_precache.vpp_pc"), empty);
        foreach (string a in new[] { "voices", "sounds" })
        {
            string from = Path.Combine(template, $"dlcp{Template[3..]}_{a}.vpp_pc"), to = Path.Combine(folder, $"dlcp{Ours[3..]}_{a}.vpp_pc");
            if (File.Exists(from) && (!File.Exists(to) || new FileInfo(to).Length != new FileInfo(from).Length)) File.Copy(from, to, overwrite: true);
        }
        WriteIfChanged(Path.Combine(folder, $"{Ours}_id.txt"), Encoding.ASCII.GetBytes("0"));
        // The missions hubs offer: the loader leaves them out of the CUSTOM MISSIONS menu (they're played from their hub).
        var inHubs = list.Hubs.SelectMany(h => h.Givers).Select(g => g.Mission)
            .Where(n => missions.Any(m => m.Name.Equals(n, StringComparison.OrdinalIgnoreCase)))
            .Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        WriteIfChanged(Path.Combine(folder, HubMissionsFile), Encoding.ASCII.GetBytes(string.Concat(inHubs.Select(n => n + "\r\n"))));
        if (inHubs.Count > 0) said.Add($"Played from their hub, not listed in the menu: {string.Join(", ", inHubs)}.");
        // The sectors, for the loader (it keeps which are liberated, with the missions and targets done).
        foreach (MissionSector s in list.Sectors)
            if (s.Problem(missions) is { } sectorProblem) said.Add($"Sector {s.Name} is left out: {sectorProblem}.");
        List<MissionSector> sectors = list.Sectors.Where(s => s.Problem(missions) == null).ToList();
        WriteIfChanged(Path.Combine(folder, SectorLayer.SectorsFile), SectorLayer.ListFile(sectors));
        if (sectors.Count > 0) said.Add($"Sectors: {string.Join(", ", sectors.Select(s => s.Name))}.");
        said.Add($"Pack written to {folder}: {missions.Count} mission{(missions.Count == 1 ? "" : "s")}. The game reads the pack's tables when it starts.");
        return said;
    }

    static void WriteArchive(string path, IReadOnlyList<(string Name, byte[] Data)> files)
    {
        string temp = path + ".new";
        File.WriteAllBytes(temp, Packfile.Create(files));
        File.Move(temp, path, overwrite: true);
    }

    static void WriteIfChanged(string path, byte[] data)
    {
        if (File.Exists(path) && new FileInfo(path).Length == data.Length && File.ReadAllBytes(path).AsSpan().SequenceEqual(data)) return;
        File.WriteAllBytes(path, data);
    }

    // ---- Tables ----------------------------------------------------------------------------------------

    static string Crlf(string text) => text.Replace("\r\n", "\n").Replace("\n", "\r\n");

    /// <summary>The table with rows added at the end of its &lt;Table&gt;, or in place of all of its rows.</summary>
    static string WithRows(string table, IEnumerable<string> rows, bool replace)
    {
        table = table.Replace("\r\n", "\n");
        var match = Regex.Match(table, @"<Table>(.*?)</Table>", RegexOptions.Singleline);
        if (!match.Success) return table;
        string body = replace ? "\n" : match.Groups[1].Value.TrimEnd('\t', ' ');
        if (!body.EndsWith('\n')) body += "\n";
        body += string.Concat(rows) + "\t";
        return table[..match.Groups[1].Index] + body + table[(match.Groups[1].Index + match.Groups[1].Length)..];
    }

    static string Esc(string s) => s.Replace("&", "&amp;").Replace("<", "&lt;").Replace(">", "&gt;");

    static string SpLevelRow(CustomMission m) =>
        $"""
        	<sp_level_list>
        		<Name>rfa_{m.Name}</Name>
        		<Level_name>
        			<Filename>{m.Level.ToLowerInvariant()}.rfgterrainx</Filename>
        			</Level_name>
        		<_Editor>
        			<Category>Entries</Category>
        			</_Editor>
        		<Mission>{m.Name}</Mission>
        		</sp_level_list>

        """;

    /// <summary>
    /// The mission's row of the pack's missions.xtbl: what the mod needs (its name, description, spawn resource, layer and
    /// checkpoints) and the game's own fields as the mission's settings give them (<see cref="MissionSettings"/>), in the
    /// order the campaign's rows have them; an empty field is left out.
    /// </summary>
    static string MissionRow(CustomMission m, bool hasThumbnail)
    {
        MissionSettings g = m.Game;
        static string X(string text) => System.Security.SecurityElement.Escape(text.Trim()) ?? "";
        var row = new StringBuilder();
        void Line(string text) => row.Append("\t\t").Append(text).Append("\r\n");
        void Field(string name, string value) { if (value.Trim().Length > 0) Line($"<{name}>{X(value)}</{name}>"); }
        bool walker = g.StartsInWalker ?? (m.StartVehicle is { Kind: VehicleKind.Vehicle } v && v.Type.Contains("Walker", StringComparison.OrdinalIgnoreCase));
        row.Append("\t<mission>\r\n");
        Field("Name", m.Name);
        Field("description", MissionLayer.TitleId(m));  // (the load screen's name for its saves: the mission's name)
        Field("reward_salvage", "0");  // (the mission's script gives its salvage: it ends as the mod's missions do)
        Field("crit_area_line", g.CritAreaLine.Trim().Length > 0 ? g.CritAreaLine : "mis_agn_leave_warning_rfc");
        Line("<_Editor>");
        Line("\t<Category>Entries</Category>");
        Line("\t</_Editor>");
        Field("resource_reservation", SpawnResourceName(m));
        Field("managed_layer_info", m.Name);
        Field("Next_Mission", g.NextMission);
        Field("Ambient_Audio_Bank_Name", g.AmbientBank);
        Field("crit_area_text", g.CritAreaText.Trim().Length > 0 ? g.CritAreaText : "MISS_RETURN_TO_AREA");
        Field("music_mode_name", g.Music);
        var personas = m.PersonasUsed();
        if (personas.Count > 0)
        {
            Line("<Persona_List>");
            foreach (string p in personas) Line($"\t<Persona>\r\n\t\t\t\t<Name>{X(p)}</Name>\r\n\t\t\t\t</Persona>");
            Line("\t</Persona_List>");
        }
        var cutscenes = g.StartingCutscenes.Select(c => c.Trim()).Where(c => c.Length > 0).ToList();
        if (cutscenes.Count > 0)
        {
            Line("<Starting_Cutscenes>");
            foreach (string c in cutscenes) Line($"\t<Cutscene>\r\n\t\t\t\t<Filename>\r\n\t\t\t\t\t<Filename>{X(c)}</Filename>\r\n\t\t\t\t\t</Filename>\r\n\t\t\t\t</Cutscene>");
            Line("\t</Starting_Cutscenes>");
        }
        Field("Player_Starts_in_Walker", walker ? "True" : "False");
        Line("<Loading_Screens>");
        var screens = g.LoadingScreens.Where(l => l.Name.Trim().Length > 0).ToList();
        for (int i = 0; i < screens.Count; i++)
        {
            bool primary = screens[i].Primary || (i == 0 && !screens.Any(l => l.Primary));
            Line($"\t<Screen>\r\n\t\t\t\t<Name>{X(screens[i].Name)}</Name>\r\n\t\t\t\t<Primary>{(primary ? "True" : "False")}</Primary>\r\n\t\t\t\t</Screen>");
        }
        Line("\t</Loading_Screens>");
        Field("Use_Flyer_Hud", g.FlyerHud ? "True" : "False");
        Field("Salvage_Multiplier", g.SalvageMultiplier.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture));
        Field("completion_achievement", g.Achievement);
        if (g.CompletionCutscene.Trim().Length > 0)
            Line($"<completion_cutscene>\r\n\t\t\t<Filename>{X(g.CompletionCutscene)}</Filename>\r\n\t\t\t</completion_cutscene>");
        if (g.RestartCheckpoint != 0) Field("Restart_Checkpoint", g.RestartCheckpoint.ToString(System.Globalization.CultureInfo.InvariantCulture));
        string thumbnail = hasThumbnail ? ThumbnailImage(m.Name) + ".tga" : g.Thumbnail.Trim().Length > 0 ? g.Thumbnail : "ui_mission_01dlc.tga";
        Line($"<Thumbnail>\r\n\t\t\t<Filename>{X(thumbnail)}</Filename>\r\n\t\t\t</Thumbnail>");
        Field("Checkpoints", MissionLayer.CheckpointCount(m).ToString(System.Globalization.CultureInfo.InvariantCulture));
        row.Append("\t\t</mission>\r\n\r\n");
        return row.ToString();
    }

    /// <summary>The mission's row of the layer definitions: its name, and its layers (one a zone it stands in).</summary>
    static string LayerRow(CustomMission m, IReadOnlyList<string> layerNames)
    {
        var row = new StringBuilder();
        row.Append($"\t<managed_layer_info>\r\n\t\t<Name>{m.Name}</Name>\r\n\t\t<managed_layer_list>\r\n");
        foreach (string name in layerNames) row.Append($"\t\t\t<managed_layer_name>{name}</managed_layer_name>\r\n");
        row.Append("\t\t\t</managed_layer_list>\r\n\t\t<_Editor>\r\n\t\t\t<Category>Entries</Category>\r\n\t\t\t</_Editor>\r\n\t\t</managed_layer_info>\r\n\r\n");
        return row.ToString();
    }

    static string ObjectiveRow(CustomMission m, int index) =>
        $"""
        	<Mission_Objective>
        		<Name>{MissionLayer.ObjectiveId(m, index)}</Name>
        		<Display_Name>{MissionLayer.ObjectiveId(m, index)}</Display_Name>
        		<Fade_Out>False</Fade_Out>
        		<_Editor>
        			<Category>Mission_Objective:RFA-Mod custom missions</Category>
        			</_Editor>
        		</Mission_Objective>

        """;

    static string TextRow(string id) =>
        $"""
            <{Ours}_Identifier>
                <Name>{Esc(id)}</Name>
                <_Editor><Category>Entries</Category></_Editor>
            </{Ours}_Identifier>

        """;

    static string SpawnResourceName(CustomMission m) => $"RFA_{m.Name.ToUpperInvariant()}";

    /// <summary>
    /// A mission's own spawn resource: the people its squads are made of (squads.xtbl member_info), then Path to War's
    /// last mission's, at most <see cref="MostCharacters"/>; and that mission's player look. Also those left out.
    /// </summary>
    /// <summary>Every squad a mission spawns: its objectives' (attackers, closets), allies, and events' reinforcements.</summary>
    public static IEnumerable<SquadPlacement> SquadsOf(CustomMission m) =>
        m.Objectives.SelectMany(o => o.Squads.Concat(o.Allies).Concat(o.Events.SelectMany(e => e.Actions).SelectMany(x => x.Squads)));

    /// <summary>Every vehicle and exo a mission spawns, its squads' rides included (turrets aren't in a spawn resource).</summary>
    public static IEnumerable<(VehicleKind Kind, string Type)> RidesOf(CustomMission m) =>
        m.Objectives.SelectMany(o => o.Vehicles).Concat(m.StartVehicle is { } sv ? new[] { sv } : Array.Empty<VehiclePlacement>()).Select(v => (Kind: v.Kind, Type: v.Type.Trim()))
            .Concat(SquadsOf(m).Where(q => q.Riding != null && q.RideType.Trim().Length > 0).Select(q => (Kind: q.Riding!.Value, Type: q.RideType.Trim())))
            .Where(r => r.Kind != VehicleKind.Turret && r.Type.Length > 0);

    /// <summary>The vehicles (vehicles.xtbl) a vehicle spawn group (spawn_group_vehicle.xtbl) is made of; the name itself if the table doesn't have it.</summary>
    static IEnumerable<string> VehiclesOfGroup(string? groupsTable, string group)
    {
        if (groupsTable != null && Row(groupsTable, "spawn_group_vehicle", group) is { } row)
        {
            var types = Regex.Matches(row, @"<vehicle_type>(.*?)</vehicle_type>").Select(x => x.Groups[1].Value.Trim()).Where(x => x.Length > 0).ToList();
            if (types.Count > 0) return types;
        }
        return [group];
    }

    static (string Row, List<string> Left) SpawnResourceRow(CustomMission m, IEnumerable<string> squadNames, string spawnTable, IReadOnlyList<string> squadTables, string? vehicleGroupsTable = null)
    {
        var needed = new List<string>();
        foreach (string squad in squadNames.Select(n => n.Trim()).Where(n => n.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase))
            foreach (string member in SquadMembers(squadTables, squad))
                if (!needed.Contains(member, StringComparer.OrdinalIgnoreCase)) needed.Add(member);
        string? template = Row(spawnTable, "spawn_resource_entry", TemplateMission);
        var characters = new List<string>(needed);
        if (template != null)
            foreach (Match g in Regex.Matches(template, @"<npc_group>(.*?)</npc_group>"))
                if (!characters.Contains(g.Groups[1].Value.Trim(), StringComparer.OrdinalIgnoreCase)) characters.Add(g.Groups[1].Value.Trim());
        List<string> left = needed.Skip(MostCharacters).ToList();
        characters = characters.Take(MostCharacters).ToList();
        string player = template != null && Regex.Match(template, @"<Player_Override>(.*?)</Player_Override>") is { Success: true } p
            ? $"\t\t<Player_Override>{p.Groups[1].Value}</Player_Override>\n" : "";
        var row = new StringBuilder();
        row.Append($"\t<spawn_resource_entry>\n\t\t<Name>{SpawnResourceName(m)}</Name>\n\t\t<_Editor>\n\t\t\t<Category>Missions/Quest</Category>\n\t\t\t</_Editor>\n\t\t<npc_list>\n");
        foreach (string c in characters) row.Append($"\t\t\t<npc_info>\n\t\t\t\t<npc_group>{Esc(c)}</npc_group>\n\t\t\t\t</npc_info>\n");
        row.Append("\t\t\t</npc_list>\n");
        // The vehicles and exos it spawns (as the campaign's: Mission_14A's vehicle_list of Walker_Marauder_Heavy, exo_list of rf_exo)
        var rides = RidesOf(m).ToList();
        List<string> vehicles = rides.Where(r => r.Kind == VehicleKind.Vehicle).SelectMany(r => VehiclesOfGroup(vehicleGroupsTable, r.Type))
            .Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        List<string> exos = rides.Where(r => r.Kind == VehicleKind.Exo).Select(r => r.Type).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        if (vehicles.Count > 0)
        {
            row.Append("\t\t<vehicle_list>\n");
            foreach (string v in vehicles) row.Append($"\t\t\t<vehicle_info>\n\t\t\t\t<vehicle_group>{Esc(v)}</vehicle_group>\n\t\t\t\t</vehicle_info>\n");
            row.Append("\t\t\t</vehicle_list>\n");
        }
        if (exos.Count > 0)
        {
            row.Append("\t\t<exo_list>\n");
            foreach (string x in exos) row.Append($"\t\t\t<exo_info>{Esc(x)}</exo_info>\n");
            row.Append("\t\t\t</exo_list>\n");
        }
        row.Append(player).Append("\t\t</spawn_resource_entry>\n");
        return (row.ToString(), left);
    }

    /// <summary>The people a squad is made of (its member_info, the leader's first), from the first table that has it.</summary>
    static IEnumerable<string> SquadMembers(IReadOnlyList<string> tables, string squad)
    {
        foreach (string table in tables)
            if (Row(table, "Squads", squad) is { } row)
                return Regex.Matches(row, @"<member_info>(.*?)</member_info>").Select(x => x.Groups[1].Value.Trim()).Where(x => x.Length > 0).ToList();
        return [];
    }

    /// <summary>A row of a table by its Name, as text; null if none.</summary>
    static string? Row(string table, string rowTag, string name)
    {
        foreach (Match row in Regex.Matches(table, $@"<{rowTag}>(.*?)</{rowTag}>", RegexOptions.Singleline))
            if (Regex.Match(row.Groups[1].Value, @"<Name>(.*?)</Name>") is { Success: true } n && n.Groups[1].Value.Trim().Equals(name, StringComparison.OrdinalIgnoreCase))
                return row.Value;
        return null;
    }
}
