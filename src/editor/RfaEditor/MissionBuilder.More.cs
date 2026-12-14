using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// What the game's script functions give a mission beyond the builder's first set (the state machine and XTBL dive): side
// objectives and HUD counters, salvage and kill counts, more things to wait for and do in scripted events (delays,
// banners, the HUD, fades, cutscenes, map markers, the GPS, ending the mission, the player's settings, lights, fog, wind,
// music, objects moved and pushed, rewards, flags), squads' and vehicles' set-ups, and briefing and debriefing screens.
sealed partial class MissionBuilder
{
    IReadOnlyList<string> ScriptChoices(string function, int parameter, string name)
    {
        try { return level.MissionChoices(function, parameter, name); } catch (Exception) { return []; }
    }

    CheckBox Check(string text, bool value, Action<bool> take, Action? after = null)
    {
        var box = new CheckBox { Content = text, IsChecked = value, Margin = new Thickness(0, 3, 0, 3) };
        box.Click += (_, _) => { take(box.IsChecked == true); Changed(); after?.Invoke(); };
        return box;
    }

    TextBox TextField(string value, Action<string> take, Action? after = null)
    {
        var box = new TextBox { Text = value };
        string had = value;
        box.LostFocus += (_, _) => { if (box.Text != had) { had = box.Text; take(box.Text); Changed(); after?.Invoke(); } };
        return box;
    }

    // ---- Objectives ---------------------------------------------------------------------------------

    /// <summary>The objective's kinds of this file's (salvage, kill counts), and what any objective takes: a side objective, a counter.</summary>
    void ObjectiveExtras(StackPanel part, MissionObjective o, Action refreshList)
    {
        switch (o.Kind)
        {
            case ObjectiveKind.CollectSalvage:
                part.Children.Add(Labelled("Salvage", NumberBox(o.Count, v => { if (v < 1) return false; o.Count = (int)v; return true; }, refreshList)));
                part.Children.Add(Note("Done once the player has at least this much salvage (what they had at the start counts)."));
                break;
            case ObjectiveKind.KillCount:
                part.Children.Add(Labelled("Kills", NumberBox(o.Count, v => { if (v is < 1 or > MissionObjective.MostKills) return false; o.Count = (int)v; return true; }, refreshList)));
                part.Children.Add(Note("Done once this many of its squads' people (below; and its events' reinforcements) are dead, by anyone: worked out each frame " +
                                       "from how many are alive. The level's own people don't count."));
                break;
        }
        part.Children.Add(Check("Side objective: it runs beside the mission (the next objective starts at once); failing it only takes it off the HUD",
                                o.Optional, v => o.Optional = v, refreshList));
        if (o.TakesCounter)
        {
            part.Children.Add(Check("A counter on the HUD (x of y)", o.ShowCounter, v => o.ShowCounter = v, refreshList));
            part.Children.Add(Labelled("Counter's line", TextField(o.CounterText, v => o.CounterText = v)));
            part.Children.Add(Note("The gameplay GUI's \"x of y\" widget (as the game's challenges), counting squads killed, vehicles destroyed or kills; " +
                                   "empty line: the HUD line's."));
        }
    }

    // ---- Events -------------------------------------------------------------------------------------

    /// <summary>The names of every "when" (EventWhen's order).</summary>
    static readonly string[] WhenNames =
    [
        "When the objective starts", "A while after it starts", "When the player reaches an area", "When the objective is done",
        "When the player leaves an area", "When an enemy gets into an area", "When an ally gets to an area",
        "When a button is pressed", "When the player is attacked", "When the player is out of combat", "When the player picks up a weapon",
        "When the player has some salvage", "When some of its squads' people are dead", "When a vehicle is damaged", "When the player gets in a vehicle",
        "When the player looks at a place", "By chance", "When the player uses the magnet gun", "When a flag is set",
    ];

