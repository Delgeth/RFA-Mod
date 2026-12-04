using System.Numerics;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace RfaFormats.Missions;

/// <summary>
/// A mission of RFA-Mod's Custom Missions mode (the main menu's CUSTOM MISSIONS: pack 7, build\dlc07), as the
/// editor's mission builder keeps it: which level it is played on, where the player starts, and its objectives, one
/// after another. <see cref="MissionPack"/> turns every mission into the pack's files: its layer of objects
/// (<see cref="MissionLayer"/>: the player's start, the squads' spawn nodes, the areas, and the script that runs it)
/// and its rows in the pack's tables.
/// </summary>
public sealed class CustomMission
{
    /// <summary>The mission's name in the game's tables (lower case, letters, digits and _): also its name in the menu, in capitals.</summary>
    public string Name { get; set; } = "";

    /// <summary>A line about it (the mission's description string).</summary>
    public string Description { get; set; } = "";

    /// <summary>
    /// The level it is played on: a zone of the campaign world (world_08_03), or a level of its own (an editor-made
    /// one, overrides\build\pc\cache\&lt;name&gt;.vpp_pc, or one of the game's Ruin maps).
    /// </summary>
    public string Level { get; set; } = "";

    /// <summary>The first byte of the level's own objects' handles (0x83 for world_08_03): the mission's objects' handles start with it.</summary>
    public byte HandleZone { get; set; }

    /// <summary>Where the player starts, and which way they face (degrees around the up axis, 0 = +Z).</summary>
    public float[] Start { get; set; } = [0, 0, 0];
    public float StartFacing { get; set; }

    public List<MissionObjective> Objectives { get; set; } = [];

    /// <summary>
    /// The mission's area: when on, leaving the sphere (<see cref="AreaCentre"/>, <see cref="AreaRadius"/>) starts a
    /// countdown on the HUD (<see cref="LeaveSeconds"/>), and the mission is failed unless the player comes back first.
    /// </summary>
    public bool AreaOn { get; set; }
    public float[] AreaCentre { get; set; } = [0, 0, 0];
    public float AreaRadius { get; set; } = 150;
    public float LeaveSeconds { get; set; } = 10;

    [JsonIgnore] public Vector3 AreaPosition { get => Vec(AreaCentre); set => AreaCentre = Arr(value); }

    [JsonIgnore] public Vector3 StartPosition { get => Vec(Start); set => Start = Arr(value); }

    /// <summary>The menu's name for it: the name in capitals, _ as spaces (as the loader shows it).</summary>
    [JsonIgnore] public string MenuName => Name.Replace('_', ' ').ToUpperInvariant();

    /// <summary>A mission name made from what someone typed: lower case, spaces as _, only letters, digits and _, at most 28 characters.</summary>
    public static string NameFrom(string typed)
    {
        string name = Regex.Replace(typed.Trim().ToLowerInvariant().Replace(' ', '_'), "[^a-z0-9_]", "");
        name = Regex.Replace(name, "_+", "_").Trim('_');
        return name.Length > MaxNameLength ? name[..MaxNameLength] : name;
    }

    /// <summary>The longest name: the game keeps a mission's name in 32 characters, and its container and layer names come from it.</summary>
    public const int MaxNameLength = 28;

    /// <summary>The level a zone's name belongs to: without a persistent zone's "p_" and a mission layer's "_128".</summary>
    public static string LevelOf(string zoneName)
    {
        string level = Path.GetFileNameWithoutExtension(zoneName).ToLowerInvariant();
        if (level.StartsWith("p_", StringComparison.Ordinal)) level = level[2..];
        return Regex.Replace(level, "_1[2-9][0-9]$|_2[0-5][0-9]$", "");
    }

