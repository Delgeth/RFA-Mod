using System.Numerics;
using System.Text;
using System.Text.Json.Serialization;
using RfaFormats.Zones;
using static RfaFormats.Missions.MissionLayer;

namespace RfaFormats.Missions;

/// <summary>
/// A sector of a custom level, liberated as Guerrilla's districts are, but by RFA's own rules: once every one of its
/// missions is complete and every one of its targets (objects of the level: buildings, towers) is destroyed. Either
/// list may be empty, not both. Liberated, the game shows SECTOR LIBERATED; the liberation is kept between sessions
/// (the loader's custom_missions_progress.txt in the game folder).
/// </summary>
public sealed class MissionSector
{
    public string Name { get; set; } = "";
    public string Level { get; set; } = "";
    public byte HandleZone { get; set; }
    /// <summary>Custom missions (by name) to complete.</summary>
    public List<string> Missions { get; set; } = [];
    /// <summary>Objects of the level to destroy.</summary>
    public List<LevelObject> Targets { get; set; } = [];

    [JsonIgnore] public string MenuName => Name.Replace('_', ' ').ToUpperInvariant();

    /// <summary>A sector's name from what someone typed: letters, digits and _ (as a mission's).</summary>
    public static string NameFrom(string typed) => CustomMission.NameFrom(typed);

    public string? Problem(IEnumerable<CustomMission> missions)
    {
        if (Name.Trim().Length == 0) return "it has no name";
        if (Missions.Count == 0 && Targets.Count == 0) return "it has no missions and no targets: nothing would liberate it";
        foreach (string m in Missions)
            if (!missions.Any(x => x.Name.Equals(m, StringComparison.OrdinalIgnoreCase))) return $"its mission {m} isn't one of the custom missions";
        if (Targets.Count > SectorLayer.MostTargets) return $"it has more than {SectorLayer.MostTargets} targets";
        return null;
    }
}

/// <summary>
/// The sectors' objects in their level's own zone (as hubs'), since targets are destroyed whether a mission is on or
/// not: a logic handler watching each sector's targets, which tells the loader of each one destroyed with
/// sf_mf_mission_failure("#&lt;sector&gt;:&lt;target&gt;") (not a failure: a report). The loader keeps them, with the
/// missions completed, and liberates the sector when all of both are. Handles &lt;zone byte&gt;FD0Exx.
/// The pack lists the sectors for the loader (dlc07_sectors.txt).
/// </summary>
public static class SectorLayer
{
    public const char ReportMark = '#';
    public const uint LevelMark = 0x00FD0E00, LevelMarkMask = 0x00FFFF00;
    public const int MostTargets = 32;
    public const int MostObjects = 255;
    public const string SectorsFile = "dlc07_sectors.txt";

    public static bool IsSectorObject(uint handle) => handle != ZoneObject.None && (handle & LevelMarkMask) == LevelMark;

    public static int ObjectCount(IEnumerable<MissionSector> sectors) => sectors.Count(s => s.Targets.Count > 0) * 2;

    /// <summary>The loader's list: one sector a line, name TAB level TAB missions (comma-separated) TAB target count.</summary>
    public static byte[] ListFile(IEnumerable<MissionSector> sectors)
    {
        var text = new StringBuilder();
        foreach (MissionSector s in sectors)
            text.Append(s.Name).Append('\t').Append(s.Level).Append('\t').Append(string.Join(",", s.Missions))
                .Append('\t').Append(s.Targets.Count).Append("\r\n");
        return Encoding.ASCII.GetBytes(text.ToString());
    }

    /// <summary>Puts the sectors' target watchers into their level's zone (handle byte <paramref name="handleZone"/>). Returns the objects added.</summary>
    public static List<ZoneObject> AddToLevel(IReadOnlyList<MissionSector> sectors, ZoneFile zone, byte handleZone)
    {
        if (ObjectCount(sectors) > MostObjects) throw new InvalidOperationException($"a level's sectors can put at most {MostObjects} objects into it (2 a sector with targets)");
        uint next = 1;
        uint NewHandle() => ((uint)handleZone << 24) | LevelMark | next++;
        ushort handlerFlags = zone.Objects.Where(o => o.ClassHash == NameHashes.ClassHash("object_logic_handler")).GroupBy(o => o.Flags)
                                  .OrderByDescending(g => g.Count()).Select(g => (ushort?)g.Key).FirstOrDefault() ?? 0;
        var added = new List<ZoneObject>();
        foreach (MissionSector sector in sectors.Where(s => s.Targets.Count > 0))
        {
            Vector3 at = CustomMission.Vec(sector.Targets[0].Position);
            ZoneObject owner = Add(zone, "object_dummy", NewHandle(), at, 0.5f, [Text("dummy_type", "None"), Place(at, 0)]);
            added.Add(owner);
            byte[] buffer = Script(sector, owner.Handle).Write();
            if (buffer.Length > 0xFFFF) throw new InvalidOperationException($"sector {sector.Name}'s script came to {buffer.Length:N0} bytes; a handler holds at most 65,535");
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

    /// <summary>A machine a target: a moment for the level to stream in, then watching it (as a Destroy objective does); destroyed, it's reported once.</summary>
    static LogicScript Script(MissionSector sector, uint owner)
    {
        var script = new LogicScript { Owner = owner };
        for (int k = 0; k < sector.Targets.Count; k++)
        {
            LevelObject t = sector.Targets[k];
            LogicValue target() => Obj(t.Handle, t.Number);
            var machine = LogicObject.NewStateMachine($"RFA_Sector_T{k + 1}");
            LogicState wait = machine.States[0];
            wait.Name = new FixedText("Wait");
            LogicState watch = machine.AddState("Watch");
            LogicState hit = machine.AddState("Destroyed");
            Edge(wait, watch, Test("ec_always_true"), 3);
            Edge(watch, hit, Join(LogicConditionKind.Or,
            [
                Test("ec_gem_building_destroyed", target()),
                Test("ec_object_link_percent_destroyed", target(), LogicValue.OfNumber(0.9f)),
            ]));
            hit.OnEnter.Add(Act("sf_mf_mission_failure", LogicValue.OfText($"{ReportMark}{sector.Name}:{k}")));
            int x = 70;
            foreach (LogicState st in machine.States) { st.X = x; st.Y = 80; x += 170; }
            machine.SetFirstState(0);
            script.Objects.Add(machine);
        }
        return script;
    }
}
