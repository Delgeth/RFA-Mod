using System.Numerics;
using RfaFormats.Zones;
using static RfaFormats.Missions.MissionLayer;

namespace RfaFormats.Missions;

/// <summary>
/// A hub's layer: the zone file the game loads over the level while the hub (a mission of its own to the game, see
/// <see cref="MissionHub"/>) is on. For each mission giver:
/// <list type="bullet">
/// <item>the person: a squad spawn node with "Wait" orders (none that move them; a squad of one, friendly), spawned
///   after the hub's spawn resource is in, and made invulnerable for the hub (sf_pf_human_set_mission_invulnerable);</item>
/// <item>an object_mission_start_node behind them naming the mission (autostart off: the game doesn't start it when
///   walked into; it shows the mission on the map);</item>
/// <item>a trigger_region sphere round them: inside it the game's "press X" line shows (sf_pf_show_custom_use_message
///   with the giver's line), and pressing it (ec_custom_control_action_triggered) offers the mission.</item>
/// </list>
/// Pressing shows the offer (the mission's name and description as a help message, the "press" line now "Accept the
/// mission"); pressing again takes it, walking away declines it. (The game's popup, rf4_popup_create, answered
/// "document not found" outside the menus.) Taken, it goes to the loader as sf_mf_mission_failure("!&lt;mission&gt;"),
/// which ends the hub (as sf_mission_terminate) and starts the mission once it has ended; the mission's own end,
/// complete or failed, brings the hub back the same way.
/// </summary>
public static class HubLayer
{
    public const char OfferMark = '?';   // the loader's popup (not used: rf4_popup_create needs a menu's document)
    public const char AcceptMark = '!';  // the player took the mission: the loader switches to it

    public static string TalkId(MissionHub hub, int giver) => $"RFA_{hub.Name.ToUpperInvariant()}_TALK_{giver + 1}";
    public static string DescriptionId(MissionHub hub) => $"RFA_{hub.Name.ToUpperInvariant()}_DESC";
    public static string OfferId(MissionHub hub, int giver) => $"RFA_{hub.Name.ToUpperInvariant()}_OFFER_{giver + 1}";
    public const string AcceptId = "RFA_HUB_ACCEPT";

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
        }
    }

    public static string LayerName(MissionHub hub, int layer) => MissionLayer.LayerName(hub.Level, hub.HandleZone, layer);

    public static byte[] Build(MissionHub hub, int layer)
    {
        if (layer is < 129 or > 255) throw new ArgumentOutOfRangeException(nameof(layer), "a mission layer's number is 129 to 255");
        var zone = ZoneFile.Create(0, 0, relationTable: false);
        uint baseHandle = ((uint)hub.HandleZone << 24) | ((uint)layer << 16) | 0x0F00;
        uint next = 1;
        uint NewHandle() => baseHandle + next++;

        Vector3 start = hub.StartPosition;
        ZoneObject playerStart = Add(zone, "player_start", NewHandle(), start, 0.5f,
        [
            Text("mp_team", "Neutral"),
            Place(start, hub.StartFacing),
            Value("checkpoint_index", BitConverter.GetBytes(0)),
            Value("Respawn", [1]),
            Text("mission_info", hub.Name),
            Value("hub_respawn", [1]),
            Value("activity_respawn", [0]),
            Value("initial_spawn", [0]),
            Value("indoor", [0]),
        ]);
        playerStart.Flags = 1;

        var people = new List<ZoneObject>();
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
            people.Add(Add(zone, "object_squad_spawn_node", NewHandle(), giver.AtPosition, 0.5f, node));
            Add(zone, "object_mission_start_node", NewHandle(), giver.NodePosition, 0.5f,
            [
                Value("enabled", [1]),
                Place(giver.NodePosition, giver.Facing),
                Text("mission_info", giver.Mission),
                Value("autostart", [0]),
            ]);
            triggers.Add(Trigger(zone, NewHandle(), giver.AtPosition, giver.Radius));
        }

        ZoneObject owner = Add(zone, "object_dummy", NewHandle(), start, 0.5f, [Text("dummy_type", "None"), Place(start, 0)]);
        LogicScript script = Script(hub, people, triggers, owner.Handle);
        byte[] buffer = script.Write();
        if (buffer.Length > 0xFFFF) throw new InvalidOperationException($"the hub's script came to {buffer.Length:N0} bytes; a handler holds at most 65,535");
        ZoneObject handler = Add(zone, "object_logic_handler", NewHandle(), Vector3.Zero, 0.5f,
        [
            Place(Vector3.Zero, 0),
            new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("logic_handler_buffer"), buffer),
        ]);
        handler.Flags = 1;
        zone.Attach(handler, owner);
        return zone.ToBytes();
    }

    static LogicScript Script(MissionHub hub, List<ZoneObject> people, List<ZoneObject> triggers, uint owner)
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
            ZoneObject person = people[i], trigger = triggers[i];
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
            idle.OnEnter.Add(Act("sf_pf_human_set_mission_invulnerable", Obj(person), LogicValue.OfBoolean(true)));
            Edge(wait, idle, Test("ec_always_true"), 3);
            // (Spawned once: the way back from Near goes to a state of its own.)
            LogicState away = machine.AddState("Away");
            Edge(idle, near, Near());
            Edge(away, near, Near());

            near.OnEnter.Add(Act("sf_pf_show_custom_use_message", talk(), LogicValue.OfBoolean(true)));
            near.OnExit.Add(Act("sf_pf_show_custom_use_message", talk(), LogicValue.OfBoolean(false)));
            Edge(near, away, Not(Near()));
            Edge(near, offer, Test("ec_custom_control_action_triggered"));

            // The offer: the mission's name and description as a help message, and the "press" line now accepting.
            // Pressed again (after a moment, so the press that asked isn't taken as the answer) it's taken; walking
            // away declines it.
            offer.OnEnter.Add(Act("sf_hf_add_help_message", LogicValue.OfText(OfferId(hub, i))));
            offer.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(true)));
            Edge(offer, ask, Test("ec_always_true"), 0.75f);
            LogicState declined = machine.AddState("Declined");
            Edge(offer, declined, Not(Near()));
            Edge(ask, declined, Not(Near()));
            Edge(ask, accept, Test("ec_custom_control_action_triggered"));
            declined.OnEnter.Add(Act("sf_hf_remove_help_message"));
            declined.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(false)));
            Edge(declined, away, Test("ec_always_true"));
            accept.OnEnter.Add(Act("sf_hf_remove_help_message"));
            accept.OnEnter.Add(Act("sf_pf_show_custom_use_message", LogicValue.OfText(AcceptId), LogicValue.OfBoolean(false)));
            accept.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText(AcceptMark + giver.Mission)));

            int x = 70;
            foreach (LogicState st in machine.States) { st.X = x; st.Y = 80; x += 170; }
            machine.SetFirstState(0);
            script.Objects.Add(machine);
        }
        return script;
    }
}