    /// <summary>What is wrong with it for building, or null if nothing.</summary>
    public string? Problem()
    {
        if (Name.Length == 0 || NameFrom(Name) != Name) return "its name must be lower case letters, digits and _";
        if (Level.Length == 0) return "it has no level";
        if (Objectives.Count == 0) return "it has no objectives";
        if (AreaOn && AreaRadius < 10) return "its mission area's radius is under 10 m";
        if (AreaOn && LeaveSeconds < 1) return "its mission area gives under a second to come back";
        if (AreaOn && Vector3.Distance(StartPosition, AreaPosition) > AreaRadius) return "the player starts outside its mission area";
        for (int i = 0; i < Objectives.Count; i++)
            if (Objectives[i].Problem() is { } problem) return $"objective {i + 1}: {problem}";
        return null;
    }

    public static Vector3 Vec(float[]? a) => a is { Length: 3 } ? new Vector3(a[0], a[1], a[2]) : Vector3.Zero;
    public static float[] Arr(Vector3 v) => [v.X, v.Y, v.Z];
}

public enum ObjectiveKind
{
    /// <summary>Squads spawn together and attack the player; done when all are killed.</summary>
    KillSquads,
    /// <summary>A place on the map and its GPS route; done when the player is inside its sphere.</summary>
    ReachArea,
    /// <summary>An object of the level (a building, a structure) marked to destroy; done when it is destroyed.</summary>
    DestroyTarget,
    /// <summary>A monster closet: squads (aliens, as the campaign's) burst out around a point; done when all are killed.</summary>
    MonsterCloset,
    /// <summary>Hold out: a countdown on the HUD while squads attack; done when it runs out.</summary>
    Survive,
}

public sealed class MissionObjective
{
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public ObjectiveKind Kind { get; set; }

    /// <summary>What the HUD's objective line says.</summary>
    public string Text { get; set; } = "";

    /// <summary>Seconds to do it in (0: no limit): a countdown on the HUD, and the mission is failed when it runs out.</summary>
    public float TimeLimit { get; set; }

    // Kill squads, a monster closet's squads, the squads attacking while holding out
    public List<SquadPlacement> Squads { get; set; } = [];

    // Reach an area (its middle); a monster closet (its point)
    public float[] Area { get; set; } = [0, 0, 0];
    public float Radius { get; set; } = 8;

    // Hold out
    public float Seconds { get; set; } = 60;

    // ---- How it starts, and what happens when it is done (the mission's flow)

    /// <summary>When it starts, once the one before is done: at once, after a wait, or once the player reaches an area.</summary>
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public ObjectiveStart StartsWhen { get; set; } = ObjectiveStart.Now;
    public float StartDelay { get; set; } = 5;
    public float[] StartArea { get; set; } = [0, 0, 0];
    public float StartRadius { get; set; } = 8;

    /// <summary>A line on the HUD before it starts (the game's help message box), for <see cref="BriefingSeconds"/>; empty: none.</summary>
    public string Briefing { get; set; } = "";
    public float BriefingSeconds { get; set; } = 5;

    /// <summary>A checkpoint when it is done: dying after it starts the player again at <see cref="Respawn"/>, at the next objective.</summary>
    public bool Checkpoint { get; set; }
    public float[] Respawn { get; set; } = [0, 0, 0];
    public float RespawnFacing { get; set; }

    /// <summary>Objects of the level taken away when it is done (a barricade, a door; a force field is switched off).</summary>
    public List<LevelObject> RemoveWhenDone { get; set; } = [];

    /// <summary>Scripted events tied to it: things that happen when it starts, a while after, when the player gets somewhere, or when it is done.</summary>
    public List<MissionEvent> Events { get; set; } = [];

    [JsonIgnore] public Vector3 StartAreaPosition { get => CustomMission.Vec(StartArea); set => StartArea = CustomMission.Arr(value); }
    [JsonIgnore] public Vector3 RespawnPosition { get => CustomMission.Vec(Respawn); set => Respawn = CustomMission.Arr(value); }

    // Destroy a target: an object of the level, by its handle and number there
    public uint Target { get; set; } = 0xFFFFFFFF;
    public uint TargetNumber { get; set; }
    public string TargetLabel { get; set; } = "";
    public float[] TargetPosition { get; set; } = [0, 0, 0];

    [JsonIgnore] public Vector3 AreaPosition { get => CustomMission.Vec(Area); set => Area = CustomMission.Arr(value); }

