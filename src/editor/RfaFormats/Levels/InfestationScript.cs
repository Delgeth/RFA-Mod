using System.Text.RegularExpressions;
using RfaFormats.Zones;

namespace RfaFormats.Levels;

/// <summary>
/// The "Gameplay" script an Infestation level runs (a logic handler in its persistent zone, attached to an objective
/// marker), made from the game's own: without it the match never starts (Infestation's state, 0x110A7C0, waits for an
/// objective the script adds when the round begins, and the pre-game screen stays up). It is made from one of the game's
/// maps' scripts, read from the game's files (<see cref="TemplateLevel"/>), with that map's markers, buildings, special
/// enemies, rounds and lines changed to the level's:
/// <list type="bullet">
/// <item><b>Survive</b>, from mp_inf08: "Obj markers" holds the areas; each wave one is picked at random
/// (sf_lf_array_get_random_index), staged, then activated with purpose "none" and the banner; it is passed when no
/// enemies are left. Each area's special enemies are its tm_objNN array (tm_sets, by the same index).</item>
/// <item><b>Defend</b>, from mp_inf03: "Set markers N", "Set buildings N", "Set IDs N", "Set Status N" and tm_objNN
/// hold round N; the round is wave mod the number of rounds. Every objective of the round is activated with purpose
/// "defend", its building's health shown in a meter; the wave is passed when no enemies are left while a building
/// stands, and failed when all are down past the hero timer.</item>
/// </list>
/// mp_inf03's script took a round's special enemies by "Obj index" (-1 or 0 then), not the round: here by the round.
/// </summary>
public static class InfestationScript
{
    /// <summary>The game's map whose script each kind starts from.</summary>
    public static string TemplateLevel(InfestationKind kind) => kind == InfestationKind.Defend ? "mp_inf03" : "mp_inf08";

    /// <summary>The handler holding a level's Infestation script (a state machine named "Gameplay"), if a zone has one.</summary>
    public static ZoneObject? GameplayHandler(ZoneFile zone)
    {
        uint handlerClass = NameHashes.ClassHash("object_logic_handler");
        foreach (ZoneObject o in zone.Objects)
        {
            if (o.ClassHash != handlerClass || o.Property("logic_handler_buffer") is not { } buffer) continue;
            if (LogicScript.Read(buffer.Value) is { } script && IsGameplay(script)) return o;
        }
        return null;
    }

    public static bool IsGameplay(LogicScript script) =>
        script.Objects.Any(o => o.Kind == LogicObjectKind.StateMachine && o.Name.Text.Equals("Gameplay", StringComparison.OrdinalIgnoreCase)) &&
        script.Calls().Any(c => c.Function.StartsWith("sf_mp_infestation_", StringComparison.Ordinal));

    /// <summary>
    /// The level's script, made from <paramref name="template"/> (the template map's script, read afresh: it is changed)
    /// for <paramref name="setup"/>; its owner the handler's parent, <paramref name="owner"/>. The banners shown while a
    /// Survive wave is on are the level's own strings (<see cref="InfestationSetup.Tags"/>, <see cref="InfestationSetup.AreaBannerTag"/>).
    /// Throws if the game's script isn't laid out as expected.
    /// </summary>
    public static LogicScript Build(LogicScript template, InfestationSetup setup, uint owner, string level)
    {
        string banner = InfestationSetup.Tags(level).Banner;
        if (setup.Problem() is { } problem) throw new InvalidDataException(problem);
        LogicObject machine = template.Objects.FirstOrDefault(o => o.Kind == LogicObjectKind.StateMachine && o.Name.Text.Equals("Gameplay", StringComparison.OrdinalIgnoreCase))
                              ?? throw Unexpected("it has no state machine named Gameplay");
        template.Owner = owner;
        if (setup.IsDefend) Defend(template, machine, setup);
        else if (setup.IsExtermination) Exterminate(template, machine, setup, banner, level);
        else Survive(template, machine, setup, banner, level);
        // Both: the announcer's line as the round begins, and the waves to win.
        LogicState begin = State(machine, "Round begin");
        int line = begin.OnEnter.FindIndex(c => c.Function == "sf_audio_play_persona_line");
        if (line < 0) throw Unexpected("Round begin plays no announcer line");
        if (setup.Announcer.Length == 0) begin.OnEnter.RemoveAt(line);
        else Text(begin.OnEnter[line], 1).Text = setup.Announcer;
        LogicEdge done = machine.States.SelectMany(s => s.Edges).FirstOrDefault(e => e.To.Text.Equals("done", StringComparison.OrdinalIgnoreCase))
                         ?? throw Unexpected("it has no way to its \"done\" state");
        LogicCall waves = done.Condition.Tests().FirstOrDefault(c => c.Function == "ec_variable_number_equal_to_greater_than")
                          ?? throw Unexpected("the way to \"done\" doesn't count the waves");
        SetNumber(Argument(waves, 1), setup.WaveCap);
        return template;
    }

