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
    public const string FailedTimeReason = "RFA_FAILED_TIME";
    public const string FailedAreaReason = "RFA_FAILED_AREA";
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
    public static string BriefingId(CustomMission mission, int index) => $"RFA_{mission.Name.ToUpperInvariant()}_{index + 1}_BRIEF";
    /// <summary>A scripted event's message (objective, event, action: each from 0).</summary>
    public static string EventMessageId(CustomMission mission, int objective, int ev, int action) =>
        $"RFA_{mission.Name.ToUpperInvariant()}_{objective + 1}_E{ev + 1}_{action + 1}";

    /// <summary>How many checkpoints the mission has (its start counts as one): its missions row's Checkpoints.</summary>
    public static int CheckpointCount(CustomMission m) => 1 + m.Objectives.Take(Math.Max(0, m.Objectives.Count - 1)).Count(o => o.Checkpoint);

    /// <summary>Every string the mission's script names, with its text (for the pack's strings).</summary>
    public static IEnumerable<(string Id, string Text)> Strings(CustomMission m)
    {
        yield return (DescriptionId(m), m.Description.Trim().Length > 0 ? m.Description.Trim() : m.MenuName);
        for (int i = 0; i < m.Objectives.Count; i++)
        {
            string text = m.Objectives[i].Text.Trim();
            yield return (ObjectiveId(m, i), text.Length > 0 ? text : m.Objectives[i].DefaultText);
        }
        if (m.Objectives.Any(o => o.TimeLimit > 0 && o.Kind != ObjectiveKind.Survive)) yield return (TimeLimitId(m), "Time left");
        if (m.AreaOn) yield return (LeaveAreaId(m), "Return to the mission area");
        for (int i = 0; i < m.Objectives.Count; i++)
            if (m.Objectives[i].Briefing.Trim().Length > 0) yield return (BriefingId(m, i), m.Objectives[i].Briefing.Trim());
        for (int i = 0; i < m.Objectives.Count; i++)
            for (int e = 0; e < m.Objectives[i].Events.Count; e++)
                for (int a = 0; a < m.Objectives[i].Events[e].Actions.Count; a++)
                    if (m.Objectives[i].Events[e].Actions[a] is { Kind: EventActionKind.Message } message)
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
    public static readonly (string Id, string Text)[] HubStrings = [(HubCompleteId, "Mission complete"), (HubFailedId, "Mission failed")];

    /// <summary>What the layer holds for one objective.</summary>
    sealed class Parts
    {
        public readonly List<ZoneObject> Nodes = [];
        public ZoneObject? Trigger, Marker, Closet;
        public ZoneObject? StartTrigger, StartMarker;  // the area that starts it
        public string? Array;
        public int Checkpoint;                          // its checkpoint's index once done (1, 2, ...), or 0
        public readonly Dictionary<MissionEvent, ZoneObject> EventTriggers = [];             // events on reaching an area
        public readonly Dictionary<EventAction, ZoneObject> ActionPlaces = [];               // a dummy where an action happens
        public readonly Dictionary<EventAction, List<ZoneObject>> ActionNodes = [];          // reinforcements' spawn nodes
    }

    /// <summary>The layer's zone file.</summary>
    public static byte[] Build(CustomMission mission, int layer)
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

        // The objectives' objects
        var parts = new List<Parts>();
        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            MissionObjective objective = mission.Objectives[i];
            var p = new Parts();
            parts.Add(p);
            switch (objective.Kind)
            {
                case ObjectiveKind.KillSquads:
                case ObjectiveKind.Survive:
                    foreach (SquadPlacement squad in objective.Squads)
                        p.Nodes.Add(Add(zone, "object_squad_spawn_node", NewHandle(), squad.At, 0.5f, SquadNode(squad, closet: false)));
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
                    p.Trigger = Trigger(zone, NewHandle(), objective.AreaPosition, objective.Radius);
                    p.Marker = Add(zone, "object_dummy", NewHandle(), objective.AreaPosition, 0.5f,
                                   [Text("dummy_type", "None"), Place(objective.AreaPosition, 0)]);
                    break;
            }
            if (objective.StartsWhen == ObjectiveStart.WhenPlayerReaches)
            {
                p.StartTrigger = Trigger(zone, NewHandle(), objective.StartAreaPosition, objective.StartRadius);
                p.StartMarker = Add(zone, "object_dummy", NewHandle(), objective.StartAreaPosition, 0.5f,
                                    [Text("dummy_type", "None"), Place(objective.StartAreaPosition, 0)]);
            }
        }

        // A player start for each checkpoint, where the player starts again at it (checkpoint_index; the mission's own
        // start is 0), as Path to War's missions have them.
        int checkpoints = 0;
        for (int i = 0; i < mission.Objectives.Count; i++)
        {
            MissionObjective objective = mission.Objectives[i];
            if (!objective.Checkpoint || i + 1 >= mission.Objectives.Count) continue;  // (after the last, the mission is over)
            parts[i].Checkpoint = ++checkpoints;
            ZoneObject respawn = Add(zone, "player_start", NewHandle(), objective.RespawnPosition, 0.5f,
            [
                Text("mp_team", "Neutral"),
                Place(objective.RespawnPosition, objective.RespawnFacing),
                Value("checkpoint_index", BitConverter.GetBytes(checkpoints)),
                Value("Respawn", [1]),
                Text("mission_info", mission.Name),
                Value("hub_respawn", [0]),
                Value("activity_respawn", [0]),
                Value("initial_spawn", [0]),
                Value("indoor", [0]),
            ]);
            respawn.Flags = 1;
        }
        ZoneObject? areaTrigger = mission.AreaOn ? Trigger(zone, NewHandle(), mission.AreaPosition, mission.AreaRadius) : null;

        // The scripted events' objects: the areas that set them off, a dummy where each of their actions happens (an
        // explosion, an effect, a sound, a teleport: the script names a place by an object's position), reinforcements'
        // spawn nodes.
        for (int i = 0; i < mission.Objectives.Count; i++)
            foreach (MissionEvent ev in mission.Objectives[i].Events)
            {
                if (ev.When == EventWhen.PlayerReachesArea) parts[i].EventTriggers[ev] = Trigger(zone, NewHandle(), ev.AreaPosition, ev.Radius);
                foreach (EventAction action in ev.Actions)
                {
                    if (action.HasPlace)
                        parts[i].ActionPlaces[action] = Add(zone, "object_dummy", NewHandle(), action.AtPosition, 0.5f,
                                                            [Text("dummy_type", "None"), Place(action.AtPosition, action.Facing)]);
                    if (action.Kind == EventActionKind.Reinforcements)
                        parts[i].ActionNodes[action] = action.Squads
                            .Select(q => Add(zone, "object_squad_spawn_node", NewHandle(), q.At, 0.5f, SquadNode(q, closet: false))).ToList();
                }
            }

        // The script, on a dummy at the start
        ZoneObject owner = Add(zone, "object_dummy", NewHandle(), start, 0.5f, [Text("dummy_type", "None"), Place(start, 0)]);
        LogicScript script = Script(mission, parts, areaTrigger, owner.Handle);
        byte[] buffer = script.Write();
        if (buffer.Length > 0xFFFF) throw new InvalidOperationException($"the mission's script came to {buffer.Length:N0} bytes; a handler holds at most 65,535");
        ZoneObject handler = Add(zone, "object_logic_handler", NewHandle(), Vector3.Zero, 0.5f,
        [
            Place(Vector3.Zero, 0),
            new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("logic_handler_buffer"), buffer),
        ]);
        handler.Flags = 1;
        zone.Attach(handler, owner);
        return zone.ToBytes();
    }

    internal static ZoneObject Add(ZoneFile zone, string cls, uint handle, Vector3 at, float half, IReadOnlyList<NewProperty> properties) =>
        zone.AddNew(NameHashes.ClassHash(cls), handle, properties, at - new Vector3(half), at + new Vector3(half));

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
    /// closet's as the campaign's ("Immediate Attack", the player known, leash High).
    /// </summary>
    internal static NewProperty[] SquadNode(SquadPlacement squad, bool closet) =>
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
        Text("exo_type", "rf_exo"),
        Value("squad_vehicle", [0]),
        Text("vehicle_type", "Default Guerilla"),
        Value("force_player_knowledge", [(byte)(closet ? 1 : 0)]),
        Value("squad_exo", [0]),
        Text("ambient_action_type", "civ_stand_greet_b"),
        Text("default_orders", closet ? "Immediate Attack" : "Standard"),
        Text("leash_distance", closet ? "High" : "None"),
    ];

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

    static LogicCondition Join(LogicConditionKind kind, IReadOnlyList<LogicCondition> parts) =>
        parts.Count == 1 ? parts[0] : new LogicCondition { Kind = kind, Left = parts[0], Right = Join(kind, parts.Skip(1).ToList()) };

    internal static void Edge(LogicState from, LogicState to, LogicCondition condition, float wait = 0)
    {
        LogicEdge edge = LogicObject.NewEdge(from, to);
        edge.Condition = condition;
        edge.MinWait = edge.MaxWait = wait;
        from.Edges.Add(edge);
    }

    static LogicScript Script(CustomMission mission, List<Parts> parts, ZoneObject? areaTrigger, uint owner)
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
        done.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(HubCompleteId)));  // (played from a hub: shown as it comes back)
        done.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(CompleteReason)));
        // From a hub the mission starts with the screen faded out (the hub ended with the mission's terminate) and the
        // giver's "press X" line up: both put right.
        start.OnEnter.Add(Act("sf_hud_fade_in", LogicValue.OfNumber(1)));
        start.OnEnter.Add(Act("sf_pf_show_use_message", LogicValue.OfBoolean(false)));
        LogicState? failed = null;
        LogicState Failed()
        {
            if (failed != null) return failed;
            failed = machine.AddState("Failed");
            failed.OnEnter.Add(Act("sf_gf_hud_set_countdown", LogicValue.OfWhole(-1), LogicValue.OfText(TimeLimitId(mission))));
            failed.OnEnter.Add(Act("sf_of_remove_all_highlights"));
            failed.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(HubFailedId)));
            failed.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(FailedTimeReason)));
            return failed;
        }

        // Start: from a checkpoint the game started again at (the player died after it), on to the objective after it,
        // as Path to War's missions go on on ec_gem_mission_checkpoint_restore; else, after a few seconds for the
        // mission's spawn resource (its people) to stream in (a squad asked for before then isn't made), the first.
        // (The event is caught at once, then the same few seconds' wait in a state of its own.)
        for (int i = 0; i < mission.Objectives.Count; i++)
            if (parts[i].Checkpoint > 0)
            {
                LogicState restored = machine.AddState($"Restore_{parts[i].Checkpoint}");
                restored.X = 70; restored.Y = 160 + 80 * parts[i].Checkpoint;
                Edge(start, restored, Test("ec_gem_mission_checkpoint_restore", LogicValue.OfText(mission.Name), LogicValue.OfWhole(parts[i].Checkpoint)));
                Edge(restored, i + 1 < entries.Count ? entries[i + 1] : done, Test("ec_always_true"), 3);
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
            if (p.Checkpoint > 0) end.OnEnter.Add(Act("sf_mf_checkpoint_save_index", LogicValue.OfWhole(p.Checkpoint)));

            // Its scripted events, each a state machine of its own beside the mission's: the objective tells them it has
            // started and that it is done with two of the script's variables (sf_vf_set_boolean into the variable,
            // ec_variable_boolean on it, as the campaign's scripts pass word between their machines).
            if (objective.Events.Count > 0)
            {
                int started = script.Variables.Count, finished = started + 1;
                script.Variables.Add(new LogicValue { Name = $"Started{i + 1}", Type = LogicValueType.Boolean });
                script.Variables.Add(new LogicValue { Name = $"Done{i + 1}", Type = LogicValueType.Boolean });
                begin.OnEnter.Insert(0, SetVariable(started, true));
                end.OnEnter.Insert(0, SetVariable(finished, true));
                for (int e = 0; e < objective.Events.Count; e++)
                    eventMachines.Add(EventMachine(mission, i, e, objective.Events[e], p, started, finished));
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
                    begin.OnEnter.Add(Act("sf_af_orders", Obj(node), LogicValue.OfText("Attack"), LogicValue.OfPlayer()));
                    begin.OnEnter.Add(Act("sf_of_highlight_squad", Obj(node), LogicValue.OfText("attack_large")));
                }
                foreach (ZoneObject node in p.Nodes) end.OnEnter.Add(Act("sf_of_remove_squad_highlight", Obj(node)));
            }

            switch (objective.Kind)
            {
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
                    SpawnAndAttack();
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
            if (objective.TimeLimit > 0 && objective.Kind != ObjectiveKind.Survive)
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
        if (failed != null) { failed.X = done.X; failed.Y = 240; }
        machine.SetFirstState(0);

        if (areaTrigger != null) script.Objects.Add(AreaMachine(mission, areaTrigger));
        script.Objects.AddRange(eventMachines);
        return script;
    }

    static LogicCall SetVariable(int index, bool value)
    {
        LogicCall call = Act("sf_vf_set_boolean", LogicValue.OfBoolean(value));
        call.Result = index;
        return call;
    }

    /// <summary>An object's position, as an argument (a vector naming the object).</summary>
    static LogicValue PositionOf(ZoneObject o) => new() { Type = LogicValueType.Vector, Form = 1, Handle = o.Handle, HandleNumber = (int)o.Number };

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
                else Edge(armed, fire, Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(p.EventTriggers[ev])));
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
                        fire.OnEnter.Add(Act("sf_af_orders", Obj(node), LogicValue.OfText("Attack"), LogicValue.OfPlayer()));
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
        if (messageSeconds > 0)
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
    }

    /// <summary>
    /// The mission's area, beside the mission's own state machine: out of its sphere, the HUD counts down; back in
    /// time, the countdown goes; not, the mission is failed.
    /// </summary>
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
