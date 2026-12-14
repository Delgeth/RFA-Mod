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
    /// <summary>The mission area's shape: the sphere of <see cref="AreaRadius"/>, or a box.</summary>
    public RegionShape AreaShape { get; set; } = new();

    [JsonIgnore] public Vector3 AreaPosition { get => Vec(AreaCentre); set => AreaCentre = Arr(value); }

    // ---- The player at the start (as the campaign's missions set them up)
    /// <summary>Their weapons taken away first (sf_pf_player_reset_all_weapons), so they have only <see cref="Weapons"/>.</summary>
    public bool ResetWeapons { get; set; }
    /// <summary>Weapons given (weapons.xtbl names, sf_pf_give_player_weapon); the first is the one in hand.</summary>
    public List<string> Weapons { get; set; } = [];
    /// <summary>The player's upgrade tier (sf_player_set_upgrade_tier), or 0 to leave it.</summary>
    public int UpgradeTier { get; set; }
    /// <summary>A vehicle, exo or walker the player starts in (sf_pf_put_into_vehicle), or none.</summary>
    public VehiclePlacement? StartVehicle { get; set; }
    /// <summary>Kept in it (sf_pf_lock_player_in_vehicle) until the mission is over.</summary>
    public bool LockInVehicle { get; set; }
    /// <summary>Salvage given when it's complete (sf_pf_give_salvage).</summary>
    public int RewardSalvage { get; set; }

    /// <summary>The game's own fields for the mission (its missions.xtbl row): music, ambience, personas, cutscenes, screens and the rest.</summary>
    public MissionSettings Game { get; set; } = new();

    /// <summary>A briefing screen as it starts, and a debriefing screen once it's complete (none: empty).</summary>
    public MissionScreen Briefing { get; set; } = new();
    public MissionScreen Debriefing { get; set; } = new();

    /// <summary>
    /// The mission's own objects (zone objects placed in the level editor: barricades, crates, lights, effects, chunks...),
    /// each as a zone object's block (ZoneObject.ToBlock). They are there only while the mission is on: built into its layers.
    /// </summary>
    public List<byte[]> Objects { get; set; } = [];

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
        if (AreaOn && !AreaShape.Box && AreaRadius < 10) return "its mission area's radius is under 10 m";
        if (AreaOn && AreaShape.Problem() is { } shape) return $"its mission area: {shape}";
        if (AreaOn && LeaveSeconds < 1) return "its mission area gives under a second to come back";
        if (AreaOn && !AreaShape.Contains(AreaPosition, AreaRadius, StartPosition)) return "the player starts outside its mission area";
        if (UpgradeTier is < 0 or > 5) return "its upgrade tier is 0 (left as it is) to 5";
        if (RewardSalvage < 0) return "its salvage reward is under 0";
        if (Weapons.Any(w => w.Trim().Length == 0)) return "a weapon given at the start has no name";
        if (StartVehicle is { } v && v.Problem() is { } vp) return $"the vehicle the player starts in: {vp}";
        if (StartVehicle is { Kind: VehicleKind.Turret }) return "the player can't start in a turret (start them at it instead)";
        if (Game.Problem() is { } settings) return $"its game settings: {settings}";
        if (Briefing.Problem() is { } brief) return $"its briefing screen: {brief}";
        if (Debriefing.Problem() is { } debrief) return $"its debriefing screen: {debrief}";
        if (Objectives.All(o => o.Optional)) return "every objective is a side objective (at least one must be needed)";
        for (int i = 0; i < Objectives.Count; i++)
            if (Objectives[i].Optional && (Objectives[i].Checkpoint || Objectives[i].CheckpointArea)) return $"objective {i + 1}: a side objective can't have a checkpoint";
        var flagsSet = Objectives.SelectMany(o => o.Events.SelectMany(e => e.Actions)).Where(a => a.Kind == EventActionKind.SetFlag).Select(a => a.Name.Trim()).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var e in Objectives.SelectMany(o => o.Events).Where(e => e.When == EventWhen.FlagSet))
            if (!flagsSet.Contains(e.Name.Trim())) return $"an event waits for the flag \"{e.Name.Trim()}\", which no event sets";
        for (int i = 0; i < Objectives.Count; i++)
            if (Objectives[i].Problem() is { } problem) return $"objective {i + 1}: {problem}";
        // The game keeps a mission's checkpoint as 0 to 11 (sf_mf_checkpoint_save_index takes up to 11; its start is 0).
        if (MissionLayer.CheckpointCount(this) > 12) return $"{MissionLayer.CheckpointCount(this) - 1} checkpoints: the game takes at most 11 in a mission";
        int patrols = Objectives.SelectMany(o => o.Squads.Concat(o.Allies).Concat(o.Events.SelectMany(e => e.Actions.SelectMany(a => a.Squads))))
                                .Count(q => q.Orders == SquadOrders.Patrol);
        if (patrols > SquadPlacement.MostPatrols) return $"{patrols} patrolling squads: the game holds at most {SquadPlacement.MostPatrols} patrols at once";
        return null;
    }

    /// <summary>
    /// Every persona the mission speaks with: its Persona_List, the radio lines' and the squads' voices
    /// (the game plays only personas loaded with the mission).
    /// </summary>
    public List<string> PersonasUsed()
    {
        var all = new List<string>();
        void Add(string p) { p = p.Trim(); if (p.Length > 0 && !all.Contains(p, StringComparer.OrdinalIgnoreCase)) all.Add(p); }
        foreach (var p in Game.Personas) Add(p);
        foreach (var o in Objectives)
        {
            foreach (var a in o.Events.SelectMany(e => e.Actions))
            {
                if (a.Kind == EventActionKind.Radio && a.Name.Trim().Length > 0) Add(a.Persona);
                foreach (var q in a.Squads) Add(q.Voice);
            }
            foreach (var q in o.Squads.Concat(o.Allies)) Add(q.Voice);
        }
        return all;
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
    /// <summary>Protect allies: friendly squads that must live through a countdown (squads may attack); failed if one is killed.</summary>
    Protect,
    /// <summary>Escort: friendly squads make for an area (Move Attack); done when they're all in it, failed if one is killed.</summary>
    Escort,
    /// <summary>Defend: an object of the level that must stand through a countdown while squads attack; failed if it's destroyed.</summary>
    Defend,
    /// <summary>Use something: a place (a console, a switch) marked; done when the player presses "use" there.</summary>
    UseConsole,
    /// <summary>Get in: the objective's first vehicle or exo, marked; done when the player is in it.</summary>
    EnterVehicle,
    /// <summary>Destroy vehicles: the objective's vehicles, exos and turrets; done when all are destroyed.</summary>
    DestroyVehicles,
    /// <summary>Collect salvage: done once the player has at least <see cref="MissionObjective.Count"/> salvage (ec_player_has_salvage_amount).</summary>
    CollectSalvage,
    /// <summary>Kill a number of people: done once <see cref="MissionObjective.Count"/> of the objective's squads' people (and its events' reinforcements') are dead, by anyone: worked out each frame from how many are alive.</summary>
    KillCount,
}

public enum VehicleKind
{
    /// <summary>object_vehicle_spawn_node: a vehicle spawn group (spawn_group_vehicle.xtbl: walkers, flyers, LAVs, tanks).</summary>
    Vehicle,
    /// <summary>object_exo_spawn_node: an exo (exo_type: rf_exo, miner_exo).</summary>
    Exo,
    /// <summary>object_turret_spawn_node: a turret (turret_type, turrets.xtbl), there from the mission's start.</summary>
    Turret,
}