    static void Survive(LogicScript script, LogicObject machine, InfestationSetup setup, string banner, string level)
    {
        int n = setup.Rounds.Count;
        LogicArray markers = ArrayNamed(script, "Obj markers");
        markers.Most = n;
        markers.Elements.Clear();
        foreach (InfestationRound r in setup.Rounds) markers.Elements.Add(LogicValue.OfObject(r.Objectives[0].Marker));
        LogicArray ids = ArrayNamed(script, "Obj IDs");
        ids.Most = n;
        ids.Elements.Clear();
        SpecialTroops(script, setup);
        // The banner while a wave is on.
        LogicCall shown = State(machine, "Activate obj1").OnEnter.FirstOrDefault(c => c.Function == "sf_gf_gui_change_banner")
                          ?? throw Unexpected("Activate obj1 shows no banner");
        Text(shown, 0).Text = banner;
        Endless(State(machine, "Add objective"), setup.EndlessSpawning);

        // The area of the wave: picked at random (the game's), or the next each wave (from -1: the first wave's is area 1).
        LogicState wait = State(machine, "Wait for wave");
        int pickAt = wait.OnEnter.FindIndex(c => c.Function == "sf_lf_array_get_random_index");
        if (pickAt < 0) throw Unexpected("Wait for wave picks no area");
        int area = wait.OnEnter[pickAt].Result;
        if (area < 0 || area >= script.Variables.Count) throw Unexpected("the area picked is kept nowhere");
        if (setup.Order == InfestationOrder.InOrder)
        {
            wait.OnEnter.RemoveAt(pickAt);
            wait.OnEnter.Insert(pickAt, Action("sf_vf_add_to_number", area, LogicValue.OfVariable(area), LogicValue.OfWhole(1)));
            wait.OnEnter.Insert(pickAt + 1, Action("sf_vf_mod_number", area, LogicValue.OfVariable(area), LogicValue.OfWhole(n)));
            SetNumber(script.Variables[area], -1);
        }
        // Each area's own banner: taken from an array by the area, into a variable the banner shows.
        if (setup.AreaBanners)
        {
            script.Arrays.Add(NewArray("Area banners", LogicValueType.String, n,
                Enumerable.Range(0, n).Select(i => LogicValue.OfText(setup.Rounds[i].Banner.Trim().Length > 0 ? InfestationSetup.AreaBannerTag(level, i) : banner))));
            LogicValue variable = LogicValue.OfText("");
            variable.Name = "Area banner";
            script.Variables.Add(variable);
            int bannerVariable = script.Variables.Count - 1;
            LogicState activate = State(machine, "Activate obj1");
            activate.OnEnter.Insert(activate.OnEnter.IndexOf(shown),
                Action("sf_lf_array_get_element", bannerVariable, LogicValue.OfText("Area banners"), LogicValue.OfVariable(area)));
            shown.Arguments[0] = LogicValue.OfVariable(bannerVariable);
        }
    }

