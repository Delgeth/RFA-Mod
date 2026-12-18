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
    /// <summary>The pack was written (build\dlc07): what the editor kept of its old archives is let go.</summary>
    void MissionPackWritten();

    /// <summary>The level's name for the pack: its zone's (world_08_03, or an editor level's own).</summary>
    string MissionLevelName { get; }

    /// <summary>The first byte of the level's own objects' handles.</summary>
    byte MissionHandleZone { get; }

    /// <summary>Where the middle of the view points.</summary>
    Vector3 MissionAimPoint();

    /// <summary>Where the view's camera is (a cutscene shot's place).</summary>
    Vector3 MissionEyePoint();

    /// <summary>Puts the view's camera at a place looking at another (to see a cutscene shot).</summary>
    void MissionViewFrom(Vector3 eye, Vector3 at);

    /// <summary>The picked object, if it is one of the level's own: its handle, number, a name for it and where it is.</summary>
    (uint Handle, uint Number, string Label, Vector3 Position, string Class)? MissionPickedObject();

    void MissionLog(string line);

    /// <summary>Names a script function's text parameter takes: its table's (explosions, effects, weapons, ...) and what the game's scripts pass.</summary>
    IReadOnlyList<string> MissionChoices(string function, int parameter, string parameterName);

    /// <summary>Shows the mission's places in the level's view (none: takes them away).</summary>
    void ShowMissionMarkers(IReadOnlyList<MissionMarker> markers);

    /// <summary>
    /// Puts this level's hubs' objects (givers, start nodes, triggers, their script) into the level's zone, in place of
    /// those put there before (none: takes them out). Returns a line for the log, or null when nothing changed.
    /// </summary>
    string? MissionPutHubs(IReadOnlyList<MissionHub> hubs);
    /// <summary>Puts the sectors' target watchers into the level's zone (SectorLayer.AddToLevel), as the hubs' objects, and saves the level.</summary>
    string? MissionPutSectors(IReadOnlyList<MissionSector> sectors);

    /// <summary>The names a zone class's property takes (its schema's list, or the table it names): vehicle spawn groups, exo and turret types.</summary>
    IReadOnlyList<string> MissionPropertyChoices(string className, string propertyName);

    /// <summary>A table of the game's as the game sees it (yours if you changed it), as text; null if there's none.</summary>
    string? MissionGameTable(string fileName);

    /// <summary>Opens a file of the game's (a zone or layer as a level, a table in the table editor); why not, or null.</summary>
    string? MissionOpenFile(string fileName);

    /// <summary>The level's view as it is drawn now (for a mission's thumbnail); null if it can't be had.</summary>
    System.Windows.Media.Imaging.BitmapSource? MissionViewPicture();

    /// <summary>Puts a picture file into the game's interface pictures as <paramref name="image"/> (MissionPictures). Returns a line for the log.</summary>
    string MissionMakeThumbnail(string image, string pictureFile);

    /// <summary>A file of the game's as the game sees it, or null.</summary>
    byte[]? MissionReadFile(string fileName);

    /// <summary>The level is one of the editor's own (a new archive in overrides\), not one of the game's.</summary>
    bool MissionLevelIsOwn { get; }

    /// <summary>The level has changes not saved yet.</summary>
    bool MissionLevelUnsaved { get; }

    /// <summary>The level's own archive with the editor's changes folded in, to share (Export level); null for one of the game's levels.</summary>
    (string FileName, byte[] Data)? MissionLevelArchive();
    /// <summary>What lists the level in its game mode's map list (its Ruin or Infestation rows, names, pictures), or null.</summary>
    RfaFormats.Packages.LevelMenu? MissionLevelMenu(CustomMissionList content);
    /// <summary>The overrides folder (for the replacements a level's export can carry).</summary>
    string MissionOverridesFolder { get; }

    /// <summary>
    /// The nearest point of the level's nav mesh (where the game puts people) to a point and how far it is (infinite if
    /// none is within about 50 m); null if the level has no nav mesh.
    /// </summary>
    (Vector3 Point, float Distance)? MissionNavNearest(Vector3 at);

    /// <summary>Puts missions' own objects (blocks) into the open zone as mission objects; their handles there, in order.</summary>
    IReadOnlyList<uint> MissionPutObjects(IReadOnlyList<byte[]> blocks);

    /// <summary>Every mission object in the open zone as it is now: its handle and block.</summary>
    IReadOnlyList<(uint Handle, byte[] Block)> MissionObjectsNow();

    /// <summary>Takes mission objects out of the open zone (a deleted mission's).</summary>
    void MissionRemoveObjects(IReadOnlyCollection<uint> handles);

    /// <summary>The picked object's handle if it is a mission object.</summary>
    uint? MissionPickedObjectHandle { get; }

    /// <summary>Picks an object in the view (and looks at it).</summary>
    void MissionSelectObject(uint handle);

    /// <summary>Makes the picked level object a mission object (<paramref name="take"/>), or the picked mission object the level's again; why not, or null.</summary>
    string? MissionTakeOrGivePicked(bool take);
}

enum MissionMarkerKind { Start, Squad, Closet, Area, Target, MissionArea, StartArea, Respawn, Removed, EventArea, EventPlace, Giver, StartNode, Ally, Vehicle, PathPoint, Goal, NodeRing }

/// <summary>What a mission place is drawn as in the level's view: the model of a squad's leader, a character, a vehicle spawn group's first vehicle, an exo or a turret.</summary>
enum MissionLook { None, Squad, Character, VehicleSet, Exo, Turret }

/// <summary>
/// A place of a mission to show in the level's view: a point, or a sphere (<paramref name="Radius"/> over 0). Drawn with
/// <see cref="Look"/>'s model when it has one; one with <see cref="MoveTo"/> can be picked and dragged in the view
/// (<see cref="TurnTo"/>: turned, its facing in degrees), and <see cref="Remove"/> and <see cref="Duplicate"/> offered.
/// </summary>
sealed record MissionMarker(Vector3 At, float Radius, MissionMarkerKind Kind, bool Picked)
{
    /// <summary>What it is, the same each time the markers are made again (its owner and which of its places).</summary>
    public (object Owner, string Slot)? Key { get; init; }
    public string Label { get; init; } = "";
    public MissionLook Look { get; init; }
    public string LookName { get; init; } = "";
    public float? Facing { get; init; }
    public Action<Vector3>? MoveTo { get; init; }
    public Action<float>? TurnTo { get; init; }
    /// <summary>Picked in the view: shown in the builder (its objective or giver picked).</summary>
    public Action? Pick { get; init; }
    public Action? Remove { get; init; }
    public Action? Duplicate { get; init; }
    /// <summary>A line drawn from it through these points (a patrol's route, the way to a squad's goal).</summary>
    public IReadOnlyList<Vector3>? Line { get; init; }
    /// <summary>An area's shape: a box is drawn as one (turned to its facing), a sphere as a ring of <see cref="Radius"/>.</summary>
    public RegionShape? Shape { get; init; }
    /// <summary>People spawn here (a squad, a giver): put on the nav mesh when let go near it.</summary>
    public bool OnNavMesh { get; init; }
    /// <summary>What is wrong with where it is (off the nav mesh), shown over it in red; empty if nothing.</summary>
    public string Warning { get; init; } = "";
}

/// <summary>
/// The mission builder: the custom missions played on the open level (the main menu's CUSTOM MISSIONS), each a name,
/// where the player starts and its objectives one after another: kill squads (they spawn together and attack), reach an
/// area, destroy a target, a monster closet, hold out; each with a time limit if wanted, and the mission with an area
/// the player must stay in. Places are taken from where the middle of the level's view points, targets from the picked
/// object. Saved in build\dlc07\custom_missions.json; Build pack writes the pack the game plays them from (see
/// <see cref="MissionPack"/>).
/// </summary>
sealed partial class MissionBuilder : UserControl
{
    readonly IMissionLevel level;
    readonly string root, gameFolder;
    readonly string missionsPath;
    readonly Func<string?> baseSquads;
    CustomMissionList list;
    List<string> squadNames = [];

