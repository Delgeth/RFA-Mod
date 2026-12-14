using System.Numerics;
using System.Text;
using RfaFormats.Zones;

namespace RfaFormats.Missions;

/// <summary>
/// A custom mission's layer: the zone file (&lt;level&gt;_&lt;layer&gt;.layer_pc) the game loads over the level while the
/// mission plays, with the mission's objects and the script that runs it, as RFA-Mod's first custom mission
/// (rfa_test, on world_08_03) was found to need it:
/// <list type="bullet">
/// <item>its own layer number (the campaign's missions use 128) and handles &lt;zone byte&gt;&lt;layer&gt;0Fxx (byte 2 is the layer);</item>
/// <item>a player_start naming the mission;</item>
/// <item>squad spawn nodes with "Standard" orders (orders that move the squad take where to from the node's parent
///   object, and a node without one spawns nothing); the script gives them Attack orders;</item>
/// <item>the logic handler attached to an object_dummy (its parent and its script's owner): a handler with no parent
///   object never runs ("Logic handler has invalid game parent");</item>
/// <item>squads spawned once each, all in one step (a node spawned again makes another squad and answers for that one);</item>
/// <item>kills counted from the game's "squad killed" events, with "none alive" as the other way on;</item>
/// <item>the end: sf_mf_mission_failure("RFA_MISSION_COMPLETE"), which the loader and ui_failure.lua turn into the
///   MISSION COMPLETE screen and the way back to the main menu (success and terminate leave a pack's mode black);
///   failing is sf_mf_mission_failure with RFA_FAILED_TIME or RFA_FAILED_AREA, MISSION FAILED the same way.</item>
/// </list>
/// The objectives, as the campaign's own scripts do them:
/// <list type="bullet">
/// <item>reach an area: a trigger_region (a sphere) and a dummy in its middle marked as a waypoint with the GPS route to
///   it; done once the player is in the region (ec_object_in_trigger);</item>
/// <item>destroy a target: the object marked; done on its "building destroyed" event or once most of it is destroyed;</item>
/// <item>a monster closet: an object_dummy of dummy_type "Monster Closet" with its squad spawn nodes attached ("Immediate
///   Attack", the player known, leash High: as the campaign's), registered with an array of them and activated
///   (sf_monster_closet_register, _activate); once it has spawned (ec_gem_monster_closet_spawned) its kills are counted,
///   with "no squads of the array left" (ec_ar_n_squads_left_alive 0) as the other way on;</item>
/// <item>hold out: a local timer and the HUD's countdown (sf_lf_start_local_timer, ec_timer_has_expired,
///   sf_gf_hud_set_countdown: as Path to War's meltdown), its squads attacking meanwhile.</item>
/// </list>
/// A time limit on an objective is the same timer and countdown, with a way to the mission's failure from each of the
/// objective's states. The mission's area is a second state machine beside the first: once the player is out of its
/// sphere, a countdown, and failure if they aren't back in time.
/// </summary>
public static class MissionLayer
{
    public const string CompleteReason = "RFA_MISSION_COMPLETE";
    /// <summary>Complete and playing on in the level (MissionEnd.Stay); complete and on to a mission (MissionEnd.Next: this, then its name).</summary>
    public const string CompleteStayReason = "RFA_MISSION_COMPLETE_STAY", CompleteNextReason = "RFA_MISSION_COMPLETE>";
    /// <summary>Why the mission's script ends it when complete (the loader reads it): CompleteReason, or a Stay / Next one.</summary>
    public static string CompleteReasonFor(CustomMission m) => m.Game.WhenComplete switch
    {
        MissionEnd.Stay => CompleteStayReason,
        MissionEnd.Next when m.Game.NextMission.Trim().Length > 0 => CompleteNextReason + m.Game.NextMission.Trim(),
        _ => CompleteReason,
    };
    public const string FailedTimeReason = "RFA_FAILED_TIME";
    public const string FailedAreaReason = "RFA_FAILED_AREA";
    public const string FailedAllyReason = "RFA_FAILED_ALLY";
    public const string FailedTargetReason = "RFA_FAILED_TARGET";
    const string MachineName = "RFA_Mission";
    const string AreaMachineName = "RFA_Mission_Area";

    static readonly uint TriggerBox = 0xF4770951;  // trigger_region's box around its middle (6 floats), not in the schema

    /// <summary>A mission's objective string IDs, in order (the HUD lines; in the pack's strings and mission_objectives table).</summary>
    public static string ObjectiveId(CustomMission mission, int index) => $"RFA_{mission.Name.ToUpperInvariant()}_{index + 1}";
    public static string DescriptionId(CustomMission mission) => $"RFA_{mission.Name.ToUpperInvariant()}_DESC";
    /// <summary>The countdown's line for a time limit, and for being out of the mission's area.</summary>
    public static string TimeLimitId(CustomMission mission) => $"RFA_{mission.Name.ToUpperInvariant()}_TIME";
    public static string LeaveAreaId(CustomMission mission) => $"RFA_{mission.Name.ToUpperInvariant()}_LEAVE";
    /// <summary>An objective's briefing (a help message before it starts).</summary>
    public static string BossId(CustomMission mission, int index) => $"RFA_{mission.Name.ToUpperInvariant()}_{index + 1}_BOSS";
    public static string UseId(CustomMission mission, int index) => $"RFA_{mission.Name.ToUpperInvariant()}_{index + 1}_USE";
    public static string BriefingId(CustomMission mission, int index) => $"RFA_{mission.Name.ToUpperInvariant()}_{index + 1}_BRIEF";
    /// <summary>A scripted event's message (objective, event, action: each from 0).</summary>
    public static string EventMessageId(CustomMission mission, int objective, int ev, int action) =>
        $"RFA_{mission.Name.ToUpperInvariant()}_{objective + 1}_E{ev + 1}_{action + 1}";

    /// <summary>How many checkpoints the mission has (its start counts as one): its missions row's Checkpoints.</summary>
    public static int CheckpointCount(CustomMission m) =>
        1 + m.Objectives.Take(Math.Max(0, m.Objectives.Count - 1)).Count(o => o.Checkpoint) + m.Objectives.Count(o => o.CheckpointArea);

    /// <summary>Every string the mission's script names, with its text (for the pack's strings).</summary>
    public static IEnumerable<(string Id, string Text)> Strings(CustomMission m)
    {
        yield return (DescriptionId(m), m.Description.Trim().Length > 0 ? m.Description.Trim() : m.MenuName);
        for (int i = 0; i < m.Objectives.Count; i++)
        {
            string text = m.Objectives[i].Text.Trim();
            yield return (ObjectiveId(m, i), text.Length > 0 ? text : m.Objectives[i].DefaultText);
        }
        if (m.Objectives.Any(o => o.TimeLimit > 0 && !o.Timed)) yield return (TimeLimitId(m), "Time left");
        if (m.AreaOn) yield return (LeaveAreaId(m), "Return to the mission area");
        for (int i = 0; i < m.Objectives.Count; i++)
            if (m.Objectives[i].Briefing.Trim().Length > 0) yield return (BriefingId(m, i), m.Objectives[i].Briefing.Trim());
        for (int i = 0; i < m.Objectives.Count; i++)
        {
            MissionObjective o = m.Objectives[i];
            if (o.Kind == ObjectiveKind.UseConsole) yield return (UseId(m, i), o.Prompt.Trim().Length > 0 ? o.Prompt.Trim() : "Use");
            if (o.Kind == ObjectiveKind.DestroyVehicles && o.BossName.Trim().Length > 0) yield return (BossId(m, i), o.BossName.Trim());
        }
        for (int i = 0; i < m.Objectives.Count; i++)
            for (int e = 0; e < m.Objectives[i].Events.Count; e++)
                for (int a = 0; a < m.Objectives[i].Events[e].Actions.Count; a++)
                    if (m.Objectives[i].Events[e].Actions[a] is { Kind: EventActionKind.Message or EventActionKind.Radio } message
                        && message.Text.Trim().Length > 0)
                        yield return (EventMessageId(m, i, e, a), message.Text.Trim());
    }

    /// <summary>
    /// The layer's name (without .layer_pc): the level's zone, then the layer number. The game reads a managed layer's
    /// place from its name's end (0x6BFCD0: "_XX_YY", or "_XX_YY_LLL" with the layer: the zone's column and row in the
    /// world's grid, each under 16) and joins it to the zone there; a name without them is no layer, and the mission's
    /// layers are all left out (0x4FEA10). A world's zone names its place (world_08_03); a level of its own archive
    /// doesn't (ruin01, an editor level), and its zone sits where its objects' handles say (the first byte: column ×
    /// 16 + row, 0x88 for the game's own single-zone levels): ruin01_08_08_129.
    /// </summary>
    public static string LayerName(CustomMission mission, int layer) => LayerName(mission.Level, mission.HandleZone, layer);

    public static string LayerName(string levelName, byte handleZone, int layer)
    {
        string level = levelName.ToLowerInvariant();
        if (System.Text.RegularExpressions.Regex.IsMatch(level, @"_\d\d_\d\d$")) return $"{level}_{layer}";
        int place = handleZone == 0 ? 0x88 : handleZone;
        return $"{level}_{place >> 4:00}_{place & 0xF:00}_{layer}";
    }

    /// <summary>The lines shown when a mission played from a hub is over (the hub comes back after it).</summary>
    public const string HubCompleteId = "RFA_HUB_MISSION_COMPLETE", HubFailedId = "RFA_HUB_MISSION_FAILED";
    public const string CheckpointReachedId = "RFA_CHECKPOINT_REACHED";
    public static readonly (string Id, string Text)[] HubStrings =
        [(HubCompleteId, "Mission complete"), (HubFailedId, "Mission failed"), (CheckpointReachedId, "CHECKPOINT REACHED")];

    /// <summary>What the layer holds for one objective.</summary>
    sealed class Parts
    {
        public readonly List<ZoneObject> Nodes = [];
        public ZoneObject? Trigger, Marker, Closet;
        public ZoneObject? StartTrigger, StartMarker;  // the area that starts it
        public string? Array;
        public int Checkpoint;                          // its checkpoint's index once done (1, 2, ...), or 0
        public int AreaCheckpoint;                      // its checkpoint area's index (saved on walking in while it runs), or 0
        public ZoneObject? CheckpointTrigger;           // ...and that area
        public readonly Dictionary<MissionEvent, ZoneObject> EventTriggers = [];             // events on reaching an area
        public readonly Dictionary<EventAction, ZoneObject> ActionPlaces = [];               // a dummy where an action happens
        public readonly Dictionary<EventAction, List<ZoneObject>> ActionNodes = [];          // reinforcements' spawn nodes
        public readonly Dictionary<EventAction, ZoneObject> Conversations = [];              // conversations' object_prepared_audio
        public readonly List<ZoneObject> Allies = [];                                        // friendly squads' nodes
        public readonly List<(VehiclePlacement Vehicle, ZoneObject Node)> Vehicles = [];     // its vehicles', exos' and turrets' nodes
        public ZoneObject? Wave;                                                             // its object_spawn_wave (Waves)
        public Dictionary<ZoneObject, (SquadPlacement Squad, ZoneObject? Target)> Orders = null!;  // every squad node's orders (shared)
    }