    static void Defend(LogicScript script, LogicObject machine, InfestationSetup setup)
    {
        int k = setup.Rounds.Count;
        int most = Math.Max(1, setup.Rounds.Max(r => r.Objectives.Count));
        // The rounds' own arrays, made again.
        var perRound = new Regex(@"^Set (buildings|markers|IDs|Status) \d+$", RegexOptions.IgnoreCase);
        script.Arrays.RemoveAll(a => perRound.IsMatch(a.Name.Text.Trim()));
        for (int i = 0; i < k; i++)
        {
            List<InfestationObjective> objectives = setup.Rounds[i].Objectives;
            int count = objectives.Count;
            script.Arrays.Add(NewArray($"Set buildings {i + 1}", LogicValueType.Object, count, objectives.Select(o => LogicValue.OfObject(o.Building))));
            script.Arrays.Add(NewArray($"Set markers {i + 1}", LogicValueType.Object, count, objectives.Select(o => LogicValue.OfObject(o.Marker))));
            script.Arrays.Add(NewArray($"Set IDs {i + 1}", LogicValueType.Number, count, []));
            script.Arrays.Add(NewArray($"Set Status {i + 1}", LogicValueType.Boolean, count, objectives.Select(_ => LogicValue.OfBoolean(true))));
        }
        foreach (string list in new[] { "Set buildings", "Set markers", "Set IDs", "Set Status" })
        {
            LogicArray names = ArrayNamed(script, list);
            names.Most = k;
            names.Elements.Clear();
            for (int i = 0; i < k; i++) names.Elements.Add(LogicValue.OfText($"{list} {i + 1}"));
        }
        foreach (string current in new[] { "Obj Status", "Obj markers", "Obj IDs", "Obj Buildings" })
        {
            LogicArray now = ArrayNamed(script, current);
            now.Most = most;
            now.Elements.Clear();
        }
        SpecialTroops(script, setup);

        // Setup Markers: one objective array per round.
        LogicState setupMarkers = State(machine, "Setup Markers");
        int first = setupMarkers.OnEnter.FindIndex(c => c.Function == "sf_mp_infestation_add_objective_array");
        if (first < 0) throw Unexpected("Setup Markers adds no objectives");
        LogicCall like = setupMarkers.OnEnter[first];
        setupMarkers.OnEnter.RemoveAll(c => c.Function == "sf_mp_infestation_add_objective_array");
        for (int i = 0; i < k; i++)
        {
            LogicCall add = CloneCall(like);
            Text(add, 0).Text = $"Set markers {i + 1}";
            Text(add, 1).Text = $"Set IDs {i + 1}";
            setupMarkers.OnEnter.Insert(first + i, add);
        }
        Endless(setupMarkers, setup.EndlessSpawning);
        // The round is the wave (and, after each wave, the next) mod the number of rounds.
        foreach (string state in new[] { "Round begin", "Cleanup" })
        {
            LogicCall mod = State(machine, state).OnEnter.FirstOrDefault(c => c.Function == "sf_vf_mod_number")
                            ?? throw Unexpected($"{state} doesn't pick the round");
            SetNumber(Argument(mod, 1), k);
        }
        // The round's special enemies, by the round.
        int round = script.Variables.FindIndex(v => v.Name.Equals("Obj Set index", StringComparison.OrdinalIgnoreCase));
        if (round < 0) throw Unexpected("it has no variable \"Obj Set index\"");
        // Rounds at random: each round (and the first) picked from the rounds, instead of the next.
        if (setup.Order == InfestationOrder.AtRandom)
            foreach (string state in new[] { "Round begin", "Cleanup" })
            {
                LogicState s = State(machine, state);
                LogicCall mod = s.OnEnter.First(c => c.Function == "sf_vf_mod_number");
                s.OnEnter.RemoveAll(c => c.Function == "sf_vf_add_to_number" && c.Result == mod.Result);
                s.OnEnter[s.OnEnter.IndexOf(mod)] = Action("sf_lf_array_get_random_index", mod.Result, LogicValue.OfText("Set markers"));
            }
        // The time to repair the last building, and the low-health warning: below how much, how often.
        LogicCall hero = State(machine, "start_hero_time").OnEnter.FirstOrDefault(c => c.Function == "sf_lf_start_local_timer")
                         ?? throw Unexpected("start_hero_time starts no timer");
        SetNumber(Argument(hero, 1), (int)MathF.Round(setup.HeroSeconds * 1000));
        LogicCall again = State(machine, "low_health_warn").OnEnter.FirstOrDefault(c => c.Function == "sf_lf_start_local_timer")
                          ?? throw Unexpected("low_health_warn starts no timer");
        SetNumber(Argument(again, 1), (int)MathF.Round(setup.LowHealthRepeatSeconds * 1000));
        LogicEdge warn = State(machine, "Evaluate").Edges.FirstOrDefault(e => e.To.Text.Equals("low_health_warn", StringComparison.OrdinalIgnoreCase))
                         ?? throw Unexpected("Evaluate has no way to low_health_warn");
        int thresholds = 0;
        foreach (LogicCall test in warn.Condition.Tests().Where(c => c.Function == "ec_variable_number_equal_to_greater_than" && c.Arguments.Count == 2))
        {
            LogicValue v = test.Arguments[1];
            if (v.Type != LogicValueType.Number || v.Form != 1 || v.Number >= 1) continue;  // (the fractions of health, not counts)
            v.Number = setup.LowHealthPercent / 100f;
            thresholds++;
        }
        if (thresholds == 0) throw Unexpected("the low-health warning has no threshold");
        LogicCall pick = State(machine, "Choose obj").OnEnter.FirstOrDefault(c => c.Function == "sf_lf_array_get_element" &&
                             c.Arguments.Count == 2 && c.Arguments[0].Type == LogicValueType.String && c.Arguments[0].Text.Text.Equals("tm_sets", StringComparison.OrdinalIgnoreCase))
                         ?? throw Unexpected("Choose obj doesn't take the special enemies");
        pick.Arguments[1] = LogicValue.OfVariable(round);
    }