    readonly ListBox missionList = new() { MinHeight = 120 };
    readonly TextBlock leftTitle = new() { FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 6), TextWrapping = TextWrapping.Wrap };
    readonly StackPanel details = new() { Margin = new Thickness(12, 0, 0, 0) };
    // What the right side shows: the details scrolled (a hub, nothing picked), or a mission's tabs (each scrolled itself).
    readonly ContentControl detailsHost = new() { Focusable = false };
    ScrollViewer? detailsScroll;
    readonly TextBlock status = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 12, 0), VerticalAlignment = VerticalAlignment.Center };
    CustomMission? mission;
    MissionHub? hub;
    MissionSector? sector;
    MissionGiver? giver;
    MissionObjective? objective;
    // Unsaved changes: the missions' (shared by every level's builder), not this panel's.
    bool showMarkers = true;  // the mission's places drawn in the level's view

    bool changed
    {
        get => unsavedLists.GetValueOrDefault(missionsPath);
        set => unsavedLists[missionsPath] = value;
    }

    /// <summary>The window this panel is in (where its message boxes go).</summary>
    Window Host => Window.GetWindow(this) ?? Application.Current.MainWindow;

    // Every builder (one a level open) edits the same missions: the list read once from its file.
    static readonly Dictionary<string, CustomMissionList> lists = new(StringComparer.OrdinalIgnoreCase);
    static readonly Dictionary<string, bool> unsavedLists = new(StringComparer.OrdinalIgnoreCase);

    /// <summary>Asked when its level is closed: unsaved missions saved, left as they are, or the level kept open.</summary>
    public bool ConfirmLeave()
    {
        level.ShowMissionMarkers([]);
        MissionObjectsMayHaveChanged();
        if (!changed) return true;
        MessageBoxResult answer = MessageBox.Show(Host, "Save the custom missions before closing the level?", "Missions", MessageBoxButton.YesNoCancel);
        if (answer == MessageBoxResult.Cancel) return false;
        return answer == MessageBoxResult.No || Save();
    }

    public MissionBuilder(IMissionLevel level, string root, string gameFolder, Func<string?> baseSquads)
    {
        this.level = level;
        this.root = root;
        this.gameFolder = gameFolder;
        this.baseSquads = baseSquads;
        missionsPath = MissionPack.MissionsFile(root);
        if (Application.Current?.TryFindResource("TextBrush") is Brush fore) Foreground = fore;

        if (lists.TryGetValue(missionsPath, out CustomMissionList? known)) list = known;
        else
        {
            try { list = CustomMissionList.Load(missionsPath); }
            catch (Exception ex)
            {
                list = new CustomMissionList();
                level.MissionLog($"Missions: the custom missions file couldn't be read ({missionsPath}): {ex.Message}. Saving will write a new one.");
            }
            lists[missionsPath] = list;
        }
        try { squadNames = MissionPack.SquadNames(gameFolder, baseSquads()); }
        catch (Exception ex) { level.MissionLog($"Missions: the squads couldn't be listed ({ex.Message})."); }

        // Left: this level's missions
        var left = new DockPanel { Width = 210 };
        // (Wrapped: four buttons don't fit the list's width in one row.)
        var leftButtons = new WrapPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 6, 0, 0) };
        leftButtons.Children.Add(MakeButton("New mission", OnNewMission));
        leftButtons.Children.Add(MakeButton("New hub", OnNewHub));
        leftButtons.Children.Add(MakeButton("New sector", OnNewSector));
        leftButtons.Children.Add(MakeButton("Delete", OnDeleteMission));
        foreach (Button b in leftButtons.Children.OfType<Button>()) b.Margin = new Thickness(0, 0, 6, 4);  // (a gap between the rows too)
        DockPanel.SetDock(leftButtons, Dock.Bottom);
        leftTitle.Text = $"Missions on {level.MissionLevelName}" + (changed ? " *" : "");
        DockPanel.SetDock(leftTitle, Dock.Top);
        left.Children.Add(leftTitle);
        left.Children.Add(leftButtons);
        left.Children.Add(MissionLists());
        missionList.SelectionChanged += (_, _) =>
        {
            if (missionList.SelectedItem == null && gameMission != null) return;  // (cleared for a game's mission)
            gameMission = null;
            mission = missionList.SelectedItem is MissionRow r ? r.Mission : null;
            hub = missionList.SelectedItem is HubRow h ? h.Hub : null;
            sector = missionList.SelectedItem is SectorRow sr ? sr.Sector : null;
            objective = null;
            giver = null;
            ShowDetails();
        };

        // Bottom: what happened, save and build
        var bottom = new DockPanel { Margin = new Thickness(0, 10, 0, 0) };
        var bottomButtons = new StackPanel { Orientation = Orientation.Horizontal };
        var markersOn = new CheckBox { Content = "Show in the view", IsChecked = true, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 10, 0) };
        markersOn.Click += (_, _) => { showMarkers = markersOn.IsChecked == true; UpdateMarkers(); };
        bottomButtons.Children.Add(markersOn);
        bottomButtons.Children.Add(MakeButton("Save", (_, _) => Save()));
        var build = MakeButton("Build pack", OnBuild);
        build.ToolTip = "Save, then write the custom missions pack (build\\dlc07\\pc\\cache) with every mission, for the game's CUSTOM MISSIONS menu. Restart the game to play them.";
        bottomButtons.Children.Add(build);
        var export = MakeButton("Export level...", OnExport);
        export.ToolTip = "Save, then make a file of this level and its missions to share. Players add it with the launcher's CUSTOM LEVELS > ADD.";
        bottomButtons.Children.Add(export);
        DockPanel.SetDock(bottomButtons, Dock.Right);
        bottom.Children.Add(bottomButtons);
        bottom.Children.Add(status);
        DockPanel.SetDock(bottom, Dock.Bottom);

        var main = new DockPanel { Margin = new Thickness(6) };
        main.Children.Add(bottom);
        DockPanel.SetDock(left, Dock.Left);
        main.Children.Add(left);
        detailsScroll = new ScrollViewer { Content = details, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        detailsHost.Content = detailsScroll;
        main.Children.Add(detailsHost);
        Content = main;


        int others = list.Missions.Count(m => !OnThisLevel(m));
        status.Text = others > 0 ? $"{others} mission{(others == 1 ? "" : "s")} on other levels (open a level to see its own). Build pack writes all of them." : "Missions are saved in " + missionsPath;
        FillMissionList(null);
        LoadObjects();
    }

    bool OnThisLevel(CustomMission m) => m.Level.Equals(level.MissionLevelName, StringComparison.OrdinalIgnoreCase);

    sealed record HubRow(MissionHub Hub)
    {
        public override string ToString() => $"{Hub.MenuName}   (hub, {Hub.Givers.Count} giver{(Hub.Givers.Count == 1 ? "" : "s")})";
    }

    sealed record SectorRow(MissionSector Sector)
    {
        public override string ToString() =>
            $"{Sector.MenuName}   (sector: {Sector.Missions.Count} mission{(Sector.Missions.Count == 1 ? "" : "s")}, {Sector.Targets.Count} target{(Sector.Targets.Count == 1 ? "" : "s")})";
    }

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
        public override string ToString() => $"{Squad.Squad} at {Where(Squad.At)}" + (Squad.OrdersSummary.Length > 0 ? $" ({Squad.OrdersSummary})" : "");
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
        if (!leftTitle.Text.EndsWith('*')) leftTitle.Text += " *";
        UpdateMarkers();
    }

    void FillMissionList(object? pick)
    {
        missionList.Items.Clear();
        foreach (MissionHub h in list.Hubs.Where(h => h.Level.Equals(level.MissionLevelName, StringComparison.OrdinalIgnoreCase))) missionList.Items.Add(new HubRow(h));
        foreach (CustomMission m in list.Missions.Where(OnThisLevel)) missionList.Items.Add(new MissionRow(m));
        foreach (MissionSector x in SectorsHere()) missionList.Items.Add(new SectorRow(x));
        foreach (object row in missionList.Items)
            if (row is MissionRow mr && mr.Mission == pick || row is HubRow hr && hr.Hub == pick || row is SectorRow sr && sr.Sector == pick) missionList.SelectedItem = row;
        if (missionList.SelectedItem == null && missionList.Items.Count > 0) missionList.SelectedIndex = 0;
        if (missionList.Items.Count == 0) { mission = null; hub = null; sector = null; ShowDetails(); }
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
        if (sector != null)
        {
            if (MessageBox.Show(Host, $"Delete the sector {sector.MenuName}?", "Missions", MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
            list.Sectors.Remove(sector);
            sector = null;
            Changed();
            FillMissionList(null);
            return;
        }
        if (hub != null)
        {
            if (MessageBox.Show(Host, $"Delete the hub {hub.MenuName}?", "Missions", MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
            list.Hubs.Remove(hub);
            hub = null;
            Changed();
            FillMissionList(null);
            return;
        }
        if (mission == null) return;
        if (MessageBox.Show(Host, $"Delete the mission {mission.MenuName}?" + (OwnedHandles(mission).Count > 0 ? $" Its {OwnedHandles(mission).Count} object(s) of its own go with it." : ""),
                            "Missions", MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
        level.MissionRemoveObjects(OwnedHandles(mission));
        list.Missions.Remove(mission);
        Changed();
        FillMissionList(null);
    }

    bool Save()
    {
        try
        {
            SyncObjects();
            foreach (CustomMission m in list.Missions.Where(OnThisLevel)) m.HandleZone = level.MissionHandleZone;
            foreach (MissionHub h in list.Hubs.Where(h => h.Level.Equals(level.MissionLevelName, StringComparison.OrdinalIgnoreCase))) h.HandleZone = level.MissionHandleZone;
            list.Save(missionsPath);
            // A hub is part of its level (it runs with no mission on): its objects go into the level's zone, saved
            // with the level.
            var hubsHere = list.Hubs.Where(h => h.Level.Equals(level.MissionLevelName, StringComparison.OrdinalIgnoreCase)).ToList();
            foreach (MissionHub h in hubsHere)
                if (h.Problem(list.Missions) is { } problem) throw new InvalidOperationException($"hub {h.Name}: {problem}");
            if (level.MissionPutHubs(hubsHere) is { } put) level.MissionLog("Missions: " + put);
            // Sectors' targets are watched in the level too (destroyed whether a mission is on or not).
            var sectorsHere = SectorsHere().ToList();
            foreach (MissionSector x in sectorsHere) x.HandleZone = level.MissionHandleZone;
            list.Save(missionsPath);
            if (level.MissionPutSectors(sectorsHere.Where(x => x.Problem(list.Missions) == null).ToList()) is { } putSectors)
                level.MissionLog("Missions: " + putSectors);
            changed = false;
            leftTitle.Text = leftTitle.Text.TrimEnd(' ', '*');
            status.Text = $"Saved: {missionsPath}";
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            MessageBox.Show(Host, $"The missions couldn't be saved: {ex.Message}", "Missions");
            return false;
        }
        catch (InvalidOperationException ex)
        {
            MessageBox.Show(Host, $"The missions were saved, but the hub or sectors couldn't be put into the level: {ex.Message}", "Missions");
            return false;
        }
    }

    async void OnBuild(object sender, RoutedEventArgs e)
    {
        if (!Save()) return;
        // People placed off this level's nav mesh: the game puts them elsewhere (said, not stopped).
        foreach (CustomMission m in list.Missions.Where(OnThisLevel))
            for (int i = 0; i < m.Objectives.Count; i++)
                foreach (SquadPlacement q in m.Objectives[i].Squads.Concat(m.Objectives[i].Allies).Where(q => q.Riding == null))
                    if (NavWarning(q.At) is { Length: > 0 } warning)
                        level.MissionLog($"Missions: {m.Name}, objective {i + 1}, {q.Squad} at {Where(q.At)}: {warning}");
        var button = (Button)sender;
        button.IsEnabled = false;
        status.Text = "Building the pack...";
        try
        {
            string? squads = baseSquads();
            string? vehicleGroups = level.MissionGameTable("spawn_group_vehicle.xtbl");
            List<string> said;
            try
            {
                said = await Task.Run(() =>
                {
                    var lines = MissionPack.Build(gameFolder, root, list, squads, vehicleGroups);
                    // The levels in user_maps have missions too: the pack is built again with theirs (the mount step,
                    // as the launcher runs it before the game starts), so it stays whole.
                    if (RfaFormats.Packages.UserMaps.Scan(gameFolder, root).Any(l => l.Active && (l.Content.Missions.Count > 0 || l.Content.Hubs.Count > 0)))
                        lines.AddRange(RfaFormats.Packages.UserMaps.Mount(gameFolder, root, out _).Select(x => "user_maps: " + x));
                    return lines;
                });
            }
            finally { level.MissionPackWritten(); }  // (even half written, the old directories no longer fit the files)
            foreach (string line in said) level.MissionLog("Missions: " + line);
            // The missions' own thumbnails, into the game's interface pictures (their rows name them).
            foreach (CustomMission withPicture in list.Missions.Where(x => System.IO.File.Exists(MissionPack.ThumbnailFile(root, x.Name))))
            {
                try { level.MissionLog("Missions: thumbnail " + level.MissionMakeThumbnail(MissionPack.ThumbnailImage(withPicture.Name), MissionPack.ThumbnailFile(root, withPicture.Name))); }
                catch (Exception ex) when (ex is InvalidDataException or IOException or NotSupportedException or InvalidOperationException or UnauthorizedAccessException)
                {
                    level.MissionLog($"Missions: {withPicture.Name}'s thumbnail couldn't be put in the game: {ex.Message}");
                }
            }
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

    /// <summary>A section's title: <see cref="Sectioned"/> makes it a fold (an expander) holding what follows it.</summary>
    static TextBlock Heading(string text, string? key = null) =>
        new() { Text = text, FontWeight = FontWeights.SemiBold, FontSize = 14, Margin = new Thickness(0, 12, 0, 4), Tag = "heading:" + (key ?? text) };

    /// <summary>The sections folded away (by key), kept while the window is open; these start folded.</summary>
    readonly HashSet<string> folded = ["Flow", "Scripted events", "Vehicles, exos and turrets", "Dialog", "Briefing"];

    /// <summary>
    /// Makes each heading in the panel (not in what it holds) a fold: an expander titled by it, holding what follows up
    /// to the next heading. Whether one is open is remembered by its key.
    /// </summary>
    void Sectioned(Panel panel)
    {
        List<UIElement> items = panel.Children.Cast<UIElement>().ToList();
        panel.Children.Clear();
        StackPanel? body = null;
        foreach (UIElement item in items)
        {
            if (item is TextBlock { Tag: string tag } heading && tag.StartsWith("heading:", StringComparison.Ordinal))
            {
                string key = tag["heading:".Length..];
                body = new StackPanel { Margin = new Thickness(16, 2, 0, 4) };
                var title = new TextBlock { Text = heading.Text, FontWeight = FontWeights.SemiBold, FontSize = 14 };
                var fold = new Expander { Header = title, Content = body, IsExpanded = !folded.Contains(key), Margin = new Thickness(0, 10, 0, 0) };
                if (TryFindResource("TextBrush") is Brush fore) fold.Foreground = fore;
                fold.Expanded += (_, _) => folded.Remove(key);
                fold.Collapsed += (_, _) => folded.Add(key);
                panel.Children.Add(fold);
            }
            else if (body != null) body.Children.Add(item);
            else panel.Children.Add(item);
        }
    }

    int missionTab;  // the mission's tab shown (Mission, Player, Objectives), kept as missions are picked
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

    /// <summary>
    /// A size in metres (a radius, a box's sides): a slider from <paramref name="least"/> to <paramref name="most"/>
    /// (further if the value is past it) beside its number, both changing it as they move (in half metres on the slider).
    /// </summary>
    FrameworkElement SizeBox(float value, float least, float most, Func<float, bool> take, Action? after = null)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal };
        var slider = new Slider
        {
            Minimum = least, Maximum = Math.Max(most, value), Value = Math.Clamp(value, least, Math.Max(most, value)),
            Width = 170, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0),
            SmallChange = 0.5, LargeChange = Math.Max(1, (most - least) / 10),
        };
        var box = new TextBox { Text = value.ToString("0.#", CultureInfo.InvariantCulture), Width = 60, VerticalAlignment = VerticalAlignment.Center };
        bool quiet = false, dragging = false, owed = false;
        void Take(float v, bool fromSlider)
        {
            if (v == value || !take(v)) { box.Text = value.ToString("0.#", CultureInfo.InvariantCulture); return; }
            value = v;
            Changed();  // (the view's markers follow at once)
            // Lists and the like once the slider is let go: refreshed mid-drag, they could build the panel again under it.
            if (dragging) owed = true;
            else after?.Invoke();
            quiet = true;
            box.Text = v.ToString("0.#", CultureInfo.InvariantCulture);
            if (!fromSlider)
            {
                if (v > slider.Maximum) slider.Maximum = v;
                slider.Value = Math.Clamp(v, slider.Minimum, slider.Maximum);
            }
            quiet = false;
        }
        slider.ValueChanged += (_, e) => { if (!quiet) Take(MathF.Round((float)e.NewValue * 2) / 2, true); };
        slider.AddHandler(System.Windows.Controls.Primitives.Thumb.DragStartedEvent,
            new System.Windows.Controls.Primitives.DragStartedEventHandler((_, _) => dragging = true));
        slider.AddHandler(System.Windows.Controls.Primitives.Thumb.DragCompletedEvent,
            new System.Windows.Controls.Primitives.DragCompletedEventHandler((_, _) =>
            {
                dragging = false;
                if (owed) { owed = false; after?.Invoke(); }
            }));
        box.LostFocus += (_, _) =>
        {
            if (ParseNumber(box.Text) is float v) Take(v, false);
            else box.Text = value.ToString("0.#", CultureInfo.InvariantCulture);
        };
        box.KeyDown += (_, e) => { if (e.Key == System.Windows.Input.Key.Enter && ParseNumber(box.Text) is float v) Take(v, false); };
        row.Children.Add(slider);
        row.Children.Add(box);
        return row;
    }

    void ShowDetails()
    {
        details.Children.Clear();
        detailsHost.Content = detailsScroll;
        if (gameMission != null)
        {
            ShowGameMission(gameMission);
            return;
        }
        if (hub != null)
        {
            ShowHub(hub);
            return;
        }
        if (sector != null)
        {
            ShowSector(sector);
            return;
        }
        if (mission == null)
        {
            details.Children.Add(Note("Make a mission with New mission: it is played on this level from the main menu's CUSTOM MISSIONS, " +
                                      "once the pack is built (Build pack) and the game started again."));
            UpdateMarkers();
            return;
        }
        CustomMission m = mission;
        var missionPanel = new StackPanel();
        var playerPanel = new StackPanel();

        missionPanel.Children.Add(Heading("Mission"));
        var name = new TextBox { Text = m.Name };
        name.LostFocus += (_, _) =>
        {
            string wanted = CustomMission.NameFrom(name.Text);
            if (wanted.Length == 0 || wanted == m.Name) { name.Text = m.Name; return; }
            if (list.Missions.Any(o => o != m && o.Name.Equals(wanted, StringComparison.OrdinalIgnoreCase)))
            {
                MessageBox.Show(Host, $"Another mission is named {wanted}.", "Missions");
                name.Text = m.Name;
                return;
            }
            if (wanted.EndsWith(MissionHub.Suffix, StringComparison.Ordinal))
            {
                MessageBox.Show(Host, "A mission's name can't end in _hub (that's how the game's loader knows a hub).", "Missions");
                name.Text = m.Name;
                return;
            }
            foreach (MissionGiver g in list.Hubs.SelectMany(h => h.Givers).Where(g => g.Mission.Equals(m.Name, StringComparison.OrdinalIgnoreCase)))
                g.Mission = wanted;
            m.Name = wanted;
            name.Text = wanted;
            Changed();
            RefreshMissionRow();
        };
        missionPanel.Children.Add(Labelled("Name", name));
        missionPanel.Children.Add(Note("Lower case letters, digits and _; the menu shows it in capitals (rfa_canyon_raid: RFA CANYON RAID)."));
        var description = new TextBox { Text = m.Description };
        description.LostFocus += (_, _) => { if (description.Text != m.Description) { m.Description = description.Text; Changed(); } };
        missionPanel.Children.Add(Labelled("Description", description));

        missionPanel.Children.Add(Heading("Player start"));
        var startText = new TextBlock { Text = Where(m.StartPosition), VerticalAlignment = VerticalAlignment.Center };
        missionPanel.Children.Add(Labelled("Position", startText));
        missionPanel.Children.Add(Labelled("Facing (degrees)", NumberBox(m.StartFacing, f => { m.StartFacing = f; return true; })));
        missionPanel.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { m.StartPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0); startText.Text = Where(m.StartPosition); Changed(); }),
            MakeButton("At the picked object", (_, _) =>
            {
                if (Picked() is { } p) { m.StartPosition = p.Position; startText.Text = Where(m.StartPosition); Changed(); }
            })));

        // The mission's area
        missionPanel.Children.Add(Heading("Mission area"));
        var areaOn = new CheckBox { Content = "Fail the mission if the player stays out of the area", IsChecked = m.AreaOn, Margin = new Thickness(0, 3, 0, 3) };
        var areaPart = new StackPanel { IsEnabled = m.AreaOn };
        areaOn.Click += (_, _) =>
        {
            m.AreaOn = areaOn.IsChecked == true;
            if (m.AreaOn && m.AreaPosition == Vector3.Zero) m.AreaPosition = m.StartPosition;
            areaPart.IsEnabled = m.AreaOn;
            Changed();
        };
        missionPanel.Children.Add(areaOn);
        var areaWhere = new TextBlock { Text = Where(m.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
        areaPart.Children.Add(Labelled("Middle", areaWhere));
        ShapeEditor(areaPart, m.AreaShape, () => m.AreaRadius, r => m.AreaRadius = r, 10, UpdateMarkers);
        areaPart.Children.Add(Labelled("Seconds to return", NumberBox(m.LeaveSeconds, t => { if (t < 1) return false; m.LeaveSeconds = t; return true; })));
        areaPart.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { m.AreaPosition = level.MissionAimPoint(); areaWhere.Text = Where(m.AreaPosition); Changed(); }),
            MakeButton("At the player start", (_, _) => { m.AreaPosition = m.StartPosition; areaWhere.Text = Where(m.AreaPosition); Changed(); })));
        areaPart.Children.Add(Note("Out of the sphere, the HUD counts down; the mission is failed unless the player comes back in time."));
        missionPanel.Children.Add(areaPart);
        ObjectsEditor(missionPanel, m);

        // The player at the start
        playerPanel.Children.Add(Heading("Weapons, tier and reward"));
        var reset = new CheckBox { Content = "Take their weapons away first", IsChecked = m.ResetWeapons, Margin = new Thickness(0, 3, 0, 3) };
        reset.Click += (_, _) => { m.ResetWeapons = reset.IsChecked == true; Changed(); };
        playerPanel.Children.Add(reset);
        IReadOnlyList<string> weaponNames = [];
        try { weaponNames = level.MissionChoices("sf_pf_give_player_weapon", 0, "weapon"); } catch (Exception) { }
        var weapons = new TextBox { Text = string.Join(", ", m.Weapons) };
        weapons.LostFocus += (_, _) =>
        {
            var given = weapons.Text.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).ToList();
            if (!given.SequenceEqual(m.Weapons)) { m.Weapons = given; Changed(); }
            weapons.Text = string.Join(", ", m.Weapons);
        };
        playerPanel.Children.Add(Labelled("Weapons given", weapons));
        var weaponPick = new ComboBox { ItemsSource = weaponNames };
        playerPanel.Children.Add(Buttons(MakeButton("Add the weapon picked here:", (_, _) =>
        {
            if (weaponPick.SelectedItem is not string w || m.Weapons.Contains(w, StringComparer.OrdinalIgnoreCase)) return;
            m.Weapons.Add(w); weapons.Text = string.Join(", ", m.Weapons); Changed();
        })));
        playerPanel.Children.Add(weaponPick);
        playerPanel.Children.Add(Note("weapons.xtbl names, comma-separated; the first is the one in hand. (The game's scripts give magnet_gun, standard_bullet_pistol, ...)"));
        playerPanel.Children.Add(Labelled("Upgrade tier (0: leave)", NumberBox(m.UpgradeTier, t => { if (t is < 0 or > 5) return false; m.UpgradeTier = (int)t; return true; })));
        playerPanel.Children.Add(Labelled("Salvage reward", NumberBox(m.RewardSalvage, t => { if (t < 0) return false; m.RewardSalvage = (int)t; return true; })));
        var startsIn = new CheckBox { Content = "Starts in a vehicle or exo", IsChecked = m.StartVehicle != null, Margin = new Thickness(0, 3, 0, 3) };
        var ridePart = new StackPanel();
        void ShowRide()
        {
            ridePart.Children.Clear();
            if (m.StartVehicle is not { } v) return;
            VehicleEditor(ridePart, v, UpdateMarkers);
            var locked = new CheckBox { Content = "Kept in it until the mission is over", IsChecked = m.LockInVehicle, Margin = new Thickness(0, 3, 0, 3) };
            locked.Click += (_, _) => { m.LockInVehicle = locked.IsChecked == true; Changed(); };
            ridePart.Children.Add(locked);
            ridePart.Children.Add(Note("Spawned at the start, and the player put into it (as the campaign's exo and walker missions). Not a turret."));
        }
        startsIn.Click += (_, _) =>
        {
            m.StartVehicle = startsIn.IsChecked == true
                ? new VehiclePlacement { Kind = VehicleKind.Exo, Type = VehiclePlacement.DefaultType(VehicleKind.Exo), At = m.StartPosition, Facing = m.StartFacing }
                : null;
            Changed(); ShowRide(); UpdateMarkers();
        };
        playerPanel.Children.Add(startsIn);
        playerPanel.Children.Add(ridePart);
        ShowRide();

        // Objectives: their list on the left, the picked one's parts on the right
        var objectives = new ListBox { MinHeight = 240, MaxHeight = 460 };
        for (int i = 0; i < m.Objectives.Count; i++) objectives.Items.Add(new ObjectiveRow(i, m.Objectives[i]));
        var objectivePart = new StackPanel { Margin = new Thickness(12, 0, 0, 0) };
        objectives.SelectionChanged += (_, _) =>
        {
            objective = objectives.SelectedItem is ObjectiveRow r ? r.Objective : null;
            ShowObjective(objectivePart, () => objectives.Items.Refresh());
            UpdateMarkers();
        };
        var add = MakeButton("+ Add objective ▾", (_, _) => { });
        var addMenu = new ContextMenu();
        void Group(string title, params (string Name, ObjectiveKind Kind)[] kinds)
        {
            if (addMenu.Items.Count > 0) addMenu.Items.Add(new Separator());
            addMenu.Items.Add(new MenuItem { Header = title, IsEnabled = false, FontWeight = FontWeights.SemiBold });
            foreach (var (name, kind) in kinds)
            {
                var item = new MenuItem { Header = "    " + name };
                item.Click += (_, _) => { if ((int)kind == -1) AddObjective(objectives, ObjectiveKind.KillSquads, waves: true); else AddObjective(objectives, kind); };
                addMenu.Items.Add(item);
            }
        }
        Group("Fight", ("Kill squads", ObjectiveKind.KillSquads), ("Fight waves", (ObjectiveKind)(-1)), ("Monster closet", ObjectiveKind.MonsterCloset),
              ("Hold out", ObjectiveKind.Survive), ("Destroy vehicles", ObjectiveKind.DestroyVehicles));
        Group("Go somewhere", ("Reach an area", ObjectiveKind.ReachArea), ("Escort allies", ObjectiveKind.Escort),
              ("Get in a vehicle", ObjectiveKind.EnterVehicle));
        Group("Defend", ("Protect allies", ObjectiveKind.Protect), ("Defend a target", ObjectiveKind.Defend));
        Group("Do something", ("Destroy a target", ObjectiveKind.DestroyTarget), ("Use something", ObjectiveKind.UseConsole),
              ("Collect salvage", ObjectiveKind.CollectSalvage), ("Kill a number", ObjectiveKind.KillCount));
        add.ContextMenu = addMenu;
        add.Click += (_, _) => { addMenu.PlacementTarget = add; addMenu.Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom; addMenu.IsOpen = true; };
        var listSide = new StackPanel { Width = 250 };
        listSide.Children.Add(new TextBlock { Text = "In order (each after the last)", Opacity = 0.75, Margin = new Thickness(0, 0, 0, 4) });
        listSide.Children.Add(objectives);
        listSide.Children.Add(Buttons(add));
        listSide.Children.Add(Buttons(
            MakeButton("Up", (_, _) => MoveObjective(objectives, -1)),
            MakeButton("Down", (_, _) => MoveObjective(objectives, 1)),
            MakeButton("Copy", (_, _) =>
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
        var objectivesPanel = new DockPanel { LastChildFill = true };
        DockPanel.SetDock(listSide, Dock.Left);
        objectivesPanel.Children.Add(listSide);
        objectivesPanel.Children.Add(objectivePart);

        var gamePanel = new StackPanel();
        GameSettingsEditor(gamePanel, m);
        ScreensEditor(missionPanel, m);
        Sectioned(missionPanel);
        Sectioned(playerPanel);
        Sectioned(gamePanel);
        var tabs = new TabControl { Background = Brushes.Transparent };
        TabItem Tab(string title, UIElement content) =>
            new() { Header = title, Content = new ScrollViewer { Content = content, VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Padding = new Thickness(6) } };
        tabs.Items.Add(Tab("Mission", missionPanel));
        tabs.Items.Add(Tab("Player", playerPanel));
        tabs.Items.Add(Tab("Objectives", objectivesPanel));
        tabs.Items.Add(Tab("Game settings", gamePanel));
        tabs.SelectedIndex = Math.Clamp(missionTab, 0, 3);
        tabs.SelectionChanged += (_, e) => { if (e.Source == tabs) missionTab = tabs.SelectedIndex; };
        tabs.Margin = new Thickness(12, 0, 0, 0);
        detailsHost.Content = tabs;

        if (objective != null && m.Objectives.Contains(objective))
            foreach (ObjectiveRow r in objectives.Items) if (r.Objective == objective) objectives.SelectedItem = r;
        if (objectives.SelectedItem == null && objectives.Items.Count > 0) objectives.SelectedIndex = 0;
        if (objectives.Items.Count == 0) ShowObjective(objectivePart, () => objectives.Items.Refresh());
        UpdateMarkers();
    }

    (uint Handle, uint Number, string Label, Vector3 Position, string Class)? Picked()
    {
        if (level.MissionPickedObject() is { } p) return p;
        MessageBox.Show(Host, "Pick an object of this level in the view or the outliner first.", "Missions");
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

    void AddObjective(ListBox objectives, ObjectiveKind kind, bool waves = false)
    {
        if (mission == null) return;
        var o = new MissionObjective { Kind = kind };
        Vector3 aim = level.MissionAimPoint();
        if (waves)
        {
            // A start like the campaign's smaller fights: 3 waves of 6 points, each when 2 or less are left; spawned from 3 places.
            for (int w = 0; w < 3; w++) o.Waves.Add(new SpawnWave());
            for (int k = 0; k < 3; k++)
                o.Squads.Add(new SquadPlacement { Squad = DefaultSquad(kind), At = Grounded(aim + new Vector3(4 * (k - 1), 0, 0)), Orders = SquadOrders.Rush });
        }
        switch (kind)
        {
            case ObjectiveKind.ReachArea:
            case ObjectiveKind.MonsterCloset:
            case ObjectiveKind.Escort:
                o.AreaPosition = aim;
                break;
            case ObjectiveKind.UseConsole:
                o.AreaPosition = level.MissionPickedObject()?.Position ?? aim;
                o.Radius = 2.5f;
                break;
            case ObjectiveKind.Protect:
            case ObjectiveKind.Defend:
                o.Seconds = 90;
                goto case ObjectiveKind.DestroyTarget;
            case ObjectiveKind.EnterVehicle:
                o.Vehicles.Add(new VehiclePlacement { Kind = VehicleKind.Exo, Type = VehiclePlacement.DefaultType(VehicleKind.Exo), At = aim + new Vector3(0, 0.5f, 0) });
                break;
            case ObjectiveKind.DestroyVehicles:
                o.Vehicles.Add(new VehiclePlacement { Kind = VehicleKind.Vehicle, Type = VehiclePlacement.DefaultType(VehicleKind.Vehicle), At = aim + new Vector3(0, 0.5f, 0) });
                break;
            case ObjectiveKind.DestroyTarget:
                if (kind is ObjectiveKind.Protect) break;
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
        ObjectiveKind.Protect => "Protect allies",
        ObjectiveKind.Escort => "Escort allies",
        ObjectiveKind.Defend => "Defend a target",
        ObjectiveKind.UseConsole => "Use something",
        ObjectiveKind.EnterVehicle => "Get in a vehicle",
        ObjectiveKind.DestroyVehicles => "Destroy vehicles",
        ObjectiveKind.CollectSalvage => "Collect salvage",
        ObjectiveKind.KillCount => "Kill a number",
        _ => kind.ToString(),
    };

    void ShowObjective(StackPanel part, Action refreshList)
    {
        ShowObjectiveParts(part, refreshList);
        Sectioned(part);
    }

    void ShowObjectiveParts(StackPanel part, Action refreshList)
    {
        part.Children.Clear();
        if (objective == null)
        {
            part.Children.Add(Note("Add objectives: the player does them one after another, and the mission is complete after the last."));
            return;
        }
        MissionObjective o = objective;
        int number = mission?.Objectives.IndexOf(o) ?? -1;
        part.Children.Add(Heading($"Objective {number + 1}: {KindName(o.Kind)}", "Objective"));
        var text = new TextBox { Text = o.Text };
        text.LostFocus += (_, _) => { if (text.Text != o.Text) { o.Text = text.Text; Changed(); refreshList(); } };
        part.Children.Add(Labelled("HUD line", text));
        part.Children.Add(Note($"What the objective says on the HUD (empty: \"{o.DefaultText}\")."));

        switch (o.Kind)
        {
            case ObjectiveKind.KillSquads:
                SquadsEditor(part, o, refreshList);
                part.Children.Add(Note(o.Waves.Count > 0
                    ? "The squads above are where the waves spawn from (each spawned again and again). Done once the last wave has come and every squad is killed. " +
                      "The mission's spawn resource gets the people each squad needs (16 at most)."
                    : "The squads spawn together when the objective starts, are marked, and carry out their orders (by default they attack the player). " +
                      "It is done once all are killed. For waves, turn on Waves below. The mission's spawn resource gets the people each squad needs (16 at most)."));
                WavesEditor(part, o, refreshList);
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
                                       "The squads (none is fine) spawn when it starts, are marked, and carry out their orders meanwhile (or come in waves, below)."));
                WavesEditor(part, o, refreshList);
                break;
            case ObjectiveKind.ReachArea:
                AreaEditor(part, o, refreshList);
                part.Children.Add(Note("A waypoint marks the middle, with the GPS route to it. Done once the player is inside the sphere."));
                break;
            case ObjectiveKind.DestroyTarget:
                TargetEditor(part, o, refreshList);
                part.Children.Add(Note("A building or structure of this level (a destructible one: an rfg_mover). It is marked; done once it is destroyed (90% or more)."));
                break;
            case ObjectiveKind.Protect:
                part.Children.Add(Labelled("Seconds", NumberBox(o.Seconds, t => { if (t < 5) return false; o.Seconds = t; return true; }, refreshList)));
                part.Children.Add(Heading("Allies"));
                SquadsEditor(part, o.Allies, o.Kind, refreshList, "Ally squad");
                part.Children.Add(Note("Friendly squads (Red Faction, civilians...) spawn when it starts, marked to defend. A countdown runs on the HUD; " +
                                       "done when it runs out. If an ally squad is killed, the mission is failed (AN ALLY WAS KILLED)."));
                break;
            case ObjectiveKind.Escort:
                AreaEditor(part, o, refreshList);
                part.Children.Add(Heading("Allies"));
                SquadsEditor(part, o.Allies, o.Kind, refreshList, "Ally squad");
                part.Children.Add(Note("Friendly squads spawn when it starts and make for the area, fighting on the way (Move Attack). Done once every " +
                                       "ally squad is inside the sphere; failed if one is killed."));
                break;
            case ObjectiveKind.Defend:
                TargetEditor(part, o, refreshList);
                part.Children.Add(Labelled("Seconds", NumberBox(o.Seconds, t => { if (t < 5) return false; o.Seconds = t; return true; }, refreshList)));
                part.Children.Add(Note("A building or structure of this level to keep standing while the attacking squads come (below). A countdown runs " +
                                       "on the HUD; done when it runs out, failed if the target is destroyed (THE TARGET WAS DESTROYED)."));
                break;
            case ObjectiveKind.UseConsole:
            {
                AreaEditor(part, o, refreshList);
                var prompt = new TextBox { Text = o.Prompt };
                prompt.LostFocus += (_, _) => { if (prompt.Text != o.Prompt) { o.Prompt = prompt.Text; Changed(); refreshList(); } };
                part.Children.Add(Labelled("\"Press\" line", prompt));
                part.Children.Add(Note("A console, a switch, a door: the place is marked with the GPS route to it. In the sphere the game's \"press\" line " +
                                       "shows; pressing it there does it. (Put the place on the thing with At the picked object; keep the radius small.)"));
                break;
            }
            case ObjectiveKind.EnterVehicle:
                part.Children.Add(Note("The objective's first vehicle (below) is spawned when it starts and marked; done once the player is in it. " +
                                       "A vehicle (walkers, flyers, LAVs) or an exo."));
                break;
            case ObjectiveKind.DestroyVehicles:
            {
                var boss = new TextBox { Text = o.BossName };
                boss.LostFocus += (_, _) => { if (boss.Text != o.BossName) { o.BossName = boss.Text; Changed(); } };
                part.Children.Add(Labelled("Boss bar name", boss));
                part.Children.Add(Note("The vehicles below spawn when it starts (turrets are there from the mission's start) and are marked; done once all " +
                                       "are destroyed. With a boss bar name, the first vehicle's health shows on the game's boss health bar (a vehicle, not an exo)."));
                break;
            }
        }

        ObjectiveExtras(part, o, refreshList);

        if (o.TakesAttackers)
        {
            part.Children.Add(Heading("Attacking squads"));
            SquadsEditor(part, o.Squads, o.Kind, refreshList, "Squad");
            part.Children.Add(Note("Enemies that spawn when it starts and attack the player (none is fine). They aren't counted: the objective is about something else."));
        }
        VehiclesEditor(part, o, refreshList);

        if (!o.Timed)
        {
            part.Children.Add(Labelled("Time limit (s)", NumberBox(o.TimeLimit, t => { if (t is > 0 and < 5) return false; o.TimeLimit = Math.Max(0, t); return true; }, refreshList)));
            part.Children.Add(Note("0: none. Otherwise a countdown on the HUD from the objective's start, and the mission is failed when it runs out."));
        }
        FlowEditor(part, o, refreshList);
        EventsEditor(part, o, refreshList);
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
                    ShapeEditor(startPart, o.StartShape, () => o.StartRadius, r => o.StartRadius = r, 1, () => { refreshList(); UpdateMarkers(); });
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

        // A checkpoint area: saved when the player walks into it while the objective runs
        var areaCheckpoint = new CheckBox { Content = "Checkpoint area (saved on walking in)", IsChecked = o.CheckpointArea, Margin = new Thickness(0, 6, 0, 3) };
        var areaCheckpointPart = new StackPanel { IsEnabled = o.CheckpointArea };
        areaCheckpoint.Click += (_, _) =>
        {
            o.CheckpointArea = areaCheckpoint.IsChecked == true;
            if (o.CheckpointArea && o.CheckpointAreaPosition == Vector3.Zero) o.CheckpointAreaPosition = level.MissionAimPoint();
            areaCheckpointPart.IsEnabled = o.CheckpointArea;
            Changed(); refreshList();
        };
        part.Children.Add(areaCheckpoint);
        var areaWhere = new TextBlock { Text = Where(o.CheckpointAreaPosition), VerticalAlignment = VerticalAlignment.Center };
        areaCheckpointPart.Children.Add(Labelled("Area's middle", areaWhere));
        ShapeEditor(areaCheckpointPart, o.CheckpointAreaShape, () => o.CheckpointAreaRadius, r => o.CheckpointAreaRadius = r, 1, () => { refreshList(); UpdateMarkers(); });
        areaCheckpointPart.Children.Add(Labelled("Facing (degrees)", NumberBox(o.CheckpointAreaFacing, f => { o.CheckpointAreaFacing = f; return true; })));
        areaCheckpointPart.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { o.CheckpointAreaPosition = level.MissionAimPoint(); areaWhere.Text = Where(o.CheckpointAreaPosition); Changed(); }),
            MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { o.CheckpointAreaPosition = p.Position; areaWhere.Text = Where(o.CheckpointAreaPosition); Changed(); } })));
        areaCheckpointPart.Children.Add(Note("While this objective runs, walking into the area saves a checkpoint (CHECKPOINT REACHED shows). Dying after it, " +
                                             "or LOAD CHECKPOINT in the pause menu, starts this objective again with the player in the area's middle."));
        part.Children.Add(areaCheckpointPart);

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
    void SquadsEditor(StackPanel part, MissionObjective o, Action refreshList) => SquadsEditor(part, o.Squads, o.Kind, refreshList);

    void SquadsEditor(StackPanel part, List<SquadPlacement> list, ObjectiveKind kind, Action refreshList, string label = "Squad")
    {
        var squads = new ListBox { MinHeight = 80, MaxHeight = 160 };
        void FillSquads()
        {
            SquadPlacement? keep = (squads.SelectedItem as SquadRow)?.Squad ?? orderSquad;
            squads.Items.Clear();
            foreach (SquadPlacement s in list) squads.Items.Add(new SquadRow(s));
            foreach (SquadRow row in squads.Items) if (row.Squad == keep) squads.SelectedItem = row;
            UpdateMarkers();
        }
        FillSquads();
        var type = new ComboBox { IsEditable = true, ItemsSource = squadNames, Text = list.LastOrDefault()?.Squad ?? DefaultSquad(kind) };
        part.Children.Add(Labelled(label, type));
        part.Children.Add(Buttons(
            MakeButton("Add one where the view points", (_, _) =>
            {
                if (list.Count >= MissionObjective.MaxSquads)
                {
                    MessageBox.Show(Host, $"At most {MissionObjective.MaxSquads} squads at once: add another objective or event for the next wave.", "Missions");
                    return;
                }
                if (type.Text.Trim().Length == 0) return;
                list.Add(new SquadPlacement { Squad = type.Text.Trim(), At = Grounded(level.MissionAimPoint()) });
                Changed(); FillSquads(); refreshList(); RefreshMissionRow();
            }),
            MakeButton("Make the picked one this squad", (_, _) =>
            {
                if (squads.SelectedItem is SquadRow r && type.Text.Trim().Length > 0) { r.Squad.Squad = type.Text.Trim(); Changed(); FillSquads(); }
            })));
        part.Children.Add(Buttons(
            MakeButton("Move it where the view points", (_, _) =>
            {
                if (squads.SelectedItem is SquadRow r) { r.Squad.At = Grounded(level.MissionAimPoint()); Changed(); FillSquads(); }
            }),
            MakeButton("Remove it", (_, _) =>
            {
                if (squads.SelectedItem is SquadRow r) { list.Remove(r.Squad); Changed(); FillSquads(); refreshList(); RefreshMissionRow(); }
            }),
            MakeButton("Put them all on the nav mesh", (_, _) =>
            {
                int moved = 0;
                foreach (SquadPlacement q in list.Where(q => q.Riding == null))
                {
                    Vector3 to = Grounded(q.At);
                    if (Vector3.Distance(to, q.At) > 0.05f) { q.At = to; moved++; }
                }
                if (moved > 0) { Changed(); FillSquads(); }
                level.MissionLog($"Missions: {moved} squad{(moved == 1 ? "" : "s")} put on the nav mesh" +
                                 (list.Any(q => q.Riding == null && NavWarning(q.At).Length > 0) ? "; some are too far from it to move (more than 12 m): place them again." : "."));
            })));
        part.Children.Add(squads);

        // What the picked squad comes in (the squad node's own vehicle or exo, as the campaign's)
        var ride = new ComboBox { Items = { "On foot", "In a vehicle", "In an exo" }, SelectedIndex = 0, IsEnabled = false };
        var rideType = new ComboBox { IsEditable = true, IsEnabled = false };
        bool filling = false;
        void ShowRide()
        {
            filling = true;
            SquadPlacement? q = (squads.SelectedItem as SquadRow)?.Squad;
            ride.IsEnabled = q != null;
            ride.SelectedIndex = q?.Riding switch { VehicleKind.Vehicle => 1, VehicleKind.Exo => 2, _ => 0 };
            rideType.IsEnabled = q?.Riding != null;
            rideType.ItemsSource = q?.Riding == VehicleKind.Exo ? VehicleChoices(VehicleKind.Exo) : VehicleChoices(VehicleKind.Vehicle);
            rideType.Text = q?.RideType ?? "";
            filling = false;
        }
        var ordersPart = new StackPanel();
        bool ally = label.StartsWith("Ally", StringComparison.Ordinal);
        squads.SelectionChanged += (_, _) =>
        {
            ShowRide();
            ordersPart.Children.Clear();
            if ((squads.SelectedItem as SquadRow)?.Squad is not { } q) return;
            orderSquad = q;
            if (kind != ObjectiveKind.MonsterCloset) OrdersEditor(ordersPart, q, ally, () => { squads.Items.Refresh(); refreshList(); });
            UpdateMarkers();
        };
        ride.SelectionChanged += (_, _) =>
        {
            if (filling || (squads.SelectedItem as SquadRow)?.Squad is not { } q) return;
            q.Riding = ride.SelectedIndex switch { 1 => VehicleKind.Vehicle, 2 => VehicleKind.Exo, _ => null };
            if (q.Riding != null && q.RideType.Length == 0) q.RideType = VehiclePlacement.DefaultType(q.Riding.Value);
            if (q.Riding == null) q.RideType = "";
            Changed(); ShowRide();
        };
        rideType.LostFocus += (_, _) =>
        {
            if (filling || (squads.SelectedItem as SquadRow)?.Squad is not { } q || q.Riding == null) return;
            if (rideType.Text.Trim() != q.RideType) { q.RideType = rideType.Text.Trim(); Changed(); }
        };
        part.Children.Add(Labelled("Picked squad comes", ride));
        part.Children.Add(Labelled("Its vehicle / exo", rideType));
        part.Children.Add(ordersPart);
        if (squads.SelectedItem is SquadRow first)
        {
            ShowRide();
            if (kind != ObjectiveKind.MonsterCloset) OrdersEditor(ordersPart, first.Squad, ally, () => { squads.Items.Refresh(); refreshList(); });
        }
    }

    /// <summary>Names for a vehicle's spawn group, an exo's type or a turret's type, from the zone schema (and its tables).</summary>
    IReadOnlyList<string> VehicleChoices(VehicleKind kind)
    {
        try
        {
            return kind switch
            {
                VehicleKind.Exo => level.MissionPropertyChoices("object_exo_spawn_node", "exo_type"),
                VehicleKind.Turret => level.MissionPropertyChoices("object_turret_spawn_node", "turret_type"),
                _ => level.MissionPropertyChoices("object_vehicle_spawn_node", "spawn_set"),
            };
        }
        catch (Exception) { return []; }
    }

    sealed record VehicleRow(VehiclePlacement Vehicle)
    {
        public override string ToString() => $"{Vehicle.Summary} at {Where(Vehicle.At)}";
    }

    /// <summary>A vehicle's, exo's or turret's type, place, facing and whether it can be destroyed.</summary>
    void VehicleEditor(Panel into, VehiclePlacement v, Action changed)
    {
        var kind = new ComboBox { Items = { "Vehicle", "Exo", "Turret" }, SelectedIndex = (int)v.Kind };
        var type = new ComboBox { IsEditable = true, ItemsSource = VehicleChoices(v.Kind), Text = v.Type };
        kind.SelectionChanged += (_, _) =>
        {
            var k = (VehicleKind)Math.Max(0, kind.SelectedIndex);
            if (k == v.Kind) return;
            v.Kind = k; v.Type = VehiclePlacement.DefaultType(k);
            type.ItemsSource = VehicleChoices(k); type.Text = v.Type;
            Changed(); changed();
        };
        type.LostFocus += (_, _) => { if (type.Text.Trim() != v.Type) { v.Type = type.Text.Trim(); Changed(); changed(); } };
        type.SelectionChanged += (_, _) => { if (type.SelectedItem is string chosen && chosen != v.Type) { v.Type = chosen; Changed(); changed(); } };
        into.Children.Add(Labelled("Kind", kind));
        into.Children.Add(Labelled("Type", type));
        var where = new TextBlock { Text = Where(v.At), VerticalAlignment = VerticalAlignment.Center };
        into.Children.Add(Labelled("Where", where));
        into.Children.Add(Labelled("Facing (degrees)", NumberBox(v.Facing, f => { v.Facing = f; return true; })));
        into.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { v.At = level.MissionAimPoint() + new Vector3(0, 0.5f, 0); where.Text = Where(v.At); Changed(); changed(); }),
            MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { v.At = p.Position; where.Text = Where(v.At); Changed(); changed(); } })));
        var invulnerable = new CheckBox { Content = "Can't be destroyed (vehicles and exos)", IsChecked = v.Invulnerable, Margin = new Thickness(0, 3, 0, 3) };
        invulnerable.Click += (_, _) => { v.Invulnerable = invulnerable.IsChecked == true; Changed(); changed(); };
        into.Children.Add(invulnerable);
        var automatic = new CheckBox { Content = "Automatic turret (fires by itself)", IsChecked = v.Automatic, Margin = new Thickness(0, 3, 0, 3) };
        automatic.Click += (_, _) => { v.Automatic = automatic.IsChecked == true; Changed(); changed(); };
        into.Children.Add(automatic);
        VehicleExtras(into, v, changed);
    }

    /// <summary>The objective's vehicles, exos and turrets.</summary>
    void VehiclesEditor(StackPanel part, MissionObjective o, Action refreshList)
    {
        part.Children.Add(Heading("Vehicles, exos and turrets"));
        var vehicles = new ListBox { MinHeight = 50, MaxHeight = 120 };
        var picked = new StackPanel();
        void Fill()
        {
            object? keep = (vehicles.SelectedItem as VehicleRow)?.Vehicle;
            vehicles.Items.Clear();
            foreach (VehiclePlacement v in o.Vehicles) vehicles.Items.Add(new VehicleRow(v));
            foreach (VehicleRow r in vehicles.Items) if (r.Vehicle == keep) vehicles.SelectedItem = r;
            UpdateMarkers();
        }
        vehicles.SelectionChanged += (_, _) =>
        {
            picked.Children.Clear();
            if (vehicles.SelectedItem is VehicleRow r) VehicleEditor(picked, r.Vehicle, () => { vehicles.Items.Refresh(); refreshList(); UpdateMarkers(); });
        };
        Fill();
        part.Children.Add(vehicles);
        part.Children.Add(Buttons(
            MakeButton("+ Vehicle where the view points", (_, _) =>
            {
                if (o.Vehicles.Count >= MissionObjective.MaxVehicles) { MessageBox.Show(Host, $"At most {MissionObjective.MaxVehicles} vehicles in one objective.", "Missions"); return; }
                var v = new VehiclePlacement { Kind = VehicleKind.Vehicle, Type = VehiclePlacement.DefaultType(VehicleKind.Vehicle), At = level.MissionAimPoint() + new Vector3(0, 0.5f, 0) };
                o.Vehicles.Add(v); Changed(); Fill(); refreshList();
                foreach (VehicleRow r in vehicles.Items) if (r.Vehicle == v) vehicles.SelectedItem = r;
            }),
            MakeButton("Up", (_, _) =>
            {
                if (vehicles.SelectedItem is not VehicleRow r) return;
                int at = o.Vehicles.IndexOf(r.Vehicle);
                if (at <= 0) return;
                (o.Vehicles[at - 1], o.Vehicles[at]) = (o.Vehicles[at], o.Vehicles[at - 1]);
                Changed(); Fill(); refreshList();
            }),
            MakeButton("Remove", (_, _) =>
            {
                if (vehicles.SelectedItem is VehicleRow r) { o.Vehicles.Remove(r.Vehicle); picked.Children.Clear(); Changed(); Fill(); refreshList(); }
            })));
        part.Children.Add(picked);
        part.Children.Add(Note("Spawned when the objective starts (turrets: there from the mission's start). Enemy vehicles get their crews from a squad " +
                               "that comes in one (pick a squad above and choose what it comes in). The mission's spawn resource gets the vehicles and exos."));
    }

    void AreaEditor(StackPanel part, MissionObjective o, Action refreshList)
    {
        var where = new TextBlock { Text = Where(o.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
        part.Children.Add(Labelled("Middle", where));
        ShapeEditor(part, o.AreaShape, () => o.Radius, r => o.Radius = r, 1, () => { refreshList(); UpdateMarkers(); });
        part.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { o.AreaPosition = level.MissionAimPoint(); where.Text = Where(o.AreaPosition); Changed(); UpdateMarkers(); }),
            MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { o.AreaPosition = p.Position; where.Text = Where(o.AreaPosition); Changed(); UpdateMarkers(); } })));
    }

    void TargetEditor(StackPanel part, MissionObjective o, Action refreshList)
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
            Changed(); refreshList(); RefreshMissionRow(); UpdateMarkers();
        })));
    }

    string DefaultSquad(ObjectiveKind kind)
    {
        string wanted = kind == ObjectiveKind.MonsterCloset ? "Grunt_Ball" : "Cul_Assault_Rifle";
        return squadNames.FirstOrDefault(s => s.Equals(wanted, StringComparison.OrdinalIgnoreCase)) ?? squadNames.FirstOrDefault() ?? wanted;
    }

    // ---- Scripted events -------------------------------------------------------------------------------

    MissionEvent? pickedEvent;

    sealed record EventRow(int Index, MissionEvent Event)
    {
        public override string ToString() => $"{Index + 1}. {Event.Summary}";
    }

    sealed record ActionRow(EventAction Action)
    {
        public override string ToString() => Action.Summary;
    }

    static string ActionKindName(EventActionKind kind) => kind switch
    {
        EventActionKind.Explosion => "Explosion",
        EventActionKind.Effect => "Effect",
        EventActionKind.Sound => "Sound",
        EventActionKind.CameraShake => "Camera shake",
        EventActionKind.Reinforcements => "Reinforcements",
        EventActionKind.Message => "Message",
        EventActionKind.GiveWeapon => "Give a weapon",
        EventActionKind.Teleport => "Move the player",
        EventActionKind.RemoveObjects => "Remove objects",
        EventActionKind.Music => "Music",
        EventActionKind.Radio => "Radio line",
        EventActionKind.Conversation => "Conversation",
        _ => MoreActionName(kind) ?? kind.ToString(),
    };

    /// <summary>The function and parameter an action's name goes to, for the names to choose from.</summary>
    static (string Function, int Parameter, string Name)? NameSource(EventAction a) => a.Kind switch
    {
        EventActionKind.Explosion => ("sf_pf_create_explosion", 1, "Explosion Name"),
        EventActionKind.Effect => ("sf_ef_play_effect", 0, "Effect Name"),
        EventActionKind.Sound => a.Everywhere ? ("sf_audio_play_2D", 0, "Sound Name") : ("sf_audio_play_3D_emitted", 0, "Sound Name"),
        EventActionKind.CameraShake => ("sf_cf_shake_camera", 0, "Shake Style"),
        EventActionKind.GiveWeapon => ("sf_pf_give_player_weapon", 0, "Weapon Name"),
        EventActionKind.Music => ("sf_audio_activate_music_trigger", 0, "Trigger Name"),
        _ => null,
    };

    /// <summary>An objective's scripted events: their list, and the picked one's when and actions.</summary>
    void EventsEditor(StackPanel part, MissionObjective o, Action refreshList)
    {
        part.Children.Add(Heading("Scripted events"));
        part.Children.Add(Note("Things that happen during this objective: when it starts, a while after, when the player reaches an area, or when it is done. " +
                               "Each happens once; an area or a wait is called off if the objective is done first."));
        var events = new ListBox { MinHeight = 50, MaxHeight = 130 };
        var eventPart = new StackPanel();
        void FillEvents()
        {
            MissionEvent? keep = pickedEvent;
            events.Items.Clear();
            for (int i = 0; i < o.Events.Count; i++) events.Items.Add(new EventRow(i, o.Events[i]));
            foreach (EventRow r in events.Items) if (r.Event == keep) events.SelectedItem = r;
            if (events.SelectedItem == null) { pickedEvent = null; ShowEvent(eventPart, o, () => events.Items.Refresh()); }
            UpdateMarkers();
        }
        events.SelectionChanged += (_, _) =>
        {
            pickedEvent = events.SelectedItem is EventRow r ? r.Event : null;
            ShowEvent(eventPart, o, () => events.Items.Refresh());
            UpdateMarkers();
        };
        part.Children.Add(events);
        part.Children.Add(Buttons(
            MakeButton("+ Event", (_, _) =>
            {
                var ev = new MissionEvent { AreaPosition = level.MissionAimPoint() };
                o.Events.Add(ev);
                pickedEvent = ev;
                Changed(); FillEvents(); refreshList();
            }),
            MakeButton("Duplicate", (_, _) =>
            {
                if (pickedEvent == null) return;
                var copy = System.Text.Json.JsonSerializer.Deserialize<MissionEvent>(System.Text.Json.JsonSerializer.Serialize(pickedEvent))!;
                o.Events.Insert(o.Events.IndexOf(pickedEvent) + 1, copy);
                pickedEvent = copy;
                Changed(); FillEvents();
            }),
            MakeButton("Remove event", (_, _) =>
            {
                if (pickedEvent == null) return;
                o.Events.Remove(pickedEvent);
                pickedEvent = null;
                Changed(); FillEvents(); refreshList();
            })));
        part.Children.Add(eventPart);
        FillEvents();
        if (events.SelectedItem == null && events.Items.Count > 0) events.SelectedIndex = 0;
    }

    void ShowEvent(StackPanel part, MissionObjective o, Action refreshEvents)
    {
        part.Children.Clear();
        if (pickedEvent is not { } ev) return;

        // When
        var when = new ComboBox { Width = 300, HorizontalAlignment = HorizontalAlignment.Left };
        foreach (string w in WhenNames) when.Items.Add(w);
        when.SelectedIndex = (int)ev.When;
        part.Children.Add(Labelled("When", when));
        var whenPart = new StackPanel();
        part.Children.Add(whenPart);
        void ShowWhen()
        {
            whenPart.Children.Clear();
            if (ev.When == EventWhen.AfterSeconds)
                whenPart.Children.Add(Labelled("Seconds after", NumberBox(ev.Seconds, t => { if (t < 0.1f) return false; ev.Seconds = t; return true; }, refreshEvents)));
            else if (ev.HasArea)
            {
                var where = new TextBlock { Text = Where(ev.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
                whenPart.Children.Add(Labelled("Area's middle", where));
                ShapeEditor(whenPart, ev.Shape, () => ev.Radius, r => ev.Radius = r, 1, () => { refreshEvents(); UpdateMarkers(); });
                whenPart.Children.Add(Buttons(
                    MakeButton("Where the view points", (_, _) => { ev.AreaPosition = level.MissionAimPoint(); where.Text = Where(ev.AreaPosition); Changed(); }),
                    MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { ev.AreaPosition = p.Position; where.Text = Where(ev.AreaPosition); Changed(); } })));
                whenPart.Children.Add(Note(ev.When switch
                {
                    EventWhen.PlayerLeavesArea => "Happens the moment the player steps out of the area (they have to have been in it).",
                    EventWhen.EnemyEntersArea => "Happens when any enemy (any non-player, unfriendly person) gets into the area: a breach, a gate overrun.",
                    EventWhen.AllyReachesArea => "Happens when one of this objective's ally squads (Protect, Escort) is in the area.",
                    _ => "Happens when the player gets into the area.",
                }));
            }
            else WhenExtras(whenPart, ev, refreshEvents);
        }
        when.SelectionChanged += (_, _) =>
        {
            var chosen = (EventWhen)Math.Max(0, when.SelectedIndex);
            if (chosen == ev.When) return;
            ev.When = chosen;
            if (ev.HasPlace && ev.AreaPosition == Vector3.Zero) ev.AreaPosition = level.MissionAimPoint();
            Changed(); refreshEvents(); ShowWhen(); UpdateMarkers();
        };
        ShowWhen();

        // What happens
        var actions = new ListBox { MinHeight = 50, MaxHeight = 130 };
        var actionPart = new StackPanel();
        EventAction? pickedAction = null;
        void FillActions()
        {
            EventAction? keep = pickedAction;
            actions.Items.Clear();
            foreach (EventAction a in ev.Actions) actions.Items.Add(new ActionRow(a));
            foreach (ActionRow r in actions.Items) if (r.Action == keep) actions.SelectedItem = r;
            if (actions.SelectedItem == null && actions.Items.Count > 0) actions.SelectedIndex = actions.Items.Count - 1;
            if (actions.Items.Count == 0) actionPart.Children.Clear();
            UpdateMarkers();
        }
        actions.SelectionChanged += (_, _) =>
        {
            pickedAction = actions.SelectedItem is ActionRow r ? r.Action : null;
            ShowAction(actionPart, pickedAction, () => { actions.Items.Refresh(); refreshEvents(); });
        };
        var kind = new ComboBox { Width = 160 };
        foreach (EventActionKind k in Enum.GetValues<EventActionKind>()) kind.Items.Add(ActionKindName(k));
        kind.SelectedIndex = 0;
        part.Children.Add(Labelled("What happens", actions));
        var addRow = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 3, 0, 3) };
        addRow.Children.Add(kind);
        kind.Margin = new Thickness(0, 0, 6, 0);
        addRow.Children.Add(MakeButton("Add", (_, _) =>
        {
            var a = new EventAction { Kind = (EventActionKind)Math.Max(0, kind.SelectedIndex), AtPosition = level.MissionAimPoint() };
            if (a.Kind == EventActionKind.CameraShake) a.Name = "jump_land";
            NewActionDefaults(a);
            ev.Actions.Add(a);
            pickedAction = a;
            Changed(); FillActions(); refreshEvents();
        }));
        addRow.Children.Add(MakeButton("Remove it", (_, _) =>
        {
            if (pickedAction == null) return;
            ev.Actions.Remove(pickedAction);
            pickedAction = null;
            Changed(); FillActions(); refreshEvents();
        }));
        part.Children.Add(addRow);
        part.Children.Add(actionPart);
        FillActions();
    }

    void ShowAction(StackPanel part, EventAction? a, Action refresh)
    {
        part.Children.Clear();
        if (a == null) return;
        part.Children.Add(new TextBlock { Text = ActionKindName(a.Kind), FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 6, 0, 2) });

        if (NameSource(a) is { } source)
        {
            IReadOnlyList<string> choices = [];
            try { choices = level.MissionChoices(source.Function, source.Parameter, source.Name); } catch (Exception) { }
            var name = new ComboBox { IsEditable = true, ItemsSource = choices, Text = a.Name };
            name.LostFocus += (_, _) => { if (name.Text.Trim() != a.Name) { a.Name = name.Text.Trim(); Changed(); refresh(); } };
            name.SelectionChanged += (_, _) => { if (name.SelectedItem is string chosen && chosen != a.Name) { a.Name = chosen; Changed(); refresh(); } };
            part.Children.Add(Labelled(a.Kind switch
            {
                EventActionKind.Explosion => "Explosion",
                EventActionKind.Effect => "Effect",
                EventActionKind.Sound => "Sound",
                EventActionKind.CameraShake => "Shake style",
                EventActionKind.GiveWeapon => "Weapon",
                _ => "Music trigger",
            }, name));
        }

        if (a.Kind == EventActionKind.Sound)
        {
            var everywhere = new CheckBox { Content = "Everywhere (2D), not at a place", IsChecked = a.Everywhere, Margin = new Thickness(0, 3, 0, 3) };
            everywhere.Click += (_, _) => { a.Everywhere = everywhere.IsChecked == true; Changed(); refresh(); ShowAction(part, a, refresh); };
            part.Children.Add(everywhere);
        }

        if (a.HasPlace)
        {
            var where = new TextBlock { Text = Where(a.AtPosition), VerticalAlignment = VerticalAlignment.Center };
            part.Children.Add(Labelled(a.Kind == EventActionKind.Teleport ? "Move to" : "Where", where));
            part.Children.Add(Buttons(
                MakeButton("Where the view points", (_, _) =>
                {
                    a.AtPosition = level.MissionAimPoint() + (a.Kind == EventActionKind.Teleport ? new Vector3(0, 0.5f, 0) : Vector3.Zero);
                    where.Text = Where(a.AtPosition); Changed();
                }),
                MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { a.AtPosition = p.Position; where.Text = Where(a.AtPosition); Changed(); } })));
            if (a.Kind == EventActionKind.Teleport)
                part.Children.Add(Labelled("Facing (degrees)", NumberBox(a.Facing, f => { a.Facing = f; return true; })));
        }

        switch (a.Kind)
        {
            case EventActionKind.CameraShake:
                part.Children.Add(Labelled("Intensity (0-1)", NumberBox(a.Intensity, v => { if (v is < 0 or > 1) return false; a.Intensity = v; return true; }, refresh)));
                break;
            case EventActionKind.Reinforcements:
                SquadsEditor(part, a.Squads, ObjectiveKind.KillSquads, refresh);
                part.Children.Add(Note("They spawn where placed and attack the player; the objective doesn't wait for them to die."));
                break;
            case EventActionKind.Message:
            {
                var text = new TextBox { Text = a.Text };
                text.LostFocus += (_, _) => { if (text.Text != a.Text) { a.Text = text.Text; Changed(); refresh(); } };
                part.Children.Add(Labelled("Text", text));
                part.Children.Add(Labelled("Shows (s)", NumberBox(a.Seconds, t => { if (t < 1) return false; a.Seconds = t; return true; })));
                part.Children.Add(Check("A hint (the player can turn hints off in the options)", a.Optional, v => a.Optional = v));
                break;
            }
            case EventActionKind.GiveWeapon:
                part.Children.Add(Note("The weapon is added to the player's (with the HUD's notice)."));
                break;
            case EventActionKind.RemoveObjects:
            {
                var gone = new ListBox { MinHeight = 40, MaxHeight = 110 };
                void FillGone()
                {
                    gone.Items.Clear();
                    foreach (LevelObject g in a.Objects) gone.Items.Add(g);
                    UpdateMarkers();
                }
                FillGone();
                part.Children.Add(gone);
                part.Children.Add(Buttons(
                    MakeButton("Add the picked object", (_, _) =>
                    {
                        if (Picked() is not { } p || a.Objects.Any(g => g.Handle == p.Handle)) return;
                        a.Objects.Add(new LevelObject { Handle = p.Handle, Number = p.Number, Class = p.Class, Label = p.Label, Position = CustomMission.Arr(p.Position) });
                        Changed(); FillGone(); refresh();
                    }),
                    MakeButton("Take it off the list", (_, _) =>
                    {
                        if (gone.SelectedItem is LevelObject g) { a.Objects.Remove(g); Changed(); FillGone(); refresh(); }
                    })));
                part.Children.Add(Note("A barricade, a door or a piece of a building is deleted; a force field is switched off."));
                break;
            }
            case EventActionKind.Music:
                part.Children.Add(Note("A trigger of the game's music system, such as the campaign's scripts use."));
                break;
            case EventActionKind.Radio:
                RadioEditor(part, a, refresh);
                break;
            case EventActionKind.Conversation:
                ConversationEditor(part, a, refresh);
                break;
        }
        ActionExtras(part, a, refresh);
    }

    // ---- Hubs -----------------------------------------------------------------------------------------

    void OnNewHub(object sender, RoutedEventArgs e)
    {
        string name = MissionHub.NameFrom(level.MissionLevelName);
        for (int n = 2; list.Hubs.Any(h => h.Name.Equals(name, StringComparison.OrdinalIgnoreCase)); n++)
            name = MissionHub.NameFrom($"{level.MissionLevelName}_{n}");
        var h = new MissionHub { Name = name, Level = level.MissionLevelName, HandleZone = level.MissionHandleZone };
        h.StartPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0);
        list.Hubs.Add(h);
        Changed();
        FillMissionList(h);
        level.MissionLog($"Missions: hub {h.Name} made on {h.Level}: add mission givers (people who offer this level's missions).");
    }

    sealed record GiverRow(MissionGiver Giver)
    {
        public override string ToString() => $"{Giver.Mission.Replace('_', ' ').ToUpperInvariant()}: {Giver.Squad} at {Where(Giver.AtPosition)}";
    }

    string DefaultGiverSquad() =>
        squadNames.FirstOrDefault(n => System.Text.RegularExpressions.Regex.IsMatch(n, "^(red|rf_|gue|civ|ally|res)", System.Text.RegularExpressions.RegexOptions.IgnoreCase))
        ?? squadNames.FirstOrDefault() ?? "";

    void ShowHub(MissionHub h)
    {
        details.Children.Add(Heading("Hub"));
        details.Children.Add(Note("A level the player walks round between missions: people stand by mission start nodes and offer this level's missions " +
                                  "(talk to them with the game's \"press\" key; Accept or Cancel in the game's popup). A mission taken here comes back " +
                                  "here when it's over. The menu's CUSTOM MISSIONS lists the hub first."));
        var name = new TextBox { Text = h.Name };
        name.LostFocus += (_, _) =>
        {
            string wanted = MissionHub.NameFrom(name.Text);
            if (wanted == MissionHub.Suffix || wanted == h.Name) { name.Text = h.Name; return; }
            if (list.Hubs.Any(o => o != h && o.Name.Equals(wanted, StringComparison.OrdinalIgnoreCase)) || list.Missions.Any(o => o.Name.Equals(wanted, StringComparison.OrdinalIgnoreCase)))
            {
                MessageBox.Show(Host, $"Another hub or mission is named {wanted}.", "Missions");
                name.Text = h.Name;
                return;
            }
            h.Name = wanted; name.Text = wanted; Changed(); RefreshMissionRow();
        };
        details.Children.Add(Labelled("Name", name));
        details.Children.Add(Note("Ends in _hub (the loader knows hubs by it)."));
        var description = new TextBox { Text = h.Description };
        description.LostFocus += (_, _) => { if (description.Text != h.Description) { h.Description = description.Text; Changed(); } };
        details.Children.Add(Labelled("Description", description));

        details.Children.Add(Heading("Player start"));
        var startText = new TextBlock { Text = Where(h.StartPosition), VerticalAlignment = VerticalAlignment.Center };
        details.Children.Add(Labelled("Position", startText));
        details.Children.Add(Labelled("Facing (degrees)", NumberBox(h.StartFacing, f => { h.StartFacing = f; return true; })));
        details.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { h.StartPosition = level.MissionAimPoint() + new Vector3(0, 0.5f, 0); startText.Text = Where(h.StartPosition); Changed(); }),
            MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { h.StartPosition = p.Position; startText.Text = Where(h.StartPosition); Changed(); } })));

        details.Children.Add(Heading("Mission givers"));
        var givers = new ListBox { MinHeight = 70, MaxHeight = 160 };
        var giverPart = new StackPanel();
        void FillGivers()
        {
            MissionGiver? keep = giver;
            givers.Items.Clear();
            foreach (MissionGiver g in h.Givers) givers.Items.Add(new GiverRow(g));
            foreach (GiverRow r in givers.Items) if (r.Giver == keep) givers.SelectedItem = r;
            if (givers.SelectedItem == null && givers.Items.Count > 0) givers.SelectedIndex = 0;
            if (givers.Items.Count == 0) { giver = null; giverPart.Children.Clear(); }
            UpdateMarkers();
        }
        givers.SelectionChanged += (_, _) =>
        {
            giver = givers.SelectedItem is GiverRow r ? r.Giver : null;
            ShowGiver(giverPart, h, () => givers.Items.Refresh());
            UpdateMarkers();
        };
        details.Children.Add(givers);
        details.Children.Add(Buttons(
            MakeButton("+ Giver where the view points", (_, _) =>
            {
                List<CustomMission> here = list.Missions.Where(OnThisLevel).ToList();
                if (here.Count == 0) { MessageBox.Show(Host, "Make a mission on this level first: a giver offers one of this level's missions.", "Missions"); return; }
                CustomMission offered = here.FirstOrDefault(m => h.Givers.All(g => !g.Mission.Equals(m.Name, StringComparison.OrdinalIgnoreCase))) ?? here[0];
                var g = new MissionGiver { Mission = offered.Name, Squad = DefaultGiverSquad(), AtPosition = Grounded(level.MissionAimPoint()) };
                h.Givers.Add(g);
                giver = g;
                Changed(); FillGivers(); RefreshMissionRow();
            }),
            MakeButton("Remove giver", (_, _) =>
            {
                if (giver == null) return;
                h.Givers.Remove(giver);
                giver = null;
                Changed(); FillGivers(); RefreshMissionRow();
            })));
        details.Children.Add(giverPart);
        FillGivers();
        Sectioned(details);
    }

    void ShowGiver(StackPanel part, MissionHub h, Action refresh)
    {
        part.Children.Clear();
        if (giver is not { } g) return;
        part.Children.Add(Heading("Giver"));
        var missions = list.Missions.Where(OnThisLevel).Select(m => m.Name).ToList();
        var mission = new ComboBox { ItemsSource = missions, SelectedItem = missions.FirstOrDefault(n => n.Equals(g.Mission, StringComparison.OrdinalIgnoreCase)) };
        mission.SelectionChanged += (_, _) => { if (mission.SelectedItem is string chosen && chosen != g.Mission) { g.Mission = chosen; Changed(); refresh(); } };
        part.Children.Add(Labelled("Offers", mission));
        part.Children.Add(Note("The mission's description is what the offer says: give it one (it's the mission's Description)."));
        var person = new ComboBox { IsEditable = true, ItemsSource = squadNames, Text = g.Squad };
        person.LostFocus += (_, _) => { if (person.Text.Trim() != g.Squad) { g.Squad = person.Text.Trim(); Changed(); refresh(); } };
        person.SelectionChanged += (_, _) => { if (person.SelectedItem is string chosen && chosen != g.Squad) { g.Squad = chosen; Changed(); refresh(); } };
        part.Children.Add(Labelled("Person (squad)", person));
        part.Children.Add(Note("A friendly squad (Red Faction, civilians...): its leader stands here and waits."));
        var where = new TextBlock { Text = Where(g.AtPosition), VerticalAlignment = VerticalAlignment.Center };
        part.Children.Add(Labelled("Stands at", where));
        part.Children.Add(Labelled("Facing (degrees)", NumberBox(g.Facing, f => { g.Facing = f; UpdateMarkers(); return true; })));
        part.Children.Add(Buttons(
            MakeButton("Where the view points", (_, _) => { g.AtPosition = Grounded(level.MissionAimPoint()); where.Text = Where(g.AtPosition); Changed(); refresh(); }),
            MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { g.AtPosition = p.Position; where.Text = Where(g.AtPosition); Changed(); refresh(); } })));
        part.Children.Add(Labelled("Talking distance (m)", SizeBox(g.Radius, 1, 20, r => { if (r < 1) return false; g.Radius = r; return true; })));
        var prompt = new TextBox { Text = g.Prompt };
        prompt.LostFocus += (_, _) => { if (prompt.Text != g.Prompt) { g.Prompt = prompt.Text; Changed(); } };
        part.Children.Add(Labelled("\"Press\" line", prompt));
        part.Children.Add(Note("The mission start node stands 1.5 m behind them (on the map as the mission's start)."));

        // Their ring
        var ring = new CheckBox { Content = "An animated ring on the mission node while the mission can be taken", IsChecked = g.Ring, Margin = new Thickness(0, 6, 0, 3) };
        var effect = new ComboBox
        {
            IsEditable = true, IsEnabled = g.Ring, Text = g.RingEffect,
            ItemsSource = new[] { MissionGiver.DefaultRing, "gp_marker_area_flat_a", "gp_marker_flare_blue_a", "icon_salvage_marker_a" },
        };
        ring.Click += (_, _) => { g.Ring = ring.IsChecked == true; effect.IsEnabled = g.Ring; Changed(); };
        void TakeEffect(string chosen)
        {
            chosen = chosen.Trim();
            if (chosen.Length == 0 || chosen == g.RingEffect) return;
            g.RingEffect = chosen;
            Changed();
        }
        effect.LostFocus += (_, _) => TakeEffect(effect.Text);
        effect.SelectionChanged += (_, _) => { if (effect.SelectedItem is string chosen) TakeEffect(chosen); };
        part.Children.Add(ring);
        part.Children.Add(Labelled("Ring effect", effect));
        part.Children.Add(Note("A looping effect of the game's (effects.xtbl) played on the node: gp_marker_ground_a is its flat ground marker, " +
                               "gp_marker_flare_blue_a a blue flare. It goes while any of the hub's missions is on, and comes back after."));

        // What they say
        part.Children.Add(Heading("Dialog"));
        part.Children.Add(Note("Talked to, they say these lines in turn (each on screen for its seconds, or until the player presses again), " +
                               "then offer the mission. A line can have a voice line of the game's, said by the person. Walking away turns it down."));
        IReadOnlyList<string> voices = [];
        try { voices = level.MissionChoices("sf_char_play_voice_line", 1, "voice_line"); } catch (Exception) { }
        var lines = new StackPanel();
        void FillLines()
        {
            lines.Children.Clear();
            for (int k = 0; k < g.Dialog.Count; k++)
            {
                int at = k;
                lines.Children.Add(new TextBlock { Text = $"Line {k + 1}", FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 6, 0, 2) });
                LineEditor(lines, g.Dialog[k], voices);
                lines.Children.Add(Buttons(
                    MakeButton("Up", (_, _) => { if (at == 0) return; (g.Dialog[at - 1], g.Dialog[at]) = (g.Dialog[at], g.Dialog[at - 1]); Changed(); FillLines(); }),
                    MakeButton("Remove", (_, _) => { g.Dialog.RemoveAt(at); Changed(); FillLines(); })));
            }
        }
        part.Children.Add(lines);
        part.Children.Add(Buttons(MakeButton("+ Line", (_, _) => { g.Dialog.Add(new DialogLine()); Changed(); FillLines(); })));
        FillLines();
        part.Children.Add(new TextBlock { Text = "When it's taken", FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 8, 0, 2) });
        LineEditor(part, g.Accepted, voices);
        part.Children.Add(new TextBlock { Text = "When it's turned down", FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 8, 0, 2) });
        LineEditor(part, g.Declined, voices);
        part.Children.Add(Note("Leave a line's text and voice empty for none."));
        Sectioned(part);
    }

    /// <summary>A dialog line's text, seconds on screen and voice line.</summary>
    void LineEditor(Panel into, DialogLine line, IReadOnlyList<string> voices)
    {
        var text = new TextBox { Text = line.Text, TextWrapping = TextWrapping.Wrap, AcceptsReturn = false, MinHeight = 40 };
        text.LostFocus += (_, _) => { if (text.Text != line.Text) { line.Text = text.Text; Changed(); } };
        into.Children.Add(Labelled("Text", text));
        into.Children.Add(Labelled("Seconds", NumberBox(line.Seconds, v => { if (v < 0.5f) return false; line.Seconds = v; return true; })));
        var voice = new ComboBox { IsEditable = true, ItemsSource = voices, Text = line.Voice };
        voice.LostFocus += (_, _) => { if (voice.Text.Trim() != line.Voice) { line.Voice = voice.Text.Trim(); Changed(); } };
        voice.SelectionChanged += (_, _) => { if (voice.SelectedItem is string chosen && chosen != line.Voice) { line.Voice = chosen; Changed(); } };
        into.Children.Add(Labelled("Voice line", voice));
    }
}
