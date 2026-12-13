using System.IO;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// Sectors: parts of a custom level liberated by RFA's rules, once every one of their missions is complete and every one
// of their targets destroyed (MissionSector, SectorLayer); the game then shows SECTOR LIBERATED, and remembers it.
sealed partial class MissionBuilder
{
    /// <summary>Where the loader keeps what's done (missions, targets, liberated sectors), in the game folder.</summary>
    const string ProgressFile = "custom_missions_progress.txt";

    IEnumerable<MissionSector> SectorsHere() =>
        list.Sectors.Where(s => s.Level.Equals(level.MissionLevelName, StringComparison.OrdinalIgnoreCase));

    void OnNewSector(object sender, RoutedEventArgs e)
    {
        string name = MissionSector.NameFrom($"{level.MissionLevelName}_sector");
        for (int n = 2; list.Sectors.Any(s => s.Name.Equals(name, StringComparison.OrdinalIgnoreCase)); n++)
            name = MissionSector.NameFrom($"{level.MissionLevelName}_sector_{n}");
        var s = new MissionSector { Name = name, Level = level.MissionLevelName, HandleZone = level.MissionHandleZone };
        list.Sectors.Add(s);
        Changed();
        FillMissionList(s);
        level.MissionLog($"Missions: sector {s.Name} made on {s.Level}: give it missions to complete and targets to destroy.");
    }

