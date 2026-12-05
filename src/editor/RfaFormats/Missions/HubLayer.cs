using System.Numerics;
using RfaFormats.Zones;
using static RfaFormats.Missions.MissionLayer;

namespace RfaFormats.Missions;

/// <summary>
/// A hub's objects, put into its level's own zone (the game runs a level zone's logic handlers with no mission on, as
/// the campaign's world zones'), since a hub is no mission: the level loads with none on (the loader), and its givers
/// start theirs. For each mission giver:
/// <list type="bullet">
/// <item>the person: a squad spawn node with "Wait" orders, spawned a moment after the level is in, made invulnerable
///   (sf_pf_human_set_mission_invulnerable);</item>
/// <item>an object_mission_start_node behind them naming the mission, not enabled (enabled, with no mission on, the
///   game's own "use" on it would start the mission at once: 0x8B2780's nearest available node);</item>
/// <item>a trigger_region sphere round them: inside it the game's "press X" line shows (sf_pf_show_custom_use_message
///   with the giver's line), and pressing it (ec_custom_control_action_triggered) offers the mission.</item>
/// </list>
/// Pressing shows the offer (the mission's name and description as a help message, the "press" line now "Accept the
/// mission"); pressing again takes it, walking away declines it. Taken, it goes to the loader as
/// sf_mf_mission_failure("!&lt;mission&gt;"), which starts it (none is on). Over, complete or failed, the loader ends it
/// as "mission - success" does (no GAME OVER), and the level goes on with none on: the giver's machine waits on
/// ec_mission_is_active for that.
/// The objects' handles are &lt;zone byte&gt;FD0Fxx (<see cref="IsHubObject"/>): the builder takes the old ones out and
/// puts the new ones in each time it saves.
/// </summary>
public static class HubLayer
{
    public const char OfferMark = '?';   // the loader's popup (not used: rf4_popup_create needs a menu's document)
    public const char AcceptMark = '!';  // the player took the mission: the loader starts it
    public const uint LevelMark = 0x00FD0F00, LevelMarkMask = 0x00FFFF00;
    public static bool IsHubObject(uint handle) => handle != ZoneObject.None && (handle & LevelMarkMask) == LevelMark;

    public static string TalkId(MissionHub hub, int giver) => $"RFA_{hub.Name.ToUpperInvariant()}_TALK_{giver + 1}";
    public static string DescriptionId(MissionHub hub) => $"RFA_{hub.Name.ToUpperInvariant()}_DESC";
    public static string OfferId(MissionHub hub, int giver) => $"RFA_{hub.Name.ToUpperInvariant()}_OFFER_{giver + 1}";
    public const string AcceptId = "RFA_HUB_ACCEPT";
    public static string LineId(MissionHub hub, int giver, int line) => $"RFA_{hub.Name.ToUpperInvariant()}_G{giver + 1}_L{line + 1}";
    public static string AcceptedId(MissionHub hub, int giver) => $"RFA_{hub.Name.ToUpperInvariant()}_G{giver + 1}_YES";
    public static string DeclinedId(MissionHub hub, int giver) => $"RFA_{hub.Name.ToUpperInvariant()}_G{giver + 1}_NO";

    /// <summary>Every string the hub's script names, with its text.</summary>
    public static IEnumerable<(string Id, string Text)> Strings(MissionHub hub, IEnumerable<CustomMission> missions)
    {
        yield return (DescriptionId(hub), hub.Description.Trim().Length > 0 ? hub.Description.Trim() : hub.MenuName);
        yield return (AcceptId, "Accept the mission");
        for (int i = 0; i < hub.Givers.Count; i++)
        {
            MissionGiver giver = hub.Givers[i];
            yield return (TalkId(hub, i), giver.Prompt.Trim().Length > 0 ? giver.Prompt.Trim() : "Talk");
            CustomMission? offered = missions.FirstOrDefault(m => m.Name.Equals(giver.Mission, StringComparison.OrdinalIgnoreCase));
            string title = offered?.MenuName ?? giver.Mission.Replace('_', ' ').ToUpperInvariant();
            string about = offered?.Description.Trim() ?? "";
            yield return (OfferId(hub, i), $"{title}{(about.Length > 0 ? ": " + about : "")} (press again to accept; walk away to decline)");
            for (int k = 0; k < giver.Dialog.Count; k++)
                if (giver.Dialog[k].Text.Trim().Length > 0) yield return (LineId(hub, i, k), giver.Dialog[k].Text.Trim());
            if (giver.Accepted.Text.Trim().Length > 0) yield return (AcceptedId(hub, i), giver.Accepted.Text.Trim());
            if (giver.Declined.Text.Trim().Length > 0) yield return (DeclinedId(hub, i), giver.Declined.Text.Trim());
        }
    }