    /// <summary>A line for lists.</summary>
    [JsonIgnore] public string Summary => Kind switch
    {
        ObjectiveKind.KillSquads => $"Kill {Squads.Count} squad{(Squads.Count == 1 ? "" : "s")}",
        ObjectiveKind.ReachArea => $"Reach the area ({Radius:0.#} m)",
        ObjectiveKind.DestroyTarget => $"Destroy {(TargetLabel.Length > 0 ? TargetLabel : "a target")}",
        ObjectiveKind.MonsterCloset => $"Monster closet: {Squads.Count} squad{(Squads.Count == 1 ? "" : "s")}",
        ObjectiveKind.Survive => $"Hold out {Seconds:0} s" + (Squads.Count > 0 ? $" against {Squads.Count} squad{(Squads.Count == 1 ? "" : "s")}" : ""),
        _ => Kind.ToString(),
    } + (TimeLimit > 0 && Kind != ObjectiveKind.Survive ? $" (in {TimeLimit:0} s)" : "") + (Text.Length > 0 ? $": \"{Text}\"" : "")
      + (StartsWhen == ObjectiveStart.AfterDelay ? $"  [after {StartDelay:0.#} s]" : StartsWhen == ObjectiveStart.WhenPlayerReaches ? "  [on reaching an area]" : "")
      + (Checkpoint ? "  [checkpoint]" : "");

    /// <summary>Whether its squads are what it is about (killed, or holding out against them).</summary>
    [JsonIgnore] public bool HasSquads => Kind is ObjectiveKind.KillSquads or ObjectiveKind.MonsterCloset or ObjectiveKind.Survive;

    /// <summary>The HUD line when none was typed.</summary>
    [JsonIgnore] public string DefaultText => Kind switch
    {
        ObjectiveKind.KillSquads => "Kill the enemies",
        ObjectiveKind.ReachArea => "Reach the marked area",
        ObjectiveKind.DestroyTarget => "Destroy the target",
        ObjectiveKind.MonsterCloset => "Kill the creatures",
        ObjectiveKind.Survive => "Hold out",
        _ => "",
    };

    public string? Problem() => Kind switch
    {
        ObjectiveKind.KillSquads when Squads.Count == 0 => "no squads to kill",
        ObjectiveKind.KillSquads when Squads.Count > MaxSquads => $"at most {MaxSquads} squads in one objective (add another objective for the next wave)",
        ObjectiveKind.KillSquads when Squads.Any(s => s.Squad.Trim().Length == 0) => "a squad has no squad type",
        ObjectiveKind.ReachArea when Radius < 1 => "the area's radius is under 1 m",
        ObjectiveKind.DestroyTarget when Target == 0xFFFFFFFF => "no target picked",
        ObjectiveKind.MonsterCloset when Squads.Count == 0 => "no squads come out of the closet",
        ObjectiveKind.MonsterCloset when Squads.Count > MaxSquads => $"at most {MaxSquads} squads in one closet",
        ObjectiveKind.Survive when Seconds < 5 => "under 5 seconds to hold out",
        ObjectiveKind.Survive when Squads.Count > MaxSquads => $"at most {MaxSquads} squads in one objective",
        _ when HasSquads && Squads.Any(s => s.Squad.Trim().Length == 0) => "a squad has no squad type",
        _ when TimeLimit is > 0 and < 5 => "a time limit under 5 seconds",
        _ when StartsWhen == ObjectiveStart.AfterDelay && StartDelay < 0.5f => "a wait before it under half a second",
        _ when StartsWhen == ObjectiveStart.WhenPlayerReaches && StartRadius < 1 => "the area that starts it is under 1 m",
        _ when Briefing.Trim().Length > 0 && BriefingSeconds < 1 => "its briefing shows under a second",
        _ when Checkpoint && RespawnPosition == Vector3.Zero => "its checkpoint has no place to start again",
        _ when Events.Select((e, i) => (e.Problem(), i)).FirstOrDefault(x => x.Item1 != null) is ({ } problem, int at) => $"event {at + 1}: {problem}",
        _ => null,
    };

    public const int MaxSquads = 8;
}