/// <summary>
/// A vehicle, exo or turret a mission spawns (as the campaign's: sf_of_spawn_vehicle / sf_spawn_exo on its node; a
/// turret node is there with the mission's layer).
/// </summary>
public sealed class VehiclePlacement
{
    public VehicleKind Kind { get; set; }
    /// <summary>Its spawn group (a vehicle), exo_type (an exo) or turret_type (a turret).</summary>
    public string Type { get; set; } = "";
    public float[] Position { get; set; } = [0, 0, 0];
    public float Facing { get; set; }
    /// <summary>Can't be destroyed while the mission is on (sf_pf_vehicle_set_mission_invulnerable / _exo_).</summary>
    public bool Invulnerable { get; set; }
    /// <summary>A turret that fires by itself (autoturret), with nobody in it.</summary>
    public bool Automatic { get; set; }
    // ---- Once it's there (a vehicle: its handle from its node, sf_vf_get_vehicle_from_node)
    /// <summary>Its health never falls under 1 (sf_vehicle_never_die): it can be beaten but not destroyed.</summary>
    public bool NeverDies { get; set; }
    /// <summary>Its health at the start, percent (100: as it comes).</summary>
    public float Health { get; set; } = 100;
    /// <summary>Its headlights: "" as the game decides, "on", or "off".</summary>
    public string Headlights { get; set; } = "";
    /// <summary>Held where it is (sf_of_vehicle_lock_position).</summary>
    public bool Locked { get; set; }
    /// <summary>The player can't get in (sf_of_vehicle_player_enable false).</summary>
    public bool NoPlayer { get; set; }
    /// <summary>Can't be pushed about (sf_of_vehicle_set_infinite_mass).</summary>
    public bool Immovable { get; set; }
    /// <summary>Whether anything is set once it's there.</summary>
    [JsonIgnore] public bool HasSetup => Kind == VehicleKind.Vehicle && (NeverDies || Health < 100 || Headlights.Length > 0 || Locked || NoPlayer || Immovable);

    [JsonIgnore] public Vector3 At { get => CustomMission.Vec(Position); set => Position = CustomMission.Arr(value); }

    [JsonIgnore] public string Summary => $"{Kind}: {(Type.Length > 0 ? Type : "?")}" + (Invulnerable ? " (can't be destroyed)" : "") + (Kind == VehicleKind.Turret && Automatic ? " (automatic)" : "")
        + (NeverDies ? " (never dies)" : "") + (Health < 100 ? $" ({Health:0}%)" : "") + (Locked ? " (held)" : "") + (NoPlayer ? " (not for the player)" : "");

    public string? Problem() => Type.Trim().Length == 0 ? $"a {Kind.ToString().ToLowerInvariant()} has no type"
        : Health is <= 0 or > 100 ? "a vehicle's health is 1 to 100 percent"
        : Headlights is not ("" or "on" or "off") ? "a vehicle's headlights are \"\", on or off"
        : null;

    public static string DefaultType(VehicleKind kind) => kind switch
    {
        VehicleKind.Exo => "rf_exo",
        VehicleKind.Turret => "turret_mar_burst",
        _ => "Marauder Light Walker",
    };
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
    /// <summary>The area's shape (Reach an area, Escort, Use something): the sphere of <see cref="Radius"/>, or a box.</summary>
    public RegionShape AreaShape { get; set; } = new();

    // Hold out
    public float Seconds { get; set; } = 60;

    // ---- How it starts, and what happens when it is done (the mission's flow)

    /// <summary>When it starts, once the one before is done: at once, after a wait, or once the player reaches an area.</summary>
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public ObjectiveStart StartsWhen { get; set; } = ObjectiveStart.Now;
    public float StartDelay { get; set; } = 5;
    public float[] StartArea { get; set; } = [0, 0, 0];
    public float StartRadius { get; set; } = 8;
    public RegionShape StartShape { get; set; } = new();

    /// <summary>A line on the HUD before it starts (the game's help message box), for <see cref="BriefingSeconds"/>; empty: none.</summary>
    public string Briefing { get; set; } = "";
    public float BriefingSeconds { get; set; } = 5;

    /// <summary>A checkpoint when it is done: dying after it starts the player again at <see cref="Respawn"/>, at the next objective.</summary>
    public bool Checkpoint { get; set; }
    public float[] Respawn { get; set; } = [0, 0, 0];
    public float RespawnFacing { get; set; }

    /// <summary>
    /// A checkpoint the player saves by walking into an area while the objective runs (shown as CHECKPOINT REACHED): dying
    /// after it, or LOAD CHECKPOINT, starts the objective again, with the player in the area's middle facing
    /// <see cref="CheckpointAreaFacing"/>.
    /// </summary>
    public bool CheckpointArea { get; set; }
    public float[] CheckpointAreaAt { get; set; } = [0, 0, 0];
    public float CheckpointAreaRadius { get; set; } = 6;
    public RegionShape CheckpointAreaShape { get; set; } = new();
    public float CheckpointAreaFacing { get; set; }

    /// <summary>Objects of the level taken away when it is done (a barricade, a door; a force field is switched off).</summary>
    public List<LevelObject> RemoveWhenDone { get; set; } = [];

    /// <summary>Scripted events tied to it: things that happen when it starts, a while after, when the player gets somewhere, or when it is done.</summary>
    public List<MissionEvent> Events { get; set; } = [];

    /// <summary>Friendly squads (Protect, Escort): spawned with it, Standard orders (Escort: Move Attack to the area).</summary>
    public List<SquadPlacement> Allies { get; set; } = [];
    /// <summary>Vehicles, exos and turrets spawned with it (any kind; what Get in / Destroy vehicles are about).</summary>
    public List<VehiclePlacement> Vehicles { get; set; } = [];
    /// <summary>The "press" line (Use something).</summary>
    public string Prompt { get; set; } = "Use";
    /// <summary>A boss health bar for its first vehicle (Destroy vehicles), with this name on it (empty: none).</summary>
    public string BossName { get; set; } = "";
    /// <summary>
    /// Kill squads and Hold out: its squads come in the game's spawn waves (none: all at once). Its squads are then the
    /// waves' spawn nodes, each spawned again and again; Kill squads is done once the last wave has come and none are left.
    /// </summary>
    public List<SpawnWave> Waves { get; set; } = [];
    [JsonIgnore] public bool TakesWaves => Kind is ObjectiveKind.KillSquads or ObjectiveKind.Survive;
    [JsonIgnore] public bool HasWaves => TakesWaves && Waves.Count > 0;

    [JsonIgnore] public Vector3 StartAreaPosition { get => CustomMission.Vec(StartArea); set => StartArea = CustomMission.Arr(value); }
    [JsonIgnore] public Vector3 RespawnPosition { get => CustomMission.Vec(Respawn); set => Respawn = CustomMission.Arr(value); }
    [JsonIgnore] public Vector3 CheckpointAreaPosition { get => CustomMission.Vec(CheckpointAreaAt); set => CheckpointAreaAt = CustomMission.Arr(value); }

    // Destroy a target: an object of the level, by its handle and number there
    public uint Target { get; set; } = 0xFFFFFFFF;
    public uint TargetNumber { get; set; }
    public string TargetLabel { get; set; } = "";
    public float[] TargetPosition { get; set; } = [0, 0, 0];

    [JsonIgnore] public Vector3 AreaPosition { get => CustomMission.Vec(Area); set => Area = CustomMission.Arr(value); }

    /// <summary>A side objective: it runs beside the mission (the next objective starts at once); failing it only takes it off the HUD.</summary>
    public bool Optional { get; set; }
    /// <summary>Collect salvage, Kill a number: how many.</summary>
    public int Count { get; set; } = 10;
    /// <summary>An "x of y" counter on the HUD (the gameplay GUI's widget) for what is left to do: squads, vehicles or kills.</summary>
    public bool ShowCounter { get; set; }
    /// <summary>The counter's line (empty: the objective's own).</summary>
    public string CounterText { get; set; } = "";
    [JsonIgnore] public bool TakesCounter => Kind is ObjectiveKind.KillSquads or ObjectiveKind.MonsterCloset or ObjectiveKind.DestroyVehicles or ObjectiveKind.KillCount;

