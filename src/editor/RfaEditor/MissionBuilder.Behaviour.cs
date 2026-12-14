using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// How enemies (and allies) behave: each squad's orders (patrol a route, move somewhere, guard an area, hold, ambush, rush,
// stalk, man a turret), its leash and whether it knows where the player is; and an objective's spawn waves.
sealed partial class MissionBuilder
{
    /// <summary>The squad whose orders are shown (picked in a squads list or in the view): where the view's menu adds route points.</summary>
    SquadPlacement? orderSquad;

    static readonly SquadOrders[] AllOrders = Enum.GetValues<SquadOrders>();

    /// <summary>A squad's orders and what they need: a route, a place, an area; its leash and whether it knows where the player is.</summary>
    void OrdersEditor(StackPanel into, SquadPlacement q, bool ally, Action changed)
    {
        into.Children.Add(Heading("Orders: " + q.Squad));
        var orders = new ComboBox { ItemsSource = AllOrders.Select(SquadOrderNames.Name).ToList(), SelectedIndex = Array.IndexOf(AllOrders, q.Orders) };
        into.Children.Add(Labelled("They", orders));
        var detail = new StackPanel();
        into.Children.Add(detail);

        void Done()
        {
            Changed();
            changed();
            UpdateMarkers();
        }

        void ShowDetail()
        {
            detail.Children.Clear();
            switch (q.Orders)
            {
                case SquadOrders.Default:
                    detail.Children.Add(Note(ally ? "Allies keep with the squad's own orders (Standard): they fight what comes near them."
                                                  : "They come for the player as soon as they spawn (Attack)."));
                    break;
                case SquadOrders.Rush:
                    detail.Children.Add(Note("Straight at the player, as the campaign's aliens charge (Immediate Attack)."));
                    break;
                case SquadOrders.Hold:
                    detail.Children.Add(Note("They stay where they spawn and fight from there (LC Stationary): defenders on a wall, a gun nest."));
                    break;
                case SquadOrders.Ambush:
                    detail.Children.Add(Note("They lie in wait where they spawn and spring out when the player comes near (Ambush Ground)."));
                    break;
                case SquadOrders.Stalk:
                    detail.Children.Add(Note("They hunt the player, keeping out of sight until they strike (Stalk): best for alien squads."));
                    break;
                case SquadOrders.UseTurret:
                    detail.Children.Add(Note("They man the objective's turret nearest them (Use Turret). Add a turret under the objective's vehicles; " +
                                             "it's there from the mission's start, and they go to it when they spawn."));
                    break;
                case SquadOrders.Patrol:
                {
                    var count = new TextBlock { Text = $"{q.Path.Count} point{(q.Path.Count == 1 ? "" : "s")}", VerticalAlignment = VerticalAlignment.Center };
                    detail.Children.Add(Labelled("Route", count));
                    detail.Children.Add(Buttons(
                        MakeButton("+ Point where the view points", (_, _) => { q.Path.Add(CustomMission.Arr(level.MissionAimPoint())); count.Text = $"{q.Path.Count} points"; Done(); }),
                        MakeButton("Remove the last", (_, _) => { if (q.Path.Count == 0) return; q.Path.RemoveAt(q.Path.Count - 1); count.Text = $"{q.Path.Count} points"; Done(); }),
                        MakeButton("Clear", (_, _) => { q.Path.Clear(); count.Text = "0 points"; Done(); })));
                    var loop = new CheckBox { Content = "Walk it again and again (else once)", IsChecked = q.Loop, Margin = new Thickness(0, 3, 0, 3) };
                    loop.Click += (_, _) => { q.Loop = loop.IsChecked == true; Done(); };
                    detail.Children.Add(loop);
                    var ready = new CheckBox { Content = "Weapons out (on alert)", IsChecked = q.WeaponsReady, Margin = new Thickness(0, 3, 0, 3) };
                    ready.Click += (_, _) => { q.WeaponsReady = ready.IsChecked == true; Done(); };
                    detail.Children.Add(ready);
                    detail.Children.Add(Note("They walk the route point to point (over the level's navigation mesh) until they see the player, then fight. " +
                                             "Drag the points in the view; right-click the ground there to add one. The game holds at most " +
                                             $"{SquadPlacement.MostPatrols} patrols at once."));
                    break;
                }
                case SquadOrders.MoveTo:
                case SquadOrders.Guard:
                {
                    var where = new TextBlock { Text = Where(q.GoalPosition), VerticalAlignment = VerticalAlignment.Center };
                    detail.Children.Add(Labelled(q.Orders == SquadOrders.Guard ? "Area's middle" : "Goes to", where));
                    detail.Children.Add(Buttons(
                        MakeButton("Where the view points", (_, _) => { q.GoalPosition = level.MissionAimPoint(); where.Text = Where(q.GoalPosition); Done(); }),
                        MakeButton("At the picked object", (_, _) => { if (Picked() is { } p) { q.GoalPosition = p.Position; where.Text = Where(q.GoalPosition); Done(); } })));
                    if (q.Orders == SquadOrders.Guard)
                    {
                        detail.Children.Add(Labelled("Radius (m)", SizeBox(q.GoalRadius, 2, 60, r => { if (r < 2) return false; q.GoalRadius = r; return true; }, UpdateMarkers)));
                        detail.Children.Add(Note("They hold the area and fight whatever comes into it (Defend, an area the game knows as a bounding box)."));
                    }
                    else
                        detail.Children.Add(Note("They make for the place, fighting on the way (Move Attack), then hold there."));
                    break;
                }
            }
        }

        orders.SelectionChanged += (_, _) =>
        {
            if (orders.SelectedIndex < 0) return;
            SquadOrders chosen = AllOrders[orders.SelectedIndex];
            if (chosen == q.Orders) return;
            q.Orders = chosen;
            // A start for what they need: a route from where they are to where the view points, a place there.
            Vector3 aim = level.MissionAimPoint();
            if (Vector3.Distance(aim, q.At) < 3) aim = q.At + new Vector3(12, 0, 0);
            if (chosen == SquadOrders.Patrol && q.Path.Count < 2) q.Path = [CustomMission.Arr(q.At), CustomMission.Arr(aim)];
            if (chosen is SquadOrders.MoveTo or SquadOrders.Guard && q.GoalPosition == Vector3.Zero) q.GoalPosition = aim;
            ShowDetail();
            Done();
        };
        ShowDetail();

        var leash = new ComboBox
        {
            ItemsSource = SquadOrderNames.Leashes.Select(l => l.Length == 0 ? "Default" : l).ToList(),
            SelectedIndex = Math.Max(0, Array.FindIndex(SquadOrderNames.Leashes, l => l.Equals(q.Leash, StringComparison.OrdinalIgnoreCase))),
        };
        leash.SelectionChanged += (_, _) =>
        {
            string chosen = leash.SelectedIndex > 0 ? SquadOrderNames.Leashes[leash.SelectedIndex] : "";
            if (chosen != q.Leash) { q.Leash = chosen; Done(); }
        };
        into.Children.Add(Labelled("Leash", leash));
        var knows = new CheckBox { Content = "They know where the player is from the start", IsChecked = q.KnowsPlayer, Margin = new Thickness(0, 3, 0, 3) };
        knows.Click += (_, _) => { q.KnowsPlayer = knows.IsChecked == true; Done(); };
        into.Children.Add(knows);
        into.Children.Add(Note("Leash: how far they chase from where their orders keep them (Low stays close, High goes far; Default: none, a closet's High)."));
        into.Children.Add(Labelled("Voice", Choice(q.Voice, PersonaNames(), v => q.Voice = v)));
        into.Children.Add(Note("Voice: the persona they shout and talk with (sf_af_set_voice_persona); empty keeps the squad's own. " +
                               "It's loaded with the mission (added to its personas)."));
        SquadExtras(into, q, Done);
    }

