using System.Numerics;
using System.Text;
using RfaFormats.Zones;

namespace RfaFormats.Levels;

/// <summary>
/// What an Infestation setup (<see cref="InfestationSetup"/>) puts into a level's zones, as the game's maps have it:
/// <list type="bullet">
/// <item>its objective markers ("Infestation objective") persistent (flag 1), with their repair limits (max_repair_pct);</item>
/// <item>the "Gameplay" script (<see cref="InfestationScript"/>) in a logic handler, persistent, attached to the first
/// objective marker;</item>
/// <item>the persistent zone (p_&lt;level&gt;): a copy of every persistent object of the zone, attached as there. The game
/// takes persistent objects from it alone (it skips them in the zone): the player starts it places players at, the
/// objective markers and the script.</item>
/// </list>
/// </summary>
public static class InfestationZones
{
    public static readonly uint MarkerClass = NameHashes.ClassHash("multi_object_marker");
    public static readonly uint HandlerClass = NameHashes.ClassHash("object_logic_handler");
    public static readonly uint PlayerStartClass = NameHashes.ClassHash("player_start");
    public static readonly uint RfgMoverClass = NameHashes.ClassHash("rfg_mover");
    public static readonly uint GeneralMoverClass = NameHashes.ClassHash("general_mover");
    public static readonly uint ItemClass = NameHashes.ClassHash("item");
    public static readonly uint AnimRigClass = NameHashes.ClassHash("object_anim_rig");
    public const string ObjectiveType = "Infestation objective";

    /// <summary>The classes whose persistent copies the setup keeps in step (others in the persistent zone are left as they are).</summary>
    static readonly HashSet<uint> Managed = [MarkerClass, HandlerClass, PlayerStartClass];

    public static bool IsObjectiveMarker(ZoneObject o) =>
        o.ClassHash == MarkerClass && o.Property("marker_type")?.Text.Equals(ObjectiveType, StringComparison.OrdinalIgnoreCase) == true;

    /// <summary>A building players can defend: a destructible rfg_mover (a model, not a piece of one).</summary>
    public static bool IsBuilding(ZoneObject o) => o.ClassHash == RfgMoverClass && o.Property("chunk_name") != null;

    /// <summary>
    /// "Monolith" or "Tentacle" for a special enemy the game brings alive in a round (sf_mp_infestation_add_special_troop:
    /// a monolith's stump, a general_mover of ter_monolith props; a tentacle, an item of a Tentacle item_type, hanging from
    /// an animated rig), else null.
    /// </summary>
    public static string? SpecialTroopKind(ZoneObject o)
    {
        if (o.ClassHash == GeneralMoverClass &&
            (o.Property("props")?.Text.StartsWith("ter_monolith", StringComparison.OrdinalIgnoreCase) == true ||
             o.Property("chunk_name")?.Text.StartsWith("anim_monolith", StringComparison.OrdinalIgnoreCase) == true))
            return "Monolith";
        if (o.ClassHash == ItemClass && o.Property("item_type")?.Text.Contains("tentacle", StringComparison.OrdinalIgnoreCase) == true)
            return "Tentacle";
        return null;
    }

    /// <summary>The player starts attached to an objective marker (where players start and come back while it is the objective).</summary>
    public static List<ZoneObject> StartsOf(ZoneFile zone, ZoneObject marker) =>
        zone.Objects.Where(o => o.ClassHash == PlayerStartClass && o.Parent == marker.Handle).ToList();