    /// <summary>A line for lists.</summary>
    [JsonIgnore] public string Summary => (Optional ? "(side) " : "") + Kind switch
    {
        ObjectiveKind.KillSquads when Waves.Count > 0 => $"Fight {Waves.Count} wave{(Waves.Count == 1 ? "" : "s")} from {Squads.Count} spawn{(Squads.Count == 1 ? "" : "s")}",
        ObjectiveKind.KillSquads => $"Kill {Squads.Count} squad{(Squads.Count == 1 ? "" : "s")}",
        ObjectiveKind.ReachArea => $"Reach the area ({AreaShape.Describe(Radius)})",
        ObjectiveKind.DestroyTarget => $"Destroy {(TargetLabel.Length > 0 ? TargetLabel : "a target")}",
        ObjectiveKind.MonsterCloset => $"Monster closet: {Squads.Count} squad{(Squads.Count == 1 ? "" : "s")}",
        ObjectiveKind.Survive => $"Hold out {Seconds:0} s" + (Squads.Count > 0 ? $" against {(Waves.Count > 0 ? $"{Waves.Count} waves from " : "")}{Squads.Count} squad{(Squads.Count == 1 ? "" : "s")}" : ""),
        ObjectiveKind.Protect => $"Protect {Allies.Count} squad{(Allies.Count == 1 ? "" : "s")} for {Seconds:0} s",
        ObjectiveKind.Escort => $"Escort {Allies.Count} squad{(Allies.Count == 1 ? "" : "s")} to the area",
        ObjectiveKind.Defend => $"Defend {(TargetLabel.Length > 0 ? TargetLabel : "a target")} for {Seconds:0} s",
        ObjectiveKind.UseConsole => $"Use: \"{Prompt}\"",
        ObjectiveKind.EnterVehicle => $"Get in {(Vehicles.Count > 0 ? Vehicles[0].Type : "a vehicle")}",
        ObjectiveKind.DestroyVehicles => $"Destroy {Vehicles.Count} vehicle{(Vehicles.Count == 1 ? "" : "s")}",
        ObjectiveKind.CollectSalvage => $"Collect {Count} salvage",
        ObjectiveKind.KillCount => $"Kill {Count}",
        _ => Kind.ToString(),
    } + (TimeLimit > 0 && !Timed ? $" (in {TimeLimit:0} s)" : "") + (Text.Length > 0 ? $": \"{Text}\"" : "")
      + (StartsWhen == ObjectiveStart.AfterDelay ? $"  [after {StartDelay:0.#} s]" : StartsWhen == ObjectiveStart.WhenPlayerReaches ? "  [on reaching an area]" : "")
      + (Checkpoint ? "  [checkpoint]" : "") + (CheckpointArea ? "  [checkpoint area]" : "");

    /// <summary>Whether its squads are what it is about (killed, or holding out against them).</summary>
    [JsonIgnore] public bool HasSquads => Kind is ObjectiveKind.KillSquads or ObjectiveKind.MonsterCloset or ObjectiveKind.Survive;
    /// <summary>Whether it takes enemy squads that attack (and aren't what it's about).</summary>
    [JsonIgnore] public bool TakesAttackers => Kind is ObjectiveKind.Protect or ObjectiveKind.Escort or ObjectiveKind.Defend or ObjectiveKind.UseConsole
                                                     or ObjectiveKind.EnterVehicle or ObjectiveKind.DestroyVehicles or ObjectiveKind.CollectSalvage or ObjectiveKind.KillCount;
    [JsonIgnore] public bool HasAllies => Kind is ObjectiveKind.Protect or ObjectiveKind.Escort;
    /// <summary>Whether it runs on a countdown (<see cref="Seconds"/>).</summary>
    [JsonIgnore] public bool Timed => Kind is ObjectiveKind.Survive or ObjectiveKind.Protect or ObjectiveKind.Defend;
    /// <summary>Whether it has an area (<see cref="Area"/>, <see cref="Radius"/>).</summary>
    [JsonIgnore] public bool HasArea => Kind is ObjectiveKind.ReachArea or ObjectiveKind.MonsterCloset or ObjectiveKind.Escort or ObjectiveKind.UseConsole;
    /// <summary>Whether it is about a picked object of the level.</summary>
    [JsonIgnore] public bool HasTarget => Kind is ObjectiveKind.DestroyTarget or ObjectiveKind.Defend;

    /// <summary>The HUD line when none was typed.</summary>
    [JsonIgnore] public string DefaultText => Kind switch
    {
        ObjectiveKind.KillSquads => "Kill the enemies",
        ObjectiveKind.ReachArea => "Reach the marked area",
        ObjectiveKind.DestroyTarget => "Destroy the target",
        ObjectiveKind.MonsterCloset => "Kill the creatures",
        ObjectiveKind.Survive => "Hold out",
        ObjectiveKind.Protect => "Protect your allies",
        ObjectiveKind.Escort => "Escort your allies",
        ObjectiveKind.Defend => "Defend the target",
        ObjectiveKind.UseConsole => "Use the console",
        ObjectiveKind.EnterVehicle => "Get in the vehicle",
        ObjectiveKind.DestroyVehicles => "Destroy the vehicles",
        ObjectiveKind.CollectSalvage => "Collect salvage",
        ObjectiveKind.KillCount => "Kill the enemies",
        _ => "",
    };

    public string? Problem() => Kind switch
    {
        ObjectiveKind.KillSquads when Squads.Count == 0 => "no squads to kill",
        ObjectiveKind.KillSquads when Squads.Count > MaxSquads => $"at most {MaxSquads} squads in one objective (add another objective for the next wave)",
        ObjectiveKind.KillSquads when Squads.Any(s => s.Squad.Trim().Length == 0) => "a squad has no squad type",
        ObjectiveKind.ReachArea when !AreaShape.Box && Radius < 1 => "the area's radius is under 1 m",
        ObjectiveKind.ReachArea or ObjectiveKind.Escort or ObjectiveKind.UseConsole when AreaShape.Problem() is { } shape => $"its area: {shape}",
        ObjectiveKind.DestroyTarget when Target == 0xFFFFFFFF => "no target picked",
        ObjectiveKind.MonsterCloset when Squads.Count == 0 => "no squads come out of the closet",
        ObjectiveKind.MonsterCloset when Squads.Count > MaxSquads => $"at most {MaxSquads} squads in one closet",
        ObjectiveKind.Survive when Seconds < 5 => "under 5 seconds to hold out",
        ObjectiveKind.Survive when Squads.Count > MaxSquads => $"at most {MaxSquads} squads in one objective",
        ObjectiveKind.Protect or ObjectiveKind.Escort when Allies.Count == 0 => "no allies to look after",
        ObjectiveKind.Protect or ObjectiveKind.Defend when Seconds < 5 => "under 5 seconds to hold out",
        ObjectiveKind.Escort or ObjectiveKind.UseConsole when !AreaShape.Box && Radius < 1 => "the area's radius is under 1 m",
        ObjectiveKind.Defend when Target == 0xFFFFFFFF => "no target picked",
        ObjectiveKind.EnterVehicle when Vehicles.Count == 0 || Vehicles[0].Kind == VehicleKind.Turret => "its first vehicle (the one to get in) must be a vehicle or an exo",
        ObjectiveKind.DestroyVehicles when Vehicles.Count == 0 => "no vehicles to destroy",
        ObjectiveKind.CollectSalvage or ObjectiveKind.KillCount when Count < 1 => "its number is under 1",
        ObjectiveKind.KillCount when Squads.Count == 0 && !ReinforcementSquads => "no squads to kill (kills are counted from the objective's squads and its events' reinforcements)",
        ObjectiveKind.KillCount when Count > MostKills => $"at most {MostKills} kills to count",
        _ when ShowCounter && Kind == ObjectiveKind.KillSquads && HasWaves => "a counter can't count spawn waves (the game doesn't say how many there will be)",
        _ when Squads.Count > MaxSquads || Allies.Count > MaxSquads => $"at most {MaxSquads} squads (and {MaxSquads} allies) in one objective",
        _ when Vehicles.Count > MaxVehicles => $"at most {MaxVehicles} vehicles in one objective",
        _ when Allies.Any(s => s.Squad.Trim().Length == 0) => "an ally squad has no squad type",
        _ when (HasSquads || TakesAttackers) && Squads.Any(s => s.Squad.Trim().Length == 0) => "a squad has no squad type",
        _ when Vehicles.Select(v => v.Problem()).FirstOrDefault(x => x != null) is { } vp => vp,
        _ when Squads.Concat(Allies).Select(q => q.Problem()).FirstOrDefault(x => x != null) is { } sp => sp,
        _ when HasWaves && Squads.Count == 0 => "waves but no squads to spawn them from",
        _ when HasWaves && Waves.Count > SpawnWave.MostWaves => $"at most {SpawnWave.MostWaves} waves",
        _ when HasWaves && Waves.Select(w => w.Problem()).FirstOrDefault(x => x != null) is { } wp => wp,
        _ when Squads.Concat(Allies).Any(q => q.Orders == SquadOrders.UseTurret) && Vehicles.All(v => v.Kind != VehicleKind.Turret) => "a squad mans a turret, but the objective has no turret",
        _ when HasSquads && Squads.Any(s => s.Squad.Trim().Length == 0) => "a squad has no squad type",
        _ when TimeLimit is > 0 and < 5 => "a time limit under 5 seconds",
        _ when StartsWhen == ObjectiveStart.AfterDelay && StartDelay < 0.5f => "a wait before it under half a second",
        _ when StartsWhen == ObjectiveStart.WhenPlayerReaches && !StartShape.Box && StartRadius < 1 => "the area that starts it is under 1 m",
        _ when StartsWhen == ObjectiveStart.WhenPlayerReaches && StartShape.Problem() is { } startShape => $"the area that starts it: {startShape}",
        _ when Briefing.Trim().Length > 0 && BriefingSeconds < 1 => "its briefing shows under a second",
        _ when Checkpoint && RespawnPosition == Vector3.Zero => "its checkpoint has no place to start again",
        _ when CheckpointArea && CheckpointAreaPosition == Vector3.Zero => "its checkpoint area has no place",
        _ when CheckpointArea && !CheckpointAreaShape.Box && CheckpointAreaRadius < 1 => "its checkpoint area is under 1 m",
        _ when CheckpointArea && CheckpointAreaShape.Problem() is { } checkpointShape => $"its checkpoint area: {checkpointShape}",
        _ when Events.Select((e, i) => (e.Problem(), i)).FirstOrDefault(x => x.Item1 != null) is ({ } problem, int at) => $"event {at + 1}: {problem}",
        _ when Events.Any(e => e.When == EventWhen.AllyReachesArea) && !(HasAllies && Allies.Count > 0) => "an event waits for an ally to get somewhere, but the objective has no allies",
        _ when Events.Any(e => e.When == EventWhen.PlayerKills) && !(TakesAttackers || HasSquads) && !ReinforcementSquads
            => "an event counts kills, but the objective has no squads (kills are counted from its squads and its events' reinforcements)",
        _ => null,
    };