    /// <summary>
    /// Extermination: a Survive script whose wave never ends by itself. RFA-Mod's loader runs the mode (Infestation
    /// rebuilds the level after every wave and its scripts start again, so nothing of the mode can live here): it marks
    /// the wave's hives, counts them down, knocks destroyed ones down again after the rebuild, and when the wave's hives
    /// are all down passes the wave's objective, which ends the wave (see loader.cpp, infestation_extermination). Here:
    /// one area a wave (its first hive's marker), the wave's own (from sf_mp_infestation_get_wave, as the script starts
    /// again every wave); endless spawning, so the game ends a wave only when its objective is passed; and the script's
    /// own "no enemies left" ways never taken.
    /// </summary>
    static void Exterminate(LogicScript script, LogicObject machine, InfestationSetup setup, string banner, string level)
    {
        // (the waves with hives only: one with none isn't played, as the loader counts them)
        List<InfestationRound> waves = setup.HiveWaves;
        int n = waves.Count;
        LogicArray markers = ArrayNamed(script, "Obj markers");
        markers.Most = n;
        markers.Elements.Clear();
        foreach (InfestationRound r in waves)
            markers.Elements.Add(LogicValue.OfObject(r.Objectives.First(o => o.Building != ZoneObject.None).Marker));
        LogicArray ids = ArrayNamed(script, "Obj IDs");
        ids.Most = n;
        ids.Elements.Clear();
        SpecialTroops(script, waves);

        // The banner while a wave is on.
        LogicCall shown = State(machine, "Activate obj1").OnEnter.FirstOrDefault(c => c.Function == "sf_gf_gui_change_banner")
                          ?? throw Unexpected("Activate obj1 shows no banner");
        Text(shown, 0).Text = banner;
        // Endless spawning: with it the game ends a wave when its objective is passed (0xA2EDD0), not when its groups run out.
        Endless(State(machine, "Add objective"), true);

        // The wave's area: (wave - 1) mod the waves, as the loader takes the wave's hives.
        LogicState wait = State(machine, "Wait for wave");
        int pickAt = wait.OnEnter.FindIndex(c => c.Function == "sf_lf_array_get_random_index");
        if (pickAt < 0) throw Unexpected("Wait for wave picks no area");
        int area = wait.OnEnter[pickAt].Result;
        if (area < 0 || area >= script.Variables.Count) throw Unexpected("the area picked is kept nowhere");
        wait.OnEnter.RemoveAt(pickAt);
        wait.OnEnter.Insert(pickAt, Action("sf_mp_infestation_get_wave", area));
        wait.OnEnter.Insert(pickAt + 1, Action("sf_vf_add_to_number", area, LogicValue.OfVariable(area), LogicValue.OfWhole(-1)));
        wait.OnEnter.Insert(pickAt + 2, Action("sf_vf_mod_number", area, LogicValue.OfVariable(area), LogicValue.OfWhole(n)));

        // The script's own end of a wave (no enemies left) never: the loader ends it, by the hives.
        // (each test of it, either way round, becomes "never"; the rest of a condition stays as it was)
        int never = 0;
        LogicCondition Never(LogicCondition c)
        {
            if (c.Call != null)
            {
                if (c.Call.Function != "ec_mp_infestation_any_enemies_left") return c;
                never++;
                return LogicCondition.Test(LogicCall.NewTest("ec_always_false"));
            }
            if (c.Left != null) c.Left = Never(c.Left);
            if (c.Right != null) c.Right = Never(c.Right);
            return c;
        }
        foreach (LogicState st in machine.States)
            foreach (LogicEdge e in st.Edges)
                e.Condition = Never(e.Condition);
        if (never == 0) throw Unexpected("no way of it tests for enemies left");
    }