public enum ObjectiveStart
{
    /// <summary>As soon as the objective before it is done (or the mission starts).</summary>
    Now,
    /// <summary>A wait first (seconds).</summary>
    AfterDelay,
    /// <summary>Once the player is in an area (marked with a waypoint and the GPS until then).</summary>
    WhenPlayerReaches,
}

public enum EventWhen
{
    /// <summary>As the objective starts.</summary>
    ObjectiveStarts,
    /// <summary>A number of seconds after it starts (not if it is done first).</summary>
    AfterSeconds,
    /// <summary>When the player reaches an area while it is going on.</summary>
    PlayerReachesArea,
    /// <summary>When it is done.</summary>
    ObjectiveDone,
}

public enum EventActionKind
{
    /// <summary>An explosion (explosions.xtbl) at a place.</summary>
    Explosion,
    /// <summary>An effect (effects.xtbl) at a place.</summary>
    Effect,
    /// <summary>A sound (the game's sound names) at a place, or everywhere (2D) without one.</summary>
    Sound,
    /// <summary>The camera shakes (camera_shake.xtbl style, intensity 0-1).</summary>
    CameraShake,
    /// <summary>Squads spawn where placed and attack the player (not counted for the objective).</summary>
    Reinforcements,
    /// <summary>A line in the HUD's message box for some seconds.</summary>
    Message,
    /// <summary>The player is given a weapon (weapons.xtbl).</summary>
    GiveWeapon,
    /// <summary>The player is moved to a place.</summary>
    Teleport,
    /// <summary>Objects of the level taken away (a force field switched off).</summary>
    RemoveObjects,
    /// <summary>A music trigger (the game's music system).</summary>
    Music,
}

/// <summary>A scripted event: when it happens, and what happens then (each event happens once).</summary>
public sealed class MissionEvent
{
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public EventWhen When { get; set; } = EventWhen.ObjectiveStarts;
    public float Seconds { get; set; } = 5;
    public float[] Area { get; set; } = [0, 0, 0];
    public float Radius { get; set; } = 8;
    public List<EventAction> Actions { get; set; } = [];

    [JsonIgnore] public Vector3 AreaPosition { get => CustomMission.Vec(Area); set => Area = CustomMission.Arr(value); }

    [JsonIgnore] public string Summary => When switch
    {
        EventWhen.ObjectiveStarts => "When it starts",
        EventWhen.AfterSeconds => $"{Seconds:0.#} s after it starts",
        EventWhen.PlayerReachesArea => $"When the player reaches an area ({Radius:0.#} m)",
        _ => "When it is done",
    } + ": " + (Actions.Count == 0 ? "(nothing yet)" : string.Join(", ", Actions.Select(a => a.Summary)));

    public string? Problem()
    {
        if (Actions.Count == 0) return "it does nothing";
        if (When == EventWhen.AfterSeconds && Seconds < 0.1f) return "its wait is under 0.1 s";
        if (When == EventWhen.PlayerReachesArea && Radius < 1) return "its area is under 1 m";
        return Actions.Select(a => a.Problem()).FirstOrDefault(p => p != null);
    }
}

/// <summary>One thing an event does.</summary>
public sealed class EventAction
{
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public EventActionKind Kind { get; set; }
    /// <summary>The explosion, effect, sound, camera shake style, weapon or music trigger.</summary>
    public string Name { get; set; } = "";
    /// <summary>Where (explosions, effects, sounds, a teleport); a sound at 0, 0, 0 with <see cref="Everywhere"/> plays in 2D.</summary>
    public float[] At { get; set; } = [0, 0, 0];
    public bool Everywhere { get; set; }
    public float Intensity { get; set; } = 0.7f;
    public float Facing { get; set; }
    public string Text { get; set; } = "";
    public float Seconds { get; set; } = 5;
    public List<SquadPlacement> Squads { get; set; } = [];
    public List<LevelObject> Objects { get; set; } = [];

    [JsonIgnore] public Vector3 AtPosition { get => CustomMission.Vec(At); set => At = CustomMission.Arr(value); }