    /// <summary>An objective's spawn waves (Kill squads, Hold out): on or off, and each wave's trigger, points and delays.</summary>
    void WavesEditor(StackPanel part, MissionObjective o, Action refreshList)
    {
        part.Children.Add(Heading("Waves", "Waves"));
        var on = new CheckBox { Content = "The squads come in waves (the game's spawn waves)", IsChecked = o.Waves.Count > 0, Margin = new Thickness(0, 3, 0, 3) };
        var table = new StackPanel();
        part.Children.Add(on);
        part.Children.Add(table);

        void Fill()
        {
            table.Children.Clear();
            if (o.Waves.Count == 0) return;
            var header = new Grid { Margin = new Thickness(0, 4, 0, 2) };
            string[] titles = ["Wave", "Comes at", "Points", "Delay from", "to (s)"];
            for (int c = 0; c < titles.Length; c++)
            {
                header.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(c == 0 ? 50 : 80) });
                var t = new TextBlock { Text = titles[c], Opacity = 0.75 };
                Grid.SetColumn(t, c);
                header.Children.Add(t);
            }
            table.Children.Add(header);
            for (int i = 0; i < o.Waves.Count; i++)
            {
                SpawnWave w = o.Waves[i];
                var row = new Grid { Margin = new Thickness(0, 1, 0, 1) };
                for (int c = 0; c < 5; c++) row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(c == 0 ? 50 : 80) });
                void Put(int column, FrameworkElement e) { Grid.SetColumn(e, column); e.Margin = new Thickness(0, 0, 6, 0); row.Children.Add(e); }
                Put(0, new TextBlock { Text = (i + 1).ToString(), VerticalAlignment = VerticalAlignment.Center });
                Put(1, NumberBox(w.Trigger, v => { if (v < 0) return false; w.Trigger = (int)v; return true; }));
                Put(2, NumberBox(w.Points, v => { if (v < 1) return false; w.Points = (int)v; return true; }));
                Put(3, NumberBox(w.MinDelay, v => { if (v < 0) return false; w.MinDelay = v; if (w.MaxDelay < v) w.MaxDelay = v; return true; }));
                Put(4, NumberBox(w.MaxDelay, v => { if (v < w.MinDelay) return false; w.MaxDelay = v; return true; }));
                table.Children.Add(row);
            }
            table.Children.Add(Buttons(
                MakeButton("+ Wave", (_, _) =>
                {
                    if (o.Waves.Count >= SpawnWave.MostWaves) { MessageBox.Show(Host, $"At most {SpawnWave.MostWaves} waves.", "Missions"); return; }
                    SpawnWave last = o.Waves[^1];
                    o.Waves.Add(new SpawnWave { Trigger = last.Trigger, Points = last.Points + 2, MinDelay = last.MinDelay, MaxDelay = last.MaxDelay });
                    Changed(); refreshList(); RefreshMissionRow(); Fill();
                }),
                MakeButton("Remove the last", (_, _) =>
                {
                    if (o.Waves.Count <= 1) return;
                    o.Waves.RemoveAt(o.Waves.Count - 1);
                    Changed(); refreshList(); RefreshMissionRow(); Fill();
                })));
            table.Children.Add(Note("A wave comes once what's left of the squads is worth its \"comes at\" or less, and spawns squads worth its points, " +
                                    "one every few seconds (from the squads above, picked by the game). Most squads are worth 2 points, heavier ones 4 " +
                                    "(squads.xtbl squad_value). " +
                                    (o.Kind == ObjectiveKind.KillSquads ? "Done once the last wave has come and none are left." : "The waves stop when the countdown runs out.") +
                                    " Their orders: the squads' own (Default rushes the player)."));
        }

        on.Click += (_, _) =>
        {
            if (on.IsChecked == true && o.Waves.Count == 0)
                for (int w = 0; w < 3; w++) o.Waves.Add(new SpawnWave());
            else if (on.IsChecked != true) o.Waves.Clear();
            Changed(); refreshList(); RefreshMissionRow(); Fill();
        };
        Fill();
    }

    /// <summary>
    /// An area's shape: a sphere (its radius, at least <paramref name="leastRadius"/>) or a box (width across, depth along its
    /// facing, height from a metre under its middle, and facing; turned in the view with the turn tool too).
    /// </summary>
    void ShapeEditor(Panel into, RegionShape shape, Func<float> radius, Action<float> setRadius, float leastRadius, Action changed)
    {
        var kind = new ComboBox { Items = { "Sphere", "Box" }, SelectedIndex = shape.Box ? 1 : 0, Width = 120, HorizontalAlignment = HorizontalAlignment.Left };
        into.Children.Add(Labelled("Shape", kind));
        var sizes = new StackPanel();
        into.Children.Add(sizes);
        void Fill()
        {
            sizes.Children.Clear();
            if (!shape.Box)
            {
                sizes.Children.Add(Labelled("Radius (m)", SizeBox(radius(), leastRadius, MathF.Max(leastRadius * 4, 100), r => { if (r < leastRadius) return false; setRadius(r); return true; }, changed)));
                return;
            }
            sizes.Children.Add(Labelled("Width (m)", SizeBox(shape.Width, 0.5f, 200, v => { if (v < 0.5f) return false; shape.Width = v; return true; }, changed)));
            sizes.Children.Add(Labelled("Depth (m)", SizeBox(shape.Depth, 0.5f, 200, v => { if (v < 0.5f) return false; shape.Depth = v; return true; }, changed)));
            sizes.Children.Add(Labelled("Height (m)", SizeBox(shape.Height, 1, 100, v => { if (v < 1) return false; shape.Height = v; return true; }, changed)));
            sizes.Children.Add(Labelled("Facing (degrees)", NumberBox(shape.Facing, v => { shape.Facing = v; return true; }, changed)));
            sizes.Children.Add(Note("Width across, depth along its facing; from a metre under its middle up to its height. Turn it in the view with the turn tool (E)."));
        }
        kind.SelectionChanged += (_, _) =>
        {
            bool box = kind.SelectedIndex == 1;
            if (box == shape.Box) return;
            shape.Box = box;
            if (box) shape.Width = shape.Depth = MathF.Max(1, radius() * 2);  // the box the sphere fitted in
            else setRadius(MathF.Max(leastRadius, MathF.Max(shape.Width, shape.Depth) / 2));
            Changed();
            changed();
            Fill();
        };
        Fill();
    }
}