    /// <summary>
    /// Puts the setup into the zone: markers persistent with their repair limits, the script (<paramref name="buffer"/>) in
    /// the Gameplay handler (made if the zone has none, attached to the first objective's marker). Returns what was done.
    /// <paramref name="taken"/>: handles the level's other files use.
    /// </summary>
    public static List<string> Apply(ZoneFile zone, InfestationSetup setup, byte[] buffer, IEnumerable<uint> taken)
    {
        if (setup.Problem() is { } problem) throw new InvalidDataException(problem);
        var said = new List<string>();
        var byHandle = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        ZoneObject Find(uint handle, string what) =>
            byHandle.TryGetValue(handle, out ZoneObject? o) ? o : throw new InvalidDataException($"{what} {handle:X8} isn't in the zone any more");

        int repairs = 0, flagged = 0;
        foreach (InfestationRound round in setup.Rounds)
        {
            foreach (InfestationObjective objective in round.Objectives)
            {
                ZoneObject marker = Find(objective.Marker, "the objective marker");
                if (!IsObjectiveMarker(marker)) throw new InvalidDataException($"{marker.Handle:X8} isn't an \"{ObjectiveType}\" marker");
                if ((marker.Flags & 1) == 0) { marker.Flags |= 1; flagged++; }
                if (!setup.IsDefend) continue;
                ZoneObject building = Find(objective.Building, "the building");
                if (building.ClassHash != RfgMoverClass) throw new InvalidDataException($"the building {building.Handle:X8} isn't an rfg_mover");
                byte[] cap = BitConverter.GetBytes(objective.RepairCap);
                if (marker.Property("max_repair_pct") is { } have) { if (!have.Value.AsSpan().SequenceEqual(cap)) { have.SetValue(cap); repairs++; } }
                else { marker.AddProperty(ZoneProperty.ValueType, NameHashes.PropertyHash("max_repair_pct"), cap); repairs++; }
            }
            foreach (uint troop in round.SpecialTroops)
                if (SpecialTroopKind(Find(troop, "the special enemy")) == null)
                    throw new InvalidDataException($"{troop:X8} isn't a monolith or a tentacle");
        }
        if (flagged > 0) said.Add($"{flagged} objective marker(s) made persistent");
        if (repairs > 0) said.Add($"{repairs} repair limit(s) set");

        ZoneObject owner = Find(setup.Rounds[0].Objectives[0].Marker, "the objective marker");
        ZoneObject? handler = InfestationScript.GameplayHandler(zone);
        if (handler == null)
        {
            uint handle = zone.NewLevelHandle(HandlerClass, taken);
            // As the game's: "op" at the origin, unturned (a handler hangs from its marker), and the marker's box.
            float[] op = [0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1];
            handler = zone.AddNew(HandlerClass, handle,
                [new NewProperty(ZoneProperty.ValueType, NameHashes.PropertyHash("op"), op.SelectMany(BitConverter.GetBytes).ToArray()),
                 new NewProperty(ZoneProperty.ListType, NameHashes.PropertyHash("logic_handler_buffer"), buffer)],
                owner.BoundsMin, owner.BoundsMax);
            said.Add($"the Gameplay script added ({handle:X8}, {buffer.Length:N0} bytes)");
        }
        else
        {
            if (handler.Property("logic_handler_buffer") is { } property) property.SetValue(buffer);
            said.Add($"the Gameplay script ({handler.Handle:X8}) made again ({buffer.Length:N0} bytes)");
        }
        handler.Flags |= 1;
        if (handler.Parent != owner.Handle)
        {
            zone.Detach(handler);
            zone.Attach(handler, owner);
        }
        return said;
    }

    /// <summary>
    /// The level's persistent zone made again from the zone: a copy of every persistent object (flag 1), attached as in the
    /// zone (in the same order). Of <paramref name="old"/>'s objects, those of other classes than the ones kept in step
    /// (player starts, markers, handlers) are kept as they are.
    /// </summary>
    public static ZoneFile Persistent(ZoneFile zone, ZoneFile? old, out string said)
    {
        var persistent = zone.Objects.Where(o => (o.Flags & 1) != 0).ToList();
        var handles = persistent.Select(o => o.Handle).ToHashSet();
        ZoneFile result = ZoneFile.Create(0, 0);
        int kept = 0;
        if (old != null)
            foreach (ZoneObject o in old.Objects)
            {
                if (handles.Contains(o.Handle) || Managed.Contains(o.ClassHash)) continue;
                result.Insert(result.Objects.Count, o);
                kept++;
            }
        var copies = new Dictionary<uint, ZoneObject>();
        foreach (ZoneObject o in persistent)
        {
            ZoneObject copy = ZoneFile.Copy(o, o.Handle);
            result.Insert(result.Objects.Count, copy);
            copies[o.Handle] = copy;
        }
        // Attached as in the zone: each parent's children (those copied) in the zone's order, the first attached last.
        var zoneHandles = zone.Objects.GroupBy(o => o.Handle).ToDictionary(g => g.Key, g => g.First());
        foreach (ZoneObject parent in persistent)
        {
            var children = new List<ZoneObject>();
            uint next = parent.Child;
            for (int guard = 0; next != ZoneObject.None && guard < zone.Objects.Count && zoneHandles.TryGetValue(next, out ZoneObject? child); guard++)
            {
                if (copies.ContainsKey(child.Handle) && child.Parent == parent.Handle) children.Add(child);
                next = child.Sibling;
            }
            for (int i = children.Count - 1; i >= 0; i--) result.Attach(copies[children[i].Handle], copies[parent.Handle]);
        }
        said = $"{persistent.Count} persistent object(s) ({string.Join(", ", persistent.GroupBy(o => o.ClassHash).Select(g => $"{g.Count()} {ClassName(g.Key)}"))})" +
               (kept > 0 ? $", and {kept} other object(s) it had kept" : "");
        return result;
    }