    public static string LayerName(MissionHub hub, int layer) => MissionLayer.LayerName(hub.Level, hub.HandleZone, layer);

    /// <summary>
    /// The hub's layer in the pack: only a player_start (the hub's tables are a mission's, so its row has a layer); the
    /// hub's mission is never started, so it isn't loaded. Its objects are in the level (<see cref="AddToLevel"/>).
    /// </summary>
    public static byte[] Build(MissionHub hub, int layer)
    {
        if (layer is < 129 or > 255) throw new ArgumentOutOfRangeException(nameof(layer), "a mission layer's number is 129 to 255");
        var zone = ZoneFile.Create(0, 0, relationTable: false);
        uint handle = ((uint)hub.HandleZone << 24) | ((uint)layer << 16) | 0x0F01;
        ZoneObject playerStart = Add(zone, "player_start", handle, hub.StartPosition, 0.5f,
        [
            Text("mp_team", "Neutral"),
            Place(hub.StartPosition, hub.StartFacing),
            Value("checkpoint_index", BitConverter.GetBytes(0)),
            Value("Respawn", [1]),
            Text("mission_info", hub.Name),
            Value("hub_respawn", [1]),
            Value("activity_respawn", [0]),
            Value("initial_spawn", [0]),
            Value("indoor", [0]),
        ]);
        playerStart.Flags = 1;
        return zone.ToBytes();
    }

    /// <summary>The most objects the hubs of one level may put into it (handles &lt;zone&gt;FD0F01..FF).</summary>
    public const int MostObjects = 255;

    public static int ObjectCount(IEnumerable<MissionHub> hubs) => hubs.Sum(h => 2 + 3 * h.Givers.Count + h.Givers.Count(HasRing));

    static bool HasRing(MissionGiver g) => g.Ring && g.RingEffect.Trim().Length > 0;

