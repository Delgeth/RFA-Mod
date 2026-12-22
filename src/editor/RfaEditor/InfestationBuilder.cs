using System.Globalization;
using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using RfaFormats.Levels;
using RfaFormats.Zones;

namespace RfaEditor;

/// <summary>What the Infestation builder needs of the open level (LevelEditor.Infestation.cs).</summary>
interface IInfestationLevel
{
    /// <summary>The level's name (its archive's, mp_levels' Filename).</summary>
    string InfestationLevelName { get; }
    Workspace InfestationWorkspace { get; }
    /// <summary>The zone as it is in the editor (changes made to it show once <see cref="InfestationZoneChanged"/> is called).</summary>
    ZoneFile InfestationZone { get; }
    string InfestationClassName(uint classHash);
    /// <summary>The object picked in the view or the outliner, if any.</summary>
    ZoneObject? InfestationPicked { get; }
    /// <summary>Where the middle of the view points.</summary>
    Vector3 InfestationAimPoint();
    /// <summary>Picks an object in the view and the outliner.</summary>
    void InfestationPick(ZoneObject obj);
    /// <summary>The handles the level's other files use.</summary>
    IEnumerable<uint> InfestationTakenHandles();
    /// <summary>After the builder changed the zone (and added these objects): the view, the outliner, unsaved.</summary>
    void InfestationZoneChanged(IReadOnlyList<ZoneObject> added);
    /// <summary>Saves the level (false: it wasn't saved).</summary>
    bool InfestationSave();
    void InfestationLog(string line);
    /// <summary>The nearest point of the level's nav mesh and how far it is (null: it has none).</summary>
    (Vector3 Point, float Distance)? InfestationNavNearest(Vector3 at);
    /// <summary>A place for an enemy: on the ground (or level geometry) below, and on the nav mesh if it is near.</summary>
    Vector3 InfestationOnGround(Vector3 at);
    /// <summary>Adds a copy of the game's set of an animated rig (monolith_medium, ar_tentacle...) at a place; the copies, or null.</summary>
    IReadOnlyList<ZoneObject>? InfestationAddFromGame(string rigName, Vector3 at);
    /// <summary>Takes objects out of the zone (and the view).</summary>
    void InfestationRemove(IReadOnlyList<ZoneObject> objects);
    /// <summary>An object's model's triangles where the zone puts it, in the game's space (empty: no model drawn).</summary>
    IReadOnlyList<(Vector3 A, Vector3 B, Vector3 C)> InfestationTriangles(ZoneObject obj);
    /// <summary>The ground's (or level geometry's) height at x, z, or null.</summary>
    float? InfestationGroundAt(float x, float z);
    /// <summary>Makes the nav mesh again over the ground, round the chunks standing on it; what happened, for the builder to say.</summary>
    string InfestationNavMeshRoundChunks();
    /// <summary>One of the game's interface textures (a map icon), for a preview; null if it can't be found.</summary>
    System.Windows.Media.Imaging.BitmapSource? InfestationTexture(string name);
}

/// <summary>
/// The Infestation builder (Level editor > Game > Infestation...): how an Infestation level plays, made into what the game
/// needs (<see cref="InfestationSetup"/>, <see cref="InfestationScript"/>, <see cref="InfestationZones"/>,
/// <see cref="InfestationGame"/>):
/// <list type="bullet">
/// <item>the kind: Survive (a random objective area each wave) or Defend (rounds of buildings to keep standing);</item>
/// <item>the areas or rounds: their objective markers (new ones where the view points, or the picked one), the building
/// each defends and how far it can be repaired, the player starts round each, and the special enemies (monoliths and
/// tentacles placed on the level: add them with + from the game's levels) each brings alive;</item>
/// <item>the waves to win, endless spawning, the announcer and the music, the pre-game lines (the first is also the
/// banner while a Survive wave is on) and the description.</item>
/// </list>
/// Build writes the script and the markers into the zone and the persistent zone (into the level's archive itself), the
/// level's rows and strings, and keeps the setup in build\dlc07\infestation\&lt;level&gt;.json. Build and test then exports
/// the level to user_maps\projects\ to play.
/// </summary>
sealed class InfestationBuilder : Window
{
    readonly IInfestationLevel level;
    readonly string root;
    InfestationSetup setup;
    bool changed;