    public const int MaxSquads = 8;
    public const int MaxVehicles = 6;
    /// <summary>Whether any of its events brings in squads.</summary>
    [JsonIgnore] public bool ReinforcementSquads => Events.Any(e => e.Actions.Any(a => a.Kind == EventActionKind.Reinforcements && a.Squads.Count > 0));

    /// <summary>Kill a number: the most counted.</summary>
    public const int MostKills = 999;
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
    /// <summary>When the player leaves an area while it is going on (ec_gem_object_exit_trigger).</summary>
    PlayerLeavesArea,
    /// <summary>When an enemy (any non-player, unfriendly person) gets into an area (ec_gem_any_human_enter_trigger).</summary>
    EnemyEntersArea,
    /// <summary>When one of the objective's ally squads gets into an area (ec_squad_is_in_trigger).</summary>
    AllyReachesArea,
    /// <summary>When the player presses a button (ec_control_button_triggered, <see cref="MissionEvent.Button"/>).</summary>
    ButtonPressed,
    /// <summary>When the player is shot at (ec_gem_player_under_attack).</summary>
    PlayerUnderAttack,
    /// <summary>When the player is out of combat (ec_player_out_of_combat).</summary>
    PlayerOutOfCombat,
    /// <summary>When the player picks up a weapon (ec_gem_weapon_acquired, <see cref="MissionEvent.Name"/>).</summary>
    WeaponPickedUp,
    /// <summary>When the player has at least <see cref="MissionEvent.Count"/> salvage (ec_player_has_salvage_amount).</summary>
    SalvageReached,
    /// <summary>When <see cref="MissionEvent.Count"/> of the objective's squads' people are dead since it started (counted from how many are alive).</summary>
    PlayerKills,
    /// <summary>When one of the objective's vehicles is damaged to <see cref="MissionEvent.Percent"/> (ec_gem_vehicle_damaged).</summary>
    VehicleDamaged,
    /// <summary>When the player gets into one of the objective's vehicles (ec_gem_player_enters_vehicle).</summary>
    VehicleEntered,
    /// <summary>When the camera looks at the area's middle (ec_camera_looking_at).</summary>
    LooksAt,
    /// <summary>By chance: one in <see cref="MissionEvent.Count"/>, tried every <see cref="MissionEvent.Seconds"/> (ec_dice_roll_sided_dice).</summary>
    Chance,
    /// <summary>When the player uses the magnet gun (ec_gem_magnet_placed, any object).</summary>
    MagnetUsed,
    /// <summary>When another event has set a flag (<see cref="MissionEvent.Name"/>; EventActionKind.SetFlag).</summary>
    FlagSet,
}

/// <summary>The buttons an event can wait for (ec_control_button_triggered's index: the game's pad buttons, mapped to keys on PC).</summary>
public static class EventButtons
{
    public static readonly string[] Names =
        ["A (jump)", "B (crouch)", "X (use, reload)", "Y (change weapon)", "L1 (grenade)", "R1 (melee)", "L2 (aim)", "R2 (fire)",
         "D-pad right", "D-pad up", "D-pad left", "D-pad down", "Back", "Start", "Left stick", "Right stick"];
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
    /// <summary>A voice line over the radio (sf_audio_play_persona_line: a persona and its line), with text on screen; the next spoken action waits for it.</summary>
    Radio,
    /// <summary>A conversation (voice_conversations.xtbl) played (object_prepared_audio, sf_audio_play_conversation); the next spoken action waits for it.</summary>
    Conversation,
    /// <summary>A banner across the HUD (the gameplay GUI's: sf_gf_gui_change_banner) for some seconds.</summary>
    Banner,
    /// <summary>The HUD hidden (<see cref="EventAction.On"/> false) or shown again (sf_hf_hide_hud / sf_hf_show_hud).</summary>
    Hud,
    /// <summary>The screen fades to black (<see cref="EventAction.On"/> false) or back in, over <see cref="EventAction.Seconds"/>.</summary>
    Fade,
    /// <summary>A cutscene: the camera's shots one after another (sf_cf_set_camera each frame), with the player's controls off (not sf_cf_start_cutscene: its screen is black outside a real cutscene).</summary>
    Cutscene,
    /// <summary>Objects marked on the minimap as critical (sf_minimap_set_critical_blip), or the marks taken off.</summary>
    MapMarker,
    /// <summary>The GPS's route to a place (sf_set_gps_destination_pos), or off (<see cref="EventAction.On"/> false).</summary>
    Gps,
    /// <summary>The mission ended now: complete (<see cref="EventAction.On"/>) or failed.</summary>
    EndMission,
    /// <summary>A setting of the player's (<see cref="EventAction.Name"/>: one of <see cref="PlayerSettings"/>), on or off.</summary>
    PlayerSetting,
    /// <summary>A weapon unlocked for the player (sf_pf_player_unlock_weapon), as found in the campaign.</summary>
    UnlockWeapon,
    /// <summary>Lights of the level: their colour, brightness, and whether they're on (sf_lf_change_light_color / _intensity, sf_lf_toggle_light_visibility).</summary>
    Lights,
    /// <summary>The fog: its density and colour (sf_ff_tod_set_density, sf_ff_tod_set_color).</summary>
    Fog,
    /// <summary>The wind: its direction (<see cref="EventAction.Facing"/>) and speed (<see cref="EventAction.Amount"/>).</summary>
    Wind,
    /// <summary>A switch of the music (sf_audio_set_music_switch).</summary>
    MusicSwitch,
    /// <summary>An event posted to the music (sf_audio_post_music_event).</summary>
    MusicEvent,
    /// <summary>Combat music held on (<see cref="EventAction.On"/>) or let go back to normal (sf_audio_set_music_combat_awareness_override).</summary>
    CombatMusic,
    /// <summary>Objects of the level moved to a place (sf_of_warp_to_position).</summary>
    MoveObjects,
    /// <summary>Objects of the level damaged by <see cref="EventAction.Amount"/> hit points (sf_of_damage_direct).</summary>
    DamageObjects,
    /// <summary>Objects of the level pushed (sf_pf_apply_physics_impulse) towards <see cref="EventAction.Facing"/>, up <see cref="EventAction.Pitch"/> degrees.</summary>
    PushObjects,
    /// <summary>Objects of the level hidden (<see cref="EventAction.On"/> false) or shown (sf_of_hide_object / sf_of_show_object).</summary>
    ShowObjects,
    /// <summary>Objects of the level brought back (sf_of_restore_object): what was destroyed or removed.</summary>
    RestoreObjects,
    /// <summary>Everything in a sphere broken off (sf_pf_create_shapecutter, <see cref="EventAction.Amount"/> its radius).</summary>
    Shapecutter,
    /// <summary>Salvage given to the player (<see cref="EventAction.Amount"/>).</summary>
    GiveSalvage,
    /// <summary>An item (items.xtbl) dropped at a place (sf_item_drop).</summary>
    DropItem,
    /// <summary>An achievement unlocked (sf_achievement_unlock).</summary>
    Achievement,
    /// <summary>An audio log unlocked and played at a place (sf_unlock_and_play_audio_log).</summary>
    AudioLog,
    /// <summary>A flag set, which events waiting for it (EventWhen.FlagSet) go on.</summary>
    SetFlag,
    /// <summary>The objective's squads (all of them, enemies and allies): a setting on or off, or killed or taken away (<see cref="EventAction.Name"/>: one of <see cref="SquadSettings"/>).</summary>
    SquadSetting,
}

