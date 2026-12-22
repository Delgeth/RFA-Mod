using System.Text.Json;
using System.Text.Json.Serialization;
using RfaFormats.Zones;

namespace RfaFormats.Levels;

/// <summary>
/// How an Infestation level plays (the editor's Infestation builder), kept beside the level as
/// build\dlc07\infestation\&lt;level&gt;.json. The game runs an Infestation match from a script on the
/// level ("Gameplay", a logic handler in its persistent zone), from its objective markers and from its rows
/// in mp_levels.xtbl and rf4_mp_pregame.xtbl. The game's own maps are of two kinds (see docs: rfa-infestation-levels):
/// <list type="bullet">
/// <item><b>Survive</b> (mp_inf04, 06, 07, 08): each wave an objective area is picked at random; the wave is passed
/// when its enemies are dead. is_defend_objective False, IgnoreTentacles True, the pre-game icon map_icon_kill.</item>
/// <item><b>Defend</b> (mp_inf01, 02, 03, 05): rounds of buildings to defend, one round after another (a round has
/// one or more objective markers, each with the building to keep standing); the wave is lost when every building of
/// the round is destroyed and not repaired in time. is_defend_objective True, IgnoreTentacles False, map_icon_defend.</item>
/// </list>
/// Each round (or each area) can bring its own special enemies: monoliths and tentacles placed on the level
/// (sf_mp_infestation_add_special_troop: "a tentalith or a monocle").
/// </summary>
public sealed class InfestationSetup
{
    public int Version { get; set; } = 1;
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public InfestationKind Kind { get; set; } = InfestationKind.Survive;
    /// <summary>Survive: the areas, one objective each. Defend: the rounds, in order.</summary>
    public List<InfestationRound> Rounds { get; set; } = [];
    /// <summary>The match is won after this many waves (the game's maps: 30).</summary>
    public int MaxWaves { get; set; } = 30;
    /// <summary>Enemies keep coming while a wave is on (sf_mp_infestation_enable_infinite_spawning; the game's maps: off).</summary>
    public bool EndlessSpawning { get; set; }
    /// <summary>The announcer's line as the first round begins (audio_line_tags: mp_map_alpha ... hotel), or "" for none.</summary>
    public string Announcer { get; set; } = "mp_map_foxtrot";
    /// <summary>The music (mp_levels Audio, Music_Mode_Name: MP_Alpha ... MP_Hotel).</summary>
    public string Music { get; set; } = "MP_Foxtrot";
    /// <summary>The pre-game screen's three lines ("Keys to winning"). Survive also shows the first as the banner while a wave is on.</summary>
    public string Line1 { get; set; } = "";
    public string Line2 { get; set; } = "";
    public string Line3 { get; set; } = "";
    /// <summary>The level's description in the lobby (mp_levels Description).</summary>
    public string Description { get; set; } = "";
    /// <summary>The mode's icon on the pre-game screen and in the map list ("" for the kind's own: see <see cref="Icons"/>).</summary>
    public string Icon { get; set; } = "";
    /// <summary>Extermination: the line under the icon on the pre-game screen (its long name), describing the mode.</summary>
    public string ModeDescription { get; set; } = "Destroy every alien hive";
    /// <summary>The order of the areas or rounds: as the game's maps (Survive at random, Defend in order), or else.</summary>
    [JsonConverter(typeof(JsonStringEnumConverter))]
    public InfestationOrder Order { get; set; } = InfestationOrder.AsTheGames;
    /// <summary>Defend: how long players have to repair a building once the last one is down, before the wave is lost (the game's maps: 10 s).</summary>
    public float HeroSeconds { get; set; } = 10;
    /// <summary>Defend: below how much health (of a building, or of all of them) the announcer warns (the game's maps: 25%).</summary>
    public float LowHealthPercent { get; set; } = 25;
    /// <summary>Defend: how often the low-health warning may come again (the game's maps: 30 s).</summary>
    public float LowHealthRepeatSeconds { get; set; } = 30;

