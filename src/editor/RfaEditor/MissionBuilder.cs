using System.Globalization;
using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using RfaFormats.Missions;

namespace RfaEditor;

/// <summary>What the mission builder asks of the level it was opened from.</summary>
interface IMissionLevel
{
    /// <summary>The level's name for the pack: its zone's (world_08_03, or an editor level's own).</summary>
    string MissionLevelName { get; }

    /// <summary>The first byte of the level's own objects' handles.</summary>
    byte MissionHandleZone { get; }

    /// <summary>Where the middle of the view points.</summary>
    Vector3 MissionAimPoint();

    /// <summary>The picked object, if it is one of the level's own: its handle, number, a name for it and where it is.</summary>
    (uint Handle, uint Number, string Label, Vector3 Position, string Class)? MissionPickedObject();

    void MissionLog(string line);

    /// <summary>Shows the mission's places in the level's view (none: takes them away).</summary>
    void ShowMissionMarkers(IReadOnlyList<MissionMarker> markers);
}

enum MissionMarkerKind { Start, Squad, Closet, Area, Target, MissionArea, StartArea, Respawn, Removed }

/// <summary>A place of a mission to show in the level's view: a point, or a sphere (<paramref name="Radius"/> over 0).</summary>
sealed record MissionMarker(Vector3 At, float Radius, MissionMarkerKind Kind, bool Picked);

/// <summary>
/// The mission builder: the custom missions played on the open level (the main menu's CUSTOM MISSIONS), each a name,
/// where the player starts and its objectives one after another: kill squads (they spawn together and attack), reach an
/// area, destroy a target, a monster closet, hold out; each with a time limit if wanted, and the mission with an area
/// the player must stay in. Places are taken from where the middle of the level's view points, targets from the picked
/// object. Saved in build\dlc07\custom_missions.json; Build pack writes the pack the game plays them from (see
/// <see cref="MissionPack"/>).
/// </summary>
sealed class MissionBuilder : Window
{
    readonly IMissionLevel level;
    readonly string root, gameFolder;
    readonly string missionsPath;
    readonly Func<string?> baseSquads;
    CustomMissionList list;
    List<string> squadNames = [];