/// <summary>What a PlayerSetting action changes: its name (kept in the mission) and what the builder calls it.</summary>
public static class PlayerSettings
{
    public static readonly (string Key, string Label)[] All =
    [
        ("unlimited_ammo", "Unlimited ammo"),
        ("walk_only", "Walk only (no running)"),
        ("jump", "Can jump"),
        ("flashlight", "Flashlight"),
        ("controls", "Player controls"),
        ("salvage_drops", "Salvage drops"),
    ];
    public static string Label(string key) => All.FirstOrDefault(x => x.Key == key).Label ?? key;
}

/// <summary>What a SquadSetting action does to the objective's squads.</summary>
public static class SquadSettings
{
    public static readonly (string Key, string Label)[] All =
    [
        ("perfect_aim", "Perfect aim at the player"),
        ("ignore_player", "Ignore the player"),
        ("invulnerable", "Can't be killed"),
        ("kill", "Killed (now)"),
        ("despawn", "Taken away (now)"),
    ];
    public static string Label(string key) => All.FirstOrDefault(x => x.Key == key).Label ?? key;
    /// <summary>Whether it is done once (not set on or off).</summary>
    public static bool Once(string key) => key is "kill" or "despawn";
}

/// <summary>One shot of a cutscene: the camera from a place to another (or still), looking from one point to another, for some seconds.</summary>
public sealed class CameraShot
{
    public float[] From { get; set; } = [0, 0, 0];
    public float[] To { get; set; } = [0, 0, 0];
    public float[] LookFrom { get; set; } = [0, 0, 0];
    public float[] LookTo { get; set; } = [0, 0, 0];
    /// <summary>Whether the camera moves (From to To, LookFrom to LookTo); else it stays at From looking at LookFrom.</summary>
    public bool Moves { get; set; }
    public float Seconds { get; set; } = 4;

    [JsonIgnore] public Vector3 FromPosition { get => CustomMission.Vec(From); set => From = CustomMission.Arr(value); }
    [JsonIgnore] public Vector3 ToPosition { get => CustomMission.Vec(To); set => To = CustomMission.Arr(value); }
    [JsonIgnore] public Vector3 LookFromPosition { get => CustomMission.Vec(LookFrom); set => LookFrom = CustomMission.Arr(value); }
    [JsonIgnore] public Vector3 LookToPosition { get => CustomMission.Vec(LookTo); set => LookTo = CustomMission.Arr(value); }

    public override string ToString() => $"{Seconds:0.#} s {(Moves ? "moving" : "still")} at {From[0]:0}, {From[1]:0}, {From[2]:0}";

    public string? Problem() => Seconds < 0.5f ? "a shot is under half a second"
        : FromPosition == LookFromPosition ? "a shot looks at the place it is (pick where it looks)"
        : Moves && ToPosition == LookToPosition ? "a moving shot ends looking at the place it is"
        : null;
}

/// <summary>
/// A screen at the mission's start (a briefing) or its end (a debriefing): the player's
/// controls stopped, a title in the banner and lines in the message box, held until a button is pressed (or some seconds).
/// </summary>
public sealed class MissionScreen
{
    public string Title { get; set; } = "";
    public List<string> Lines { get; set; } = [];
    /// <summary>Held until any button is pressed (after a second); else for <see cref="Seconds"/>.</summary>
    public bool WaitForButton { get; set; } = true;
    public float Seconds { get; set; } = 8;
    /// <summary>Each line's seconds when not waiting for a button (they show one after another).</summary>
    [JsonIgnore] public bool On => Title.Trim().Length > 0 || Lines.Any(l => l.Trim().Length > 0);

    public string? Problem() => !On ? null
        : Lines.Count(l => l.Trim().Length > 0) > 8 ? "at most 8 lines"
        : !WaitForButton && Seconds < 1 ? "it shows under a second"
        : null;
}

/// <summary>A scripted event: when it happens, and what happens then (each event happens once).</summary>
public sealed class MissionEvent
{
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public EventWhen When { get; set; } = EventWhen.ObjectiveStarts;
    public float Seconds { get; set; } = 5;
    public float[] Area { get; set; } = [0, 0, 0];
    public float Radius { get; set; } = 8;
    public RegionShape Shape { get; set; } = new();
    public List<EventAction> Actions { get; set; } = [];
    /// <summary>ButtonPressed: the button (EventButtons).</summary>
    public int Button { get; set; } = 2;
    /// <summary>WeaponPickedUp: the weapon; FlagSet: the flag.</summary>
    public string Name { get; set; } = "";
    /// <summary>SalvageReached: the salvage; PlayerKills: the kills; Chance: one in this many.</summary>
    public int Count { get; set; } = 5;
    /// <summary>VehicleDamaged: how badly (percent of its health gone).</summary>
    public float Percent { get; set; } = 50;
    /// <summary>VehicleDamaged, VehicleEntered: which of the objective's vehicles (from 0).</summary>
    public int Vehicle { get; set; }

    [JsonIgnore] public Vector3 AreaPosition { get => CustomMission.Vec(Area); set => Area = CustomMission.Arr(value); }
    /// <summary>Whether it is set off by an area (a trigger region).</summary>
    [JsonIgnore] public bool HasArea => When is EventWhen.PlayerReachesArea or EventWhen.PlayerLeavesArea or EventWhen.EnemyEntersArea or EventWhen.AllyReachesArea;
    /// <summary>Whether it has a place (an area, or a point looked at).</summary>
    [JsonIgnore] public bool HasPlace => HasArea || When == EventWhen.LooksAt;

    [JsonIgnore] public string Summary => When switch
    {
        EventWhen.ObjectiveStarts => "When it starts",
        EventWhen.AfterSeconds => $"{Seconds:0.#} s after it starts",
        EventWhen.PlayerReachesArea => $"When the player reaches an area ({Shape.Describe(Radius)})",
        EventWhen.PlayerLeavesArea => $"When the player leaves an area ({Shape.Describe(Radius)})",
        EventWhen.EnemyEntersArea => $"When an enemy gets into an area ({Shape.Describe(Radius)})",
        EventWhen.AllyReachesArea => $"When an ally gets to an area ({Shape.Describe(Radius)})",
        EventWhen.ButtonPressed => $"When {EventButtons.Names[Math.Clamp(Button, 0, EventButtons.Names.Length - 1)]} is pressed",
        EventWhen.PlayerUnderAttack => "When the player is attacked",
        EventWhen.PlayerOutOfCombat => "When the player is out of combat",
        EventWhen.WeaponPickedUp => $"When the player picks up {(Name.Trim().Length > 0 ? Name.Trim() : "a weapon")}",
        EventWhen.SalvageReached => $"When the player has {Count} salvage",
        EventWhen.PlayerKills => $"When {Count} of its squads' people are dead",
        EventWhen.VehicleDamaged => $"When vehicle {Vehicle + 1} is {Percent:0}% damaged",
        EventWhen.VehicleEntered => $"When the player gets in vehicle {Vehicle + 1}",
        EventWhen.LooksAt => "When the player looks at a place",
        EventWhen.Chance => $"By chance (1 in {Count} every {Seconds:0.#} s)",
        EventWhen.MagnetUsed => "When the player uses the magnet gun",
        EventWhen.FlagSet => $"When the flag \"{Name.Trim()}\" is set",
        _ => "When it is done",
    } + ": " + (Actions.Count == 0 ? "(nothing yet)" : string.Join(", ", Actions.Select(a => a.Summary)));

