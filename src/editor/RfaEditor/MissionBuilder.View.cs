using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using RfaFormats.Missions;

namespace RfaEditor;

// The mission's places in the level's view: drawn with their models (squads' leaders, givers, vehicles, exos, turrets, the
// player at the start and at checkpoints), picked and dragged there, and added there from the view's right-click menu.
sealed partial class MissionBuilder
{
    const string PlayerCharacter = "RF4_PC";  // character.xtbl: the player as the campaign's cutscenes show him

    /// <summary>The picked mission's (or hub's) places shown in the level's view (the picked objective's brighter); none without one.</summary>
    void UpdateMarkers()
    {
        if (!showMarkers) { level.ShowMissionMarkers([]); return; }
        var markers = new List<MissionMarker>();
        if (hub is { } hb)
        {
            markers.Add(new MissionMarker(hb.StartPosition, 0, MissionMarkerKind.Start, true)
            {
                Key = (hb, "start"), Label = $"{hb.MenuName}: the player's start", Look = MissionLook.Character, LookName = PlayerCharacter,
                Facing = hb.StartFacing, MoveTo = p => hb.StartPosition = p, TurnTo = f => hb.StartFacing = f,
            });
            foreach (MissionGiver g in hb.Givers)
            {
                MissionGiver it = g;
                Action pick = () => { giver = it; ShowDetails(); };
                markers.Add(new MissionMarker(g.AtPosition, 0, MissionMarkerKind.Giver, g == giver)
                {
                    Key = (g, "at"), Label = $"Giver of {g.Mission.Replace('_', ' ').ToUpperInvariant()} ({g.Squad})", Look = MissionLook.Squad, LookName = g.Squad,
                    Facing = g.Facing, MoveTo = p => it.AtPosition = p, TurnTo = f => it.Facing = f, Pick = pick,
                    OnNavMesh = true, Warning = NavWarning(g.AtPosition),
                    Remove = () => { hb.Givers.Remove(it); if (giver == it) giver = null; },
                    Duplicate = () =>
                    {
                        var copy = Copy(it);
                        copy.AtPosition += new Vector3(2, 0, 0);
                        hb.Givers.Insert(hb.Givers.IndexOf(it) + 1, copy);
                        giver = copy;
                    },
                });
                // The node stands 1.5 m behind them: moving it (or its ring) moves them with it.
                Action<Vector3> byNode = p => it.AtPosition = p + (it.AtPosition - it.NodePosition);
                markers.Add(new MissionMarker(g.NodePosition, 0, MissionMarkerKind.StartNode, g == giver)
                {
                    Key = (g, "node"), Label = "Its mission start node (moves the giver with it)", Pick = pick, MoveTo = byNode, TurnTo = f => it.Facing = f, Facing = g.Facing,
                });
                if (g.Ring && g.RingEffect.Trim().Length > 0)
                    markers.Add(new MissionMarker(g.NodePosition, 1.2f, MissionMarkerKind.NodeRing, g == giver) { Key = (g, "ring"), Label = $"Its ring ({g.RingEffect})", Pick = pick, MoveTo = byNode });
                markers.Add(new MissionMarker(g.AtPosition, g.Radius, MissionMarkerKind.EventArea, g == giver)
                {
                    Key = (g, "talk"), Label = "Where the player can talk to them (moves the giver)", Pick = pick, MoveTo = p => it.AtPosition = p,
                });
            }
        }
        if (mission is { } m)
        {
            Action toMission = () => { missionTab = 0; ShowDetails(); };
            markers.Add(new MissionMarker(m.StartPosition, 0, MissionMarkerKind.Start, true)
            {
                Key = (m, "start"), Label = $"{m.MenuName}: the player's start", Look = MissionLook.Character, LookName = PlayerCharacter,
                Facing = m.StartFacing, MoveTo = p => m.StartPosition = p, TurnTo = f => m.StartFacing = f, Pick = toMission,
            });
            if (m.StartVehicle is { } ride)
                markers.Add(VehicleMarker(ride, true, "the vehicle the player starts in", () => { missionTab = 1; ShowDetails(); },
                                          () => m.StartVehicle = null, null));
            if (m.AreaOn)
                markers.Add(new MissionMarker(m.AreaPosition, m.AreaRadius, MissionMarkerKind.MissionArea, false)
                {
                    Key = (m, "area"), Label = "The mission's area", MoveTo = p => m.AreaPosition = p, Pick = toMission,
                    Remove = () => m.AreaOn = false,
                } with { Shape = m.AreaShape, Facing = Turnable(m.AreaShape), TurnTo = TurnBox(m.AreaShape) });
            foreach (MissionObjective o in m.Objectives)
            {
                MissionObjective it = o;
                bool picked = o == objective;
                int number = m.Objectives.IndexOf(o) + 1;
                Action pick = () => { objective = it; missionTab = 2; ShowDetails(); };
                foreach (SquadPlacement s in o.Squads) AddSquad(markers, s, o.Squads, MissionMarkerKind.Squad, picked, $"Objective {number}: squad", pick);
                foreach (SquadPlacement s in o.Allies) AddSquad(markers, s, o.Allies, MissionMarkerKind.Ally, picked, $"Objective {number}: ally squad", pick);
                foreach (VehiclePlacement v in o.Vehicles)
                {
                    VehiclePlacement vehicle = v;
                    markers.Add(VehicleMarker(v, picked, $"Objective {number}", pick, () => it.Vehicles.Remove(vehicle),
                        o.Vehicles.Count < MissionObjective.MaxVehicles ? () =>
                        {
                            var copy = Copy(vehicle);
                            copy.At += new Vector3(4, 0, 0);
                            it.Vehicles.Insert(it.Vehicles.IndexOf(vehicle) + 1, copy);
                        } : null));
                }
                if (o.StartsWhen == ObjectiveStart.WhenPlayerReaches)
                    markers.Add(new MissionMarker(o.StartAreaPosition, o.StartRadius, MissionMarkerKind.StartArea, picked)
                    {
                        Key = (o, "startArea"), Label = $"Objective {number} starts when the player gets here", MoveTo = p => it.StartAreaPosition = p, Pick = pick,
                    } with { Shape = o.StartShape, Facing = Turnable(o.StartShape), TurnTo = TurnBox(o.StartShape) });
                if (o.Checkpoint)
                    markers.Add(new MissionMarker(o.RespawnPosition, 0, MissionMarkerKind.Respawn, picked)
                    {
                        Key = (o, "respawn"), Label = $"Objective {number}'s checkpoint: the player starts again here", Look = MissionLook.Character,
                        LookName = PlayerCharacter, Facing = o.RespawnFacing, MoveTo = p => it.RespawnPosition = p, TurnTo = f => it.RespawnFacing = f, Pick = pick,
                        Remove = () => it.Checkpoint = false,
                    });
                if (o.CheckpointArea)
                    markers.Add(new MissionMarker(o.CheckpointAreaPosition, o.CheckpointAreaRadius, MissionMarkerKind.Respawn, picked)
                    {
                        Key = (o, "checkpointArea"), Label = $"Objective {number}'s checkpoint area: walking in saves a checkpoint; the player starts again in its middle",
                        MoveTo = p => it.CheckpointAreaPosition = p, Pick = pick, Remove = () => it.CheckpointArea = false,
                    } with { Shape = o.CheckpointAreaShape, Facing = Turnable(o.CheckpointAreaShape), TurnTo = TurnBox(o.CheckpointAreaShape) });
                foreach (LevelObject g in o.RemoveWhenDone)
                    markers.Add(new MissionMarker(CustomMission.Vec(g.Position), 0, MissionMarkerKind.Removed, picked) { Key = (g, "removed"), Label = $"Removed after objective {number}: {g}", Pick = pick });
                foreach (MissionEvent ev in o.Events)
                {
                    MissionEvent theEvent = ev;
                    bool chosen = picked && ev == pickedEvent;
                    Action pickEvent = () => { objective = it; pickedEvent = theEvent; missionTab = 2; ShowDetails(); };
                    if (ev.HasArea)
                        markers.Add(new MissionMarker(ev.AreaPosition, ev.Radius, MissionMarkerKind.EventArea, chosen)
                        {
                            Key = (ev, "area"), Label = $"Objective {number}: an event's area", MoveTo = p => theEvent.AreaPosition = p, Pick = pickEvent,
                        } with { Shape = ev.Shape, Facing = Turnable(ev.Shape), TurnTo = TurnBox(ev.Shape) });
                    foreach (EventAction a in ev.Actions)
                    {
                        EventAction action = a;
                        if (a.HasPlace)
                            markers.Add(new MissionMarker(a.AtPosition, 0, MissionMarkerKind.EventPlace, chosen)
                            {
                                Key = (a, "at"), Label = $"Objective {number}: {a.Summary}", MoveTo = p => action.AtPosition = p, Pick = pickEvent,
                            });
                        foreach (SquadPlacement q in a.Squads) AddSquad(markers, q, a.Squads, MissionMarkerKind.Squad, chosen, $"Objective {number}: reinforcements", pickEvent);
                        foreach (LevelObject g in a.Objects)
                            markers.Add(new MissionMarker(CustomMission.Vec(g.Position), 0, MissionMarkerKind.Removed, chosen)
                            {
                                Key = (g, "removed"), Label = a.Kind == EventActionKind.RemoveObjects ? $"Removed by an event: {g}" : $"Objective {number}: {a.Summary}: {g}", Pick = pickEvent,
                            });
                        // A cutscene's cameras (and where each moving one ends)
                        for (int k = 0; k < a.Shots.Count; k++)
                        {
                            CameraShot shot = a.Shots[k];
                            markers.Add(new MissionMarker(shot.FromPosition, 0, MissionMarkerKind.EventPlace, chosen)
                            {
                                Key = (shot, "from"), Label = $"Objective {number}: cutscene shot {k + 1}", MoveTo = p => shot.FromPosition = p, Pick = pickEvent,
                            });
                            if (shot.Moves)
                                markers.Add(new MissionMarker(shot.ToPosition, 0, MissionMarkerKind.EventPlace, chosen)
                                {
                                    Key = (shot, "to"), Label = $"Objective {number}: cutscene shot {k + 1}'s end", MoveTo = p => shot.ToPosition = p, Pick = pickEvent,
                                });
                        }
                    }
                    if (ev.When == EventWhen.LooksAt)
                        markers.Add(new MissionMarker(ev.AreaPosition, 0, MissionMarkerKind.EventPlace, chosen)
                        {
                            Key = (ev, "looked"), Label = $"Objective {number}: an event happens when the player looks here", MoveTo = p => theEvent.AreaPosition = p, Pick = pickEvent,
                        });
                }
                switch (o.Kind)
                {
                    case ObjectiveKind.ReachArea:
                    case ObjectiveKind.Escort:
                    case ObjectiveKind.UseConsole:
                        markers.Add(new MissionMarker(o.AreaPosition, o.Radius, MissionMarkerKind.Area, picked)
                        {
                            Key = (o, "area"), Label = $"Objective {number}: {KindName(o.Kind).ToLowerInvariant()}", MoveTo = p => it.AreaPosition = p, Pick = pick,
                        } with { Shape = o.AreaShape, Facing = Turnable(o.AreaShape), TurnTo = TurnBox(o.AreaShape) });
                        break;
                    case ObjectiveKind.MonsterCloset:
                        markers.Add(new MissionMarker(o.AreaPosition, 0, MissionMarkerKind.Closet, picked)
                        {
                            Key = (o, "area"), Label = $"Objective {number}: the monster closet", MoveTo = p => it.AreaPosition = p, Pick = pick,
                        });
                        break;
                    case ObjectiveKind.DestroyTarget or ObjectiveKind.Defend when o.Target != 0xFFFFFFFF:
                        markers.Add(new MissionMarker(CustomMission.Vec(o.TargetPosition), 0, MissionMarkerKind.Target, picked) { Key = (o, "target"), Label = $"Objective {number}'s target: {o.TargetLabel}", Pick = pick });
                        break;
                }
            }
        }
        level.ShowMissionMarkers(markers);
    }