    /// <summary>Each round's (area's) special enemies: tm_obj01 and on, listed in tm_sets; tm_cur_array as big as the most.</summary>
    static void SpecialTroops(LogicScript script, InfestationSetup setup) => SpecialTroops(script, setup.Rounds);

    static void SpecialTroops(LogicScript script, IReadOnlyList<InfestationRound> rounds)
    {
        int n = rounds.Count;
        var own = new Regex(@"^tm_obj\d+$", RegexOptions.IgnoreCase);
        script.Arrays.RemoveAll(a => own.IsMatch(a.Name.Text.Trim()));
        for (int i = 0; i < n; i++)
        {
            List<uint> troops = rounds[i].SpecialTroops;
            script.Arrays.Add(NewArray($"tm_obj{i + 1:00}", LogicValueType.Object, Math.Max(1, troops.Count), troops.Select(LogicValue.OfObject)));
        }
        LogicArray sets = ArrayNamed(script, "tm_sets");
        sets.Most = n;
        sets.Elements.Clear();
        for (int i = 0; i < n; i++) sets.Elements.Add(LogicValue.OfText($"tm_obj{i + 1:00}"));
        ArrayNamed(script, "tm_cur_array").Most = Math.Max(1, rounds.Max(r => r.SpecialTroops.Count));
    }

    static void Endless(LogicState state, bool endless)
    {
        LogicCall call = state.OnEnter.FirstOrDefault(c => c.Function == "sf_mp_infestation_enable_infinite_spawning")
                         ?? throw Unexpected($"{state.Name.Text} doesn't set endless spawning");
        LogicValue on = Argument(call, 0);
        if (on.Type != LogicValueType.Boolean) throw Unexpected("endless spawning isn't given true or false");
        on.Boolean = endless;
    }

    // ---- Helpers ----------------------------------------------------------------------------------------------------

    static LogicArray NewArray(string name, LogicValueType type, int most, IEnumerable<LogicValue> elements)
    {
        var array = new LogicArray { Most = Math.Max(1, most), Name = new FixedText(name), Unknown = (int)type };
        array.Elements.AddRange(elements);
        return array;
    }

    static LogicArray ArrayNamed(LogicScript script, string name) =>
        script.Arrays.FirstOrDefault(a => a.Name.Text.Trim().Equals(name, StringComparison.OrdinalIgnoreCase)) ?? throw Unexpected($"it has no array \"{name}\"");

    static LogicState State(LogicObject machine, string name) =>
        machine.States.FirstOrDefault(s => s.Name.Text.Equals(name, StringComparison.OrdinalIgnoreCase)) ?? throw Unexpected($"it has no state \"{name}\"");

    static LogicValue Argument(LogicCall call, int index) =>
        index < call.Arguments.Count ? call.Arguments[index] : throw Unexpected($"{call.Function} has no argument {index + 1}");

    static FixedText Text(LogicCall call, int index)
    {
        LogicValue v = Argument(call, index);
        return v.Type == LogicValueType.String ? v.Text : throw Unexpected($"{call.Function}'s argument {index + 1} isn't text");
    }

    static void SetNumber(LogicValue v, int value)
    {
        if (v.Type != LogicValueType.Number) throw Unexpected("a number was expected");
        if (v.Form == 0) v.Whole = value;
        else if (v.Form == 1) v.Number = value;
        else throw Unexpected("a number was expected, not an object's");
    }

    /// <summary>A new action call: its result into a variable (or -1), with these arguments.</summary>
    static LogicCall Action(string function, int result, params LogicValue[] arguments)
    {
        LogicCall call = LogicCall.NewAction(function);
        call.Result = result;
        call.Arguments.AddRange(arguments);
        return call;
    }

    static LogicCall CloneCall(LogicCall call)
    {
        LogicCall copy = LogicCall.NewAction(call.Function);
        copy.Result = call.Result;
        copy.Unknown = call.Unknown;
        foreach (LogicValue v in call.Arguments) copy.Arguments.Add(v.Clone());
        return copy;
    }

    static InvalidDataException Unexpected(string what) => new($"the game's Infestation script isn't as expected ({what})");
}