    /// <summary>
    /// The special enemies (monoliths and tentacles placed in an area or round) wake only while a wave's enemy groups let
    /// them: each group of mp_infestation_waves.xtbl adds its Tentacles and Monoliths to how many may wake (0xA2E990),
    /// and the game's waves give tentacles from wave 11 and monoliths from wave 21 only (and none for tentacles on a map
    /// with IgnoreTentacles). For this level each group of a wave from <see cref="TentaclesFromWave"/> lets
    /// <see cref="TentaclesPerGroup"/> more tentacles wake (likewise monoliths), in the game's place (RFA-Mod's loader, by
    /// the RFA_ tags of the level's mp_levels row). 0 for the "from wave": as the game's waves have it.
    /// </summary>
    public int TentaclesFromWave { get; set; } = 1;
    public int TentaclesPerGroup { get; set; } = 1;
    public int MonolithsFromWave { get; set; } = 1;
    public int MonolithsPerGroup { get; set; } = 1;

    public static readonly string[] Announcers =
        ["", "mp_map_alpha", "mp_map_bravo", "mp_map_charlie", "mp_map_delta", "mp_map_echo", "mp_map_foxtrot", "mp_map_golf", "mp_map_hotel"];
    public static readonly string[] Musics = ["MP_Alpha", "MP_Bravo", "MP_Charlie", "MP_Delta", "MP_Echo", "MP_Foxtrot", "MP_Golf", "MP_Hotel"];

    /// <summary>
    /// Icons the pre-game screen and the map list can show for the mode (the game's map icons, from its tables and
    /// interface scripts); "" for the kind's own (Survive map_icon_kill, Defend map_icon_defend, Extermination
    /// map_icon_destroy). Only the first few are certainly loaded on those screens (the game's MP interface uses them).
    /// </summary>
    public static readonly string[] Icons =
    [
        "", "map_icon_destroy", "map_icon_skull", "map_icon_kill", "map_icon_defend", "map_icon_repair",
        "map_icon_monolith", "map_icon_tentacle", "map_icon_demo", "map_icon_raid", "map_icon_objective", "map_icon_bad",
        "map_icon_generator", "map_icon_tank",
    ];

    /// <summary>The icon the kind shows when <see cref="Icon"/> is "".</summary>
    public string IconOrDefault => Icon.Trim().Length > 0 ? Icon.Trim() : IsDefend ? "map_icon_defend" : IsExtermination ? "map_icon_destroy" : "map_icon_kill";

    /// <summary>The spawn resources every Infestation level must use: a level's own copy reloads its slot after the player is made, destroying him.</summary>
    public const string SpawnResources = "mp_infestation_base";

    /// <summary>The most rounds or areas: 9 (the script's arrays are named "Set buildings 1" and on, in 15 characters; the game's maps have at most 5).</summary>
    public const int MostRounds = 9;
    /// <summary>The most objectives in one round, and special enemies in one round.</summary>
    public const int MostPerRound = 16;

    static readonly JsonSerializerOptions Options = new() { WriteIndented = true, PropertyNameCaseInsensitive = true };

    /// <summary>Where a level's setup is kept.</summary>
    public static string FileOf(string root, string level) => Path.Combine(root, "build", "dlc07", "infestation", level.ToLowerInvariant() + ".json");

    /// <summary>A level's setup, or null if it has none yet (or it can't be read: <paramref name="problem"/> says why).</summary>
    public static InfestationSetup? Load(string root, string level, out string? problem)
    {
        problem = null;
        string path = FileOf(root, level);
        if (!File.Exists(path)) return null;
        try { return JsonSerializer.Deserialize<InfestationSetup>(File.ReadAllText(path), Options); }
        catch (Exception ex) when (ex is JsonException or IOException or NotSupportedException)
        {
            problem = $"{path} couldn't be read: {ex.Message}";
            return null;
        }
    }

    public void Save(string root, string level)
    {
        string path = FileOf(root, level);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temp = path + ".new";
        File.WriteAllText(temp, JsonSerializer.Serialize(this, Options));
        File.Move(temp, path, overwrite: true);
    }

    public bool IsDefend => Kind == InfestationKind.Defend;
    /// <summary>Extermination: destroy multiple alien hives, survive as many waves as possible.</summary>
    public bool IsExtermination => Kind == InfestationKind.Extermination;