    public string? Problem()
    {
        if (Actions.Count == 0) return "it does nothing";
        if (When == EventWhen.AfterSeconds && Seconds < 0.1f) return "its wait is under 0.1 s";
        if (HasArea && !Shape.Box && Radius < 1) return "its area is under 1 m";
        if (HasArea && Shape.Problem() is { } shape) return $"its area: {shape}";
        if (When == EventWhen.ButtonPressed && Button is < 0 or > 15) return "its button isn't one of the game's";
        if (When is EventWhen.WeaponPickedUp or EventWhen.FlagSet && Name.Trim().Length == 0) return When == EventWhen.FlagSet ? "it waits for a flag with no name" : "it waits for a weapon with no name";
        if (When is EventWhen.SalvageReached or EventWhen.PlayerKills && Count < 1) return "its number is under 1";
        if (When == EventWhen.PlayerKills && Count > MissionObjective.MostKills) return $"at most {MissionObjective.MostKills} kills";
        if (When == EventWhen.Chance && (Count < 2 || Seconds < 0.5f)) return "its chance must be 1 in 2 or more, tried every half second or more";
        if (When == EventWhen.VehicleDamaged && Percent is <= 0 or > 100) return "its damage is 1 to 100 percent";
        if (When is EventWhen.VehicleDamaged or EventWhen.VehicleEntered && Vehicle < 0) return "it names no vehicle";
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
    /// <summary>Radio: who says it (audio_personas.xtbl Audio_Persona).</summary>
    public string Persona { get; set; } = "";
    /// <summary>On or off (the HUD, a fade in, map markers, the GPS, settings, lights, objects shown); EndMission: complete (else failed).</summary>
    public bool On { get; set; } = true;
    /// <summary>A number: salvage, damage, a push's force, the wind's speed, a shapecutter's radius, a light's brightness, the fog's density.</summary>
    public float Amount { get; set; } = 1;
    /// <summary>A colour (lights, fog), 0-1 each.</summary>
    public float[] Color { get; set; } = [1, 1, 1];
    /// <summary>Whether a light's colour / brightness is changed (Lights).</summary>
    public bool SetsColor { get; set; }
    public bool SetsAmount { get; set; }
    /// <summary>PushObjects: degrees up from level.</summary>
    public float Pitch { get; set; } = 30;
    /// <summary>A cutscene's shots.</summary>
    public List<CameraShot> Shots { get; set; } = [];
    /// <summary>Seconds after the action before it in the event (0: with it): the event's actions from here on wait this long first.</summary>
    public float Delay { get; set; }
    /// <summary>A message the player can turn off in the options (sf_hf_add_optional_help_message): hints.</summary>
    public bool Optional { get; set; }

    /// <summary>Whether it's a radio line or a conversation: spoken actions of an event play one after another.</summary>
    [JsonIgnore] public bool Spoken => Kind is EventActionKind.Radio or EventActionKind.Conversation;

    [JsonIgnore] public Vector3 AtPosition { get => CustomMission.Vec(At); set => At = CustomMission.Arr(value); }

    /// <summary>Whether it happens at a place of its own (a dummy there names it to the script).</summary>
    [JsonIgnore] public bool HasPlace => Kind is EventActionKind.Explosion or EventActionKind.Effect or EventActionKind.Teleport
                                             or EventActionKind.MoveObjects or EventActionKind.Shapecutter or EventActionKind.DropItem or EventActionKind.AudioLog
                                         || Kind == EventActionKind.Sound && !Everywhere
                                         || Kind == EventActionKind.Gps && On;
    /// <summary>Whether it works on objects of the level (<see cref="Objects"/>).</summary>
    [JsonIgnore] public bool HasObjects => Kind is EventActionKind.RemoveObjects or EventActionKind.MapMarker or EventActionKind.Lights or EventActionKind.MoveObjects
                                               or EventActionKind.DamageObjects or EventActionKind.PushObjects or EventActionKind.ShowObjects or EventActionKind.RestoreObjects;
    [JsonIgnore] public Vector3 ColorValue { get => CustomMission.Vec(Color); set => Color = CustomMission.Arr(value); }
    static string Things(int n) => $"{n} object{(n == 1 ? "" : "s")}";

    [JsonIgnore] public string Summary => Delay > 0 ? $"(+{Delay:0.#} s) {SummaryCore}" : SummaryCore;

    [JsonIgnore] string SummaryCore => Kind switch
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
        EventActionKind.Radio => Name.Trim().Length > 0 ? $"{Persona}: {Name}" : $"radio \"{Text}\"",
        EventActionKind.Conversation => $"conversation {Name}",
        EventActionKind.Banner => $"banner \"{Text}\"",
        EventActionKind.Hud => On ? "HUD shown" : "HUD hidden",
        EventActionKind.Fade => On ? $"fade in ({Seconds:0.#} s)" : $"fade out ({Seconds:0.#} s)",
        EventActionKind.Cutscene => $"cutscene ({Shots.Count} shot{(Shots.Count == 1 ? "" : "s")}, {Shots.Sum(x => x.Seconds):0.#} s)",
        EventActionKind.MapMarker => $"{Things(Objects.Count)} {(On ? "marked on the map" : "unmarked")}",
        EventActionKind.Gps => On ? "GPS route to a place" : "GPS route off",
        EventActionKind.EndMission => On ? "the mission complete" : "the mission failed",
        EventActionKind.PlayerSetting => $"{PlayerSettings.Label(Name)} {(On ? "on" : "off")}",
        EventActionKind.UnlockWeapon => $"weapon {Name} unlocked",
        EventActionKind.Lights => $"{Things(Objects.Count)} (lights) {(On ? "" : "off")}".TrimEnd(),
        EventActionKind.Fog => $"fog {Amount:0.###}",
        EventActionKind.Wind => $"wind {Amount:0.#} towards {Facing:0}°",
        EventActionKind.MusicSwitch => $"music switch {Name}",
        EventActionKind.MusicEvent => $"music event {Name}",
        EventActionKind.CombatMusic => On ? "combat music on" : "combat music back to normal",
        EventActionKind.MoveObjects => $"{Things(Objects.Count)} moved",
        EventActionKind.DamageObjects => $"{Things(Objects.Count)} damaged {Amount:0}",
        EventActionKind.PushObjects => $"{Things(Objects.Count)} pushed {Amount:0}",
        EventActionKind.ShowObjects => $"{Things(Objects.Count)} {(On ? "shown" : "hidden")}",
        EventActionKind.RestoreObjects => $"{Things(Objects.Count)} brought back",
        EventActionKind.Shapecutter => $"shapecutter {Amount:0.#} m",
        EventActionKind.GiveSalvage => $"{Amount:0} salvage",
        EventActionKind.DropItem => $"item {Name}",
        EventActionKind.Achievement => $"achievement {Name}",
        EventActionKind.AudioLog => $"audio log {Name}",
        EventActionKind.SetFlag => $"flag \"{Name}\" set",
        EventActionKind.SquadSetting => $"the objective's squads: {SquadSettings.Label(Name)}{(SquadSettings.Once(Name) ? "" : On ? " on" : " off")}",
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
        EventActionKind.Radio when Name.Trim().Length == 0 && Text.Trim().Length == 0 => "its radio line has no voice line or text",
        EventActionKind.Radio when Name.Trim().Length > 0 && Persona.Trim().Length == 0 => "its radio line has no persona to say it",
        EventActionKind.Conversation when Name.Trim().Length == 0 => "its conversation has no name",
        _ when Delay < 0 => "its delay is under 0",
        EventActionKind.Banner when Text.Trim().Length == 0 => "its banner is empty",
        EventActionKind.Banner or EventActionKind.Fade when Seconds < 0.1f => "it lasts under 0.1 s",
        EventActionKind.Cutscene when Shots.Count == 0 => "its cutscene has no shots",
        EventActionKind.Cutscene when Shots.Count > 12 => "at most 12 shots in a cutscene",
        EventActionKind.Cutscene when Shots.Select(x => x.Problem()).FirstOrDefault(x => x != null) is { } shot => shot,
        EventActionKind.PlayerSetting when PlayerSettings.All.All(x => x.Key != Name) => "it changes no setting",
        EventActionKind.SquadSetting when SquadSettings.All.All(x => x.Key != Name) => "it changes no setting",
        EventActionKind.UnlockWeapon or EventActionKind.MusicSwitch or EventActionKind.MusicEvent or EventActionKind.DropItem
            or EventActionKind.Achievement or EventActionKind.AudioLog or EventActionKind.SetFlag when Name.Trim().Length == 0 => "it has no name",
        _ when HasObjects && Objects.Count == 0 => "it names no objects",
        EventActionKind.Fog when Amount < 0 => "its density is under 0",
        EventActionKind.Wind or EventActionKind.DamageObjects or EventActionKind.PushObjects when Amount < 0 => "its amount is under 0",
        EventActionKind.Shapecutter when Amount is < 0.5f or > 50 => "its radius is 0.5 to 50 m",
        EventActionKind.GiveSalvage when Amount < 1 => "it gives under 1 salvage",
        _ when Color.Length != 3 || Color.Any(c => c is < 0 or > 10) => "its colour isn't three numbers 0 to 10",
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
    /// <summary>What they come in (the squad node's squad_vehicle / squad_exo, as the campaign's): nothing, a vehicle or an exo.</summary>
    public VehicleKind? Riding { get; set; }
    /// <summary>The vehicle's spawn group (vehicle_type) or the exo's exo_type.</summary>
    public string RideType { get; set; } = "";
    [JsonIgnore] public Vector3 At { get => CustomMission.Vec(Position); set => Position = CustomMission.Arr(value); }

    // ---- How they behave (see SquadOrders)

    [JsonConverter(typeof(JsonStringEnumConverter))]
    public SquadOrders Orders { get; set; } = SquadOrders.Default;
    /// <summary>A patrol's route (Patrol): its points in order, walked from the first.</summary>
    public List<float[]> Path { get; set; } = [];
    /// <summary>A patrol walks its route again and again (looping_patrol); else once.</summary>
    public bool Loop { get; set; } = true;
    /// <summary>A patrol walks with its weapons out (combat_ready).</summary>
    public bool WeaponsReady { get; set; }
    /// <summary>Where they go (Move to) or what they guard (Guard: the middle of the area).</summary>
    public float[] Goal { get; set; } = [0, 0, 0];
    /// <summary>The guarded area's size (Guard).</summary>
    public float GoalRadius { get; set; } = 10;
    /// <summary>How far they may chase from where they're meant to be (leash_distance): "" for the default, None, Low, Medium, High.</summary>
    public string Leash { get; set; } = "";
    /// <summary>They know where the player is from the start (force_player_knowledge).</summary>
    public bool KnowsPlayer { get; set; }
    /// <summary>The persona they speak with (sf_af_set_voice_persona), or "" for the squad's own.</summary>
    public string Voice { get; set; } = "";
    /// <summary>A weapon given to them (sf_af_give_weapon), or "".</summary>
    public string Weapon { get; set; } = "";
    /// <summary>They never miss the player (sf_af_perfect_aim).</summary>
    public bool PerfectAim { get; set; }
    /// <summary>They pay the player no heed (sf_af_ignore_player).</summary>
    public bool IgnorePlayer { get; set; }
    /// <summary>They can't be killed while the mission is on (sf_pf_human_set_mission_invulnerable).</summary>
    public bool Invulnerable { get; set; }

    [JsonIgnore] public Vector3 GoalPosition { get => CustomMission.Vec(Goal); set => Goal = CustomMission.Arr(value); }
    [JsonIgnore] public IReadOnlyList<Vector3> PathPoints => Path.Select(CustomMission.Vec).ToList();

    /// <summary>A short line for lists: the orders, when not the default.</summary>
    [JsonIgnore] public string OrdersSummary => Orders switch
    {
        SquadOrders.Default => "",
        SquadOrders.Patrol => $"patrols {Path.Count} points",
        _ => SquadOrderNames.Name(Orders).ToLowerInvariant(),
    };

    public string? Problem() => Orders switch
    {
        _ when Squad.Trim().Length == 0 => "a squad has no squad type",
        SquadOrders.Patrol when Path.Count < 2 => $"{Squad}'s patrol has under 2 points",
        SquadOrders.MoveTo or SquadOrders.Guard when GoalPosition == Vector3.Zero => $"{Squad} has nowhere to go",
        SquadOrders.Guard when GoalRadius < 2 => $"{Squad}'s area to guard is under 2 m",
        _ => null,
    };

    /// <summary>The most patrols the game holds at once (its object_patrol pool).</summary>
    public const int MostPatrols = 24;
}

/// <summary>
/// What a squad does once spawned, as the campaign's squads do it: the squad node's default_orders and the object it hangs
/// under (orders that take a place read it from the node's parent), and the order the script gives it (sf_af_orders).
/// </summary>
public enum SquadOrders
{
    /// <summary>Enemies attack the player ("Attack"); allies keep with them ("Standard").</summary>
    Default,
    /// <summary>Charge straight at the player ("Immediate Attack"), as the campaign's aliens.</summary>
    Rush,
    /// <summary>Stay where they are and fight from there ("LC Stationary").</summary>
    Hold,
    /// <summary>Lie in wait until the player comes near ("Ambush Ground").</summary>
    Ambush,
    /// <summary>Walk a route until they see the player ("Patrol": an object_patrol and its navpoints).</summary>
    Patrol,
    /// <summary>Move to a place, fighting on the way ("Move Attack" to an object_dummy).</summary>
    MoveTo,
    /// <summary>Hold an area and fight in it ("Defend": an object_bounding_box).</summary>
    Guard,
    /// <summary>Hunt the player, keeping out of sight ("Stalk").</summary>
    Stalk,
    /// <summary>Man the objective's nearest turret ("Use Turret": its turret node).</summary>
    UseTurret,
}

public static class SquadOrderNames
{
    public static string Name(SquadOrders o) => o switch
    {
        SquadOrders.Default => "Default (enemies attack, allies follow)",
        SquadOrders.Rush => "Rush the player",
        SquadOrders.Hold => "Hold position",
        SquadOrders.Ambush => "Ambush",
        SquadOrders.Patrol => "Patrol a route",
        SquadOrders.MoveTo => "Move to a place",
        SquadOrders.Guard => "Guard an area",
        SquadOrders.Stalk => "Stalk the player",
        SquadOrders.UseTurret => "Man a turret",
        _ => o.ToString(),
    };