    /// <summary>A squad's place, and what its orders need: its patrol's route points (draggable, the route drawn through them), where it goes or the area it guards.</summary>
    void AddSquad(List<MissionMarker> markers, SquadPlacement s, List<SquadPlacement> list, MissionMarkerKind kind, bool picked, string where, Action pick)
    {
        Action pickSquad = () => { orderSquad = s; pick(); };
        bool chosen = picked && s == orderSquad;
        List<Vector3>? line = null;
        if (s.Orders == SquadOrders.Patrol && s.Path.Count > 0) line = [s.At, .. s.PathPoints];
        else if (s.Orders is SquadOrders.MoveTo or SquadOrders.Guard && s.GoalPosition != Vector3.Zero) line = [s.At, s.GoalPosition];
        markers.Add(SquadMarker(s, list, kind, picked, where, pickSquad) with { Line = line });
        if (s.Orders == SquadOrders.Patrol)
            for (int i = 0; i < s.Path.Count; i++)
            {
                int at = i;
                markers.Add(new MissionMarker(CustomMission.Vec(s.Path[i]), 0, MissionMarkerKind.PathPoint, chosen)
                {
                    Key = (s, $"path{i}"), Label = $"{where}: {s.Squad}'s patrol, point {i + 1} of {s.Path.Count}",
                    MoveTo = p => s.Path[at] = CustomMission.Arr(p), Pick = pickSquad,
                    Remove = s.Path.Count > 2 ? () => s.Path.RemoveAt(at) : null,
                    Duplicate = () => s.Path.Insert(at + 1, CustomMission.Arr(CustomMission.Vec(s.Path[at]) + new Vector3(3, 0, 0))),
                });
            }
        if (s.Orders is SquadOrders.MoveTo or SquadOrders.Guard && s.GoalPosition != Vector3.Zero)
            markers.Add(new MissionMarker(s.GoalPosition, s.Orders == SquadOrders.Guard ? s.GoalRadius : 0, MissionMarkerKind.Goal, chosen)
            {
                Key = (s, "goal"), Label = $"{where}: where {s.Squad} {(s.Orders == SquadOrders.Guard ? "guards" : "goes")}",
                MoveTo = p => s.GoalPosition = p, Pick = pickSquad,
            });
    }