    /// <summary>
    /// Puts the hubs' objects into their level's zone (its handle byte <paramref name="handleZone"/>), after taking out
    /// any put there before. Returns the objects added.
    /// </summary>
    public static List<ZoneObject> AddToLevel(IReadOnlyList<MissionHub> hubs, ZoneFile zone, byte handleZone)
    {
        if (ObjectCount(hubs) > MostObjects) throw new InvalidOperationException($"a level's hubs can put at most {MostObjects} objects into it (3 a giver, 4 with a ring, 2 a hub)");
        uint next = 1;
        uint NewHandle() => ((uint)handleZone << 24) | LevelMark | next++;
        // The flags the zone's handlers have (the world zones' are 0).
        ushort handlerFlags = zone.Objects.Where(o => o.ClassHash == NameHashes.ClassHash("object_logic_handler")).GroupBy(o => o.Flags)
                                  .OrderByDescending(g => g.Count()).Select(g => (ushort?)g.Key).FirstOrDefault() ?? 0;
        var added = new List<ZoneObject>();
        foreach (MissionHub hub in hubs)
        {
            var people = new List<ZoneObject>();
            var nodes = new List<ZoneObject>();
            var triggers = new List<ZoneObject>();
            foreach (MissionGiver giver in hub.Givers)
            {
                var squad = new SquadPlacement { Squad = giver.Squad, At = giver.AtPosition };
                NewProperty[] node = SquadNode(squad, closet: false);
                uint orders = NameHashes.PropertyHash("default_orders"), place = NameHashes.PropertyHash("oP");
                for (int i = 0; i < node.Length; i++)
                {
                    if (node[i].NameHash == orders) node[i] = Text("default_orders", "Wait");
                    if (node[i].NameHash == place) node[i] = Place(giver.AtPosition, giver.Facing);
                }
                ZoneObject person = Add(zone, "object_squad_spawn_node", NewHandle(), giver.AtPosition, 0.5f, node);
                people.Add(person);
                added.Add(person);
                ZoneObject startNode = Add(zone, "object_mission_start_node", NewHandle(), giver.NodePosition, 0.5f,
                [
                    Value("enabled", [0]),
                    Place(giver.NodePosition, giver.Facing),
                    Text("mission_info", giver.Mission),
                    Value("autostart", [0]),
                ]);
                nodes.Add(startNode);
                added.Add(startNode);
                ZoneObject trigger = Trigger(zone, NewHandle(), giver.AtPosition, giver.Radius);
                triggers.Add(trigger);
                added.Add(trigger);
                // The ring's effect streamed in at the node (the game's ground markers are streamed effects: without
                // this, sf_ef_play_looping plays nothing).
                if (HasRing(giver)) added.Add(EffectStreamer(zone, NewHandle(), giver.NodePosition, giver.RingEffect.Trim()));
            }
            Vector3 at = hub.Givers.Count > 0 ? hub.Givers[0].AtPosition : hub.StartPosition;
            ZoneObject owner = Add(zone, "object_dummy", NewHandle(), at, 0.5f, [Text("dummy_type", "None"), Place(at, 0)]);
            added.Add(owner);
            LogicScript script = Script(hub, people, nodes, triggers, owner.Handle);
            byte[] buffer = script.Write();
            if (buffer.Length > 0xFFFF) throw new InvalidOperationException($"hub {hub.Name}'s script came to {buffer.Length:N0} bytes; a handler holds at most 65,535");
            ZoneObject handler = Add(zone, "object_logic_handler", NewHandle(), Vector3.Zero, 0.5f,
            [
                Place(Vector3.Zero, 0),
                new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("logic_handler_buffer"), buffer),
            ]);
            handler.Flags = handlerFlags;
            zone.Attach(handler, owner);
            added.Add(handler);
        }
        return added;
    }

    /// <summary>True while any of the hub's givers' missions is on.</summary>
    static LogicCondition AnyOn(MissionHub hub)
    {
        List<LogicCondition> each = hub.Givers.Select(g => g.Mission).Distinct(StringComparer.OrdinalIgnoreCase)
            .Select(m => Test("ec_mission_is_active", LogicValue.OfText(m))).ToList();
        return each.Count == 1 ? each[0] : Join(LogicConditionKind.Or, each);
    }

    /// <summary>True while none of them is (Not only negates a single test).</summary>
    static LogicCondition NoneOn(MissionHub hub) =>
        Join(LogicConditionKind.And, hub.Givers.Select(g => g.Mission).Distinct(StringComparer.OrdinalIgnoreCase)
            .Select(m => Not(Test("ec_mission_is_active", LogicValue.OfText(m)))).ToList());

    static LogicScript Script(MissionHub hub, List<ZoneObject> people, List<ZoneObject> nodes, List<ZoneObject> triggers, uint owner)
    {
        var script = new LogicScript { Owner = owner };

        // The hub itself: the screen faded in (a mission's end faded it out), the "press X" line down, and a mission's
        // "complete" / "failed" line taken off after a few seconds.
        var hubMachine = LogicObject.NewStateMachine("RFA_Hub");
        LogicState start = hubMachine.States[0];
        start.OnEnter.Add(Act("sf_hud_fade_in", LogicValue.OfNumber(1)));
        start.OnEnter.Add(Act("sf_pf_show_use_message", LogicValue.OfBoolean(false)));
        LogicState settled = hubMachine.AddState("Settled");
        settled.OnEnter.Add(Act("sf_hf_remove_help_message"));
        Edge(start, settled, Test("ec_always_true"), 6);
        script.Objects.Add(hubMachine);

        for (int i = 0; i < hub.Givers.Count; i++)
        {
            MissionGiver giver = hub.Givers[i];
            ZoneObject person = people[i], node = nodes[i], trigger = triggers[i];
            var machine = LogicObject.NewStateMachine($"RFA_Giver{i + 1}");
            LogicState wait = machine.States[0];
            wait.Name = new FixedText("Wait");
            LogicState idle = machine.AddState("Idle");
            LogicState near = machine.AddState("Near");
            LogicState offer = machine.AddState("Offer");
            LogicState ask = machine.AddState("Ask");
            LogicState accept = machine.AddState("Accept");
            LogicValue talk() => LogicValue.OfText(TalkId(hub, i));
            LogicCondition Near() => Test("ec_object_in_trigger", LogicValue.OfPlayer(), Obj(trigger));

            // The person, once the hub's people have streamed in
            idle.OnEnter.Add(Act("sf_spawn_squad", Obj(person)));
            // Their ring: a looping effect on the start node while the mission can be taken (sf_ef_play_looping into a
            // variable, as the campaign's looping effects; stopped with sf_ef_stop_effect while a mission is on).
            int ring = -1;
            LogicCall? PlayRing()
            {
                if (ring < 0) return null;
                LogicCall play = Act("sf_ef_play_looping", LogicValue.OfText(giver.RingEffect.Trim()), PositionOf(node));
                play.Result = ring;
                return play;
            }
            if (giver.Ring && giver.RingEffect.Trim().Length > 0)
            {
                ring = script.Variables.Count;
                script.Variables.Add(new LogicValue { Name = $"Ring{i + 1}", Type = LogicValueType.Object, Handle = ZoneObject.None });
                idle.OnEnter.Add(PlayRing()!);
            }
            // (No sf_pf_human_set_mission_invulnerable: "must be called from within a mission".)
            Edge(wait, idle, Test("ec_always_true"), 3);
            // (Spawned once: the way back from Near goes to a state of its own.)
            LogicState away = machine.AddState("Away");
            Edge(idle, near, Near());
            Edge(away, near, Near());

            near.OnEnter.Add(Act("sf_pf_show_custom_use_message", talk(), LogicValue.OfBoolean(true)));
            near.OnExit.Add(Act("sf_pf_show_custom_use_message", talk(), LogicValue.OfBoolean(false)));
            Edge(near, away, Not(Near()));

            // What they say (a state a line: its text as a help message, its voice line from the person), each line
            // on after its seconds or a press, then the offer. Walking away turns it down.
            void Say(LogicState st, DialogLine line, string id)
            {
                st.OnEnter.Add(Act("sf_hf_remove_help_message"));
                if (line.Text.Trim().Length > 0) st.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(id)));
                if (line.Voice.Trim().Length > 0) st.OnEnter.Add(Act("sf_char_play_voice_line", Obj(person), LogicValue.OfText(line.Voice.Trim())));
            }
            var lines = new List<LogicState>();
            for (int k = 0; k < giver.Dialog.Count; k++)
            {
                if (!giver.Dialog[k].Said) continue;
                LogicState st = machine.AddState($"Line{k + 1}");
                Say(st, giver.Dialog[k], LineId(hub, i, k));
                lines.Add(st);
            }
            LogicState firstAfterPress = lines.Count > 0 ? lines[0] : offer;
            Edge(near, firstAfterPress, Test("ec_custom_control_action_triggered"));
            for (int k = 0; k < lines.Count; k++)
            {
                LogicState next = k + 1 < lines.Count ? lines[k + 1] : offer;
                DialogLine line = giver.Dialog.Where(d => d.Said).ElementAt(k);
                Edge(lines[k], next, Test("ec_custom_control_action_triggered"), 0.5f);
                Edge(lines[k], next, Test("ec_always_true"), Math.Max(0.5f, line.Seconds));
            }

            // The offer: the mission's name and description as a help message, and the "press" line now accepting.
            // Pressed again (after a moment, so the press that asked isn't taken as the answer) it's taken; walking
            // away declines it.
            offer.OnEnter.Add(Act("sf_hf_remove_help_message"));
            offer.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(OfferId(hub, i))));
            offer.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(true)));
            Edge(offer, ask, Test("ec_always_true"), 0.75f);
            LogicState declined = machine.AddState("Declined");
            Edge(offer, declined, Not(Near()));
            Edge(ask, declined, Not(Near()));
            foreach (LogicState st in lines) Edge(st, declined, Not(Near()));
            Edge(ask, accept, Test("ec_custom_control_action_triggered"));
            declined.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(false)));
            Say(declined, giver.Declined, DeclinedId(hub, i));
            if (giver.Declined.Said)
            {
                declined.OnExit.Add(Act("sf_hf_remove_help_message"));
                Edge(declined, away, Test("ec_always_true"), Math.Max(0.5f, giver.Declined.Seconds));
            }
            else Edge(declined, away, Test("ec_always_true"));
            accept.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(false)));
            Say(accept, giver.Accepted, AcceptedId(hub, i));
            // Taken (after their answer, if any): the loader starts the mission.
            LogicState go = machine.AddState("Go");
            Edge(accept, go, Test("ec_always_true"), giver.Accepted.Said ? Math.Max(0.5f, giver.Accepted.Seconds) : 0);
            go.OnEnter.Add(Act("sf_hf_remove_help_message"));
            go.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(AcceptMark + giver.Mission)));
            // While any of the hub's missions is on (this giver's, or another's): the start node hidden and no talking
            // (from wherever the giver's machine is but the offer just taken). Then over (the loader ends it): the
            // node shown, the person spawned again if the mission took them away, and the mission's "complete" /
            // "failed" line taken off after a few seconds; then they can be talked to again. (Not on after a while:
            // the loader didn't start it.)
            LogicState hidden = machine.AddState("Hidden");
            LogicState back = machine.AddState("Back");
            LogicState respawn = machine.AddState("Respawn");
            foreach (LogicState from in new[] { idle, away, near, offer, ask, declined }.Concat(lines))
                Edge(from, hidden, AnyOn(hub));
            Edge(go, hidden, AnyOn(hub));
            Edge(go, back, Test("ec_always_true"), 15);
            hidden.OnEnter.Add(Act("sf_of_hide_object", Obj(node)));
            if (ring >= 0) hidden.OnEnter.Add(Act("sf_ef_stop_effect", LogicValue.OfVariable(ring)));
            hidden.OnEnter.Add(Act("sf_pf_show_custom_use_message", talk(), LogicValue.OfBoolean(false)));
            hidden.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(false)));
            Edge(hidden, back, NoneOn(hub));
            back.OnEnter.Add(Act("sf_of_show_object", Obj(node)));
            if (PlayRing() is { } again)
            {
                back.OnEnter.Add(Act("sf_ef_stop_effect", LogicValue.OfVariable(ring)));  // (from Go after the wait, it never stopped)
                back.OnEnter.Add(again);
            }
            Edge(back, respawn, Not(Test("ec_squad_is_alive", Obj(person))), 0.5f);
            respawn.OnEnter.Add(Act("sf_spawn_squad", Obj(person)));
            back.OnExit.Add(Act("sf_hf_remove_help_message"));
            respawn.OnExit.Add(Act("sf_hf_remove_help_message"));
            Edge(back, away, Test("ec_always_true"), 6);
            Edge(respawn, away, Test("ec_always_true"), 6);

            int x = 70;
            foreach (LogicState st in machine.States) { st.X = x; st.Y = 80; x += 170; }
            machine.SetFirstState(0);
            script.Objects.Add(machine);
        }
        return script;
    }
}