    /// <summary>An event's "when" of this file's: its fields.</summary>
    void WhenExtras(StackPanel into, MissionEvent ev, Action refresh)
    {
        switch (ev.When)
        {
            case EventWhen.ButtonPressed:
            {
                var button = new ComboBox { ItemsSource = EventButtons.Names, SelectedIndex = Math.Clamp(ev.Button, 0, EventButtons.Names.Length - 1), Width = 220, HorizontalAlignment = HorizontalAlignment.Left };
                button.SelectionChanged += (_, _) => { if (button.SelectedIndex >= 0 && button.SelectedIndex != ev.Button) { ev.Button = button.SelectedIndex; Changed(); refresh(); } };
                into.Children.Add(Labelled("Button", button));
                into.Children.Add(Note("The game's pad buttons (ec_control_button_triggered); on a keyboard, the key bound to the same action."));
                break;
            }
            case EventWhen.WeaponPickedUp:
                into.Children.Add(Labelled("Weapon", Choice(ev.Name, ScriptChoices("sf_pf_give_player_weapon", 0, "Weapon Name"), v => { ev.Name = v; refresh(); })));
                break;
            case EventWhen.SalvageReached:
                into.Children.Add(Labelled("Salvage", NumberBox(ev.Count, v => { if (v < 1) return false; ev.Count = (int)v; return true; }, refresh)));
                break;
            case EventWhen.PlayerKills:
                into.Children.Add(Labelled("Kills", NumberBox(ev.Count, v => { if (v is < 1 or > MissionObjective.MostKills) return false; ev.Count = (int)v; return true; }, refresh)));
                into.Children.Add(Note("Kills of the objective's squads and its events' reinforcements, from when the objective starts."));
                break;
            case EventWhen.VehicleDamaged:
            case EventWhen.VehicleEntered:
                into.Children.Add(Labelled("Vehicle (1 = first)", NumberBox(ev.Vehicle + 1, v => { if (v < 1) return false; ev.Vehicle = (int)v - 1; return true; }, refresh)));
                if (ev.When == EventWhen.VehicleDamaged)
                    into.Children.Add(Labelled("Damaged (%)", NumberBox(ev.Percent, v => { if (v is <= 0 or > 100) return false; ev.Percent = v; return true; }, refresh)));
                into.Children.Add(Note("One of this objective's vehicles (its Vehicles list)."));
                break;
            case EventWhen.LooksAt:
            {
                var where = new TextBlock { Text = Where(ev.AreaPosition), VerticalAlignment = VerticalAlignment.Center };
                into.Children.Add(Labelled("Place", where));
                into.Children.Add(Buttons(
                    MakeButton("Where the view points", (_, _) => { ev.AreaPosition = level.MissionAimPoint(); where.Text = Where(ev.AreaPosition); Changed(); UpdateMarkers(); }),
                    MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { ev.AreaPosition = p.Position; where.Text = Where(ev.AreaPosition); Changed(); UpdateMarkers(); } })));
                into.Children.Add(Note("Happens when the camera looks straight at it (within a few degrees), from anywhere."));
                break;
            }
            case EventWhen.Chance:
                into.Children.Add(Labelled("One in", NumberBox(ev.Count, v => { if (v < 2) return false; ev.Count = (int)v; return true; }, refresh)));
                into.Children.Add(Labelled("Tried every (s)", NumberBox(ev.Seconds, v => { if (v < 0.5f) return false; ev.Seconds = v; return true; }, refresh)));
                break;
            case EventWhen.FlagSet:
                into.Children.Add(Labelled("Flag", TextField(ev.Name, v => ev.Name = v.Trim(), refresh)));
                into.Children.Add(Note("Another event (of any objective) sets it with \"Set a flag\": one event can start others."));
                break;
            case EventWhen.PlayerUnderAttack:
            case EventWhen.PlayerOutOfCombat:
            case EventWhen.MagnetUsed:
                into.Children.Add(Note("Once the objective has started."));
                break;
        }
    }

    // ---- Actions ------------------------------------------------------------------------------------

    static string? MoreActionName(EventActionKind kind) => kind switch
    {
        EventActionKind.Banner => "Banner",
        EventActionKind.Hud => "Hide or show the HUD",
        EventActionKind.Fade => "Fade out or in",
        EventActionKind.Cutscene => "Cutscene (camera shots)",
        EventActionKind.MapMarker => "Mark on the map",
        EventActionKind.Gps => "GPS route",
        EventActionKind.EndMission => "End the mission",
        EventActionKind.PlayerSetting => "Player setting",
        EventActionKind.UnlockWeapon => "Unlock a weapon",
        EventActionKind.Lights => "Lights",
        EventActionKind.Fog => "Fog",
        EventActionKind.Wind => "Wind",
        EventActionKind.MusicSwitch => "Music switch",
        EventActionKind.MusicEvent => "Music event",
        EventActionKind.CombatMusic => "Combat music",
        EventActionKind.MoveObjects => "Move objects",
        EventActionKind.DamageObjects => "Damage objects",
        EventActionKind.PushObjects => "Push objects",
        EventActionKind.ShowObjects => "Hide or show objects",
        EventActionKind.RestoreObjects => "Bring objects back",
        EventActionKind.Shapecutter => "Break things (shapecutter)",
        EventActionKind.GiveSalvage => "Give salvage",
        EventActionKind.DropItem => "Drop an item",
        EventActionKind.Achievement => "Achievement",
        EventActionKind.AudioLog => "Audio log",
        EventActionKind.SetFlag => "Set a flag",
        EventActionKind.SquadSetting => "The objective's squads",
        _ => null,
    };

    /// <summary>Where a new action of a kind starts (its defaults).</summary>
    void NewActionDefaults(EventAction a)
    {
        switch (a.Kind)
        {
            case EventActionKind.Banner: a.Seconds = 4; break;
            case EventActionKind.Fade: a.Seconds = 1; a.On = false; break;
            case EventActionKind.Hud: a.On = false; break;
            case EventActionKind.PlayerSetting: a.Name = PlayerSettings.All[0].Key; break;
            case EventActionKind.SquadSetting: a.Name = SquadSettings.All[0].Key; break;
            case EventActionKind.Fog: a.Amount = 0.02f; break;
            case EventActionKind.Wind: a.Amount = 10; break;
            case EventActionKind.DamageObjects: a.Amount = 500; break;
            case EventActionKind.PushObjects: a.Amount = 5000; break;
            case EventActionKind.Shapecutter: a.Amount = 4; break;
            case EventActionKind.GiveSalvage: a.Amount = 500; break;
            case EventActionKind.Cutscene:
            {
                Vector3 eye = level.MissionEyePoint(), at = level.MissionAimPoint();
                a.Shots.Add(new CameraShot { FromPosition = eye, ToPosition = eye, LookFromPosition = at, LookToPosition = at });
                break;
            }
        }
    }

    /// <summary>An action's fields of this file's kinds, and every action's delay.</summary>
    void ActionExtras(StackPanel part, EventAction a, Action refresh)
    {
        string? onText = a.Kind switch
        {
            EventActionKind.Hud => "Shown (off: hidden)",
            EventActionKind.Fade => "Fade in (off: fade out to black)",
            EventActionKind.MapMarker => "Marked (off: the marks taken off)",
            EventActionKind.Gps => "On (off: the routes of the mission's GPS actions taken off)",
            EventActionKind.EndMission => "Complete (off: failed)",
            EventActionKind.PlayerSetting => "On",
            EventActionKind.Lights => "On (off: the lights switched off)",
            EventActionKind.CombatMusic => "Held on (off: back to normal)",
            EventActionKind.ShowObjects => "Shown (off: hidden)",
            EventActionKind.SquadSetting when !SquadSettings.Once(a.Name) => "On",
            _ => null,
        };

        switch (a.Kind)
        {
            case EventActionKind.Banner:
                part.Children.Add(Labelled("Text", TextField(a.Text, v => a.Text = v, refresh)));
                part.Children.Add(Labelled("Shows (s)", NumberBox(a.Seconds, t => { if (t < 0.1f) return false; a.Seconds = t; return true; })));
                part.Children.Add(Note("The gameplay GUI's banner across the top of the HUD."));
                break;
            case EventActionKind.Fade:
                part.Children.Add(Labelled("Over (s)", NumberBox(a.Seconds, t => { if (t < 0.1f) return false; a.Seconds = t; return true; }, refresh)));
                break;
            case EventActionKind.Cutscene:
                ShotsEditor(part, a, refresh);
                break;
            case EventActionKind.EndMission:
                part.Children.Add(Labelled("Why (failed)", TextField(a.Text, v => a.Text = v, refresh)));
                part.Children.Add(Note($"Complete: as the last objective's end (the debriefing, MISSION COMPLETE). Failed: MISSION FAILED with this line " +
                                       $"(at most {MissionLayer.MostReason} letters, in capitals; empty: none)."));
                break;
            case EventActionKind.PlayerSetting:
            {
                var setting = new ComboBox { ItemsSource = PlayerSettings.All.Select(x => x.Label).ToList(), SelectedIndex = Math.Max(0, Array.FindIndex(PlayerSettings.All, x => x.Key == a.Name)) };
                setting.SelectionChanged += (_, _) => { if (setting.SelectedIndex >= 0 && PlayerSettings.All[setting.SelectedIndex].Key != a.Name) { a.Name = PlayerSettings.All[setting.SelectedIndex].Key; Changed(); refresh(); } };
                part.Children.Add(Labelled("Setting", setting));
                part.Children.Add(Note("Settings stay as set until changed again (put them back in a later event, or at the mission's end)."));
                break;
            }
            case EventActionKind.SquadSetting:
            {
                var setting = new ComboBox { ItemsSource = SquadSettings.All.Select(x => x.Label).ToList(), SelectedIndex = Math.Max(0, Array.FindIndex(SquadSettings.All, x => x.Key == a.Name)) };
                setting.SelectionChanged += (_, _) =>
                {
                    if (setting.SelectedIndex < 0 || SquadSettings.All[setting.SelectedIndex].Key == a.Name) return;
                    a.Name = SquadSettings.All[setting.SelectedIndex].Key; Changed(); refresh(); ShowAction(part, a, refresh);
                };
                part.Children.Add(Labelled("Setting", setting));
                part.Children.Add(Note("Every squad of this objective (the ones it's about, attackers and allies). Squads spawn a moment after the objective starts, "+
                                       "and far-off ones are only simulated: at the objective's start, give it a delay of 3 s or more."));
                break;
            }
            case EventActionKind.UnlockWeapon:
                part.Children.Add(Labelled("Weapon", Choice(a.Name, ScriptChoices("sf_pf_player_unlock_weapon", 0, "Weapon Name"), v => { a.Name = v; refresh(); })));
                break;
            case EventActionKind.Lights:
                part.Children.Add(Check("Change their colour", a.SetsColor, v => a.SetsColor = v, () => { refresh(); ShowAction(part, a, refresh); }));
                if (a.SetsColor) part.Children.Add(Labelled("Colour (R, G, B)", ColorBox(a)));
                part.Children.Add(Check("Change their brightness", a.SetsAmount, v => a.SetsAmount = v, () => { refresh(); ShowAction(part, a, refresh); }));
                if (a.SetsAmount) part.Children.Add(Labelled("Brightness", NumberBox(a.Amount, v => { if (v < 0) return false; a.Amount = v; return true; })));
                break;
            case EventActionKind.Fog:
                part.Children.Add(Labelled("Density", NumberBox(a.Amount, v => { if (v < 0) return false; a.Amount = v; return true; }, refresh)));
                part.Children.Add(Check("Change its colour", a.SetsColor, v => a.SetsColor = v, () => { refresh(); ShowAction(part, a, refresh); }));
                if (a.SetsColor) part.Children.Add(Labelled("Colour (R, G, B)", ColorBox(a)));
                part.Children.Add(Note("The time of day's fog (sf_ff_tod_set_density): the campaign's are about 0.001 to 0.05."));
                break;
            case EventActionKind.Wind:
                part.Children.Add(Labelled("Towards (degrees)", NumberBox(a.Facing, v => { a.Facing = v; return true; }, refresh)));
                part.Children.Add(Labelled("Speed", NumberBox(a.Amount, v => { if (v < 0) return false; a.Amount = v; return true; }, refresh)));
                break;
            case EventActionKind.MusicSwitch:
                part.Children.Add(Labelled("Switch", Choice(a.Name, ScriptChoices("sf_audio_set_music_switch", 0, "Switch String"), v => { a.Name = v; refresh(); })));
                break;
            case EventActionKind.MusicEvent:
                part.Children.Add(Labelled("Event", Choice(a.Name, ScriptChoices("sf_audio_post_music_event", 0, "Event Name"), v => { a.Name = v; refresh(); })));
                break;
            case EventActionKind.MoveObjects:
                part.Children.Add(Note("Each object is put at the place below (sf_of_warp_to_position)."));
                break;
            case EventActionKind.DamageObjects:
                part.Children.Add(Labelled("Hit points", NumberBox(a.Amount, v => { if (v < 0) return false; a.Amount = v; return true; }, refresh)));
                break;
            case EventActionKind.PushObjects:
                part.Children.Add(Labelled("Towards (degrees)", NumberBox(a.Facing, v => { a.Facing = v; return true; })));
                part.Children.Add(Labelled("Up (degrees)", NumberBox(a.Pitch, v => { if (v is < -90 or > 90) return false; a.Pitch = v; return true; })));
                part.Children.Add(Labelled("Force", NumberBox(a.Amount, v => { if (v < 0) return false; a.Amount = v; return true; }, refresh)));
                part.Children.Add(Note("A physics impulse: loose objects and debris fly; heavy ones need a lot."));
                break;
            case EventActionKind.Shapecutter:
                part.Children.Add(Labelled("Radius (m)", NumberBox(a.Amount, v => { if (v is < 0.5f or > 50) return false; a.Amount = v; return true; }, refresh)));
                part.Children.Add(Note("Everything destructible in the sphere is broken off, as a big hit would."));
                break;
            case EventActionKind.GiveSalvage:
                part.Children.Add(Labelled("Salvage", NumberBox(a.Amount, v => { if (v < 1) return false; a.Amount = v; return true; }, refresh)));
                break;
            case EventActionKind.DropItem:
                part.Children.Add(Labelled("Item", Choice(a.Name, ScriptChoices("sf_item_drop", 0, "item_type"), v => { a.Name = v; refresh(); })));
                part.Children.Add(Labelled("Facing (degrees)", NumberBox(a.Facing, f => { a.Facing = f; return true; })));
                break;
            case EventActionKind.Achievement:
                part.Children.Add(Labelled("Achievement", Choice(a.Name, GameNames("achievements.xtbl", "Achievement"), v => { a.Name = v; refresh(); })));
                break;
            case EventActionKind.AudioLog:
                part.Children.Add(Labelled("Audio log", Choice(a.Name, ScriptChoices("sf_unlock_audio_log", 0, "Audio Log Name"), v => { a.Name = v; refresh(); })));
                break;
            case EventActionKind.SetFlag:
                part.Children.Add(Labelled("Flag", TextField(a.Name, v => a.Name = v.Trim(), refresh)));
                part.Children.Add(Note("Events waiting for this flag (\"When a flag is set\") happen."));
                break;
            case EventActionKind.Gps when a.On:
                part.Children.Add(Note("The GPS's route to the place below."));
                break;
        }

        if (onText != null)
            part.Children.Add(Check(onText, a.On, v => a.On = v, () => { refresh(); UpdateMarkers(); ShowAction(part, a, refresh); }));
        if (a.HasObjects && a.Kind != EventActionKind.RemoveObjects) ObjectsList(part, a, refresh);

        part.Children.Add(Labelled("Delay (s)", NumberBox(a.Delay, v => { if (v < 0) return false; a.Delay = v; return true; }, refresh)));
        part.Children.Add(Note("0: with the action before it. Otherwise it, and the actions after it, wait this long after the one before."));
    }

    TextBox ColorBox(EventAction a)
    {
        string Text() => string.Join(", ", a.Color.Select(c => c.ToString("0.##", System.Globalization.CultureInfo.InvariantCulture)));
        var box = new TextBox { Text = Text(), Width = 160, HorizontalAlignment = HorizontalAlignment.Left };
        box.LostFocus += (_, _) =>
        {
            float?[] parts = box.Text.Split(',', ' ', ';').Where(x => x.Trim().Length > 0).Select(x => ParseNumber(x)).ToArray();
            if (parts.Length == 3 && parts.All(x => x is >= 0 and <= 10)) { a.Color = [parts[0]!.Value, parts[1]!.Value, parts[2]!.Value]; Changed(); }
            box.Text = Text();
        };
        return box;
    }

    /// <summary>The objects of the level an action works on: add the picked one, take one off.</summary>
    void ObjectsList(StackPanel part, EventAction a, Action refresh)
    {
        var list = new ListBox { MinHeight = 40, MaxHeight = 110 };
        void Fill()
        {
            list.Items.Clear();
            foreach (LevelObject g in a.Objects) list.Items.Add(g);
            UpdateMarkers();
        }
        Fill();
        part.Children.Add(Labelled(a.Kind == EventActionKind.Lights ? "Lights" : "Objects", list));
        part.Children.Add(Buttons(
            MakeButton("Add the picked object", (_, _) =>
            {
                if (Picked() is not { } p || a.Objects.Any(g => g.Handle == p.Handle)) return;
                a.Objects.Add(new LevelObject { Handle = p.Handle, Number = p.Number, Class = p.Class, Label = p.Label, Position = CustomMission.Arr(p.Position) });
                Changed(); Fill(); refresh();
            }),
            MakeButton("Take it off the list", (_, _) =>
            {
                if (list.SelectedItem is LevelObject g) { a.Objects.Remove(g); Changed(); Fill(); refresh(); }
            })));
    }

    /// <summary>A cutscene's shots: the picked one's places (from the view), whether it moves, and its seconds; "Look through it" puts the view there.</summary>
    void ShotsEditor(StackPanel part, EventAction a, Action refresh)
    {
        var shots = new ListBox { MinHeight = 40, MaxHeight = 110 };
        var picked = new StackPanel();
        void Fill(CameraShot? keep)
        {
            shots.Items.Clear();
            foreach (CameraShot s in a.Shots) shots.Items.Add(s);
            if (keep != null) shots.SelectedItem = keep;
            else if (shots.Items.Count > 0) shots.SelectedIndex = 0;
            UpdateMarkers();
        }
        void ShowShot()
        {
            picked.Children.Clear();
            if (shots.SelectedItem is not CameraShot s) return;
            var from = new TextBlock { Text = $"{Where(s.FromPosition)} looking at {Where(s.LookFromPosition)}", TextWrapping = TextWrapping.Wrap };
            picked.Children.Add(Labelled(s.Moves ? "Starts" : "Camera", from));
            picked.Children.Add(Buttons(
                MakeButton(s.Moves ? "Start: as the view is" : "As the view is", (_, _) =>
                {
                    s.FromPosition = level.MissionEyePoint(); s.LookFromPosition = level.MissionAimPoint();
                    Changed(); shots.Items.Refresh(); refresh(); ShowShot(); UpdateMarkers();
                }),
                MakeButton("Look through it", (_, _) => level.MissionViewFrom(s.FromPosition, s.LookFromPosition))));
            picked.Children.Add(Check("It moves (to a second place, looking at a second point)", s.Moves, v =>
            {
                s.Moves = v;
                if (v && s.ToPosition == Vector3.Zero) { s.ToPosition = s.FromPosition; s.LookToPosition = s.LookFromPosition; }
            }, () => { shots.Items.Refresh(); refresh(); ShowShot(); UpdateMarkers(); }));
            if (s.Moves)
            {
                var to = new TextBlock { Text = $"{Where(s.ToPosition)} looking at {Where(s.LookToPosition)}", TextWrapping = TextWrapping.Wrap };
                picked.Children.Add(Labelled("Ends", to));
                picked.Children.Add(Buttons(
                    MakeButton("End: as the view is", (_, _) =>
                    {
                        s.ToPosition = level.MissionEyePoint(); s.LookToPosition = level.MissionAimPoint();
                        Changed(); refresh(); ShowShot(); UpdateMarkers();
                    }),
                    MakeButton("Look through it", (_, _) => level.MissionViewFrom(s.ToPosition, s.LookToPosition))));
            }
            picked.Children.Add(Labelled("Seconds", NumberBox(s.Seconds, v => { if (v < 0.5f) return false; s.Seconds = v; return true; }, () => { shots.Items.Refresh(); refresh(); })));
        }
        shots.SelectionChanged += (_, _) => ShowShot();
        part.Children.Add(Labelled("Shots", shots));
        part.Children.Add(Buttons(
            MakeButton("+ Shot from the view", (_, _) =>
            {
                if (a.Shots.Count >= 12) return;
                Vector3 eye = level.MissionEyePoint(), at = level.MissionAimPoint();
                var s = new CameraShot { FromPosition = eye, ToPosition = eye, LookFromPosition = at, LookToPosition = at };
                a.Shots.Add(s); Changed(); Fill(s); refresh();
            }),
            MakeButton("Up", (_, _) =>
            {
                if (shots.SelectedItem is not CameraShot s) return;
                int at = a.Shots.IndexOf(s);
                if (at <= 0) return;
                (a.Shots[at - 1], a.Shots[at]) = (a.Shots[at], a.Shots[at - 1]);
                Changed(); Fill(s); refresh();
            }),
            MakeButton("Remove", (_, _) =>
            {
                if (shots.SelectedItem is CameraShot s) { a.Shots.Remove(s); Changed(); Fill(null); refresh(); }
            })));
        part.Children.Add(picked);
        part.Children.Add(Note("Fly the view to where the camera should be, looking at what it should see, and take it. While it runs the player's " +
                               "controls are off (the HUD stays; add \"Hide or show the HUD\" around it if wanted); the event's radio lines and conversations come after it."));
        Fill(null);
    }

    // ---- Squads and vehicles ------------------------------------------------------------------------

    /// <summary>A squad's weapon and what it is set up with once spawned.</summary>
    void SquadExtras(StackPanel into, SquadPlacement q, Action done)
    {
        into.Children.Add(Labelled("Weapon", Choice(q.Weapon, ScriptChoices("sf_af_give_weapon", 1, "Weapon name"), v => { q.Weapon = v; done(); })));
        into.Children.Add(Check("Perfect aim at the player", q.PerfectAim, v => q.PerfectAim = v, done));
        into.Children.Add(Check("They ignore the player", q.IgnorePlayer, v => q.IgnorePlayer = v, done));
        into.Children.Add(Check("They can't be killed (while the mission is on)", q.Invulnerable, v => q.Invulnerable = v, done));
    }

    /// <summary>A vehicle's set-up once it's there (vehicles only: walkers, flyers, LAVs, tanks).</summary>
    void VehicleExtras(Panel into, VehiclePlacement v, Action changed)
    {
        if (v.Kind != VehicleKind.Vehicle) return;
        into.Children.Add(Check("It never dies (beaten down to 1 hit point, not destroyed)", v.NeverDies, x => v.NeverDies = x, changed));
        into.Children.Add(Labelled("Health at the start (%)", NumberBox(v.Health, x => { if (x is <= 0 or > 100) return false; v.Health = x; return true; }, changed)));
        var lights = new ComboBox { Items = { "As the game decides", "On", "Off" }, SelectedIndex = v.Headlights switch { "on" => 1, "off" => 2, _ => 0 }, Width = 180, HorizontalAlignment = HorizontalAlignment.Left };
        lights.SelectionChanged += (_, _) =>
        {
            string chosen = lights.SelectedIndex switch { 1 => "on", 2 => "off", _ => "" };
            if (chosen != v.Headlights) { v.Headlights = chosen; Changed(); changed(); }
        };
        into.Children.Add(Labelled("Headlights", lights));
        into.Children.Add(Check("Held where it is", v.Locked, x => v.Locked = x, changed));
        into.Children.Add(Check("Not for the player (can't get in)", v.NoPlayer, x => v.NoPlayer = x, changed));
        into.Children.Add(Check("Can't be pushed about (infinite mass)", v.Immovable, x => v.Immovable = x, changed));
    }

    // ---- Briefing and debriefing ----------------------------------------------------------------------

    void ScreensEditor(StackPanel part, CustomMission m)
    {
        part.Children.Add(Heading("Briefing and debriefing", "Briefing"));
        part.Children.Add(Note("Screens at the mission's start and when it's complete: the player held still, the title in " +
                               "the HUD's banner and the lines in its message box one after another. Leave them empty for none."));
        ScreenEditor(part, "Briefing (as it starts)", m.Briefing);
        ScreenEditor(part, "Debriefing (once it's complete)", m.Debriefing);
    }

    void ScreenEditor(StackPanel part, string title, MissionScreen screen)
    {
        part.Children.Add(new TextBlock { Text = title, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 8, 0, 2) });
        part.Children.Add(Labelled("Title", TextField(screen.Title, v => screen.Title = v.Trim(), RefreshMissionRow)));
        var lines = new TextBox { Text = string.Join(Environment.NewLine, screen.Lines), AcceptsReturn = true, TextWrapping = TextWrapping.Wrap, MinHeight = 70 };
        lines.LostFocus += (_, _) =>
        {
            var now = lines.Text.Split('\n').Select(l => l.TrimEnd('\r')).Where(l => l.Trim().Length > 0).ToList();
            if (now.SequenceEqual(screen.Lines)) return;
            screen.Lines = now; Changed();
        };
        part.Children.Add(Labelled("Lines (one each)", lines));
        part.Children.Add(Check("Each line until a button is pressed", screen.WaitForButton, v => screen.WaitForButton = v));
        part.Children.Add(Labelled("Else, all for (s)", NumberBox(screen.Seconds, v => { if (v < 1) return false; screen.Seconds = v; return true; })));
    }
}