    /// <summary>A vehicle's, exo's or turret's spawn node, as the campaign's (spawned by the script: spawn_prob 0; a turret is there with the layer).</summary>
    internal static ZoneObject VehicleNode(ZoneFile zone, uint handle, VehiclePlacement v) => v.Kind switch
    {
        VehicleKind.Exo => Add(zone, "object_exo_spawn_node", handle, v.At, 1.5f,
        [
            new NewProperty(ZoneProperty.ValueType, 0xBFC40454, [0]),
            Place(v.At, v.Facing),
            Value("spawn_prob", BitConverter.GetBytes(0f)),
            Text("exo_type", v.Type.Trim()),
        ]),
        VehicleKind.Turret => Add(zone, "object_turret_spawn_node", handle, v.At, 1f,
        [
            Text("turret_type", v.Type.Trim()),
            Place(v.At, v.Facing),
            Value("spawn_prob", BitConverter.GetBytes(1f)),
            Value("autoturret", [(byte)(v.Automatic ? 1 : 0)]),
            Value("rotation_limit", BitConverter.GetBytes(180f)),
        ]),
        _ => Add(zone, "object_vehicle_spawn_node", handle, v.At, 2f,
        [
            Text("spawn_set", v.Type.Trim()),
            Place(v.At, v.Facing),
            Value("spawn_prob", BitConverter.GetBytes(0f)),
            Value("player_vehicle_respawn", [0]),
        ]),
    };

    /// <summary>Spawns a vehicle or exo (a turret is there already), and makes it unbreakable if it is to be.</summary>
    static IEnumerable<LogicCall> SpawnVehicle(VehiclePlacement v, ZoneObject node)
    {
        if (v.Kind == VehicleKind.Vehicle) yield return Act("sf_of_spawn_vehicle", Obj(node));
        if (v.Kind == VehicleKind.Exo) yield return Act("sf_spawn_exo", Obj(node));
        if (v.Invulnerable && v.Kind == VehicleKind.Vehicle) yield return Act("sf_pf_vehicle_set_mission_invulnerable", Obj(node), LogicValue.OfBoolean(true));
        if (v.Invulnerable && v.Kind == VehicleKind.Exo) yield return Act("sf_pf_exo_set_mission_invulnerable", Obj(node), LogicValue.OfBoolean(true));
    }

    /// <summary>The game's event for a vehicle's, exo's or turret's being destroyed (by its spawn node).</summary>
    static LogicCondition VehicleDestroyed(VehiclePlacement v, ZoneObject node) => v.Kind switch
    {
        VehicleKind.Exo => Test("ec_gem_exo_destroyed", Obj(node)),
        VehicleKind.Turret => Test("ec_gem_turret_destroyed", Obj(node)),
        _ => Test("ec_gem_vehicle_destroyed", Obj(node)),
    };

    /// <summary>The layer's zone file (the mission's first; see <see cref="BuildLayers"/> for all of them).</summary>
    public static byte[] Build(CustomMission mission, int layer) => BuildLayers(mission, layer)[0].Data;

    /// <summary>
    /// The mission's layer files (name with .layer_pc, zone file): the level's zone's first, then, on the world map, one for
    /// each other zone its objects stand in (as the campaign's missions have one layer per zone they use: Mission_04 six).
    /// An object goes with its zone by where the topmost object it hangs under stands, so what is attached stays together;
    /// its handle's first byte is that zone's (column × 16 + row), as the campaign's layers' are.
    /// </summary>
    public static List<(string Name, byte[] Data)> BuildLayers(CustomMission mission, int layer)
    {
        if (layer is < 129 or > 255) throw new ArgumentOutOfRangeException(nameof(layer), "a mission layer's number is 129 to 255");
        var zone = ZoneFile.Create(0, 0, relationTable: false);
        uint baseHandle = ((uint)mission.HandleZone << 24) | ((uint)layer << 16) | 0x0F00;
        uint next = 1;
        uint NewHandle() => baseHandle + next++;

        // The player's start
        Vector3 start = mission.StartPosition;
        ZoneObject playerStart = Add(zone, "player_start", NewHandle(), start, 0.5f,
        [
            Text("mp_team", "Neutral"),
            Place(start, mission.StartFacing),
            Value("checkpoint_index", BitConverter.GetBytes(0)),
            Value("Respawn", [1]),
            Text("mission_info", mission.Name),
            Value("hub_respawn", [0]),
            Value("activity_respawn", [0]),
            Value("initial_spawn", [0]),
            Value("indoor", [0]),
        ]);
        playerStart.Flags = 1;

        // Every squad's spawn node, and the object its orders read a place from (hung under it, as the campaign's): a
        // patrol and its route, a dummy to move to, a box to guard, the turret to man.
        var orders = new Dictionary<ZoneObject, (SquadPlacement Squad, ZoneObject? Target)>();
        ZoneObject SquadSpawn(SquadPlacement q, Parts p, bool ally = false, bool wave = false)
        {
            ZoneObject node = Add(zone, "object_squad_spawn_node", NewHandle(), q.At, 0.5f, SquadNode(q, closet: false, ally: ally, wave: wave));
            ZoneObject? target = q.Orders switch
            {
                SquadOrders.Patrol when q.Path.Count >= 2 => PatrolRoute(zone, NewHandle, q),
                SquadOrders.MoveTo => Add(zone, "object_dummy", NewHandle(), q.GoalPosition, 0.5f, [Text("dummy_type", "None"), Place(q.GoalPosition, 0)]),
                SquadOrders.Guard => GuardBox(zone, NewHandle(), q.GoalPosition, q.GoalRadius),
                SquadOrders.UseTurret => p.Vehicles.Where(v => v.Vehicle.Kind == VehicleKind.Turret)
                                                   .OrderBy(v => Vector3.Distance(v.Vehicle.At, q.At)).Select(v => v.Node).FirstOrDefault(),
                _ => null,
            };
            if (target != null) zone.Attach(node, target);
            orders[node] = (q, target);
            return node;
        }

        // The objectives' objects
        var parts = new List<Parts>();
        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            MissionObjective objective = mission.Objectives[i];
            var p = new Parts { Orders = orders };
            parts.Add(p);
            // Its vehicles first (a squad may man one of its turrets)
            foreach (VehiclePlacement v in objective.Vehicles) p.Vehicles.Add((v, VehicleNode(zone, NewHandle(), v)));
            switch (objective.Kind)
            {
                case ObjectiveKind.KillSquads:
                case ObjectiveKind.Survive:
                    foreach (SquadPlacement squad in objective.Squads) p.Nodes.Add(SquadSpawn(squad, p, wave: objective.HasWaves));
                    if (objective.HasWaves && objective.Squads.Count > 0)
                    {
                        p.Wave = Add(zone, "object_spawn_wave", NewHandle(), objective.Squads[0].At, 0.5f, WaveProperties(objective.Waves, objective.Squads[0].At));
                        p.Array = $"RFA_W{i + 1}";
                    }
                    break;
                case ObjectiveKind.MonsterCloset:
                    p.Closet = Add(zone, "object_dummy", NewHandle(), objective.AreaPosition, 0.5f,
                                   [Text("dummy_type", "Monster Closet"), Place(objective.AreaPosition, 0)]);
                    foreach (SquadPlacement squad in objective.Squads)
                    {
                        ZoneObject node = Add(zone, "object_squad_spawn_node", NewHandle(), squad.At, 0.5f, SquadNode(squad, closet: true));
                        zone.Attach(node, p.Closet);  // (the campaign's closets' nodes hang off their dummy)
                        p.Nodes.Add(node);
                    }
                    p.Array = $"RFA_MC{i + 1}";
                    break;
                case ObjectiveKind.ReachArea:
                case ObjectiveKind.Escort:
                case ObjectiveKind.UseConsole:
                    p.Trigger = Trigger(zone, NewHandle(), objective.AreaPosition, objective.Radius, objective.AreaShape);
                    p.Marker = Add(zone, "object_dummy", NewHandle(), objective.AreaPosition, 0.5f,
                                   [Text("dummy_type", "None"), Place(objective.AreaPosition, 0)]);
                    break;
            }
            // Attackers (squads that aren't what it is about), allies, and its vehicles
            if (objective.TakesAttackers)
                foreach (SquadPlacement squad in objective.Squads) p.Nodes.Add(SquadSpawn(squad, p));
            if (objective.HasAllies)
                foreach (SquadPlacement squad in objective.Allies) p.Allies.Add(SquadSpawn(squad, p, ally: true));
            if (objective.StartsWhen == ObjectiveStart.WhenPlayerReaches)
            {
                p.StartTrigger = Trigger(zone, NewHandle(), objective.StartAreaPosition, objective.StartRadius, objective.StartShape);
                p.StartMarker = Add(zone, "object_dummy", NewHandle(), objective.StartAreaPosition, 0.5f,
                                    [Text("dummy_type", "None"), Place(objective.StartAreaPosition, 0)]);
            }
        }