    /// <summary>Whether it happens at a place of its own (a dummy there names it to the script).</summary>
    [JsonIgnore] public bool HasPlace => Kind is EventActionKind.Explosion or EventActionKind.Effect or EventActionKind.Teleport
                                         || Kind == EventActionKind.Sound && !Everywhere;

    [JsonIgnore] public string Summary => Kind switch
    {
        EventActionKind.Explosion => $"explosion {Name}",
        EventActionKind.Effect => $"effect {Name}",
        EventActionKind.Sound => $"sound {Name}{(Everywhere ? " (2D)" : "")}",
        EventActionKind.CameraShake => $"camera shake {Name} {Intensity:0.##}",
        EventActionKind.Reinforcements => $"{Squads.Count} squad{(Squads.Count == 1 ? "" : "s")} come in",
        EventActionKind.Message => $"message \"{Text}\"",
        EventActionKind.GiveWeapon => $"weapon {Name}",
        EventActionKind.Teleport => "the player moved",
        EventActionKind.RemoveObjects => $"{Objects.Count} object{(Objects.Count == 1 ? "" : "s")} removed",
        EventActionKind.Music => $"music {Name}",
        _ => Kind.ToString(),
    };

    public string? Problem() => Kind switch
    {
        EventActionKind.Explosion or EventActionKind.Effect or EventActionKind.Sound or EventActionKind.CameraShake
            or EventActionKind.GiveWeapon or EventActionKind.Music when Name.Trim().Length == 0 => $"its {Kind} has no name",
        EventActionKind.Reinforcements when Squads.Count == 0 => "its reinforcements have no squads",
        EventActionKind.Reinforcements when Squads.Count > MissionObjective.MaxSquads => $"at most {MissionObjective.MaxSquads} squads come in at once",
        EventActionKind.Reinforcements when Squads.Any(q => q.Squad.Trim().Length == 0) => "a squad has no squad type",
        EventActionKind.Message when Text.Trim().Length == 0 => "its message is empty",
        EventActionKind.RemoveObjects when Objects.Count == 0 => "it removes nothing",
        EventActionKind.CameraShake when Intensity is < 0 or > 1 => "its shake's intensity isn't 0 to 1",
        _ => null,
    };
}

/// <summary>An object of the level, by its handle and number there (as a script names it), with its class and a name for people.</summary>
public sealed class LevelObject
{
    public uint Handle { get; set; } = 0xFFFFFFFF;
    public uint Number { get; set; }
    public string Class { get; set; } = "";
    public string Label { get; set; } = "";
    public float[] Position { get; set; } = [0, 0, 0];
    public override string ToString() => $"{(Label.Length > 0 ? Label : Class)} ({Handle:X8})";
}

/// <summary>A squad to spawn: its squads.xtbl name and where its spawn node is.</summary>
public sealed class SquadPlacement
{
    public string Squad { get; set; } = "";
    public float[] Position { get; set; } = [0, 0, 0];
    [JsonIgnore] public Vector3 At { get => CustomMission.Vec(Position); set => Position = CustomMission.Arr(value); }
}

/// <summary>
/// A hub: a level the player walks around between missions (the menu's CUSTOM MISSIONS starts it like a mission), with
/// mission givers: a person standing by a mission start node, whom the player talks to ("press X"); the game's popup
/// offers the mission (its description) to accept or decline. Accepted, the hub ends and the mission starts on the same
/// level; once it is over (complete or failed) the hub comes back. Its name ends in _hub, as the loader knows it by.
/// </summary>
public sealed class MissionHub
{
    public string Name { get; set; } = "";
    public string Description { get; set; } = "";
    public string Level { get; set; } = "";
    public byte HandleZone { get; set; }
    public float[] Start { get; set; } = [0, 0, 0];
    public float StartFacing { get; set; }
    public List<MissionGiver> Givers { get; set; } = [];

    [JsonIgnore] public Vector3 StartPosition { get => CustomMission.Vec(Start); set => Start = CustomMission.Arr(value); }
    [JsonIgnore] public string MenuName => Name.Replace('_', ' ').ToUpperInvariant();

    public const string Suffix = "_hub";