    void ShowSector(MissionSector s)
    {
        details.Children.Add(Heading("Sector"));
        details.Children.Add(Note("A part of this level liberated as Guerrilla's districts are, by RFA's rules: once every mission below is complete and " +
                                  "every target destroyed, the game shows SECTOR LIBERATED. It's remembered between sessions."));
        var name = new TextBox { Text = s.Name };
        name.LostFocus += (_, _) =>
        {
            string wanted = MissionSector.NameFrom(name.Text);
            if (wanted.Length == 0 || wanted == s.Name) { name.Text = s.Name; return; }
            if (list.Sectors.Any(o => o != s && o.Name.Equals(wanted, StringComparison.OrdinalIgnoreCase)))
            {
                MessageBox.Show(Host, $"Another sector is named {wanted}.", "Missions");
                name.Text = s.Name;
                return;
            }
            s.Name = wanted; name.Text = wanted; Changed(); RefreshMissionRow();
        };
        details.Children.Add(Labelled("Name", name));
        details.Children.Add(Note("Shown as SECTOR LIBERATED's line (its _ as spaces)."));

        details.Children.Add(Heading("Missions to complete"));
        List<CustomMission> here = list.Missions.Where(OnThisLevel).ToList();
        if (here.Count == 0) details.Children.Add(Note("This level has no missions yet."));
        foreach (CustomMission m in here)
        {
            var box = new CheckBox
            {
                Content = m.MenuName, Margin = new Thickness(0, 2, 0, 2),
                IsChecked = s.Missions.Any(x => x.Equals(m.Name, StringComparison.OrdinalIgnoreCase)),
            };
            box.Click += (_, _) =>
            {
                s.Missions.RemoveAll(x => x.Equals(m.Name, StringComparison.OrdinalIgnoreCase));
                if (box.IsChecked == true) s.Missions.Add(m.Name);
                Changed(); RefreshMissionRow();
            };
            details.Children.Add(box);
        }
        details.Children.Add(Note("A mission counts once it's complete, however it ends (the menu, playing on or the next mission, or from a hub)."));

        details.Children.Add(Heading("Targets to destroy"));
        var targets = new ListBox { MinHeight = 60, MaxHeight = 160 };
        void FillTargets()
        {
            targets.Items.Clear();
            foreach (LevelObject t in s.Targets) targets.Items.Add(t);
            UpdateMarkers();
        }
        FillTargets();
        details.Children.Add(targets);
        details.Children.Add(Buttons(
            MakeButton("Add the picked object", (_, _) =>
            {
                if (Picked() is not { } p || s.Targets.Any(t => t.Handle == p.Handle)) return;
                if (s.Targets.Count >= SectorLayer.MostTargets) { MessageBox.Show(Host, $"A sector has at most {SectorLayer.MostTargets} targets.", "Missions"); return; }
                s.Targets.Add(new LevelObject { Handle = p.Handle, Number = p.Number, Class = p.Class, Label = p.Label, Position = CustomMission.Arr(p.Position) });
                Changed(); FillTargets(); RefreshMissionRow();
            }),
            MakeButton("Take it off the list", (_, _) =>
            {
                if (targets.SelectedItem is LevelObject t) { s.Targets.Remove(t); Changed(); FillTargets(); RefreshMissionRow(); }
            })));
        details.Children.Add(Note("Objects of this level (a building, a tower, a generator) destroyed, or 90 % of them, whether a mission is on or not. " +
                                  "They're watched by a script put into the level when the missions are saved (the level is saved with it)."));

        if (s.Problem(list.Missions) is { } problem) details.Children.Add(Note("Not liberated as it is: " + problem + "."));

        details.Children.Add(Heading("Progress"));
        details.Children.Add(Note($"The game keeps what's done in {ProgressFile} in the game folder: the missions completed, the targets destroyed " +
                                  "and the sectors liberated. Forget it to try the sectors again from nothing."));
        details.Children.Add(Buttons(MakeButton("Forget the progress", (_, _) =>
        {
            string path = Path.Combine(gameFolder, ProgressFile);
            if (!File.Exists(path)) { status.Text = "No progress kept yet."; return; }
            if (MessageBox.Show(Host, "Forget every custom mission completed, target destroyed and sector liberated? (Close the game first: it keeps them while running.)",
                                "Missions", MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
            try { File.Delete(path); status.Text = $"Progress forgotten ({path})."; }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { MessageBox.Show(Host, $"It couldn't be removed: {ex.Message}", "Missions"); }
        })));
        Sectioned(details);
    }
}

// A custom mission's level made by New level (its mode Custom mission): a starter mission for it, and the pack built.
sealed partial class MissionBuilder
{
    /// <summary>
    /// For a level New level made as a custom mission's: a starter mission on it (unless it has one already), the player
    /// starting at its player start and one objective, reaching its middle; the missions saved, and the pack built so
    /// the game's CUSTOM MISSIONS lists it once restarted. Returns what was done, for the log.
    /// </summary>
    internal static List<string> StartLevelMissions(string gameFolder, string level, string shown, System.Numerics.Vector3 start,
                                                    System.Numerics.Vector3 middle, Func<string?> baseSquads)
    {
        var said = new List<string>();
        string path = MissionPack.MissionsFile(gameFolder);
        CustomMissionList missions;
        if (lists.TryGetValue(path, out CustomMissionList? known)) missions = known;
        else
        {
            try { missions = CustomMissionList.Load(path); }
            catch (Exception ex) when (ex is IOException or System.Text.Json.JsonException)
            {
                said.Add($"the custom missions file couldn't be read ({ex.Message}): no starter mission made; make one in Missions");
                return said;
            }
            lists[path] = missions;
        }
        if (missions.Missions.Any(m => m.Level.Equals(level, StringComparison.OrdinalIgnoreCase)))
        {
            said.Add("it has custom missions already: none made");
            return said;
        }
        string name = CustomMission.NameFrom($"{level}_mission");
        for (int n = 2; missions.Missions.Any(m => m.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) || missions.Hubs.Any(h => h.Name.Equals(name, StringComparison.OrdinalIgnoreCase)); n++)
            name = CustomMission.NameFrom($"{level}_mission_{n}");
        var mission = new CustomMission
        {
            Name = name,
            Level = level,
            HandleZone = 0x88,  // (New level's zone place)
            Description = shown.Trim().Length > 0 ? shown.Trim() : level,
            StartPosition = start + new System.Numerics.Vector3(0, 0.5f, 0),
        };
        mission.Objectives.Add(new MissionObjective { Kind = ObjectiveKind.ReachArea, AreaPosition = middle, Radius = 6, Text = "Reach the middle of the level" });
        missions.Missions.Add(mission);
        try
        {
            missions.Save(path);
            said.Add($"starter mission {name}: the player at its start, one objective (reach the middle); change it in Missions (M)");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            said.Add($"starter mission {name} made, but the missions couldn't be saved ({ex.Message})");
            return said;
        }
        try
        {
            said.AddRange(MissionPack.Build(gameFolder, gameFolder, missions, baseSquads()));
            said.Add("restart the game to play it from the main menu's CUSTOM MISSIONS");
        }
        catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            said.Add($"the missions pack couldn't be built ({ex.Message}): build it in Missions (Build pack)");
        }
        return said;
    }
}