    readonly RadioButton survive = new() { Content = "Survive", Margin = new Thickness(0, 0, 14, 0) };
    readonly RadioButton defend = new() { Content = "Defend", Margin = new Thickness(0, 0, 14, 0) };
    readonly RadioButton exterminate = new() { Content = "Extermination" };
    readonly TextBlock kindNote = new() { TextWrapping = TextWrapping.Wrap, Opacity = 0.75, Margin = new Thickness(0, 4, 0, 8) };
    readonly ListBox rounds = new() { Height = 150 };
    readonly TextBlock roundsTitle = new() { FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 4) };
    readonly ListBox objectives = new() { Height = 110 };
    readonly ListBox troops = new() { Height = 90 };
    readonly StackPanel objectiveButtons = new() { Orientation = Orientation.Vertical };
    readonly TextBox repair = new() { Width = 50, Margin = new Thickness(6, 0, 0, 0) };
    readonly TextBox waves = new() { Width = 50 };
    readonly CheckBox endless = new() { Content = "Endless enemies while a wave is on", Margin = new Thickness(0, 6, 0, 0) };
    readonly ComboBox announcer = new() { Width = 170 };
    readonly ComboBox music = new() { Width = 170 };
    readonly ComboBox icon = new() { Width = 170 };
    readonly System.Windows.Controls.Image iconPreview = new() { Width = 40, Height = 40, Margin = new Thickness(8, 0, 0, 0), Stretch = Stretch.Uniform };
    readonly Border iconBox = new() { Width = 48, Height = 48, Margin = new Thickness(8, 0, 0, 0), Background = new SolidColorBrush(Color.FromRgb(0x14, 0x14, 0x18)),
                                      CornerRadius = new CornerRadius(4), BorderThickness = new Thickness(1), BorderBrush = new SolidColorBrush(Color.FromRgb(0x50, 0x50, 0x58)) };
    readonly TextBox modeDescription = new() { Width = 320 };
    readonly TextBox line1 = new(), line2 = new(), line3 = new(), description = new() { TextWrapping = TextWrapping.Wrap, AcceptsReturn = false };
    readonly TextBlock status = new() { TextWrapping = TextWrapping.Wrap, Opacity = 0.85, Margin = new Thickness(0, 8, 0, 0) };
    readonly TextBox areaBanner = new() { Width = 260, Margin = new Thickness(6, 0, 0, 0) };
    readonly ComboBox monolithSize = new() { Width = 110, Margin = new Thickness(0, 0, 6, 4) };
    readonly ComboBox order = new() { Width = 200 };
    readonly TextBox heroSeconds = new() { Width = 45 }, lowHealth = new() { Width = 45 }, lowHealthRepeat = new() { Width = 45 };
    readonly StackPanel defendTuning = new();
    readonly TextBox spawnCount = new() { Width = 40, Text = "16" }, spawnRadius = new() { Width = 40, Text = "30" };
    readonly ListBox weaponSpawns = new() { Height = 80 };
    readonly ListBox spawnWeapons = new() { Height = 80 };
    readonly ComboBox weaponChoice = new() { Width = 230, Margin = new Thickness(0, 0, 6, 4) };
    readonly ListBox checks = new() { Height = 120 };
    readonly TextBox tentaclesFrom = new() { Width = 40 }, tentaclesPer = new() { Width = 40 }, monolithsFrom = new() { Width = 40 }, monolithsPer = new() { Width = 40 };
    List<(string Name, int Tier)> tieredWeapons = [];
    bool filling;

    public InfestationBuilder(IInfestationLevel level, Window? owner)
    {
        this.level = level;
        root = level.InfestationWorkspace.GameFolder;
        Owner = owner;
        Title = $"Infestation: {level.InfestationLevelName}";
        Width = 760;
        Height = 760;
        WindowStartupLocation = owner != null ? WindowStartupLocation.CenterOwner : WindowStartupLocation.CenterScreen;
        if (Application.Current?.TryFindResource("WindowBrush") is Brush back) Background = back;
        if (Application.Current?.TryFindResource("TextBrush") is Brush fore) Foreground = fore;
        SourceInitialized += (_, _) => DarkTitleBar.Apply(this);

        setup = InfestationSetup.Load(root, level.InfestationLevelName, out string? problem) ?? FromLevel();
        if (problem != null) level.InfestationLog("Infestation: " + problem + " A new setup is made from the level.");

        Content = Layout();
        Fill();
        Closing += (_, e) =>
        {
            if (!changed) return;
            MessageBoxResult answer = MessageBox.Show(this, "Save the Infestation setup before closing? (Build puts it into the level.)", Title,
                                                      MessageBoxButton.YesNoCancel, MessageBoxImage.Question);
            if (answer == MessageBoxResult.Cancel) e.Cancel = true;
            else if (answer == MessageBoxResult.Yes) SaveSetup();
        };
    }

    /// <summary>A setup from the level as it is: Survive, an area for each objective marker it has.</summary>
    InfestationSetup FromLevel()
    {
        var made = new InfestationSetup
        {
            Line1 = "Survive the infestation",
            Line2 = "Kill every enemy to pass each wave",
            Line3 = "Work together to stay alive",
            Description = $"A custom Infestation map: {level.InfestationLevelName}.",
        };
        ZoneObject? gameplay = InfestationScript.GameplayHandler(level.InfestationZone);
        foreach (ZoneObject marker in level.InfestationZone.Objects.Where(InfestationZones.IsObjectiveMarker))
            made.Rounds.Add(new InfestationRound { Objectives = [new InfestationObjective { Marker = marker.Handle }] });
        if (gameplay != null && made.Rounds.Count > 0)
        {
            // The marker the existing script hangs from, first.
            int owner = made.Rounds.FindIndex(r => r.Objectives[0].Marker == gameplay.Parent);
            if (owner > 0) { InfestationRound first = made.Rounds[owner]; made.Rounds.RemoveAt(owner); made.Rounds.Insert(0, first); }
        }
        return made;
    }

    // ---- Layout -------------------------------------------------------------------------------------------------------

    UIElement Layout()
    {
        var page = new StackPanel { Margin = new Thickness(12) };

        // The kind
        page.Children.Add(Heading("How the level plays"));
        var kinds = new StackPanel { Orientation = Orientation.Horizontal };
        kinds.Children.Add(survive);
        kinds.Children.Add(defend);
        kinds.Children.Add(exterminate);
        page.Children.Add(kinds);
        page.Children.Add(kindNote);
        survive.Checked += (_, _) => SetKind(InfestationKind.Survive);
        defend.Checked += (_, _) => SetKind(InfestationKind.Defend);
        exterminate.Checked += (_, _) => SetKind(InfestationKind.Extermination);

        // The areas or rounds
        var middle = new Grid();
        middle.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(230) });
        middle.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(12) });
        middle.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var left = new StackPanel();
        left.Children.Add(roundsTitle);
        left.Children.Add(rounds);
        var roundButtons = new WrapPanel { Margin = new Thickness(0, 4, 0, 0) };
        roundButtons.Children.Add(MakeButton("Add", (_, _) => AddRound(), "Add an area (Survive) or a round (Defend)"));
        roundButtons.Children.Add(MakeButton("Remove", (_, _) => RemoveRound(), "Take the picked area or round out (its markers stay in the level)"));
        roundButtons.Children.Add(MakeButton("Up", (_, _) => MoveRound(-1), "Earlier (Defend: rounds come in this order)"));
        roundButtons.Children.Add(MakeButton("Down", (_, _) => MoveRound(1), "Later"));
        left.Children.Add(roundButtons);
        Grid.SetColumn(left, 0);
        middle.Children.Add(left);
        rounds.SelectionChanged += (_, _) => { if (!filling) FillRound(); };

        var right = new StackPanel();
        right.Children.Add(Heading("Objectives (markers players defend or survive at; their player starts hang from them)"));
        right.Children.Add(objectives);
        objectives.SelectionChanged += (_, _) => { if (!filling) FillObjective(); };
        objectiveButtons.Children.Add(MakeRow(
            MakeButton("New marker here", (_, _) => NewMarker(), "A new objective marker where the middle of the view points, with four player starts round it. Defend: pick a building first and the marker goes on it (the starts stay where the view points)"),
            MakeButton("Use picked marker", (_, _) => UsePickedMarker(), "The objective marker picked in the view or the outliner"),
            MakeButton("Remove", (_, _) => RemoveObjective(), "Take the objective out of this area or round (the marker stays in the level)"),
            MakeButton("Show", (_, _) => ShowObjective(), "Pick the objective's marker in the view")));
        var repairRow = MakeRow(
            MakeButton("Use picked building", (_, _) => UsePickedBuilding(), "Defend: the building (an rfg_mover with a model) picked in the view, to keep standing. Its marker goes on it, as the game's maps have theirs."),
            MakeButton("Add 4 player starts", (_, _) => AddStarts(), "Four player starts round the objective's marker (players start, and come back, at the objective's)"),
            new TextBlock { Text = "Repair up to %", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 0, 0) },
            repair);
        objectiveButtons.Children.Add(repairRow);
        repair.LostFocus += (_, _) => SetRepair();
        right.Children.Add(objectiveButtons);
        right.Children.Add(MakeRow(new TextBlock { Text = "Survive: this area's banner", VerticalAlignment = VerticalAlignment.Center }, areaBanner));
        areaBanner.ToolTip = "Shown while this area is the wave's objective (empty: line 1, the level's banner)";
        areaBanner.TextChanged += (_, _) =>
        {
            if (filling || Round is not { } r) return;
            r.Banner = areaBanner.Text;
            Changed();
        };

        right.Children.Add(Heading("Special enemies this area or round brings alive (monoliths and tentacles placed on the level)"));
        right.Children.Add(troops);
        right.Children.Add(MakeRow(
            MakeButton("Add picked", (_, _) => AddPickedTroop(), "The monolith (its stump) or tentacle picked in the view. Place them with + > FROM THE GAME'S LEVELS (animated rig: monolith..., item: tentacle)"),
            MakeButton("Remove", (_, _) => RemoveTroop(), "Take it out of this area or round (it stays in the level)")));
        foreach (string size in new[] { "small", "medium", "large" }) monolithSize.Items.Add(size);
        monolithSize.SelectedIndex = 1;
        right.Children.Add(MakeRow(
            monolithSize,
            MakeButton("Add monolith here", (_, _) => AddFromGame("monolith_" + (monolithSize.SelectedItem as string ?? "medium")),
                "A monolith (the game's set: its rock rig, the monolith, its stump and gun) where the middle of the view points, in this area or round"),
            MakeButton("Add tentacle here", (_, _) => AddFromGame("ar_tentacle"),
                "A tentacle (the game's: its rig with the tentacle hanging from it) where the middle of the view points, in this area or round")));
        Grid.SetColumn(right, 2);
        middle.Children.Add(right);
        page.Children.Add(middle);

        // Options
        page.Children.Add(Heading("The match"));
        page.Children.Add(MakeRow(new TextBlock { Text = "Waves to win", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) }, waves,
                              new TextBlock { Text = "(the game's maps: 30)", Opacity = 0.7, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 0, 0) }));
        waves.LostFocus += (_, _) => { if (int.TryParse(waves.Text.Trim(), out int n) && n is >= 1 and <= 99) { if (setup.MaxWaves != n) { setup.MaxWaves = n; Changed(); } } else waves.Text = setup.MaxWaves.ToString(CultureInfo.InvariantCulture); };
        page.Children.Add(endless);
        endless.Click += (_, _) => { setup.EndlessSpawning = endless.IsChecked == true; Changed(); };
        order.Items.Add("As the game's maps");
        order.Items.Add("One after another");
        order.Items.Add("At random");
        page.Children.Add(MakeRow(new TextBlock { Text = "Order of the areas or rounds", Width = 190, VerticalAlignment = VerticalAlignment.Center }, order,
                              new TextBlock { Text = "(the game's: Survive at random, Defend one after another)", Opacity = 0.7, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 0, 0) }));
        order.SelectionChanged += (_, _) =>
        {
            if (filling || order.SelectedIndex < 0) return;
            setup.Order = (InfestationOrder)order.SelectedIndex;
            Changed();
        };
        defendTuning.Children.Add(MakeRow(
            new TextBlock { Text = "Defend: seconds to repair the last building", Width = 280, VerticalAlignment = VerticalAlignment.Center }, heroSeconds,
            new TextBlock { Text = "(10)", Opacity = 0.7, Margin = new Thickness(6, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center }));
        defendTuning.Children.Add(MakeRow(
            new TextBlock { Text = "Low-health warning below % / every seconds", Width = 280, VerticalAlignment = VerticalAlignment.Center }, lowHealth,
            new TextBlock { Text = " / ", VerticalAlignment = VerticalAlignment.Center }, lowHealthRepeat,
            new TextBlock { Text = "(25 / 30)", Opacity = 0.7, Margin = new Thickness(6, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center }));
        page.Children.Add(defendTuning);
        TextBlock Caption(string text, double width = 0) => new() { Text = text, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 6, 0), Width = width > 0 ? width : double.NaN };
        page.Children.Add(MakeRow(Caption("Tentacles wake from wave", 190), tentaclesFrom, Caption("  each enemy group letting"), tentaclesPer, Caption("  more wake")));
        page.Children.Add(MakeRow(Caption("Monoliths wake from wave", 190), monolithsFrom, Caption("  each enemy group letting"), monolithsPer, Caption("  more wake")));
        page.Children.Add(new TextBlock
        {
            Text = "The special enemies of the area or round on wake only as the waves let them. The game's waves: tentacles from wave 11, monoliths from 21 (0: as the game's).",
            Opacity = 0.7, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 4),
        });
        NumberBox(tentaclesFrom, () => setup.TentaclesFromWave, v => setup.TentaclesFromWave = (int)v, 0, 99);
        NumberBox(tentaclesPer, () => setup.TentaclesPerGroup, v => setup.TentaclesPerGroup = (int)v, 0, 16);
        NumberBox(monolithsFrom, () => setup.MonolithsFromWave, v => setup.MonolithsFromWave = (int)v, 0, 99);
        NumberBox(monolithsPer, () => setup.MonolithsPerGroup, v => setup.MonolithsPerGroup = (int)v, 0, 16);
        NumberBox(heroSeconds, () => setup.HeroSeconds, v => setup.HeroSeconds = v, 1, 120);
        NumberBox(lowHealth, () => setup.LowHealthPercent, v => setup.LowHealthPercent = v, 1, 99);
        NumberBox(lowHealthRepeat, () => setup.LowHealthRepeatSeconds, v => setup.LowHealthRepeatSeconds = v, 5, 600);
        foreach (string a in InfestationSetup.Announcers) announcer.Items.Add(a.Length == 0 ? "(none)" : a);
        foreach (string m in InfestationSetup.Musics) music.Items.Add(m);
        page.Children.Add(MakeRow(new TextBlock { Text = "Announcer as it begins", Width = 150, VerticalAlignment = VerticalAlignment.Center }, announcer,
                              new TextBlock { Text = "Music", Margin = new Thickness(16, 0, 8, 0), VerticalAlignment = VerticalAlignment.Center }, music));
        announcer.SelectionChanged += (_, _) =>
        {
            if (filling || announcer.SelectedIndex < 0) return;
            setup.Announcer = InfestationSetup.Announcers[announcer.SelectedIndex];
            Changed();
        };
        music.SelectionChanged += (_, _) =>
        {
            if (filling || music.SelectedItem is not string m) return;
            setup.Music = m;
            Changed();
        };
        foreach (string i in InfestationSetup.Icons) icon.Items.Add(i.Length == 0 ? "(the mode's own)" : i);
        iconPreview.Margin = new Thickness(0);
        iconBox.Child = iconPreview;
        page.Children.Add(MakeRow(new TextBlock { Text = "Mode icon", Width = 150, VerticalAlignment = VerticalAlignment.Center }, icon, iconBox,
                              new TextBlock { Text = "Under it", Margin = new Thickness(16, 0, 8, 0), VerticalAlignment = VerticalAlignment.Center }, modeDescription));
        icon.ToolTip = "The icon on the pre-game screen and in the map list. The game's map icons; map_icon_destroy, _skull, _kill, _defend and _repair " +
                       "are the ones its multiplayer screens use, so they surely show; the others may not be loaded there (try them).";
        modeDescription.ToolTip = "Extermination: the line in the box under the icon on the pre-game screen, describing the mode";
        icon.SelectionChanged += (_, _) =>
        {
            if (filling || icon.SelectedIndex < 0) return;
            setup.Icon = InfestationSetup.Icons[icon.SelectedIndex];
            ShowIcon();
            Changed();
        };
        modeDescription.TextChanged += (_, _) =>
        {
            if (filling) return;
            setup.ModeDescription = modeDescription.Text;
            Changed();
        };
        page.Children.Add(Heading("Enemy spawn points and leap nodes"));
        page.Children.Add(MakeRow(
            new TextBlock { Text = "Spawn points", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 6, 0) }, spawnCount,
            new TextBlock { Text = "on a ring of", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(6, 0, 6, 0) }, spawnRadius,
            new TextBlock { Text = "m round the objectives", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(6, 0, 8, 0) },
            MakeButton("Add enemy spawn points", (_, _) => AddSpawnRing(),
                "Enemy spawn points (as the game's maps': Creeper, Immediate Attack; the waves choose who comes) on a ring round the middle of the objectives, on the ground and the nav mesh")));
        page.Children.Add(MakeRow(
            MakeButton("Put leap nodes on buildings", (_, _) => AddLeapNodes(),
                "Leap nodes (where creepers jump to and climb) on the walls of every building of the level, found on its model: about every 4 m across and 3 m up. " +
                "The leap nodes buildings have already are taken out first. Check them in the view."),
            MakeButton("Make nav mesh round and into buildings", (_, _) => Say(level.InfestationNavMeshRoundChunks()),
                "The nav mesh (where enemies find their way) made again over the ground and the buildings and props standing on it: round their walls, " +
                "in through their doors, over their floors and on their roofs (each floor with 1.9 m clear over it). Saving writes it.")));

        page.Children.Add(Heading("Weapon spawns (weapons players find, a tier at a time as the waves go on; no map of the game's has one, so untested)"));
        var weaponsGrid = new Grid();
        weaponsGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        weaponsGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(12) });
        weaponsGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        Grid.SetColumn(weaponSpawns, 0);
        Grid.SetColumn(spawnWeapons, 2);
        weaponsGrid.Children.Add(weaponSpawns);
        weaponsGrid.Children.Add(spawnWeapons);
        page.Children.Add(weaponsGrid);
        weaponSpawns.SelectionChanged += (_, _) => { if (!filling) FillSpawnWeapons(); };
        page.Children.Add(MakeRow(
            MakeButton("New weapon spawn here", (_, _) => NewWeaponSpawn(), "An \"Infestation weapon spawn\" marker where the middle of the view points"),
            MakeButton("Show", (_, _) => { if (WeaponSpawn is { } w) level.InfestationPick(w); }, "Pick the weapon spawn in the view"),
            weaponChoice,
            MakeButton("Add weapon", (_, _) => AddWeapon(), "The weapon chosen, on the weapon spawn picked in the list (each of its weapons a different tier)"),
            MakeButton("Remove weapon", (_, _) => RemoveWeapon(), "Take the weapon picked in the right-hand list out of the level")));

        page.Children.Add(Heading("Checks"));
        page.Children.Add(checks);
        page.Children.Add(MakeRow(MakeButton("Check", (_, _) => RunChecks(), "What would break the level or make it play badly (! first). Build checks too.")));

        page.Children.Add(Heading("Pre-game screen (\"Keys to winning\") and lobby"));
        page.Children.Add(Labelled("Line 1 (Survive: the banner while a wave is on)", line1));
        page.Children.Add(Labelled("Line 2", line2));
        page.Children.Add(Labelled("Line 3", line3));
        page.Children.Add(Labelled("Description", description));
        foreach (TextBox box in new[] { line1, line2, line3, description })
            box.TextChanged += (_, _) =>
            {
                if (filling) return;
                setup.Line1 = line1.Text; setup.Line2 = line2.Text; setup.Line3 = line3.Text; setup.Description = description.Text;
                Changed();
            };

        // Bottom
        var bottom = new DockPanel { Margin = new Thickness(12, 0, 12, 12) };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        buttons.Children.Add(MakeButton("Save setup", (_, _) => SaveSetup(), "Keep the setup (build\\dlc07\\infestation\\<level>.json) without building"));
        buttons.Children.Add(MakeButton("Build", (_, _) => Build(test: false), "Put it into the level: the script, the markers, the persistent zone, the level's rows and strings. Saves the level."));
        buttons.Children.Add(MakeButton("Build and test", (_, _) => Build(test: true), "Build, then export the level to user_maps\\projects\\ to play it (restart the game: tables and strings are read at start-up)"));
        DockPanel.SetDock(buttons, Dock.Right);
        bottom.Children.Add(buttons);
        bottom.Children.Add(status);
        var whole = new DockPanel();
        DockPanel.SetDock(bottom, Dock.Bottom);
        whole.Children.Add(bottom);
        whole.Children.Add(new ScrollViewer { Content = page, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        return whole;
    }

    static TextBlock Heading(string text) => new() { Text = text, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 10, 0, 4), TextWrapping = TextWrapping.Wrap };

    static Button MakeButton(string text, RoutedEventHandler click, string tip)
    {
        var b = new Button { Content = text, Padding = new Thickness(8, 2, 8, 3), Margin = new Thickness(0, 0, 6, 4), ToolTip = tip };
        b.Click += click;
        return b;
    }

    static StackPanel MakeRow(params UIElement[] items)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 2, 0, 2) };
        foreach (UIElement item in items) row.Children.Add(item);
        return row;
    }

    static DockPanel Labelled(string label, TextBox box)
    {
        var row = new DockPanel { Margin = new Thickness(0, 2, 0, 2) };
        var text = new TextBlock { Text = label, Width = 290, VerticalAlignment = VerticalAlignment.Center };
        DockPanel.SetDock(text, Dock.Left);
        row.Children.Add(text);
        row.Children.Add(box);
        return row;
    }

    /// <summary>A text box for a number of the setup: read when it loses focus (kept if outside min to max).</summary>
    void NumberBox(TextBox box, Func<float> get, Action<float> set, float min, float max)
    {
        box.LostFocus += (_, _) =>
        {
            if (float.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out float v) && v >= min && v <= max)
            {
                if (Math.Abs(v - get()) > 1e-4f) { set(v); Changed(); }
            }
            else box.Text = get().ToString("0.##", CultureInfo.InvariantCulture);
        };
    }

    // ---- Showing the setup ---------------------------------------------------------------------------------------------

    /// <summary>The picked icon (or the mode's own) in the box beside the picker; "?" if the game's files don't have it.</summary>
    void ShowIcon()
    {
        string name = setup.IconOrDefault;
        var picture = level.InfestationTexture(name);
        iconPreview.Source = picture;
        iconBox.ToolTip = picture != null ? $"{name} ({picture.PixelWidth} x {picture.PixelHeight})" : $"{name}: not found in the game's textures";
        iconBox.Opacity = picture != null ? 1 : 0.4;
    }

    void Fill()
    {
        filling = true;
        survive.IsChecked = setup.Kind == InfestationKind.Survive;
        defend.IsChecked = setup.Kind == InfestationKind.Defend;
        exterminate.IsChecked = setup.Kind == InfestationKind.Extermination;
        kindNote.Text = setup.IsDefend
            ? "Defend (as Alpha, Bravo, Charlie, Echo): rounds of buildings to keep standing, one round after another (round = wave, cycling). " +
              "A wave is passed when its enemies are dead while a building stands; players repair them. Tentacles take part."
            : setup.IsExtermination
            ? "Extermination: destroy the alien hives. The waves come in order, each with its hives to destroy, and enemies keep coming " +
              "(endless spawning, always) until the wave's hives are all down: that ends the wave. Its hives are marked during it; ones " +
              "destroyed stay rubble in later waves (the game rebuilds the level after each wave; RFA-Mod's loader knocks them down again). " +
              "When every hive is down the match is won: the scoreboard (hives destroyed, no kills), then only the main menu. Hives are " +
              "destructible buildings (rfg_movers) placed on the level; tentacles take part."
            : "Survive (as Delta, Foxtrot, Golf, Hotel): each wave one of the areas below is the objective, picked at random; " +
              "a wave is passed when its enemies are dead. Tentacles are ignored unless an area brings one.";
        roundsTitle.Text = setup.IsDefend ? "Rounds (in order)" : setup.IsExtermination ? "Waves (hives to destroy)" : "Areas (one at random each wave)";
        // (Extermination: its waves are those with hives; the box shows how many, and can't be changed)
        waves.Text = setup.WaveCap.ToString(CultureInfo.InvariantCulture);
        waves.IsEnabled = !setup.IsExtermination;
        waves.ToolTip = setup.IsExtermination ? "Extermination: the waves with hives (a wave with none isn't played or counted)" : null;
        endless.IsChecked = setup.EndlessSpawning || setup.IsExtermination;
        endless.IsEnabled = !setup.IsExtermination;  // (Extermination: always)
        announcer.SelectedIndex = Math.Max(0, Array.IndexOf(InfestationSetup.Announcers, setup.Announcer));
        music.SelectedItem = InfestationSetup.Musics.Contains(setup.Music) ? setup.Music : InfestationSetup.Musics[5];
        icon.SelectedIndex = Math.Max(0, Array.IndexOf(InfestationSetup.Icons, setup.Icon.Trim()));
        ShowIcon();
        modeDescription.Text = setup.ModeDescription;
        modeDescription.IsEnabled = setup.IsExtermination;
        line1.Text = setup.Line1;
        line2.Text = setup.Line2;
        line3.Text = setup.Line3;
        description.Text = setup.Description;
        order.SelectedIndex = (int)setup.Order;
        tentaclesFrom.Text = setup.TentaclesFromWave.ToString(CultureInfo.InvariantCulture);
        tentaclesPer.Text = setup.TentaclesPerGroup.ToString(CultureInfo.InvariantCulture);
        monolithsFrom.Text = setup.MonolithsFromWave.ToString(CultureInfo.InvariantCulture);
        monolithsPer.Text = setup.MonolithsPerGroup.ToString(CultureInfo.InvariantCulture);
        heroSeconds.Text = setup.HeroSeconds.ToString("0.##", CultureInfo.InvariantCulture);
        lowHealth.Text = setup.LowHealthPercent.ToString("0.##", CultureInfo.InvariantCulture);
        lowHealthRepeat.Text = setup.LowHealthRepeatSeconds.ToString("0.##", CultureInfo.InvariantCulture);
        defendTuning.IsEnabled = setup.IsDefend;
        defendTuning.Opacity = setup.IsDefend ? 1 : 0.5;
        if (weaponChoice.Items.Count == 0)
        {
            tieredWeapons = InfestationGame.TieredWeapons(level.InfestationWorkspace);
            foreach (var (name, tier) in tieredWeapons) weaponChoice.Items.Add($"tier {tier}: {name}");
            if (weaponChoice.Items.Count > 0) weaponChoice.SelectedIndex = 0;
        }
        filling = false;
        FillWeaponSpawns();
        FillRounds(rounds.SelectedIndex < 0 ? 0 : rounds.SelectedIndex);
        if (setup.Problem() is { } problem) status.Text = "To build it: " + problem + ".";
        else status.Text = "Ready to build.";
    }

    void FillRounds(int pick)
    {
        filling = true;
        rounds.Items.Clear();
        for (int i = 0; i < setup.Rounds.Count; i++)
        {
            InfestationRound r = setup.Rounds[i];
            rounds.Items.Add($"{(setup.IsDefend ? "Round" : setup.IsExtermination ? "Wave" : "Area")} {i + 1}: {r.Objectives.Count} objective(s), {r.SpecialTroops.Count} special");
        }
        rounds.SelectedIndex = setup.Rounds.Count == 0 ? -1 : Math.Clamp(pick, 0, setup.Rounds.Count - 1);
        filling = false;
        FillRound();
    }

    InfestationRound? Round => rounds.SelectedIndex >= 0 && rounds.SelectedIndex < setup.Rounds.Count ? setup.Rounds[rounds.SelectedIndex] : null;
    InfestationObjective? Objective => Round is { } r && objectives.SelectedIndex >= 0 && objectives.SelectedIndex < r.Objectives.Count ? r.Objectives[objectives.SelectedIndex] : null;

    void FillRound()
    {
        filling = true;
        int was = objectives.SelectedIndex;
        objectives.Items.Clear();
        troops.Items.Clear();
        if (Round is { } r)
        {
            foreach (InfestationObjective o in r.Objectives) objectives.Items.Add(ObjectiveText(o));
            foreach (uint t in r.SpecialTroops) troops.Items.Add(TroopText(t));
            objectives.SelectedIndex = r.Objectives.Count == 0 ? -1 : Math.Clamp(was, 0, r.Objectives.Count - 1);
        }
        areaBanner.Text = Round?.Banner ?? "";
        areaBanner.IsEnabled = setup.Kind == InfestationKind.Survive && Round != null;
        filling = false;
        FillObjective();
    }

    void FillObjective()
    {
        repair.IsEnabled = setup.IsDefend && Objective != null;
        repair.Text = Objective is { } o ? (o.RepairCap * 100).ToString("0", CultureInfo.InvariantCulture) : "";
    }

    ZoneObject? Find(uint handle) => level.InfestationZone.Objects.FirstOrDefault(o => o.Handle == handle);

    string ObjectiveText(InfestationObjective o)
    {
        ZoneObject? marker = Find(o.Marker);
        string text = marker == null ? $"marker {o.Marker:X8} (not in the level!)"
                      : $"marker {o.Marker:X8} at {Where(marker.Placement.Position)}, {InfestationZones.StartsOf(level.InfestationZone, marker).Count} player start(s)";
        if (setup.IsDefend)
            text += o.Building == ZoneObject.None ? ", no building yet"
                    : Find(o.Building) is { } b ? $", defends {InfestationZones.Describe(b, level.InfestationClassName)}, repair to {o.RepairCap * 100:0}%"
                    : $", building {o.Building:X8} (not in the level!)";
        else if (setup.IsExtermination)
            text += o.Building == ZoneObject.None ? ", no hive yet"
                    : Find(o.Building) is { } b ? $", hive {InfestationZones.Describe(b, level.InfestationClassName)}"
                    : $", hive {o.Building:X8} (not in the level!)";
        return text;
    }

    string TroopText(uint handle) =>
        Find(handle) is { } o ? $"{InfestationZones.SpecialTroopKind(o) ?? "?"}: {InfestationZones.Describe(o, level.InfestationClassName)} at {Where(o.Placement.Position)}"
                              : $"{handle:X8} (not in the level!)";

    static string Where(Vector3 v) => string.Format(CultureInfo.InvariantCulture, "{0:0}, {1:0}, {2:0}", v.X, v.Y, v.Z);

    void Changed()
    {
        changed = true;
        if (!Title.EndsWith('*')) Title += " *";
        if (setup.Problem() is { } problem) status.Text = "To build it: " + problem + ".";
        else status.Text = "Ready to build.";
    }

    void Say(string text)
    {
        status.Text = text;
        level.InfestationLog("Infestation: " + text);
    }

    // ---- Changing the setup --------------------------------------------------------------------------------------------

    void SetKind(InfestationKind kind)
    {
        if (filling || setup.Kind == kind) return;
        setup.Kind = kind;
        // Survive has one objective per area: a Defend round or Extermination wave of several becomes several areas.
        if (kind == InfestationKind.Survive)
        {
            var areas = new List<InfestationRound>();
            foreach (InfestationRound r in setup.Rounds)
            {
                if (r.Objectives.Count == 0) { areas.Add(r); continue; }
                for (int i = 0; i < r.Objectives.Count; i++)
                    areas.Add(new InfestationRound { Objectives = [r.Objectives[i]], SpecialTroops = i == 0 ? r.SpecialTroops : [.. r.SpecialTroops] });
            }
            setup.Rounds = areas;
        }
        // Extermination keeps its waves as-is (each wave's objectives are the hives to destroy).
        // Default pre-game lines: mode name on line 2, mode description on line 3.
        if (kind == InfestationKind.Extermination)
        {
            if (setup.Line2.Trim().Length == 0) setup.Line2 = "Extermination";
            if (setup.Line3.Trim().Length == 0)
                setup.Line3 = "Destroy all alien hives. Each wave has hives to destroy; the wave is passed when all its hives are down.";
        }
        Changed();
        Fill();
    }

    void AddRound()
    {
        if (setup.Rounds.Count >= InfestationSetup.MostRounds) { Say($"At most {InfestationSetup.MostRounds} areas or rounds."); return; }
        setup.Rounds.Add(new InfestationRound());
        Changed();
        FillRounds(setup.Rounds.Count - 1);
    }

    void RemoveRound()
    {
        if (Round is not { } r) return;
        int at = setup.Rounds.IndexOf(r);
        setup.Rounds.RemoveAt(at);
        Changed();
        FillRounds(at);
    }

    void MoveRound(int by)
    {
        if (Round is not { } r) return;
        int at = setup.Rounds.IndexOf(r), to = at + by;
        if (to < 0 || to >= setup.Rounds.Count) return;
        setup.Rounds.RemoveAt(at);
        setup.Rounds.Insert(to, r);
        Changed();
        FillRounds(to);
    }

    /// <summary>The area or round picked, or a new one if none is; null if no more fit.</summary>
    InfestationRound? RoundToAddTo()
    {
        if (Round is { } r) return r;
        if (setup.Rounds.Count >= InfestationSetup.MostRounds) return null;
        setup.Rounds.Add(new InfestationRound());
        FillRounds(setup.Rounds.Count - 1);
        return Round;
    }

    void AddObjective(uint marker)
    {
        if (RoundToAddTo() is not { } r) return;
        if (setup.Rounds.Any(x => x.Objectives.Any(o => o.Marker == marker)) && setup.Kind == InfestationKind.Survive)
        {
            Say($"The marker {marker:X8} is already an area's objective.");
            return;
        }
        if (setup.Kind == InfestationKind.Survive && r.Objectives.Count > 0)
        {
            // Survive: one objective per area; another goes into an area of its own.
            if (setup.Rounds.Count >= InfestationSetup.MostRounds) { Say($"At most {InfestationSetup.MostRounds} areas."); return; }
            r = new InfestationRound();
            setup.Rounds.Add(r);
        }
        if (r.Objectives.Count >= InfestationSetup.MostPerRound) { Say($"At most {InfestationSetup.MostPerRound} objectives in a round."); return; }
        r.Objectives.Add(new InfestationObjective { Marker = marker });
        Changed();
        FillRounds(setup.Rounds.IndexOf(r));
        objectives.SelectedIndex = r.Objectives.Count - 1;
    }

    void NewMarker()
    {
        ZoneFile zone = level.InfestationZone;
        Vector3 at = level.InfestationAimPoint();
        ZoneObject? marker;
        var added = new List<ZoneObject>();
        try
        {
            marker = InfestationZones.AddObjectiveMarker(zone, at, level.InfestationTakenHandles());
            if (marker != null)
            {
                added.Add(marker);
                added.AddRange(InfestationZones.AddPlayerStarts(zone, marker, 4, level.InfestationTakenHandles().Append(marker.Handle)));
            }
        }
        catch (InvalidOperationException ex)
        {
            if (added.Count > 0) level.InfestationZoneChanged(added);
            Say("A marker couldn't be added: " + ex.Message);
            return;
        }
        if (marker == null)
        {
            Say("The level has no marker to copy: add a multi_object_marker with + first (marker_type \"Infestation objective\"), then Use picked marker.");
            return;
        }
        // Defend, with a building picked: the marker goes on it. Extermination, with a building picked: the building is the hive to destroy;
        // the marker (and player starts) stay where the view points, not on the hive.
        ZoneObject? building = (setup.IsDefend || setup.IsExtermination) && level.InfestationPicked is { } picked && InfestationZones.IsBuilding(picked) ? picked : null;
        if (building != null && setup.IsDefend) Stick(marker, building);
        level.InfestationZoneChanged(added);
        level.InfestationPick(marker);
        Say($"A new objective marker ({marker.Handle:X8}) at {Where(marker.Placement.Position)}" +
            (added.Count > 1 ? $", with {added.Count - 1} player starts round it." : " (the level has no player start to copy for it)."));
        AddObjective(marker.Handle);
        if (building != null && Round?.Objectives.LastOrDefault(x => x.Marker == marker.Handle) is { } objective)
        {
            objective.Building = building.Handle;
            Changed();
            FillRound();
            Say($"A new objective marker ({marker.Handle:X8}) with the {(setup.IsDefend ? "building" : "hive")} {building.Handle:X8}, its player starts where the view points.");
        }
    }

    void UsePickedMarker()
    {
        if (level.InfestationPicked is not { } picked || !InfestationZones.IsObjectiveMarker(picked))
        {
            Say("Pick an objective marker first (a multi_object_marker whose marker_type is \"Infestation objective\").");
            return;
        }
        AddObjective(picked.Handle);
    }

    void RemoveObjective()
    {
        if (Round is not { } r || Objective is not { } o) return;
        r.Objectives.Remove(o);
        Changed();
        FillRounds(setup.Rounds.IndexOf(r));
    }

    void ShowObjective()
    {
        if (Objective is { } o && Find(o.Marker) is { } marker) level.InfestationPick(marker);
    }

    void UsePickedBuilding()
    {
        if (!setup.IsDefend && !setup.IsExtermination) { Say("Buildings are for Defend and Extermination levels."); return; }
        if (Objective is not { } o) { Say("Pick an objective in the list first."); return; }
        if (level.InfestationPicked is not { } picked || !InfestationZones.IsBuilding(picked))
        {
            Say("Pick a building in the view first (an rfg_mover with a model: a building, a generator...).");
            return;
        }
        o.Building = picked.Handle;
        if (setup.IsDefend) StickMarker(o, picked);
        Changed();
        FillRound();
    }

    /// <summary>Puts a marker in its building, on the floor: by the building's model and the ground (see InfestationZones.MarkerPlaceIn).</summary>
    bool Stick(ZoneObject marker, ZoneObject building) =>
        InfestationZones.StickToBuilding(marker, building, level.InfestationTriangles(building), level.InfestationGroundAt);

    /// <summary>Defend: puts the objective's marker on its building, where the game's maps have theirs (its player starts stay).</summary>
    void StickMarker(InfestationObjective o, ZoneObject building)
    {
        if (Find(o.Marker) is not { } marker) return;
        if (Stick(marker, building))
        {
            level.InfestationZoneChanged([marker]);
            Say($"The marker {marker.Handle:X8} is now on the building {building.Handle:X8} (in its middle, a metre above its floor), where the objective's icon shows.");
        }
    }

    void AddStarts()
    {
        if (Objective is not { } o || Find(o.Marker) is not { } marker) { Say("Pick an objective in the list first."); return; }
        List<ZoneObject> made;
        try { made = InfestationZones.AddPlayerStarts(level.InfestationZone, marker, 4, level.InfestationTakenHandles()); }
        catch (InvalidOperationException ex) { Say("Player starts couldn't be added: " + ex.Message); return; }
        if (made.Count == 0) { Say("The level has no player start to copy: add one with + first."); return; }
        level.InfestationZoneChanged(made);
        Say($"{made.Count} player starts added round the marker {marker.Handle:X8}.");
        FillRound();
    }

    void SetRepair()
    {
        if (Objective is not { } o) return;
        if (float.TryParse(repair.Text.Trim().TrimEnd('%'), NumberStyles.Float, CultureInfo.InvariantCulture, out float pct) && pct is >= 5 and <= 100)
        {
            float cap = pct / 100f;
            if (Math.Abs(cap - o.RepairCap) > 1e-4f) { o.RepairCap = cap; Changed(); FillRound(); }
        }
        else repair.Text = (o.RepairCap * 100).ToString("0", CultureInfo.InvariantCulture);
    }

    void AddPickedTroop()
    {
        if (RoundToAddTo() is not { } r) return;
        if (level.InfestationPicked is not { } picked || InfestationZones.SpecialTroopKind(picked) == null)
        {
            Say("Pick a monolith's stump (a general_mover of ter_monolith props) or a tentacle (an item of a Tentacle item_type) in the view first. " +
                "Place them with + > FROM THE GAME'S LEVELS.");
            return;
        }
        if (r.SpecialTroops.Contains(picked.Handle)) return;
        if (r.SpecialTroops.Count >= InfestationSetup.MostPerRound) { Say($"At most {InfestationSetup.MostPerRound} special enemies in one area or round."); return; }
        r.SpecialTroops.Add(picked.Handle);
        Changed();
        FillRounds(setup.Rounds.IndexOf(r));
    }

    void RemoveTroop()
    {
        if (Round is not { } r || troops.SelectedIndex < 0 || troops.SelectedIndex >= r.SpecialTroops.Count) return;
        r.SpecialTroops.RemoveAt(troops.SelectedIndex);
        Changed();
        FillRounds(setup.Rounds.IndexOf(r));
    }

    // ---- Monoliths and tentacles, spawn points, leap nodes ---------------------------------------------------------------

    /// <summary>A monolith or tentacle of the game's where the view points; its living parts (the stump, the tentacles) into the area or round picked.</summary>
    void AddFromGame(string rigName)
    {
        if (Round == null && setup.Rounds.Count >= InfestationSetup.MostRounds) { Say("Pick the area or round to add it to."); return; }
        if (level.InfestationAddFromGame(rigName, level.InfestationAimPoint()) is not { } copies) { Say($"No {rigName} added: see the log."); return; }
        if (RoundToAddTo() is not { } r) return;
        var living = copies.Where(c => InfestationZones.SpecialTroopKind(c) != null).ToList();
        int added = 0;
        foreach (ZoneObject troop in living)
        {
            if (r.SpecialTroops.Count >= InfestationSetup.MostPerRound) break;
            if (r.SpecialTroops.Contains(troop.Handle)) continue;
            r.SpecialTroops.Add(troop.Handle);
            added++;
        }
        Changed();
        FillRounds(setup.Rounds.IndexOf(r));
        Say(living.Count == 0
            ? $"Added the game's {rigName}, but nothing of it is a monolith's stump or a tentacle to bring alive."
            : $"Added the game's {rigName}; {added} of its special enemies in {(setup.IsDefend ? "round" : setup.IsExtermination ? "wave" : "area")} {setup.Rounds.IndexOf(r) + 1}. Saving brings its models in.");
    }

    void AddSpawnRing()
    {
        if (!int.TryParse(spawnCount.Text.Trim(), out int count) || count is < 1 or > 64) { Say("Spawn points: 1 to 64."); return; }
        if (!float.TryParse(spawnRadius.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out float radius) || radius is < 2 or > 200) { Say("The ring: 2 to 200 m."); return; }
        ZoneFile zone = level.InfestationZone;
        var markers = setup.Rounds.SelectMany(r => r.Objectives).Select(o => Find(o.Marker)).OfType<ZoneObject>().ToList();
        if (markers.Count == 0) { Say("Add an objective first: the ring goes round the objectives."); return; }
        Vector3 middle = markers.Aggregate(Vector3.Zero, (sum, m) => sum + m.Placement.Position) / markers.Count;
        List<ZoneObject> made;
        try { made = InfestationZones.AddSpawnRing(zone, middle, radius, count, level.InfestationOnGround, level.InfestationTakenHandles()); }
        catch (InvalidOperationException ex) { Say("Spawn points couldn't be added: " + ex.Message); return; }
        level.InfestationZoneChanged(made);
        Say($"{made.Count} enemy spawn points on a ring of {radius:0} m round {Where(middle)}; {zone.Objects.Count(o => o.ClassHash == InfestationZones.SquadSpawnClass)} in all.");
    }

    void AddLeapNodes()
    {
        ZoneFile zone = level.InfestationZone;
        var buildings = zone.Objects.Where(InfestationZones.IsBuilding).ToList();
        if (buildings.Count == 0) { Say("The level has no buildings (rfg_movers with a model) to put leap nodes on."); return; }
        List<ZoneObject> old = InfestationZones.LeapNodesOnBuildings(zone);
        if (old.Count > 0) level.InfestationRemove(old);
        List<ZoneObject> made;
        try { made = InfestationZones.AddLeapNodes(zone, buildings, 800, level.InfestationTakenHandles(), level.InfestationTriangles); }
        catch (InvalidOperationException ex) { Say("Leap nodes couldn't be added: " + ex.Message); return; }
        level.InfestationZoneChanged(made);
        Say(made.Count == 0
            ? $"No leap nodes added{(old.Count > 0 ? $" ({old.Count} old ones taken out)" : "")}: no building has walls 3 m high drawn with its model (models not read yet? try again in a moment)."
            : $"{made.Count} leap nodes on the walls of {made.Select(n => n.Parent).Distinct().Count()} building(s), on their models{(old.Count > 0 ? $" ({old.Count} old ones taken out)" : "")}. Check them in the view.");
    }

    // ---- Weapon spawns ----------------------------------------------------------------------------------------------------

    ZoneObject? WeaponSpawn => weaponSpawns.SelectedItem is ListBoxItem { Tag: ZoneObject spawn } ? spawn : null;

    void FillWeaponSpawns()
    {
        filling = true;
        uint? was = WeaponSpawn?.Handle;
        weaponSpawns.Items.Clear();
        foreach (ZoneObject spawn in level.InfestationZone.Objects.Where(InfestationZones.IsWeaponSpawn))
        {
            int weapons = InfestationZones.WeaponsOf(level.InfestationZone, spawn).Count;
            var item = new ListBoxItem { Content = $"weapon spawn {spawn.Handle:X8} at {Where(spawn.Placement.Position)}: {weapons} weapon(s)", Tag = spawn };
            weaponSpawns.Items.Add(item);
            if (spawn.Handle == was) weaponSpawns.SelectedItem = item;
        }
        if (weaponSpawns.SelectedIndex < 0 && weaponSpawns.Items.Count > 0) weaponSpawns.SelectedIndex = 0;
        filling = false;
        FillSpawnWeapons();
    }

    void FillSpawnWeapons()
    {
        spawnWeapons.Items.Clear();
        if (WeaponSpawn is not { } spawn) return;
        foreach (ZoneObject w in InfestationZones.WeaponsOf(level.InfestationZone, spawn))
        {
            string type = w.Property("weapon_type")?.Text ?? "?";
            int tier = tieredWeapons.FirstOrDefault(t => t.Name.Equals(type, StringComparison.OrdinalIgnoreCase)).Tier;
            spawnWeapons.Items.Add(new ListBoxItem { Content = $"{(tier > 0 ? $"tier {tier}" : "no tier!")}: {type} ({w.Handle:X8})", Tag = w });
        }
    }

    void NewWeaponSpawn()
    {
        ZoneObject? spawn;
        try { spawn = InfestationZones.AddWeaponSpawn(level.InfestationZone, level.InfestationAimPoint(), level.InfestationTakenHandles()); }
        catch (InvalidOperationException ex) { Say("A weapon spawn couldn't be added: " + ex.Message); return; }
        if (spawn == null) { Say("The level has no marker to copy: add a multi_object_marker with + first."); return; }
        level.InfestationZoneChanged([spawn]);
        level.InfestationPick(spawn);
        FillWeaponSpawns();
        weaponSpawns.SelectedIndex = weaponSpawns.Items.Count - 1;
        Say($"A weapon spawn ({spawn.Handle:X8}) at {Where(spawn.Placement.Position)}: add its weapons, each of a different tier.");
    }

    void AddWeapon()
    {
        if (WeaponSpawn is not { } spawn) { Say("Pick a weapon spawn in the list first (or make one)."); return; }
        if (weaponChoice.SelectedIndex < 0 || weaponChoice.SelectedIndex >= tieredWeapons.Count) { Say("Choose a weapon first (weapons.xtbl couldn't be read?)."); return; }
        var (name, tier) = tieredWeapons[weaponChoice.SelectedIndex];
        foreach (ZoneObject w in InfestationZones.WeaponsOf(level.InfestationZone, spawn))
            if (w.Property("weapon_type")?.Text is { } have && tieredWeapons.Any(t => t.Tier == tier && t.Name.Equals(have, StringComparison.OrdinalIgnoreCase)))
            {
                Say($"That weapon spawn has a tier {tier} weapon already ({have}): each of its weapons must be a different tier.");
                return;
            }
        ZoneObject weapon;
        try { weapon = InfestationZones.AddWeapon(level.InfestationZone, spawn, name, level.InfestationTakenHandles()); }
        catch (InvalidOperationException ex) { Say("The weapon couldn't be added: " + ex.Message); return; }
        level.InfestationZoneChanged([weapon]);
        FillWeaponSpawns();
        Say($"{name} (tier {tier}) on weapon spawn {spawn.Handle:X8}.");
    }

    void RemoveWeapon()
    {
        if (spawnWeapons.SelectedItem is not ListBoxItem { Tag: ZoneObject weapon }) { Say("Pick a weapon in the right-hand list first."); return; }
        level.InfestationRemove([weapon]);
        FillWeaponSpawns();
    }

    // ---- Checks -----------------------------------------------------------------------------------------------------------

    List<string> RunChecks()
    {
        var names = tieredWeapons.Select(t => t.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        List<string> found = InfestationZones.Check(level.InfestationZone, setup, level.InfestationNavNearest, names.Count > 0 ? names : null);
        found.Sort((a, b) => (b.StartsWith('!') ? 1 : 0) - (a.StartsWith('!') ? 1 : 0));
        checks.Items.Clear();
        if (found.Count == 0) checks.Items.Add("Nothing found.");
        foreach (string line in found) checks.Items.Add(line);
        status.Text = found.Count == 0 ? "Checks: nothing found." : $"Checks: {found.Count(l => l.StartsWith('!'))} problem(s), {found.Count(l => !l.StartsWith('!'))} piece(s) of advice.";
        return found;
    }

    // ---- Saving and building ---------------------------------------------------------------------------------------------

    void SaveSetup()
    {
        try
        {
            setup.Save(root, level.InfestationLevelName);
            changed = false;
            Title = Title.TrimEnd(' ', '*');
            Say("Setup saved: " + InfestationSetup.FileOf(root, level.InfestationLevelName));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Say("The setup couldn't be saved: " + ex.Message);
        }
    }

    void Build(bool test)
    {
        Workspace workspace = level.InfestationWorkspace;
        string name = level.InfestationLevelName;
        if (setup.Problem() is { } problem) { Say("Not built: " + problem + "."); return; }
        if (LevelExport.OwnArchive(workspace, name) is not { } archive)
        {
            Say($"Not built: {name} isn't one of your levels (New level makes them); the game's own maps keep their scripts.");
            return;
        }
        if (!InfestationGame.IsInfestationLevel(workspace, name))
        {
            Say($"Not built: {name} isn't in Infestation's map list (mp_levels.xtbl). Make Infestation levels with New level.");
            return;
        }
        var log = new List<string>();
        try
        {
            ZoneFile zone = level.InfestationZone;
            byte[] script = InfestationGame.Script(workspace, setup, name);
            log.AddRange(InfestationZones.Apply(zone, setup, script, level.InfestationTakenHandles(), Stick));
            ZoneObject? handler = InfestationScript.GameplayHandler(zone);
            // (the handler, and the Defend markers Apply put on their buildings: drawn again where they are now)
            var redraw = setup.Rounds.SelectMany(r => r.Objectives).Select(o => Find(o.Marker)).OfType<ZoneObject>().ToList();
            if (handler != null) redraw.Add(handler);
            level.InfestationZoneChanged(redraw);
            if (!level.InfestationSave()) { Say("Not built: the level wasn't saved."); return; }

            // The persistent zone, into the level's archive itself.
            string persistentName = "p_" + name + ".rfgzone_pc";
            ZoneFile? old = null;
            try { old = ZoneFile.Read(workspace.Read(archive, persistentName)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException) { }
            ZoneFile persistent = InfestationZones.Persistent(zone, old, out string persistentSaid);
            workspace.WriteIntoOwnArchive(archive, persistentName, persistent.ToBytes());
            log.Add($"{persistentName} written into {Path.GetFileName(archive)}: {persistentSaid}");

            bool tentacles = setup.Rounds.SelectMany(r => r.SpecialTroops).Any(h => Find(h) is { } o && InfestationZones.SpecialTroopKind(o) == "Tentacle");
            log.AddRange(InfestationGame.WriteTables(workspace, name, setup, tentacles));
            setup.Save(root, name);
            changed = false;
            Title = Title.TrimEnd(' ', '*');
        }
        catch (Exception ex) when (ex is InvalidDataException or IOException or InvalidOperationException or UnauthorizedAccessException or KeyNotFoundException)
        {
            Say("Not built: " + ex.Message);
            foreach (string line in log) level.InfestationLog("  " + line);
            return;
        }
        List<string> found = RunChecks();
        int problems = found.Count(l => l.StartsWith('!'));
        Say($"Built ({(setup.IsDefend ? "Defend" : setup.IsExtermination ? "Extermination" : "Survive")}, {setup.Rounds.Count} {(setup.IsDefend ? "round(s)" : setup.IsExtermination ? "wave(s)" : "area(s)")}). " +
            (problems > 0 ? $"The checks found {problems} problem(s): see Checks. " : "") +
            (test ? "Exporting it to user_maps\\projects\\..." : "Export the level (or Build and test) to play it; restart the game for its rows and strings."));
        foreach (string line in log) level.InfestationLog("  " + line);
        foreach (string line in found) level.InfestationLog("  check: " + line);
        if (test) LevelExport.Export(this, workspace, name, level.InfestationLog, toProjects: true);
    }
}