    /// <summary>A hub's name from what someone typed: as a mission's, ending in _hub.</summary>
    public static string NameFrom(string typed)
    {
        string name = CustomMission.NameFrom(typed);
        if (name.EndsWith(Suffix, StringComparison.Ordinal)) name = name[..^Suffix.Length];
        if (name.Length > CustomMission.MaxNameLength - Suffix.Length) name = name[..(CustomMission.MaxNameLength - Suffix.Length)];
        return name.TrimEnd('_') + Suffix;
    }

    public string? Problem(IEnumerable<CustomMission> missions)
    {
        if (Name.Length == 0 || NameFrom(Name) != Name) return "its name must be lower case letters, digits and _, ending in _hub";
        if (Level.Length == 0) return "it has no level";
        if (Givers.Count == 0) return "it has no mission givers";
        if (Givers.Count > 12) return "at most 12 mission givers";
        for (int i = 0; i < Givers.Count; i++)
        {
            MissionGiver g = Givers[i];
            CustomMission? m = missions.FirstOrDefault(x => x.Name.Equals(g.Mission, StringComparison.OrdinalIgnoreCase));
            if (m == null) return $"giver {i + 1}: its mission {g.Mission} isn't one of the missions";
            if (!m.Level.Equals(Level, StringComparison.OrdinalIgnoreCase)) return $"giver {i + 1}: its mission {g.Mission} is on another level ({m.Level})";
            if (g.Squad.Trim().Length == 0) return $"giver {i + 1}: no person (squad) chosen";
            if (g.Radius < 1) return $"giver {i + 1}: the talking distance is under 1 m";
        }
        return null;
    }
}

/// <summary>A hub's mission giver: the person (a squad of one, friendly), where they stand, the start node by them, the mission.</summary>
public sealed class MissionGiver
{
    public string Mission { get; set; } = "";
    public string Squad { get; set; } = "";
    public float[] At { get; set; } = [0, 0, 0];
    public float Facing { get; set; }
    /// <summary>How near the player must be to talk (m).</summary>
    public float Radius { get; set; } = 3;
    /// <summary>The "press X" line.</summary>
    public string Prompt { get; set; } = "Talk";

    [JsonIgnore] public Vector3 AtPosition { get => CustomMission.Vec(At); set => At = CustomMission.Arr(value); }

    /// <summary>The mission start node: a step behind the person (they stand in front of it), as the map shows it.</summary>
    [JsonIgnore] public Vector3 NodePosition
    {
        get
        {
            float a = Facing * MathF.PI / 180;
            return AtPosition - new Vector3(MathF.Sin(a), 0, MathF.Cos(a)) * 1.5f;
        }
    }
}

/// <summary>
/// Every custom mission, kept in one file (build\dlc07\custom_missions.json beside the pack it makes: the game
/// doesn't read it). Missions are built in its order; the menu lists them so.
/// </summary>
public sealed class CustomMissionList
{
    public int Version { get; set; } = 1;
    public List<CustomMission> Missions { get; set; } = [];
    public List<MissionHub> Hubs { get; set; } = [];

    static readonly JsonSerializerOptions Options = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    public static CustomMissionList Load(string path)
    {
        if (!File.Exists(path)) return new CustomMissionList();
        return JsonSerializer.Deserialize<CustomMissionList>(File.ReadAllText(path), Options) ?? new CustomMissionList();
    }

    public void Save(string path)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temp = path + ".new";
        File.WriteAllText(temp, JsonSerializer.Serialize(this, Options));
        File.Move(temp, path, overwrite: true);
    }

    /// <summary>The layer number of each mission and hub, by name: 129 and up, per level (128 is the campaign's own missions').</summary>
    public Dictionary<string, int> LayerNumbers()
    {
        var numbers = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        var all = Missions.Select(m => (m.Name, m.Level)).Concat(Hubs.Select(h => (h.Name, h.Level)));
        foreach (var level in all.GroupBy(x => x.Level, StringComparer.OrdinalIgnoreCase))
        {
            int next = 129;
            foreach (var x in level) numbers[x.Name] = next++;
        }
        return numbers;
    }
}