    /// <summary>The squad node's default_orders for them (the game's names).</summary>
    public static string GameName(SquadOrders o, bool ally) => o switch
    {
        SquadOrders.Rush => "Immediate Attack",
        SquadOrders.Hold => "LC Stationary",
        SquadOrders.Ambush => "Ambush Ground",
        SquadOrders.Patrol => "Patrol",
        SquadOrders.MoveTo => "Move Attack",
        SquadOrders.Guard => "Defend",
        SquadOrders.Stalk => "Stalk",
        SquadOrders.UseTurret => "Use Turret",
        _ => "Standard",
    };

    public static readonly string[] Leashes = ["", "None", "Low", "Medium", "High"];
}

/// <summary>
/// One wave of the game's spawn waves (object_spawn_wave, as rf4_spawn_wave.xtbl describes them): it comes once what is left
/// of the squads is worth <see cref="Trigger"/> or less (squads.xtbl squad_value: most squads 2, some 4), and spawns squads
/// worth <see cref="Points"/>, one every <see cref="MinDelay"/> to <see cref="MaxDelay"/> seconds.
/// </summary>
public sealed class SpawnWave
{
    public int Trigger { get; set; } = 2;
    public int Points { get; set; } = 6;
    public float MinDelay { get; set; } = 1;
    public float MaxDelay { get; set; } = 2;