    MissionMarker SquadMarker(SquadPlacement s, List<SquadPlacement> list, MissionMarkerKind kind, bool picked, string where, Action pick) => new(s.At, 0, kind, picked)
    {
        Key = (s, "at"), Label = $"{where}: {s.Squad}" + (s.Riding != null ? $" (in {s.RideType})" : "") + (s.OrdersSummary.Length > 0 ? $", {s.OrdersSummary}" : ""),
        Look = s.Riding switch { VehicleKind.Vehicle => MissionLook.VehicleSet, VehicleKind.Exo => MissionLook.Exo, _ => MissionLook.Squad },
        LookName = s.Riding != null && s.RideType.Length > 0 ? s.RideType : s.Squad,
        MoveTo = p => s.At = p, Pick = pick,
        OnNavMesh = s.Riding == null, Warning = s.Riding == null ? NavWarning(s.At) : "",
        Remove = () => list.Remove(s),
        Duplicate = list.Count < MissionObjective.MaxSquads ? () =>
        {
            var copy = Copy(s);
            copy.At += new Vector3(3, 0, 0);
            list.Insert(list.IndexOf(s) + 1, copy);
        } : null,
    };

    static MissionMarker VehicleMarker(VehiclePlacement v, bool picked, string where, Action pick, Action remove, Action? duplicate) => new(v.At, 0, MissionMarkerKind.Vehicle, picked)
    {
        Key = (v, "at"), Label = $"{where}: {v.Summary}",
        Look = v.Kind switch { VehicleKind.Exo => MissionLook.Exo, VehicleKind.Turret => MissionLook.Turret, _ => MissionLook.VehicleSet },
        LookName = v.Type, Facing = v.Facing,
        MoveTo = p => v.At = p, TurnTo = f => v.Facing = f, Pick = pick, Remove = remove, Duplicate = duplicate,
    };