    /// <summary>Extermination's waves: the rounds with at least one hive (a building), in order; one with none isn't played or counted.</summary>
    [JsonIgnore]
    public List<InfestationRound> HiveWaves => Rounds.Where(r => r.Objectives.Any(o => o.Building != ZoneObject.None)).ToList();

    /// <summary>The waves the level has: Extermination's waves with hives, else the waves to win.</summary>
    [JsonIgnore]
    public int WaveCap => IsExtermination ? HiveWaves.Count : MaxWaves;

    /// <summary>The marker the script hangs from: the first area's or round's (Extermination: the first wave with a hive's).</summary>
    [JsonIgnore]
    public uint FirstMarker => IsExtermination
        ? HiveWaves[0].Objectives.First(o => o.Building != ZoneObject.None).Marker
        : Rounds[0].Objectives[0].Marker;

    /// <summary>
    /// The first part of the level's own string tags (MP_&lt;LEVEL&gt;_DISPLAY_1 and so on). The game's script keeps a
    /// banner's tag in 31 characters (MP_&lt;LEVEL&gt;_DISPLAY_1_UC), so a long name is shortened to a hash of it.
    /// </summary>
    public static string StringPrefix(string level)
    {
        string upper = level.ToUpperInvariant();
        return upper.Length <= 15 && upper.All(c => c is >= 'A' and <= 'Z' or >= '0' and <= '9' or '_')
            ? "MP_" + upper : $"MP_I{NameHashes.PropertyHash(level):X8}";
    }

    /// <summary>The string tag of a Survive area's own banner (shown while it is the wave's objective): MP_&lt;LEVEL&gt;_AREA_N_UC.</summary>
    public static string AreaBannerTag(string level, int area) => $"{StringPrefix(level)}_AREA_{area + 1}_UC";

    /// <summary>Whether a Survive area has a banner of its own (else the level's, line 1). Extermination has none.</summary>
    public bool AreaBanners => Kind == InfestationKind.Survive && Rounds.Any(r => r.Banner.Trim().Length > 0);

    /// <summary>The level's own string tags: the pre-game lines, the banner (line 1 in capitals) and the description.</summary>
    public static (string Line1, string Line2, string Line3, string Banner, string Description) Tags(string level)
    {
        string p = StringPrefix(level);
        return (p + "_DISPLAY_1", p + "_DISPLAY_2", p + "_DISPLAY_3", p + "_DISPLAY_1_UC", p + "_DESCRIPTION");
    }

    /// <summary>Every handle the setup names (markers, buildings, special enemies).</summary>
    public IEnumerable<uint> Handles() =>
        Rounds.SelectMany(r => r.Objectives.SelectMany(o => new[] { o.Marker, o.Building }).Concat(r.SpecialTroops)).Where(h => h != ZoneObject.None);