    public string? Problem() => Points < 1 ? "a wave spawns nothing (points under 1)"
        : Trigger < 0 ? "a wave's trigger is under 0"
        : MinDelay < 0 || MaxDelay < MinDelay ? "a wave's delays are wrong (the most under the least)"
        : null;

    public const int MostWaves = 10;
}

/// <summary>
/// The shape of an area the game checks with a trigger_region: a sphere (the area's radius, kept where it is used), or a
/// box (as 9 in 10 of the campaign's are): <see cref="Width"/> across and <see cref="Depth"/> along its facing, from a
/// metre under its middle up to <see cref="Height"/>, turned to <see cref="Facing"/> degrees.
/// </summary>
public sealed class RegionShape
{
    public bool Box { get; set; }
    public float Width { get; set; } = 10;
    public float Depth { get; set; } = 10;
    public float Height { get; set; } = 6;
    public float Facing { get; set; }

    public string Describe(float radius) => Box ? $"{Width:0.#} × {Depth:0.#} m box" : $"{radius:0.#} m";

    public string? Problem() => !Box ? null
        : Width < 0.5f || Depth < 0.5f ? "its box is under half a metre across"
        : Height < 1 ? "its box is under a metre high"
        : null;

    /// <summary>Whether a point is inside, for an area with its middle at <paramref name="middle"/>.</summary>
    public bool Contains(Vector3 middle, float radius, Vector3 point)
    {
        if (!Box) return Vector3.Distance(middle, point) <= radius;
        float a = Facing * MathF.PI / 180, s = MathF.Sin(a), c = MathF.Cos(a);
        Vector3 d = point - middle;
        float across = d.X * c - d.Z * s, along = d.X * s + d.Z * c;  // (the box's right is (c, 0, -s), its forward (s, 0, c))
        return MathF.Abs(across) <= Width / 2 && MathF.Abs(along) <= Depth / 2 && d.Y >= -1 && d.Y <= Height - 1;
    }

    /// <summary>The box's corners on the map (x, z), in order round it.</summary>
    public IReadOnlyList<Vector2> Corners(Vector3 middle)
    {
        float a = Facing * MathF.PI / 180, s = MathF.Sin(a), c = MathF.Cos(a);
        var right = new Vector2(c, -s) * (Width / 2);
        var forward = new Vector2(s, c) * (Depth / 2);
        var m = new Vector2(middle.X, middle.Z);
        return [m - right - forward, m + right - forward, m + right + forward, m - right + forward];
    }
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
    /// <summary>A looping effect on their mission start node while the mission can be taken (an animated ring on the ground).</summary>
    public bool Ring { get; set; } = true;
    /// <summary>The ring's effect (effects.xtbl): gp_marker_ground_a, the game's flat ground marker, by default.</summary>
    public string RingEffect { get; set; } = DefaultRing;
    public const string DefaultRing = "gp_marker_ground_a";
    /// <summary>The "press X" line.</summary>
    public string Prompt { get; set; } = "Talk";
    /// <summary>What they say when talked to, line by line, before the mission is offered.</summary>
    public List<DialogLine> Dialog { get; set; } = [];
    /// <summary>What they say when the mission is taken (before it starts), and when it's turned down (walking away).</summary>
    public DialogLine Accepted { get; set; } = new();
    public DialogLine Declined { get; set; } = new();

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
/// A line a mission giver says: its text on the screen (the game's help message) for a few seconds, and if named, a
/// voice line of the game's said by the person (sf_char_play_voice_line).
/// </summary>
public sealed class DialogLine
{
    public string Text { get; set; } = "";
    public float Seconds { get; set; } = 4;
    public string Voice { get; set; } = "";

    [JsonIgnore] public bool Said => Text.Trim().Length > 0 || Voice.Trim().Length > 0;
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
    /// <summary>Sectors of the custom levels, liberated by their missions and targets.</summary>
    public List<MissionSector> Sectors { get; set; } = [];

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

/// <summary>
/// A custom mission's fields in the game's missions.xtbl row, as the campaign's rows have them (each named after its field):
/// what the game loads for it and shows around it. Empty text leaves a field out.
/// </summary>
public sealed class MissionSettings
{
    /// <summary>music_mode_name (game_music_modes.xtbl Music_Mode): the music bank loaded with the mission ("Mission 4").</summary>
    public string Music { get; set; } = "";
    /// <summary>Ambient_Audio_Bank_Name (audio_banks.xtbl): its ambient sounds ("AMB_Mission04").</summary>
    public string AmbientBank { get; set; } = "";
    /// <summary>Persona_List (audio_personas.xtbl): the voices loaded with it, for voice lines and radio (the game tracks at most a few).</summary>
    public List<string> Personas { get; set; } = [];
    /// <summary>Starting_Cutscenes: videos (.bik) played as it starts.</summary>
    public List<string> StartingCutscenes { get; set; } = [];
    /// <summary>completion_cutscene: a video (.bik) played when it is complete.</summary>
    public string CompletionCutscene { get; set; } = "";
    /// <summary>completion_achievement (achievements.xtbl).</summary>
    public string Achievement { get; set; } = "";
    /// <summary>Next_Mission (missions.xtbl): the mission after it.</summary>
    public string NextMission { get; set; } = "";
    /// <summary>What happens when it's complete: the mission-over screen and the menu, play on in the level, or the next mission.</summary>
    public MissionEnd WhenComplete { get; set; } = MissionEnd.Menu;
    /// <summary>Player_Starts_in_Walker: the walker's sounds loaded at the start; null: when the player starts in a vehicle.</summary>
    public bool? StartsInWalker { get; set; }
    /// <summary>Use_Flyer_Hud: the flyer's HUD loaded.</summary>
    public bool FlyerHud { get; set; }
    /// <summary>Loading_Screens (loading_screen.xtbl): the screens shown while it loads, one of them first (Primary).</summary>
    public List<LoadingScreen> LoadingScreens { get; set; } = [];
    /// <summary>Thumbnail: the picture for save games (a .tga).</summary>
    public string Thumbnail { get; set; } = "ui_mission_01dlc.tga";
    /// <summary>Salvage_Multiplier: salvage picked up is worth this much.</summary>
    public float SalvageMultiplier { get; set; } = 1;
    /// <summary>Restart_Checkpoint: where a restart starts (-1 the start; 0 none set).</summary>
    public int RestartCheckpoint { get; set; }
    /// <summary>crit_area_line: the voice line when the player leaves the game's critical area.</summary>
    public string CritAreaLine { get; set; } = "mis_agn_leave_warning_rfc";
    /// <summary>crit_area_text: the string shown then.</summary>
    public string CritAreaText { get; set; } = "MISS_RETURN_TO_AREA";

    public static readonly string[] CritAreaLines = ["mis_agn_leave_warning_rfc", "mis_agn_leave_warning_driver", "mis_agn_leave_warning_tech", "mis_agn_leave_warning_vasha"];

    public string? Problem() =>
        SalvageMultiplier < 0 ? "its salvage multiplier is under 0"
        : RestartCheckpoint < -1 ? "its restart checkpoint is under -1"
        : StartingCutscenes.Any(c => !c.Trim().EndsWith(".bik", StringComparison.OrdinalIgnoreCase)) ? "a starting cutscene isn't a .bik video"
        : CompletionCutscene.Trim().Length > 0 && !CompletionCutscene.Trim().EndsWith(".bik", StringComparison.OrdinalIgnoreCase) ? "its completion cutscene isn't a .bik video"
        : LoadingScreens.Any(l => l.Name.Trim().Length == 0) ? "a loading screen has no name"
        : WhenComplete == MissionEnd.Next && NextMission.Trim().Length == 0 ? "it goes on to the next mission when complete, but has no next mission"
        : null;
}

/// <summary>How a mission ends when it's complete (the loader does it; the game marks it completed and gives its achievement either way).</summary>
public enum MissionEnd
{
    /// <summary>MISSION COMPLETE on the mission-over screen, then the main menu.</summary>
    Menu,
    /// <summary>As Guerrilla's: "Mission complete" on the HUD, and the level plays on with no mission.</summary>
    Stay,
    /// <summary>"Mission complete" on the HUD, then the next mission (Next_Mission) starts in the same level.</summary>
    Next,
}

public sealed class LoadingScreen
{
    public string Name { get; set; } = "";
    public bool Primary { get; set; }
}