    static string ClassName(uint classHash) =>
        classHash == MarkerClass ? "marker" : classHash == HandlerClass ? "script" : classHash == PlayerStartClass ? "player start" : $"{classHash:X8}";

    /// <summary>
    /// A new objective marker where <paramref name="at"/> is: a copy of one of the zone's markers (an objective's if it has
    /// one), made an "Infestation objective", persistent. Null if the zone has no marker to copy.
    /// </summary>
    public static ZoneObject? AddObjectiveMarker(ZoneFile zone, Vector3 at, IEnumerable<uint> taken)
    {
        ZoneObject? like = zone.Objects.FirstOrDefault(IsObjectiveMarker) ?? zone.Objects.FirstOrDefault(o => o.ClassHash == MarkerClass);
        if (like == null) return null;
        ZoneObject marker = ZoneFile.Copy(like, zone.NewLevelHandle(MarkerClass, taken));
        marker.Property("marker_type")?.SetText(ObjectiveType);
        marker.Flags = 1;
        zone.Insert(zone.Objects.Count, marker);
        marker.MoveTo(at);
        return marker;
    }

    /// <summary>
    /// <paramref name="count"/> player starts round an objective marker (3 m away), attached to it and persistent: copies of
    /// one of the zone's (the Guerilla team's, if any). Empty if the zone has none to copy.
    /// </summary>
    public static List<ZoneObject> AddPlayerStarts(ZoneFile zone, ZoneObject marker, int count, IEnumerable<uint> taken)
    {
        var made = new List<ZoneObject>();
        ZoneObject? like = zone.Objects.FirstOrDefault(o => o.ClassHash == PlayerStartClass && o.Property("mp_team")?.Text == "Guerilla")
                           ?? zone.Objects.FirstOrDefault(o => o.ClassHash == PlayerStartClass);
        if (like == null) return made;
        Vector3 middle = marker.Placement.Position;
        var used = taken.ToHashSet();
        for (int i = 0; i < count; i++)
        {
            uint handle = zone.NewLevelHandle(PlayerStartClass, used);
            used.Add(handle);
            ZoneObject start = ZoneFile.Copy(like, handle);
            start.Flags |= 1;
            zone.Insert(zone.Objects.Count, start);
            float angle = MathF.Tau * i / Math.Max(1, count);
            start.MoveTo(middle + new Vector3(MathF.Cos(angle) * 3, 0, MathF.Sin(angle) * 3));
            zone.Attach(start, marker);
            made.Add(start);
        }
        return made;
    }

    /// <summary>A line about a zone object for people: its class's short name and handle, and its model or name if it has one.</summary>
    public static string Describe(ZoneObject o, Func<uint, string> className)
    {
        var text = new StringBuilder(className(o.ClassHash).Replace("object_", "").Replace('_', ' '));
        text.Append($" {o.Handle:X8}");
        if (o.Property("chunk_name")?.Text is { Length: > 0 } chunk) text.Append($" ({Path.GetFileNameWithoutExtension(chunk)})");
        else if (o.Property("item_type")?.Text is { Length: > 0 } item) text.Append($" ({item})");
        return text.ToString();
    }
}