        // A player start for each checkpoint, where the player starts again at it (checkpoint_index; the mission's own
        // start is 0), as Path to War's missions have them.
        int checkpoints = 0;
        ZoneObject Respawn(Vector3 at, float facing, int index)
        {
            ZoneObject start = Add(zone, "player_start", NewHandle(), at, 0.5f,
            [
                Text("mp_team", "Neutral"),
                Place(at, facing),
                Value("checkpoint_index", BitConverter.GetBytes(index)),
                Value("Respawn", [1]),
                Text("mission_info", mission.Name),
                Value("hub_respawn", [0]),
                Value("activity_respawn", [0]),
                Value("initial_spawn", [0]),
                Value("indoor", [0]),
            ]);
            start.Flags = 1;
            return start;
        }
        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            MissionObjective objective = mission.Objectives[i];
            // A checkpoint area first (it is reached while the objective runs, before it is done): its trigger, and a
            // player start in its middle, a little above the ground.
            if (objective.CheckpointArea)
            {
                parts[i].AreaCheckpoint = ++checkpoints;
                parts[i].CheckpointTrigger = Trigger(zone, NewHandle(), objective.CheckpointAreaPosition, objective.CheckpointAreaRadius, objective.CheckpointAreaShape);
                Respawn(objective.CheckpointAreaPosition + new Vector3(0, 0.5f, 0), objective.CheckpointAreaFacing, checkpoints);
            }
            if (!objective.Checkpoint || i + 1 >= mission.Objectives.Count) continue;  // (after the last, the mission is over)
            parts[i].Checkpoint = ++checkpoints;
            Respawn(objective.RespawnPosition, objective.RespawnFacing, checkpoints);
        }
        ZoneObject? areaTrigger = mission.AreaOn ? Trigger(zone, NewHandle(), mission.AreaPosition, mission.AreaRadius, mission.AreaShape) : null;
        ZoneObject? startVehicle = mission.StartVehicle is { } sv ? VehicleNode(zone, NewHandle(), sv) : null;

        // The scripted events' objects: the areas that set them off, a dummy where each of their actions happens (an
        // explosion, an effect, a sound, a teleport: the script names a place by an object's position), reinforcements'
        // spawn nodes.
        for (int i = 0; i < mission.Objectives.Count; i++)
            foreach (MissionEvent ev in mission.Objectives[i].Events)
            {
                if (ev.HasArea) parts[i].EventTriggers[ev] = Trigger(zone, NewHandle(), ev.AreaPosition, ev.Radius, ev.Shape);
                foreach (EventAction action in ev.Actions)
                {
                    if (action.HasPlace)
                        parts[i].ActionPlaces[action] = Add(zone, "object_dummy", NewHandle(), action.AtPosition, 0.5f,
                                                            [Text("dummy_type", "None"), Place(action.AtPosition, action.Facing)]);
                    // An effect is streamed in by an effect_streaming_node near it (as the campaign's layers have them);
                    // without one, a streamed effect (most of them) never shows.
                    if (action.Kind == EventActionKind.Effect && action.Name.Trim().Length > 0)
                        EffectStreamer(zone, NewHandle(), action.AtPosition, action.Name.Trim());
                    if (action.Kind == EventActionKind.Reinforcements)
                        parts[i].ActionNodes[action] = action.Squads.Select(q => SquadSpawn(q, parts[i])).ToList();
                    // A conversation is played from an object_prepared_audio naming it (voice_conversations.xtbl), as the
                    // campaign's: where the action says, or at the start.
                    if (action.Kind == EventActionKind.Conversation && action.Name.Trim().Length > 0)
                    {
                        Vector3 plays = action.AtPosition == Vector3.Zero ? start : action.AtPosition;
                        parts[i].Conversations[action] = Add(zone, "object_prepared_audio", NewHandle(), plays, 0.5f,
                                                             [Place(plays, 0), Text("audio_file", action.Name.Trim())]);
                    }
                }
            }

        // The mission's own objects (placed in the level editor), each a copy with a handle of the layer's, attached to nothing.
        foreach (byte[] block in mission.Objects)
        {
            ZoneObject own;
            try { own = ZoneFile.Copy(ZoneFile.FromBlock(block), NewHandle()); }
            catch (System.IO.InvalidDataException) { continue; }
            zone.Insert(zone.Objects.Count, own);
        }

        // Objects standing in other zones of the world: their handles made those zones' (for their layers, below).
        var homes = HomeZones(mission, zone);

        // The script, on a dummy at the start
        ZoneObject owner = Add(zone, "object_dummy", NewHandle(), start, 0.5f, [Text("dummy_type", "None"), Place(start, 0)]);
        LogicScript script = Script(mission, parts, areaTrigger, startVehicle, owner.Handle);
        byte[] buffer = script.Write();
        if (buffer.Length > 0xFFFF) throw new InvalidOperationException($"the mission's script came to {buffer.Length:N0} bytes; a handler holds at most 65,535");
        ZoneObject handler = Add(zone, "object_logic_handler", NewHandle(), Vector3.Zero, 0.5f,
        [
            Place(Vector3.Zero, 0),
            new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("logic_handler_buffer"), buffer),
        ]);
        handler.Flags = 1;
        zone.Attach(handler, owner);
        return SplitByZone(mission, layer, zone, homes);
    }

    /// <summary>A world zone's column and row from its name (world_08_03); null for a level of its own.</summary>
    static (int Column, int Row)? WorldZone(string level) =>
        System.Text.RegularExpressions.Regex.Match(level, @"^world_(\d\d)_(\d\d)$", System.Text.RegularExpressions.RegexOptions.IgnoreCase) is { Success: true } m
            ? (int.Parse(m.Groups[1].Value), int.Parse(m.Groups[2].Value)) : null;

    /// <summary>The world zone a point is in (256 m squares: column ⌊x / 256⌋ + 8, row 7 − ⌊z / 256⌋), as its handle byte; null off the map.</summary>
    static byte? ZoneByteAt(Vector3 p)
    {
        int column = (int)MathF.Floor(p.X / 256) + 8, row = 7 - (int)MathF.Floor(p.Z / 256);
        return column is >= 0 and < 16 && row is >= 0 and < 16 ? (byte)(column * 16 + row) : null;
    }

    /// <summary>
    /// On the world map, each object's zone (by its topmost parent's place) where it isn't the level's: its handle, its
    /// attachments and the handles naming it (patrol_start, obj_links) made that zone's. Done before the script is made
    /// (it names objects by their handles). Returns the zone of each object moved.
    /// </summary>
    static Dictionary<ZoneObject, byte> HomeZones(CustomMission mission, ZoneFile zone)
    {
        var homes = new Dictionary<ZoneObject, byte>();
        if (WorldZone(mission.Level) is not { } own) return homes;
        byte level = (byte)(own.Column * 16 + own.Row);
        var byHandle = zone.Objects.ToDictionary(o => o.Handle);
        var renamed = new Dictionary<uint, uint>();
        foreach (ZoneObject o in zone.Objects)
        {
            ZoneObject top = o;
            for (int depth = 0; depth < 16 && top.Parent != ZoneObject.None && byHandle.TryGetValue(top.Parent, out ZoneObject? up); depth++) top = up;
            if (ZoneByteAt(top.Placement.Position) is not byte home || home == level) continue;
            homes[o] = home;
            renamed[o.Handle] = ((uint)home << 24) | (o.Handle & 0x00FFFFFF);
        }
        if (renamed.Count == 0) return homes;
        uint Renamed(uint h) => renamed.TryGetValue(h, out uint to) ? to : h;
        foreach (ZoneObject o in zone.Objects)
        {
            o.Handle = Renamed(o.Handle);
            o.Parent = Renamed(o.Parent);
            o.Sibling = Renamed(o.Sibling);
            o.Child = Renamed(o.Child);
            if (o.Property("patrol_start") is { Size: 4 } start) start.SetValue(BitConverter.GetBytes(Renamed(BitConverter.ToUInt32(start.Value))));
            if (o.Property("obj_links") is { } links && links.Size % 4 == 0 && links.Size > 0)
            {
                byte[] value = links.Value;
                for (int k = 0; k < value.Length; k += 4) BitConverter.TryWriteBytes(value.AsSpan(k), Renamed(BitConverter.ToUInt32(value, k)));
                links.SetValue(value);
            }
        }
        return homes;
    }

    /// <summary>The layer zone as files: the level's own zone's, then one for each other zone objects were moved to (<see cref="HomeZones"/>).</summary>
    static List<(string Name, byte[] Data)> SplitByZone(CustomMission mission, int layer, ZoneFile zone, Dictionary<ZoneObject, byte> homes)
    {
        var files = new List<(string Name, byte[] Data)>();
        foreach (var group in homes.GroupBy(h => h.Value).OrderBy(g => g.Key))
        {
            var other = ZoneFile.Create(0, 0, relationTable: false);
            List<ZoneObject> moving = zone.Objects.Where(o => homes.ContainsKey(o) && homes[o] == group.Key).ToList();
            foreach (ZoneObject o in moving)
            {
                ZoneObject copy = ZoneFile.Copy(o, o.Handle);
                copy.Parent = o.Parent;
                copy.Sibling = o.Sibling;
                copy.Child = o.Child;
                copy.Flags = o.Flags;
                other.Insert(other.Objects.Count, copy);
            }
            zone.Remove(moving);
            files.Add((LayerName($"world_{group.Key >> 4:00}_{group.Key & 0xF:00}", group.Key, layer) + ".layer_pc", other.ToBytes()));
        }
        files.Insert(0, (LayerName(mission, layer) + ".layer_pc", zone.ToBytes()));
        return files;
    }

    internal static ZoneObject Add(ZoneFile zone, string cls, uint handle, Vector3 at, float half, IReadOnlyList<NewProperty> properties) =>
        zone.AddNew(NameHashes.ClassHash(cls), handle, properties, at - new Vector3(half), at + new Vector3(half));

    /// <summary>
    /// A trigger_region of a shape: a sphere of radius <paramref name="r"/>, or a box as the campaign's (trigger_shape box,
    /// turned by its oP, BB its box in its own space: across and along its facing, from a metre under its place up to its
    /// height; the zone's box round it all).
    /// </summary>
    internal static ZoneObject Trigger(ZoneFile zone, uint handle, Vector3 at, float r, RegionShape? shape)
    {
        if (shape is not { Box: true } b) return Trigger(zone, handle, at, r);
        byte[] box = new byte[24];
        float[] values = [-b.Width / 2, -1, -b.Depth / 2, b.Width / 2, b.Height - 1, b.Depth / 2];
        for (int i = 0; i < 6; i++) BitConverter.TryWriteBytes(box.AsSpan(i * 4), values[i]);
        float reach = MathF.Max(MathF.Sqrt(b.Width * b.Width + b.Depth * b.Depth) / 2, b.Height);
        return Add(zone, "trigger_region", handle, at, reach,
        [
            Value("enabled", [1]),
            Text("trigger_shape", "box"),
            Value("jump_pad_velocity", new byte[12]),
            Place(at, b.Facing),
            Value("outer_radius", BitConverter.GetBytes(MathF.Min(b.Width, b.Depth) / 2)),
            new NewProperty(ZoneProperty.ValueType, TriggerBox, box),
            Text("jump_pad_type", "Set"),
        ]);
    }

    /// <summary>
    /// An effect_streaming_node, as the campaign's (Mission_06, Mission_08A): it loads a streamed effect (effects.xtbl's
    /// Streaming_Category) while its zone is in, so the script can play it there. Properties: an unnamed u8 1
    /// (0x43EE9014), oP, Streamed_Effect.
    /// </summary>
    internal static ZoneObject EffectStreamer(ZoneFile zone, uint handle, Vector3 at, string effect) =>
        Add(zone, "effect_streaming_node", handle, at, 0.5f,
        [
            new NewProperty(ZoneProperty.ValueType, 0x43EE9014, [1]),
            Place(at, 0),
            Text("Streamed_Effect", effect),
        ]);

    /// <summary>A trigger_region sphere, as the campaign's mission layers have them.</summary>
    internal static ZoneObject Trigger(ZoneFile zone, uint handle, Vector3 at, float r)
    {
        byte[] box = new byte[24];
        for (int i = 0; i < 3; i++)
        {
            BitConverter.TryWriteBytes(box.AsSpan(i * 4), -r);
            BitConverter.TryWriteBytes(box.AsSpan(12 + i * 4), r);
        }
        return Add(zone, "trigger_region", handle, at, r,
        [
            Value("enabled", [1]),
            Text("trigger_shape", "sphere"),
            Value("jump_pad_velocity", new byte[12]),
            Place(at, 0),
            Value("outer_radius", BitConverter.GetBytes(r)),
            new NewProperty(ZoneProperty.ValueType, TriggerBox, box),
            Text("jump_pad_type", "Set"),
        ]);
    }

    /// <summary>
    /// A squad spawn node, as Path to War's (its "Move Attack" orders made "Standard", see the class); a monster
    /// closet's as the campaign's ("Immediate Attack", the player known, leash High). Otherwise its default_orders are
    /// the squad's orders (an order that takes a place reads it from what the node hangs under), its leash and whether it
    /// knows where the player is as set; a spawn wave's squads (spawned by the wave, with no orders from the script)
    /// rush the player unless told otherwise, and know where they are.
    /// </summary>
    internal static NewProperty[] SquadNode(SquadPlacement squad, bool closet, bool ally = false, bool wave = false) =>
    [
        Text("squad_def", squad.Squad.Trim()),
        Text("special_anim_state", "Default"),
        Value("prefer_leap_combat", [0]),
        Value("spawn_on_leap_node", [0]),
        Value("scripted_weapon_equip", [0]),
        Text("respawn_speed", "None"),
        Place(squad.At, 0),
        Value("spawn_prob", BitConverter.GetBytes(0)),
        Value("no_reassignment", [0]),
        Text("exo_type", squad.Riding == VehicleKind.Exo && squad.RideType.Trim().Length > 0 ? squad.RideType.Trim() : "rf_exo"),
        Value("squad_vehicle", [(byte)(squad.Riding == VehicleKind.Vehicle ? 1 : 0)]),
        Text("vehicle_type", squad.Riding == VehicleKind.Vehicle && squad.RideType.Trim().Length > 0 ? squad.RideType.Trim() : "Default Guerilla"),
        Value("force_player_knowledge", [(byte)(closet || wave || squad.KnowsPlayer ? 1 : 0)]),
        Value("squad_exo", [(byte)(squad.Riding == VehicleKind.Exo ? 1 : 0)]),
        Text("ambient_action_type", "civ_stand_greet_b"),
        Text("default_orders", closet || (wave && squad.Orders == SquadOrders.Default) ? "Immediate Attack" : SquadOrderNames.GameName(squad.Orders, ally)),
        Text("leash_distance", squad.Leash.Trim().Length > 0 ? squad.Leash.Trim() : closet ? "High" : "None"),
    ];

    /// <summary>
    /// A patrol's route, as the campaign's: a PATROL navpoint at each point (just_pos, navpoint_data version 4, obj_links to
    /// the points before and after it: an open chain, walked back and forth or looped by the patrol's looping_patrol), and
    /// the object_patrol at the first naming it (patrol_start), facing the second; the squad's node hangs under the patrol.
    /// </summary>
    static ZoneObject PatrolRoute(ZoneFile zone, Func<uint> newHandle, SquadPlacement q)
    {
        IReadOnlyList<Vector3> points = q.PathPoints;
        uint[] handles = points.Select(_ => newHandle()).ToArray();
        for (int i = 0; i < points.Count; i++)
        {
            var links = new List<uint>();
            if (i > 0) links.Add(handles[i - 1]);
            if (i + 1 < points.Count) links.Add(handles[i + 1]);
            byte[] at = new byte[12];
            for (int k = 0; k < 3; k++) BitConverter.TryWriteBytes(at.AsSpan(k * 4), k == 0 ? points[i].X : k == 1 ? points[i].Y : points[i].Z);
            Add(zone, "Navpoint", handles[i], points[i], 0.5f,
            [
                Value("just_pos", at),
                new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("navpoint_data"), PatrolNavpointData()),
                new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("obj_links"), [.. links.SelectMany(BitConverter.GetBytes)]),
            ]);
        }
        Vector3 way = points[1] - points[0];
        float facing = MathF.Atan2(way.X, way.Z) * 180 / MathF.PI;
        return Add(zone, "object_patrol", newHandle(), points[0], 0.5f,
        [
            Value("looping_patrol", [(byte)(q.Loop ? 1 : 0)]),
            Value("combat_ready", [(byte)(q.WeaponsReady ? 1 : 0)]),
            Value("patrol_start", BitConverter.GetBytes(handles[0])),
            Place(points[0], facing),
            Value("no_check_in", [1]),
            Value("override_patrol", [1]),
        ]);
    }

    /// <summary>A patrol navpoint's navpoint_data as the campaign's (Mission_04's): version 4, PATROL, radius 0.85, speed 3, on no navigation cell.</summary>
    static byte[] PatrolNavpointData()
    {
        byte[] d = new byte[40];
        BitConverter.TryWriteBytes(d.AsSpan(0), 4);
        BitConverter.TryWriteBytes(d.AsSpan(4), 1);
        d[9] = 0xD6; d[10] = 0xD7;
        BitConverter.TryWriteBytes(d.AsSpan(12), 0.85f);
        BitConverter.TryWriteBytes(d.AsSpan(16), 3f);
        BitConverter.TryWriteBytes(d.AsSpan(20), 1);
        for (int k = 32; k < 40; k++) d[k] = 0xFF;
        return d;
    }

    /// <summary>An area for a squad to guard, as the campaign's: an object_bounding_box (bounding_box_type None, BB from the ground up 10 m).</summary>
    static ZoneObject GuardBox(ZoneFile zone, uint handle, Vector3 at, float r)
    {
        byte[] box = new byte[24];
        float[] values = [-r, 0, -r, r, 10, r];
        for (int k = 0; k < 6; k++) BitConverter.TryWriteBytes(box.AsSpan(k * 4), values[k]);
        return Add(zone, "object_bounding_box", handle, at, r, [Text("bounding_box_type", "None"), Place(at, 0), Value("BB", box)]);
    }

    /// <summary>
    /// A spawn wave's properties, in the order the campaign's have them: each of its 10 waves' trigger, points and delays
    /// (unused waves 0), and how many waves it has (an unnamed int, 0x2E3A55FA).
    /// </summary>
    static IReadOnlyList<NewProperty> WaveProperties(IReadOnlyList<SpawnWave> waves, Vector3 at)
    {
        string[] order =
        [
            "wave_4_max_delay", "wave_4_trigger", "wave_6_min_delay", "wave_2_points", "wave_8_trigger", "wave_10_trigger", "wave_9_min_delay",
            "wave_3_trigger", "wave_5_trigger", "wave_4_points", "wave_9_trigger", "wave_10_max_delay", "wave_6_trigger", "wave_2_min_delay",
            "wave_1_max_delay", "wave_1_min_delay", "OP", "wave_7_min_delay", "wave_6_points", "wave_8_max_delay", "wave_3_points",
            "wave_2_max_delay", "wave_5_max_delay", "wave_7_trigger", "wave_10_min_delay", "wave_9_points", "wave_4_min_delay",
            "wave_3_min_delay", "wave_1_points", "#count", "wave_6_max_delay", "wave_8_min_delay", "wave_3_max_delay", "wave_1_trigger",
            "wave_7_points", "wave_8_points", "wave_9_max_delay", "wave_2_trigger", "wave_10_points", "wave_7_max_delay", "wave_5_min_delay",
            "wave_5_points",
        ];
        int count = Math.Min(waves.Count, SpawnWave.MostWaves);
        var properties = new List<NewProperty>();
        foreach (string name in order)
        {
            if (name == "OP") { properties.Add(Place(at, 0)); continue; }
            if (name == "#count") { properties.Add(new NewProperty(ZoneProperty.ValueType, 0x2E3A55FA, BitConverter.GetBytes(count))); continue; }
            string[] bits = name.Split('_');  // wave, n, what(, delay)
            int n = int.Parse(bits[1]) - 1;
            SpawnWave? w = n < count ? waves[n] : null;
            byte[] value = bits[2] switch
            {
                "trigger" => BitConverter.GetBytes(w?.Trigger ?? 0),
                "points" => BitConverter.GetBytes(w?.Points ?? 0),
                "min" => BitConverter.GetBytes(w?.MinDelay ?? 0f),
                _ => BitConverter.GetBytes(w?.MaxDelay ?? 0f),
            };
            properties.Add(Value(name, value));
        }
        return properties;
    }

    internal static NewProperty Text(string name, string text) =>
        new(ZoneProperty.TextType, NameHashes.PropertyHash(name), [.. Encoding.Latin1.GetBytes(text), 0]);

    internal static NewProperty Value(string name, byte[] value) => new(ZoneProperty.ValueType, NameHashes.PropertyHash(name), value);

    /// <summary>"oP": where, then the rotation's rows (right, up, forward), turned around the up axis by degrees.</summary>
    internal static NewProperty Place(Vector3 at, float facingDegrees)
    {
        float a = facingDegrees * MathF.PI / 180, s = MathF.Sin(a), c = MathF.Cos(a);
        float[] values = [at.X, at.Y, at.Z, c, 0, -s, 0, 1, 0, s, 0, c];
        byte[] bytes = new byte[48];
        for (int i = 0; i < 12; i++) BitConverter.TryWriteBytes(bytes.AsSpan(i * 4), values[i]);
        return Value("oP", bytes);
    }

    // ---- The script ----------------------------------------------------------------------------------

    internal static LogicValue Obj(ZoneObject o) => new() { Type = LogicValueType.Object, Handle = o.Handle, HandleNumber = (int)o.Number };
    internal static LogicValue Obj(uint handle, uint number) => new() { Type = LogicValueType.Object, Handle = handle, HandleNumber = (int)number };
    internal static LogicValue Ms(float seconds) => LogicValue.OfWhole((int)MathF.Round(seconds * 1000));

    internal static LogicCall Act(string function, params LogicValue[] args)
    {
        LogicCall call = LogicCall.NewAction(function);
        call.Arguments.AddRange(args);
        return call;
    }

    internal static LogicCondition Test(string function, params LogicValue[] args)
    {
        LogicCall call = LogicCall.NewTest(function);
        call.Arguments.AddRange(args);
        return LogicCondition.Test(call);
    }

    internal static LogicCondition Not(LogicCondition c) { c.Kind = LogicConditionKind.NotTest; return c; }

    internal static LogicCondition Join(LogicConditionKind kind, IReadOnlyList<LogicCondition> parts) =>
        parts.Count == 1 ? parts[0] : new LogicCondition { Kind = kind, Left = parts[0], Right = Join(kind, parts.Skip(1).ToList()) };

    internal static void Edge(LogicState from, LogicState to, LogicCondition condition, float wait = 0)
    {
        LogicEdge edge = LogicObject.NewEdge(from, to);
        edge.Condition = condition;
        edge.MinWait = edge.MaxWait = wait;
        from.Edges.Add(edge);
    }

    static LogicScript Script(CustomMission mission, List<Parts> parts, ZoneObject? areaTrigger, ZoneObject? startVehicle, uint owner)
    {
        var script = new LogicScript { Owner = owner };
        var eventMachines = new List<LogicObject>();
        var machine = LogicObject.NewStateMachine(MachineName);
        script.Objects.Add(machine);
        LogicState start = machine.States[0];

        // Each objective's first and last states, made first so the edges can name the next one's; and the states before
        // its first: a wait (for a time, or for the player to reach an area), then its briefing.
        var begins = new List<LogicState>();
        var ends = new List<LogicState>();
        var entries = new List<LogicState>();  // where each objective is gone into: its wait, its briefing, or itself
        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            MissionObjective objective = mission.Objectives[i];
            LogicState? wait = objective.StartsWhen != ObjectiveStart.Now ? machine.AddState($"O{i + 1}_Wait") : null;
            LogicState? brief = objective.Briefing.Trim().Length > 0 ? machine.AddState($"O{i + 1}_Brief") : null;
            begins.Add(machine.AddState($"O{i + 1}"));
            ends.Add(machine.AddState($"O{i + 1}_Done"));
            LogicState begin = begins[^1];
            entries.Add(wait ?? brief ?? begin);
            if (brief != null)
            {
                brief.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(BriefingId(mission, i))));
                Edge(brief, begin, Test("ec_always_true"), objective.BriefingSeconds);
                begin.OnEnter.Add(Act("sf_hf_remove_help_message"));
            }
            if (wait != null)
            {
                LogicState after = brief ?? begin;
                if (objective.StartsWhen == ObjectiveStart.AfterDelay)
                    Edge(wait, after, Test("ec_always_true"), objective.StartDelay);
                else
                {
                    Parts p = parts[i];
                    wait.OnEnter.Add(Act("sf_of_highlight_objective", Obj(p.StartMarker!), LogicValue.OfText("waypoint")));
                    wait.OnEnter.Add(Act("sf_set_gps_destination_object", Obj(p.StartMarker!)));
                    wait.OnExit.Add(Act("sf_of_remove_highlight", Obj(p.StartMarker!)));
                    wait.OnExit.Add(Act("sf_unset_gps_destination", Obj(p.StartMarker!)));
                    Edge(wait, after, Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(p.StartTrigger!)));
                }
            }
        }
        LogicState done = machine.AddState("Done");
        done.OnEnter.Add(Act("sf_of_remove_all_highlights"));
        string completeReason = CompleteReasonFor(mission);
        if (completeReason == CompleteReason)  // the mission-over screen (or, played from a hub, back to it)
        {
            done.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(HubCompleteId)));  // (played from a hub: shown as it comes back)
            done.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(CompleteReason)));
        }
        else
        {
            // A moment for the last objective's line, then the loader shows MISSION COMPLETE (the mission-over screen,
            // whose CONTINUE closes it) and ends the mission in place: the level plays on with none on, or the next
            // mission starts in it.
            LogicState ended = machine.AddState("Ended");
            Edge(done, ended, Test("ec_always_true"), 2);
            ended.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(completeReason)));
        }
        // From a hub the mission starts with the screen faded out (the hub ended with the mission's terminate) and the
        // giver's "press X" line up: both put right.
        start.OnEnter.Add(Act("sf_hud_fade_in", LogicValue.OfNumber(1)));
        start.OnEnter.Add(Act("sf_pf_show_use_message", LogicValue.OfBoolean(false)));
        // Failed: a state for each reason (out of time, an ally killed, the target destroyed).
        var failures = new Dictionary<string, LogicState>();
        LogicState? failed = null;
        LogicState Failed(string reason = FailedTimeReason)
        {
            if (failures.TryGetValue(reason, out LogicState? known)) return known;
            LogicState f = machine.AddState(reason == FailedTimeReason ? "Failed" : reason == FailedAllyReason ? "Failed_Ally" : "Failed_Target");
            f.OnEnter.Add(Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), LogicValue.OfText(TimeLimitId(mission))));
            f.OnEnter.Add(Act("sf_of_remove_all_highlights"));
            if (mission.LockInVehicle && startVehicle != null) f.OnEnter.Add(Act("sf_pf_lock_player_in_vehicle", LogicValue.OfBoolean(false)));
            f.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(HubFailedId)));
            f.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(reason)));
            failures[reason] = f;
            failed ??= f;
            return f;
        }

        // The player as the mission has them: weapons, upgrade tier; salvage when it's complete.
        if (mission.ResetWeapons) start.OnEnter.Add(Act("sf_pf_player_reset_all_weapons"));
        for (int w = 0; w < mission.Weapons.Count; w++)
            start.OnEnter.Add(Act("sf_pf_give_player_weapon", LogicValue.OfText(mission.Weapons[w].Trim()), LogicValue.OfBoolean(w == 0)));
        if (mission.UpgradeTier > 0) start.OnEnter.Add(Act("sf_player_set_upgrade_tier", LogicValue.OfWhole(mission.UpgradeTier)));
        if (mission.RewardSalvage > 0) done.OnEnter.Insert(0, Act("sf_pf_give_salvage", LogicValue.OfWhole(mission.RewardSalvage)));
        if (mission.LockInVehicle && startVehicle != null) done.OnEnter.Insert(0, Act("sf_pf_lock_player_in_vehicle", LogicValue.OfBoolean(false)));

        // Start: from a checkpoint the game started again at (the player died after it), on to the objective after it,
        // as Path to War's missions go on on ec_gem_mission_checkpoint_restore; else, after a few seconds for the
        // mission's spawn resource (its people) to stream in (a squad asked for before then isn't made), the first.
        // (The event is caught at once, then the same few seconds' wait in a state of its own.)
        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            // A checkpoint area: the objective again, from its start.
            if (parts[i].AreaCheckpoint > 0)
            {
                LogicState restored = machine.AddState($"Restore_{parts[i].AreaCheckpoint}");
                restored.X = 70; restored.Y = 160 + 80 * parts[i].AreaCheckpoint;
                Edge(start, restored, Test("ec_gem_mission_checkpoint_restore", LogicValue.OfText(mission.Name), LogicValue.OfWhole(parts[i].AreaCheckpoint)));
                Edge(restored, entries[i], Test("ec_always_true"), 3);
            }
            if (parts[i].Checkpoint > 0)
            {
                LogicState restored = machine.AddState($"Restore_{parts[i].Checkpoint}");
                restored.X = 70; restored.Y = 160 + 80 * parts[i].Checkpoint;
                Edge(start, restored, Test("ec_gem_mission_checkpoint_restore", LogicValue.OfText(mission.Name), LogicValue.OfWhole(parts[i].Checkpoint)));
                Edge(restored, i + 1 < entries.Count ? entries[i + 1] : done, Test("ec_always_true"), 3);
            }
        }
        // CHECKPOINT REACHED on the HUD for a few seconds whenever one is saved (a machine of its own, told by a variable).
        int checkpointShown = -1;
        if (parts.Any(p => p.Checkpoint > 0 || p.AreaCheckpoint > 0))
        {
            checkpointShown = script.Variables.Count;
            script.Variables.Add(new LogicValue { Name = "CheckpointShown", Type = LogicValueType.Boolean });
            eventMachines.Add(CheckpointMessageMachine(checkpointShown));
        }
        Edge(start, entries.Count > 0 ? entries[0] : done, Test("ec_always_true"), 3);

        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            MissionObjective objective = mission.Objectives[i];
            Parts p = parts[i];
            LogicState begin = begins[i], end = ends[i];
            LogicState next = i + 1 < entries.Count ? entries[i + 1] : done;
            LogicValue text = LogicValue.OfText(ObjectiveId(mission, i));
            begin.OnEnter.Add(Act("sf_mf_mission_objective_add", text));
            end.OnEnter.Add(Act("sf_mf_mission_objective_complete", text.Clone(), LogicValue.OfBoolean(true)));
            Edge(end, next, Test("ec_always_true"), 1.5f);
            var states = new List<LogicState> { begin };  // the objective's states, but its last (for a time limit)

            // Done: objects of the level taken away (a force field switched off), and its checkpoint.
            foreach (LevelObject gone in objective.RemoveWhenDone)
                end.OnEnter.Add(gone.Class.Equals("object_force_field", StringComparison.OrdinalIgnoreCase)
                    ? Act("sf_ff_activate_force_field", Obj(gone.Handle, gone.Number), LogicValue.OfBoolean(false))
                    : Act("sf_of_delete_object", Obj(gone.Handle, gone.Number)));
            if (p.Checkpoint > 0)
            {
                end.OnEnter.Add(Act("sf_mf_checkpoint_save_index", LogicValue.OfWhole(p.Checkpoint)));
                end.OnEnter.Add(SetVariable(checkpointShown, true));
            }

            // Its scripted events, each a state machine of its own beside the mission's: the objective tells them it has
            // started and that it is done with two of the script's variables (sf_vf_set_boolean into the variable,
            // ec_variable_boolean on it, as the campaign's scripts pass word between their machines).
            // (Its checkpoint area is watched by a machine of its own too, told the same way.)
            if (objective.Events.Count > 0 || p.AreaCheckpoint > 0)
            {
                int started = script.Variables.Count, finished = started + 1;
                script.Variables.Add(new LogicValue { Name = $"Started{i + 1}", Type = LogicValueType.Boolean });
                script.Variables.Add(new LogicValue { Name = $"Done{i + 1}", Type = LogicValueType.Boolean });
                begin.OnEnter.Insert(0, SetVariable(started, true));
                end.OnEnter.Insert(0, SetVariable(finished, true));
                for (int e = 0; e < objective.Events.Count; e++)
                    eventMachines.Add(EventMachine(mission, i, e, objective.Events[e], p, started, finished));
                if (p.AreaCheckpoint > 0)
                    eventMachines.Add(CheckpointAreaMachine(i, p, started, finished, checkpointShown));
            }

            LogicCondition Killed() => Join(LogicConditionKind.Or, p.Nodes.Select(n => Test("ec_gem_squad_killed", Obj(n))).ToList());

            // One state per kill: each squad's "killed" event moves one on; the other way on (none alive: a squad's
            // object can outlive its people) from each.
            void CountKills(LogicState from, Func<LogicCondition> noneLeft, string prefix)
            {
                LogicState counting = from;
                for (int k = 1; k < p.Nodes.Count; k++)
                {
                    LogicState killed = machine.AddState($"{prefix}{k}");
                    states.Add(killed);
                    Edge(counting, killed, Killed());
                    Edge(counting, end, noneLeft(), counting == begin ? 2 : 1);
                    counting = killed;
                }
                Edge(counting, end, Killed());
                Edge(counting, end, noneLeft(), counting == begin ? 2 : 1);
            }

            void SpawnAndAttack()
            {
                foreach (ZoneObject node in p.Nodes) begin.OnEnter.Add(Act("sf_spawn_squad", Obj(node)));
                foreach (ZoneObject node in p.Nodes)
                {
                    begin.OnEnter.AddRange(OrdersFor(p, node, ally: false));
                    begin.OnEnter.Add(Act("sf_of_highlight_squad", Obj(node), LogicValue.OfText("attack_large")));
                }
                foreach (ZoneObject node in p.Nodes) end.OnEnter.Add(Act("sf_of_remove_squad_highlight", Obj(node)));
            }

            // The game's spawn waves: the wave started with its squads' nodes (an array of them) as its first squads and
            // its pool; stopped when the objective is done.
            void StartWaves()
            {
                var array = new LogicArray { Most = p.Nodes.Count, Name = new FixedText(p.Array!), Unknown = 3 };
                foreach (ZoneObject node in p.Nodes) array.Elements.Add(Obj(node));
                script.Arrays.Add(array);
                begin.OnEnter.Add(Act("sf_spawn_wave_start", Obj(p.Wave!), LogicValue.OfText(p.Array!)));
                begin.OnEnter.Add(Act("sf_spawn_wave_pool", Obj(p.Wave!), LogicValue.OfText(p.Array!)));
                end.OnEnter.Insert(0, Act("sf_spawn_wave_end", Obj(p.Wave!)));
            }

            // Its vehicles and exos spawned (a turret is there with the layer)
            foreach (var (v, node) in p.Vehicles) begin.OnEnter.AddRange(SpawnVehicle(v, node));
            // Attackers: spawned and set on the player (they aren't what it's about: not counted)
            if (objective.TakesAttackers)
                foreach (ZoneObject node in p.Nodes)
                {
                    begin.OnEnter.Add(Act("sf_spawn_squad", Obj(node)));
                    begin.OnEnter.AddRange(OrdersFor(p, node, ally: false));
                }
            // Allies: spawned (with their orders, but an escort's), marked to defend; killed, the mission is failed
            foreach (ZoneObject node in p.Allies)
            {
                begin.OnEnter.Add(Act("sf_spawn_squad", Obj(node)));
                if (objective.Kind != ObjectiveKind.Escort) begin.OnEnter.AddRange(OrdersFor(p, node, ally: true));
                begin.OnEnter.Add(Act("sf_of_highlight_squad", Obj(node), LogicValue.OfText("defend_medium")));
                end.OnEnter.Add(Act("sf_of_remove_squad_highlight", Obj(node)));
            }
            void AlliesMustLive()
            {
                if (p.Allies.Count == 0) return;
                foreach (LogicState st in states)
                    Edge(st, Failed(FailedAllyReason), Join(LogicConditionKind.Or, p.Allies.Select(n => Test("ec_gem_squad_killed", Obj(n))).ToList()));
            }
            void Countdown(string timer)
            {
                begin.OnEnter.Add(Act("sf_lf_start_local_timer", LogicValue.OfText(timer), Ms(objective.Seconds)));
                begin.OnEnter.Add(Act("sf_gf_hud_set_countdown", Ms(objective.Seconds), text.Clone()));
                end.OnEnter.Insert(0, Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), text.Clone()));
                Edge(begin, end, Test("ec_timer_has_expired", LogicValue.OfText(timer)));
            }

            switch (objective.Kind)
            {
                case ObjectiveKind.Protect:
                    Countdown($"Hold{i + 1}");
                    AlliesMustLive();
                    break;

                case ObjectiveKind.Escort:
                    foreach (ZoneObject node in p.Allies)
                        begin.OnEnter.Add(Act("sf_af_orders", Obj(node), LogicValue.OfText("Move Attack"), Obj(p.Marker!)));
                    begin.OnEnter.Add(Act("sf_of_highlight_objective", Obj(p.Marker!), LogicValue.OfText("waypoint")));
                    begin.OnEnter.Add(Act("sf_set_gps_destination_object", Obj(p.Marker!)));
                    end.OnEnter.Insert(0, Act("sf_of_remove_highlight", Obj(p.Marker!)));
                    end.OnEnter.Insert(1, Act("sf_unset_gps_destination", Obj(p.Marker!)));
                    // (After a moment: the squads are made a little after they're asked for.)
                    Edge(begin, end, Join(LogicConditionKind.And, p.Allies.Select(n => Test("ec_squad_is_in_trigger", Obj(n), Obj(p.Trigger!))).ToList()), 3);
                    AlliesMustLive();
                    break;

                case ObjectiveKind.Defend:
                {
                    LogicValue target() => Obj(objective.Target, objective.TargetNumber);
                    begin.OnEnter.Add(Act("sf_of_highlight_objective", target(), LogicValue.OfText("repair")));
                    end.OnEnter.Insert(0, Act("sf_of_remove_highlight", target()));
                    Countdown($"Hold{i + 1}");
                    foreach (LogicState st in states)
                        Edge(st, Failed(FailedTargetReason), Join(LogicConditionKind.Or,
                        [
                            Test("ec_gem_building_destroyed", target()),
                            Test("ec_object_link_percent_destroyed", target(), LogicValue.OfNumber(0.9f)),
                        ]));
                    break;
                }

                case ObjectiveKind.UseConsole:
                {
                    // In its sphere the game's "press X" line shows; pressed there, it's done.
                    LogicState there = machine.AddState($"O{i + 1}_At");
                    states.Add(there);
                    begin.OnEnter.Add(Act("sf_of_highlight_objective", Obj(p.Marker!), LogicValue.OfText("waypoint")));
                    begin.OnEnter.Add(Act("sf_set_gps_destination_object", Obj(p.Marker!)));
                    end.OnEnter.Insert(0, Act("sf_of_remove_highlight", Obj(p.Marker!)));
                    end.OnEnter.Insert(1, Act("sf_unset_gps_destination", Obj(p.Marker!)));
                    LogicCondition In() => Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(p.Trigger!));
                    there.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(UseId(mission, i)), LogicValue.OfBoolean(true)));
                    there.OnExit.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(UseId(mission, i)), LogicValue.OfBoolean(false)));
                    Edge(begin, there, In());
                    Edge(there, begin, Not(In()));
                    Edge(there, end, Test("ec_custom_control_action_triggered"));
                    break;
                }

                case ObjectiveKind.EnterVehicle:
                {
                    var (v, node) = p.Vehicles[0];
                    begin.OnEnter.Add(Act("sf_of_highlight_objective", Obj(node), LogicValue.OfText("waypoint")));
                    end.OnEnter.Insert(0, Act("sf_of_remove_highlight", Obj(node)));
                    Edge(begin, end, v.Kind == VehicleKind.Exo
                        ? Join(LogicConditionKind.Or, [Test("ec_player_is_in_specific_vehicle", Obj(node)), Test("ec_player_is_in_any_exo")])
                        : Join(LogicConditionKind.Or, [Test("ec_player_is_in_specific_vehicle", Obj(node)), Test("ec_gem_player_enters_vehicle", Obj(node))]), 1);
                    break;
                }

                case ObjectiveKind.DestroyVehicles:
                {
                    foreach (var (v, node) in p.Vehicles)
                    {
                        begin.OnEnter.Add(Act("sf_of_highlight_objective", Obj(node), LogicValue.OfText("attack_large")));
                        end.OnEnter.Insert(0, Act("sf_of_remove_highlight", Obj(node)));
                    }
                    // A boss health bar for the first: its health read each frame into a variable, shown on the bar.
                    var eachFrame = new List<LogicCall>();
                    if (objective.BossName.Trim().Length > 0 && p.Vehicles[0].Vehicle.Kind == VehicleKind.Vehicle)
                    {
                        int health = script.Variables.Count;
                        script.Variables.Add(new LogicValue { Name = $"Boss{i + 1}", Type = LogicValueType.Number, Form = 1 });
                        begin.OnEnter.Add(Act("sf_of_set_boss_health_name", LogicValue.OfText(BossId(mission, i))));
                        end.OnEnter.Insert(0, Act("sf_of_clear_boss_health"));
                        LogicCall read = Act("sf_of_get_vehicle_health_pct", Obj(p.Vehicles[0].Node));
                        read.Result = health;
                        eachFrame.Add(read);
                        eachFrame.Add(Act("sf_of_set_boss_health", LogicValue.OfVariable(health)));
                    }
                    begin.EachFrame.AddRange(eachFrame);
                    // One state per vehicle destroyed (each one's event moves one on)
                    LogicCondition AnyDestroyed() => Join(LogicConditionKind.Or, p.Vehicles.Select(x => VehicleDestroyed(x.Vehicle, x.Node)).ToList());
                    LogicState counting = begin;
                    for (int k = 1; k < p.Vehicles.Count; k++)
                    {
                        LogicState gone = machine.AddState($"O{i + 1}_V{k}");
                        states.Add(gone);
                        gone.EachFrame.AddRange(eachFrame);
                        Edge(counting, gone, AnyDestroyed());
                        counting = gone;
                    }
                    Edge(counting, end, AnyDestroyed());
                    break;
                }

                case ObjectiveKind.KillSquads when p.Wave != null:
                {
                    // Waves: once the last has come (ec_gem_spawn_wave_complete), done when none of its squads are left.
                    StartWaves();
                    LogicState last = machine.AddState($"O{i + 1}_Last");
                    states.Add(last);
                    Edge(begin, last, Test("ec_gem_spawn_wave_complete", Obj(p.Wave!)));
                    Edge(last, end, Test("ec_ar_n_squads_left_alive", LogicValue.OfWhole(0), LogicValue.OfText(p.Array!)), 2);
                    break;
                }

                case ObjectiveKind.KillSquads:
                    SpawnAndAttack();
                    CountKills(begin, () => Join(LogicConditionKind.And, p.Nodes.Select(n => Not(Test("ec_squad_is_alive", Obj(n)))).ToList()), $"O{i + 1}_K");
                    break;

                case ObjectiveKind.MonsterCloset:
                {
                    var array = new LogicArray { Most = p.Nodes.Count, Name = new FixedText(p.Array!), Unknown = 3 };
                    foreach (ZoneObject node in p.Nodes) array.Elements.Add(Obj(node));
                    script.Arrays.Add(array);
                    begin.OnEnter.Add(Act("sf_monster_closet_register", Obj(p.Closet!), LogicValue.OfText(p.Array!)));
                    begin.OnEnter.Add(Act("sf_monster_closet_activate", Obj(p.Closet!)));
                    // Once it has spawned, its kills are counted (none left in its array the other way on, as the campaign's).
                    LogicState spawned = machine.AddState($"O{i + 1}_S");
                    states.Add(spawned);
                    Edge(begin, spawned, Test("ec_gem_monster_closet_spawned", Obj(p.Closet!)));
                    CountKills(spawned, () => Test("ec_ar_n_squads_left_alive", LogicValue.OfWhole(0), LogicValue.OfText(p.Array!)), $"O{i + 1}_K");
                    break;
                }

                case ObjectiveKind.Survive:
                {
                    if (p.Wave != null) StartWaves();
                    else SpawnAndAttack();
                    string timer = $"Hold{i + 1}";
                    begin.OnEnter.Add(Act("sf_lf_start_local_timer", LogicValue.OfText(timer), Ms(objective.Seconds)));
                    begin.OnEnter.Add(Act("sf_gf_hud_set_countdown", Ms(objective.Seconds), text.Clone()));
                    end.OnEnter.Insert(0, Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), text.Clone()));
                    Edge(begin, end, Test("ec_timer_has_expired", LogicValue.OfText(timer)));
                    break;
                }

                case ObjectiveKind.ReachArea:
                    begin.OnEnter.Add(Act("sf_of_highlight_objective", Obj(p.Marker!), LogicValue.OfText("waypoint")));
                    begin.OnEnter.Add(Act("sf_set_gps_destination_object", Obj(p.Marker!)));
                    end.OnEnter.Insert(0, Act("sf_of_remove_highlight", Obj(p.Marker!)));
                    end.OnEnter.Insert(1, Act("sf_unset_gps_destination", Obj(p.Marker!)));
                    Edge(begin, end, Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(p.Trigger!)));
                    break;

                case ObjectiveKind.DestroyTarget:
                {
                    LogicValue target() => Obj(objective.Target, objective.TargetNumber);
                    begin.OnEnter.Add(Act("sf_of_highlight_objective", target(), LogicValue.OfText("destroy_large")));
                    end.OnEnter.Insert(0, Act("sf_of_remove_highlight", target()));
                    Edge(begin, end, Join(LogicConditionKind.Or,
                    [
                        Test("ec_gem_building_destroyed", target()),
                        Test("ec_object_link_percent_destroyed", target(), LogicValue.OfNumber(0.9f)),
                    ]));
                    break;
                }
            }

            // A time limit: a countdown from the objective's start; when it runs out, from any of its states, the
            // mission is failed. (Holding out is a countdown already.)
            if (objective.TimeLimit > 0 && !objective.Timed)
            {
                string timer = $"Limit{i + 1}";
                begin.OnEnter.Add(Act("sf_lf_start_local_timer", LogicValue.OfText(timer), Ms(objective.TimeLimit)));
                begin.OnEnter.Add(Act("sf_gf_hud_set_countdown", Ms(objective.TimeLimit), LogicValue.OfText(TimeLimitId(mission))));
                end.OnEnter.Insert(0, Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), LogicValue.OfText(TimeLimitId(mission))));
                foreach (LogicState s in states) Edge(s, Failed(), Test("ec_timer_has_expired", LogicValue.OfText(timer)));
            }
        }

        // Laid out on Volition's graph: an objective's states in a column, the objectives left to right.
        start.X = 70; start.Y = 80;
        for (int i = 0; i < begins.Count; i++)
        {
            int x = 70 + 180 * (i + 1), y = 160;
            begins[i].X = x; begins[i].Y = 80;
            int before = 0;
            foreach (LogicState s in machine.States.Where(s => s.Name.Text == $"O{i + 1}_Wait" || s.Name.Text == $"O{i + 1}_Brief"))
            {
                s.X = x - 60; s.Y = -60 - 70 * before++;
            }
            foreach (LogicState s in machine.States.Where(s => s.Name.Text.StartsWith($"O{i + 1}_", StringComparison.Ordinal) && s != ends[i]
                                                                 && !s.Name.Text.EndsWith("_Wait", StringComparison.Ordinal) && !s.Name.Text.EndsWith("_Brief", StringComparison.Ordinal)))
            {
                s.X = x; s.Y = y; y += 80;
            }
            ends[i].X = x; ends[i].Y = y;
        }
        done.X = 70 + 180 * (begins.Count + 1); done.Y = 80;
        int fy = 240;
        foreach (LogicState f in failures.Values) { f.X = done.X; f.Y = fy; fy += 80; }
        machine.SetFirstState(0);

        if (areaTrigger != null) script.Objects.Add(AreaMachine(mission, areaTrigger));
        if (startVehicle != null && mission.StartVehicle is { } ride) script.Objects.Add(BoardMachine(mission, ride, startVehicle));
        script.Objects.AddRange(eventMachines);
        return script;
    }

    /// <summary>
    /// The order a spawned squad is given (sf_af_orders, as the campaign's scripts give them): an enemy's default is to
    /// attack the player, an ally's to keep its own; Rush, Hold and Stalk are against the player; Patrol, Move to, Guard and
    /// Man a turret name what the node hangs under; an ambush waits by its node's orders alone.
    /// </summary>
    static IEnumerable<LogicCall> OrdersFor(Parts p, ZoneObject node, bool ally)
    {
        if (!p.Orders.TryGetValue(node, out var known))
        {
            if (!ally) yield return Act("sf_af_orders", Obj(node), LogicValue.OfText("Attack"), LogicValue.OfPlayer());
            yield break;
        }
        (SquadPlacement squad, ZoneObject? target) = known;
        // Their voice first (as the campaign's scripts set a squad's persona before its lines).
        if (squad.Voice.Trim().Length > 0)
            yield return Act("sf_af_set_voice_persona", Obj(node), LogicValue.OfText(squad.Voice.Trim()));
        switch (squad.Orders)
        {
            case SquadOrders.Default:
                if (!ally) yield return Act("sf_af_orders", Obj(node), LogicValue.OfText("Attack"), LogicValue.OfPlayer());
                break;
            case SquadOrders.Rush:
            case SquadOrders.Hold:
            case SquadOrders.Stalk:
                yield return Act("sf_af_orders", Obj(node), LogicValue.OfText(SquadOrderNames.GameName(squad.Orders, ally)), LogicValue.OfPlayer());
                break;
            case SquadOrders.Patrol:
            case SquadOrders.MoveTo:
            case SquadOrders.Guard:
            case SquadOrders.UseTurret:
                if (target != null) yield return Act("sf_af_orders", Obj(node), LogicValue.OfText(SquadOrderNames.GameName(squad.Orders, ally)), Obj(target));
                else if (!ally) yield return Act("sf_af_orders", Obj(node), LogicValue.OfText("Attack"), LogicValue.OfPlayer());
                break;
        }
    }

    static LogicCall SetVariable(int index, bool value)
    {
        LogicCall call = Act("sf_vf_set_boolean", LogicValue.OfBoolean(value));
        call.Result = index;
        return call;
    }

    /// <summary>An object's position, as an argument (a vector naming the object).</summary>
    internal static LogicValue PositionOf(ZoneObject o) => new() { Type = LogicValueType.Vector, Form = 1, Handle = o.Handle, HandleNumber = (int)o.Number };

    /// <summary>
    /// A scripted event's state machine: waiting for its objective (its "started" variable; "done" for the end), then,
    /// for a wait or an area, armed until then (called off if the objective is done first), then its actions all at
    /// once; a message is taken off the HUD after its seconds. Each event happens once.
    /// </summary>
    static LogicObject EventMachine(CustomMission mission, int objective, int index, MissionEvent ev, Parts p, int started, int finished)
    {
        var machine = LogicObject.NewStateMachine($"RFA_O{objective + 1}_Event{index + 1}");
        LogicState wait = machine.States[0];
        wait.Name = new FixedText("Wait");
        LogicState fire = machine.AddState("Happen");
        LogicState over = machine.AddState("Over");
        LogicCondition Var(int v) => Test("ec_variable_boolean", LogicValue.OfVariable(v));

        switch (ev.When)
        {
            case EventWhen.ObjectiveStarts:
                Edge(wait, fire, Var(started));
                break;
            case EventWhen.ObjectiveDone:
                Edge(wait, fire, Var(finished));
                break;
            default:
            {
                LogicState armed = machine.AddState("Armed");
                Edge(wait, armed, Var(started));
                if (ev.When == EventWhen.AfterSeconds) Edge(armed, fire, Test("ec_always_true"), ev.Seconds);
                else
                {
                    LogicValue trigger() => Obj(p.EventTriggers[ev]);
                    LogicCondition? set = ev.When switch
                    {
                        EventWhen.PlayerLeavesArea => Test("ec_gem_object_exit_trigger", LogicValue.OfPlayer(), trigger()),
                        EventWhen.EnemyEntersArea => Test("ec_gem_any_human_enter_trigger", trigger()),
                        EventWhen.AllyReachesArea when p.Allies.Count > 0 =>
                            Join(LogicConditionKind.Or, p.Allies.Select(n => Test("ec_squad_is_in_trigger", Obj(n), trigger())).ToList()),
                        EventWhen.AllyReachesArea => null,
                        _ => Test("ec_object_in_trigger", LogicValue.OfPlayer(), trigger()),
                    };
                    if (set != null) Edge(armed, fire, set);
                }
                Edge(armed, over, Var(finished));
                break;
            }
        }

        float messageSeconds = 0;
        for (int a = 0; a < ev.Actions.Count; a++)
        {
            EventAction action = ev.Actions[a];
            LogicValue name() => LogicValue.OfText(action.Name.Trim());
            switch (action.Kind)
            {
                case EventActionKind.Explosion:
                    fire.OnEnter.Add(Act("sf_pf_create_explosion", PositionOf(p.ActionPlaces[action]), name()));
                    break;
                case EventActionKind.Effect:
                    fire.OnEnter.Add(Act("sf_ef_play_effect", name(), PositionOf(p.ActionPlaces[action])));
                    break;
                case EventActionKind.Sound:
                    fire.OnEnter.Add(action.Everywhere
                        ? Act("sf_audio_play_2D", name())
                        : Act("sf_audio_play_3D_emitted", name(), PositionOf(p.ActionPlaces[action])));
                    break;
                case EventActionKind.CameraShake:
                    fire.OnEnter.Add(Act("sf_cf_shake_camera", name(), LogicValue.OfNumber(action.Intensity)));
                    break;
                case EventActionKind.Reinforcements:
                    foreach (ZoneObject node in p.ActionNodes[action]) fire.OnEnter.Add(Act("sf_spawn_squad", Obj(node)));
                    foreach (ZoneObject node in p.ActionNodes[action])
                        fire.OnEnter.AddRange(OrdersFor(p, node, ally: false));
                    break;
                case EventActionKind.Message:
                    fire.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(EventMessageId(mission, objective, index, a))));
                    messageSeconds = Math.Max(messageSeconds, action.Seconds);
                    break;
                case EventActionKind.GiveWeapon:
                    fire.OnEnter.Add(Act("sf_pf_give_player_weapon", name(), LogicValue.OfBoolean(true)));
                    break;
                case EventActionKind.Teleport:
                    fire.OnEnter.Add(Act("sf_char_teleport", LogicValue.OfPlayer(), Obj(p.ActionPlaces[action])));
                    break;
                case EventActionKind.RemoveObjects:
                    foreach (LevelObject gone in action.Objects)
                        fire.OnEnter.Add(gone.Class.Equals("object_force_field", StringComparison.OrdinalIgnoreCase)
                            ? Act("sf_ff_activate_force_field", Obj(gone.Handle, gone.Number), LogicValue.OfBoolean(false))
                            : Act("sf_of_delete_object", Obj(gone.Handle, gone.Number)));
                    break;
                case EventActionKind.Music:
                    fire.OnEnter.Add(Act("sf_audio_activate_music_trigger", name()));
                    break;
            }
        }

        // Radio lines and conversations, one after another: each waits for the one before to be over (its persona
        // quiet, or its conversation finished; a line of text alone, its seconds), or gives up after a while.
        var spoken = Enumerable.Range(0, ev.Actions.Count).Where(a => ev.Actions[a].Spoken
            && (ev.Actions[a].Kind == EventActionKind.Radio || p.Conversations.ContainsKey(ev.Actions[a]))).ToList();
        if (spoken.Count > 0)
        {
            LogicState before = fire;
            EventAction? last = null;
            for (int k = 0; k < spoken.Count; k++)
            {
                int a = spoken[k];
                EventAction action = ev.Actions[a];
                LogicState say = machine.AddState($"Say{k + 1}");
                if (last != null) LeaveSpoken(before, say, last);
                else Edge(before, say, Test("ec_always_true"));
                if (last is { Kind: EventActionKind.Radio } && last.Text.Trim().Length > 0) say.OnEnter.Add(Act("sf_hf_remove_help_message"));
                if (action.Kind == EventActionKind.Radio)
                {
                    if (action.Name.Trim().Length > 0)
                        say.OnEnter.Add(Act("sf_audio_play_persona_line", LogicValue.OfText(action.Persona.Trim()), LogicValue.OfText(action.Name.Trim())));
                    if (action.Text.Trim().Length > 0)
                        say.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(EventMessageId(mission, objective, index, a))));
                }
                else say.OnEnter.Add(Act("sf_audio_play_conversation", Obj(p.Conversations[action])));
                before = say;
                last = action;
            }
            LogicState said = machine.AddState("Said");
            LeaveSpoken(before, said, last!);
            if (last is { Kind: EventActionKind.Radio } && last.Text.Trim().Length > 0 || messageSeconds > 0)
                said.OnEnter.Add(Act("sf_hf_remove_help_message"));
            Edge(said, over, Test("ec_always_true"));
        }
        else if (messageSeconds > 0)
        {
            LogicState clear = machine.AddState("Clear");
            clear.OnEnter.Add(Act("sf_hf_remove_help_message"));
            Edge(fire, clear, Test("ec_always_true"), messageSeconds);
            Edge(clear, over, Test("ec_always_true"));
        }
        else Edge(fire, over, Test("ec_always_true"));
        int x = 70;
        foreach (LogicState st in machine.States) { st.X = x; st.Y = 80; x += 170; }
        machine.SetFirstState(0);
        return machine;

        // From a spoken action's state to the next once it's over, or after its seconds and 20 more at the latest.
        void LeaveSpoken(LogicState at, LogicState next, EventAction done)
        {
            if (done.Kind == EventActionKind.Conversation)
                Edge(at, next, Test("ec_is_conversation_finished", Obj(p.Conversations[done])), 1);
            else if (done.Name.Trim().Length > 0)
                Edge(at, next, Not(Test("ec_is_2d_persona_active", LogicValue.OfText(done.Persona.Trim()))), 1);
            else
            {
                Edge(at, next, Test("ec_always_true"), Math.Max(1, done.Seconds));
                return;
            }
            Edge(at, next, Test("ec_always_true"), Math.Max(1, done.Seconds) + 20);
        }
    }

    /// <summary>
    /// The mission's area, beside the mission's own state machine: out of its sphere, the HUD counts down; back in
    /// time, the countdown goes; not, the mission is failed.
    /// </summary>
    /// <summary>
    /// The vehicle or exo the player starts in: spawned at the start, then (once it's there: ec_vehicle_has_spawned, an
    /// exo after a moment) the player put into it (sf_pf_put_into_vehicle, as the campaign's Mission_02 and 14A), and
    /// kept in it if the mission says so.
    /// </summary>
    static LogicObject BoardMachine(CustomMission mission, VehiclePlacement ride, ZoneObject node)
    {
        var machine = LogicObject.NewStateMachine("RFA_Player_Vehicle");
        LogicState spawn = machine.States[0];
        spawn.Name = new FixedText("Spawn");
        spawn.OnEnter.AddRange(SpawnVehicle(ride, node));
        LogicState board = machine.AddState("Board");
        board.OnEnter.Add(Act("sf_pf_put_into_vehicle", Obj(node), LogicValue.OfBoolean(true), LogicValue.OfWhole(0)));
        if (mission.LockInVehicle) board.OnEnter.Add(Act("sf_pf_lock_player_in_vehicle", LogicValue.OfBoolean(true)));
        LogicState aboard = machine.AddState("Aboard");
        Edge(spawn, board, ride.Kind == VehicleKind.Exo ? Test("ec_always_true") : Test("ec_vehicle_has_spawned", Obj(node)), 1);
        Edge(board, aboard, Test("ec_always_true"), 0.5f);
        spawn.X = 70; spawn.Y = 80; board.X = 240; board.Y = 80; aboard.X = 410; aboard.Y = 80;
        machine.SetFirstState(0);
        return machine;
    }

    /// <summary>
    /// An objective's checkpoint area: once the objective has started (its "started" variable), the player walking into the
    /// area saves the checkpoint (sf_mf_checkpoint_save_index) and has CHECKPOINT REACHED shown; once, and not after the
    /// objective is done. A mission started again from it (ec_gem_mission_checkpoint_restore) goes into the objective
    /// again, which arms the area again; standing in it then saves the same checkpoint again, which keeps it as it is.
    /// </summary>
    static LogicObject CheckpointAreaMachine(int objective, Parts p, int started, int finished, int shown)
    {
        var machine = LogicObject.NewStateMachine($"RFA_O{objective + 1}_Checkpoint");
        LogicState wait = machine.States[0];
        wait.Name = new FixedText("Wait");
        LogicState armed = machine.AddState("Armed");
        LogicState saved = machine.AddState("Saved");
        LogicState over = machine.AddState("Over");
        LogicCondition Var(int v) => Test("ec_variable_boolean", LogicValue.OfVariable(v));
        saved.OnEnter.Add(Act("sf_mf_checkpoint_save_index", LogicValue.OfWhole(p.AreaCheckpoint)));
        if (shown >= 0) saved.OnEnter.Add(SetVariable(shown, true));
        Edge(wait, armed, Var(started));
        Edge(armed, saved, Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(p.CheckpointTrigger!)));
        Edge(armed, over, Var(finished));
        wait.X = 70; wait.Y = 80; armed.X = 240; armed.Y = 80; saved.X = 410; saved.Y = 80; over.X = 410; over.Y = 200;
        machine.SetFirstState(0);
        return machine;
    }

    /// <summary>CHECKPOINT REACHED in the HUD's message box for 3 seconds, each time the "shown" variable is set.</summary>
    static LogicObject CheckpointMessageMachine(int shown)
    {
        var machine = LogicObject.NewStateMachine("RFA_Checkpoint_Message");
        LogicState wait = machine.States[0];
        wait.Name = new FixedText("Wait");
        LogicState show = machine.AddState("Show");
        LogicState hide = machine.AddState("Hide");
        show.OnEnter.Add(SetVariable(shown, false));
        show.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(CheckpointReachedId)));
        hide.OnEnter.Add(Act("sf_hf_remove_help_message"));
        Edge(wait, show, Test("ec_variable_boolean", LogicValue.OfVariable(shown)));
        Edge(show, hide, Test("ec_always_true"), 3);
        Edge(hide, wait, Test("ec_always_true"));
        wait.X = 70; wait.Y = 80; show.X = 240; show.Y = 80; hide.X = 410; hide.Y = 80;
        machine.SetFirstState(0);
        return machine;
    }

    static LogicObject AreaMachine(CustomMission mission, ZoneObject trigger)
    {
        var machine = LogicObject.NewStateMachine(AreaMachineName);
        LogicState inside = machine.States[0];
        inside.Name = new FixedText("Inside");
        LogicState outside = machine.AddState("Outside");
        LogicState back = machine.AddState("Back");
        LogicState failed = machine.AddState("Failed");
        LogicValue message() => LogicValue.OfText(LeaveAreaId(mission));
        LogicCondition InArea() => Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(trigger));

        outside.OnEnter.Add(Act("sf_lf_start_local_timer", LogicValue.OfText("Leave"), Ms(mission.LeaveSeconds)));
        outside.OnEnter.Add(Act("sf_gf_hud_set_countdown", Ms(mission.LeaveSeconds), message()));
        back.OnEnter.Add(Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), message()));
        failed.OnEnter.Add(Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), message()));
        failed.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(HubFailedId)));
        failed.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(FailedAreaReason)));

        Edge(inside, outside, Not(InArea()), 0.5f);
        Edge(outside, back, InArea());
        Edge(outside, failed, Test("ec_timer_has_expired", LogicValue.OfText("Leave")));
        Edge(back, inside, Test("ec_always_true"));
        inside.X = 70; inside.Y = 80;
        outside.X = 250; outside.Y = 80;
        back.X = 250; back.Y = 200;
        failed.X = 430; failed.Y = 80;
        machine.SetFirstState(0);
        return machine;
    }
}