    readonly ListBox missionList = new() { MinHeight = 200 };
    readonly StackPanel details = new() { Margin = new Thickness(12, 0, 0, 0) };
    readonly TextBlock status = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 12, 0), VerticalAlignment = VerticalAlignment.Center };
    CustomMission? mission;
    MissionObjective? objective;
    bool changed;

    static MissionBuilder? open;

    /// <summary>Opens the builder for a level (or brings it forward, for that level).</summary>
    public static void Open(Window owner, IMissionLevel level, string root, string gameFolder, Func<string?> baseSquads)
    {
        if (open != null)
        {
            if (open.level == level) { open.Activate(); return; }
            open.Close();
            if (open != null) return;  // (kept open: unsaved changes)
        }
        open = new MissionBuilder(owner, level, root, gameFolder, baseSquads);
        open.Closed += (_, _) => { open?.level.ShowMissionMarkers([]); open = null; };
        open.Show();
    }

    MissionBuilder(Window owner, IMissionLevel level, string root, string gameFolder, Func<string?> baseSquads)
    {
        this.level = level;
        this.root = root;
        this.gameFolder = gameFolder;
        this.baseSquads = baseSquads;
        missionsPath = MissionPack.MissionsFile(root);
        Owner = owner;
        Title = $"Missions on {level.MissionLevelName}";
        Width = 940;
        Height = 680;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        if (owner.TryFindResource("WindowBrush") is Brush back) Background = back;
        if (owner.TryFindResource("TextBrush") is Brush fore) Foreground = fore;

        try { list = CustomMissionList.Load(missionsPath); }
        catch (Exception ex)
        {
            list = new CustomMissionList();
            MessageBox.Show(owner, $"The custom missions file couldn't be read ({missionsPath}): {ex.Message}\n\nSaving will write a new one.", "Missions");
        }
        try { squadNames = MissionPack.SquadNames(gameFolder, baseSquads()); }
        catch (Exception ex) { level.MissionLog($"Missions: the squads couldn't be listed ({ex.Message})."); }

        // Left: this level's missions
        var left = new DockPanel { Width = 230 };
        var leftButtons = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 6, 0, 0) };
        leftButtons.Children.Add(MakeButton("New mission", OnNewMission));
        leftButtons.Children.Add(MakeButton("Delete", OnDeleteMission));
        DockPanel.SetDock(leftButtons, Dock.Bottom);
        var leftTitle = new TextBlock { Text = "Missions on this level", FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 6) };
        DockPanel.SetDock(leftTitle, Dock.Top);
        left.Children.Add(leftTitle);
        left.Children.Add(leftButtons);
        left.Children.Add(missionList);
        missionList.SelectionChanged += (_, _) => { mission = missionList.SelectedItem is MissionRow r ? r.Mission : null; objective = null; ShowDetails(); };

        // Bottom: what happened, save and build
        var bottom = new DockPanel { Margin = new Thickness(0, 10, 0, 0) };
        var bottomButtons = new StackPanel { Orientation = Orientation.Horizontal };
        bottomButtons.Children.Add(MakeButton("Save", (_, _) => Save()));
        var build = MakeButton("Build pack", OnBuild);
        build.ToolTip = "Save, then write the custom missions pack (build\\dlc07\\pc\\cache) with every mission, for the game's CUSTOM MISSIONS menu. Restart the game to play them.";
        bottomButtons.Children.Add(build);
        DockPanel.SetDock(bottomButtons, Dock.Right);
        bottom.Children.Add(bottomButtons);
        bottom.Children.Add(status);
        DockPanel.SetDock(bottom, Dock.Bottom);

        var main = new DockPanel { Margin = new Thickness(12) };
        main.Children.Add(bottom);
        DockPanel.SetDock(left, Dock.Left);
        main.Children.Add(left);
        main.Children.Add(new ScrollViewer { Content = details, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        Content = main;

        Closing += (_, e) =>
        {
            if (!changed) return;
            MessageBoxResult answer = MessageBox.Show(this, "Save the missions before closing?", "Missions", MessageBoxButton.YesNoCancel);
            if (answer == MessageBoxResult.Cancel) e.Cancel = true;
            else if (answer == MessageBoxResult.Yes && !Save()) e.Cancel = true;
        };

        int others = list.Missions.Count(m => !OnThisLevel(m));
        status.Text = others > 0 ? $"{others} mission{(others == 1 ? "" : "s")} on other levels (open a level to see its own). Build pack writes all of them." : "Missions are saved in " + missionsPath;
        FillMissionList(null);
    }

    bool OnThisLevel(CustomMission m) => m.Level.Equals(level.MissionLevelName, StringComparison.OrdinalIgnoreCase);

    sealed record MissionRow(CustomMission Mission)
    {
        public override string ToString() => $"{Mission.MenuName}   ({Mission.Objectives.Count} objective{(Mission.Objectives.Count == 1 ? "" : "s")})";
    }

    sealed record ObjectiveRow(int Index, MissionObjective Objective)
    {
        public override string ToString() => $"{Index + 1}. {Objective.Summary}";
    }

    sealed record SquadRow(SquadPlacement Squad)
    {
        public override string ToString() => $"{Squad.Squad} at {Where(Squad.At)}";
    }

    static string Where(Vector3 v) => string.Format(CultureInfo.InvariantCulture, "{0:0.0}, {1:0.0}, {2:0.0}", v.X, v.Y, v.Z);

    static Button MakeButton(string text, RoutedEventHandler click)
    {
        var b = new Button { Content = text, Padding = new Thickness(10, 3, 10, 4), Margin = new Thickness(0, 0, 6, 0) };
        b.Click += click;
        return b;
    }

    void Changed()
    {
        changed = true;
        if (!Title.EndsWith('*')) Title += " *";
        UpdateMarkers();
    }

    void FillMissionList(CustomMission? pick)
    {
        missionList.Items.Clear();
        foreach (CustomMission m in list.Missions.Where(OnThisLevel)) missionList.Items.Add(new MissionRow(m));
        foreach (MissionRow row in missionList.Items)
            if (row.Mission == pick) missionList.SelectedItem = row;
        if (missionList.SelectedItem == null && missionList.Items.Count > 0) missionList.SelectedIndex = 0;
        if (missionList.Items.Count == 0) { mission = null; ShowDetails(); }
    }

    /// <summary>The missions' and objectives' lines again (their names and counts), keeping what is picked.</summary>
    void RefreshMissionRow() => missionList.Items.Refresh();

    // ---- Missions ------------------------------------------------------------------------------------

    void OnNewMission(object sender, RoutedEventArgs e)
    {
        string name = CustomMission.NameFrom($"{level.MissionLevelName}_mission");
        for (int n = 2; list.Missions.Any(m => m.Name.Equals(name, StringComparison.OrdinalIgnoreCase)); n++)
            name = CustomMission.NameFrom($"{level.MissionLevelName}_mission_{n}");
        var m = new CustomMission { Name = name, Level = level.MissionLevelName, HandleZone = level.MissionHandleZone };
        m.StartPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0);
        list.Missions.Add(m);
        Changed();
        FillMissionList(m);
        level.MissionLog($"Missions: {m.Name} made on {m.Level}, the player starting where the view points.");
    }

    void OnDeleteMission(object sender, RoutedEventArgs e)
    {
        if (mission == null) return;
        if (MessageBox.Show(this, $"Delete the mission {mission.MenuName}?", "Missions", MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
        list.Missions.Remove(mission);
        Changed();
        FillMissionList(null);
    }

    bool Save()
    {
        try
        {
            foreach (CustomMission m in list.Missions.Where(OnThisLevel)) m.HandleZone = level.MissionHandleZone;
            list.Save(missionsPath);
            changed = false;
            Title = Title.TrimEnd(' ', '*');
            status.Text = $"Saved: {missionsPath}";
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            MessageBox.Show(this, $"The missions couldn't be saved: {ex.Message}", "Missions");
            return false;
        }
    }

    async void OnBuild(object sender, RoutedEventArgs e)
    {
        if (!Save()) return;
        var button = (Button)sender;
        button.IsEnabled = false;
        status.Text = "Building the pack...";
        try
        {
            string? squads = baseSquads();
            List<string> said = await Task.Run(() => MissionPack.Build(gameFolder, root, list, squads));
            foreach (string line in said) level.MissionLog("Missions: " + line);
            status.Text = said.Count > 0 ? said[^1] : "Built.";
        }
        catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException or InvalidDataException)
        {
            status.Text = "Not built: " + ex.Message;
            level.MissionLog("Missions: the pack wasn't built: " + ex.Message);
        }
        finally { button.IsEnabled = true; }
    }

    // ---- The picked mission -------------------------------------------------------------------------

    static TextBlock Heading(string text) => new() { Text = text, FontWeight = FontWeights.SemiBold, FontSize = 14, Margin = new Thickness(0, 12, 0, 4) };
    static TextBlock Note(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap, Opacity = 0.75, Margin = new Thickness(0, 2, 0, 4) };

    static FrameworkElement Labelled(string label, FrameworkElement control, double width = 120)
    {
        var row = new DockPanel { Margin = new Thickness(0, 3, 0, 3) };
        var text = new TextBlock { Text = label, Width = width, VerticalAlignment = VerticalAlignment.Center };
        DockPanel.SetDock(text, Dock.Left);
        row.Children.Add(text);
        row.Children.Add(control);
        return row;
    }

    static StackPanel Buttons(params Button[] buttons)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 3, 0, 3) };
        foreach (Button b in buttons) row.Children.Add(b);
        return row;
    }

    static float? ParseNumber(string text) =>
        float.TryParse(text.Trim().Replace(',', '.'), NumberStyles.Float, CultureInfo.InvariantCulture, out float v) && float.IsFinite(v) ? v : null;

    TextBox NumberBox(float value, Func<float, bool> take, Action? after = null)
    {
        var box = new TextBox { Text = value.ToString("0.#", CultureInfo.InvariantCulture), Width = 80, HorizontalAlignment = HorizontalAlignment.Left };
        box.LostFocus += (_, _) =>
        {
            if (ParseNumber(box.Text) is float v && v != value && take(v)) { value = v; Changed(); after?.Invoke(); }
            box.Text = value.ToString("0.#", CultureInfo.InvariantCulture);
        };
        return box;
    }

    void ShowDetails()
    {
        details.Children.Clear();
        if (mission == null)
        {
            details.Children.Add(Note("Make a mission with New mission: it is played on this level from the main menu's CUSTOM MISSIONS, " +
                                      "once the pack is built (Build pack) and the game started again."));
            UpdateMarkers();
            return;
        }
        CustomMission m = mission;

        details.Children.Add(Heading("Mission"));
        var name = new TextBox { Text = m.Name };
        name.LostFocus += (_, _) =>
        {
            string wanted = CustomMission.NameFrom(name.Text);
            if (wanted.Length == 0 || wanted == m.Name) { name.Text = m.Name; return; }
            if (list.Missions.Any(o => o != m && o.Name.Equals(wanted, StringComparison.OrdinalIgnoreCase)))
            {
                MessageBox.Show(this, $"Another mission is named {wanted}.", "Missions");
                name.Text = m.Name;
                return;
            }
            m.Name = wanted;
            name.Text = wanted;
            Changed();
            RefreshMissionRow();
        };
        details.Children.Add(Labelled("Name", name));
        details.Children.Add(Note("Lower case letters, digits and _; the menu shows it in capitals (rfa_canyon_raid: RFA CANYON RAID)."));
        var description = new TextBox { Text = m.Description };
        description.LostFocus += (_, _) => { if (description.Text != m.Description) { m.Description = description.Text; Changed(); } };
        details.Children.Add(Labelled("Description", description));

        details.Children.Add(Heading("Player start"));
        var startText = new TextBlock { Text = Where(m.StartPosition), VerticalAlignment = VerticalAlignment.Center };
        details.Children.Add(Labelled("Position", startText));
        details.Children.Add(Labelled("Facing (degrees)", NumberBox(m.StartFacing, f => { m.StartFacing = f; return true; })));
        details.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { m.StartPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0); startText.Text = Where(m.StartPosition); Changed(); }),
            MakeButton("At the picked object", (_, _) =>
            {
                if (Picked() is { } p) { m.StartPosition = p.Position; startText.Text = Where(m.StartPosition); Changed(); }
            })));

        // The mission's area
        details.Children.Add(Heading("Mission area"));
        var areaOn = new CheckBox { Content = "Fail the mission if the player stays out of the area", IsChecked = m.AreaOn, Margin = new Thickness(0, 3, 0, 3) };
        var areaPart = new StackPanel { IsEnabled = m.AreaOn };
        areaOn.Click += (_, _) =>
        {
            m.AreaOn = areaOn.IsChecked == true;
            if (m.AreaOn && m.AreaPosition == Vector3.Zero) m.AreaPosition = m.StartPosition;
            areaPart.IsEnabled = m.AreaOn;
            Changed();
        };
        details.Children.Add(areaOn);
        var areaWhere = new TextBlock { Text = Where(m.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
        areaPart.Children.Add(Labelled("Middle", areaWhere));
        areaPart.Children.Add(Labelled("Radius (m)", NumberBox(m.AreaRadius, r => { if (r < 10) return false; m.AreaRadius = r; return true; })));
        areaPart.Children.Add(Labelled("Seconds to return", NumberBox(m.LeaveSeconds, t => { if (t < 1) return false; m.LeaveSeconds = t; return true; })));
        areaPart.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { m.AreaPosition = level.MissionAimPoint(); areaWhere.Text = Where(m.AreaPosition); Changed(); }),
            MakeButton("At the player start", (_, _) => { m.AreaPosition = m.StartPosition; areaWhere.Text = Where(m.AreaPosition); Changed(); })));
        areaPart.Children.Add(Note("Out of the sphere, the HUD counts down; the mission is failed unless the player comes back in time."));
        details.Children.Add(areaPart);

        details.Children.Add(Heading("Objectives (in order)"));
        var objectives = new ListBox { MinHeight = 90, MaxHeight = 170 };
        for (int i = 0; i < m.Objectives.Count; i++) objectives.Items.Add(new ObjectiveRow(i, m.Objectives[i]));
        var objectivePart = new StackPanel();
        objectives.SelectionChanged += (_, _) =>
        {
            objective = objectives.SelectedItem is ObjectiveRow r ? r.Objective : null;
            ShowObjective(objectivePart, () => objectives.Items.Refresh());
            UpdateMarkers();
        };
        details.Children.Add(objectives);
        details.Children.Add(Buttons(
            MakeButton("+ Kill squads", (_, _) => AddObjective(objectives, ObjectiveKind.KillSquads)),
            MakeButton("+ Monster closet", (_, _) => AddObjective(objectives, ObjectiveKind.MonsterCloset)),
            MakeButton("+ Hold out", (_, _) => AddObjective(objectives, ObjectiveKind.Survive))));
        details.Children.Add(Buttons(
            MakeButton("+ Reach an area", (_, _) => AddObjective(objectives, ObjectiveKind.ReachArea)),
            MakeButton("+ Destroy a target", (_, _) => AddObjective(objectives, ObjectiveKind.DestroyTarget))));
        details.Children.Add(Buttons(
            MakeButton("Up", (_, _) => MoveObjective(objectives, -1)),
            MakeButton("Down", (_, _) => MoveObjective(objectives, 1)),
            MakeButton("Duplicate", (_, _) =>
            {
                if (objective == null) return;
                var copy = System.Text.Json.JsonSerializer.Deserialize<MissionObjective>(System.Text.Json.JsonSerializer.Serialize(objective))!;
                m.Objectives.Insert(m.Objectives.IndexOf(objective) + 1, copy);
                objective = copy;
                Changed();
                RefreshObjectives(objectives);
                RefreshMissionRow();
            }),
            MakeButton("Remove", (_, _) =>
            {
                if (objective == null) return;
                m.Objectives.Remove(objective);
                objective = null;
                Changed();
                RefreshObjectives(objectives);
                RefreshMissionRow();
            })));
        details.Children.Add(objectivePart);
        if (objective != null && m.Objectives.Contains(objective))
            foreach (ObjectiveRow r in objectives.Items) if (r.Objective == objective) objectives.SelectedItem = r;
        if (objectives.SelectedItem == null && objectives.Items.Count > 0) objectives.SelectedIndex = 0;
        if (objectives.Items.Count == 0) ShowObjective(objectivePart, () => objectives.Items.Refresh());
        UpdateMarkers();
    }

    (uint Handle, uint Number, string Label, Vector3 Position, string Class)? Picked()
    {
        if (level.MissionPickedObject() is { } p) return p;
        MessageBox.Show(this, "Pick an object of this level in the view or the outliner first.", "Missions");
        return null;
    }

    void RefreshObjectives(ListBox objectives)
    {
        if (mission == null) return;
        MissionObjective? keep = objective;
        objectives.Items.Clear();
        for (int i = 0; i < mission.Objectives.Count; i++) objectives.Items.Add(new ObjectiveRow(i, mission.Objectives[i]));
        foreach (ObjectiveRow r in objectives.Items) if (r.Objective == keep) objectives.SelectedItem = r;
        if (objectives.SelectedItem == null) { objective = null; }
        UpdateMarkers();
    }

    void AddObjective(ListBox objectives, ObjectiveKind kind)
    {
        if (mission == null) return;
        var o = new MissionObjective { Kind = kind };
        Vector3 aim = level.MissionAimPoint();
        switch (kind)
        {
            case ObjectiveKind.ReachArea:
            case ObjectiveKind.MonsterCloset:
                o.AreaPosition = aim;
                break;
            case ObjectiveKind.DestroyTarget:
                if (level.MissionPickedObject() is { } p)
                {
                    o.Target = p.Handle;
                    o.TargetNumber = p.Number;
                    o.TargetLabel = p.Label;
                    o.TargetPosition = CustomMission.Arr(p.Position);
                }
                break;
        }
        mission.Objectives.Add(o);
        objective = o;
        Changed();
        RefreshObjectives(objectives);
        RefreshMissionRow();
    }

    void MoveObjective(ListBox objectives, int by)
    {
        if (mission == null || objective == null) return;
        int at = mission.Objectives.IndexOf(objective), to = at + by;
        if (at < 0 || to < 0 || to >= mission.Objectives.Count) return;
        mission.Objectives.RemoveAt(at);
        mission.Objectives.Insert(to, objective);
        Changed();
        RefreshObjectives(objectives);
    }

    // ---- The picked objective -----------------------------------------------------------------------

    static string KindName(ObjectiveKind kind) => kind switch
    {
        ObjectiveKind.KillSquads => "Kill squads",
        ObjectiveKind.ReachArea => "Reach an area",
        ObjectiveKind.DestroyTarget => "Destroy a target",
        ObjectiveKind.MonsterCloset => "Monster closet",
        ObjectiveKind.Survive => "Hold out",
        _ => kind.ToString(),
    };

    void ShowObjective(StackPanel part, Action refreshList)
    {
        part.Children.Clear();
        if (objective == null)
        {
            part.Children.Add(Note("Add objectives: the player does them one after another, and the mission is complete after the last."));
            return;
        }
        MissionObjective o = objective;
        part.Children.Add(Heading(KindName(o.Kind)));
        var text = new TextBox { Text = o.Text };
        text.LostFocus += (_, _) => { if (text.Text != o.Text) { o.Text = text.Text; Changed(); refreshList(); } };
        part.Children.Add(Labelled("HUD line", text));
        part.Children.Add(Note($"What the objective says on the HUD (empty: \"{o.DefaultText}\")."));

        switch (o.Kind)
        {
            case ObjectiveKind.KillSquads:
                SquadsEditor(part, o, refreshList);
                part.Children.Add(Note("The squads spawn together when the objective starts, are marked, and attack the player. It is done once all are killed. " +
                                       "For waves, add another Kill squads objective after this one (Duplicate makes a copy to change). " +
                                       "The mission's spawn resource gets the people each squad needs (16 at most)."));
                break;
            case ObjectiveKind.MonsterCloset:
            {
                var where = new TextBlock { Text = Where(o.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
                part.Children.Add(Labelled("Closet", where));
                part.Children.Add(Buttons(
                    MakeButton("Where the view points", (_, _) => { o.AreaPosition = level.MissionAimPoint(); where.Text = Where(o.AreaPosition); Changed(); }),
                    MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { o.AreaPosition = p.Position; where.Text = Where(o.AreaPosition); Changed(); } })));
                SquadsEditor(part, o, refreshList);
                part.Children.Add(Note("As the campaign's ambushes: the squads burst out at their places around the closet when the objective starts, " +
                                       "already knowing where the player is, and attack. Done once all are killed. Alien squads (Grunt_..., Creeper, ...) " +
                                       "are what the campaign's closets hold; place them near the closet."));
                break;
            }
            case ObjectiveKind.Survive:
                part.Children.Add(Labelled("Seconds", NumberBox(o.Seconds, t => { if (t < 5) return false; o.Seconds = t; return true; }, refreshList)));
                SquadsEditor(part, o, refreshList);
                part.Children.Add(Note("A countdown on the HUD (with the HUD line); the objective is done when it runs out. " +
                                       "The squads (none is fine) spawn when it starts, are marked, and attack the player meanwhile."));
                break;
            case ObjectiveKind.ReachArea:
            {
                var where = new TextBlock { Text = Where(o.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
                part.Children.Add(Labelled("Middle", where));
                part.Children.Add(Labelled("Radius (m)", NumberBox(o.Radius, r => { if (r < 1) return false; o.Radius = r; return true; }, refreshList)));
                part.Children.Add(Buttons(
                    MakeButton("Where the view points", (_, _) => { o.AreaPosition = level.MissionAimPoint(); where.Text = Where(o.AreaPosition); Changed(); }),
                    MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { o.AreaPosition = p.Position; where.Text = Where(o.AreaPosition); Changed(); } })));
                part.Children.Add(Note("A waypoint marks the middle, with the GPS route to it. Done once the player is inside the sphere."));
                break;
            }
            case ObjectiveKind.DestroyTarget:
            {
                var target = new TextBlock
                {
                    Text = o.Target == 0xFFFFFFFF ? "(none: pick one, then Use the picked object)" : $"{o.TargetLabel} (handle {o.Target:X8}) at {Where(CustomMission.Vec(o.TargetPosition))}",
                    VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap,
                };
                part.Children.Add(Labelled("Target", target));
                part.Children.Add(Buttons(MakeButton("Use the picked object", (_, _) =>
                {
                    if (Picked() is not { } p) return;
                    o.Target = p.Handle; o.TargetNumber = p.Number; o.TargetLabel = p.Label; o.TargetPosition = CustomMission.Arr(p.Position);
                    target.Text = $"{o.TargetLabel} (handle {o.Target:X8}) at {Where(CustomMission.Vec(o.TargetPosition))}";
                    Changed(); refreshList(); RefreshMissionRow();
                })));
                part.Children.Add(Note("A building or structure of this level (a destructible one: an rfg_mover). It is marked; done once it is destroyed (90% or more)."));
                break;
            }
        }

        if (o.Kind != ObjectiveKind.Survive)
        {
            part.Children.Add(Labelled("Time limit (s)", NumberBox(o.TimeLimit, t => { if (t is > 0 and < 5) return false; o.TimeLimit = Math.Max(0, t); return true; }, refreshList)));
            part.Children.Add(Note("0: none. Otherwise a countdown on the HUD from the objective's start, and the mission is failed when it runs out."));
        }
        FlowEditor(part, o, refreshList);
    }

    /// <summary>The objective's place in the mission's flow: when it starts, its briefing, a checkpoint and what is taken away when done.</summary>
    void FlowEditor(StackPanel part, MissionObjective o, Action refreshList)
    {
        part.Children.Add(Heading("Flow"));

        // When it starts
        var starts = new ComboBox { Width = 260, HorizontalAlignment = HorizontalAlignment.Left };
        starts.Items.Add("Right away");
        starts.Items.Add("After a wait");
        starts.Items.Add("When the player reaches an area");
        starts.SelectedIndex = (int)o.StartsWhen;
        part.Children.Add(Labelled("Starts", starts));
        var startPart = new StackPanel();
        part.Children.Add(startPart);
        void ShowStart()
        {
            startPart.Children.Clear();
            switch (o.StartsWhen)
            {
                case ObjectiveStart.AfterDelay:
                    startPart.Children.Add(Labelled("Wait (s)", NumberBox(o.StartDelay, t => { if (t < 0.5f) return false; o.StartDelay = t; return true; }, refreshList)));
                    break;
                case ObjectiveStart.WhenPlayerReaches:
                {
                    var where = new TextBlock { Text = Where(o.StartAreaPosition), VerticalAlignment = VerticalAlignment.Center };
                    startPart.Children.Add(Labelled("Area's middle", where));
                    startPart.Children.Add(Labelled("Area's radius (m)", NumberBox(o.StartRadius, r => { if (r < 1) return false; o.StartRadius = r; return true; })));
                    startPart.Children.Add(Buttons(
                        MakeButton("Where the view points", (_, _) => { o.StartAreaPosition = level.MissionAimPoint(); where.Text = Where(o.StartAreaPosition); Changed(); }),
                        MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { o.StartAreaPosition = p.Position; where.Text = Where(o.StartAreaPosition); Changed(); } })));
                    startPart.Children.Add(Note("Until the player gets there, a waypoint and the GPS show the way (an ambush: put the area where the squads can't be seen)."));
                    break;
                }
            }
        }
        starts.SelectionChanged += (_, _) =>
        {
            var chosen = (ObjectiveStart)Math.Max(0, starts.SelectedIndex);
            if (chosen == o.StartsWhen) return;
            o.StartsWhen = chosen;
            if (chosen == ObjectiveStart.WhenPlayerReaches && o.StartAreaPosition == Vector3.Zero) o.StartAreaPosition = level.MissionAimPoint();
            Changed(); refreshList(); ShowStart();
        };
        ShowStart();

        // Its briefing
        var briefing = new TextBox { Text = o.Briefing };
        briefing.LostFocus += (_, _) => { if (briefing.Text != o.Briefing) { o.Briefing = briefing.Text; Changed(); } };
        part.Children.Add(Labelled("Briefing", briefing));
        part.Children.Add(Labelled("Briefing shows (s)", NumberBox(o.BriefingSeconds, t => { if (t < 1) return false; o.BriefingSeconds = t; return true; })));
        part.Children.Add(Note("A line in the HUD's message box before the objective starts (empty: none), as the campaign's help messages."));

        // A checkpoint when done
        var checkpoint = new CheckBox { Content = "Checkpoint when done", IsChecked = o.Checkpoint, Margin = new Thickness(0, 6, 0, 3) };
        var checkpointPart = new StackPanel { IsEnabled = o.Checkpoint };
        checkpoint.Click += (_, _) =>
        {
            o.Checkpoint = checkpoint.IsChecked == true;
            if (o.Checkpoint && o.RespawnPosition == Vector3.Zero) o.RespawnPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0);
            checkpointPart.IsEnabled = o.Checkpoint;
            Changed(); refreshList();
        };
        part.Children.Add(checkpoint);
        var respawn = new TextBlock { Text = Where(o.RespawnPosition), VerticalAlignment = VerticalAlignment.Center };
        checkpointPart.Children.Add(Labelled("Start again at", respawn));
        checkpointPart.Children.Add(Labelled("Facing (degrees)", NumberBox(o.RespawnFacing, f => { o.RespawnFacing = f; return true; })));
        checkpointPart.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { o.RespawnPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0); respawn.Text = Where(o.RespawnPosition); Changed(); }),
            MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { o.RespawnPosition = p.Position; respawn.Text = Where(o.RespawnPosition); Changed(); } })));
        checkpointPart.Children.Add(Note("Dying after this objective starts the player again here, at the next objective (the last objective has none: the mission is over)."));
        part.Children.Add(checkpointPart);

        // What is taken away when it is done
        var gone = new ListBox { MinHeight = 40, MaxHeight = 110 };
        void FillGone()
        {
            gone.Items.Clear();
            foreach (LevelObject g in o.RemoveWhenDone) gone.Items.Add(g);
            UpdateMarkers();
        }
        FillGone();
        part.Children.Add(Labelled("When done, remove", gone));
        part.Children.Add(Buttons(
            MakeButton("Add the picked object", (_, _) =>
            {
                if (Picked() is not { } p || o.RemoveWhenDone.Any(g => g.Handle == p.Handle)) return;
                o.RemoveWhenDone.Add(new LevelObject { Handle = p.Handle, Number = p.Number, Class = p.Class, Label = p.Label, Position = CustomMission.Arr(p.Position) });
                Changed(); FillGone();
            }),
            MakeButton("Take it off the list", (_, _) =>
            {
                if (gone.SelectedItem is LevelObject g) { o.RemoveWhenDone.Remove(g); Changed(); FillGone(); }
            })));
        part.Children.Add(Note("Objects of the level taken away when the objective is done: a barricade or a door is deleted, a force field switched off."));
    }

    /// <summary>The squads of an objective: their list, the squad type to use, adding where the view points, changing and removing.</summary>
    void SquadsEditor(StackPanel part, MissionObjective o, Action refreshList)
    {
        var squads = new ListBox { MinHeight = 80, MaxHeight = 160 };
        void FillSquads()
        {
            squads.Items.Clear();
            foreach (SquadPlacement s in o.Squads) squads.Items.Add(new SquadRow(s));
            UpdateMarkers();
        }
        FillSquads();
        var type = new ComboBox { IsEditable = true, ItemsSource = squadNames, Text = o.Squads.LastOrDefault()?.Squad ?? DefaultSquad(o.Kind) };
        part.Children.Add(Labelled("Squad", type));
        part.Children.Add(Buttons(
            MakeButton("Add one where the view points", (_, _) =>
            {
                if (o.Squads.Count >= MissionObjective.MaxSquads)
                {
                    MessageBox.Show(this, $"At most {MissionObjective.MaxSquads} squads in one objective: add another objective for the next wave.", "Missions");
                    return;
                }
                if (type.Text.Trim().Length == 0) return;
                o.Squads.Add(new SquadPlacement { Squad = type.Text.Trim(), At = level.MissionAimPoint() + new Vector3(0, 0.5f, 0) });
                Changed(); FillSquads(); refreshList(); RefreshMissionRow();
            }),
            MakeButton("Make the picked one this squad", (_, _) =>
            {
                if (squads.SelectedItem is SquadRow r && type.Text.Trim().Length > 0) { r.Squad.Squad = type.Text.Trim(); Changed(); FillSquads(); }
            })));
        part.Children.Add(Buttons(
            MakeButton("Move it where the view points", (_, _) =>
            {
                if (squads.SelectedItem is SquadRow r) { r.Squad.At = level.MissionAimPoint() + new Vector3(0, 0.5f, 0); Changed(); FillSquads(); }
            }),
            MakeButton("Remove it", (_, _) =>
            {
                if (squads.SelectedItem is SquadRow r) { o.Squads.Remove(r.Squad); Changed(); FillSquads(); refreshList(); RefreshMissionRow(); }
            })));
        part.Children.Add(squads);
    }

    string DefaultSquad(ObjectiveKind kind)
    {
        string wanted = kind == ObjectiveKind.MonsterCloset ? "Grunt_Ball" : "Cul_Assault_Rifle";
        return squadNames.FirstOrDefault(s => s.Equals(wanted, StringComparison.OrdinalIgnoreCase)) ?? squadNames.FirstOrDefault() ?? wanted;
    }

    // ---- In the level's view ------------------------------------------------------------------------

    /// <summary>The picked mission's places shown in the level's view (the picked objective's brighter); none without one.</summary>
    void UpdateMarkers()
    {
        var markers = new List<MissionMarker>();
        if (mission is { } m)
        {
            markers.Add(new MissionMarker(m.StartPosition, 0, MissionMarkerKind.Start, true));
            if (m.AreaOn) markers.Add(new MissionMarker(m.AreaPosition, m.AreaRadius, MissionMarkerKind.MissionArea, false));
            foreach (MissionObjective o in m.Objectives)
            {
                bool picked = o == objective;
                foreach (SquadPlacement s in o.Squads) markers.Add(new MissionMarker(s.At, 0, MissionMarkerKind.Squad, picked));
                if (o.StartsWhen == ObjectiveStart.WhenPlayerReaches) markers.Add(new MissionMarker(o.StartAreaPosition, o.StartRadius, MissionMarkerKind.StartArea, picked));
                if (o.Checkpoint) markers.Add(new MissionMarker(o.RespawnPosition, 0, MissionMarkerKind.Respawn, picked));
                foreach (LevelObject g in o.RemoveWhenDone) markers.Add(new MissionMarker(CustomMission.Vec(g.Position), 0, MissionMarkerKind.Removed, picked));
                switch (o.Kind)
                {
                    case ObjectiveKind.ReachArea: markers.Add(new MissionMarker(o.AreaPosition, o.Radius, MissionMarkerKind.Area, picked)); break;
                    case ObjectiveKind.MonsterCloset: markers.Add(new MissionMarker(o.AreaPosition, 0, MissionMarkerKind.Closet, picked)); break;
                    case ObjectiveKind.DestroyTarget when o.Target != 0xFFFFFFFF:
                        markers.Add(new MissionMarker(CustomMission.Vec(o.TargetPosition), 0, MissionMarkerKind.Target, picked));
                        break;
                }
            }
        }
        level.ShowMissionMarkers(markers);
    }
}