    /// <summary>What stops it being built, or null.</summary>
    public string? Problem()
    {
        if (IsExtermination)
        {
            // (only waves with hives count: one with none isn't played, and the level's waves are those with hives)
            var counted = HiveWaves;
            if (counted.Count == 0) return "it has no wave with a hive: give a wave an objective and its hive (a building)";
            if (counted.Count > MostRounds) return $"it has {counted.Count} waves with hives; at most {MostRounds}";
            for (int i = 0; i < counted.Count; i++)
            {
                InfestationRound r = counted[i];
                string which = $"wave {i + 1}";
                if (r.Objectives.Count > MostPerRound) return $"{which} has {r.Objectives.Count} hives; at most {MostPerRound}";
                if (r.Objectives.Any(o => o.Building == ZoneObject.None)) return $"{which} has an objective with no hive (pick its building, or remove it)";
                if (r.Objectives.Any(o => o.Marker == ZoneObject.None)) return $"{which} has a hive with no objective marker (player starts)";
                if (r.SpecialTroops.Count > MostPerRound) return $"{which} has {r.SpecialTroops.Count} special enemies; at most {MostPerRound}";
            }
            var hiveMarkers = counted.SelectMany(r => r.Objectives).Select(o => o.Marker).ToList();
            if (hiveMarkers.Distinct().Count() != hiveMarkers.Count) return "two hives use the same objective marker";
            if (MaxWaves is < 1 or > 99) return "the waves to survive are outside 1 to 99";
            return null;
        }
        if (Rounds.Count == 0) return IsDefend ? "it has no rounds: add one, with an objective and its building" : "it has no objective areas: add one";
        if (Rounds.Count > MostRounds) return $"it has {Rounds.Count} {(IsDefend ? "rounds" : "areas")}; at most {MostRounds}";
        for (int i = 0; i < Rounds.Count; i++)
        {
            InfestationRound r = Rounds[i];
            string which = IsDefend ? $"round {i + 1}" : $"area {i + 1}";
            if (r.Objectives.Count == 0) return $"{which} has no objective marker";
            if (!IsDefend && r.Objectives.Count != 1) return $"{which} has {r.Objectives.Count} objectives; a Survive area has one";
            if (r.Objectives.Count > MostPerRound) return $"{which} has {r.Objectives.Count} objectives; at most {MostPerRound}";
            if (r.SpecialTroops.Count > MostPerRound) return $"{which} has {r.SpecialTroops.Count} special enemies; at most {MostPerRound}";
            if (IsDefend && r.Objectives.Any(o => o.Building == ZoneObject.None)) return $"{which} has an objective with no building to defend";
            if (r.Objectives.Any(o => o.Marker == ZoneObject.None)) return $"{which} has an objective with no marker";
            if (r.Objectives.Any(o => o.RepairCap is < 0.05f or > 1f)) return $"{which}: a repair limit is outside 5% to 100%";
        }
        var markers = Rounds.SelectMany(r => r.Objectives).Select(o => o.Marker).ToList();
        if (!IsDefend && markers.Distinct().Count() != markers.Count) return "two areas use the same objective marker";
        if (MaxWaves is < 1 or > 99) return "the waves to win are outside 1 to 99";
        if (IsDefend && HeroSeconds is < 1 or > 120) return "the time to repair the last building is outside 1 to 120 s";
        if (IsDefend && LowHealthPercent is < 1 or > 99) return "the low-health warning is outside 1% to 99%";
        if (IsDefend && LowHealthRepeatSeconds is < 5 or > 600) return "the low-health warning's repeat is outside 5 to 600 s";
        if (TentaclesFromWave is < 0 or > 99 || MonolithsFromWave is < 0 or > 99) return "a special enemies' first wave is outside 0 to 99";
        if (TentaclesPerGroup is < 0 or > 16 || MonolithsPerGroup is < 0 or > 16) return "special enemies per group are outside 0 to 16";
        return null;
    }
}

public enum InfestationKind { Survive, Defend, Extermination }

/// <summary>The order of the areas (Survive), rounds (Defend) or waves (Extermination): as the game's maps of the kind, one after another, or at random.</summary>
public enum InfestationOrder { AsTheGames, InOrder, AtRandom }

/// <summary>A Survive area (one objective), a Defend round (its objectives) or an Extermination wave (its hives), and the special enemies it brings.</summary>
public sealed class InfestationRound
{
    public List<InfestationObjective> Objectives { get; set; } = [];
    /// <summary>Monoliths and tentacles placed on the level that come alive with it.</summary>
    public List<uint> SpecialTroops { get; set; } = [];
    /// <summary>Survive: the banner shown while this area is the objective (empty: the level's, line 1).</summary>
    public string Banner { get; set; } = "";
}

/// <summary>An objective: its marker ("Infestation objective"; the players' starts hang from it), and for Defend the building to keep standing.</summary>
public sealed class InfestationObjective
{
    public uint Marker { get; set; } = ZoneObject.None;
    /// <summary>Defend: the building (an rfg_mover) players defend and repair; None for Survive.</summary>
    public uint Building { get; set; } = ZoneObject.None;
    /// <summary>Defend: how far the building can be repaired (the marker's max_repair_pct; the game's maps 0.9 to 1).</summary>
    public float RepairCap { get; set; } = 1f;
}
