using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Zones;

namespace RfaEditor;

// The game's own missions (the campaign's, missions.xtbl): listed beside the custom ones, each with its table row, its
// mission layers (rf4_layer_definition.xtbl) and what their scripts are. They are edited where the editor edits such
// things: a layer opened as a zone (its objects; its scripts with the inspector's Edit script...), the tables in the
// table editor. The builder's own objectives can't describe them: they're hand-made state machines.
sealed partial class MissionBuilder
{
    /// <summary>A mission of the game's: its missions.xtbl row (the simple fields) and its layers.</summary>
    sealed record GameMission(string Name, Dictionary<string, string> Fields, List<string> Layers)
    {
        public override string ToString() => Name + (Fields.TryGetValue("Next_Mission", out string? next) && next.Length > 0 ? $"   (then {next})" : "");
    }

    readonly ListBox gameList = new() { MinHeight = 120 };
    List<GameMission>? gameMissions;
    GameMission? gameMission;

    /// <summary>The left side's two lists: this level's custom missions and hubs, and the game's own missions.</summary>
    FrameworkElement MissionLists()
    {
        var filter = new TextBox { Margin = new Thickness(0, 0, 0, 4), ToolTip = "Find a mission of the game's by name" };
        var gameSide = new DockPanel();
        DockPanel.SetDock(filter, Dock.Top);
        gameSide.Children.Add(filter);
        gameSide.Children.Add(gameList);
        void Fill()
        {
            gameMissions ??= ReadGameMissions();
            string find = filter.Text.Trim();
            gameList.Items.Clear();
            foreach (GameMission g in gameMissions.Where(g => find.Length == 0 || g.Name.Contains(find, StringComparison.OrdinalIgnoreCase)))
                gameList.Items.Add(g);
        }
        filter.TextChanged += (_, _) => Fill();
        gameList.SelectionChanged += (_, _) =>
        {
            if (gameList.SelectedItem is not GameMission g) return;
            gameMission = g;
            mission = null; hub = null; objective = null; giver = null;
            missionList.SelectedItem = null;
            ShowDetails();
        };
        var tabs = new TabControl { Background = System.Windows.Media.Brushes.Transparent };
        tabs.Items.Add(new TabItem { Header = "Custom", Content = missionList });
        var game = new TabItem { Header = "The game's", Content = gameSide };
        tabs.Items.Add(game);
        tabs.SelectionChanged += (_, e) =>
        {
            if (e.Source != tabs) return;
            if (tabs.SelectedItem == game) { Fill(); return; }
            gameMission = null;
            gameList.SelectedItem = null;
            ShowDetails();
        };
        return tabs;
    }