    /// <summary>
    /// Why people put here may not spawn here: the game puts a squad's people on the level's nav mesh, so a node off it has
    /// them at the nearest walkable spot (or far away, or not at all). Empty if they're on it (within 3 m).
    /// </summary>
    string NavWarning(Vector3 at)
    {
        if (level.MissionNavNearest(at) is not { } near) return "The level has no nav mesh, where the game puts people: make one with the NavMesh tool (N).";
        if (float.IsPositiveInfinity(near.Distance)) return "No nav mesh near here: the game may put their people far away, or not at all.";
        if (near.Distance > 3) return $"{near.Distance:0} m off the nav mesh: the game puts their people at the nearest walkable spot. Drag it a little to put it on.";
        return "";
    }

    /// <summary>A place for people: on the nav mesh if it is within 12 m (a little above it), else as it is.</summary>
    Vector3 Grounded(Vector3 at) =>
        level.MissionNavNearest(at) is { } on && on.Distance < 12 ? on.Point + new Vector3(0, 0.3f, 0) : at;

    /// <summary>A box area's facing (turned in the view); a sphere has none.</summary>
    static float? Turnable(RegionShape shape) => shape.Box ? shape.Facing : null;
    static Action<float>? TurnBox(RegionShape shape) => shape.Box ? f => shape.Facing = f : null;