    /// <summary>The campaign's missions: missions.xtbl's rows (not its templates), with their layers from rf4_layer_definition.xtbl.</summary>
    List<GameMission> ReadGameMissions()
    {
        var found = new List<GameMission>();
        string? missions = level.MissionGameTable("missions.xtbl");
        if (missions == null) return found;
        string? definitions = level.MissionGameTable("rf4_layer_definition.xtbl");
        var layersOf = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);
        if (definitions != null)
            foreach (Match info in Regex.Matches(TableBody(definitions), @"<managed_layer_info>(.*?)</managed_layer_info>", RegexOptions.Singleline))
            {
                string name = Regex.Match(info.Groups[1].Value, @"<Name>(.*?)</Name>").Groups[1].Value.Trim();
                layersOf[name] = Regex.Matches(info.Groups[1].Value, @"<managed_layer_name>(.*?)</managed_layer_name>").Select(m => m.Groups[1].Value.Trim()).ToList();
            }
        foreach (Match row in Regex.Matches(TableBody(missions), @"<mission>(.*?)</mission>", RegexOptions.Singleline))
        {
            var fields = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach (Match f in Regex.Matches(row.Groups[1].Value, @"<(\w+)>([^<]*)</\1>"))
                fields.TryAdd(f.Groups[1].Value, f.Groups[2].Value.Trim());
            if (!fields.TryGetValue("Name", out string? name) || name.Length == 0) continue;
            string layerInfo = fields.GetValueOrDefault("managed_layer_info") ?? name;
            found.Add(new GameMission(name, fields, layersOf.GetValueOrDefault(layerInfo) ?? layersOf.GetValueOrDefault(name) ?? []));
        }
        return found;
    }

    /// <summary>A table's rows: what's in its &lt;Table&gt; (its templates and description left out).</summary>
    static string TableBody(string table)
    {
        int start = table.IndexOf("<Table>", StringComparison.Ordinal), end = table.IndexOf("</Table>", StringComparison.Ordinal);
        return start >= 0 && end > start ? table[start..end] : table;
    }

    void Open(string fileName)
    {
        if (level.MissionOpenFile(fileName) is { } why) MessageBox.Show(Host, why, "Missions");
    }

    void ShowGameMission(GameMission g)
    {
        details.Children.Add(Heading(g.Name, "Game mission"));
        details.Children.Add(Note("One of the game's own missions. Its objects and scripts are in its layers: open one to edit it as a zone " +
                                  "(pick a logic handler, then Edit script... in the inspector). Its table rows open in the table editor. " +
                                  "Saved, they go to overrides\\ like every other edit."));
        foreach (string field in new[] { "description", "Next_Mission", "Checkpoints", "resource_reservation", "managed_layer_info",
                                         "reward_salvage", "Salvage_Multiplier", "music_mode_name", "Ambient_Audio_Bank_Name",
                                         "Player_Starts_in_Walker", "Use_Flyer_Hud", "crit_area_line", "completion_achievement" })
            if (g.Fields.TryGetValue(field, out string? value) && value.Length > 0)
                details.Children.Add(Labelled(field.Replace('_', ' '), new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center }, 170));
        details.Children.Add(Buttons(
            MakeButton("missions.xtbl", (_, _) => Open("missions.xtbl")),
            MakeButton("Layer definitions", (_, _) => Open("rf4_layer_definition.xtbl")),
            MakeButton("Spawn resources", (_, _) => Open("spawn_resource.xtbl")),
            MakeButton("Objectives", (_, _) => Open("mission_objectives.xtbl"))));
        details.Children.Add(Note($"Its rows are named {g.Name} (spawn resource: {g.Fields.GetValueOrDefault("resource_reservation") ?? g.Name})."));

        details.Children.Add(Heading("Layers", "Game mission layers"));
        if (g.Layers.Count == 0) details.Children.Add(Note("No layer definition names its layers."));
        foreach (string layer in g.Layers)
        {
            string file = layer + ".layer_pc";
            string world = Regex.Replace(layer, @"_\d{3}$", "") + ".rfgzone_pc";
            details.Children.Add(new TextBlock { Text = layer, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 8, 0, 2) });
            details.Children.Add(Note(LayerSummary(file)));
            details.Children.Add(Buttons(
                MakeButton("Open the layer", (_, _) => Open(file)),
                MakeButton($"Open {world}", (_, _) => Open(world)),
                MakeButton($"Open p_{world}", (_, _) => Open("p_" + world))));
        }
        details.Children.Add(Note("The world zone holds what the mission's layer adds to (and, in its p_ zone, the mission's start node: " +
                                  "an object_mission_start_node named after the mission)."));
        Sectioned(details);
        UpdateMarkers();
    }

    /// <summary>What's in a mission layer: how many of its kinds of objects, its scripts' machines, the objectives it adds.</summary>
    string LayerSummary(string file)
    {
        byte[]? data;
        try { data = level.MissionReadFile(file); }
        catch (Exception ex) { return $"Couldn't be read: {ex.Message}"; }
        if (data == null) return "Not found in the game's files.";
        ZoneFile zone;
        try { zone = ZoneFile.Read(data); }
        catch (Exception ex) { return $"Couldn't be read: {ex.Message}"; }
        string Count(string cls, string what)
        {
            int n = zone.Objects.Count(o => o.ClassHash == NameHashes.ClassHash(cls));
            return n > 0 ? $"{n} {what}" : "";
        }
        var parts = new[]
        {
            Count("object_squad_spawn_node", "squad nodes"), Count("trigger_region", "triggers"), Count("object_dummy", "dummies"),
            Count("object_vehicle_spawn_node", "vehicle nodes"), Count("object_exo_spawn_node", "exo nodes"), Count("object_turret_spawn_node", "turrets"),
            Count("player_start", "player starts"), Count("object_spawn_wave", "spawn waves"), Count("object_logic_handler", "logic handlers"),
        }.Where(x => x.Length > 0);
        var lines = new List<string> { $"{zone.Objects.Count} objects: " + string.Join(", ", parts) + "." };
        var objectives = new List<string>();
        foreach (ZoneObject handler in zone.Objects.Where(o => o.ClassHash == NameHashes.ClassHash("object_logic_handler")))
        {
            if (handler.Property("logic_handler_buffer")?.Value is not { } buffer || LogicScript.Read(buffer) is not { } script) continue;
            string machines = string.Join(", ", script.Objects.Select(o => o.Kind == LogicObjectKind.StateMachine ? $"{o.Name.Text} ({o.States.Count} states)" : $"{o.Name.Text} (timeline)"));
            lines.Add($"Handler {handler.Handle:X8}: {machines}");
            foreach (LogicState state in script.Objects.SelectMany(o => o.States))
                foreach (LogicCall call in state.OnEnter.Concat(state.EachFrame).Concat(state.OnExit))
                    if (call.Function == "sf_mf_mission_objective_add" && call.Arguments.FirstOrDefault(a => a.Type == LogicValueType.String) is { } tag)
                        objectives.Add(tag.Text.Text);
        }
        if (objectives.Count > 0) lines.Add("Objectives it adds: " + string.Join(", ", objectives.Distinct()));
        return string.Join("\n", lines);
    }
}