    static T Copy<T>(T it) => System.Text.Json.JsonSerializer.Deserialize<T>(System.Text.Json.JsonSerializer.Serialize(it))!;

    // ---- From the view ---------------------------------------------------------------------------------

    /// <summary>A place is being dragged in the view: drawn where it is now.</summary>
    public void PlaceMoving() => UpdateMarkers();

    /// <summary>A place was dragged, turned, removed or copied in the view: the missions changed, shown again.</summary>
    public void PlaceChanged()
    {
        Changed();
        RefreshMissionRow();
        ShowDetails();
    }

    /// <summary>
    /// The view's right-click menu: what can be added to the picked mission (or hub) at <paramref name="at"/>, where the click
    /// met the level; and with a place under the mouse, what can be done to it.
    /// </summary>
    public void FillViewMenu(ItemsControl menu, Vector3 at, MissionMarker? place)
    {
        Vector3 standing = at + new Vector3(0, 0.5f, 0);
        void Title(string text)
        {
            if (menu.Items.Count > 0) menu.Items.Add(new Separator());
            menu.Items.Add(new MenuItem { Header = text, IsEnabled = false, FontWeight = FontWeights.SemiBold });
        }
        void Item(string text, Action act, bool enabled = true)
        {
            var item = new MenuItem { Header = "    " + text, IsEnabled = enabled };
            item.Click += (_, _) => { act(); PlaceChanged(); };
            menu.Items.Add(item);
        }

        if (place != null && (place.Remove != null || place.Duplicate != null))
        {
            Title(place.Label.Length > 0 ? place.Label : "Mission place");
            if (place.Duplicate != null) Item("Duplicate (Ctrl+D)", place.Duplicate);
            if (place.Remove != null) Item("Remove (Delete)", place.Remove);
        }

        if (hub is { } h)
        {
            Title($"Hub {h.MenuName}: add here");
            List<CustomMission> here = list.Missions.Where(OnThisLevel).ToList();
            Item("Mission giver", () =>
            {
                CustomMission offered = here.FirstOrDefault(m => h.Givers.All(g => !g.Mission.Equals(m.Name, StringComparison.OrdinalIgnoreCase))) ?? here[0];
                var g = new MissionGiver { Mission = offered.Name, Squad = DefaultGiverSquad(), AtPosition = Grounded(at) };
                h.Givers.Add(g);
                giver = g;
            }, here.Count > 0);
            Item("The player's start", () => h.StartPosition = standing);
            return;
        }
        if (mission is not { } ms)
        {
            Title("Missions");
            menu.Items.Add(new MenuItem { Header = "    Make or pick a mission (or hub) in the Missions panel to add to it here", IsEnabled = false });
            return;
        }

        Title($"{ms.MenuName}: put here");
        Item("The player's start", () => ms.StartPosition = standing);
        Item("The vehicle the player starts in", () =>
        {
            ms.StartVehicle ??= new VehiclePlacement { Kind = VehicleKind.Exo, Type = VehiclePlacement.DefaultType(VehicleKind.Exo), Facing = ms.StartFacing };
            ms.StartVehicle.At = standing;
        });
        Item("The mission's area (its middle)", () => { ms.AreaOn = true; ms.AreaPosition = at; });

        if (objective is not { } o || !ms.Objectives.Contains(o))
        {
            Title("Objectives");
            menu.Items.Add(new MenuItem { Header = "    Pick an objective in the Missions panel to add squads, vehicles and more here", IsEnabled = false });
            return;
        }
        int number = ms.Objectives.IndexOf(o) + 1;
        Title($"Objective {number} ({KindName(o.Kind).ToLowerInvariant()}): add here");
        bool squadsRoom = o.Squads.Count < MissionObjective.MaxSquads, alliesRoom = o.Allies.Count < MissionObjective.MaxSquads,
             vehiclesRoom = o.Vehicles.Count < MissionObjective.MaxVehicles;
        Item("Enemy squad", () => o.Squads.Add(new SquadPlacement { Squad = o.Squads.LastOrDefault()?.Squad ?? DefaultSquad(o.Kind), At = Grounded(at) }), squadsRoom);
        Item("Ally squad", () => o.Allies.Add(new SquadPlacement { Squad = o.Allies.LastOrDefault()?.Squad ?? DefaultGiverSquad(), At = Grounded(at) }), alliesRoom);
        foreach (VehicleKind kind in new[] { VehicleKind.Vehicle, VehicleKind.Exo, VehicleKind.Turret })
        {
            VehicleKind k = kind;
            Item(k.ToString(), () => o.Vehicles.Add(new VehiclePlacement
            {
                Kind = k, Type = o.Vehicles.LastOrDefault(v => v.Kind == k)?.Type ?? VehiclePlacement.DefaultType(k), At = standing,
            }), vehiclesRoom);
        }
        if (orderSquad is { } sq && (o.Squads.Contains(sq) || o.Allies.Contains(sq)))
        {
            Title($"Squad {sq.Squad} ({SquadOrderNames.Name(sq.Orders).ToLowerInvariant()})");
            Item("Add a patrol point here", () =>
            {
                if (sq.Orders != SquadOrders.Patrol) { sq.Orders = SquadOrders.Patrol; if (sq.Path.Count == 0) sq.Path.Add(CustomMission.Arr(sq.At)); }
                sq.Path.Add(CustomMission.Arr(at));
            });
            Item("Send them here (move to)", () => { sq.Orders = SquadOrders.MoveTo; sq.GoalPosition = at; });
            Item("Guard this area", () => { sq.Orders = SquadOrders.Guard; sq.GoalPosition = at; });
            Item("Move the squad here", () => sq.At = Grounded(at));
        }
        Title($"Objective {number}: put here");
        switch (o.Kind)
        {
            case ObjectiveKind.ReachArea:
            case ObjectiveKind.Escort:
            case ObjectiveKind.UseConsole:
                Item("Its area (the middle)", () => o.AreaPosition = at);
                break;
            case ObjectiveKind.MonsterCloset:
                Item("The monster closet", () => o.AreaPosition = at);
                break;
        }
        Item("Its checkpoint (where the player starts again)", () => { o.Checkpoint = true; o.RespawnPosition = standing; });
        Item("Its checkpoint area (saved on walking in)", () => { o.CheckpointArea = true; o.CheckpointAreaPosition = at; });
        Item("Starts when the player gets here", () => { o.StartsWhen = ObjectiveStart.WhenPlayerReaches; o.StartAreaPosition = at; });
        if (pickedEvent is { } ev && o.Events.Contains(ev) && ev.HasArea)
            Item("The picked event's area", () => ev.AreaPosition = at);
    }
}
